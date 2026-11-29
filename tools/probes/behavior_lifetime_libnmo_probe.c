/* NeMo2 compatibility acceptance probes. Intentionally fail on the audited baseline.
 * Kept outside default CI until the corresponding OBJ-D defects are fixed.
 * See docs/behavior-lifetime-semantics.md for expected states and provenance. */
#include "engine_fixture.h"
#include "engine/nmo_engine_block.h"
#include "format/nmo_interface_chunk.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "type/nmo_type_guids.h"
#include "../../src/engine/engine_internal.h"

#define NOP NMO_GUID(0x302561c4, 0x0d282980)
#define IDENTITY NMO_GUID(0x15151652, 0xaeefffd5)
static int base_calls, selected_calls;
static int selected(nmo_engine_block_t *b) {
  ++selected_calls;
  nmo_engine_block_activate_input(b,0,false);
  return NMO_ENGINE_BR_OK;
}
static int base(nmo_engine_block_t *b) {
  ++base_calls;
  nmo_engine_block_activate_input(b,0,false);
  return NMO_ENGINE_BR_OK;
}
static int choose(nmo_engine_block_t *b,uint32_t message) {
  if(message==NMO_ENGINE_MSG_LOAD) nmo_engine_block_set_function(b,selected);
  return NMO_ENGINE_BR_OK;
}

TEST(lifetime_audit, copied_behavior_keeps_selected_function) {
  engine_fixture_t f; fixture_begin(&f);
  nmo_object_id_t a=fixture_block(&f,NOP,"A");
  fixture_link(&f,f.script_in,BLOCK_IN(&f,a,0),0);
  fixture_commit_bare(&f,NULL);
  nmo_engine_block_desc_t d={.guid=NOP,.name="Nop",.function=base,.callback=choose};
  ASSERT_EQ(NMO_OK,nmo_engine_register_block(f.engine,&d));
  ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_ALL));
  nmo_object_id_t copied_owner=0;
  ASSERT_EQ(NMO_OK,nmo_engine_copy_objects(f.engine,&f.owner_id,1,false,&copied_owner));
  ASSERT_TRUE(copied_owner!=0);
  ASSERT_EQ(NMO_OK,nmo_engine_step(f.engine,16));
  int actual_base=base_calls;
  printf("COPY_FUNCTION base=%d selected=%d\n",base_calls,selected_calls);
  fixture_end(&f);
  ASSERT_EQ(0,actual_base);
}

TEST(lifetime_audit, deleted_object_has_no_runtime_class) {
  engine_fixture_t f; fixture_begin(&f); fixture_commit(&f,NULL);
  nmo_engine_destroy_object(f.engine,f.owner_id);
  int32_t actual=nmo_engine_object_class(f.engine,f.owner_id);
  printf("DELETED_CLASS actual=%d\n",actual);
  fixture_end(&f);
  ASSERT_EQ(0,actual);
}

TEST(lifetime_audit, copied_interface_remaps_behavior_identity) {
  engine_fixture_t f; fixture_begin(&f);
  nmo_behavior_state_t *s=fixture_state(&f,f.script_id);
  nmo_interface_data_t *layout=nmo_arena_alloc(nmo_document_internal_arena(f.document),sizeof(*layout),_Alignof(nmo_interface_data_t));
  ASSERT_NOT_NULL(layout); memset(layout,0,sizeof(*layout));
  layout->version=NMO_INTERFACE_VERSION_MAX;
  layout->script.behavior_id=f.script_id;
  s->interface_data=layout; s->has_interface=true; s->interface_ids_are_runtime=true;
  ASSERT_EQ(NMO_OK,nmo_script_edit_commit(f.tx)); f.tx=NULL;
  nmo_object_id_t original=f.script_id;
  ASSERT_EQ(NMO_OK,nmo_document_internal_copy_objects(f.document,&original,1,0,NULL));
  nmo_object_id_t newest=0;
  for(size_t i=0;i<nmo_object_repository_get_count(f.repo);i++) {
    nmo_object_t *o=nmo_object_repository_get_by_index(f.repo,i);
    if(o && nmo_object_get_class_id(o)==NMO_CID_BEHAVIOR && o->id!=original) newest=o->id;
  }
  ASSERT_TRUE(newest!=0);
  nmo_behavior_state_t *copied=fixture_state(&f,newest);
  ASSERT_NOT_NULL(copied->interface_data);
  nmo_object_id_t actual=copied->interface_data->script.behavior_id;
  printf("INTERFACE_ID source=%u copy=%u label=%u\n",original,newest,actual);
  fixture_end(&f);
  ASSERT_EQ(newest,actual);
}

TEST(lifetime_audit, copying_output_does_not_publish_to_external_destination) {
  engine_fixture_t f; fixture_begin_document(&f);
  f.script_id=fixture_add_script(&f,"Source",&f.script_in);
  nmo_object_id_t source_owner=f.owner_id;
  f.owner_id=fixture_create(&f,NMO_CID_3DENTITY,"OtherOwner");
  nmo_object_id_t external_script=fixture_add_script(&f,"External",NULL);
  f.owner_id=source_owner;
  fixture_begin_edit(&f);
  nmo_object_id_t a=fixture_block(&f,IDENTITY,"SourceIdentity"),external=0;
  ASSERT_EQ(NMO_OK,nmo_script_edit_add_parameter(f.tx,external_script,NMO_SCRIPT_EDIT_PARAM_LOCAL,CKPGUID_FLOAT,"ExternalValue",&external));
  ASSERT_EQ(NMO_OK,nmo_script_edit_connect_parameter(f.tx,BLOCK_POUT(&f,a,0),external));
  fixture_commit(&f,NULL);
  ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_ALL));
  float output=42,old=9;
  ASSERT_EQ(NMO_OK,nmo_engine_set_param_value(f.engine,BLOCK_POUT(&f,a,0),&output,4));
  ASSERT_EQ(NMO_OK,nmo_engine_set_param_value(f.engine,external,&old,4));
  nmo_object_id_t copy=0;
  ASSERT_EQ(NMO_OK,nmo_engine_copy_objects(f.engine,&source_owner,1,false,&copy));
  float actual=0;read_value(&f,external,&actual,4);
  printf("COPY_PUBLISH external=%g\n",actual);
  fixture_end(&f);
  ASSERT_FLOAT_EQ(9,actual,0.0001);
}

TEST(lifetime_audit, cross_module_copies_share_one_remap) {
  engine_fixture_t f; fixture_begin(&f);
  nmo_object_id_t target_param=0;
  ASSERT_EQ(NMO_OK,nmo_script_edit_add_parameter(f.tx,f.script_id,NMO_SCRIPT_EDIT_PARAM_LOCAL,CKPGUID_BEOBJECT,"CrossTarget",&target_param));
  fixture_commit(&f,NULL);
  ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_NONE));
  nmo_object_id_t other=eng_create_object(f.engine,NMO_CID_3DENTITY,"OtherModule");
  ASSERT_TRUE(other!=0);
  ASSERT_EQ(NMO_OK,nmo_engine_set_param_value(f.engine,target_param,&other,4));
  nmo_object_id_t originals[2]={f.owner_id,other},copies[2]={0,0};
  ASSERT_EQ(NMO_OK,nmo_engine_copy_objects(f.engine,originals,2,false,copies));
  nmo_object_id_t copied_param=0;
  for(size_t i=0;i<f.engine->params.count;i++) {
    eng_param_t *p=&f.engine->params.data[i];
    const char *name=nmo_engine_object_name(f.engine,p->id);
    if(p->id!=target_param && name && !strcmp(name,"CrossTarget")) copied_param=p->id;
  }
  ASSERT_TRUE(copied_param!=0);
  nmo_object_id_t actual=0;read_value(&f,copied_param,&actual,4);
  printf("CROSS_MODULE old=%u copy=%u reference=%u\n",other,copies[1],actual);
  nmo_object_id_t expected=copies[1];
  fixture_end(&f);
  ASSERT_EQ(expected,actual);
}

static nmo_object_id_t late_group,late_member;
static int request_then_change_members(nmo_engine_block_t *b) {
  eng_dependencies_t deps={0};deps.classes[NMO_CID_GROUP]=1;
  eng_destroy_objects(b->engine,&late_group,1,&deps);
  if(!eng_group_add(b->engine,late_group,late_member)) return NMO_ENGINE_BR_GENERICERROR;
  nmo_engine_block_activate_input(b,0,false);
  return NMO_ENGINE_BR_OK;
}

TEST(lifetime_audit, deferred_delete_expands_dependencies_at_postprocess) {
  engine_fixture_t f; fixture_begin(&f);
  late_group=fixture_create(&f,NMO_CID_GROUP,"LateGroup");
  late_member=fixture_create(&f,NMO_CID_3DENTITY,"LateMember");
  nmo_object_id_t request=fixture_block(&f,NOP,"Request");
  fixture_link(&f,f.script_in,BLOCK_IN(&f,request,0),0);
  fixture_commit_bare(&f,NULL);
  nmo_engine_block_desc_t d={.guid=NOP,.name="Request",.function=request_then_change_members};
  ASSERT_EQ(NMO_OK,nmo_engine_register_block(f.engine,&d));
  ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_ALL));
  ASSERT_EQ(NMO_OK,nmo_engine_step(f.engine,16));
  nmo_object_id_t actual=nmo_engine_object_named(f.engine,"LateMember",NMO_CID_3DENTITY);
  printf("DEFERRED_DEPENDENCY member=%u remains=%u\n",late_member,actual);
  fixture_end(&f);
  ASSERT_EQ(0,actual);
}

TEST(lifetime_audit, dynamic_delete_does_not_take_static_dependency) {
  engine_fixture_t f; fixture_begin(&f);
  nmo_object_id_t member=fixture_create(&f,NMO_CID_3DENTITY,"StaticMember");
  fixture_commit(&f,NULL);
  ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_NONE));
  nmo_object_id_t group=eng_create_object(f.engine,NMO_CID_GROUP,"DynamicGroup");
  ASSERT_TRUE(group!=0);eng_mark_dynamic(f.engine,group);
  ASSERT_TRUE(eng_group_add(f.engine,group,member));
  eng_dependencies_t deps={0};deps.classes[NMO_CID_GROUP]=1;
  eng_destroy_objects(f.engine,&group,1,&deps);
  nmo_object_id_t actual=nmo_engine_object_named(f.engine,"StaticMember",NMO_CID_3DENTITY);
  printf("DYNAMIC_DEPENDENCY static=%u remains=%u\n",member,actual);
  fixture_end(&f);
  ASSERT_EQ(member,actual);
}

TEST(lifetime_audit, copy_uses_live_script_collection) {
  engine_fixture_t f;fixture_begin_document(&f);
  f.script_id=fixture_add_script(&f,"First",&f.script_in);
  nmo_object_id_t owner=f.owner_id;
  f.owner_id=fixture_create(&f,NMO_CID_3DENTITY,"OtherOwner");
  nmo_object_id_t other_script=fixture_add_script(&f,"Attached",NULL);
  f.owner_id=owner;
  fixture_begin_edit(&f);fixture_commit(&f,NULL);
  ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_NONE));
  ASSERT_TRUE(eng_attach_script(f.engine,other_script,owner));
  nmo_object_id_t copy=0;
  ASSERT_EQ(NMO_OK,nmo_engine_copy_objects(f.engine,&owner,1,false,&copy));
  int32_t index=eng_map_get(&f.engine->object_map,copy);
  ASSERT_TRUE(index>=0);
  uint32_t actual=f.engine->objects.data[index].script_count;
  printf("LIVE_SCRIPTS copied_count=%u\n",actual);
  fixture_end(&f);
  ASSERT_EQ(2,actual);
}

TEST(lifetime_audit, deleted_input_does_not_receive_control) {
  engine_fixture_t f;fixture_begin(&f);
  nmo_object_id_t a=fixture_block(&f,NOP,"A"),input=BLOCK_IN(&f,a,0);
  fixture_link(&f,f.script_in,input,0);
  fixture_commit(&f,NULL);
  nmo_engine_destroy_object(f.engine,input);
  ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_ALL));
  ASSERT_EQ(NMO_OK,nmo_engine_step(f.engine,16));
  uint64_t actual=runs(&f,a);
  printf("DELETED_INPUT runs=%llu\n",(unsigned long long)actual);
  fixture_end(&f);
  ASSERT_EQ(0,actual);
}

TEST(lifetime_audit, deleted_link_does_not_propagate_control) {
  engine_fixture_t f;fixture_begin(&f);
  nmo_object_id_t a=fixture_block(&f,NOP,"A"),link=0;
  ASSERT_EQ(NMO_OK,nmo_script_edit_add_behavior_link(f.tx,f.script_id,f.script_in,BLOCK_IN(&f,a,0),0,&link));
  fixture_commit(&f,NULL);
  nmo_engine_destroy_object(f.engine,link);
  ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_ALL));
  ASSERT_EQ(NMO_OK,nmo_engine_step(f.engine,16));
  uint64_t actual=runs(&f,a);
  printf("DELETED_LINK runs=%llu\n",(unsigned long long)actual);
  fixture_end(&f);
  ASSERT_EQ(0,actual);
}

TEST(lifetime_audit, copied_pending_link_retrigger_matches_nemo2) {
  engine_fixture_t f;fixture_begin(&f);
  nmo_object_id_t g=0,in=0,out=0;
  ASSERT_EQ(NMO_OK,nmo_script_edit_add_graph(f.tx,f.script_id,"PendingGraph",&g));
  ASSERT_EQ(NMO_OK,nmo_script_edit_add_io(f.tx,g,NMO_SCRIPT_EDIT_IO_INPUT,"In",&in));
  ASSERT_EQ(NMO_OK,nmo_script_edit_add_io(f.tx,g,NMO_SCRIPT_EDIT_IO_OUTPUT,"Out",&out));
  nmo_object_id_t a=fixture_block_in(&f,g,NOP,"Nop");
  fixture_link_in(&f,g,in,BLOCK_IN(&f,a,0),0);
  fixture_link_in(&f,g,BLOCK_OUT(&f,a,0),out,3);
  fixture_commit(&f,NULL);
  ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_NONE));
  int32_t original_index=eng_map_get(&f.engine->node_map,g),input_index=eng_map_get(&f.engine->io_map,in);
  ASSERT_TRUE(original_index>=0&&input_index>=0);
  f.engine->ios.data[input_index].active=true;
  ASSERT_EQ(NMO_ENGINE_BR_OK,eng_execute_behavior(f.engine,original_index));
  eng_node_t *original=&f.engine->nodes.data[original_index];
  ASSERT_EQ(1u,original->delayed_count);
  ASSERT_EQ(2,f.engine->links.data[original->first_link+1].delay);
  nmo_object_id_t copy=0;
  ASSERT_EQ(NMO_OK,nmo_engine_copy_objects(f.engine,&g,1,false,&copy));
  int32_t copy_index=eng_map_get(&f.engine->node_map,copy);ASSERT_TRUE(copy_index>=0);
  eng_node_t *copied=&f.engine->nodes.data[copy_index];
  ASSERT_EQ(1u,copied->delayed_count);
  uint32_t delayed_index=copied->first_link+1;
  ASSERT_EQ(2,f.engine->links.data[delayed_index].delay);
  ASSERT_FALSE(f.engine->links.data[delayed_index].in_delayed_list);
  int32_t copied_input=f.engine->indexes.data[copied->first_input];
  int32_t copied_output=f.engine->indexes.data[copied->first_output];
  f.engine->ios.data[copied_input].active=true;
  ASSERT_EQ(NMO_ENGINE_BR_OK,eng_execute_behavior(f.engine,copy_index));
  int32_t remaining=f.engine->links.data[delayed_index].delay;
  bool active=f.engine->ios.data[copied_output].active;
  printf("COPY_PENDING libnmo remaining=%d output=%d\n",remaining,active);
  fixture_end(&f);
  ASSERT_TRUE(active);
  ASSERT_EQ(0,remaining);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(lifetime_audit,copied_behavior_keeps_selected_function);
REGISTER_TEST(lifetime_audit,deleted_object_has_no_runtime_class);
REGISTER_TEST(lifetime_audit,copied_interface_remaps_behavior_identity);
REGISTER_TEST(lifetime_audit,copying_output_does_not_publish_to_external_destination);
REGISTER_TEST(lifetime_audit,cross_module_copies_share_one_remap);
REGISTER_TEST(lifetime_audit,deferred_delete_expands_dependencies_at_postprocess);
REGISTER_TEST(lifetime_audit,dynamic_delete_does_not_take_static_dependency);
REGISTER_TEST(lifetime_audit,copy_uses_live_script_collection);
REGISTER_TEST(lifetime_audit,deleted_input_does_not_receive_control);
REGISTER_TEST(lifetime_audit,deleted_link_does_not_propagate_control);
REGISTER_TEST(lifetime_audit,copied_pending_link_retrigger_matches_nemo2);
TEST_MAIN_END()

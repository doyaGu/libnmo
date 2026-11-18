/* Manual NeMo2 compatibility acceptance probes; known failures are not default CI.
 * See docs/behavior-render-resource-semantics.md. Build only outside the repository. */
#include "engine_fixture.h"
#include "engine/nmo_engine_render.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "../../src/engine/engine_internal.h"

static nmo_object_id_t copied(engine_fixture_t *f,nmo_object_id_t id) {
    nmo_object_id_t result=0;
    return nmo_engine_copy_objects(f->engine,&id,1,false,&result)==NMO_OK?result:0;
}

TEST(render_resource, material_copy_keeps_live_diffuse) {
    engine_fixture_t f;fixture_begin(&f);
    nmo_object_id_t id=fixture_create(&f,NMO_CID_MATERIAL,"Material");fixture_commit(&f,NULL);
    eng_material_t *m=eng_material(f.engine,id);ASSERT_NOT_NULL(m);m->desc.diffuse[0]=0.125f;
    nmo_object_id_t copy=copied(&f,id);ASSERT_TRUE(copy!=0);
    nmo_engine_material_t d;ASSERT_TRUE(nmo_engine_material(f.engine,copy,&d));
    float value=d.diffuse[0];printf("COPY material diffuse=%g expected=0.125\n",value);
    fixture_end(&f);ASSERT_FLOAT_EQ(0.125f,value,0.00001f);
}
TEST(render_resource, light_copy_keeps_live_range) {
    engine_fixture_t f;fixture_begin(&f);
    nmo_object_id_t id=fixture_create(&f,NMO_CID_LIGHT,"Light");fixture_commit(&f,NULL);
    eng_light_t *l=eng_light(f.engine,id);ASSERT_NOT_NULL(l);l->range=123;
    nmo_object_id_t copy=copied(&f,id);ASSERT_TRUE(copy!=0);
    eng_light_t *d=eng_light(f.engine,copy);ASSERT_NOT_NULL(d);float value=d->range;
    printf("COPY light range=%g expected=123\n",value);fixture_end(&f);ASSERT_FLOAT_EQ(123,value,0.00001f);
}
TEST(render_resource, mesh_copy_keeps_live_vertices) {
    engine_fixture_t f;fixture_begin(&f);fixture_commit(&f,NULL);
    nmo_mesh_state_t *state=NULL;
    nmo_object_id_t id=eng_create_mesh(f.engine,"Mesh",1,0,&state);ASSERT_TRUE(id!=0);
    eng_mesh_copy_t *m=eng_mesh_copy(f.engine,id);ASSERT_NOT_NULL(m);m->vertices[0].position.x=23;
    eng_mesh_vertices_moved(f.engine,m,false);
    nmo_object_id_t copy=copied(&f,id);ASSERT_TRUE(copy!=0);
    nmo_engine_mesh_t d={0};ASSERT_TRUE(nmo_engine_mesh(f.engine,copy,&d));ASSERT_NOT_NULL(d.vertices);
    float value=d.vertices[0].position.x;printf("COPY mesh x=%g expected=23\n",value);
    fixture_end(&f);ASSERT_FLOAT_EQ(23,value,0.00001f);
}
TEST(render_resource, texture_copy_keeps_live_surface) {
    engine_fixture_t f;fixture_begin(&f);
    nmo_object_id_t id=fixture_create(&f,NMO_CID_TEXTURE,"Texture");fixture_commit(&f,NULL);
    eng_texture_t *t=eng_texture(f.engine,id);ASSERT_NOT_NULL(t);ASSERT_TRUE(eng_texture_create(f.engine,t,2,2,0));
    eng_surface_t *s=eng_texture_surface(f.engine,t,0);ASSERT_NOT_NULL(s);s->rgba[0]=23;eng_texture_changed(f.engine,id);
    nmo_object_id_t copy=copied(&f,id);ASSERT_TRUE(copy!=0);
    nmo_engine_image_t image={0};bool image_ok=nmo_engine_texture_image(f.engine,copy,&image);
    int value=image_ok?image.rgba[0]:-1;printf("COPY texture image=%d red=%d expected=23\n",image_ok,value);
    fixture_end(&f);ASSERT_EQ(23,value);
}
TEST(render_resource, entity2d_copy_keeps_live_position) {
    engine_fixture_t f;fixture_begin(&f);
    nmo_object_id_t id=fixture_create(&f,NMO_CID_2DENTITY,"Quad");fixture_commit(&f,NULL);
    ASSERT_TRUE(eng_2d_set_position(f.engine,id,23,41,false,false,0));
    nmo_object_id_t copy=copied(&f,id);ASSERT_TRUE(copy!=0);
    eng_2d_t *q=eng_2d_entity(f.engine,copy);ASSERT_NOT_NULL(q);float value=q->rect.left;
    printf("COPY 2d x=%g expected=23\n",value);fixture_end(&f);ASSERT_FLOAT_EQ(23,value,0.00001f);
}
TEST(render_resource, object_copy_keeps_live_visibility) {
    engine_fixture_t f;fixture_begin(&f);fixture_commit(&f,NULL);eng_show(f.engine,f.owner_id,0);
    nmo_object_id_t copy=copied(&f,f.owner_id);ASSERT_TRUE(copy!=0);
    bool visible=nmo_engine_object_is_visible(f.engine,copy);printf("COPY visibility=%d expected=0\n",visible);
    fixture_end(&f);ASSERT_FALSE(visible);
}
TEST(render_resource, entity2d_state_restores_position) {
    engine_fixture_t f;fixture_begin(&f);
    nmo_object_id_t id=fixture_create(&f,NMO_CID_2DENTITY,"Quad");fixture_commit(&f,NULL);
    ASSERT_TRUE(eng_2d_set_position(f.engine,id,23,41,false,false,0));uint32_t state=eng_save_state(f.engine,id,0);
    ASSERT_TRUE(state!=0);ASSERT_TRUE(eng_2d_set_position(f.engine,id,91,41,false,false,0));ASSERT_TRUE(eng_read_state(f.engine,id,state));
    float value=eng_2d_entity(f.engine,id)->rect.left;printf("STATE 2d x=%g expected=23\n",value);
    fixture_end(&f);ASSERT_FLOAT_EQ(23,value,0.00001f);
}
TEST(render_resource, animation_state_restores_clock) {
    engine_fixture_t f;fixture_begin(&f);
    nmo_object_id_t id=fixture_create(&f,NMO_CID_ANIMATION,"Animation");fixture_commit(&f,NULL);
    ASSERT_TRUE(eng_animation_set_current_step(f.engine,id,0.25f));uint32_t state=eng_save_state(f.engine,id,0);
    ASSERT_TRUE(state!=0);ASSERT_TRUE(eng_animation_set_current_step(f.engine,id,0.75f));ASSERT_TRUE(eng_read_state(f.engine,id,state));
    float value=0;ASSERT_TRUE(eng_animation_current_step(f.engine,id,&value));printf("STATE animation step=%g expected=0.25\n",value);
    fixture_end(&f);ASSERT_FLOAT_EQ(0.25f,value,0.00001f);
}
TEST(render_resource, material_delete_clears_cached_texture) {
    engine_fixture_t f;fixture_begin(&f);
    nmo_object_id_t id=fixture_create(&f,NMO_CID_MATERIAL,"Material"),tex=fixture_create(&f,NMO_CID_TEXTURE,"Texture");fixture_commit(&f,NULL);
    eng_material_t *m=eng_material(f.engine,id);ASSERT_NOT_NULL(m);m->desc.texture=tex;nmo_engine_destroy_object(f.engine,tex);
    nmo_engine_material_t d;ASSERT_TRUE(nmo_engine_material(f.engine,id,&d));nmo_object_id_t value=d.texture;
    printf("DELETE texture material-ref=%u expected=0\n",value);fixture_end(&f);ASSERT_EQ(0,value);
}
TEST(render_resource, entity2d_copy_includes_children) {
    engine_fixture_t f;fixture_begin(&f);
    nmo_object_id_t id=fixture_create(&f,NMO_CID_2DENTITY,"Parent"),child=fixture_create(&f,NMO_CID_2DENTITY,"Child");fixture_commit(&f,NULL);
    ASSERT_TRUE(eng_2d_set_parent(f.engine,child,id));nmo_object_id_t copy=copied(&f,id);ASSERT_TRUE(copy!=0);
    eng_load_2d_entities(f.engine);int children=0;
    for(size_t i=0;i<f.engine->render.entities_2d.count;i++)if(f.engine->render.entities_2d.data[i].parent==copy)children++;
    printf("COPY 2d children=%d expected=1\n",children);fixture_end(&f);ASSERT_EQ(1,children);
}
TEST(render_resource, disabled_texture_dependency_keeps_original_reference) {
    engine_fixture_t f;fixture_begin(&f);
    nmo_object_id_t id=fixture_create(&f,NMO_CID_MATERIAL,"Material"),tex=fixture_create(&f,NMO_CID_TEXTURE,"Texture");
    ((nmo_material_state_t*)fixture_state(&f,id))->textures[0]=nmo_ref_from_id(tex);fixture_commit(&f,NULL);
    eng_dependencies_t deps={.flags=1};nmo_object_id_t roots[2]={id,tex},copies[2]={0,0};
    ASSERT_EQ(NMO_OK,eng_copy_objects(f.engine,roots,2,&deps,false,false,copies));ASSERT_TRUE(copies[0]&&copies[1]);
    nmo_engine_material_t d;ASSERT_TRUE(nmo_engine_material(f.engine,copies[0],&d));nmo_object_id_t value=d.texture;
    printf("REMAP texture old=%u copy=%u material-ref=%u expected-old\n",tex,copies[1],value);
    fixture_end(&f);ASSERT_EQ(tex,value);
}
TEST(render_resource, deleted_quad_reparents_surviving_child) {
    engine_fixture_t f;fixture_begin(&f);
    nmo_object_id_t root=fixture_create(&f,NMO_CID_2DENTITY,"Root"),parent=fixture_create(&f,NMO_CID_2DENTITY,"Parent"),child=fixture_create(&f,NMO_CID_2DENTITY,"Child");fixture_commit(&f,NULL);
    ASSERT_TRUE(eng_2d_set_parent(f.engine,parent,root));ASSERT_TRUE(eng_2d_set_parent(f.engine,child,parent));
    nmo_engine_destroy_object(f.engine,parent);nmo_object_id_t value=eng_2d_entity(f.engine,child)->parent;
    printf("DELETE 2d child-parent=%u expected=%u\n",value,root);fixture_end(&f);ASSERT_EQ(root,value);
}
TEST_MAIN_BEGIN()
REGISTER_TEST(render_resource,material_copy_keeps_live_diffuse);
REGISTER_TEST(render_resource,light_copy_keeps_live_range);
REGISTER_TEST(render_resource,mesh_copy_keeps_live_vertices);
REGISTER_TEST(render_resource,texture_copy_keeps_live_surface);
REGISTER_TEST(render_resource,entity2d_copy_keeps_live_position);
REGISTER_TEST(render_resource,object_copy_keeps_live_visibility);
REGISTER_TEST(render_resource,entity2d_state_restores_position);
REGISTER_TEST(render_resource,animation_state_restores_clock);
REGISTER_TEST(render_resource,material_delete_clears_cached_texture);
REGISTER_TEST(render_resource,entity2d_copy_includes_children);
REGISTER_TEST(render_resource,disabled_texture_dependency_keeps_original_reference);
REGISTER_TEST(render_resource,deleted_quad_reparents_surviving_child);
TEST_MAIN_END()

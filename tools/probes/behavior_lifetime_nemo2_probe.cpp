// NeMo2 baseline counterparts for behavior_lifetime_libnmo_probe.c.
#include "CKAll.h"
#include <cstdio>
#include <stdexcept>

static void require(bool ok,const char *s) { if(!ok) throw std::runtime_error(s); }
static int calls;
static int selected(const CKBehaviorContext &x) { ++calls; x.Behavior->ActivateInput(0,FALSE); return CKBR_OK; }
static CKBehavior *graph(CKContext *c,bool script=false) {
  auto *b=static_cast<CKBehavior*>(c->CreateObject(CKCID_BEHAVIOR));
  require(b!=nullptr,"create graph");b->UseGraph();
  if(script)b->SetType(CKBEHAVIORTYPE_SCRIPT);
  b->AddInput(const_cast<char*>("In"));b->AddOutput(const_cast<char*>("Out"));return b;
}
static CKBehavior *block(CKContext *c,CKBehavior *p) {
  auto *b=graph(c);b->UseFunction();b->SetFunction(selected);
  if(p)require(p->AddSubBehavior(b)==CK_OK,"add child");return b;
}
static CKBehaviorLink *link(CKContext *c,CKBehavior *g,CKBehaviorIO *s,CKBehaviorIO *t) {
  auto *l=static_cast<CKBehaviorLink*>(c->CreateObject(CKCID_BEHAVIORLINK));
  require(l!=nullptr,"create link");l->SetInBehaviorIO(s);l->SetOutBehaviorIO(t);
  l->SetInitialActivationDelay(0);l->SetActivationDelay(0);g->AddSubBehaviorLink(l);return l;
}
static void selected_copy(CKContext *c) {
  auto *b=block(c,nullptr);auto *copy=static_cast<CKBehavior*>(c->CopyObject(b));
  require(copy!=nullptr,"copy block");copy->Activate(TRUE,TRUE);copy->Execute(16);
  require(calls==1,"copy preserves selected function");
}
static void output_copy(CKContext *c) {
  auto *out=c->CreateCKParameterOut(nullptr,CKPGUID_FLOAT);
  auto *external=c->CreateCKParameterLocal(nullptr,CKPGUID_FLOAT);
  require(out&&external,"parameters");require(out->AddDestination(external)==CK_OK,"destination");
  float a=42,b=9;out->SetValue(&a);external->SetValue(&b);
  require(c->CopyObject(out)!=nullptr,"copy output");float actual=0;external->GetValue(&actual);
  require(actual==9,"copy must not republish external destination");
}
static void layout_copy(CKContext *c) {
  c->m_InterfaceMode=TRUE;
  auto *b=graph(c);auto *chunk=CreateCKStateChunk(0,nullptr);
  chunk->StartWrite();chunk->WriteIdentifier(0x12345678);chunk->WriteObject(b);chunk->CloseChunk();
  b->SetInterfaceChunk(chunk);auto *copy=static_cast<CKBehavior*>(c->CopyObject(b));
  require(copy!=nullptr,"copy graph");auto *copied=copy->GetInterfaceChunk();
  require(copied!=nullptr,"copied layout");copied->StartRead();require(copied->SeekIdentifier(0x12345678),"layout marker");
  require(copied->ReadObjectID()==copy->GetID(),"layout references copy");
}
static void deleted_identity(CKContext *c) {
  auto *o=c->CreateObject(CKCID_BEOBJECT);CK_ID id=o->GetID();
  require(c->DestroyObject(o)==CK_OK,"destroy object");require(c->GetObject(id)==nullptr,"destroyed identity resolves null");
}
static void deleted_input(CKContext *c) {
  auto *g=graph(c,true);auto *a=block(c,g);auto *io=a->GetInput(0);link(c,g,g->GetInput(0),io);
  require(c->DestroyObject(io)==CK_OK,"destroy IO");g->Activate(TRUE,TRUE);g->Execute(16);
  require(calls==0,"deleted input does not schedule child");
}
static void deleted_link(CKContext *c) {
  auto *g=graph(c,true);auto *a=block(c,g);auto *l=link(c,g,g->GetInput(0),a->GetInput(0));
  require(c->DestroyObject(l)==CK_OK,"destroy link");g->Activate(TRUE,TRUE);g->Execute(16);
  require(calls==0,"deleted link does not propagate");
}
static void unified_map(CKContext *c) {
  auto *a=static_cast<CKBeObject*>(c->CreateObject(CKCID_BEOBJECT));
  auto *b=static_cast<CKBeObject*>(c->CreateObject(CKCID_BEOBJECT));
  auto *s=graph(c,true);require(a->AddScript(s)==CK_OK,"add script");
  auto *p=s->CreateLocalParameter(nullptr,CKPGUID_BEOBJECT);CK_ID id=b->GetID();p->SetValue(&id);
  XObjectArray originals;originals.PushBack(a->GetID());originals.PushBack(id);
  const XObjectArray &copies=c->CopyObjects(originals);
  require(copies.Size()==2&&copies[0]&&copies[1],"two copied roots");
  auto *ac=static_cast<CKBeObject*>(c->GetObject(copies[0]));CK_ID actual=0;
  ac->GetScript(0)->GetLocalParameterValue(0,&actual);
  require(actual==copies[1],"all roots use one remap");
}
static CKDependencies group_dependencies() {
  CKDependencies d;CKCopyDefaultClassDependencies(d,CK_DEPENDENCIES_DELETE);
  d.m_Flags=CK_DEPENDENCIES_CUSTOM;d.ModifyOptions(CKCID_GROUP,1,0);return d;
}
static void deferred_dependencies(CKContext *c) {
  auto *g=static_cast<CKGroup*>(c->CreateObject(CKCID_GROUP));
  auto *b=static_cast<CKBeObject*>(c->CreateObject(CKCID_BEOBJECT));CK_ID id=b->GetID();
  CKDependencies deps=group_dependencies();
  c->m_DeferDestroyObjects=TRUE;c->DestroyObject(g,0,&deps);g->AddObject(b);c->m_DeferDestroyObjects=FALSE;
  c->m_ObjectManager->PostProcess();require(c->GetObject(id)==nullptr,"postprocess sees late dependency");
}
static void dynamic_boundary(CKContext *c) {
  auto *g=static_cast<CKGroup*>(c->CreateObject(CKCID_GROUP,nullptr,CK_OBJECTCREATION_DYNAMIC));
  auto *b=static_cast<CKBeObject*>(c->CreateObject(CKCID_BEOBJECT));CK_ID id=b->GetID();
  require(g->IsDynamic()&&!b->IsDynamic(),"dynamic/static setup");g->AddObject(b);CKDependencies deps=group_dependencies();
  c->DestroyObject(g,0,&deps);require(c->GetObject(id)==b,"static dependency survives dynamic root");
}
static void live_scripts(CKContext *c) {
  auto *a=static_cast<CKBeObject*>(c->CreateObject(CKCID_BEOBJECT));
  auto *b=static_cast<CKBeObject*>(c->CreateObject(CKCID_BEOBJECT));
  auto *first=graph(c,true),*moved=graph(c,true);a->AddScript(first);b->AddScript(moved);
  b->RemoveScript(moved->GetID());require(a->AddScript(moved)==CK_OK,"move script");
  auto *copy=static_cast<CKBeObject*>(c->CopyObject(a));require(copy&&copy->GetScriptCount()==2,"copy live script collection");
}
static int emit(const CKBehaviorContext &x) {
  x.Behavior->ActivateInput(0,FALSE);x.Behavior->ActivateOutput(0,TRUE);return CKBR_OK;
}
static void copied_pending_link(CKContext *c) {
  auto *g=graph(c);auto *a=block(c,g);a->SetFunction(emit);
  link(c,g,g->GetInput(0),a->GetInput(0));
  auto *delayed=link(c,g,a->GetOutput(0),g->GetOutput(0));
  delayed->SetInitialActivationDelay(3);delayed->SetActivationDelay(3);
  g->ActivateInput(0,TRUE);g->Execute(16);
  require(delayed->GetActivationDelay()==2&&delayed->IsActivationPending(),"original pending delay two");
  auto *copy=static_cast<CKBehavior*>(c->CopyObject(g));require(copy!=nullptr,"copy pending graph");
  auto *copied=copy->GetSubBehaviorLink(1);require(copied!=nullptr,"copied delayed link");
  require(copied->GetActivationDelay()==2&&!copied->IsActivationPending(),"copy keeps countdown but clears pending flag");
  copy->ActivateInput(0,TRUE);copy->Execute(16);
  std::printf("COPY_PENDING native remaining=%d output=%d\n",copied->GetActivationDelay(),copy->IsOutputActive(0)!=FALSE);
  require(copied->GetActivationDelay()==0&&copy->IsOutputActive(0),"duplicated pending entry decrements twice");
}
int main() {
  require(CKStartUp()==CK_OK,"startup");
  struct Case{const char *name;void(*run)(CKContext*);}cases[]={
    {"selected_function_copy",selected_copy},{"output_copy_no_external_publish",output_copy},
    {"layout_reference_remap",layout_copy},{"deleted_identity",deleted_identity},
    {"deleted_input",deleted_input},{"deleted_link",deleted_link},{"unified_copy_map",unified_map},
    {"deferred_dependency_time",deferred_dependencies},{"dynamic_static_boundary",dynamic_boundary},
    {"live_script_collection",live_scripts},
    {"copied_pending_link_retrigger",copied_pending_link},
  };
  int failed=0;
  for(auto &test:cases){CKContext *c=nullptr;calls=0;try{
    require(CKCreateContext(&c,nullptr,0,0)==CK_OK,"create context");test.run(c);std::printf("PASS %s\n",test.name);
  }catch(const std::exception &e){++failed;std::printf("FAIL %s: %s\n",test.name,e.what());}
  if(c)CKCloseContext(c);}
  CKShutdown();std::printf("%d passed, %d failed\n",int(sizeof(cases)/sizeof(*cases))-failed,failed);return failed!=0;
}

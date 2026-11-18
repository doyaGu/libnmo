// CPU object contracts from the pinned NeMo2 RenderEngine; no rasterizer/device required.
#include "CKAll.h"
#include "RCKRenderObject.h"
#include "RCK3dEntity.h"
#include "RCK2dEntity.h"
#include "RCKMaterial.h"
#include "RCKMesh.h"
#include "RCKTexture.h"
#include "RCKLight.h"
#include "RCKAnimation.h"
#include "RCKRenderManager.h"
#include <cstdio>
#include <stdexcept>

extern void SetProcessorSpecific_FunctionsPtr();
static void require(bool ok,const char *why){if(!ok)throw std::runtime_error(why);}
template<class T>static T *object(CKContext*c,CK_CLASSID cid){auto*p=static_cast<T*>(c->CreateObject(cid));require(p!=nullptr,"create");return p;}
static void material_copy(CKContext*c){auto*m=object<CKMaterial>(c,CKCID_MATERIAL);m->SetDiffuse(VxColor(.125f,.2f,.3f,1.0f));auto*d=static_cast<CKMaterial*>(c->CopyObject(m));require(d&&d->GetDiffuse().r==.125f,"live diffuse copy");}
static void light_copy(CKContext*c){auto*m=object<CKLight>(c,CKCID_LIGHT);m->SetRange(123);auto*d=static_cast<CKLight*>(c->CopyObject(m));require(d&&d->GetRange()==123,"live light copy");}
static void mesh_copy(CKContext*c){auto*m=object<CKMesh>(c,CKCID_MESH);require(m->SetVertexCount(1),"vertex count");VxVector p(23,0,0);m->SetVertexPosition(0,&p);auto*d=static_cast<CKMesh*>(c->CopyObject(m));require(d!=nullptr,"mesh copy");VxVector q;d->GetVertexPosition(0,&q);require(q.x==23,"live vertex copy");}
static void texture_copy(CKContext*c){auto*m=object<CKTexture>(c,CKCID_TEXTURE);require(m->CreateImage(2,2,32,0),"image");auto*p=m->LockSurfacePtr(0);require(p!=nullptr,"surface");p[0]=23;m->ReleaseSurfacePtr(0);auto*d=static_cast<CKTexture*>(c->CopyObject(m));require(d!=nullptr,"texture copy");auto*q=d->LockSurfacePtr(0);require(q&&q[0]==23,"live surface copy");d->ReleaseSurfacePtr(0);}
static void quad_copy(CKContext*c){auto*m=object<CK2dEntity>(c,CKCID_2DENTITY);m->SetPosition(Vx2DVector(23,41));auto*d=static_cast<CK2dEntity*>(c->CopyObject(m));require(d!=nullptr,"2d copy");Vx2DVector q;require(d->GetPosition(q)==CK_OK&&q.x==23,"live 2d copy");}
static void visibility_copy(CKContext*c){auto*m=object<CK3dEntity>(c,CKCID_3DENTITY);m->Show(CKHIDE);auto*d=c->CopyObject(m);require(d&&!d->IsVisible(),"copy live visibility");}
static void quad_state(CKContext*c){auto*m=object<CK2dEntity>(c,CKCID_2DENTITY);m->SetPosition(Vx2DVector(23,41));auto*s=CKSaveObjectState(m);require(s!=nullptr,"2d state");m->SetPosition(Vx2DVector(91,41));require(CKReadObjectState(m,s)==CK_OK,"2d restore");DeleteCKStateChunk(s);Vx2DVector q;require(m->GetPosition(q)==CK_OK&&q.x==23,"2d state position");}
static void animation_state(CKContext*c){auto*m=object<CKAnimation>(c,CKCID_ANIMATION);m->SetStep(.25f);auto*s=CKSaveObjectState(m);require(s!=nullptr,"animation state");m->SetStep(.75f);require(CKReadObjectState(m,s)==CK_OK,"animation restore");DeleteCKStateChunk(s);require(m->GetStep()==.25f,"state step");}
static void texture_deleted(CKContext*c){auto*m=object<CKMaterial>(c,CKCID_MATERIAL);auto*t=object<CKTexture>(c,CKCID_TEXTURE);m->SetTexture(0,t);require(c->DestroyObject(t)==CK_OK,"destroy texture");require(m->GetTexture()==nullptr,"clear deleted texture");}
static void quad_children(CKContext*c){auto*m=object<CK2dEntity>(c,CKCID_2DENTITY);auto*child=object<CK2dEntity>(c,CKCID_2DENTITY);child->SetParent(m);auto*d=static_cast<CK2dEntity*>(c->CopyObject(m));require(d&&d->GetChildrenCount()==1,"copy 2d child");}
static void disabled_texture_dependency(CKContext*c){auto*m=object<CKMaterial>(c,CKCID_MATERIAL);auto*t=object<CKTexture>(c,CKCID_TEXTURE);m->SetTexture(0,t);CKDependencies deps;deps.m_Flags=CK_DEPENDENCIES_NONE;XObjectArray roots;roots.PushBack(m->GetID());roots.PushBack(t->GetID());const auto&copies=c->CopyObjects(roots,&deps);require(copies.Size()==2&&copies[0]&&copies[1],"copy explicit roots");auto*d=static_cast<CKMaterial*>(c->GetObject(copies[0]));require(d->GetTexture()==t,"mask zero retains original texture");}
static void deleted_quad_parent(CKContext*c){auto*root=object<CK2dEntity>(c,CKCID_2DENTITY);auto*parent=object<CK2dEntity>(c,CKCID_2DENTITY);auto*child=object<CK2dEntity>(c,CKCID_2DENTITY);parent->SetParent(root);child->SetParent(parent);require(c->DestroyObject(parent)==CK_OK,"delete middle quad");require(child->GetParent()==root,"surviving child reparented");}
int main(){SetProcessorSpecific_FunctionsPtr();require(CKStartUp()==CK_OK,"startup");
    CKCLASSREGISTERCID(RCKRenderObject,CKCID_BEOBJECT);CKCLASSREGISTERCID(RCK3dEntity,CKCID_RENDEROBJECT);
    CKCLASSREGISTERCID(RCK2dEntity,CKCID_BEOBJECT);CKCLASSREGISTERCID(RCKMaterial,CKCID_BEOBJECT);
    CKCLASSREGISTERCID(RCKMesh,CKCID_BEOBJECT);CKCLASSREGISTERCID(RCKTexture,CKCID_BEOBJECT);
    CKCLASSREGISTERCID(RCKLight,CKCID_3DENTITY);CKCLASSREGISTERCID(RCKAnimation,CKCID_SCENEOBJECT);CKBuildClassHierarchyTable();
    struct Case{const char*name;void(*run)(CKContext*);}cases[]={
        {"material_copy_keeps_live_diffuse",material_copy},{"light_copy_keeps_live_range",light_copy},
        {"mesh_copy_keeps_live_vertices",mesh_copy},{"texture_copy_keeps_live_surface",texture_copy},
        {"entity2d_copy_keeps_live_position",quad_copy},{"object_copy_keeps_live_visibility",visibility_copy},
        {"entity2d_state_restores_position",quad_state},{"animation_state_restores_clock",animation_state},
        {"material_delete_clears_cached_texture",texture_deleted},{"entity2d_copy_includes_children",quad_children},
        {"disabled_texture_dependency_keeps_original_reference",disabled_texture_dependency},{"deleted_quad_reparents_surviving_child",deleted_quad_parent}};
    int failed=0;for(auto&t:cases){CKContext*c=nullptr;try{require(CKCreateContext(&c,nullptr,0,0)==CK_OK,"context");new RCKRenderManager(c);t.run(c);std::printf("PASS %s\n",t.name);}catch(const std::exception&e){failed++;std::printf("FAIL %s: %s\n",t.name,e.what());}if(c)CKCloseContext(c);}
    CKShutdown();std::printf("%d passed, %d failed\n",int(sizeof(cases)/sizeof(*cases))-failed,failed);return failed!=0;}

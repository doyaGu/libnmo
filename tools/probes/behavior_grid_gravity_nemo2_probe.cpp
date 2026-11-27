// CPU contracts of pinned NeMo2 actual BB/RenderEngine/GridManager implementations.
// No rasterizer, window, PCM decoder or sound device is opened.
#include "CKAll.h"
#include "RCKRenderObject.h"
#include "RCK3dEntity.h"
#include "RCKMaterial.h"
#include "RCKMesh.h"
#include "RCKTexture.h"
#include "RCKGrid.h"
#include "RCKLayer.h"
#include "RCKRenderManager.h"
#include "GridManager.h"
#include <cmath>
#include <cstdio>
#include <stdexcept>
extern void SetProcessorSpecific_FunctionsPtr();
extern int SpeedOMeter(const CKBehaviorContext&);
extern int ProximityVolumeControl(const CKBehaviorContext&);
extern int TextureSine(const CKBehaviorContext&);
static void require(bool v,const char*s){if(!v)throw std::runtime_error(s);}
class Recorder:public CKSoundManager {
public:
 CKListenerSettings listener; CKWaveSound3DSettings spatial;
 Recorder(CKContext*c):CKSoundManager(c,const_cast<char*>("Recorder")){c->RegisterNewManager(this);}
 CK_SOUNDMANAGER_CAPS GetCaps()override{return CK_SOUNDMANAGER_ALL;}
 void*CreateSource(CK_WAVESOUND_TYPE,CKWaveFormat*,CKDWORD,CKBOOL)override{return nullptr;}
 void*DuplicateSource(void*)override{return nullptr;} void ReleaseSource(void*)override{}
 void Play(CKWaveSound*,void*,CKBOOL)override{} void Pause(CKWaveSound*,void*)override{}
 void SetPlayPosition(void*,int)override{} int GetPlayPosition(void*)override{return 0;}
 CKBOOL IsPlaying(void*)override{return FALSE;}
 CKERROR SetWaveFormat(void*,CKWaveFormat&)override{return CK_OK;} CKERROR GetWaveFormat(void*,CKWaveFormat&)override{return CK_OK;}
 int GetWaveSize(void*)override{return 0;}
 CKERROR Lock(void*,CKDWORD,CKDWORD,void**,CKDWORD*,void**,CKDWORD*,CK_WAVESOUND_LOCKMODE)override{return CK_OK;}
 CKERROR Unlock(void*,void*,CKDWORD,void*,CKDWORD)override{return CK_OK;}
 void SetType(void*,CK_WAVESOUND_TYPE)override{} CK_WAVESOUND_TYPE GetType(void*)override{return CK_WAVESOUND_BACKGROUND;}
 void UpdateSettings(void*,CK_SOUNDMANAGER_CAPS,CKWaveSoundSettings&,CKBOOL)override{}
 void Update3DSettings(void*,CK_SOUNDMANAGER_CAPS,CKWaveSound3DSettings&s,CKBOOL set)override{if(set)spatial=s;}
 void UpdateListenerSettings(CK_SOUNDMANAGER_CAPS mask,CKListenerSettings&s,CKBOOL set)override{if(set){if(mask&CK_LISTENERSETTINGS_GAIN)listener.m_GlobalGain=s.m_GlobalGain;if(mask&CK_LISTENERSETTINGS_ROLLOFF)listener.m_RollOff=s.m_RollOff;}}
 CKBOOL IsInitialized()override{return TRUE;}
 void InternalPause(void*)override{} void InternalPlay(void*,CKBOOL)override{}
};

template<class T>static T*object(CKContext*c,CK_CLASSID id){auto*p=static_cast<T*>(c->CreateObject(id));require(p,"object");return p;}
static CKBehavior*block(CKContext*c,int(*fn)(const CKBehaviorContext&),CKBeObject*owner=nullptr){auto*b=object<CKBehavior>(c,CKCID_BEHAVIOR);b->UseFunction();b->SetFunction(fn);b->AddInput(const_cast<char*>("In"));b->AddOutput(const_cast<char*>("Out"));if(owner)require(b->SetOwner(owner,FALSE)==CK_OK,"owner");return b;}
static void pin(CKBehavior*b,CKGUID type,const void*value,int size=0){auto*p=b->CreateInputParameter(const_cast<char*>("p"),type);auto*l=b->CreateLocalParameter(const_cast<char*>("pin-value"),type);require(p&&l,"pin");require(l->SetValue(value,size)==CK_OK,"pin value");p->SetDirectSource(l);}
// Keep local indexes explicit: BB GetLocalParameterValue indexes include pin sources.
static CKParameterLocal*local(CKBehavior*b,CKGUID t,const void*v,int size=0){auto*l=b->CreateLocalParameter(const_cast<char*>("local"),t);require(l&&l->SetValue(v,size)==CK_OK,"local");return l;}
static void speed_zero_delta(CKContext*c){auto*e=object<CK3dEntity>(c,CKCID_3DENTITY);VxVector pos(1,0,0),last(0,0,0);e->SetPosition(&pos);auto*b=block(c,SpeedOMeter,e);int relative=0,frames=1;local(b,CKPGUID_VECTOR,&last);local(b,CKPGUID_BOOL,&relative);local(b,CKPGUID_INT,&frames);b->CreateOutputParameter(const_cast<char*>("speed"),CKPGUID_FLOAT);b->ActivateInput(0);require(b->Execute(0)==CKBR_OK,"speed result");float speed=0;b->GetOutputParameterValue(0,&speed);require(speed==1000,"zero delta uses 1ms");}
static void speed_zero_range(CKContext*c){auto*e=object<CK3dEntity>(c,CKCID_3DENTITY);VxVector last(0,0,0);auto*b=block(c,SpeedOMeter,e);int relative=1,frames=1;local(b,CKPGUID_VECTOR,&last);local(b,CKPGUID_BOOL,&relative);local(b,CKPGUID_INT,&frames);float zero=0;pin(b,CKPGUID_FLOAT,&zero);pin(b,CKPGUID_FLOAT,&zero);b->CreateOutputParameter(const_cast<char*>("absolute"),CKPGUID_FLOAT);b->CreateOutputParameter(const_cast<char*>("relative"),CKPGUID_FLOAT);b->ActivateInput(0);b->Execute(16);float ratio=-1;b->GetOutputParameterValue(1,&ratio);require(ratio==0,"zero range gives 0");}
static void proximity_zero_range(CKContext*c){new Recorder(c);auto*a=object<CK3dEntity>(c,CKCID_3DENTITY);auto*d=object<CK3dEntity>(c,CKCID_3DENTITY);VxVector pos(2,0,0);d->SetPosition(&pos);auto*w=object<CKWaveSound>(c,CKCID_WAVESOUND);auto*b=block(c,ProximityVolumeControl);int on=0;local(b,CKPGUID_BOOL,&on);CK_ID aid=a->GetID(),did=d->GetID(),wid=w->GetID();pin(b,CKPGUID_3DENTITY,&aid);pin(b,CKPGUID_3DENTITY,&did);float radius=2;pin(b,CKPGUID_FLOAT,&radius);pin(b,CKPGUID_FLOAT,&radius);pin(b,CKPGUID_WAVESOUND,&wid);b->AddOutput(const_cast<char*>("Off"));b->ActivateInput(0);require(b->Execute(16)==CKBR_ACTIVATENEXTFRAME,"proximity wait");require(w->GetGain()==1,"equal range inclusive near boundary");}
static void texture_negative_wrap(CKContext*c){auto*m=object<CKMesh>(c,CKCID_MESH);require(m->SetVertexCount(1),"vertex");m->SetVertexTextureCoordinates(0,.2f,.3f);auto*b=block(c,TextureSine,m);VxUV uv;uv.u=.2f;uv.v=.3f;float time=7;local(b,CKPGUID_VOIDBUF,&uv,sizeof(uv));local(b,CKPGUID_FLOAT,&time);float amplitude=.1f,velocity=-1;int channel=-1;pin(b,CKPGUID_FLOAT,&amplitude);pin(b,CKPGUID_FLOAT,&amplitude);pin(b,CKPGUID_FLOAT,&velocity);pin(b,CKPGUID_INT,&channel);CKBehaviorContext activation{};activation.Behavior=b;b->ActivateInput(0);require(TextureSine(activation)==CKBR_OK,"texture result");float after=0;require(b->GetLocalParameterValue(1,&after)==CK_OK,"result time");std::printf("texture_negative_wrap=%g\n",after);require(std::fabs(after-(7+2*PI))<1e-5f,"negative time product follows fabs wrap");}
static void grid_state(CKContext*c){auto*g=object<CKGrid>(c,CKCID_GRID);g->Show(CKHIDE);g->SetDimensions(2,2,2,2);auto*l=g->AddLayer(1);require(l,"layer");int initial=11,changed=22;l->SetValue(0,0,&initial);g->SetGridPriority(7);auto*s=CKSaveObjectState(g,CK_STATESAVE_GRIDONLY|CK_STATESAVE_LAYERDATA);require(s,"grid state");g->SetGridPriority(9);l->SetValue(0,0,&changed);require(CKReadObjectState(g,s)==CK_OK,"grid restore");DeleteCKStateChunk(s);int value=0;l->GetValue(0,0,&value);require(g->GetGridPriority()==7&&value==11,"grid and nested layer restore");}
static void grid_live_copy(CKContext*c){auto*g=object<CKGrid>(c,CKCID_GRID);g->Show(CKHIDE);g->SetDimensions(2,2,2,2);auto*l=g->AddLayer(1);require(l,"layer");int changed=23;l->SetValue(0,0,&changed);g->SetGridPriority(17);XObjectArray roots;roots.PushBack(g->GetID());roots.PushBack(l->GetID());const auto&copies=c->CopyObjects(roots);require(copies.Size()==2,"copies");auto*d=static_cast<CKGrid*>(c->GetObject(copies[0]));auto*dl=static_cast<CKLayer*>(c->GetObject(copies[1]));require(d&&dl,"copied grid/layer");int value=0;dl->GetValue(0,0,&value);require(d->GetGridPriority()==17&&value==23,"copy runtime grid cells");}
int main(){SetProcessorSpecific_FunctionsPtr();require(CKStartUp()==CK_OK,"startup");CKCLASSREGISTERCID(RCKRenderObject,CKCID_BEOBJECT);CKCLASSREGISTERCID(RCK3dEntity,CKCID_RENDEROBJECT);CKCLASSREGISTERCID(RCKMaterial,CKCID_BEOBJECT);CKCLASSREGISTERCID(RCKMesh,CKCID_BEOBJECT);CKCLASSREGISTERCID(RCKTexture,CKCID_BEOBJECT);CKCLASSREGISTERCID(RCKGrid,CKCID_3DENTITY);CKCLASSREGISTERCID(RCKLayer,CKCID_OBJECT);CKBuildClassHierarchyTable();struct Case{const char*name;void(*run)(CKContext*);}cases[]={{"speed_zero_delta",speed_zero_delta},{"speed_zero_range",speed_zero_range},{"proximity_zero_range",proximity_zero_range},{"texture_negative_wrap",texture_negative_wrap},{"grid_nested_state",grid_state},{"grid_live_copy",grid_live_copy}};int failed=0;for(auto&t:cases){CKContext*c=nullptr;try{require(CKCreateContext(&c,nullptr,0,0)==CK_OK,"context");new RCKRenderManager(c);auto*gm=new GridManager(c);require(gm->OnCKInit()==CK_OK,"grid init");t.run(c);std::printf("PASS %s\n",t.name);}catch(const std::exception&e){++failed;std::printf("FAIL %s: %s\n",t.name,e.what());}if(c)CKCloseContext(c);}CKShutdown();std::printf("%d passed, %d failed\n",6-failed,failed);return failed!=0;}

// Sound BB/core audit with the pinned NeMo2 implementation and a recording
// CKSoundManager. No SDL audio device is opened; these are API/IO assertions,
// not tests of decoded PCM, 3D mixer output or hardware timing.
#include "CKAll.h"
#include <cstdio>
#include <stdexcept>
#include <cmath>
extern int FadeIn(const CKBehaviorContext &);
extern int FadeOut(const CKBehaviorContext &);
extern int SoundManagerSetup(const CKBehaviorContext &);
extern int SetListener(const CKBehaviorContext &);
extern int ListenerProperties(const CKBehaviorContext &);
extern int DoPlaySoundInstance(const CKBehaviorContext &);
extern void PositionSource(CKSoundManager*,CKSOUNDHANDLE,CK3dEntity*,VxVector&,VxVector&,VxVector&,float);
static void require(bool v,const char *s){if(!v)throw std::runtime_error(s);}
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
static CKBehavior*block(CKContext*c,int(*fn)(const CKBehaviorContext&)){
 auto*b=static_cast<CKBehavior*>(c->CreateObject(CKCID_BEHAVIOR));require(b,"block");b->UseFunction();b->SetFunction(fn);b->AddInput(const_cast<char*>("In"));b->AddOutput(const_cast<char*>("Out"));return b;
}
static void pin(CKBehavior*b,CKGUID t,const void*v){auto*p=b->CreateInputParameter(const_cast<char*>("p"),t);auto*l=b->CreateLocalParameter(const_cast<char*>("v"),t);require(p&&l,"param");l->SetValue(v);p->SetDirectSource(l);}
static void fade_zero(CKContext*c){auto*r=new Recorder(c);auto*b=block(c,FadeIn);int d=0;pin(b,CKPGUID_INT,&d);b->CreateOutputParameter(const_cast<char*>("Elapsed"),CKPGUID_FLOAT);b->ActivateInput(0);int result=b->Execute(16);require(result==CKBR_OK&&b->IsOutputActive(0)&&r->listener.m_GlobalGain==1,"zero fade completes immediately");}
static void fade_negative(CKContext*c){auto*r=new Recorder(c);auto*b=block(c,FadeOut);int d=-1;pin(b,CKPGUID_INT,&d);b->CreateOutputParameter(const_cast<char*>("Elapsed"),CKPGUID_FLOAT);b->ActivateInput(0);int result=b->Execute(16);require(result==CKBR_OK&&b->IsOutputActive(0)&&r->listener.m_GlobalGain==0,"negative fade clamps and completes");}
static void rolloff(CKContext*c){auto*r=new Recorder(c);auto*b=block(c,SoundManagerSetup);for(float v:{1.f,2.f,1.f,1.f,1.f})pin(b,CKPGUID_FLOAT,&v);b->ActivateInput(0);b->Execute(16);require(r->listener.m_RollOff==2,"setup writes rolloff");}
static void velocity(CKContext*c){auto*r=new Recorder(c);VxVector pos(1,0,0),dir(0,0,2),old(0,0,0);PositionSource(r,nullptr,nullptr,pos,dir,old,100);require(std::fabs(r->spatial.m_Velocity.x-10)<1e-6&&r->spatial.m_OrientationDir.z==1,"velocity divides by seconds and direction normalizes");}
static void missing_manager(CKContext *c)
{
    auto *recorder = new Recorder(c);
    recorder->listener.m_GlobalGain = 0.25f;
    c->ActivateManager(recorder, FALSE);
    require(c->GetManagerByGuid(SOUND_MANAGER_GUID) == nullptr, "inactive manager is absent");
    int (*const controls[])(const CKBehaviorContext &) = {
        FadeIn, FadeOut, SoundManagerSetup, SetListener, ListenerProperties
    };
    for (auto control : controls) {
        auto *b = block(c, control);
        int delay = 10;
        if (control == FadeIn || control == FadeOut) pin(b, CKPGUID_INT, &delay);
        auto *parameter = b->CreateOutputParameter(const_cast<char *>("Sentinel"), CKPGUID_FLOAT);
        float sentinel = 73.0f;
        parameter->SetValue(&sentinel);
        b->ActivateInput(0);
        require(b->Execute(16.0f) == CKBR_OK, "missing manager returns OK");
        require(b->IsInputActive(0) && !b->IsOutputActive(0), "sound control preserves IO");
        b->ActivateInput(0, FALSE);
        b->ActivateOutput(0);
        require(b->Execute(16.0f) == CKBR_OK, "continuation returns OK");
        require(!b->IsInputActive(0) && b->IsOutputActive(0), "existing output pulse is retained");
        float value = 0.0f;
        parameter->GetValue(&value);
        require(value == sentinel, "sound control preserves output value");
    }
    auto *wave = static_cast<CKWaveSound *>(c->CreateObject(CKCID_WAVESOUND));
    require(wave != nullptr, "wave without manager");
    auto *instance = block(c, DoPlaySoundInstance);
    require(instance->SetOwner(wave, FALSE) == CK_OK, "instance target");
    instance->ActivateInput(0);
    require(instance->Execute(16.0f) == CKBR_OK, "instance succeeds without manager");
    require(!instance->IsInputActive(0) && instance->IsOutputActive(0), "instance still passes the pulse");
    c->ActivateManager(recorder, TRUE);
    require(recorder->listener.m_GlobalGain == 0.25f, "existing listener gain is retained");
}
int main(){require(CKStartUp()==CK_OK,"startup");struct Case{const char*name;void(*run)(CKContext*);}cases[]={{"fade_zero",fade_zero},{"fade_negative",fade_negative},{"rolloff",rolloff},{"velocity",velocity},{"missing_manager",missing_manager}};int failed=0;for(auto&t:cases){CKContext*c=nullptr;try{require(CKCreateContext(&c,nullptr,0,0)==CK_OK,"context");t.run(c);std::printf("PASS %s\n",t.name);}catch(const std::exception&e){++failed;std::printf("FAIL %s: %s\n",t.name,e.what());}if(c)CKCloseContext(c);}CKShutdown();std::printf("%d passed, %d failed\n",5-failed,failed);return failed!=0;}

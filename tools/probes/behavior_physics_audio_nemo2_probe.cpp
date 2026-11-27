// Sound BB/core audit with the pinned NeMo2 implementation and a recording
// CKSoundManager. No SDL audio device is opened; these are API/IO assertions,
// not tests of decoded PCM, 3D mixer output or hardware timing.
#include "CKAll.h"
#ifdef NMO_PROBE_SOUND_ENTITY
#include "RCK3dEntity.h"
#include "RCKRenderManager.h"
#include "RCKRenderObject.h"
extern void SetProcessorSpecific_FunctionsPtr();
#endif
#include <cstdio>
#include <stdexcept>
#include <cmath>
#include <string>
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
 static std::string calls;
 char label;
 CKERROR registration;
 CK_SOUNDMANAGER_CAPS listener_mask = {};
 int listener_updates = 0;
 int listener_changes = 0;
 int listener_reads = 0;
 int instance_updates = 0;
 float instance_gain = 0;
 void *instance_handle = nullptr;
 bool create_source = false;
 char source_token = 0;
 int tone_updates = 0;
 float tone = 0;
 Recorder(CKContext*c, char label = 0):CKSoundManager(c,const_cast<char*>("Recorder")),
     label(label), registration(c->RegisterNewManager(this)) {}
 CKERROR OnCKInit()override{return record(label);}
 CKERROR OnCKEnd()override{return record(label + ('a' - 'A'));}
 void SetListener(CK3dEntity *entity)override{
     ++listener_changes;
     CKSoundManager::SetListener(entity);
 }
 CK3dEntity *GetListener()override{
     ++listener_reads;
     return CKSoundManager::GetListener();
 }
 CKERROR record(char event){
     if(label) calls += m_Context->GetManagerByGuid(SOUND_MANAGER_GUID) == this ? event : '?';
     return CK_OK;
 }
 CK_SOUNDMANAGER_CAPS GetCaps()override{return CK_SOUNDMANAGER_ALL;}
 void*CreateSource(CK_WAVESOUND_TYPE,CKWaveFormat*,CKDWORD,CKBOOL)override{
     return create_source ? &source_token : nullptr;
 }
 void*DuplicateSource(void*)override{return nullptr;} void ReleaseSource(void*)override{}
 void Play(CKWaveSound*,void*,CKBOOL)override{} void Pause(CKWaveSound*,void*)override{}
 void SetPlayPosition(void*,int)override{} int GetPlayPosition(void*)override{return 0;}
 CKBOOL IsPlaying(void*)override{return FALSE;}
 CKERROR SetWaveFormat(void*,CKWaveFormat&)override{return CK_OK;} CKERROR GetWaveFormat(void*,CKWaveFormat&)override{return CK_OK;}
 int GetWaveSize(void*)override{return 0;}
 CKERROR Lock(void*,CKDWORD,CKDWORD,void**,CKDWORD*,void**,CKDWORD*,CK_WAVESOUND_LOCKMODE)override{return CK_OK;}
 CKERROR Unlock(void*,void*,CKDWORD,void*,CKDWORD)override{return CK_OK;}
 void SetType(void*,CK_WAVESOUND_TYPE)override{} CK_WAVESOUND_TYPE GetType(void*)override{return CK_WAVESOUND_BACKGROUND;}
 void UpdateSettings(void* handle,CK_SOUNDMANAGER_CAPS mask,CKWaveSoundSettings&s,CKBOOL set)override{
     if(set && mask == CK_WAVESOUND_SETTINGS_EQUALIZATION && handle == &source_token) {
         ++tone_updates;
         tone = s.m_Eq;
     }
     if(set && (mask & CK_WAVESOUND_SETTINGS_GAIN)){
         instance_updates++;
         instance_handle = handle;
         instance_gain = s.m_Gain;
     }
 }
 void Update3DSettings(void*,CK_SOUNDMANAGER_CAPS,CKWaveSound3DSettings&s,CKBOOL set)override{if(set)spatial=s;}
 void UpdateListenerSettings(CK_SOUNDMANAGER_CAPS mask,CKListenerSettings&s,CKBOOL set)override{
     if(!set) return;
     ++listener_updates;
     listener_mask = mask;
     if(mask&CK_LISTENERSETTINGS_GAIN) listener.m_GlobalGain=s.m_GlobalGain;
     if(mask&CK_LISTENERSETTINGS_ROLLOFF) listener.m_RollOff=s.m_RollOff;
     if(mask&CK_LISTENERSETTINGS_DOPPLER) listener.m_DopplerFactor=s.m_DopplerFactor;
     if(mask&CK_LISTENERSETTINGS_DISTANCE) listener.m_DistanceFactor=s.m_DistanceFactor;
 }
 CKBOOL IsInitialized()override{return TRUE;}
 void InternalPause(void*)override{} void InternalPlay(void*,CKBOOL)override{}
};
std::string Recorder::calls;
static CKBehavior*block(CKContext*c,int(*fn)(const CKBehaviorContext&)){
 auto*b=static_cast<CKBehavior*>(c->CreateObject(CKCID_BEHAVIOR));require(b,"block");b->UseFunction();b->SetFunction(fn);b->AddInput(const_cast<char*>("In"));b->AddOutput(const_cast<char*>("Out"));return b;
}
static void pin(CKBehavior*b,CKGUID t,const void*v){auto*p=b->CreateInputParameter(const_cast<char*>("p"),t);auto*l=b->CreateLocalParameter(const_cast<char*>("v"),t);require(p&&l,"param");l->SetValue(v);p->SetDirectSource(l);}
static void fade_zero(CKContext*c){auto*r=new Recorder(c);auto*b=block(c,FadeIn);int d=0;pin(b,CKPGUID_INT,&d);b->CreateOutputParameter(const_cast<char*>("Elapsed"),CKPGUID_FLOAT);b->ActivateInput(0);int result=b->Execute(16);require(result==CKBR_OK&&b->IsOutputActive(0)&&r->listener.m_GlobalGain==1,"zero fade completes immediately");}
static void fade_negative(CKContext*c){auto*r=new Recorder(c);auto*b=block(c,FadeOut);int d=-1;pin(b,CKPGUID_INT,&d);b->CreateOutputParameter(const_cast<char*>("Elapsed"),CKPGUID_FLOAT);b->ActivateInput(0);int result=b->Execute(16);require(result==CKBR_OK&&b->IsOutputActive(0)&&r->listener.m_GlobalGain==0,"negative fade clamps and completes");}
static void rolloff(CKContext*c){auto*r=new Recorder(c);auto*b=block(c,SoundManagerSetup);for(float v:{1.f,2.f,1.f,1.f,1.f})pin(b,CKPGUID_FLOAT,&v);b->ActivateInput(0);b->Execute(16);require(r->listener.m_RollOff==2,"setup writes rolloff");}
static void source_tone(CKContext *c)
{
    auto *manager = new Recorder(c);
    auto *wave = static_cast<CKWaveSound *>(c->CreateObject(CKCID_WAVESOUND));
    auto *empty = static_cast<CKWaveSound *>(c->CreateObject(CKCID_WAVESOUND));
    require(wave && empty && empty->GetSource() == nullptr, "wave instances");
    CKWaveFormat format{1, 1, 8000, 16000, 2, 16, 0};
    manager->create_source = true;
    require(wave->Create(CK_WAVESOUND_BACKGROUND, &format, 32) == CK_OK, "recorded source");
    auto *setup = block(c, SoundManagerSetup);
    for (float v : {1.f, 2.f, 0.75f, 1.f, 1.f}) pin(setup, CKPGUID_FLOAT, &v);
    setup->ActivateInput(0);
    require(setup->Execute(16) == CKBR_OK, "setup");
    require(manager->tone_updates == 1 && manager->tone == 0.75f,
            "tone sent only to the saved source");
}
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
static void replace_manager(CKContext *c)
{
    auto *original = new Recorder(c, 'A');
    original->listener.m_GlobalGain = 0.25f;
    original->listener.m_RollOff = 2.0f;
#ifdef NMO_PROBE_SOUND_ENTITY
    auto *first_ear = static_cast<CK3dEntity *>(c->CreateObject(CKCID_3DENTITY));
    auto *other_ear = static_cast<CK3dEntity *>(c->CreateObject(CKCID_3DENTITY));
    require(first_ear && other_ear, "listeners");
    VxVector first_position(3, 0, 0), other_position(5, 0, 0);
    first_ear->SetPosition(&first_position);
    other_ear->SetPosition(&other_position);
    original->SetListener(first_ear);
#endif
    int original_listener_changes = original->listener_changes;
    auto *wave = static_cast<CKWaveSound *>(c->CreateObject(CKCID_WAVESOUND));
    require(wave != nullptr, "wave created with original manager");
    Recorder::calls.clear();
    auto *replacement = new Recorder(c, 'B');
    require(replacement->registration == CKERR_ALREADYPRESENT && Recorder::calls.empty() &&
            c->GetManagerByGuid(SOUND_MANAGER_GUID) == original, "duplicate sound manager registers inactive");
    c->ActivateManager(replacement, TRUE);
    require(Recorder::calls == "aB", "sound end then init, each visible by GUID");

    auto *setup = block(c, SoundManagerSetup);
    for (float value : {2.0f, 3.0f, 1.0f, 0.75f, 4.0f}) pin(setup, CKPGUID_FLOAT, &value);
    setup->ActivateInput(0);
    require(setup->Execute(16.0f) == CKBR_OK && !setup->IsInputActive(0) && setup->IsOutputActive(0),
            "setup passes its pulse");
    require(replacement->listener_updates == 1 &&
            replacement->listener_mask == (CK_LISTENERSETTINGS_GAIN | CK_LISTENERSETTINGS_ROLLOFF |
                                           CK_LISTENERSETTINGS_DISTANCE | CK_LISTENERSETTINGS_DOPPLER),
            "setup passes one combined mask to the active manager");
    require(replacement->listener.m_GlobalGain == 0.75f && replacement->listener.m_RollOff == 3.0f &&
            replacement->listener.m_DistanceFactor == 2.0f && replacement->listener.m_DopplerFactor == 4.0f &&
            original->listener.m_GlobalGain == 0.25f && original->listener.m_RollOff == 2.0f,
            "listener settings belong to each manager");

    auto *properties = block(c, ListenerProperties);
    for (float value : {0.75f, 5.0f, 4.0f, 2.0f}) pin(properties, CKPGUID_FLOAT, &value);
    auto settings_mask = replacement->listener_mask;
    properties->ActivateInput(0);
    require(properties->Execute(16.0f) == CKBR_OK && !properties->IsInputActive(0) &&
            properties->IsOutputActive(0) && replacement->listener_updates == 2 &&
            replacement->listener_mask == settings_mask && replacement->listener.m_RollOff == 5.0f,
            "Listener Properties also applies one masked update and passes its pulse");

    auto *listener = block(c, SetListener);
#ifdef NMO_PROBE_SOUND_ENTITY
    CK_ID listener_id = other_ear->GetID();
    pin(listener, CKPGUID_3DENTITY, &listener_id);
#endif
    listener->ActivateInput(0);
    require(listener->Execute(16.0f) == CKBR_OK && !listener->IsInputActive(0) &&
            listener->IsOutputActive(0) && replacement->listener_changes == 1 &&
            original->listener_changes == original_listener_changes, "listener setter targets the active manager");

    auto *instance = block(c, DoPlaySoundInstance);
    require(instance->SetOwner(wave, FALSE) == CK_OK, "instance target");
    // Keep gain at pin 5, after the placement and delay inputs.
    for (int i = 0; i < 5; ++i) instance->CreateInputParameter(const_cast<char *>("Unused"), CKPGUID_FLOAT);
    float gain = 0.625f;
    pin(instance, CKPGUID_FLOAT, &gain);
    instance->ActivateInput(0);
    require(instance->Execute(16.0f) == CKBR_OK && !instance->IsInputActive(0) && instance->IsOutputActive(0),
            "source-less instance passes its pulse");
    require(replacement->instance_updates == 1 && replacement->instance_handle == nullptr &&
            replacement->instance_gain == gain && original->instance_updates == 0,
            "even without a source the gain targets the active manager");

    auto *new_wave = static_cast<CKWaveSound *>(c->CreateObject(CKCID_WAVESOUND));
    auto *copy = static_cast<CKWaveSound *>(c->CopyObject(wave));
    require(new_wave && copy, "make a new wave and copy an existing one during replacement");
    auto distance_of = [](CKWaveSound *sound) {
        VxVector position, direction;
        float distance = 73.0f;
        sound->GetSound3DInformation(position, direction, distance);
        return distance;
    };
#ifdef NMO_PROBE_SOUND_ENTITY
    constexpr float first_distance = 9.0f, other_distance = 25.0f;
#else
    constexpr float first_distance = 73.0f, other_distance = 73.0f;
#endif
    require(distance_of(wave) == first_distance && distance_of(copy) == first_distance &&
            distance_of(new_wave) == other_distance, "each wave uses its own manager's listener distance");
    require(original->listener_reads == 2 && replacement->listener_reads == 1,
            "existing and copied waves query their original manager, and new waves query the replacement");

    auto *fade = block(c, FadeIn);
    int delay = 10;
    pin(fade, CKPGUID_INT, &delay);
    fade->CreateOutputParameter(const_cast<char *>("Elapsed"), CKPGUID_FLOAT);
    auto check_fade = [&](int result, float expected, bool out) {
        CKBehaviorContext frame{};
        frame.Behavior = fade;
        frame.Context = c;
        frame.DeltaTime = 5.0f;
        require(FadeIn(frame) == result && !fade->IsInputActive(0) &&
                (fade->IsOutputActive(0) != FALSE) == out, "fade consumes input and pulses only on completion");
        float elapsed = -1.0f;
        fade->GetOutputParameterValue(0, &elapsed);
        require(elapsed == expected, "elapsed belongs to the behavior");
    };
    fade->ActivateInput(0);
    check_fade(CKBR_ACTIVATENEXTFRAME, 0.0f, false);
    check_fade(CKBR_ACTIVATENEXTFRAME, 5.0f, false);
    require(replacement->listener.m_GlobalGain == 0.5f, "replacement receives partial fade gain");
    c->ActivateManager(original, TRUE);
    require(Recorder::calls == "aBbA", "sound restore ends replacement before initializing original");
    require(original->listener.m_GlobalGain == 0.25f && original->listener.m_RollOff == 2.0f &&
            original->listener_changes == original_listener_changes && replacement->listener_changes == 1,
            "reactivation preserves each manager's settings and listener");
    check_fade(CKBR_OK, 10.0f, true);
    require(original->listener.m_GlobalGain == 1.0f && replacement->listener.m_GlobalGain == 0.5f,
            "continuation updates the restored provider using retained elapsed time");
    require(distance_of(new_wave) == other_distance && original->listener_reads == 2 && replacement->listener_reads == 2,
            "a wave keeps the replacement as its manager after restoration");
}

int main()
{
#ifdef NMO_PROBE_SOUND_ENTITY
    SetProcessorSpecific_FunctionsPtr();
#endif
    require(CKStartUp() == CK_OK, "startup");
#ifdef NMO_PROBE_SOUND_ENTITY
    CKCLASSREGISTERCID(RCKRenderObject, CKCID_BEOBJECT);
    CKCLASSREGISTERCID(RCK3dEntity, CKCID_RENDEROBJECT);
    CKBuildClassHierarchyTable();
#endif
    const struct { const char *name; void (*run)(CKContext *); } cases[] = {
        {"fade_zero", fade_zero}, {"fade_negative", fade_negative}, {"rolloff", rolloff},
        {"source_tone", source_tone},
        {"velocity", velocity}, {"missing_manager", missing_manager}, {"replace_manager", replace_manager},
    };
    int failed = 0;
    for (const auto &test : cases) {
        CKContext *context = nullptr;
        try {
            require(CKCreateContext(&context, nullptr, 0, 0) == CK_OK, "context");
#ifdef NMO_PROBE_SOUND_ENTITY
            new RCKRenderManager(context);
#endif
            test.run(context);
            std::printf("PASS %s\n", test.name);
        } catch (const std::exception &error) {
            ++failed;
            std::printf("FAIL %s: %s\n", test.name, error.what());
        }
        if (context != nullptr) CKCloseContext(context);
    }
    CKShutdown();
    std::printf("%zu passed, %d failed\n", sizeof(cases) / sizeof(*cases) - failed, failed);
    return failed != 0;
}

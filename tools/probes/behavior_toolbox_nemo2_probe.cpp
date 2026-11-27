// Actual NeMo2 Toolbox functions, CK2 and VxMath CPU contracts. No external IO writes.
#include "CKAll.h"
#include "TimeManager.h"
#include <cstdio>
#include <cmath>
#include <stdexcept>
#include <string>
extern int WriteBack(const CKBehaviorContext&);
extern int ReplacePath(const CKBehaviorContext&);
extern int GetFullAngle(const CKBehaviorContext&);
extern int IsObjectActive(const CKBehaviorContext&);
extern int OperationSystem(const CKBehaviorContext&);
extern int Timer(const CKBehaviorContext&);
extern int GetTime(const CKBehaviorContext&);
static void require(bool b,const char*s){if(!b)throw std::runtime_error(s);}
static CKBehavior*block(CKContext*c,int(*fn)(const CKBehaviorContext&)){auto*b=static_cast<CKBehavior*>(c->CreateObject(CKCID_BEHAVIOR));require(b,"block");b->UseFunction();b->SetFunction(fn);b->AddInput(const_cast<char*>("In"));b->AddOutput(const_cast<char*>("Out"));return b;}
static CKParameterLocal*pin(CKBehavior*b,CKGUID t,const void*v,int size=0){auto*l=b->CreateLocalParameter(const_cast<char*>("source"),t);auto*p=b->CreateInputParameter(const_cast<char*>("input"),t);require(l&&p&&l->SetValue(v,size)==CK_OK,"pin");p->SetDirectSource(l);return l;}
static void write_back(CKContext*c){auto*b=block(c,WriteBack);VxVector d(1,2,3),v(5,6,7);auto*dest=pin(b,CKPGUID_VECTOR,&d);pin(b,CKPGUID_VECTOR,&v);b->ActivateInput(0);require(b->Execute(16)==CKBR_OK,"return");dest->GetValue(&d);require(d.x==5&&d.y==6&&d.z==7&&b->IsOutputActive(0),"full vector write and Off output");}
static void replace_path(CKContext*c){XString old="old";auto*pm=c->GetPathManager();int idx=pm->AddPath(0,old);require(idx>=0,"path");auto*b=block(c,ReplacePath);pin(b,CKPGUID_STRING,"old",4);pin(b,CKPGUID_STRING,"new",4);pin(b,CKPGUID_STRING,"",1);int cat=0;pin(b,CKPGUID_INT,&cat);b->AddOutput(const_cast<char*>("Error"));b->ActivateInput(0);require(b->Execute(16)==CKBR_OK,"return");XString result;pm->GetPathName(0,idx,result);require(result=="new"&&b->IsOutputActive(0),"matching path replaced");}
static void full_angle(CKContext*c){auto*b=block(c,GetFullAngle);Vx2DVector v(1e20f,0.0f);pin(b,CKPGUID_2DVECTOR,&v);pin(b,CKPGUID_2DVECTOR,&v);b->CreateOutputParameter(const_cast<char*>("rad"),CKPGUID_FLOAT);b->CreateOutputParameter(const_cast<char*>("degree"),CKPGUID_FLOAT);b->ActivateInput(0);b->Execute(16);float rad=1;b->GetOutputParameterValue(0,&rad);require(rad==0,"large finite 2D normalize stays directional");}
static void missing_object(CKContext*c){auto*b=block(c,IsObjectActive);CK_ID id=0;pin(b,CKPGUID_BEOBJECT,&id);b->AddOutput(const_cast<char*>("No"));b->ActivateInput(0);require(b->Execute(16)==CKBR_PARAMETERERROR&&b->IsInputActive(0),"null object parameter error preserves IO");}
static void platform(CKContext*c){auto*b=block(c,OperationSystem);for(int i=0;i<3;i++)b->CreateOutputParameter(const_cast<char*>("platform"),CKPGUID_INT);b->Execute(16);int id=-1;b->GetOutputParameterValue(0,&id);VX_OSINFO os=VxGetOs();int expected=os>=VXOS_WIN31&&os<=VXOS_WINSEVEN?2:0;require(id==expected,"platform derived from VxGetOs");}
static void no_timer_manager(CKContext *c)
{
    auto *manager = new TimeManager(c);
    manager->Elapse(31.0f);
    manager->Pause();
    c->ActivateManager(manager, FALSE);
    require(TimeManager::GetManager(c) == nullptr, "inactive manager is absent");

    auto *timer = block(c, Timer);
    for (int i = 1; i < 4; ++i) {
        timer->AddInput(const_cast<char *>("In"));
        timer->AddOutput(const_cast<char *>("Out"));
    }
    auto *elapsed = timer->CreateOutputParameter(const_cast<char *>("Elapsed"), CKPGUID_TIME);
    float sentinel = 73.0f;
    elapsed->SetValue(&sentinel);
    for (int pin = 0; pin < 4; ++pin) {
        timer->ActivateInput(pin);
        require(timer->Execute(16.0f) == CKBR_OWNERERROR, "missing timer returns owner error");
        for (int i = 0; i < 4; ++i) {
            require((timer->IsInputActive(i) != FALSE) == (i == pin), "timer preserves input states");
            require(!timer->IsOutputActive(i), "timer does not pulse outputs");
        }
        float value = 0.0f;
        elapsed->GetValue(&value);
        require(value == sentinel, "timer preserves elapsed output value");
        timer->ActivateInput(pin, FALSE);
    }

    auto *read = block(c, GetTime);
    auto *time = read->CreateOutputParameter(const_cast<char *>("Time"), CKPGUID_TIME);
    time->SetValue(&sentinel);
    read->ActivateInput(0);
    require(read->Execute(16.0f) == CKBR_OK, "GetTime succeeds without the manager");
    require(!read->IsInputActive(0) && read->IsOutputActive(0), "GetTime still passes the pulse");
    float value = sentinel;
    time->GetValue(&value);
    require(value == 0.0f, "GetTime writes zero while the manager is absent");

    c->ActivateManager(manager, TRUE);
    manager->Elapse(16.0f);
    require(read->Execute(16.0f) == CKBR_OK, "GetTime after reactivation");
    time->GetValue(&value);
    require(value == 31.0f, "reactivation retains time and pause state");
}
class RecordingClock : public TimeManager {
public:
    static std::string calls;
    RecordingClock(CKContext *context, char label) : TimeManager(context), label(label) {}
    CKERROR OnCKInit() override { return record(label); }
    CKERROR OnCKEnd() override { return record(label + ('a' - 'A')); }

private:
    char label;
    CKERROR record(char event)
    {
        calls += GetManager(m_Context) == this ? event : '?';
        return CK_OK;
    }
};

std::string RecordingClock::calls;

static void replace_timer_manager(CKContext *c)
{
    auto *original = new RecordingClock(c, 'A');
    original->Elapse(31.0f);
    original->Pause();
    RecordingClock::calls.clear();
    auto *replacement = new RecordingClock(c, 'B');
    replacement->Elapse(70.0f);
    require(RecordingClock::calls.empty() && TimeManager::GetManager(c) == original,
            "duplicate clock registers inactive");

    auto *timer = block(c, Timer);
    for (int i = 1; i < 4; ++i) {
        timer->AddInput(const_cast<char *>("In"));
        timer->AddOutput(const_cast<char *>("Out"));
    }
    timer->CreateOutputParameter(const_cast<char *>("Elapsed"), CKPGUID_TIME);
    auto *read = block(c, GetTime);
    read->CreateOutputParameter(const_cast<char *>("Time"), CKPGUID_TIME);
    CKBehaviorContext frame{};
    frame.Context = c;
    frame.DeltaTime = 5.0f;
    auto check_read = [&](float expected) {
        frame.Behavior = read;
        read->ActivateInput(0);
        read->ActivateOutput(0, FALSE);
        require(GetTime(frame) == CKBR_OK && !read->IsInputActive(0) && read->IsOutputActive(0),
                "GetTime passes the pulse");
        float time = -1.0f;
        read->GetOutputParameterValue(0, &time);
        require(time == expected, "GetTime reads the selected clock");
    };
    check_read(31.0f);
    c->ActivateManager(replacement, TRUE);
    require(RecordingClock::calls == "aB", "clock end then init, each visible by GUID");
    check_read(70.0f);
    frame.Behavior = timer;
    require(Timer(frame) == CKBR_ACTIVATENEXTFRAME, "running timer continues");
    require(replacement->Now() == 75.0f && original->Now() == 31.0f, "only current clock advances");
    timer->ActivateInput(1);
    require(Timer(frame) == CKBR_ACTIVATENEXTFRAME && !timer->IsInputActive(1) &&
            timer->IsOutputActive(1), "Pause consumes only its input and pulses its output");
    float elapsed = -1.0f;
    timer->GetOutputParameterValue(0, &elapsed);
    require(elapsed == 75.0f, "Pause preserves elapsed output");

    c->ActivateManager(original, TRUE);
    require(RecordingClock::calls == "aBbA", "clock restore reverses the callback order");
    check_read(31.0f);
    frame.Behavior = timer;
    require(Timer(frame) == CKBR_ACTIVATENEXTFRAME, "restored paused timer continues");
    timer->GetOutputParameterValue(0, &elapsed);
    require(elapsed == 36.0f && original->Now() == 31.0f && replacement->Now() == 75.0f,
            "timer output includes delta while paused; each clock retains its own time");
}

int main(){require(CKStartUp()==CK_OK,"startup");struct Case{const char*name;void(*run)(CKContext*);}tests[]={{"write_back_vector",write_back},{"replace_matching_path",replace_path},{"full_angle_large_finite",full_angle},{"is_object_active_null",missing_object},{"operation_system",platform},{"timer_manager_absent",no_timer_manager},{"replace_timer_manager",replace_timer_manager}};int failed=0;for(auto&t:tests){CKContext*c=nullptr;try{require(CKCreateContext(&c,nullptr,0,0)==CK_OK,"context");t.run(c);printf("PASS %s\n",t.name);}catch(const std::exception&e){failed++;printf("FAIL %s: %s\n",t.name,e.what());}if(c)CKCloseContext(c);}CKShutdown();printf("%zu passed, %d failed\n",sizeof(tests)/sizeof(*tests)-failed,failed);return failed!=0;}

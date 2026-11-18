// Standalone lifecycle audit probe against NeMo2 CK2 commit
// 93792b41f1f0753cb4b0a9008b4e1407cd6cc452. It requires no render plugin:
// scene membership, IC visibility and scheduling use CKBeObject instances.
// See docs/behavior-lifecycle-semantics.md for the out-of-tree build command.
// All six cases pass on the pinned NeMo2; they are not default CI tests.
#include "CKAll.h"

#include <cstdio>
#include <map>
#include <stdexcept>

static std::map<CK_ID, int> calls;

static void require(bool value, const char *what) {
    if (!value) throw std::runtime_error(what);
}

static int nop(const CKBehaviorContext &ctx) {
    CKBehavior *b = ctx.Behavior;
    ++calls[b->GetID()];
    for (int i = 0; i < b->GetInputCount(); ++i) b->ActivateInput(i, FALSE);
    for (int i = 0; i < b->GetOutputCount(); ++i) b->ActivateOutput(i, TRUE);
    return CKBR_OK;
}

static CKBehavior *graph(CKContext *c, bool script = false) {
    auto *b = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Graph")));
    require(b != nullptr, "create graph");
    b->UseGraph();
    if (script) b->SetType(CKBEHAVIORTYPE_SCRIPT);
    b->AddInput(const_cast<char *>("In"));
    b->AddOutput(const_cast<char *>("Out"));
    return b;
}

static CKBehavior *block(CKContext *c, CKBehavior *parent) {
    auto *b = graph(c);
    b->UseFunction();
    b->SetFunction(nop);
    if (parent) require(parent->AddSubBehavior(b) == CK_OK, "add child");
    return b;
}

static void link(CKContext *c, CKBehavior *g, CKBehaviorIO *source, CKBehaviorIO *target, int delay) {
    auto *l = static_cast<CKBehaviorLink *>(c->CreateObject(CKCID_BEHAVIORLINK));
    require(l != nullptr, "create link");
    require(l->SetInBehaviorIO(source) == CK_OK, "set source");
    require(l->SetOutBehaviorIO(target) == CK_OK, "set target");
    l->SetInitialActivationDelay(delay);
    l->SetActivationDelay(delay);
    require(g->AddSubBehaviorLink(l) == CK_OK, "add link");
}

struct LifecycleSetup { CKLevel *level; CKScene *scene; CKBeObject *owner; CKBehavior *root; CKBehavior *a; };
static LifecycleSetup lifecycle_setup(CKContext *c) {
 LifecycleSetup x{};
 x.level=static_cast<CKLevel*>(c->CreateObject(CKCID_LEVEL,const_cast<char*>("Level")));
 require(x.level!=nullptr,"create level"); c->SetCurrentLevel(x.level);
 x.scene=x.level->GetLevelScene();
 x.owner=static_cast<CKBeObject*>(c->CreateObject(CKCID_BEOBJECT,const_cast<char*>("Owner")));
 require(x.owner!=nullptr,"create owner");
 require(x.level->AddObject(x.owner)==CK_OK,"level add owner");
 x.root=graph(c,true); require(x.owner->AddScript(x.root)==CK_OK,"owner add script");
 x.a=block(c,x.root); link(c,x.root,x.root->GetInput(0),x.a->GetInput(0),0);
 require(x.level->LaunchScene(x.scene,CK_SCENEOBJECTACTIVITY_ACTIVATE,CK_SCENEOBJECTRESET_RESET)==CK_OK,"initial launch");
 return x;
}
static void life_old_object_request(CKContext *c) {
 auto x=lifecycle_setup(c);
 x.scene->ActivateBeObject(x.owner,FALSE,FALSE);
 x.level->LaunchScene(x.scene,CK_SCENEOBJECTACTIVITY_ACTIVATE,CK_SCENEOBJECTRESET_RESET);
 c->GetBehaviorManager()->Execute(16);
 require(calls[x.a->GetID()]==1,"relaunch clears old object remove");
}
static void life_old_script_request(CKContext *c) {
 auto x=lifecycle_setup(c);
 x.scene->ActivateScript(x.root,FALSE,FALSE);
 x.level->LaunchScene(x.scene,CK_SCENEOBJECTACTIVITY_ACTIVATE,CK_SCENEOBJECTRESET_DONOTHING);
 c->GetBehaviorManager()->Execute(16);
 require(calls[x.a->GetID()]==1,"relaunch clears old script deactivate");
}
static void life_new_member(CKContext *c) {
 auto x=lifecycle_setup(c);
 auto *added=static_cast<CKBeObject*>(c->CreateObject(CKCID_BEOBJECT));
 require(x.level->AddObject(added)==CK_OK,"add new member");
 x.scene->ActivateBeObject(added,TRUE,FALSE);
 require(x.scene->IsObjectActive(added),"member initially active");
 x.level->LaunchScene(x.scene,CK_SCENEOBJECTACTIVITY_DEACTIVATE,CK_SCENEOBJECTRESET_DONOTHING);
 require(!x.scene->IsObjectActive(added),"relaunch includes runtime member");
}
static void life_new_ic(CKContext *c) {
 auto x=lifecycle_setup(c);
 x.owner->Show(CKSHOW);
 require(x.scene->SetObjectInitialValue(x.owner,CKSaveObjectState(x.owner)),"set ic");
 x.owner->Show(CKHIDE);
 require(!x.owner->IsVisible(),"hide after ic");
 x.level->LaunchScene(x.scene,CK_SCENEOBJECTACTIVITY_ACTIVATE,CK_SCENEOBJECTRESET_RESET);
 require(x.owner->IsVisible(),"relaunch restores runtime ic");
}
static int pre_active=-1;
class LifeObserver:public CKBaseManager {
 CKBeObject *target;
public:
 LifeObserver(CKContext *c,CKBeObject *object):CKBaseManager(c,CKGUID(0x11225566,0x22336677),const_cast<char*>("LifeObserver")),target(object) {c->RegisterNewManager(this);}
 CKDWORD GetValidFunctionsMask() override {return CKMANAGER_FUNC_PreProcess;}
 CKERROR PreProcess() override {pre_active=target->IsActiveInCurrentScene()!=0;return CK_OK;}
};
static void life_preprocess(CKContext *c) {
 auto x=lifecycle_setup(c);
 require(c->Play()==CK_OK,"play"); new LifeObserver(c,x.owner); pre_active=-1;
 x.level->SetNextActiveScene(x.scene,CK_SCENEOBJECTACTIVITY_DEACTIVATE,CK_SCENEOBJECTRESET_DONOTHING);
 require(c->Process()==CK_OK,"process");
 require(pre_active==1,"preprocess sees old scene state");
 require(!x.scene->IsObjectActive(x.owner),"launch applied after preprocess");
}
static float story_seen=-1;
static int capture_story(const CKBehaviorContext &ctx) { story_seen=ctx.TimeManager->GetAbsoluteTime();return nop(ctx); }
static void life_story_time(CKContext *c) {
 auto x=lifecycle_setup(c); x.a->SetFunction(capture_story);
 c->GetTimeManager()->SetMinimumDeltaTime(16); c->GetTimeManager()->SetMaximumDeltaTime(16);
 c->Play(); story_seen=-1; c->Process();
 require(story_seen==16,"story clock advances before behavior");
}

int main() {
    require(CKStartUp() == CK_OK, "startup");
    struct Case { const char *name; void (*run)(CKContext *); } cases[] = {
 {"relaunch_clears_old_object_request",life_old_object_request},
 {"relaunch_clears_old_script_flags",life_old_script_request},
 {"relaunch_includes_new_member",life_new_member},
 {"relaunch_restores_runtime_ic",life_new_ic},
 {"preprocess_precedes_launch",life_preprocess},
 {"story_clock_before_behavior",life_story_time},
    };
    int failed = 0;
    for (auto &test : cases) {
        CKContext *c = nullptr;
        calls.clear();
        try {
            require(CKCreateContext(&c, nullptr, 0, 0) == CK_OK, "create context");
            test.run(c);
            std::printf("PASS %s\n", test.name);
        } catch (const std::exception &e) {
            ++failed;
            std::printf("FAIL %s: %s\n", test.name, e.what());
        }
        if (c) CKCloseContext(c);
    }
    CKShutdown();
    std::printf("%d passed, %d failed\n", int(sizeof(cases) / sizeof(*cases)) - failed, failed);
    return failed != 0;
}

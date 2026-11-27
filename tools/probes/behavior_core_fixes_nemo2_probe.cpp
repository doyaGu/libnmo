// Actual NeMo2 CK2 + RenderEngine contracts for the core repair batches.
#include "CKAll.h"
#include "RCKRenderObject.h"
#include "RCK3dEntity.h"
#include "RCKCharacter.h"
#include "RCKAnimation.h"
#include "RCKBodyPart.h"
#include "RCKKeyedAnimation.h"
#include "RCKObjectAnimation.h"
#include "RCKRenderManager.h"
#include "RCKTexture.h"
#include "RCKLight.h"
#include "LODManager.h"
#ifdef NMO_PROBE_SDL_SOUND
#include "SdlSoundManager.h"
#endif
#ifdef NMO_PROBE_SDL_INPUT
#include "SdlInputManager.h"
#endif
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <filesystem>
#include <map>
#include <memory>
#include <new>
#include <stdexcept>
#include <vector>
#if defined(__unix__) || defined(__APPLE__)
#include <cerrno>
#include <csignal>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

/* Fail exactly the selected heap allocation in this probe process. */
static thread_local size_t fail_new_size;
static thread_local bool fail_new_array;
static thread_local unsigned fail_new_skip;
static thread_local unsigned failed_new_calls;

static void *probe_allocate(size_t size, bool array) {
    if (fail_new_size != 0 && size == fail_new_size && array == fail_new_array) {
        if (fail_new_skip != 0) {
            --fail_new_skip;
        } else {
            fail_new_size = 0;
            ++failed_new_calls;
            throw std::bad_alloc();
        }
    }
    if (void *ptr = std::malloc(size == 0 ? 1 : size)) return ptr;
    throw std::bad_alloc();
}

void *operator new(size_t size) { return probe_allocate(size, false); }
void *operator new[](size_t size) { return probe_allocate(size, true); }
void operator delete(void *ptr) noexcept { std::free(ptr); }
void operator delete(void *ptr, size_t) noexcept { std::free(ptr); }
void operator delete[](void *ptr) noexcept { std::free(ptr); }
void operator delete[](void *ptr, size_t) noexcept { std::free(ptr); }

extern void SetProcessorSpecific_FunctionsPtr();
static std::map<CK_ID, unsigned> calls;
static unsigned activated, deactivated;
static CKBeObject *stop_target;
static void require(bool value, const char *why) { if (!value) throw std::runtime_error(why); }
extern CKERROR CreatePlayGlobalAnimationProto(CKBehaviorPrototype **);

static void global_animation_pose(CKContext *c) {
    auto *actor = static_cast<CKCharacter *>(c->CreateObject(CKCID_CHARACTER));
    auto *body = static_cast<CKBodyPart *>(c->CreateObject(CKCID_BODYPART));
    auto *channel = static_cast<CKObjectAnimation *>(c->CreateObject(CKCID_OBJECTANIMATION));
    auto *animation = static_cast<CKKeyedAnimation *>(c->CreateObject(CKCID_KEYEDANIMATION));
    require(actor && body && channel && animation, "create character and animation");
    actor->AddChild(body);
    actor->SetRootBodyPart(body);
    actor->SetAutomaticProcess(TRUE);
    channel->Set3dEntity(body);
    VxVector first(100.0f, 0.0f, 0.0f), last(110.0f, 0.0f, 0.0f);
    channel->AddPositionKey(0.0f, &first);
    channel->AddPositionKey(10.0f, &last);
    channel->SetLength(10.0f);
    animation->SetLength(10.0f);
    require(animation->AddAnimation(channel) == CK_OK, "add channel");
    CKBehaviorPrototype *raw = nullptr;
    require(CreatePlayGlobalAnimationProto(&raw) == CK_OK, "play prototype");
    std::unique_ptr<CKBehaviorPrototype> prototype(raw);
    auto *play = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
    require(play && play->InitFromPrototype(raw) == CK_OK, "play instance");
    for (int i = 0; i < 4; ++i) {
        auto *pin = play->GetInputParameter(i);
        require(pin && pin->SetDirectSource(c->CreateCKParameterLocal(nullptr, pin->GetGUID())) == CK_OK,
                "connect animation inputs");
    }
    const CK_ID animation_id = animation->GetID();
    play->GetInputParameter(0)->GetRealSource()->SetValue(&animation_id);
    float duration = 10.0f;
    CKBOOL loop = FALSE;
    play->GetInputParameter(1)->GetRealSource()->SetValue(&duration);
    play->GetInputParameter(3)->GetRealSource()->SetValue(&loop);
    CKBehaviorContext bc{};
    bc.Context = c;
    bc.Behavior = play;
    play->ActivateInput(0);
    require(raw->GetFunction()(bc) == CKBR_ACTIVATENEXTFRAME, "start play");
    require(!actor->IsAutomaticProcess(), "stop automatic animation");
    bc.DeltaTime = 2.0f;
    require(raw->GetFunction()(bc) == CKBR_ACTIVATENEXTFRAME, "next frame");
    VxVector position;
    body->GetPosition(&position);
    float step = -1.0f;
    play->GetOutputParameterValue(0, &step);
    std::printf("global_animation_pose x=%a step=%a\n", double(position.x), double(step));
    require(position.x == 0x1.97fff8p+6f && step == 0.2f, "default curve sample");
    constexpr float deltas[] = {1.125f, 0.625f, 2.75f, 3.5f};
    constexpr float positions[] = {0x1.9c8p+6f, 0x1.9fp+6f, 0x1.a9fffp+6f, 0x1.b8p+6f};
    constexpr float progress[] = {0x1.4p-2f, 0x1.8p-2f, 0x1.4cccccp-1f, 0x1p+0f};
    for (size_t i = 0; i < sizeof(deltas) / sizeof(*deltas); ++i) {
        bc.DeltaTime = deltas[i];
        require(raw->GetFunction()(bc) == CKBR_ACTIVATENEXTFRAME, "variable animation step");
        body->GetPosition(&position);
        play->GetOutputParameterValue(0, &step);
        std::printf("global_animation_timeline delta=%a x=%a step=%a\n",
                    double(deltas[i]), double(position.x), double(step));
        require(position.x == positions[i] && step == progress[i], "variable curve sample");
    }
    bc.DeltaTime = 0.5f;
    require(raw->GetFunction()(bc) == CKBR_OK && play->IsOutputActive(0), "end after step exceeds one");
    c->DestroyObject(play);
}

static void character_rotation_samples(CKContext *c) {
    auto *actor = static_cast<CKCharacter *>(c->CreateObject(CKCID_CHARACTER));
    auto *body = static_cast<CKBodyPart *>(c->CreateObject(CKCID_BODYPART));
    auto *channel = static_cast<CKObjectAnimation *>(c->CreateObject(CKCID_OBJECTANIMATION));
    require(actor && body && channel, "create rotation channel");
    actor->AddChild(body);
    actor->SetRootBodyPart(body);
    channel->Set3dEntity(body);
    VxQuaternion first(0.0f, 0.0f, 0.0f, 1.0f), last(0.0f, 0.70710678f, 0.0f, 0.70710678f);
    channel->AddRotationKey(0.0f, &first);
    channel->AddRotationKey(10.0f, &last);
    for (float frame : {0.125f, 3.125f, 5.0f, 6.5f, 9.875f}) {
        VxQuaternion pose;
        require(channel->EvaluateRotation(frame, pose), "evaluate body rotation");
        std::printf("character_rotation_frame frame=%a y=%a w=%a\n",
                    double(frame), double(pose.y), double(pose.w));
    }
}

static void character_tcb_samples(CKContext *c) {
    auto *channel = static_cast<CKObjectAnimation *>(c->CreateObject(CKCID_OBJECTANIMATION));
    require(channel != nullptr, "create TCB animation");
    auto *position = channel->CreateController(CKANIMATION_TCBPOS_CONTROL);
    auto *rotation = channel->CreateController(CKANIMATION_TCBROT_CONTROL);
    require(position && rotation, "create TCB controllers");
    VxVector positions[] = {{123.125f,-0.125f,8.625f}, {-17.25f,2.5f,0.125f}, {0.75f,1.125f,-16.25f}};
    VxQuaternion rotations[] = {{0.0f,0.0f,0.0f,1.0f}, {-0.5f,-0.5f,-0.5f,-0.5f},
                                {0.0f,0.70710678f,0.0f,0.70710678f}};
    const float frames[] = {0.0f,2.75f,10.0f};
    const float shape[][5] = {{0.15f,0.0f,0.0f,0.0f,0.65f}, {-0.2f,0.35f,-0.28f,0.75f,0.29f},
                              {0.81f,0.0f,0.0f,0.4f,0.0f}};
    for (int i = 0; i < 3; ++i) {
        const float *s = shape[i];
        CKTCBPositionKey p(frames[i], positions[i], s[0],s[1],s[2],s[3],s[4]);
        CKTCBRotationKey q(frames[i], rotations[i], s[0],s[1],s[2],s[3],s[4]);
        require(position->AddKey(&p) == i && rotation->AddKey(&q) == i, "add TCB keys");
    }
    for (float frame : {0.125f,1.25f,2.5f,2.75f,3.125f,6.625f,9.875f}) {
        VxVector p;
        VxQuaternion q;
        require(channel->EvaluatePosition(frame, p) && channel->EvaluateRotation(frame, q),
                "evaluate TCB controllers");
        std::printf("character_tcb_frame frame=%a x=%a y=%a z=%a qx=%a qy=%a qz=%a qw=%a\n",
                    double(frame),double(p.x),double(p.y),double(p.z),
                    double(q.x),double(q.y),double(q.z),double(q.w));
    }
}
static int nop(const CKBehaviorContext &ctx) {
    ++calls[ctx.Behavior->GetID()];
    ctx.Behavior->ActivateInput(0, FALSE);
    return CKBR_OK;
}
static CKERROR observe(const CKBehaviorContext &ctx) {
    activated += ctx.CallbackMessage == CKM_BEHAVIORACTIVATESCRIPT;
    deactivated += ctx.CallbackMessage == CKM_BEHAVIORDEACTIVATESCRIPT;
    return CKBR_OK;
}
static CKBehavior *graph(CKContext *c) {
    auto *b = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
    require(b != nullptr, "graph");
    b->UseGraph(); b->AddInput(const_cast<char *>("In"));
    return b;
}
static CKBehavior *block(CKContext *c) {
    auto *p = CreateCKBehaviorPrototype(const_cast<char *>("Observer"));
    require(p != nullptr, "prototype");
    p->DeclareInput(const_cast<char *>("In")); p->SetFunction(nop);
    p->SetApplyToClassID(CKCID_BEOBJECT);
    p->SetBehaviorCallbackFct(observe);
    auto *b = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
    require(b && b->InitFromPrototype(p) == CK_OK, "initialize function");
    delete p; return b;
}
static void connect(CKContext *c, CKBehavior *g, CKBehavior *child) {
    require(g->AddSubBehavior(child) == CK_OK, "child");
    auto *l = static_cast<CKBehaviorLink *>(c->CreateObject(CKCID_BEHAVIORLINK));
    require(l && l->SetInBehaviorIO(g->GetInput(0)) == CK_OK &&
            l->SetOutBehaviorIO(child->GetInput(0)) == CK_OK, "link");
    l->SetActivationDelay(0); l->SetInitialActivationDelay(0);
    require(g->AddSubBehaviorLink(l) == CK_OK, "add link");
}
static void function_script(CKContext *c) {
    auto *b = block(c); b->SetType(CKBEHAVIORTYPE_SCRIPT);
    require(b->IsUsingFunction(), "script function mode");
    b->Activate(TRUE, TRUE); require(b->Execute(16) == CKBR_OK, "execute");
    require(calls[b->GetID()] == 1 && !b->IsActive(), "function script result");
}
static void graph_role_function(CKContext *c) {
    auto *b = block(c); b->ModifyFlags(0, CKBEHAVIOR_BUILDINGBLOCK);
    require(b->GetType() == CKBEHAVIORTYPE_BEHAVIOR && b->IsUsingFunction(), "graph role function mode");
    b->Activate(TRUE, TRUE); b->Execute(16);
    require(calls[b->GetID()] == 1, "graph role calls function");
}
static void block_role_graph(CKContext *c) {
    auto *g = graph(c); g->ModifyFlags(CKBEHAVIOR_BUILDINGBLOCK, 0);
    auto *child = block(c); connect(c, g, child);
    require(!g->IsUsingFunction() && g->GetType() == CKBEHAVIORTYPE_BASE, "graph mode");
    g->Activate(TRUE, TRUE); g->ActivateInput(0, TRUE); g->Execute(16);
    require(calls[child->GetID()] == 1, "block role executes graph");
}
static void null_function(CKContext *c) {
    auto *b = block(c); b->SetFunction(nullptr); b->Activate(TRUE, TRUE);
    require(b->Execute(16) == CKBR_GENERICERROR && b->IsActive(), "null function retains active");
}
struct Scene { CKLevel *level; CKScene *scene; CKBeObject *owner; };
static Scene scene(CKContext *c) {
    Scene x{}; x.level = static_cast<CKLevel *>(c->CreateObject(CKCID_LEVEL));
    require(x.level != nullptr, "level"); c->SetCurrentLevel(x.level);
    x.scene = x.level->GetLevelScene();
    x.owner = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
    require(x.owner && x.level->AddObject(x.owner) == CK_OK, "owner"); return x;
}
static void scene_object_activity(CKContext *c) {
    auto x = scene(c);
    auto *array = static_cast<CKDataArray *>(c->CreateObject(CKCID_DATAARRAY));
    auto *outside = static_cast<CKDataArray *>(c->CreateObject(CKCID_DATAARRAY));
    require(array && outside && x.level->AddObject(array) == CK_OK, "scene data arrays");
    require(c->Play() == CK_OK && c->GetCurrentScene() == x.scene, "play Level");
    require(x.scene->IsObjectActive(x.scene) && array->IsActiveInCurrentScene() &&
            !outside->IsActiveInCurrentScene() && !x.scene->IsObjectActive(nullptr), "activity identity");
    x.scene->DeActivate(array);
    require(!array->IsActiveInCurrentScene() && array->IsInScene(x.scene), "inactive member");
    x.scene->Activate(array, FALSE);
    require(array->IsActiveInCurrentScene(), "activate scriptless data array");
    x.scene->RemoveObjectFromScene(array, FALSE);
    require(!array->IsActiveInCurrentScene() && !array->IsInScene(x.scene), "removed member");
}
static void retained_messages_require_scene_activity(CKContext *c) {
    auto x = scene(c);
    auto *group = static_cast<CKGroup *>(c->CreateObject(CKCID_GROUP));
    require(group && group->AddObject(x.owner) == CK_OK && c->Play() == CK_OK, "message scene");
    auto *manager = c->GetMessageManager();
    x.owner->SetAsWaitingForMessages(TRUE);
    const auto send = [&] {
        require(manager->SendMessageSingle(0, x.owner, nullptr) &&
                manager->SendMessageGroup(0, group, nullptr) &&
                manager->SendMessageBroadcast(0, CKCID_BEOBJECT, nullptr) &&
                manager->PostProcess() == CK_OK, "deliver each sending mode");
    };
    x.scene->DeActivate(x.owner);
    send();
    require(x.owner->GetLastFrameMessageCount() == 0, "inactive owner ordinary retention");
    x.scene->Activate(x.owner, FALSE);
    send();
    require(x.owner->GetLastFrameMessageCount() == 3, "active owner ordinary retention");
    x.scene->DeActivate(x.owner);
    auto *waiting = block(c);
    waiting->AddOutput(const_cast<char *>("Out"));
    require(manager->RegisterWait(0, waiting, 0, x.owner) == CK_OK &&
            manager->SendMessageSingle(0, x.owner, nullptr) && manager->PostProcess() == CK_OK,
            "deliver to explicit wait");
    require(waiting->IsOutputActive(0) && x.owner->GetLastFrameMessageCount() == 1,
            "explicit wait bypasses scene activity");
}
static void graph_scene_activity(CKContext *c) {
    auto x = scene(c);
    for (bool use_function : {false, true}) {
        auto *root = use_function ? block(c) : graph(c);
        root->SetType(CKBEHAVIORTYPE_SCRIPT);
        if (!use_function) connect(c, root, block(c));
        require(x.owner->AddScript(root) == CK_OK, "attach script");
        require(x.level->LaunchScene(x.scene, CK_SCENEOBJECTACTIVITY_ACTIVATE,
                CK_SCENEOBJECTRESET_RESET) == CK_OK, "launch");
        activated = deactivated = 0;
        require(root->Execute(16) == CKBR_OK && !root->IsActive(), "finished script");
        require(bool(x.scene->IsObjectActive(root)) == use_function, "graph-only scene clearing");
        require(activated == 0 && deactivated == 0, "natural completion has no callback");
        x.scene->ActivateScript(root, TRUE, TRUE);
        require(activated == (use_function ? 0u : 1u), "reactivation callback");
    }
}
static void idle_character(CKContext *c) {
    auto *actor = static_cast<CKCharacter *>(c->CreateObject(CKCID_CHARACTER));
    require(actor != nullptr, "character"); actor->SetAutomaticProcess(FALSE);
    auto *manager = c->GetBehaviorManager();
    require(manager->AddObject(actor) == CK_OK, "list character");
    for (int i = 0; i < 3; i++) manager->Execute(16);
    require(manager->GetObjectsCount() == 1 && manager->GetObject(0) == actor, "idle retained");
}
static int stop(const CKBehaviorContext &ctx) {
    ctx.CurrentScene->ActivateBeObject(stop_target, FALSE, FALSE); return nop(ctx);
}
static void same_frame_character(CKContext *c) {
    auto x = scene(c);
    auto *actor = static_cast<CKCharacter *>(c->CreateObject(CKCID_CHARACTER));
    auto *animation = static_cast<CKAnimation *>(c->CreateObject(CKCID_ANIMATION));
    require(actor && animation && x.level->AddObject(actor) == CK_OK, "actor and animation");
    animation->SetLength(10); animation->LinkToFrameRate(TRUE, 1000); animation->SetFrame(0);
    require(actor->AddAnimation(animation) == CK_OK && actor->SetActiveAnimation(animation) == CK_OK, "active animation");
    actor->SetAutomaticProcess(TRUE); x.owner->SetPriority(10); actor->SetPriority(0);
    auto *root = graph(c); root->SetType(CKBEHAVIORTYPE_SCRIPT);
    auto *child = block(c); child->SetFunction(stop); connect(c, root, child);
    require(x.owner->AddScript(root) == CK_OK, "owner script");
    x.level->LaunchScene(x.scene, CK_SCENEOBJECTACTIVITY_ACTIVATE, CK_SCENEOBJECTRESET_RESET);
    auto *manager = c->GetBehaviorManager();
    require(manager->AddObject(actor) == CK_OK && manager->AddObject(x.owner) == CK_OK, "list actors");
    manager->SortObjects(); stop_target = actor;
    manager->Execute(2);
    require(!x.scene->IsObjectActive(actor) && animation->GetFrame() == 2, "same-frame processing");
    manager->Execute(3); require(animation->GetFrame() == 2, "removed next frame");
    stop_target = nullptr;
}
static void attach_class(CKContext *c) {
    for (int mode = 0; mode < 3; ++mode) {
        auto *source = static_cast<CKBeObject *>(c->CreateObject(CKCID_3DENTITY));
        auto *receiver = static_cast<CKBeObject *>(c->CreateObject(mode == 2 ? CKCID_CHARACTER : CKCID_BEOBJECT));
        auto *b = block(c); b->SetType(CKBEHAVIORTYPE_SCRIPT); b->SetCompatibleClassID(CKCID_3DENTITY);
        if (mode == 1) { b->SetAsTargetable(TRUE); require(b->UseTarget(TRUE) == CK_OK, "use target"); }
        require(source->AddScript(b) == CK_OK, "source attach");
        CKERROR result = receiver->AddScript(b);
        if (mode == 0) {
            require(result == CKERR_INCOMPATIBLECLASSID && b->GetOwner() == source &&
                    receiver->GetScriptCount() == 0 && source->GetScriptCount() == 1, "incompatible unchanged");
        } else {
            require(result == CK_OK && b->GetOwner() == receiver && receiver->GetScriptCount() == 1, "compatible or target");
            require(receiver->AddScript(b) == CKERR_ALREADYPRESENT && receiver->GetScriptCount() == 1, "duplicate rejected");
        }
    }
}
static void attach_priority(CKContext *c) {
    auto *owner = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
    CKBehavior *scripts[4]; const int priorities[] = {-5, 0, 5, 0};
    for (int i = 0; i < 4; ++i) {
        scripts[i] = block(c); scripts[i]->SetType(CKBEHAVIORTYPE_SCRIPT);
        scripts[i]->SetPriority(priorities[i]); require(owner->AddScript(scripts[i]) == CK_OK, "add ordered script");
    }
    const int order[] = {2, 1, 3, 0};
    for (int i = 0; i < 4; ++i) require(owner->GetScript(i) == scripts[order[i]], "stable descending priority");
}
static void scene_nonmembers(CKContext *c) {
    auto x = scene(c);
    auto *outside = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
    auto *root = block(c); root->SetType(CKBEHAVIORTYPE_SCRIPT);
    require(outside->AddScript(root) == CK_OK, "outside script");
    CKDWORD flags = root->GetFlags(); activated = deactivated = 0;
    for (bool active : {false, true}) {
        x.scene->ActivateScript(root, active, TRUE); x.scene->ActivateBeObject(outside, active, FALSE);
        require(root->GetFlags() == flags && !root->IsActiveInCurrentScene() &&
                !outside->IsActiveInCurrentScene() && activated == 0 && deactivated == 0, "outside activation ignored");
    }
    x.scene->AddObject(outside); x.scene->AddObject(root);
    x.scene->ActivateBeObject(outside, TRUE, FALSE); x.scene->ActivateScript(root, TRUE, TRUE);
    require(activated == 2, "member callbacks"); c->GetBehaviorManager()->Execute(16);
    require(calls[root->GetID()] == 1, "member execution");
}
static void scene_level_script(CKContext *c) {
    auto x = scene(c); auto *root = block(c); root->SetType(CKBEHAVIORTYPE_SCRIPT);
    require(x.level->AddScript(root) == CK_OK, "level script");
    x.scene->AddObject(x.level); x.scene->ActivateBeObject(x.level, TRUE, FALSE);
    c->GetBehaviorManager()->RemoveAllObjects();
    require(c->GetBehaviorManager()->AddObject(x.level) == CK_OK, "listed level");
    x.scene->ActivateBeObject(x.level, FALSE, FALSE);
    require(!x.level->IsActiveInCurrentScene(), "level inactive");
    x.scene->ActivateScript(root, TRUE, TRUE); c->GetBehaviorManager()->Execute(16);
    require(calls[root->GetID()] == 1 && !x.level->IsActiveInCurrentScene(), "level exception executes");
}
static void attach_scene_inheritance(CKContext *c) {
    auto x = scene(c); x.scene->ActivateBeObject(x.owner, TRUE, FALSE); auto *root = graph(c); root->SetType(CKBEHAVIORTYPE_SCRIPT);
    auto *child = block(c); connect(c, root, child);
    require(!root->IsInScene(x.scene), "initially outside");
    require(x.owner->AddScript(root) == CK_OK && root->IsInScene(x.scene), "inherits scene");
    require(!root->IsActiveInCurrentScene(), "membership alone inactive");
    c->GetBehaviorManager()->Execute(16); require(calls[child->GetID()] == 0, "no forced execution");
    x.scene->ActivateScript(root, TRUE, TRUE); c->GetBehaviorManager()->Execute(16);
    require(calls[child->GetID()] == 1, "activation after attach");
    x.level->LaunchScene(x.scene, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT, CK_SCENEOBJECTRESET_SCENEDEFAULT);
    c->GetBehaviorManager()->Execute(16); require(calls[child->GetID()] == 2, "new descriptor default flags");
}
static void deep_graph(CKContext *c) {
    auto *root = graph(c); root->SetType(CKBEHAVIORTYPE_SCRIPT); auto *parent = root;
    for (int i = 0; i < 520; ++i) { auto *nested = graph(c); connect(c, parent, nested); parent = nested; }
    auto *child = block(c); connect(c, parent, child); root->Activate(TRUE, TRUE);
    require(root->Execute(16) == CKBR_OK && calls[child->GetID()] == 1 && !root->IsActive(), "deep leaf executes");
}

static void saved_budget(CKContext *c) {
    auto *root = graph(c); root->SetType(CKBEHAVIORTYPE_SCRIPT);
    auto *child = block(c); connect(c, root, child);
    auto *loop = static_cast<CKBehaviorLink *>(c->CreateObject(CKCID_BEHAVIORLINK));
    child->AddOutput(const_cast<char *>("Out"));
    require(loop && loop->SetInBehaviorIO(child->GetOutput(0)) == CK_OK &&
            loop->SetOutBehaviorIO(child->GetInput(0)) == CK_OK && root->AddSubBehaviorLink(loop) == CK_OK, "loop");
    loop->SetActivationDelay(0); loop->SetInitialActivationDelay(0);
    child->SetFunction([](const CKBehaviorContext &ctx) -> int {
        nop(ctx); ctx.Behavior->ActivateOutput(0); return CKBR_OK;
    });
    for (int budget : {2, 0, -1}) {
        CKStateChunk *chunk = CreateCKStateChunk(0, nullptr); chunk->StartWrite();
        chunk->WriteIdentifier(0x58d621ae); chunk->WriteInt(budget); chunk->CloseChunk();
        require(c->GetBehaviorManager()->LoadData(chunk, nullptr) == CK_OK, "load budget"); delete chunk;
        unsigned before = calls[child->GetID()]; root->Activate(TRUE, TRUE);
        require(root->Execute(16) == CKBR_INFINITELOOP, "budget result");
        require(calls[child->GetID()] - before == unsigned(budget + 1), "max plus one");
    }
    c->GetBehaviorManager()->LoadData(nullptr, nullptr);
    require(c->GetBehaviorManager()->GetBehaviorMaxIteration() == 8000, "null resets default");
}
struct NativeLog { unsigned messages[19]{}; std::vector<CK_ID> nodes, owners; std::vector<unsigned> events;
    CK_ID reject = 0, destination = 0, rejectFirstRollback = 0; unsigned reject_message = 0; };
static CKERROR native_callback(const CKBehaviorContext &ctx) {
    auto *log = static_cast<NativeLog *>(ctx.CallbackArg); require(log != nullptr, "callback argument");
    if (ctx.CallbackMessage < 19) ++log->messages[ctx.CallbackMessage];
    if (ctx.CallbackMessage == CKM_BEHAVIORATTACH || ctx.CallbackMessage == CKM_BEHAVIORDETACH) {
        CK_ID owner = ctx.Behavior->GetOwner() ? ctx.Behavior->GetOwner()->GetID() : 0;
        log->nodes.push_back(ctx.Behavior->GetID()); log->owners.push_back(owner); log->events.push_back(ctx.CallbackMessage);
        if (ctx.Behavior->GetID() == log->rejectFirstRollback && owner == log->destination &&
            ctx.CallbackMessage == CKM_BEHAVIORDETACH) {
            log->rejectFirstRollback = 0;
            return CKBR_GENERICERROR;
        }
        if (log->reject == ctx.Behavior->GetID() && log->reject_message == ctx.CallbackMessage &&
            (ctx.CallbackMessage == CKM_BEHAVIORDETACH || owner == log->destination)) return CKBR_GENERICERROR;
    }
    return ctx.CallbackMessage == CKM_BEHAVIORSETTINGSEDITED ? 123 : CK_OK;
}
static void install_callback(CKBehavior *b, NativeLog *log, CKDWORD mask = CKCB_BEHAVIORALL) {
    auto *p = CreateCKBehaviorPrototype(const_cast<char *>("Callback"));
    p->SetFunction(nop); p->SetBehaviorCallbackFct(native_callback, mask, log);
    require(b->InitFctPtrFromPrototype(p) == CK_OK, "callback binding"); delete p;
}
static void callback_mask(CKContext *c) {
    NativeLog log; auto *b = block(c);
    install_callback(b, &log, CKCB_BEHAVIORLOAD | CKCB_BEHAVIORRESET | CKCB_BEHAVIORSETTINGSEDITED);
    require(b->CallCallbackFunction(CKM_BEHAVIOREDITED) == CK_OK && log.messages[12] == 0, "mask suppresses edited");
    require(b->CallCallbackFunction(CKM_BEHAVIORSETTINGSEDITED) == 123, "callback result");
    b->CallCallbackFunction(CKM_BEHAVIORLOAD); b->CallCallbackFunction(CKM_BEHAVIORRESET);
    b->CallCallbackFunction(CKM_BEHAVIORREADSTATE);
    require(log.messages[11] == 1 && log.messages[9] == 1 && log.messages[14] == 1, "reset and readstate alias");
    install_callback(b, &log, 0); b->CallCallbackFunction(CKM_BEHAVIORLOAD);
    require(log.messages[11] == 1, "zero mask");
}
extern CKERROR CreateVolumeControlBehaviorProto(CKBehaviorPrototype **);
extern CKERROR CreateFrequencyControlBehaviorProto(CKBehaviorPrototype **);
extern CKERROR CreatePanningControlBehaviorProto(CKBehaviorPrototype **);
static CKERROR report_masked_callback(const CKBehaviorContext &) { return 123; }
extern CKERROR CreateKeyboardCameraOrbitProto(CKBehaviorPrototype **);
extern CKERROR CreateMouseCameraOrbitProto(CKBehaviorPrototype **);
extern CKERROR CreateJoystickCameraOrbitProto(CKBehaviorPrototype **);
extern CKERROR CreateGenericCameraOrbitProto(CKBehaviorPrototype **);

static void camera_orbit_masks(CKContext *c) {
    for (auto create : {CreateKeyboardCameraOrbitProto, CreateMouseCameraOrbitProto,
                        CreateJoystickCameraOrbitProto, CreateGenericCameraOrbitProto}) {
        CKBehaviorPrototype *prototype = nullptr;
        require(create(&prototype) == CK_OK && prototype, "camera orbit prototype");
        auto *behavior = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
        require(behavior && behavior->InitFctPtrFromPrototype(prototype) == CK_OK, "bind camera orbit");
        delete prototype;
        behavior->SetCallbackFunction(report_masked_callback);
        for (unsigned message = 0; message < CKM_MAX_BEHAVIOR_CALLBACKS; ++message) {
            bool allowed = message == CKM_BEHAVIORLOAD || message == CKM_BEHAVIORCREATE ||
                           message == CKM_BEHAVIORSETTINGSEDITED;
            require(behavior->CallCallbackFunction(message) == (allowed ? 123 : CK_OK),
                    "camera orbit callback mask");
        }
    }
}

extern CKERROR CreateStatsProto(CKBehaviorPrototype **);
extern CKERROR CreatePixelValueProto(CKBehaviorPrototype **);
extern CKERROR CreateSetMaterialEffectProto(CKBehaviorPrototype **);
static void material_effect_ports(CKContext *c) {
    CKBehaviorPrototype *prototype = nullptr;
    require(CreateSetMaterialEffectProto(&prototype) == CK_OK && prototype, "effect prototype");
    auto *b = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
    require(b && b->InitFromPrototype(prototype) == CK_OK, "initialize effect block");
    delete prototype;
    auto *parent = graph(c);
    require(parent->AddSubBehavior(b) == CK_OK, "attach block to parent graph");
    auto *effect = parent->CreateLocalParameter(const_cast<char *>("Effect"), CKPGUID_MATERIALEFFECT);
    require(effect && b->GetInputParameter(0)->SetDirectSource(effect) == CK_OK, "wire selector");
    int selection = 1;
    require(effect->SetValue(&selection, sizeof(selection)) == CK_OK, "write native effect selector");
    int read = 0;
    if (b->GetInputParameterCount() != 4) {
        throw std::runtime_error("material prototype input count: " + std::to_string(b->GetInputParameterCount()));
    }
    require(b->GetInputParameterValue(0, &read) == CK_OK && read == selection, "read native effect selector");
    auto *renderer = c->GetRenderManager();
    require(renderer && renderer->GetEffectCount() >= 7 &&
            renderer->GetEffectDescription(selection).ParameterType == CKPGUID_TEXGENEFFECT,
            "render manager advertises TexGen parameter type");
    require(c->GetParameterManager()->ParameterGuidToType(CKPGUID_TEXGENEFFECT) >= 0,
            "TexGen type registered with parameter manager");
    require(b->CallCallbackFunction(CKM_BEHAVIOREDITED) == CK_OK && b->GetInputParameterCount() == 5,
            "add effect-specific pin");
    auto *pin = b->GetInputParameter(4);
    require(pin->GetGUID() == CKPGUID_TEXGENEFFECT && strcmp(pin->GetName(), "TexGen Type") == 0,
            "TexGen port description");
    auto *shared = parent->CreateInputParameter(const_cast<char *>("Shared"), CKPGUID_TEXGENEFFECT);
    auto *local = parent->CreateLocalParameter(const_cast<char *>("Local"), CKPGUID_TEXGENEFFECT);
    require(shared && local && shared->SetDirectSource(local) == CK_OK && pin->ShareSourceWith(shared) == CK_OK,
            "set shared chain");
    const CKGUID types[] = {CKPGUID_TEXGENREFEFFECT, CKPGUID_BUMPMAPPARAM, CKPGUID_LIGHT,
                            CKPGUID_COMBINE2TEX, CKPGUID_COMBINE3TEX};
    const char *names[] = {"TexGen Params", "Params", "Light", "Params", "Params"};
    for (selection = 2; selection <= 6; ++selection) {
        effect->SetValue(&selection);
        require(b->CallCallbackFunction(CKM_BEHAVIOREDITED) == CK_OK && b->GetInputParameter(4) == pin &&
                pin->GetGUID() == types[selection - 2] && shared->GetGUID() == types[selection - 2] &&
                strcmp(pin->GetName(), names[selection - 2]) == 0 && local->GetGUID() == CKPGUID_TEXGENEFFECT,
                "retype shared input and stop at local not owned by its parent");
    }
    selection = 1;
    effect->SetValue(&selection);
    require(b->CallCallbackFunction(CKM_BEHAVIOREDITED) == CK_OK && pin->SetDirectSource(local) == CK_OK,
            "wire parent local directly");
    selection = 2;
    effect->SetValue(&selection);
    require(b->CallCallbackFunction(CKM_BEHAVIOREDITED) == CK_OK && local->GetGUID() == CKPGUID_TEXGENREFEFFECT &&
            strcmp(local->GetName(), "TexGen Params") == 0, "retype parent local with input");
    VxEffectDescription withParameter;
    withParameter.Summary = "External typed effect";
    withParameter.ParameterType = CKPGUID_FLOAT;
    withParameter.ParameterDescription = "Gain";
    const int gain = renderer->AddEffect(withParameter);
    VxEffectDescription withoutParameter;
    withoutParameter.Summary = "External empty effect";
    const int empty = renderer->AddEffect(withoutParameter);
    require(gain == 7 && empty == 8, "appended selector indices");
    selection = gain;
    effect->SetValue(&selection);
    require(b->CallCallbackFunction(CKM_BEHAVIOREDITED) == CK_OK && b->GetInputParameter(4) == pin &&
            pin->GetGUID() == CKPGUID_FLOAT && pin->GetDirectSource() == local &&
            local->GetGUID() == CKPGUID_FLOAT && strcmp(pin->GetName(), "Gain") == 0,
            "custom effect retypes the same pin and its parent local");
    selection = empty;
    effect->SetValue(&selection);
    const auto removed = pin->GetID();
    require(b->CallCallbackFunction(CKM_BEHAVIOREDITED) == CK_OK && b->GetInputParameterCount() == 4 &&
            !c->GetObject(removed) && c->GetObject(local->GetID()) == local, "delete effect pin and retain source");
    selection = gain;
    effect->SetValue(&selection);
    require(b->CallCallbackFunction(CKM_BEHAVIOREDITED) == CK_OK && b->GetInputParameterCount() == 5 &&
            b->GetInputParameter(4)->GetGUID() == CKPGUID_FLOAT, "recreate custom typed pin");
}

static void dynamic_pixel_ports(CKContext *c) {
    CKGUID addressMode(0x080d38d5, 0x02cf7a30);
    c->GetParameterManager()->RegisterNewEnum(addressMode, const_cast<char *>("Address Mode"),
                                               const_cast<char *>("Wrap=1,Clamp=3"));
    CKBehaviorPrototype *prototype = nullptr;
    require(CreatePixelValueProto(&prototype) == CK_OK && prototype, "pixel prototype");
    auto *pixel = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
    require(pixel && pixel->InitFromPrototype(prototype) == CK_OK, "initialize pixel");
    delete prototype;
    auto *uv = pixel->GetInputParameter(1);
    auto *old_address = pixel->GetInputParameter(2);
    auto *wired = c->CreateCKParameterLocal(const_cast<char *>("UV"), CKPGUID_2DVECTOR);
    require(uv && old_address && wired && uv->SetDirectSource(wired) == CK_OK, "wire vector");
    auto old_id = old_address->GetID();
    int useVector = 0;
    pixel->SetLocalParameterValue(0, &useVector);
    require(pixel->CallCallbackFunction(CKM_BEHAVIORSETTINGSEDITED) == CK_OK &&
            pixel->GetInputParameterCount() == 4 && pixel->GetInputParameter(1) == uv &&
            uv->GetGUID() == CKPGUID_FLOAT && uv->GetDirectSource() == wired &&
            !c->GetObject(old_id), "vector turns into scalar pins without changing the source");
    auto *v = pixel->GetInputParameter(2);
    auto removed = pixel->GetInputParameter(3)->GetID();
    useVector = 1;
    pixel->SetLocalParameterValue(0, &useVector);
    require(pixel->CallCallbackFunction(CKM_BEHAVIORSETTINGSEDITED) == CK_OK &&
            pixel->GetInputParameterCount() == 3 && pixel->GetInputParameter(1) == uv &&
            uv->GetGUID() == CKPGUID_2DVECTOR && pixel->GetInputParameter(2) == v &&
            v->GetGUID() == addressMode && !c->GetObject(removed), "scalar ports turn back into vector form");
}

extern CKERROR CreateObjectCopierProto(CKBehaviorPrototype **);
extern CKERROR CreateCreateStringProto(CKBehaviorPrototype **);
extern CKERROR CreateModifyComponentProto(CKBehaviorPrototype **);
extern void InitializeModifyComponent(CKContext *);
extern void DestroyModifyComponent(CKContext *);
static void modify_component_ports(CKContext *c) {
    InitializeModifyComponent(c);
    CKBehaviorPrototype *prototype = nullptr;
    require(CreateModifyComponentProto(&prototype) == CK_OK && prototype, "modify prototype");
    // InitFromPrototype borrows the pin names used by GetPinIndex in the callback.
    const std::unique_ptr<CKBehaviorPrototype> keep_prototype(prototype);
    auto *b = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
    require(b && b->InitFromPrototype(prototype) == CK_OK, "initialize modify block");
    CKDWORD flags = 0;
    b->SetLocalParameterValue(0, &flags);
    require(b->CallCallbackFunction(CKM_BEHAVIORCREATE) == CK_OK, "create chooses vector");
    b->GetLocalParameterValue(0, &flags);
    require(flags == 0x70000000u, "vector tag");
    flags |= 4;
    b->SetLocalParameterValue(0, &flags);
    require(b->CallCallbackFunction(CKM_BEHAVIORSETTINGSEDITED) == CK_OK &&
            b->GetInputParameterCount() == 2, "add Y");
    auto *y = b->GetInputParameter(1);
    auto y_id = y->GetID();
    flags |= 1;
    b->SetLocalParameterValue(0, &flags);
    require(b->CallCallbackFunction(CKM_BEHAVIORSETTINGSEDITED) == CK_OK &&
            b->GetInputParameterCount() == 3 && b->GetInputParameter(2) == y &&
            strcmp(b->GetInputParameter(1)->GetName(), "X") == 0, "insert X before retained Y");
    auto x_id = b->GetInputParameter(1)->GetID();
    auto *out = b->GetOutputParameter(0);
    b->GetInputParameter(0)->SetGUID(CKPGUID_EULERANGLES);
    require(b->CallCallbackFunction(CKM_BEHAVIOREDITED) == CK_OK &&
            b->GetInputParameterCount() == 1 && !c->GetObject(x_id) && !c->GetObject(y_id) &&
            b->GetOutputParameter(0) == out && out->GetGUID() == CKPGUID_EULERANGLES &&
            b->GetLocalParameter(0)->GetGUID() == CKGUID(0x741f6152, 0x574d1dc3), "retarget output and settings");
    b->GetLocalParameterValue(0, &flags);
    require(flags == 0x40000000u, "reset flags to Euler angles");
    flags |= 16;
    b->SetLocalParameterValue(0, &flags);
    require(b->CallCallbackFunction(CKM_BEHAVIORSETTINGSEDITED) == CK_OK &&
            b->GetInputParameterCount() == 2 && b->GetInputParameter(1)->GetGUID() == CKPGUID_ANGLE &&
            strcmp(b->GetInputParameter(1)->GetName(), "Angle 3") == 0, "use Angle type and name");
    c->DestroyObject(b);
    DestroyModifyComponent(c);
}

static void edited_copy_and_string_ports(CKContext *c) {
    auto make = [c](CKERROR (*create)(CKBehaviorPrototype **)) {
        CKBehaviorPrototype *prototype = nullptr;
        require(create(&prototype) == CK_OK && prototype, "prototype");
        auto *behavior = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
        require(behavior && behavior->InitFromPrototype(prototype) == CK_OK, "initialize block");
        delete prototype;
        return behavior;
    };
    auto *copy = make(CreateObjectCopierProto);
    auto *out = copy->GetOutputParameter(0);
    copy->GetInputParameter(1)->SetGUID(CKPGUID_3DENTITY, FALSE);
    copy->GetInputParameter(1)->SetName(const_cast<char *>("Entity"));
    require(copy->CreateInputParameter(const_cast<char *>("Group"), CKPGUID_GROUP), "second object input");
    require(copy->CallCallbackFunction(CKM_BEHAVIOREDITED) == CK_OK && copy->GetOutputParameterCount() == 2 &&
            copy->GetOutputParameter(0) == out && out->GetGUID() == CKPGUID_3DENTITY &&
            strcmp(out->GetName(), "Entity") == 0 && copy->GetOutputParameter(1)->GetGUID() == CKPGUID_GROUP,
            "Object Copy retypes the original output and adds the second");
    require(copy->RemoveInputParameter(2) && copy->CallCallbackFunction(CKM_BEHAVIOREDITED) == CK_OK &&
            copy->GetOutputParameterCount() == 2, "Object Copy keeps surplus outputs");

    auto *string = make(CreateCreateStringProto);
    const char *names[] = {"Count", "Weight", "Name"};
    const CKGUID types[] = {CKPGUID_INT, CKPGUID_FLOAT, CKPGUID_STRING};
    const char *formats[] = {"%d", "%g", "%s"};
    for (int i = 0; i < 3; ++i) {
        require(string->CreateInputParameter(const_cast<char *>(names[i]), types[i]), "string element input");
    }
    require(string->CallCallbackFunction(CKM_BEHAVIOREDITED) == CK_OK && string->GetLocalParameterCount() == 3,
            "generate string format locals");
    for (int i = 0; i < 3; ++i) {
        auto *local = string->GetLocalParameter(i);
        require((local->GetObjectFlags() & CK_PARAMETEROUT_SETTINGS) && local->GetGUID() == CKPGUID_STRING &&
                strcmp(static_cast<const char *>(local->GetReadDataPtr()), formats[i]) == 0,
                "default format for input type");
    }
    auto *first = string->GetLocalParameter(0);
    auto removed = string->GetLocalParameter(2)->GetID();
    string->GetInputParameter(1)->SetGUID(CKPGUID_FLOAT, FALSE);
    string->GetInputParameter(1)->SetName(const_cast<char *>("Score"));
    require(string->RemoveInputParameter(3) && string->CallCallbackFunction(CKM_BEHAVIOREDITED) == CK_OK &&
            string->GetLocalParameterCount() == 2 && string->GetLocalParameter(0) == first &&
            strcmp(first->GetName(), "Score") == 0 &&
            strcmp(static_cast<const char *>(first->GetReadDataPtr()), "%d") == 0 && !c->GetObject(removed),
            "retain and rename the previous format, destroying the surplus local");
    first->ModifyObjectFlags(0, CK_PARAMETEROUT_SETTINGS);
    require(!(first->GetObjectFlags() & CK_PARAMETEROUT_SETTINGS) &&
            string->CallCallbackFunction(CKM_BEHAVIORLOAD) == CK_OK &&
            (first->GetObjectFlags() & CK_PARAMETEROUT_SETTINGS), "LOAD marks existing locals as settings");
}

static void builtin_callback_bodies(CKContext *c) {
    for (auto create : {CreateKeyboardCameraOrbitProto, CreateMouseCameraOrbitProto}) {
        CKBehaviorPrototype *prototype = nullptr;
        require(create(&prototype) == CK_OK && prototype, "orbit prototype");
        auto *behavior = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
        require(behavior && behavior->InitFromPrototype(prototype) == CK_OK, "initialize orbit");
        delete prototype;
        VxVector authored(2, 3, 4), got;
        behavior->SetLocalParameterValue(1, &authored);
        require(behavior->CallCallbackFunction(CKM_BEHAVIORCREATE) == CK_OK, "orbit create");
        behavior->GetLocalParameterValue(0, &got);
        require(got.x == 12345789.0f, "initial angle sentinel");
        behavior->GetLocalParameterValue(1, &got);
        require(got.x == (create == CreateMouseCameraOrbitProto ? 2.0f : 0.0f), "orbit rotation");
        int off = 0;
        behavior->SetLocalParameterValue(3, &off);
        behavior->SetLocalParameterValue(4, &off);
        require(behavior->CallCallbackFunction(CKM_BEHAVIORSETTINGSEDITED) == CK_OK, "orbit settings");
        for (int pos = 0; pos < 11; pos++) {
            require(bool(behavior->IsInputParameterEnabled(pos)) == (pos < 3 || pos == 8), "orbit pin flags");
        }
    }
    auto *pm = c->GetParameterManager();
    for (auto guid : {CKGUID(0xfe82e7c, 0x98173f), CKGUID(0x3b542289, 0x2f627abb),
                      CKGUID(0x54a578a6, 0x53f144d4)}) {
        pm->RegisterNewFlags(guid, const_cast<char *>("Probe Flag"), const_cast<char *>("Enabled=1"));
    }
    CKBehaviorPrototype *prototype = nullptr;
    require(CreateStatsProto(&prototype) == CK_OK && prototype, "statistics prototype");
    auto *stats = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
    require(stats && stats->InitFromPrototype(prototype) == CK_OK, "initialize statistics");
    delete prototype;
    int flags[] = {0, 0x42, 0x04, 0x10};
    for (int i = 0; i < 4; i++) stats->SetLocalParameterValue(i, &flags[i]);
    require(stats->CallCallbackFunction(CKM_BEHAVIORSETTINGSEDITED) == CK_OK, "statistics settings");
    for (int i = 0; i < 19; i++) {
        require(bool(stats->IsOutputParameterEnabled(i)) == (i == 2 || i == 7 || i == 11 || i == 18),
                "statistics output flags");
    }
}

static void sound_control_masks(CKContext *c) {
    for (auto create : {CreateVolumeControlBehaviorProto, CreateFrequencyControlBehaviorProto,
                        CreatePanningControlBehaviorProto}) {
        CKBehaviorPrototype *prototype = nullptr;
        require(create(&prototype) == CK_OK && prototype, "sound control prototype");
        auto *behavior = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
        require(behavior && behavior->InitFctPtrFromPrototype(prototype) == CK_OK, "bind sound control");
        delete prototype;
        behavior->SetCallbackFunction(report_masked_callback);
        for (unsigned message = 0; message < CKM_MAX_BEHAVIOR_CALLBACKS; ++message) {
            int expected = message == CKM_BEHAVIORLOAD ? 123 : CK_OK;
            require(behavior->CallCallbackFunction(message) == expected, "only LOAD reaches sound control");
        }
    }
}
static CKERROR reject_copy_attach(const CKBehaviorContext &ctx) {
    native_callback(ctx);
    return ctx.CallbackMessage == CKM_BEHAVIORATTACH ? CKBR_GENERICERROR : CK_OK;
}
static void copy_attach_callback(CKContext *c) {
    NativeLog log;
    auto *owner = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
    auto *root = graph(c); root->SetType(CKBEHAVIORTYPE_SCRIPT);
    auto *child = block(c); connect(c, root, child);
    require(owner->AddScript(root) == CK_OK, "owned template");
    auto *p = CreateCKBehaviorPrototype(const_cast<char *>("Copy Observer"));
    p->SetFunction(nop);
    p->SetBehaviorCallbackFct(reject_copy_attach, CKCB_BEHAVIORALL, &log);
    auto *source = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
    require(source->InitFromPrototype(p) == CK_OK, "initialize callback prototype");
    require(log.messages[7] == 0, "creation sends no CREATE callback");
    c->DestroyObject(source);
    require(log.messages[2] == 0, "deletion sends no DELETE callback");
    require(child->InitFctPtrFromPrototype(p) == CK_OK, "install copy callback");
    delete p;
    CKDependenciesContext deps(c);
    deps.StartDependencies(nullptr);
    CK_ID id = child->GetID();
    deps.AddObjects(&id, 1);
    deps.Copy();
    auto *copy = static_cast<CKBehavior *>(deps.GetObjects(0));
    require(copy && copy != child && copy->GetOwner() == owner, "copy succeeds despite callback return");
    require(log.nodes == std::vector<CK_ID>{copy->GetID()} &&
            log.owners == std::vector<CK_ID>{owner->GetID()}, "remap ATTACH sees copy and retained owner");
    require(copy->GetFunction() == child->GetFunction(), "function copied");
    child->SetCallbackFunction(nullptr);
    copy->SetCallbackFunction(nullptr);
}
static void owner_rollback(CKContext *c) {
    for (unsigned mode = 0; mode < 4; ++mode) {
        auto *source = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
        auto *destination = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
        auto *root = mode < 2 ? block(c) : graph(c); root->SetType(CKBEHAVIORTYPE_SCRIPT);
        auto *a = mode < 2 ? root : block(c); CKBehavior *b = nullptr;
        if (mode >= 2) { b = block(c); require(root->AddSubBehavior(a) == CK_OK && root->AddSubBehavior(b) == CK_OK, "children"); }
        require(source->AddScript(root) == CK_OK, "initial owner");
        NativeLog log; log.destination = destination->GetID(); log.reject = mode < 2 ? a->GetID() : b->GetID();
        log.reject_message = mode == 0 ? CKM_BEHAVIORDETACH : CKM_BEHAVIORATTACH;
        if (mode == 3) log.reject = 0;
        install_callback(a, &log); if (b) install_callback(b, &log);
        CKERROR result = root->SetOwner(destination, TRUE);
        require((result == CK_OK) == (mode == 3), "veto result");
        CKBeObject *expected = mode == 3 ? destination : source;
        require(root->GetOwner() == expected && a->GetOwner() == expected && (!b || b->GetOwner() == expected), "rollback owners");
        const unsigned counts[] = {1, 3, 7, 4}; require(log.events.size() == counts[mode], "callback count");
        if (mode == 2) {
            std::vector<CK_ID> nodes = {a->GetID(),a->GetID(),b->GetID(),b->GetID(),b->GetID(),a->GetID(),a->GetID()};
            std::vector<unsigned> messages = {4,3,4,3,3,4,3};
            std::vector<CK_ID> owners = {source->GetID(),destination->GetID(),source->GetID(),destination->GetID(),source->GetID(),destination->GetID(),source->GetID()};
            require(log.nodes == nodes && log.events == messages && log.owners == owners, "rollback trace");
        }
        log.reject = 0; // callback argument must outlive any deletion notifications
        a->SetCallbackFunction(nullptr); if (b) b->SetCallbackFunction(nullptr);
    }
}
static void attach_retries_rollback(CKContext *c) {
    NativeLog log;
    auto *source = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
    auto *destination = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
    auto *root = graph(c); root->SetType(CKBEHAVIORTYPE_SCRIPT);
    auto *a = block(c), *b = block(c); connect(c, root, a); connect(c, root, b);
    require(source->AddScript(root) == CK_OK, "initial script");
    log.destination = destination->GetID();
    log.reject = b->GetID(); log.reject_message = CKM_BEHAVIORATTACH;
    log.rejectFirstRollback = a->GetID();
    install_callback(a, &log); install_callback(b, &log);
    require(destination->AddScript(root) != CK_OK && a->GetOwner() == source && b->GetOwner() == source,
            "second rollback restores both children");
    require(log.events == std::vector<unsigned>{4,3,4,3,3,4,4,3}, "rollback callback sequence");
    require(log.owners[5] == log.destination && log.owners[6] == log.destination &&
            log.owners[7] == source->GetID(), "repeated detach at destination");
    a->SetCallbackFunction(nullptr); b->SetCallbackFunction(nullptr);
}
static void myself_partial_rollback(CKContext *c) {
    NativeLog log;
    auto *owner = static_cast<CKBeObject *>(c->CreateObject(CKCID_3DENTITY));
    auto *destination = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
    auto *root = graph(c); auto *child = block(c); connect(c, root, child);
    auto *local = root->CreateLocalParameter(const_cast<char *>("This"), CKPGUID_BEOBJECT);
    require(local != nullptr, "Myself local");
    local->SetAsMyselfParameter(TRUE);
    require(root->SetOwner(owner, TRUE) == CK_OK, "initial owner");
    require(local->GetGUID() == CKPGUID_3DENTITY && local->GetValueObject() == owner, "initial Myself");
    log.reject = child->GetID(); log.destination = destination->GetID();
    log.reject_message = CKM_BEHAVIORATTACH;
    install_callback(child, &log);
    require(root->SetOwner(destination, TRUE) != CK_OK && root->GetOwner() == owner,
            "child veto restores root owner");
    require(local->GetGUID() == CKPGUID_BEOBJECT && local->GetValueObject() == destination,
            "root Myself keeps the migrated value and type");
    CK_ID previous = owner->GetID();
    require(local->SetValue(&previous) == CKERR_INVALIDPARAMETER &&
            local->GetValueObject() == destination, "ordinary writes to Myself rejected");
    require(root->SetOwner(nullptr, TRUE) == CK_OK && local->GetGUID() == CKPGUID_BEOBJECT &&
            local->GetValueObject() == nullptr, "ownerless Myself");
    child->SetCallbackFunction(nullptr);
}
struct StateLog { CKParameterLocal *graphLocal; int beforeGraph = 0, blockValue = 0; unsigned reads = 0; };
static CKERROR observe_read_state(const CKBehaviorContext &ctx) {
    auto *log = static_cast<StateLog *>(ctx.CallbackArg);
    if (ctx.CallbackMessage == CKM_BEHAVIORREADSTATE) {
        log->graphLocal->GetValue(&log->beforeGraph);
        ctx.Behavior->GetLocalParameterValue(0, &log->blockValue);
        ++log->reads;
    }
    return CK_OK;
}
static void behavior_read_state(CKContext *c) {
    auto *root = graph(c); auto *child = block(c); connect(c, root, child);
    auto *graphLocal = root->CreateLocalParameter(const_cast<char *>("Graph Value"), CKPGUID_INT);
    auto *blockLocal = child->CreateLocalParameter(const_cast<char *>("Block Value"), CKPGUID_INT);
    require(graphLocal && blockLocal, "state locals");
    StateLog log{graphLocal};
    auto *p = CreateCKBehaviorPrototype(const_cast<char *>("State Observer"));
    p->SetFunction(nop); p->SetBehaviorCallbackFct(observe_read_state, CKCB_BEHAVIORREADSTATE, &log);
    require(child->InitFctPtrFromPrototype(p) == CK_OK, "read callback");
    delete p;
    int value = 3; graphLocal->SetValue(&value); blockLocal->SetValue(&value);
    CKStateChunk *state = CKSaveObjectState(root);
    value = 9; graphLocal->SetValue(&value); blockLocal->SetValue(&value);
    require(CKReadObjectState(root, state) == CK_OK, "read behavior state");
    delete state;
    require(log.reads == 1 && log.beforeGraph == 9 && log.blockValue == 9, "child callback before graph locals");
    graphLocal->GetValue(&value); require(value == 3, "graph local restored");
    blockLocal->GetValue(&value); require(value == 9, "block local unchanged");
    auto x = scene(c);
    root->SetType(CKBEHAVIORTYPE_SCRIPT);
    require(x.owner->AddScript(root) == CK_OK && x.scene->SetObjectInitialValue(root, CKSaveObjectState(root)),
            "store script IC");
    log.reads = 0;
    require(c->Reset() == CK_OK && log.reads == 1, "Reset restores the script IC once");
    require(c->Play() == CK_OK && log.reads == 2, "Play force-replays the script IC");
    child->SetCallbackFunction(nullptr);
}
static void deleted_child(CKContext *c) {
    for (bool nested : {false, true}) {
        auto *root = graph(c); root->SetType(CKBEHAVIORTYPE_SCRIPT);
        auto *child = nested ? graph(c) : block(c); connect(c, root, child);
        CKBehavior *leaf = child;
        if (nested) { leaf = block(c); connect(c, child, leaf); }
        CK_ID child_id = child->GetID(), leaf_id = leaf->GetID();
        require(c->DestroyObject(child) == CK_OK, "destroy child");
        require(c->GetObject(child_id) == nullptr && root->GetSubBehaviorCount() == 0, "identity and parent removal");
        root->Activate(TRUE, TRUE); root->Execute(16);
        require(calls[leaf_id] == 0, "deleted leaf not scheduled");
    }
}
static int native_running(const CKBehaviorContext &ctx) { nop(ctx); return CKBR_ACTIVATENEXTFRAME; }
static void relaunch_script_requests(CKContext *c) {
    auto x = scene(c); auto *root = graph(c); root->SetType(CKBEHAVIORTYPE_SCRIPT);
    auto *child = block(c); connect(c, root, child);
    require(x.owner->AddScript(root) == CK_OK, "attach relaunch script");
    x.level->LaunchScene(x.scene, CK_SCENEOBJECTACTIVITY_ACTIVATE, CK_SCENEOBJECTRESET_RESET);
    x.scene->ActivateScript(root, FALSE, FALSE);
    require((root->GetFlags() & CKBEHAVIOR_DEACTIVATENEXTFRAME) != 0, "queued deactivation");
    x.level->LaunchScene(x.scene, CK_SCENEOBJECTACTIVITY_ACTIVATE, CK_SCENEOBJECTRESET_DONOTHING);
    require((root->GetFlags() & CKBEHAVIOR_DEACTIVATENEXTFRAME) == 0, "launch clears request");
    c->GetBehaviorManager()->Execute(16);
    require(calls[child->GetID()] == 1, "launch activation wins");
}
static void pause_resume(CKContext *c) {
    auto x = scene(c); auto *root = graph(c); root->SetType(CKBEHAVIORTYPE_SCRIPT);
    auto *child = block(c); connect(c, root, child); child->SetFunction(native_running);
    require(x.owner->AddScript(root) == CK_OK, "running script");
    static NativeLog log; log = NativeLog{}; install_callback(child, &log); child->SetFunction(native_running);
    auto *unowned = block(c);
    static NativeLog unownedLog; unownedLog = NativeLog{};
    install_callback(unowned, &unownedLog);
    x.level->LaunchScene(x.scene, CK_SCENEOBJECTACTIVITY_ACTIVATE, CK_SCENEOBJECTRESET_RESET);
    require(c->Play() == CK_OK, "play"); c->Process(); unsigned before = calls[child->GetID()];
    require(before == 1 && log.messages[6] == 1, "initial resume");
    c->Pause(); c->Pause(); c->Process();
    require(calls[child->GetID()] == before && log.messages[5] == 1 && child->IsActive(), "paused process retains state");
    c->Play(); c->Play(); c->Process();
    require(calls[child->GetID()] == before + 1 && log.messages[6] == 2, "resume once");
    require(unownedLog.messages[5] == 0 && unownedLog.messages[6] == 0, "unowned block skipped");
    unsigned beforeReset = log.messages[9];
    require(c->Reset() == CK_OK && log.messages[9] == beforeReset + 1 && unownedLog.messages[9] == 0,
            "reset only warns owned behaviors");
    child->SetCallbackFunction(nullptr);
    unowned->SetCallbackFunction(nullptr);
}
static void object_reset(CKContext *c) {
    auto x = scene(c);
    auto *actor = static_cast<CK3dEntity *>(c->CreateObject(CKCID_3DENTITY));
    x.scene->AddObject(actor);
    x.level->LaunchScene(x.scene, CK_SCENEOBJECTACTIVITY_ACTIVATE, CK_SCENEOBJECTRESET_DONOTHING);
    for (unsigned mode = 0; mode < 3; ++mode) {
        VxVector pos(3,0,0); actor->SetPosition(&pos);
        require(x.scene->SetObjectInitialValue(actor, CKSaveObjectState(actor)), "save object ic");
        x.scene->ModifyObjectFlags(actor, mode == 1 ? 0 : CK_SCENEOBJECT_START_RESET, mode == 1 ? CK_SCENEOBJECT_START_RESET : 0);
        pos.x = 9; actor->SetPosition(&pos); x.scene->ActivateBeObject(actor, FALSE, FALSE);
        x.scene->ActivateBeObject(actor, TRUE, mode != 0); actor->GetPosition(&pos);
        require(pos.x == (mode == 2 ? 3 : 9), "reset transition and flags");
        pos.x = 11; actor->SetPosition(&pos); x.scene->ActivateBeObject(actor, TRUE, TRUE); actor->GetPosition(&pos);
        require(pos.x == 11, "active is not reset again");
    }
    x.level->LaunchScene(x.scene, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT, CK_SCENEOBJECTRESET_SCENEDEFAULT);
    VxVector pos; actor->GetPosition(&pos);
    require(pos.x == 3, "relaunch uses a runtime-saved IC");
}
static void long_destination_chain(CKContext *c) {
    CKParameterOut *first = nullptr, *previous = nullptr;
    for (unsigned i = 0; i < 80; ++i) {
        auto *out = c->CreateCKParameterOut(const_cast<char *>("Forward"), CKPGUID_INT);
        require(out != nullptr, "output");
        if (previous) require(previous->AddDestination(out) == CK_OK, "output destination");
        else first = out;
        previous = out;
    }
    auto *result = c->CreateCKParameterLocal(const_cast<char *>("Result"), CKPGUID_INT);
    require(result && previous->AddDestination(result) == CK_OK, "terminal local");
    int written = 271, read = 0;
    require(first->SetValue(&written) == CK_OK && result->GetValue(&read) == CK_OK &&
            read == written, "whole chain publishes");
}
static void nested_group_message(CKContext *c) {
    auto *leaf = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
    require(leaf != nullptr, "message receiver");
    CKBeObject *member = leaf;
    CKGroup *root = nullptr, *shared = nullptr;
    for (unsigned i = 0; i < 40; ++i) {
        root = static_cast<CKGroup *>(c->CreateObject(CKCID_GROUP));
        require(root && root->AddObject(member) == CK_OK, "nested group");
        member = root;
        if (i == 38) shared = root;
    }
    auto *sibling = static_cast<CKGroup *>(c->CreateObject(CKCID_GROUP));
    require(sibling && sibling->AddObject(shared) == CK_OK && root->AddObject(sibling) == CK_OK,
            "shared branch");
    leaf->SetAsWaitingForMessages();
    auto *messages = c->GetMessageManager();
    CKMessageType type = messages->AddMessageType(const_cast<char *>("Nested"));
    require(messages->SendMessageGroup(type, root, nullptr) != nullptr, "group send");
    messages->PostProcess();
    require(leaf->GetLastFrameMessageCount() == 1 &&
            leaf->GetLastFrameMessage(0)->GetMsgType() == type, "one delivery at the shared leaf");
}
static void context_reset_then_play(CKContext *c) {
    auto x = scene(c);
    auto *root = graph(c); root->SetType(CKBEHAVIORTYPE_SCRIPT);
    auto *child = block(c); connect(c, root, child);
    require(x.owner->AddScript(root) == CK_OK, "owned reset script");
    auto *actor = static_cast<CK3dEntity *>(c->CreateObject(CKCID_3DENTITY));
    auto *state = static_cast<CKStateObject *>(c->CreateObject(CKCID_STATE));
    auto *dynamic = c->CreateObject(CKCID_BEOBJECT, nullptr, CK_OBJECTCREATION_DYNAMIC);
    require(actor && state && dynamic, "reset fixtures");
    CK_ID dynamicId = dynamic->GetID();
    x.scene->AddObject(actor);
    VxVector pos(3,0,0); actor->SetPosition(&pos);
    require(x.scene->SetObjectInitialValue(actor, CKSaveObjectState(actor)), "actor IC");
    x.scene->ModifyObjectFlags(actor, CK_SCENEOBJECT_START_RESET, 0);
    x.level->LaunchScene(x.scene, CK_SCENEOBJECTACTIVITY_ACTIVATE, CK_SCENEOBJECTRESET_RESET);
    require(c->Play() == CK_OK, "initial play"); c->Process();
    require(calls[child->GetID()] == 1 && !root->IsActive(), "script completed first execution");
    pos.x = 9; actor->SetPosition(&pos); state->EnterState();

    require(c->Reset() == CK_OK && !c->IsPlaying() && c->IsReseted(), "reset pauses");
    require(!root->IsActive() && root->IsActiveInCurrentScene(), "Launch only restores descriptor");
    actor->GetPosition(&pos);
    require(pos.x == 3 && !state->IsStateActive() && !c->GetObject(dynamicId), "IC, state and dynamic deletion");
    c->Process();
    require(calls[child->GetID()] == 1, "paused process");
    require(c->Play() == CK_OK && root->IsActive() && !c->IsReseted(), "play resets and activates scripts");
    c->Process();
    require(calls[child->GetID()] == 2, "reactivated script");
}
static void scene_transfer(CKContext *c) {
    auto x = scene(c); auto *outside = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
    auto *root = graph(c); root->SetType(CKBEHAVIORTYPE_SCRIPT);
    auto *child = block(c); connect(c, root, child); require(x.owner->AddScript(root) == CK_OK, "original script");
    x.level->LaunchScene(x.scene, CK_SCENEOBJECTACTIVITY_ACTIVATE, CK_SCENEOBJECTRESET_RESET);
    CK_ID id = root->GetID(); require(x.owner->RemoveScript(id) == root && outside->AddScript(root) == CK_OK, "transfer out");
    require(!root->IsInScene(x.scene), "old scene removed");
    x.scene->ActivateScript(root, TRUE, TRUE); c->GetBehaviorManager()->Execute(16);
    require(calls[child->GetID()] == 0, "outside activation ignored");
    require(outside->RemoveScript(id) == root && x.owner->AddScript(root) == CK_OK, "transfer in");
    x.level->LaunchScene(x.scene, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT, CK_SCENEOBJECTRESET_SCENEDEFAULT);
    c->GetBehaviorManager()->Execute(16); require(calls[child->GetID()] == 1, "new scene relaunch");
}

struct ManagerVisit {
    char mark;
    bool playing, reset;
    float position;
    bool operator==(const ManagerVisit &) const = default;
};
struct ManagerLog {
    CK3dEntity *actor;
    std::vector<ManagerVisit> visits;
    void record(CKContext *context, char mark) {
        VxVector pos;
        actor->GetPosition(&pos);
        visits.push_back({mark, bool(context->IsPlaying()), bool(context->IsReseted()), pos.x});
    }
};

class LifecycleManager : public CKBaseManager {
public:
    LifecycleManager(CKContext *c, char mark, ManagerLog &log)
        : CKBaseManager(c, CKGUID(0x3a7d2e88, mark), const_cast<char *>("Lifecycle Probe")),
          context(c), mark(mark), log(log) {
        require(c->RegisterNewManager(this) == CK_OK, "register lifecycle manager");
    }
    CKDWORD GetValidFunctionsMask() override {
        return CKMANAGER_FUNC_OnCKReset | CKMANAGER_FUNC_OnCKPostReset |
               CKMANAGER_FUNC_OnCKPause | CKMANAGER_FUNC_OnCKPlay;
    }
    int GetFunctionPriority(CKMANAGER_FUNCTIONS phase) override {
        bool prefersA = phase == CKMANAGER_FUNC_OnCKReset || phase == CKMANAGER_FUNC_OnCKPause;
        return prefersA == (mark == 'A') ? 10 : -10;
    }
    CKERROR OnCKReset() override { return record(); }
    CKERROR OnCKPostReset() override { return record(); }
    CKERROR OnCKPause() override { return record(); }
    CKERROR OnCKPlay() override { return record(); }
private:
    CKERROR record() { log.record(context, mark); return CK_OK; }
    CKContext *context;
    char mark;
    ManagerLog &log;
};

static CKERROR observe_manager_behavior(const CKBehaviorContext &ctx) {
    auto message = ctx.CallbackMessage;
    if (message == CKM_BEHAVIORRESET || message == CKM_BEHAVIORPAUSE || message == CKM_BEHAVIORRESUME)
        static_cast<ManagerLog *>(ctx.CallbackArg)->record(ctx.Context, 's');
    return CK_OK;
}

static void manager_lifecycle(CKContext *c) {
    auto x = scene(c);
    auto *actor = static_cast<CK3dEntity *>(c->CreateObject(CKCID_3DENTITY));
    require(actor && x.level->AddObject(actor) == CK_OK, "actor in Level");
    VxVector position(3,0,0);
    actor->SetPosition(&position);
    require(x.scene->SetObjectInitialValue(actor, CKSaveObjectState(actor)), "actor initial value");
    x.scene->SetObjectFlags(actor, static_cast<CK_SCENEOBJECT_FLAGS>(
        CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET));
    position.x = 7;
    actor->SetPosition(&position);

    ManagerLog log{actor, {}};
    new LifecycleManager(c, 'A', log);
    new LifecycleManager(c, 'B', log);
    auto *prototype = CreateCKBehaviorPrototype(const_cast<char *>("Lifecycle Observer"));
    prototype->SetFunction(nop);
    prototype->SetBehaviorCallbackFct(observe_manager_behavior, CKCB_BEHAVIORALL, &log);
    auto *child = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
    require(child && child->InitFromPrototype(prototype) == CK_OK, "initialize observer");
    delete prototype;
    auto *root = graph(c); root->SetType(CKBEHAVIORTYPE_SCRIPT);
    require(root->AddSubBehavior(child) == CK_OK && actor->AddScript(root) == CK_OK, "attach observer");
    require(c->Reset() == CK_OK && c->Play() == CK_OK, "initial reset and play");
    require(log.visits == std::vector<ManagerVisit>{
        {'A',0,1,7}, {'B',0,1,7}, {'s',0,1,7}, {'B',0,1,3}, {'A',0,1,3},
        {'B',1,1,3}, {'s',1,1,3}, {'A',1,1,3}}, "startup order and state");

    log.visits.clear();
    require(c->Pause() == CK_OK && c->Pause() == CK_OK && !c->IsPlaying() &&
            c->Play() == CK_OK && c->Play() == CK_OK, "pause and resume");
    require(log.visits == std::vector<ManagerVisit>{
        {'A',1,0,3}, {'s',1,0,3}, {'B',1,0,3}, {'B',1,0,3}, {'s',1,0,3}, {'A',1,0,3}},
        "pause and resume order and state");

    log.visits.clear();
    position.x = 9;
    actor->SetPosition(&position);
    require(c->Reset() == CK_OK && !c->IsPlaying() && c->Play() == CK_OK, "reset and play");
    require(log.visits == std::vector<ManagerVisit>{
        {'A',1,0,9}, {'B',1,0,9}, {'s',0,1,9}, {'B',0,1,3}, {'A',0,1,3},
        {'B',1,1,3}, {'s',1,1,3}, {'A',1,1,3}}, "reset order and state");
    child->SetCallbackFunction(nullptr);
}

extern int LODPreRender(CKRenderContext *, CKRenderObject *, void *);
static void lod_lifecycle(CKContext *c) {
    auto x = scene(c);
    auto *actor = static_cast<CK3dEntity *>(c->CreateObject(CKCID_3DENTITY));
    require(actor && x.level->AddObject(actor) == CK_OK, "LOD actor");
    auto *lod = new LODManager(c);
    lod->RegisterLODAttribute();
    require(actor->SetAttribute(lod->GetLODAttribute()), "LOD attribute");
    auto callback_present = [&] {
        if (!actor->RemovePreRenderCallBack(LODPreRender, lod)) return false;
        require(actor->AddPreRenderCallBack(LODPreRender, lod), "restore observed LOD callback");
        return true;
    };
    require(c->Reset() == CK_OK && c->Play() == CK_OK && callback_present(), "play installs LOD callback");
    lod->SetGlobalLODFactor(0.75f);
    require(c->Pause() == CK_OK && !callback_present() && lod->IsActiveLODManager(),
            "pause removes callback and keeps configuration");
    require(c->Play() == CK_OK && callback_present() && lod->GetGlobalLODFactor() == 0.75f,
            "resume reinstalls callback and keeps settings");
    require(c->Reset() == CK_OK && !callback_present() && !lod->IsActiveLODManager(),
            "post-reset disables LOD");
    require(c->Play() == CK_OK && callback_present() && lod->GetGlobalLODFactor() == 1.0f,
            "play after reset applies defaults");
}

struct RegistrationLog {
    CK_ID owner, secondary;
    std::string events;
    bool endSawNoObject = false;
};
class RegistrationManager : public CKBaseManager {
public:
    RegistrationManager(CKContext *c, RegistrationLog &log, bool late)
        : CKBaseManager(c, CKGUID(0x63a49f22, late ? 1 : 2), const_cast<char *>("Registration Probe")),
          context(c), log(log), late(late) {
        require(c->RegisterNewManager(this) == CK_OK, "register lifecycle observer");
    }
    ~RegistrationManager() override {
        if (!late) log.events += 'd';
    }
    CKDWORD GetValidFunctionsMask() override {
        CKDWORD common = CKMANAGER_FUNC_OnCKInit | CKMANAGER_FUNC_OnCKEnd;
        return late ? common : common | CKMANAGER_FUNC_OnCKPostReset |
            CKMANAGER_FUNC_PreLaunchScene | CKMANAGER_FUNC_PostLaunchScene;
    }
    int GetFunctionPriority(CKMANAGER_FUNCTIONS phase) override {
        return phase == CKMANAGER_FUNC_OnCKEnd && late ? 10 : 0;
    }
    CKERROR OnCKInit() override {
        log.events += late ? 'J' : 'I';
        return CK_OK;
    }
    CKERROR OnCKEnd() override {
        if (!late) log.endSawNoObject = !context->GetObject(log.owner);
        log.events += late ? 'b' : 'a';
        return CK_OK;
    }
    CKERROR OnCKPostReset() override { log.events += 'R'; return CK_OK; }
    CKERROR PreLaunchScene(CKScene *old, CKScene *next) override {
        require(old == context->GetCurrentScene(), "prelaunch still sees previous scene");
        log.events += next->GetID() == log.secondary ? 'p' : 'P';
        return CK_OK;
    }
    CKERROR PostLaunchScene(CKScene *, CKScene *next) override {
        require(next == context->GetCurrentScene(), "postlaunch sees new scene");
        log.events += next->GetID() == log.secondary ? 'q' : 'Q';
        return CK_OK;
    }
private:
    CKContext *context;
    RegistrationLog &log;
    bool late;
};

static void manager_registration_lifecycle(CKContext *) {
    RegistrationLog log{};
    CKContext *c = nullptr;
    require(CKCreateContext(&c, nullptr, 0, 0) == CK_OK, "secondary context");
    auto close = [](CKContext *context) { CKCloseContext(context); };
    std::unique_ptr<CKContext, decltype(close)> guard(c, close);
    auto x = scene(c);
    auto *other = static_cast<CKScene *>(c->CreateObject(CKCID_SCENE));
    require(other && x.level->AddScene(other) == CK_OK, "registration probe scene");
    log.owner = x.owner->GetID();
    log.secondary = other->GetID();
    new RegistrationManager(c, log, false);
    require(log.events == "I", "init during registration");
    require(c->Reset() == CK_OK && c->Play() == CK_OK, "start context");
    new RegistrationManager(c, log, true);
    require(x.level->SetNextActiveScene(other, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT,
                                        CK_SCENEOBJECTRESET_SCENEDEFAULT) == CK_OK, "queue scene");
    require(c->Process() == CK_OK && c->Reset() == CK_OK && c->Play() == CK_OK, "launch and replay scene");
    guard.reset();
    require(log.events == "IRPQJpqRpqbad" && log.endSawNoObject, "manager init, launch and end order");
}

class SamePriorityManager : public CKBaseManager {
public:
    SamePriorityManager(CKContext *c, CKGUID guid, std::string &trace, char mark)
        : CKBaseManager(c, guid, const_cast<char *>("Tie probe")), trace(trace), mark(mark) {
        require(c->RegisterNewManager(this) == CK_OK, "register tied manager");
    }
    CKDWORD GetValidFunctionsMask() override { return CKMANAGER_FUNC_OnCKPause; }
    CKERROR OnCKPause() override { trace += mark; return CK_OK; }
private:
    std::string &trace;
    char mark;
};

static void manager_tie_order(CKContext *c) {
    scene(c);
    for (auto guid : {SOUND_MANAGER_GUID, INPUT_MANAGER_GUID}) {
        if (!c->GetManagerByGuid(guid)) {
            auto *manager = new CKBaseManager(c, guid, const_cast<char *>("Device slot"));
            require(c->RegisterNewManager(manager) == CK_OK, "fill device manager slot");
        }
    }
    require(c->GetManagerCount() == 10, "native table before ties");
    std::string trace;
    new SamePriorityManager(c, CKGUID(0x100, 3), trace, 'A');
    new SamePriorityManager(c, CKGUID(0x200, 1), trace, 'B');
    require(c->Reset() == CK_OK && c->Play() == CK_OK && c->Pause() == CK_OK && trace == "BA",
            "a fresh collision prepends");
    new SamePriorityManager(c, CKGUID(0x103, 2), trace, 'C');
    require(c->Play() == CK_OK && c->Pause() == CK_OK && trace == "BAABC",
            "rehash reverses the surviving collision chain");
}

class SwitchingManager : public CKBaseManager {
public:
    SwitchingManager(CKContext *c, char mark, std::string &trace, bool companion = false)
        : CKBaseManager(c, CKGUID(companion ? 0x9a72 : 0x9a71, 1), const_cast<char *>("Switching Probe")),
          mark(mark), trace(trace), companion(companion) {}
    CKDWORD GetValidFunctionsMask() override {
        return CKMANAGER_FUNC_PreProcess | CKMANAGER_FUNC_PostProcess |
               (companion ? 0 : CKMANAGER_FUNC_OnCKInit | CKMANAGER_FUNC_OnCKEnd);
    }
    int GetFunctionPriority(CKMANAGER_FUNCTIONS phase) override {
        if (!companion) return 0;
        return phase == CKMANAGER_FUNC_PreProcess ? 1 : -1;
    }
    CKERROR OnCKInit() override { if (!companion) trace += mark; return CK_OK; }
    CKERROR OnCKEnd() override { if (!companion) trace += char(mark - 'A' + 'a'); return CK_OK; }
    CKERROR PreProcess() override { trace += mark; return CK_OK; }
    CKERROR PostProcess() override { trace += char(mark - 'A' + 'a'); return CK_OK; }
private:
    char mark;
    std::string &trace;
    bool companion;
};

static void manager_replacement_and_frame_order(CKContext *) {
    std::string trace;
    CKContext *c = nullptr;
    require(CKCreateContext(&c, nullptr, 0, 0) == CK_OK, "replacement context");
    auto close = [](CKContext *context) { CKCloseContext(context); };
    std::unique_ptr<CKContext, decltype(close)> guard(c, close);
    scene(c);
    auto *a = new SwitchingManager(c, 'A', trace);
    auto *b = new SwitchingManager(c, 'B', trace);
    auto *companion = new SwitchingManager(c, 'C', trace, true);
    require(c->RegisterNewManager(a) == CK_OK && c->RegisterNewManager(b) == CKERR_ALREADYPRESENT &&
            c->RegisterNewManager(companion) == CK_OK && c->HasManagerDuplicates(b) && trace == "A", "second provider stays inactive");
    require(c->Reset() == CK_OK && c->Play() == CK_OK && c->Process() == CK_OK && trace == "ACAac", "active frame order");
    c->ActivateManager(b, TRUE);
    require(c->HasManagerDuplicates(a) && c->GetManagerByGuid(b->GetGuid()) == b &&
            c->Process() == CK_OK && trace == "ACAacaBCBbc", "end displaced provider before replacement init");
    c->ActivateManager(b, FALSE);
    c->ActivateManager(b, FALSE);
    require(c->Process() == CK_OK, "frame without either provider");
    c->ActivateManager(a, TRUE);
    guard.reset();
    if (trace != "ACAacaBCBbcbCcAaBb") throw std::runtime_error("replacement event trace: " + trace);
}

#ifdef NMO_PROBE_SDL_INPUT
static void input_lifecycle(CKContext *c) {
    scene(c);
    auto *input = new SdlInputManager(c);
    require(c->Reset() == CK_OK && c->Play() == CK_OK, "start input context");
    auto key = [](SDL_Scancode scancode) {
        SDL_Event event{};
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.scancode = scancode;
        event.key.down = true;
        require(SDL_PushEvent(&event), "push a key event");
    };
    key(SDL_SCANCODE_A);
    require(c->Process() == CK_OK && input->GetNumberOfKeyInBuffer() == 1, "published key event");
    input->ShowCursor(FALSE);
    require(c->Pause() == CK_OK && !input->GetCursorVisibility(), "pause retains requested visibility");
    key(SDL_SCANCODE_B);
    require(c->Play() == CK_OK && !input->GetCursorVisibility(), "play uses requested visibility");
    require(c->Process() == CK_OK && input->GetNumberOfKeyInBuffer() == 0, "queued pause event discarded");
    key(SDL_SCANCODE_A);
    require(c->Process() == CK_OK && input->GetNumberOfKeyInBuffer() == 1, "new input after resume");
    require(c->Reset() == CK_OK && input->GetCursorVisibility() && input->GetNumberOfKeyInBuffer() == 0,
            "reset clears input and restores logical cursor visibility");
    require(input->IsKeyboardAttached(), "native input provider is attached");
    c->ActivateManager(input, FALSE);
    require(!input->IsKeyboardAttached(), "deactivation removes native event watch");
    c->ActivateManager(input, TRUE);
    require(input->IsKeyboardAttached(), "reactivation reinstalls native event watch");
}
#endif

#ifdef NMO_PROBE_SDL_SOUND
static void sound_lifecycle(CKContext *c) {
    auto x = scene(c);
    auto *manager = new SdlSoundManager(c);
    auto *sound = static_cast<CKWaveSound *>(c->CreateObject(CKCID_WAVESOUND));
    require(manager->IsInitialized() && sound && x.level->AddObject(sound) == CK_OK, "dummy sound device");
    CKWaveFormat format{1, 1, 44100, 88200, 2, 16, 0};
    require(sound->Create(CK_WAVESOUND_BACKGROUND, &format, 88200) == CK_OK, "create PCM source");
    require(c->Reset() == CK_OK && c->Play() == CK_OK, "start sound context");
    sound->SetLoopMode(TRUE);
    sound->Play();
    require(sound->IsPlaying() && !sound->IsPaused(), "started sound");
    require(c->Pause() == CK_OK && !sound->IsPlaying() && sound->IsPaused(), "pause sound");
    require(c->Play() == CK_OK && sound->IsPlaying() && !sound->IsPaused(), "resume sound");
    auto *other = static_cast<CKScene *>(c->CreateObject(CKCID_SCENE));
    require(other && x.level->AddScene(other) == CK_OK, "secondary audio scene");
    require(x.level->LaunchScene(other, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT,
                                 CK_SCENEOBJECTRESET_DONOTHING) == CK_OK &&
            !sound->IsPlaying() && sound->IsPaused(), "off-scene sound pauses");
    require(x.level->LaunchScene(x.scene, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT,
                                 CK_SCENEOBJECTRESET_DONOTHING) == CK_OK &&
            !sound->IsPlaying() && sound->IsPaused(), "returning alone does not resume the sound");
    require(c->Reset() == CK_OK && !sound->IsPlaying(), "reset stops sound");
    require(c->Play() == CK_OK && !sound->IsPlaying(), "play after reset leaves it stopped");
    sound->Play();
    require(sound->IsPlaying(), "playing before provider shutdown");
    c->ActivateManager(manager, FALSE);
    require(!manager->IsInitialized() && !sound->IsPlaying(), "deactivation closes playback and stops sound");
    sound->Play();
    require(!sound->IsPlaying(), "inactive provider cannot start playback");
    c->ActivateManager(manager, TRUE);
    require(manager->IsInitialized() && !sound->IsPlaying(), "reactivation reopens playback without restarting old sound");
    require(sound->Create(CK_WAVESOUND_BACKGROUND, &format, 88200) == CK_OK, "recreate the in-memory PCM source");
    CK_ID id = sound->GetID();
    sound->Play();
    require(sound->IsPlaying() && c->DestroyObject(sound) == CK_OK && !c->GetObject(id),
            "delete playing sound");
}
#endif

static void inherited_script_ic(CKContext *c) {
    auto x = scene(c);
    auto *root = graph(c); root->SetType(CKBEHAVIORTYPE_SCRIPT);
    auto *local = root->CreateLocalParameter(const_cast<char *>("Value"), CKPGUID_INT);
    require(local != nullptr, "initial local");
    CKStateChunk *activity = CreateCKStateChunk(CKCID_BEHAVIOR, nullptr);
    activity->StartWrite();
    activity->WriteIdentifier(CK_STATESAVE_BEHAVIORSINGLEACTIVITY);
    activity->WriteDword(CK_SCENEOBJECT_START_DEACTIVATE | CK_SCENEOBJECT_START_RESET |
                         CK_SCENEOBJECT_INTERNAL_IC);
    activity->CloseChunk();
    require(root->Load(activity, nullptr) == CK_OK, "register saved activity");
    delete activity;
    int value = 3; local->SetValue(&value);
    require(x.owner->AddScript(root) == CK_OK && root->IsInScene(x.scene) &&
            !root->IsActiveInCurrentScene(), "joins with inherited inactive descriptor");
    require(x.scene->GetObjectInitialValue(root) != nullptr, "initial value captured");
    value = 9; local->SetValue(&value);
    x.level->LaunchScene(x.scene, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT, CK_SCENEOBJECTRESET_SCENEDEFAULT);
    local->GetValue(&value); require(value == 3, "launch restores captured local");
    require(x.owner->RemoveScript(root->GetID()) == root && !root->IsInScene(x.scene) &&
            x.scene->GetObjectInitialValue(root) == nullptr, "remove releases the descriptor's IC");
}

static void independent_scene_transfer(CKContext *c) {
    auto x = scene(c);
    require(x.level->LaunchScene(x.scene, CK_SCENEOBJECTACTIVITY_ACTIVATE,
                                CK_SCENEOBJECTRESET_RESET) == CK_OK, "launch level scene");
    auto make_scene = [&] {
        auto *s = static_cast<CKScene *>(c->CreateObject(CKCID_SCENE));
        require(s != nullptr, "create secondary scene");
        x.level->AddScene(s);
        return s;
    };
    for (bool inherit : {false, true}) {
        auto *target = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
        auto *old = make_scene(), *shared = make_scene(), *joined = make_scene(), *unrelated = make_scene();
        old->AddObject(x.owner); shared->AddObject(x.owner);
        shared->AddObject(target); joined->AddObject(target);
        auto *root = graph(c); root->SetType(CKBEHAVIORTYPE_SCRIPT);
        auto *child = block(c); connect(c, root, child);
        require(x.owner->AddScript(root) == CK_OK, "original script");
        auto *local = root->CreateLocalParameter(const_cast<char *>("Capture"), CKPGUID_INT);
        require(local != nullptr, "captured local");
        int value = 5;
        local->SetValue(&value);
        unrelated->AddObject(root);
        auto oldFlags = static_cast<CK_SCENEOBJECT_FLAGS>(CK_SCENEOBJECT_START_DEACTIVATE |
                                                        CK_SCENEOBJECT_ACTIVE);
        for (auto *s : {old, shared, unrelated}) s->SetObjectFlags(root, oldFlags);
        require(shared->SetObjectInitialValue(root, CKSaveObjectState(root)) &&
                unrelated->SetObjectInitialValue(root, CKSaveObjectState(root)), "save original values");
        auto *retained = unrelated->GetObjectInitialValue(root);
        CKDWORD newFlags = CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET;
        if (inherit) c->m_ObjectManager->AddSingleObjectActivity(root, newFlags | CK_SCENEOBJECT_INTERNAL_IC);
        activated = deactivated = 0;
        require(x.owner->RemoveScript(root->GetID()) == root && target->AddScript(root) == CK_OK,
                "transfer script");
        require(!root->IsInScene(x.scene) && !root->IsInScene(old), "removed only from old owner scenes");
        for (auto *s : {shared, joined}) {
            require(root->IsInScene(s) && s->GetObjectFlags(root) ==
                    (newFlags | (inherit ? CK_SCENEOBJECT_ACTIVE : 0)), "fresh flags");
            require((s->GetObjectInitialValue(root) != nullptr) == inherit, "fresh initial value");
        }
        require(unrelated->GetObjectFlags(root) == oldFlags &&
                unrelated->GetObjectInitialValue(root) == retained, "unrelated descriptor retained");
        require(activated == 0 && deactivated == 0 && !root->IsActive(), "noncurrent scene never schedules");
        for (int enabled : {0, 1}) {
            CKDependencies deps;
            deps.Resize(CKCID_SCENEOBJECT + 1);
            for (int i = 0; i < deps.Size(); i++) deps[i] = 0;
            deps.m_Flags = CK_DEPENDENCIES_CUSTOM;
            deps[CKCID_SCENEOBJECT] = enabled ? CK_DEPENDENCIES_COPY_SCENEOBJECT_SCENES : 0;
            auto *copy = static_cast<CKBehavior *>(c->CopyObject(root, &deps));
            require(copy && bool(copy->IsInScene(unrelated)) == bool(enabled), "copy scene mask");
            if (enabled) require(unrelated->GetObjectFlags(copy) == oldFlags &&
                                 !unrelated->GetObjectInitialValue(copy), "copy flags, fresh IC slot");
            c->DestroyObject(copy);
        }
        value = 17;
        local->SetValue(&value);
        require(x.level->LaunchScene(joined, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT,
                                     CK_SCENEOBJECTRESET_SCENEDEFAULT) == CK_OK, "launch joined scene");
        local->GetValue(&value);
        require(value == (inherit ? 5 : 17), "secondary scene replays captured local");
        c->DestroyObject(root);
        require(x.level->LaunchScene(x.scene, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT,
                                     CK_SCENEOBJECTRESET_SCENEDEFAULT) == CK_OK, "back to Level scene");
    }
}

struct MigrationLog {
    CKBehavior *root;
    CKBeObject *oldOwner, *newOwner;
    CKScene *oldScene, *newScene;
    CKBehavior *reject{};
    CKDWORD veto{};
    std::vector<CK_ID> nodes;
    std::vector<CKDWORD> messages;
};
static CKERROR observe_migration(const CKBehaviorContext &ctx) {
    if (ctx.CallbackMessage != CKM_BEHAVIORDETACH && ctx.CallbackMessage != CKM_BEHAVIORATTACH) return CK_OK;
    auto &log = *static_cast<MigrationLog *>(ctx.CallbackArg);
    bool detach = ctx.CallbackMessage == CKM_BEHAVIORDETACH;
    require(ctx.Behavior->GetOwner() == (detach ? log.oldOwner : log.newOwner), "callback owner");
    require(bool(log.root->IsInScene(log.oldScene)) == detach && !log.root->IsInScene(log.newScene),
            "callback sees migration scene boundary");
    require(log.oldOwner->GetScriptCount() == (detach ? 1 : 0) && log.newOwner->GetScriptCount() == 0,
            "callback sees migration list boundary");
    log.nodes.push_back(ctx.Behavior->GetID());
    log.messages.push_back(ctx.CallbackMessage);
    return ctx.Behavior == log.reject && ctx.CallbackMessage == log.veto ? CKBR_GENERICERROR : CK_OK;
}
static void migration_callbacks(CKContext *c) {
    auto x = scene(c);
    for (int mode = 0; mode < 3; mode++) {
        MigrationLog log{
            graph(c), static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT)),
            static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT)),
            static_cast<CKScene *>(c->CreateObject(CKCID_SCENE)),
            static_cast<CKScene *>(c->CreateObject(CKCID_SCENE)),
        };
        require(x.level->AddScene(log.oldScene) == CK_OK && x.level->AddScene(log.newScene) == CK_OK,
                "add migration scenes");
        log.oldScene->AddObject(log.oldOwner);
        log.newScene->AddObject(log.newOwner);
        log.root->SetType(CKBEHAVIORTYPE_SCRIPT);
        auto *a = block(c), *b = block(c);
        require(log.root->AddSubBehavior(a) == CK_OK && log.root->AddSubBehavior(b) == CK_OK &&
                log.oldOwner->AddScript(log.root) == CK_OK, "original graph");
        auto *prototype = CreateCKBehaviorPrototype(const_cast<char *>("Migration Observer"));
        prototype->SetFunction(nop);
        prototype->SetBehaviorCallbackFct(observe_migration, CKCB_BEHAVIORALL, &log);
        require(a->InitFctPtrFromPrototype(prototype) == CK_OK && b->InitFctPtrFromPrototype(prototype) == CK_OK,
                "migration observers");
        delete prototype;
        if (mode != 0) log.reject = a;
        log.veto = mode == 1 ? CKM_BEHAVIORDETACH : CKM_BEHAVIORATTACH;
        bool removed = log.oldOwner->RemoveScript(log.root->GetID()) == log.root;
        bool added = removed && log.newOwner->AddScript(log.root) == CK_OK;
        a->SetCallbackFunction(nullptr);
        b->SetCallbackFunction(nullptr);
        require(removed == (mode != 1) && added == (mode == 0), "migration result");
        const size_t counts[] = {4, 1, 3};
        require(log.nodes.size() == counts[mode], "migration callback count");
        for (size_t i = 0; i < log.nodes.size(); i++) {
            require(log.nodes[i] == (i % 2 == 0 ? a : b)->GetID() &&
                    log.messages[i] == (i < 2 ? CKM_BEHAVIORDETACH : CKM_BEHAVIORATTACH), "migration callback order");
        }
        require(log.root->GetOwner() == (mode == 0 ? log.newOwner : mode == 1 ? log.oldOwner : nullptr),
                "owner after migration");
        require(bool(log.root->IsInScene(log.oldScene)) == (mode == 1) &&
                bool(log.root->IsInScene(log.newScene)) == (mode == 0), "memberships after migration");
    }
}
struct NestedMigration {
    CKBehavior *script;
    CKBeObject *from, *to;
    unsigned calls = 0;
};
static CKERROR observe_nested_migration(const CKBehaviorContext &ctx) {
    if (ctx.CallbackMessage != CKM_BEHAVIORDETACH) return CK_OK;
    auto &nested = *static_cast<NestedMigration *>(ctx.CallbackArg);
    ++nested.calls;
    require(nested.from->RemoveScript(nested.script->GetID()) == nested.script &&
            nested.to->AddScript(nested.script) == CK_OK, "migrate independent script during detach");
    return CK_OK;
}
static void disjoint_migration_reentry(CKContext *c) {
    auto x = scene(c);
    auto *destination = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
    auto *nestedOwner = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
    auto *nestedDestination = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
    auto *outer = graph(c), *inner = graph(c), *child = block(c);
    outer->SetType(CKBEHAVIORTYPE_SCRIPT);
    inner->SetType(CKBEHAVIORTYPE_SCRIPT);
    require(outer->AddSubBehavior(child) == CK_OK && x.owner->AddScript(outer) == CK_OK &&
            nestedOwner->AddScript(inner) == CK_OK, "owned independent scripts");
    NestedMigration nested{inner, nestedOwner, nestedDestination};
    auto *prototype = CreateCKBehaviorPrototype(const_cast<char *>("Nested Migration"));
    prototype->SetFunction(nop);
    prototype->SetBehaviorCallbackFct(observe_nested_migration, CKCB_BEHAVIORDETACH, &nested);
    require(child->InitFctPtrFromPrototype(prototype) == CK_OK, "nested migration observer");
    delete prototype;
    require(x.owner->RemoveScript(outer->GetID()) == outer && destination->AddScript(outer) == CK_OK,
            "complete outer migration");
    child->SetCallbackFunction(nullptr);
    require(nested.calls == 1 && outer->GetOwner() == destination && inner->GetOwner() == nestedDestination &&
            x.owner->GetScriptCount() == 0 && nestedOwner->GetScriptCount() == 0 &&
            destination->GetScriptCount() == 1 && nestedDestination->GetScriptCount() == 1,
            "reentry preserves both sets of ownership");
}

struct AttachReentry {
    CKBeObject *destination;
    CKBehavior *root;
    bool fail_allocation;
    unsigned calls = 0;
    CKERROR nested = CKERR_INVALIDPARAMETER;
};
static CKERROR observe_reentrant_attach(const CKBehaviorContext &ctx) {
    if (ctx.CallbackMessage != CKM_BEHAVIORATTACH) return CK_OK;
    auto &state = *static_cast<AttachReentry *>(ctx.CallbackArg);
    if (state.calls++ == 0) {
        if (state.fail_allocation) fail_new_size = sizeof(XObjectPointerArray);
        else state.nested = state.destination->AddScript(state.root);
    }
    return CK_OK;
}

static void migration_alloc_failure_and_same_tree_reentry(CKContext *c) {
    auto x = scene(c);
    for (bool fail : {false, true}) {
        auto *destination = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
        auto *root = graph(c), *child = block(c);
        root->SetType(CKBEHAVIORTYPE_SCRIPT);
        require(root->AddSubBehavior(child) == CK_OK && x.owner->AddScript(root) == CK_OK, "owned tree");
        AttachReentry state{destination, root, fail};
        auto *prototype = CreateCKBehaviorPrototype(const_cast<char *>("Reentrant Attach"));
        prototype->SetFunction(nop);
        prototype->SetBehaviorCallbackFct(observe_reentrant_attach, CKCB_BEHAVIORATTACH, &state);
        require(child->InitFctPtrFromPrototype(prototype) == CK_OK, "attach observer");
        delete prototype;
        require(x.owner->RemoveScript(root->GetID()) == root, "detach original owner");
        unsigned before = failed_new_calls;
        bool threw = false;
        CKERROR status = CKERR_INVALIDPARAMETER;
        try {
            status = destination->AddScript(root);
        } catch (const std::bad_alloc &) {
            threw = true;
        }
        fail_new_size = 0;
        child->SetCallbackFunction(nullptr);
        require(state.calls == 1 && root->GetOwner() == destination && x.owner->GetScriptCount() == 0,
                "owner is published before script list allocation");
        if (fail) {
            require(threw && failed_new_calls == before + 1 && destination->GetScriptCount() == 0,
                    "native heap failure leaves assigned owner with an empty script list");
            require(destination->AddScript(root) == CK_OK && destination->GetScriptCount() == 1,
                    "retry completes the native script list");
        } else {
            require(!threw && status == CK_OK && state.nested == CK_OK && destination->GetScriptCount() == 2 &&
                    destination->GetScript(0) == root && destination->GetScript(1) == root,
                    "native same-tree reentry publishes the same script twice");
        }
    }
}

struct DetachReentry {
    CKBeObject *owner;
    CKBehavior *root;
    unsigned calls = 0;
    bool nested_removed = false;
#if defined(__unix__) || defined(__APPLE__)
    int signal_fd = -1;
#endif
};

static CKERROR remove_during_detach(const CKBehaviorContext &ctx) {
    auto &state = *static_cast<DetachReentry *>(ctx.CallbackArg);
    if (ctx.CallbackMessage == CKM_BEHAVIORDETACH && state.calls++ == 0) {
        state.nested_removed = state.owner->RemoveScript(state.root->GetID()) == state.root;
#if defined(__unix__) || defined(__APPLE__)
        if (state.signal_fd >= 0 && state.nested_removed && state.owner->GetScriptCount() == 0) {
            const char removed = 'R';
            require(write(state.signal_fd, &removed, 1) == 1, "report inner removal");
        }
#endif
    }
    return CK_OK;
}

static void same_tree_detach_reentry(CKContext *c) {
    auto x = scene(c);
    auto *root = graph(c), *sibling = graph(c), *child = block(c);
    root->SetType(CKBEHAVIORTYPE_SCRIPT);
    sibling->SetType(CKBEHAVIORTYPE_SCRIPT);
    require(root->AddSubBehavior(child) == CK_OK && x.owner->AddScript(root) == CK_OK &&
            x.owner->AddScript(sibling) == CK_OK && x.owner->GetScript(0) == root,
            "the migrating script precedes its sibling in the owner list");
    DetachReentry state{x.owner, root};
    auto *prototype = CreateCKBehaviorPrototype(const_cast<char *>("Reentrant Detach"));
    prototype->SetFunction(nop);
    prototype->SetBehaviorCallbackFct(remove_during_detach, CKCB_BEHAVIORDETACH, &state);
    require(child->InitFctPtrFromPrototype(prototype) == CK_OK, "detach observer");
    delete prototype;
    auto *removed = x.owner->RemoveScript(root->GetID());
    child->SetCallbackFunction(nullptr);
    require(removed == root && state.calls == 2 && state.nested_removed && !root->GetOwner(),
            "both removals accept the same tree");
    require(x.owner->GetScriptCount() == 0 && sibling->GetOwner() == x.owner && sibling->IsInScene(x.scene),
            "outer removal loses the shifted sibling entry while its owner and scene survive");
}

#if defined(__unix__) || defined(__APPLE__)
static int isolate_single_script_detach() {
    int mark[2];
    if (pipe(mark) != 0) return 1;
    const pid_t child = fork();
    if (child == 0) {
        close(mark[0]);
        const rlimit disabled{0, 0};
        if (setrlimit(RLIMIT_CORE, &disabled) != 0) _exit(2);
        try {
            SetProcessorSpecific_FunctionsPtr();
            require(CKStartUp() == CK_OK, "startup");
            CKContext *context = nullptr;
            require(CKCreateContext(&context, nullptr, 0, 0) == CK_OK, "context");
            auto x = scene(context);
            auto *root = graph(context), *observer = block(context);
            root->SetType(CKBEHAVIORTYPE_SCRIPT);
            require(root->AddSubBehavior(observer) == CK_OK && x.owner->AddScript(root) == CK_OK &&
                    x.owner->GetScriptCount() == 1, "exactly one owned script");
            DetachReentry state{x.owner, root};
            state.signal_fd = mark[1];
            auto *prototype = CreateCKBehaviorPrototype(const_cast<char *>("Single Script Detach"));
            prototype->SetFunction(nop);
            prototype->SetBehaviorCallbackFct(remove_during_detach, CKCB_BEHAVIORDETACH, &state);
            require(observer->InitFctPtrFromPrototype(prototype) == CK_OK, "detach observer");
            delete prototype;
            x.owner->RemoveScript(root->GetID());
            _exit(3);
        } catch (const std::exception &error) {
            std::fprintf(stderr, "Single script setup failed: %s\n", error.what());
            _exit(4);
        }
    }
    close(mark[1]);
    if (child < 0) { close(mark[0]); return 1; }
    int status = 0;
    pid_t waited;
    do { waited = waitpid(child, &status, 0); } while (waited < 0 && errno == EINTR);
    char removed = 0;
    const ssize_t count = read(mark[0], &removed, 1);
    close(mark[0]);
    if (waited == child && count == 1 && removed == 'R' && WIFSIGNALED(status) &&
        (WTERMSIG(status) == SIGSEGV || WTERMSIG(status) == SIGBUS)) {
        std::puts("PASS Single-script outer removal faults after the nested removal empties the list");
        return 0;
    }
    std::fprintf(stderr, "Unexpected single-script reentry outcome (wait status %d, inner marker %c)\n", status, removed);
    return 1;
}
#endif

static void migration_late_heap_failures(CKContext *c) {
    auto x = scene(c);
    auto *destination = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
    auto *other = static_cast<CKScene *>(c->CreateObject(CKCID_SCENE));
    require(x.level->AddScene(other) == CK_OK, "destination scene");
    other->AddObject(destination);
    for (int i = 0; i < 2; ++i) {
        auto *existing = graph(c);
        existing->SetType(CKBEHAVIORTYPE_SCRIPT);
        require(destination->AddScript(existing) == CK_OK, "fill the destination script array");
    }
    auto transfer = [&](CKBehavior *root, size_t size, bool array) {
        require(x.owner->AddScript(root) == CK_OK && x.owner->RemoveScript(root->GetID()) == root,
                "detach freshly attached root");
        unsigned before = failed_new_calls;
        fail_new_array = array;
        fail_new_size = size;
        bool caught = false;
        try { destination->AddScript(root); }
        catch (const std::bad_alloc &) { caught = true; }
        fail_new_array = false;
        fail_new_size = 0;
        require(caught && failed_new_calls == before + 1 && root->GetOwner() == destination,
                "allocation fails after owner assignment");
    };
    auto *growth = graph(c);
    growth->SetType(CKBEHAVIORTYPE_SCRIPT);
    transfer(growth, 4 * sizeof(CKObject *), true);
    require(destination->GetScriptCount() == 2 && !growth->IsInScene(other),
            "array growth failure preserves earlier scripts and leaves no new scene membership");
    require(destination->AddScript(growth) == CK_OK, "retry array growth");

    auto *snapshot = graph(c);
    snapshot->SetType(CKBEHAVIORTYPE_SCRIPT);
    auto *activity = CreateCKStateChunk(CKCID_BEHAVIOR, nullptr);
    activity->StartWrite();
    activity->WriteIdentifier(CK_STATESAVE_BEHAVIORSINGLEACTIVITY);
    activity->WriteDword(CK_SCENEOBJECT_START_RESET | CK_SCENEOBJECT_INTERNAL_IC);
    activity->CloseChunk();
    require(snapshot->Load(activity, nullptr) == CK_OK, "inherit initial-condition creation");
    delete activity;
    transfer(snapshot, sizeof(CKStateChunk), false);
    require(destination->GetScriptCount() == 4 && snapshot->IsInScene(other) && !other->GetObjectInitialValue(snapshot),
            "initial-condition failure leaves native membership and a missing snapshot");
}

static void migration_scene_membership_heap_failures(CKContext *c) {
    auto x = scene(c);
    for (bool bitset : {false, true}) {
        if (bitset) {
            for (int i = 0; i < 32; i++) require(c->CreateObject(CKCID_SCENE) != nullptr, "reserve scene indices");
        }
        auto *other = static_cast<CKScene *>(c->CreateObject(CKCID_SCENE));
        auto *destination = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
        auto *existing = graph(c), *root = graph(c);
        existing->SetType(CKBEHAVIORTYPE_SCRIPT);
        root->SetType(CKBEHAVIORTYPE_SCRIPT);
        require(x.level->AddScene(other) == CK_OK && destination->AddScript(existing) == CK_OK, "reserve script list");
        other->AddObject(destination);
        if (!bitset) {
            while (other->GetObjectCount() < 12) {
                auto *entry = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
                require(entry != nullptr, "populate destination scene");
                other->AddObject(entry);
            }
        }
        require(x.owner->AddScript(root) == CK_OK && x.owner->RemoveScript(root->GetID()) == root, "detach old owner");
        const int before_count = other->GetObjectCount();
        const unsigned before = failed_new_calls;
        fail_new_array = true;
        fail_new_size = bitset ? 2 * sizeof(XDWORD) : 32 * sizeof(void *);
        bool caught = false;
        try { destination->AddScript(root); }
        catch (const std::bad_alloc &) { caught = true; }
        fail_new_array = false;
        fail_new_size = 0;
        require(caught && failed_new_calls == before + 1 && root->GetOwner() == destination &&
                destination->GetScriptCount() == 2, "scene allocation fails after the script is listed");
        require(!root->IsInScene(other) && !other->GetSceneObjectDesc(root), "script membership bit is absent");
        require(other->GetObjectCount() == before_count + (bitset ? 1 : 0),
                "scene records a descriptor before the bitset allocation, after bucket growth");
        other->AddObject(root);
        require(root->IsInScene(other) && other->GetSceneObjectDesc(root) &&
                other->GetObjectCount() == before_count + 1, "retry publishes exactly one scene membership");
    }
}

struct LateAttachFailure {
    CKBeObject *source, *destination;
    CKBehavior *nested;
    bool fail_array, veto;
    unsigned snapshot_chunks_before_failure;
    bool nested_moved = false;
    unsigned compensations = 0;
};

static CKERROR fail_after_native_nested_attach(const CKBehaviorContext &ctx) {
    auto &state = *static_cast<LateAttachFailure *>(ctx.CallbackArg);
    if (ctx.Behavior->GetOwner() != state.destination) return CK_OK;
    if (ctx.CallbackMessage == CKM_BEHAVIORATTACH) {
        state.nested_moved = state.source->RemoveScript(state.nested->GetID()) == state.nested &&
                             state.destination->AddScript(state.nested) == CK_OK;
        fail_new_array = state.fail_array;
        fail_new_skip = state.snapshot_chunks_before_failure;
        fail_new_size = state.fail_array ? 4 * sizeof(CKObject *) : sizeof(CKStateChunk);
    } else if (ctx.CallbackMessage == CKM_BEHAVIORDETACH) {
        state.compensations++;
        if (state.veto) return CKBR_GENERICERROR;
    }
    return CK_OK;
}

static void migration_nested_callbacks_and_late_heap_failure(CKContext *c) {
    auto x = scene(c);
    for (unsigned mode = 0; mode < 6; mode++) {
        bool fail_array = mode == 0;
        auto *target_scene = static_cast<CKScene *>(c->CreateObject(CKCID_SCENE));
        auto *destination = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
        auto *source = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
        auto *root = graph(c), *nested = graph(c), *existing = graph(c), *child = block(c);
        root->SetType(CKBEHAVIORTYPE_SCRIPT);
        nested->SetType(CKBEHAVIORTYPE_SCRIPT);
        existing->SetType(CKBEHAVIORTYPE_SCRIPT);
        if (!fail_array) {
            auto *activity = CreateCKStateChunk(CKCID_BEHAVIOR, nullptr);
            activity->StartWrite();
            activity->WriteIdentifier(CK_STATESAVE_BEHAVIORSINGLEACTIVITY);
            activity->WriteDword(CK_SCENEOBJECT_START_RESET | CK_SCENEOBJECT_INTERNAL_IC);
            activity->CloseChunk();
            require(root->Load(activity, nullptr) == CK_OK, "capture initial conditions on attach");
            delete activity;
            auto *local = root->CreateLocalParameter(const_cast<char *>("Saved integer"), CKPGUID_INT);
            int value = 42;
            require(local && local->SetValue(&value, sizeof(value)) == CK_OK, "graph local to snapshot");
        }
        require(x.level->AddScene(target_scene) == CK_OK, "target scene");
        target_scene->AddObject(destination);
        require((!fail_array || destination->AddScript(existing) == CK_OK) && source->AddScript(nested) == CK_OK &&
                root->AddSubBehavior(child) == CK_OK && x.owner->AddScript(root) == CK_OK,
                "source and destination lists");
        LateAttachFailure state{source, destination, nested, fail_array, true, fail_array ? 0 : mode - 1};
        auto *prototype = CreateCKBehaviorPrototype(const_cast<char *>("Nested allocation failure"));
        prototype->SetFunction(nop);
        prototype->SetBehaviorCallbackFct(fail_after_native_nested_attach, CKCB_BEHAVIORATTACH | CKCB_BEHAVIORDETACH, &state);
        require(child->InitFctPtrFromPrototype(prototype) == CK_OK, "install allocation observer");
        delete prototype;
        require(x.owner->RemoveScript(root->GetID()) == root, "detach outer tree");
        unsigned before = failed_new_calls;
        bool caught = false;
        try { destination->AddScript(root); }
        catch (const std::bad_alloc &) { caught = true; }
        fail_new_size = 0;
        fail_new_array = false;
        fail_new_skip = 0;
        require(caught && failed_new_calls == before + 1 && state.nested_moved &&
                nested->GetOwner() == destination && nested->IsInScene(target_scene) &&
                root->GetOwner() == destination && state.compensations == 0,
                "allocation exception preserves nested attach and skips compensation");
        require(bool(root->IsInScene(target_scene)) == !fail_array && destination->GetScriptCount() == 2,
                "array failure and scene snapshot failure publish different state");
        if (!fail_array) {
            require(!target_scene->GetObjectInitialValue(root), "interrupted snapshot did not publish its value");
            require(destination->RemoveScript(root->GetID()) == nullptr && state.compensations == 1 &&
                    root->IsInScene(target_scene), "explicit cleanup honors the callback veto");
        }
        child->SetCallbackFunction(nullptr);
    }
}
struct DeleteLog { unsigned calls = 0; bool live = false; };
static CKERROR observe_delete_detach(const CKBehaviorContext &ctx) {
    auto *log = static_cast<DeleteLog *>(ctx.CallbackArg);
    if (ctx.CallbackMessage == CKM_BEHAVIORDETACH) {
        ++log->calls;
        log->live = ctx.Behavior->GetOwner() &&
                    ctx.Context->GetObject(ctx.Behavior->GetID()) == ctx.Behavior;
        return CKBR_GENERICERROR;
    }
    return CK_OK;
}
static void deletion_detach(CKContext *c) {
    auto x = scene(c);
    auto *root = graph(c); root->SetType(CKBEHAVIORTYPE_SCRIPT);
    auto *child = block(c); connect(c, root, child);
    require(x.owner->AddScript(root) == CK_OK, "owned deletion target");
    DeleteLog log;
    auto *p = CreateCKBehaviorPrototype(const_cast<char *>("Delete Observer"));
    p->SetFunction(nop); p->SetBehaviorCallbackFct(observe_delete_detach, CKCB_BEHAVIORDETACH, &log);
    require(child->InitFctPtrFromPrototype(p) == CK_OK, "delete callback");
    delete p;
    CK_ID id = child->GetID();
    c->DestroyObject(child);
    require(log.calls == 1 && log.live && c->GetObject(id) == nullptr, "DETACH before deletion ignores veto");
}
static CK_ID deferred_child_id;
static int delete_later(const CKBehaviorContext &ctx) {
    nop(ctx); ctx.Behavior->ActivateOutput(0);
    CKObject *child = ctx.Context->GetObject(deferred_child_id);
    if (child) ctx.Context->DestroyObject(child);
    return CKBR_OK;
}
static void deferred_child(CKContext *c) {
    auto x = scene(c); auto *root = graph(c); root->SetType(CKBEHAVIORTYPE_SCRIPT);
    auto *killer = block(c), *child = block(c); killer->AddOutput(const_cast<char *>("Out"));
    connect(c, root, killer); require(root->AddSubBehavior(child) == CK_OK, "victim");
    auto *link = static_cast<CKBehaviorLink *>(c->CreateObject(CKCID_BEHAVIORLINK));
    link->SetInBehaviorIO(killer->GetOutput(0)); link->SetOutBehaviorIO(child->GetInput(0));
    link->SetActivationDelay(0); link->SetInitialActivationDelay(0); root->AddSubBehaviorLink(link);
    deferred_child_id = child->GetID(); killer->SetFunction(delete_later);
    require(x.owner->AddScript(root) == CK_OK, "deferred root");
    x.level->LaunchScene(x.scene, CK_SCENEOBJECTACTIVITY_ACTIVATE, CK_SCENEOBJECTRESET_RESET);
    c->Play(); c->Process();
    require(calls[deferred_child_id] == 1 && c->GetObject(deferred_child_id) == nullptr, "deferred through postprocess");
    x.scene->ActivateScript(root, TRUE, TRUE); c->Process();
    require(calls[deferred_child_id] == 1 && calls[killer->GetID()] == 2, "retired next frame");
    CK_ID script_id = root->GetID(); c->DestroyObject(root);
    require(c->GetObject(script_id) == nullptr && x.owner->GetScriptCount() == 0, "destroyed script unresolvable");
    x.scene->ActivateScript(static_cast<CKBehavior *>(c->GetObject(script_id)), TRUE, TRUE);
}
extern CKERROR CreateAttachScriptProto(CKBehaviorPrototype **);
static void set_input(CKContext *c, CKParameterIn *pin, CKDWORD value) {
    require(pin != nullptr, "input pin");
    auto *local = c->CreateCKParameterLocal(const_cast<char *>("Value"), pin->GetGUID());
    require(local && local->SetValue(&value) == CK_OK && pin->SetDirectSource(local) == CK_OK, "input value");
}
extern CKERROR CreateLaunchSceneProto(CKBehaviorPrototype **);
extern CKERROR CreateRemoveFromSceneProto(CKBehaviorPrototype **);
static void secondary_scene_launch(CKContext *c) {
    auto x = scene(c);
    auto *actor = static_cast<CK3dEntity *>(c->CreateObject(CKCID_3DENTITY));
    auto *otherOwner = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
    auto *other = static_cast<CKScene *>(c->CreateObject(CKCID_SCENE));
    require(actor && otherOwner && other && x.level->AddObject(actor) == CK_OK &&
            x.level->AddScene(other) == CK_OK, "scene objects");
    auto *script = block(c); script->SetType(CKBEHAVIORTYPE_SCRIPT);
    other->AddObject(otherOwner);
    require(otherOwner->AddScript(script) == CK_OK && script->IsInScene(other), "secondary script");
    other->AddObject(actor);
    auto save = [&](CKScene *s, float px) {
        VxVector pos(px, 0, 0);
        actor->SetPosition(&pos);
        require(s->SetObjectInitialValue(actor, CKSaveObjectState(actor)), "save scene IC");
    };
    auto position = [&] { VxVector pos; actor->GetPosition(&pos); return pos.x; };
    save(x.scene, 3);
    save(other, 8);
    require(c->Reset() == CK_OK && c->Play() == CK_OK && position() == 3, "initial Level scene");

    CKBehaviorPrototype *prototype = nullptr;
    require(CreateLaunchSceneProto(&prototype) == CK_OK && prototype, "launch prototype");
    auto *launch = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
    require(launch && launch->InitFromPrototype(prototype) == CK_OK, "launch behavior");
    delete prototype;
    set_input(c, launch->GetInputParameter(0), other->GetID());
    set_input(c, launch->GetInputParameter(1), CK_SCENEOBJECTACTIVITY_SCENEDEFAULT);
    set_input(c, launch->GetInputParameter(2), CK_SCENEOBJECTRESET_SCENEDEFAULT);
    launch->ActivateInput(0);
    require(launch->Execute(0) == CKBR_OK && c->GetCurrentScene() == x.scene &&
            position() == 3 && calls[script->GetID()] == 0, "launch only queues the transition");
    require(c->Process() == CK_OK && c->GetCurrentScene() == other &&
            position() == 8 && calls[script->GetID()] == 1, "next frame restores and runs secondary scene");

    auto *prop = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
    require(prop && x.level->AddObject(prop) == CK_OK, "shared prop");
    other->AddObject(prop);
    prototype = nullptr;
    require(CreateRemoveFromSceneProto(&prototype) == CK_OK && prototype, "remove prototype");
    auto *remove = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
    require(remove && remove->InitFromPrototype(prototype) == CK_OK &&
            remove->UseTarget(FALSE) == CK_OK && remove->SetOwner(prop, TRUE) == CK_OK,
            "remove behavior");
    delete prototype;
    remove->ActivateInput(0);
    require(remove->Execute(0) == CKBR_OK && !prop->IsInScene(other) &&
            prop->IsInScene(x.scene), "empty remove target selects current scene only");

    save(other, 12);
    VxVector edited(99, 0, 0);
    actor->SetPosition(&edited);
    require(c->Reset() == CK_OK && c->GetCurrentScene() == other && position() == 12,
            "Reset restores current scene without switching");
    require(c->Play() == CK_OK, "resume after Reset");
    set_input(c, launch->GetInputParameter(0), 0);
    launch->ActivateInput(0);
    require(launch->Execute(0) == CKBR_OK && c->Process() == CK_OK &&
            c->GetCurrentScene() == x.scene && position() == 3, "empty target goes back to Level");
    set_input(c, launch->GetInputParameter(0), other->GetID());
    launch->ActivateInput(0);
    require(launch->Execute(0) == CKBR_OK && c->Process() == CK_OK &&
            c->GetCurrentScene() == other && position() == 12, "secondary scene kept its own runtime IC");
}

struct RuntimeSaveLog {
    std::vector<int> events;
    CKParameterLocal *local;
    int captured = 0;
};

class RuntimeSaveManager : public CKBaseManager {
public:
    RuntimeSaveManager(CKContext *context, RuntimeSaveLog &log)
        : CKBaseManager(context, CKGUID(0x35427b91, 0x723451c1), const_cast<char *>("Probe Save Manager")),
          log(log) {}
    CKDWORD GetValidFunctionsMask() override {
        return CKMANAGER_FUNC_PreSave | CKMANAGER_FUNC_PostSave;
    }
    CKERROR PreSave() override { log.events.push_back(1); return CK_OK; }
    CKStateChunk *SaveData(CKFile *) override { log.events.push_back(6); return nullptr; }
    CKERROR PostSave() override { log.events.push_back(8); return CK_OK; }
private:
    RuntimeSaveLog &log;
};

static CKERROR runtime_save_behavior(const CKBehaviorContext &context) {
    auto &log = *static_cast<RuntimeSaveLog *>(context.CallbackArg);
    const bool presave = context.CallbackMessage == CKM_BEHAVIORPRESAVE;
    log.events.push_back(presave ? 3 : 5);
    const int value = presave ? 23 : 17;
    log.local->SetValue(&value);
    return CK_OK;
}

static CKERROR runtime_save_progress(CKUICallbackStruct &context, void *data) {
    auto &log = *static_cast<RuntimeSaveLog *>(data);
    if (context.Reason == CKUIM_LOADSAVEPROGRESS) {
        log.events.push_back(4);
        log.local->GetValue(&log.captured);
    }
    return CK_OK;
}

static void runtime_save_callbacks(CKContext *c) {
    auto x = scene(c);
    auto *root = graph(c);
    auto *child = block(c);
    connect(c, root, child);
    root->SetType(CKBEHAVIORTYPE_SCRIPT);
    require(x.owner->AddScript(root) == CK_OK, "attach save behavior");
    auto *local = root->CreateLocalParameter(const_cast<char *>("Running Value"), CKPGUID_INT);
    require(local != nullptr, "runtime save local");
    RuntimeSaveLog log{{}, local};
    auto *prototype = CreateCKBehaviorPrototype(const_cast<char *>("Save Observer"));
    prototype->SetFunction(nop);
    prototype->SetBehaviorCallbackFct(runtime_save_behavior,
        CKCB_BEHAVIORPRESAVE | CKCB_BEHAVIORPOSTSAVE, &log);
    require(child->InitFctPtrFromPrototype(prototype) == CK_OK, "save callback");
    delete prototype;
    auto *manager = new RuntimeSaveManager(c, log);
    require(c->RegisterNewManager(manager) == CK_OK, "save manager");
    {
        CKFile file(c);
        require(file.StartSave(nullptr) == CKERR_INVALIDFILE, "missing destination");
        require(log.events == std::vector<int>({1, 8}), "failed open only calls managers");
    }
    log.events.clear();
    struct Scratch {
        std::filesystem::path path;
        ~Scratch() { std::error_code error; std::filesystem::remove(path, error); }
    } scratch{std::filesystem::temp_directory_path() /
        ("libnmo-native-save-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
         ".cmo")};
    std::string path = scratch.path.string();
    c->SetInterfaceMode(TRUE, runtime_save_progress, &log);
    CKFile file(c);
    require(file.StartSave(path.data()) == CK_OK, "open save file");
    file.SaveObject(local);
    require(file.EndSave() == CK_OK, "write running object");
    require(log.events == std::vector<int>({1, 3, 4, 5, 6, 8}) && log.captured == 23,
        "manager and behavior save ordering");
    int value = 0;
    local->GetValue(&value);
    require(value == 17, "post save restores live value");
    c->SetInterfaceMode(FALSE);
    child->SetCallbackFunction(nullptr);
}

static void saved_current_scene(CKContext *c) {
    auto x = scene(c);
    auto *actor = static_cast<CK3dEntity *>(c->CreateObject(CKCID_3DENTITY, const_cast<char *>("Saved actor")));
    auto *secondary = static_cast<CKScene *>(c->CreateObject(CKCID_SCENE, const_cast<char *>("Saved scene")));
    require(actor && secondary && x.level->AddObject(actor) == CK_OK &&
            x.level->AddScene(secondary) == CK_OK, "saved current scene objects");
    secondary->AddObject(actor);
    for (auto *s : {x.scene, secondary}) {
        VxVector position(s == secondary ? 9.0f : 3.0f, 0, 0);
        actor->SetPosition(&position);
        require(s->SetObjectInitialValue(actor, CKSaveObjectState(actor)), "save actor initial state");
    }
    require(x.level->LaunchScene(secondary, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT,
                                CK_SCENEOBJECTRESET_SCENEDEFAULT) == CK_OK, "select scene before save");
    struct Scratch {
        std::filesystem::path path;
        ~Scratch() { std::error_code ec; std::filesystem::remove(path, ec); }
    } scratch{std::filesystem::temp_directory_path() /
        ("libnmo-native-current-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
         ".cmo")};
    std::string name = scratch.path.string();
    {
        CKFile writer(c);
        require(writer.StartSave(name.data()) == CK_OK, "open scene file for writing");
        writer.SaveObject(x.level);
        require(writer.EndSave() == CK_OK, "write scene file");
    }
    CKContext *loaded = nullptr;
    require(CKCreateContext(&loaded, nullptr, 0, 0) == CK_OK, "create reload context");
    auto close = [](CKContext *context) { CKCloseContext(context); };
    std::unique_ptr<CKContext, decltype(close)> guard(loaded, close);
    new RCKRenderManager(loaded);
    CKFile reader(loaded);
    require(reader.Load(name.data(), nullptr, CK_LOAD_DEFAULT) == CK_OK, "reload scene file");
    auto *level = loaded->GetCurrentLevel();
    if (!level) {
        level = static_cast<CKLevel *>(loaded->GetObjectByNameAndClass(x.level->GetName(), CKCID_LEVEL));
        require(level != nullptr, "find reloaded level");
        loaded->SetCurrentLevel(level);
    }
    auto *current = static_cast<CKScene *>(loaded->GetObjectByNameAndClass(const_cast<char *>("Saved scene"), CKCID_SCENE));
    auto *object = static_cast<CK3dEntity *>(loaded->GetObjectByNameAndClass(const_cast<char *>("Saved actor"), CKCID_3DENTITY));
    require(current && object && level->GetCurrentScene() == current, "current scene retained by Load");
    require(loaded->Reset() == CK_OK && loaded->Play() == CK_OK && loaded->GetCurrentScene() == current,
            "Reset and Play select file's current scene");
    VxVector position;
    object->GetPosition(&position);
    require(position.x == 9.0f, "initial state belongs to current scene");
}

static void attach_copy_options(CKContext *c) {
    auto x = scene(c); bool valid = true;
    for (unsigned mode = 0; mode < 9; ++mode) {
        bool inside = (mode & 2u) == 0, activate = (mode & 1u) != 0;
        bool templateInside = (mode & 4u) != 0;
        bool reject = mode == 8;
        auto *holder = static_cast<CKBeObject *>(c->CreateObject(reject ? CKCID_3DENTITY : CKCID_BEOBJECT));
        auto *receiver = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
        auto *source = templateInside ? block(c) : graph(c); source->SetType(CKBEHAVIORTYPE_SCRIPT);
        if (reject) source->SetCompatibleClassID(CKCID_3DENTITY);
        require(holder->AddScript(source) == CK_OK, "template owner");
        if (inside) x.scene->AddObject(receiver);
        if (templateInside) {
            x.scene->AddObject(holder);
            x.scene->AddObject(source);
            x.scene->ActivateBeObject(holder, TRUE, FALSE);
            x.scene->ActivateScript(source, TRUE, TRUE);
        }
        CKBehaviorPrototype *proto = nullptr; require(CreateAttachScriptProto(&proto) == CK_OK, "attach prototype");
        proto->SetApplyToClassID(CKCID_BEOBJECT);
        auto *attach = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
        require(attach->InitFromPrototype(proto) == CK_OK, "attach instance"); delete proto;
        attach->SetOwner(x.owner, FALSE); require(attach->UseTarget(TRUE) == CK_OK, "target usage");
        set_input(c, attach->GetTargetParameter(), receiver->GetID());
        set_input(c, attach->GetInputParameter(0), FALSE); set_input(c, attach->GetInputParameter(1), source->GetID());
        set_input(c, attach->GetInputParameter(2), activate); attach->ActivateInput(0);
        auto *main = graph(c); main->SetType(CKBEHAVIORTYPE_SCRIPT); connect(c, main, attach);
        require(x.owner->AddScript(main) == CK_OK, "attach driver");
        x.scene->ActivateBeObject(x.owner, TRUE, FALSE); x.scene->ActivateScript(main, TRUE, TRUE);
        c->GetBehaviorManager()->Execute(16);
        CK_ID id = 0; attach->GetOutputParameterValue(0, &id);
        auto *copy = static_cast<CKBehavior *>(c->GetObject(id));
        require(copy && copy != source && copy->GetOwner() == (reject ? holder : receiver), "created copy");
        if (reject) {
            require(receiver->GetScriptCount() == 0 && holder->GetScriptCount() == 1, "rejected copy not on either list");
            continue;
        }
        std::printf("COPY mode=%u member=%d active=%d\n", mode, int(copy->IsInScene(x.scene)), int(copy->IsActiveInCurrentScene()));
        valid &= bool(copy->IsInScene(x.scene)) == (inside || templateInside) &&
                 bool(copy->IsActiveInCurrentScene()) == (templateInside || (inside && activate));
    }
    require(valid, "copy membership and activate option");
}

int main(int argc, char **argv) {
#if defined(__unix__) || defined(__APPLE__)
    if (argc == 2 && std::string(argv[1]) == "--single-script-detach") return isolate_single_script_detach();
#endif
#ifdef NMO_PROBE_SDL_SOUND
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
#endif
    SetProcessorSpecific_FunctionsPtr(); require(CKStartUp() == CK_OK, "startup");
    CKCLASSREGISTERCID(RCKRenderObject, CKCID_BEOBJECT);
    CKCLASSREGISTERCID(RCK3dEntity, CKCID_RENDEROBJECT);
    CKCLASSREGISTERCID(RCKCharacter, CKCID_3DENTITY);
    CKCLASSREGISTERCID(RCKAnimation, CKCID_SCENEOBJECT);
    CKCLASSREGISTERCID(RCKKeyedAnimation, CKCID_ANIMATION);
    CKCLASSREGISTERCID(RCKObjectAnimation, CKCID_SCENEOBJECT);
    CKCLASSREGISTERCID(RCK3dObject, CKCID_3DENTITY);
    CKCLASSREGISTERCID(RCKBodyPart, CKCID_3DOBJECT);
    CKCLASSREGISTERCID(RCKTexture, CKCID_BEOBJECT);
    CKCLASSREGISTERCID(RCKLight, CKCID_3DENTITY);
    CKBuildClassHierarchyTable();
    const struct { const char *name; void (*run)(CKContext *); } cases[] = {
        {"function_script", function_script}, {"graph_role_function", graph_role_function},
        {"block_role_graph", block_role_graph}, {"null_function", null_function},
        {"graph_scene_activity", graph_scene_activity}, {"idle_character", idle_character},
        {"same_frame_character", same_frame_character},
        {"global_animation_pose", global_animation_pose},
        {"character_rotation_samples", character_rotation_samples},
        {"character_tcb_samples", character_tcb_samples},
        {"runtime_save_callbacks", runtime_save_callbacks},
        {"attach_class", attach_class}, {"attach_priority", attach_priority},
        {"scene_nonmembers", scene_nonmembers}, {"scene_level_script", scene_level_script},
        {"scene_object_activity", scene_object_activity},
        {"retained_messages_require_scene_activity", retained_messages_require_scene_activity},
        {"attach_scene_inheritance", attach_scene_inheritance}, {"deep_graph", deep_graph},
        {"saved_budget", saved_budget}, {"callback_mask", callback_mask}, {"owner_rollback", owner_rollback},
        {"copy_attach_callback", copy_attach_callback}, {"myself_partial_rollback", myself_partial_rollback},
        {"attach_retries_rollback", attach_retries_rollback},
        {"sound_control_masks", sound_control_masks},
        {"camera_orbit_masks", camera_orbit_masks},
        {"builtin_callback_bodies", builtin_callback_bodies},
        {"dynamic_pixel_ports", dynamic_pixel_ports},
        {"material_effect_ports", material_effect_ports},
        {"edited_copy_and_string_ports", edited_copy_and_string_ports},
        {"modify_component_ports", modify_component_ports},
        {"behavior_read_state", behavior_read_state},
        {"deleted_child", deleted_child}, {"pause_resume", pause_resume}, {"object_reset", object_reset},
        {"relaunch_script_requests", relaunch_script_requests},
        {"context_reset_then_play", context_reset_then_play},
        {"long_destination_chain", long_destination_chain},
        {"nested_group_message", nested_group_message},
        {"scene_transfer", scene_transfer}, {"inherited_script_ic", inherited_script_ic},
        {"independent_scene_transfer", independent_scene_transfer},
        {"migration_callbacks", migration_callbacks},
        {"disjoint_migration_reentry", disjoint_migration_reentry},
        {"migration_alloc_failure_and_same_tree_reentry", migration_alloc_failure_and_same_tree_reentry},
        {"same_tree_detach_reentry", same_tree_detach_reentry},
        {"migration_late_heap_failures", migration_late_heap_failures},
        {"migration_scene_membership_heap_failures", migration_scene_membership_heap_failures},
        {"migration_nested_callbacks_and_late_heap_failure", migration_nested_callbacks_and_late_heap_failure},
        {"secondary_scene_launch", secondary_scene_launch},
        {"saved_current_scene", saved_current_scene},
        {"manager_lifecycle", manager_lifecycle},
        {"lod_lifecycle", lod_lifecycle},
        {"manager_registration_lifecycle", manager_registration_lifecycle},
        {"manager_tie_order", manager_tie_order},
        {"manager_replacement_and_frame_order", manager_replacement_and_frame_order},
#ifdef NMO_PROBE_SDL_INPUT
        {"input_lifecycle", input_lifecycle},
#endif
#ifdef NMO_PROBE_SDL_SOUND
        {"sound_lifecycle", sound_lifecycle},
#endif
        {"deferred_child", deferred_child}, {"attach_copy_options", attach_copy_options},
        {"deletion_detach", deletion_detach},
    };
    const char *selected_case = argc == 3 && std::string(argv[1]) == "--case" ? argv[2] : nullptr;
    unsigned ran = 0, failed = 0;
    for (const auto &test : cases) {
        if (selected_case && std::string(test.name) != selected_case) continue;
        ++ran;
        CKContext *c = nullptr; calls.clear(); activated = deactivated = 0;
        try { require(CKCreateContext(&c, nullptr, 0, 0) == CK_OK, "context");
            new RCKRenderManager(c); test.run(c); std::printf("PASS %s\n", test.name);
        } catch (const std::exception &e) { ++failed; std::printf("FAIL %s: %s\n", test.name, e.what()); }
        stop_target = nullptr; if (c) CKCloseContext(c);
    }
    CKShutdown();
    if (ran == 0) {
        std::fprintf(stderr, "Unknown case: %s\n", selected_case);
        return 1;
    }
    std::printf("%u passed, %u failed\n", ran - failed, failed);
    return failed != 0;
}

// Standalone audit probe. Build outside the repository against pinned NeMo2.
// It tests the actual CK2 scheduler, with a minimal deterministic block function.
#include "CKAll.h"

#include <cstdio>
#include <map>
#include <stdexcept>

static std::map<CK_ID, int> calls;
extern CKERROR CreateAllButOneProto(CKBehaviorPrototype **);
extern CKERROR CreatePerSecondProto(CKBehaviorPrototype **);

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

static void nested(CKContext *c, int delay, bool twice) {
    auto *root = graph(c, true);
    auto *sub = graph(c);
    require(root->AddSubBehavior(sub) == CK_OK, "add subgraph");
    auto *a = block(c, sub);
    auto *after = block(c, root);
    link(c, root, root->GetInput(0), sub->GetInput(0), 0);
    link(c, sub, sub->GetInput(0), a->GetInput(0), 0);
    link(c, sub, a->GetOutput(0), sub->GetOutput(0), delay);
    link(c, root, sub->GetOutput(0), after->GetInput(0), 0);
    if (twice) {
        sub->SetPriority(10);
        auto *again = block(c, root);
        link(c, root, root->GetInput(0), again->GetInput(0), 0);
        link(c, root, again->GetOutput(0), sub->GetInput(0), 0);
    }
    root->Activate(TRUE, TRUE);
    root->Execute(16);
    require(calls[after->GetID()] == ((delay == 1 || twice) ? 1 : 0), "nested output first visit");
    root->Execute(16);
    require(calls[after->GetID()] == 1, "nested output second visit");
    if (twice) require(calls[a->GetID()] == 2, "same graph visited twice");
}

static void coalesce(CKContext *c) {
    auto *root = graph(c, true);
    auto *a = block(c, root);
    link(c, root, root->GetInput(0), a->GetInput(0), 0);
    link(c, root, root->GetInput(0), a->GetInput(0), 0);
    root->Activate(TRUE, TRUE);
    root->Execute(16);
    require(calls[a->GetID()] == 1, "duplicate activation coalesces");
}

static void function_script(CKContext *c) {
    auto *b = block(c, nullptr);
    b->SetType(CKBEHAVIORTYPE_SCRIPT);
    require(b->IsUsingFunction(), "script preserves function mode");
    b->Activate(TRUE, TRUE);
    b->Execute(16);
    require(calls[b->GetID()] == 1, "function script executes");
}

static void missing_function(CKContext *c) {
    auto *b = block(c, nullptr);
    b->SetFunction(nullptr);
    b->Activate(TRUE, TRUE);
    require(b->Execute(16) == CKBR_GENERICERROR, "missing function error");
    require(b->IsActive(), "missing function preserves ACTIVE");
}

static void iteration_budget(CKContext *c) {
    auto *root = graph(c, true);
    auto *a = block(c, root);
    link(c, root, root->GetInput(0), a->GetInput(0), 0);
    link(c, root, a->GetOutput(0), a->GetInput(0), 0);
    c->GetBehaviorManager()->SetBehaviorMaxIteration(2);
    root->Activate(TRUE, TRUE);
    require(root->Execute(16) == CKBR_INFINITELOOP, "iteration error");
    require(calls[a->GetID()] == 3, "limit plus one child executions");
}

static void default_messages(CKContext *c) {
    auto *m = c->GetMessageManager();
    require(m->GetMessageTypeCount() == 2, "two default message types");
    require(m->AddMessageType(const_cast<char *>("OnClick")) == 0, "OnClick id");
    require(m->AddMessageType(const_cast<char *>("OnDblClick")) == 1, "OnDblClick id");
}

static void edited_shape(CKContext *c) {
    CKBehaviorPrototype *p = nullptr;
    require(CreateAllButOneProto(&p) == CK_OK, "create original All But One prototype");
    p->SetGuid(CKGUID(0x7ebc16ce, 0x75ba1301));
    p->SetApplyToClassID(CKCID_BEOBJECT);
    auto *b = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
    b->UseFunction();
    require(b->InitFromPrototype(p) == CK_OK, "initialize prototype");
    delete p;
    require(b->GetInputCount() == 2 && b->GetOutputCount() == 2, "original shape");
    b->AddInput(const_cast<char *>("In 2"));
    b->NotifyEdition();
    require(b->GetOutputCount() == 3, "EDITED adds matching output");
}

static void random_sequence(CKContext *c) {
    c->SetRandomSeed(1);
    const int expected[] = {41, 18467, 6334, 26500, 19169};
    for (int value : expected) require(c->Random() == value, "32-bit CRT random sequence");
}

static void deleted_lock_owner(CKContext *c) {
    auto *lock = static_cast<CKCriticalSectionObject *>(c->CreateObject(CKCID_CRITICALSECTION));
    auto *a = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
    auto *b = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
    require(lock && a && b, "create lock and participants");
    require(lock->EnterCriticalSection(a), "A takes lock");
    require(c->DestroyObject(a) == CK_OK, "delete A");
    require(lock->EnterCriticalSection(b), "deleted owner releases lock");
}

static void deleted_rendezvous_participant(CKContext *c) {
    auto *r = static_cast<CKSynchroObject *>(c->CreateObject(CKCID_SYNCHRO));
    auto *a = static_cast<CKBeObject *>(c->CreateObject(CKCID_BEOBJECT));
    require(r && a, "create rendezvous");
    r->SetRendezVousNumberOfWaiters(2);
    require(!r->CanIPassRendezVous(a), "first arrival waits");
    require(r->GetRendezVousNumberOfArrivedObjects() == 1, "one arrival");
    require(c->DestroyObject(a) == CK_OK, "delete participant");
    require(r->GetRendezVousNumberOfArrivedObjects() == 0, "deleted arrival removed");
}

static void per_second_wide_float_payload(CKContext *c) {
    const CKGUID type(0x406be5b3, 0x3da2524e);
    float input[20], output[20]{};
    for (int i = 0; i < 20; ++i) input[i] = static_cast<float>(i + 1);
    CKParameterTypeDesc desc;
    desc.TypeName = "20 floats";
    desc.Guid = type;
    desc.DefaultSize = sizeof(input);
    require(c->GetParameterManager()->RegisterParameterType(&desc) == CK_OK, "register wide type");
    CKBehaviorPrototype *prototype = nullptr;
    require(CreatePerSecondProto(&prototype) == CK_OK && prototype, "Per Second prototype");
    auto *node = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
    require(node && node->InitFromPrototype(prototype) == CK_OK, "Per Second block");
    const auto run = prototype->GetFunction();
    delete prototype;
    auto *source = c->CreateCKParameterLocal(nullptr, type);
    auto *pin = node->GetInputParameter(0);
    pin->SetGUID(type, FALSE);
    node->GetOutputParameter(0)->SetGUID(type);
    require(source && source->SetValue(input) == CK_OK && pin->SetDirectSource(source) == CK_OK,
            "connect wide payload");
    CKBehaviorContext context{};
    context.Context = c;
    context.Behavior = node;
    context.DeltaTime = 250.0f;
    node->ActivateInput(0);
    require(run(context) == CKBR_OK && !node->IsInputActive(0) && node->IsOutputActive(0),
            "execute Per Second");
    require(node->GetOutputParameterValue(0, output) == CK_OK, "read wide output");
    for (int i = 0; i < 20; ++i) require(output[i] == input[i] * 0.25f, "all components scaled");
}

int main() {
    require(CKStartUp() == CK_OK, "startup");
    struct Case { const char *name; void (*run)(CKContext *); } cases[] = {
        {"nested_output_delay_one", [](CKContext *c) { nested(c, 1, false); }},
        {"nested_output_delay_two", [](CKContext *c) { nested(c, 2, false); }},
        {"twice_per_frame_delay_two", [](CKContext *c) { nested(c, 2, true); }},
        {"coalesced_activation", coalesce}, {"function_script", function_script},
        {"missing_function_preserves_active", missing_function},
        {"iteration_budget_plus_one", iteration_budget}, {"default_message_types", default_messages},
        {"all_but_one_edited_shape", edited_shape}, {"random_sequence_seed_one", random_sequence},
        {"deleted_lock_owner", deleted_lock_owner},
        {"deleted_rendezvous_participant", deleted_rendezvous_participant},
        {"per_second_wide_float_payload", per_second_wide_float_payload},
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

// Actual NeMo2 data/string entry points; build outside both source trees.
#include "CKAll.h"
#include "DatabaseManager.h"
#undef TERRATOOLS_GUID
#include "InterfaceManager.h"
#include <cstdio>
#include <stdexcept>
#include <string>

extern CKERROR CreateCutStringProto(CKBehaviorPrototype **);
extern CKERROR CreateCreateStringProto(CKBehaviorPrototype **);
extern CKERROR CreateSetDatabasePropertiesProto(CKBehaviorPrototype **);
extern int RestartCMO(const CKBehaviorContext &);
extern int LoadCMO(const CKBehaviorContext &);
extern int ReadArray(const CKBehaviorContext &);
extern int WriteArray(const CKBehaviorContext &);
extern int PlayerActive(const CKBehaviorContext &);
extern int SetTaskSwitchHandler(const CKBehaviorContext &);
static int updates;
static void require(bool ok, const char *why) { if (!ok) throw std::runtime_error(why); }
static void observer(CKContext *, CKParameterOut *out, CKParameterIn *, CKParameterIn *) {
    ++updates;
    float value = 3;
    out->SetValue(&value);
}
static CKBehavior *behavior(CKContext *c, CKERROR (*creator)(CKBehaviorPrototype **)) {
    CKBehaviorPrototype *p = nullptr;
    require(creator(&p) == CK_OK && p, "prototype");
    auto *b = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
    require(b && b->InitFromPrototype(p) == CK_OK, "initialize behavior");
    delete p;
    return b;
}
static void input(CKContext *c, CKBehavior *b, int i, CKGUID type, const void *data, int size) {
    auto *p = c->CreateCKParameterLocal(nullptr, type);
    require(p != nullptr, "input source");
    p->SetValue(data, size);
    b->GetInputParameter(i)->SetGUID(type, FALSE, FALSE);
    require(b->GetInputParameter(i)->SetDirectSource(p) == CK_OK, "connect source");
}
static void transform_zero(CKContext *c) {
    auto *a = static_cast<CKDataArray *>(c->CreateObject(CKCID_DATAARRAY));
    a->InsertColumn(-1, CKARRAYTYPE_INT, const_cast<char *>("x"));
    a->AddRow();
    int value = 7;
    a->SetElementValue(0, 0, &value);
    a->ColumnTransform(0, CKDIV, 0);
    int result = 0;
    a->GetElementValue(0, 0, &result);
    std::printf("COLUMN_TRANSFORM_ZERO value=%d\n", result);
    require(result == 7, "division by zero preserves cell");
}
static void shortcut_alias(CKContext *c) {
    auto *a = static_cast<CKDataArray *>(c->CreateObject(CKCID_DATAARRAY));
    a->InsertColumn(-1, CKARRAYTYPE_PARAMETER, const_cast<char *>("x"), CKPGUID_FLOAT);
    a->AddRow();
    auto *source = c->CreateCKParameterLocal(nullptr, CKPGUID_FLOAT);
    float value = 9;
    source->SetValue(&value);
    require(a->PasteShortcut(0, 0, source), "paste shortcut");
    value = 42;
    source->SetValue(&value);
    float result = 0;
    a->GetElementValue(0, 0, &result);
    std::printf("PARAMETER_CELL_ALIAS value=%g\n", result);
    require(result == 42, "parameter cell keeps external identity");
}
static void substring_capacity(CKContext *c) {
    auto *b = behavior(c, CreateCutStringProto);
    int start = 0, length = 1;
    input(c, b, 0, CKPGUID_STRING, "abc", 4);
    input(c, b, 1, CKPGUID_INT, &start, 4);
    input(c, b, 2, CKPGUID_INT, &length, 4);
    char seed[64] = "seed";
    b->GetOutputParameter(0)->SetValue(seed, sizeof(seed));
    b->ActivateInput(0);
    b->Execute(16);
    int size = b->GetOutputParameter(0)->GetDataSize();
    std::printf("SUBSTRING_CAPACITY size=%d\n", size);
    require(size == 64, "substring preserves sufficient allocation");
}
static void bool_cell_text(CKContext *c) {
    auto *a = static_cast<CKDataArray *>(c->CreateObject(CKCID_DATAARRAY));
    a->InsertColumn(-1, CKARRAYTYPE_STRING, const_cast<char *>("x"));
    a->AddRow();
    auto *p = c->CreateCKParameterLocal(nullptr, CKPGUID_BOOL);
    CKBOOL value = TRUE;
    p->SetValue(&value);
    require(a->SetElementValueFromParameter(0, 0, p), "write bool as text");
    const char *text = nullptr;
    require(a->GetElementValue(0, 0, &text) && text, "read string cell");
    std::printf("BOOL_CELL_TEXT value=%s\n", text);
    require(std::strcmp(text, "TRUE") == 0, "string column uses bool formatter");
}
static void database_empty_filename(CKContext *c) {
    new DatabaseManager(c);
    auto *b = behavior(c, CreateSetDatabasePropertiesProto);
    CKBOOL crypted = FALSE;
    input(c, b, 0, CKPGUID_STRING, "", 1);
    input(c, b, 1, CKPGUID_BOOL, &crypted, 4);
    b->ActivateInput(0); b->Execute(16);
    std::printf("DATABASE_EMPTY_FILENAME ok=%d error=%d\n", !!b->IsOutputActive(0), !!b->IsOutputActive(1));
    require(b->IsOutputActive(0) && !b->IsOutputActive(1), "empty non-null filename follows OK branch");
}
static CKBehavior *simple(CKContext *c, int (*fn)(const CKBehaviorContext &)) {
    auto *b = static_cast<CKBehavior *>(c->CreateObject(CKCID_BEHAVIOR));
    require(b != nullptr, "behavior");
    b->UseFunction(); b->SetFunction(fn);
    b->AddInput(const_cast<char *>("In")); b->AddOutput(const_cast<char *>("Out"));
    return b;
}
static void restart_without_game_info(CKContext *c) {
    auto *m = new InterfaceManager(c);
    auto *b = simple(c, RestartCMO); b->ActivateInput(0); b->Execute(16);
    TTPlayerCommand command;
    bool queued = m->PollPlayerCommand(command);
    std::printf("TT_RESTART_NO_GAMEINFO out=%d queued=%d\n", !!b->IsOutputActive(0), queued);
    require(b->IsOutputActive(0) && queued && command.type == TT_PLAYER_COMMAND_CMO_RESTART, "restart posts without game info");
}
static void read_array_consumes_input(CKContext *c) {
    new InterfaceManager(c);
    auto *b = simple(c, ReadArray);
    auto *array = static_cast<CKDataArray *>(c->CreateObject(CKCID_DATAARRAY));
    CK_ID id = array->GetID();
    b->CreateInputParameter(const_cast<char *>("Array"), CKPGUID_DATAARRAY);
    b->CreateInputParameter(const_cast<char *>("CMO"), CKPGUID_STRING);
    input(c, b, 0, CKPGUID_DATAARRAY, &id, 4);
    input(c, b, 1, CKPGUID_STRING, "test", 5);
    b->ActivateInput(0); b->Execute(16);
    std::printf("TT_READ_ARRAY_INPUT active=%d\n", !!b->IsInputActive(0));
    require(!b->IsInputActive(0), "read array consumes In even on cache miss");
}

static void observe_cmo_read(CKContext *, CKParameterOut *out, CKParameterIn *, CKParameterIn *)
{
    ++updates;
    const std::string name(599, 'x');
    out->SetValue(name.c_str(), static_cast<int>(name.size() + 1));
}

static void load_cmo_reads_before_game_info_and_truncates(CKContext *c)
{
    auto *b = simple(c, LoadCMO);
    auto *name = b->CreateInputParameter(const_cast<char *>("Name"), CKPGUID_STRING);
    CKGUID guid(0x6a0da002, 0x1245abcd);
    auto *pm = c->GetParameterManager();
    pm->RegisterOperationType(guid, const_cast<char *>("Observe Name"));
    pm->RegisterOperationFunction(guid, CKPGUID_STRING, CKPGUID_NONE, CKPGUID_NONE, observe_cmo_read);
    auto *op = static_cast<CKParameterOperation *>(c->CreateObject(CKCID_PARAMETEROPERATION));
    require(op && name, "name operation and input");
    op->Reconstruct(nullptr, guid, CKPGUID_STRING, CKPGUID_NONE, CKPGUID_NONE);
    require(name->SetDirectSource(op->GetOutParameter()) == CK_OK, "active name source");
    auto check_run = [&]() {
        b->ActivateInput(0);
        b->ActivateOutput(0, FALSE);
        updates = 0;
        require(b->Execute(16) == CKBR_OK && updates == 1, "name is demanded once");
        require(b->IsInputActive(0) && b->IsOutputActive(0), "In is retained and Out is activated");
    };

    check_run(); // No Interface Manager.
    auto *manager = new InterfaceManager(c);
    manager->SetCmoName("previous");
    check_run(); // Interface Manager without GameInfo.
    TTPlayerCommand command;
    require(!manager->PollPlayerCommand(command) && std::strcmp(manager->GetCmoName(), "previous") == 0,
            "missing GameInfo preserves the name and posts no command");

    CGameInfo info;
    manager->SetGameInfo(&info);
    check_run();
    const std::string truncated(511, 'x');
    require(manager->GetCmoName() == truncated, "manager stores at most 511 bytes of the name");
    require(manager->PollPlayerCommand(command) && command.type == TT_PLAYER_COMMAND_CMO_LOAD &&
            command.text.CStr() == truncated && !manager->PollPlayerCommand(command),
            "only the truncated name is queued");
    require(name->SetDirectSource(nullptr) == CK_OK, "disconnect CMO name");
    b->ActivateOutput(0, FALSE);
    require(b->Execute(16) == CKBR_OK && b->IsOutputActive(0) && manager->GetCmoName()[0] == '\0' &&
            manager->PollPlayerCommand(command) && command.text.Empty(), "missing name is sent as empty");
    manager->SetGameInfo(nullptr);
}

static void array_blocks_consume_input_on_hit_and_miss(CKContext *c)
{
    auto *manager = new InterfaceManager(c);
    auto *array = static_cast<CKDataArray *>(c->CreateObject(CKCID_DATAARRAY, "Kept"));
    require(array != nullptr, "array");
    array->InsertColumn(-1, CKARRAYTYPE_INT, const_cast<char *>("Value"));
    array->AddRow();
    int value = 5;
    array->SetElementValue(0, 0, &value);
    auto *cache = manager->GetNemoArrayList();
    cache->Add("level.cmo", array);
    auto check_block = [&](int (*fn)(const CKBehaviorContext &), const char *cmo) {
        auto *b = simple(c, fn);
        require(b->CreateInputParameter(const_cast<char *>("Array"), CKPGUID_DATAARRAY) &&
                b->CreateInputParameter(const_cast<char *>("CMO"), CKPGUID_STRING), "array block pins");
        auto id = array->GetID();
        input(c, b, 0, CKPGUID_DATAARRAY, &id, sizeof(id));
        input(c, b, 1, CKPGUID_STRING, cmo, static_cast<int>(std::strlen(cmo) + 1));
        b->ActivateInput(0);
        require(b->Execute(16) == CKBR_OK && !b->IsInputActive(0) && b->IsOutputActive(0),
                "consumes In and activates Out on both cache paths");
    };
    value = 7;
    array->SetElementValue(0, 0, &value);
    check_block(WriteArray, "level.cmo");
    value = 9;
    array->SetElementValue(0, 0, &value);
    check_block(WriteArray, "missing.cmo");
    check_block(ReadArray, "missing.cmo");
    array->GetElementValue(0, 0, &value);
    require(value == 9, "cache miss preserves the array");
    check_block(ReadArray, "level.cmo");
    array->GetElementValue(0, 0, &value);
    require(value == 7, "read uses the value from the write that found the cache entry");
}

static void player_active_uses_interface_mode(CKContext *c)
{
    auto *b = simple(c, PlayerActive);
    b->AddOutput(const_cast<char *>("Inactive"));
    for (CKBOOL mode : {FALSE, TRUE, FALSE}) {
        c->SetInterfaceMode(mode);
        b->ActivateInput(0);
        b->ActivateOutput(0, FALSE);
        b->ActivateOutput(1, FALSE);
        require(b->Execute(16) == CKBR_OK && b->IsInputActive(0), "In is retained");
        require((b->IsOutputActive(0) != FALSE) == !mode && (b->IsOutputActive(1) != FALSE) == !!mode,
                "only the outlet for the current context mode is activated");
    }
}

static void player_command_queue(CKContext *c)
{
    auto *manager = new InterfaceManager(c);
    for (int i = 0; i < 33; ++i) {
        require(manager->PostPlayerCommand(TT_PLAYER_COMMAND_LIMIT_FPS, i) == (i < 31),
                "queue retains 31 oldest entries");
    }
    manager->OnCKReset();
    TTPlayerCommand command;
    for (int i = 0; i < 31; ++i) {
        require(manager->PollPlayerCommand(command) && command.param0 == i, "FIFO across reset");
    }
    require(!manager->PollPlayerCommand(command), "queue drained");
    require(!manager->SendPlayerCommand(TT_PLAYER_COMMAND_SCREEN_MODE_CHANGE, 2, 0),
            "synchronous command requires a handler");
}

static void nemo_array_limits(CKContext *c)
{
    auto *manager = new InterfaceManager(c);
    auto *array = static_cast<CKDataArray *>(c->CreateObject(CKCID_DATAARRAY, const_cast<char *>("State")));
    require(array != nullptr, "array");
    array->InsertColumn(-1, CKARRAYTYPE_STRING, const_cast<char *>("Value"));
    array->AddRow();
    const std::string long_text(559, 'a');
    array->SetElementStringValue(0, 0, const_cast<char *>(long_text.c_str()));
    std::string cmo(130, 'x');
    auto *cache = manager->GetNemoArrayList();
    cache->Add(cmo.c_str(), array);
    cmo[124] = 'y';
    auto *saved = cache->Search(cmo.c_str(), array);
    require(saved != nullptr, "cache key stores only the first 124 bytes");
    char text[600];
    saved->Read(array);
    require(array->GetElementStringValue(0, 0, text, sizeof(text)) == 512, "install width");
    saved->Write(array);
    saved->Read(array);
    require(array->GetElementStringValue(0, 0, text, sizeof(text)) == 128, "write width");
    array->SetElementStringValue(0, 0, const_cast<char *>(""));
    saved->Write(array);
    array->SetElementStringValue(0, 0, const_cast<char *>("retained"));
    saved->Read(array);
    array->GetElementStringValue(0, 0, text, sizeof(text));
    require(std::strcmp(text, "retained") == 0, "empty cache string preserves the cell");
}
static void task_switch_bool(CKContext *c) {
    auto *m = new InterfaceManager(c);
    CGameInfo info; m->SetGameInfo(&info);
    auto *b = simple(c, SetTaskSwitchHandler);
    b->CreateInputParameter(const_cast<char *>("Enable"), CKPGUID_BOOL);
    CKBOOL value = 2; input(c, b, 0, CKPGUID_BOOL, &value, 4);
    b->ActivateInput(0); b->Execute(16);
    std::printf("TT_TASK_SWITCH_BOOL2 enabled=%d\n", m->IsTaskSwitchEnabled());
    require(!m->IsTaskSwitchEnabled(), "task switch compares BOOL to exact TRUE");
    m->SetGameInfo(nullptr);
}
static void unformatted_string(CKContext *c) {
    auto *b = behavior(c, CreateCreateStringProto);
    input(c, b, 0, CKPGUID_STRING, "", 1);
    require(b->CreateInputParameter(const_cast<char *>("Value"), CKPGUID_FLOAT) != nullptr, "value input");
    auto *local = b->CreateLocalParameter(const_cast<char *>("Format"), CKPGUID_STRING);
    require(local != nullptr, "format local");
    local->SetValue("", 1);
    CKGUID guid(0x6A0DA001, 0x1245ABCD);
    c->GetParameterManager()->RegisterOperationType(guid, const_cast<char *>("Read observer"));
    c->GetParameterManager()->RegisterOperationFunction(guid, CKPGUID_FLOAT, CKPGUID_NONE, CKPGUID_NONE, observer);
    auto *op = static_cast<CKParameterOperation *>(c->CreateObject(CKCID_PARAMETEROPERATION));
    op->Reconstruct(nullptr, guid, CKPGUID_FLOAT, CKPGUID_NONE, CKPGUID_NONE);
    float old = 42;
    op->GetOutParameter()->SetValue(&old);
    require(b->GetInputParameter(1)->SetDirectSource(op->GetOutParameter()) == CK_OK, "operation source");
    updates = 0;
    b->ActivateInput(0);
    b->Execute(16);
    std::printf("CREATE_STRING_UNFORMATTED updates=%d\n", updates);
    require(updates == 1, "unformatted output text updates operation once");
}
static void column_conversion(CKContext *context)
{
    auto *array = static_cast<CKDataArray *>(context->CreateObject(CKCID_DATAARRAY));
    array->InsertColumn(-1, CKARRAYTYPE_STRING, const_cast<char *>("Values"));
    array->AddRow();
    array->AddRow();
    require(array->SetElementStringValue(0, 0, const_cast<char *>("42.5")), "first text");
    require(array->SetElementStringValue(1, 0, const_cast<char *>("-7.25")), "second text");
    array->SetColumnType(0, CKARRAYTYPE_FLOAT);
    array->SetColumnType(0, CKARRAYTYPE_INT);
    int first = 0, second = 0;
    array->GetElementValue(0, 0, &first);
    array->GetElementValue(1, 0, &second);
    require(first == 42 && second == -7, "truncate float");
    array->SetColumnType(0, CKARRAYTYPE_PARAMETER, CKPGUID_INT);
    auto *parameter = reinterpret_cast<CKParameter *>(*array->GetElement(0, 0));
    require(parameter != nullptr && parameter->GetOwner() == array, "owned parameter");
    const CK_ID id = parameter->GetID();
    parameter->GetValue(&first);
    require(first == 42, "retain same scalar type");
    array->SetColumnType(0, CKARRAYTYPE_PARAMETER, CKPGUID_FLOAT);
    require(context->GetObject(id) == parameter && parameter->GetGUID() == CKPGUID_FLOAT,
            "parameter retains identity");
    float value = -1.0f;
    parameter->GetValue(&value);
    require(value == 0.0f, "incompatible retype defaults");
    require(!array->SetElementStringValue(0, 0, const_cast<char *>("1.25")), "legacy text return");
    array->SetColumnType(0, CKARRAYTYPE_FLOAT);
    require(context->GetObject(id) == nullptr, "owned parameter retired");
    char text[16] = {};
    require(array->GetElementStringValue(0, 0, text, sizeof(text)) == 7 &&
            std::string(text) == "1.2500", "float display");
}

static void column_conversion_with_unregistered_type(CKContext *context)
{
    const CKGUID missing(0x712bc33fu, 0x6f039c93u);
    auto *array = static_cast<CKDataArray *>(context->CreateObject(CKCID_DATAARRAY));
    require(array != nullptr, "create array");
    array->InsertColumn(-1, CKARRAYTYPE_INT, const_cast<char *>("Values"));
    array->AddRow();
    int value = 42;
    require(array->SetElementValue(0, 0, &value), "initial value");
    array->SetColumnType(0, CKARRAYTYPE_PARAMETER, missing);
    auto *parameter = reinterpret_cast<CKParameter *>(*array->GetElement(0, 0));
    require(array->GetColumnType(0) == CKARRAYTYPE_PARAMETER && parameter &&
            parameter->GetOwner() == array && parameter->GetGUID() == CKGUID() &&
            parameter->GetDataSize() == 0, "unregistered type creates a typeless owned parameter");
    auto id = parameter->GetID();
    array->SetColumnType(0, CKARRAYTYPE_PARAMETER, CKPGUID_INT);
    require(parameter->GetGUID() == CKPGUID_INT && context->GetObject(id) == parameter,
            "registering a known type keeps the same object");
    parameter->SetValue(&value);
    array->SetColumnType(0, CKARRAYTYPE_PARAMETER, missing);
    int actual = 0;
    parameter->GetValue(&actual);
    require(parameter->GetGUID() == CKPGUID_INT && actual == value && context->GetObject(id) == parameter,
            "unregistered retype preserves type, value and identity");
    array->SetColumnType(0, CKARRAYTYPE_INT);
    array->GetElementValue(0, 0, &actual);
    require(actual == value && context->GetObject(id) == nullptr, "convert and release typed value");
}

static void message_reference_lifetime(CKContext *context)
{
    auto *recipient = static_cast<CKBeObject *>(context->CreateObject(CKCID_BEOBJECT));
    auto *parameter = context->CreateCKParameterLocal(nullptr, CKPGUID_INT);
    auto *manager = context->GetMessageManager();
    require(recipient && parameter && manager, "message objects");
    recipient->SetAsWaitingForMessages(TRUE);
    const CK_ID parameter_id = parameter->GetID();
    CKMessage *message = manager->SendMessageSingle(0, recipient, nullptr);
    require(message && message->AddParameter(parameter, TRUE) == CK_OK, "own parameter");
    message->AddRef();
    require(manager->SendMessage(message) == CK_OK, "queue same reference twice");
    require(manager->PostProcess() == CK_OK, "deliver retained reference");
    require(recipient->GetLastFrameMessageCount() == 1 && recipient->GetLastFrameMessage(0) == message,
        "per-recipient identity");
    require(message->Release() == 1 && context->GetObject(parameter_id) == parameter,
        "recipient keeps the parameter alive");
    require(manager->PostProcess() == CK_OK && context->GetObject(parameter_id) == nullptr,
        "final reference deletes parameter");
}

static void scriptless_message_listener(CKContext *context)
{
    auto *table = static_cast<CKDataArray *>(context->CreateObject(CKCID_DATAARRAY));
    auto *manager = context->GetMessageManager();
    require(table && table->GetScriptCount() == 0 && manager, "scriptless listener");
    table->SetAsWaitingForMessages(TRUE);
    table->SetAsWaitingForMessages(TRUE);
    table->SetAsWaitingForMessages(FALSE);
    auto *single = manager->SendMessageSingle(0, table, nullptr);
    auto *broadcast = manager->SendMessageBroadcast(0, CKCID_DATAARRAY, nullptr);
    require(single && broadcast && manager->PostProcess() == CK_OK &&
            table->GetLastFrameMessageCount() == 2 &&
            table->GetLastFrameMessage(0) == single && table->GetLastFrameMessage(1) == broadcast,
            "retain messages with one remaining listener");
    table->SetAsWaitingForMessages(FALSE);
    table->SetAsWaitingForMessages(FALSE);
    require(manager->SendMessageSingle(0, table, nullptr) && manager->PostProcess() == CK_OK &&
            table->GetLastFrameMessageCount() == 0, "clear last listener without underflow");
    table->SetAsWaitingForMessages(TRUE);
    auto *owned = context->CreateCKParameterLocal(nullptr, CKPGUID_INT);
    require(owned != nullptr, "create owned parameter");
    CK_ID id = owned->GetID();
    auto *last = manager->SendMessageSingle(0, table, nullptr);
    require(last && last->AddParameter(owned, TRUE) == CK_OK && manager->PostProcess() == CK_OK &&
            table->GetLastFrameMessageCount() == 1, "last reference belongs to the table");
    context->DestroyObject(table);
    require(context->GetObject(id) == nullptr, "recipient destruction releases its payload immediately");
}

int main() {
    std::setbuf(stdout, nullptr);
    CKStartUp();
    int passed = 0, failed = 0;
    const struct { const char *name; void (*fn)(CKContext *); } cases[] = {
        {"column_transform_zero", transform_zero}, {"shortcut_alias", shortcut_alias},
        {"substring_capacity", substring_capacity}, {"unformatted_string", unformatted_string},
        {"bool_cell_text", bool_cell_text},
        {"database_empty_filename", database_empty_filename},
        {"restart_without_game_info", restart_without_game_info},
        {"read_array_consumes_input", read_array_consumes_input}, {"task_switch_bool", task_switch_bool},
        {"load_cmo_reads_before_game_info_and_truncates", load_cmo_reads_before_game_info_and_truncates},
        {"array_blocks_consume_input_on_hit_and_miss", array_blocks_consume_input_on_hit_and_miss},
        {"player_active_uses_interface_mode", player_active_uses_interface_mode},
        {"player_command_queue", player_command_queue}, {"nemo_array_limits", nemo_array_limits},
        {"column_conversion", column_conversion},
        {"column_conversion_with_unregistered_type", column_conversion_with_unregistered_type},
        {"message_reference_lifetime", message_reference_lifetime},
        {"scriptless_message_listener", scriptless_message_listener},
    };
    for (auto &test : cases) {
        CKContext *c = nullptr;
        try {
            require(CKCreateContext(&c, nullptr, 0, 0) == CK_OK && c, "context");
            test.fn(c); ++passed; std::printf("PASS %s\n", test.name);
        } catch (const std::exception &e) {
            ++failed; std::printf("FAIL %s: %s\n", test.name, e.what());
        }
        if (c) CKCloseContext(c);
    }
    CKShutdown();
    std::printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}

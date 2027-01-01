#include "engine_fixture.h"
#include "engine/sdk/nmo_engine_portal.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "type/nmo_operations.h"
#include "type/nmo_type_guids.h"
#include "engine/engine_internal.h"

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)
#define WRITES (UINT64_C(1) << NMO_ENGINE_EVENT_PARAMETER_WRITE)
#define COPIES (UINT64_C(1) << NMO_ENGINE_EVENT_PARAMETER_COPY)
#define MAX_BYTES 32

typedef struct observed_parameter_copy {
    nmo_engine_t *engine;
    nmo_object_id_t source, destination;
    unsigned writes, copies;
    int32_t expected;
} observed_parameter_copy_t;
static void observe_parameter_copy(const nmo_engine_event_t *e, void *user) {
    observed_parameter_copy_t *p = user;
    if (e->kind == NMO_ENGINE_EVENT_PARAMETER_WRITE) {
        ASSERT_EQ(p->source, e->object_id);
        ASSERT_EQ(0, e->result);
        ++p->writes;
    } else {
        ASSERT_EQ(NMO_ENGINE_EVENT_PARAMETER_COPY, e->kind);
        ASSERT_EQ(p->destination, e->object_id);
        ASSERT_EQ(p->source, (nmo_object_id_t)e->result);
        ++p->copies;
    }
    int32_t actual = 0;
    read_value(&(engine_fixture_t){.engine = p->engine}, e->object_id, &actual, sizeof(actual));
    ASSERT_EQ(p->expected, actual);
}
TEST(engine_param_trace, parameter_trace_preserves_default_copy) {
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "Observed", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t block = fixture_block(&f, GUID_NOP, "Source");
    observed_parameter_copy_t p = {0};
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, block, NMO_SCRIPT_EDIT_PARAM_OUT, CKPGUID_INT,
                                                    "Source", &p.source));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Dest", &p.destination));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, p.source, p.destination));
    fixture_commit_bare(&f, NULL);
    p.engine = f.engine;
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_engine_set_trace(f.engine, observe_parameter_copy, &p);
    p.expected = 17;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, p.source, &p.expected, sizeof(p.expected)));
    ASSERT_EQ(0u, p.writes);
    ASSERT_EQ(0u, p.copies);
    nmo_engine_set_trace_events(f.engine, (UINT64_C(1) << NMO_ENGINE_EVENT_PARAMETER_WRITE) |
                                              (UINT64_C(1) << NMO_ENGINE_EVENT_PARAMETER_COPY));
    for (int i = 0; i < 3; ++i) {
        p.expected = i < 2 ? 17 : -3;
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, p.source, &p.expected, sizeof(p.expected)));
        ASSERT_EQ((unsigned)i + 1, p.writes);
        ASSERT_EQ((unsigned)i + 1, p.copies);
    }
    nmo_engine_set_trace_events(f.engine, 0);
    p.expected = 123;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, p.source, &p.expected, sizeof(p.expected)));
    int32_t actual = 0;
    read_value(&f, p.destination, &actual, sizeof(actual));
    ASSERT_EQ(123, actual);
    ASSERT_EQ(3u, p.copies);
    fixture_end(&f);
}

/* Each event with the bytes its callback read. */
typedef struct seen {
    nmo_engine_event_kind_t kind;
    nmo_object_id_t object, source;
    size_t size;
    uint8_t bytes[MAX_BYTES];
} seen_t;
typedef struct trace_log {
    nmo_engine_t *engine;
    seen_t events[32];
    size_t count;
} trace_log_t;

static void record(const nmo_engine_event_t *e, void *user)
{
    if (e->kind != NMO_ENGINE_EVENT_PARAMETER_WRITE && e->kind != NMO_ENGINE_EVENT_PARAMETER_COPY) return;
    trace_log_t *log = user;
    ASSERT_TRUE(log->count < 32);
    seen_t *seen = &log->events[log->count++];
    *seen = (seen_t){.kind = e->kind, .object = e->object_id, .source = (nmo_object_id_t)e->result};
    const void *data = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(log->engine, e->object_id, &data, &seen->size, NULL));
    ASSERT_TRUE(seen->size <= MAX_BYTES);
    if (seen->size) memcpy(seen->bytes, data, seen->size);
}

/* Select one of the ways a host can run: no callback at all, the default
 * control events, and every combination of the detailed ones. */
enum { TRACE_OFF, TRACE_CONTROL, TRACE_WRITES, TRACE_COPIES, TRACE_BOTH, TRACE_MODES };
static uint64_t begin_trace(engine_fixture_t *f, trace_log_t *log, int mode)
{
    static const uint64_t masks[] = {0, 0, WRITES, COPIES, WRITES | COPIES};
    *log = (trace_log_t){.engine = f->engine};
    nmo_engine_set_trace(f->engine, mode == TRACE_OFF ? NULL : record, log);
    if (mode > TRACE_CONTROL) nmo_engine_set_trace_events(f->engine, masks[mode]);
    return masks[mode];
}

/* The selected events are exactly `expected`, each showing the final value. */
static void check_events(engine_fixture_t *f, trace_log_t *log, uint64_t mask,
                         const seen_t *expected, size_t count)
{
    size_t at = 0;
    for (size_t i = 0; i < count; ++i) {
        if (!(mask & (UINT64_C(1) << expected[i].kind))) continue;
        ASSERT_TRUE(at < log->count);
        const seen_t *seen = &log->events[at++];
        ASSERT_EQ(expected[i].kind, seen->kind);
        ASSERT_EQ(expected[i].object, seen->object);
        ASSERT_EQ(expected[i].source, seen->source);
        const void *data = NULL;
        size_t size = 0;
        ASSERT_EQ(NMO_OK, nmo_engine_param_value(f->engine, seen->object, &data, &size, NULL));
        ASSERT_EQ(size, seen->size);
        ASSERT_TRUE(!size || memcmp(data, seen->bytes, size) == 0);
    }
    ASSERT_EQ(at, log->count);
    log->count = 0;
}
#define WRITE_OF(id) {.kind = NMO_ENGINE_EVENT_PARAMETER_WRITE, .object = (id)}
#define COPY_OF(id, from) {.kind = NMO_ENGINE_EVENT_PARAMETER_COPY, .object = (id), .source = (from)}

/* What must not depend on the trace: parameter bytes and the engine summary. */
typedef struct outcome {
    nmo_status_t status;
    size_t sizes[8];
    uint8_t bytes[8][MAX_BYTES];
    nmo_engine_diagnostic_summary_t summary;
} outcome_t;
static void check_outcome(engine_fixture_t *f, const nmo_object_id_t *ids, size_t count, nmo_status_t status,
                          int mode, outcome_t *baseline)
{
    outcome_t now;
    memset(&now, 0, sizeof(now));
    now.status = status;
    for (size_t i = 0; i < count; ++i) {
        const void *data = NULL;
        ASSERT_EQ(NMO_OK, nmo_engine_param_value(f->engine, ids[i], &data, &now.sizes[i], NULL));
        ASSERT_TRUE(now.sizes[i] <= MAX_BYTES);
        if (now.sizes[i]) memcpy(now.bytes[i], data, now.sizes[i]);
    }
    ASSERT_TRUE(nmo_engine_diagnostic_summary(f->engine, &now.summary));
    if (mode == TRACE_OFF) *baseline = now;
    ASSERT_EQ(baseline->status, now.status);
    ASSERT_EQ(0, memcmp(baseline->sizes, now.sizes, sizeof(now.sizes)));
    ASSERT_EQ(0, memcmp(baseline->bytes, now.bytes, sizeof(now.bytes)));
    ASSERT_EQ(0, memcmp(&baseline->summary, &now.summary, sizeof(now.summary)));
}

static nmo_object_id_t add_param(engine_fixture_t *f, nmo_object_id_t behavior, int kind, nmo_guid_t type,
                                 const char *name)
{
    nmo_object_id_t id = 0;
    return nmo_script_edit_add_parameter(f->tx, behavior, kind, type, name, &id) == NMO_OK ? id : 0;
}

/* A block with every kind of storage the block SDK writes. */
typedef struct ports {
    engine_fixture_t f;
    nmo_engine_block_t block;
    nmo_object_id_t ids[6]; /* in the order of the enum below */
} ports_t;
enum { PORT_TEXT, PORT_TEXT_DEST, PORT_WORD, PORT_VECTOR, PORT_QUAD, PORT_INPUT, PORT_COUNT };

static void begin_ports(ports_t *p)
{
    fixture_begin(&p->f);
    engine_fixture_t *f = &p->f;
    nmo_object_id_t block = fixture_block(f, GUID_NOP, "Ports");
    ASSERT_TRUE(block != 0);
    p->ids[PORT_TEXT] = add_param(f, block, NMO_SCRIPT_EDIT_PARAM_OUT, CKPGUID_STRING, "Text");
    p->ids[PORT_TEXT_DEST] = add_param(f, f->script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_STRING, "Text dest");
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f->tx, p->ids[PORT_TEXT], p->ids[PORT_TEXT_DEST]));
    p->ids[PORT_WORD] = add_param(f, block, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_INT, "Word");
    p->ids[PORT_VECTOR] = add_param(f, block, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_VECTOR, "Vector");
    p->ids[PORT_QUAD] = add_param(f, block, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_QUATERNION, "Quad");
    nmo_object_id_t pin = add_param(f, block, NMO_SCRIPT_EDIT_PARAM_IN, CKPGUID_STRING, "Input");
    p->ids[PORT_INPUT] = add_param(f, f->script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_STRING, "Source");
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f->tx, p->ids[PORT_INPUT], pin));
    fixture_commit_nop(f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f->engine, NMO_ENGINE_START_NONE));
    p->block = (nmo_engine_block_t){f->engine, eng_map_get(&f->engine->node_map, block)};
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f->engine, p->ids[PORT_TEXT], "text", 5));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f->engine, p->ids[PORT_INPUT], "abc", 4));
}

/* One store and the events it should produce. A step that did not run ends the sequence. */
typedef struct store_step {
    bool ran;
    nmo_status_t status;
    size_t count;
    seen_t expected[2];
} store_step_t;

static void check_port_stores(void (*store)(ports_t *, int step, store_step_t *))
{
    static outcome_t baseline[8];
    for (int mode = TRACE_OFF; mode < TRACE_MODES; ++mode) {
        ports_t p = {0};
        trace_log_t log;
        begin_ports(&p);
        uint64_t mask = begin_trace(&p.f, &log, mode);
        for (int step = 0; step < 8; ++step) {
            store_step_t now = {0};
            store(&p, step, &now);
            if (!now.ran) break;
            check_events(&p.f, &log, mask, now.expected, now.count);
            check_outcome(&p.f, p.ids, PORT_COUNT, now.status, mode, &baseline[step]);
        }
        fixture_end(&p.f);
    }
}

static void clear_stores(ports_t *p, int step, store_step_t *now)
{
    now->ran = step < 3;
    if (step == 0) { /* an output and what it feeds, down to size zero */
        now->status = nmo_engine_block_clear_output(&p->block, 0);
        now->expected[0] = (seen_t)WRITE_OF(p->ids[PORT_TEXT]);
        now->expected[1] = (seen_t)COPY_OF(p->ids[PORT_TEXT_DEST], p->ids[PORT_TEXT]);
        now->count = 2;
    } else if (step == 1) {
        now->status = nmo_engine_block_clear_local(&p->block, 0);
        now->expected[0] = (seen_t)WRITE_OF(p->ids[PORT_WORD]);
        now->count = 1;
    } else if (step == 2) { /* refused: nothing to report */
        now->status = nmo_engine_block_clear_output(&p->block, 9);
        ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, now->status);
    }
}

static void local_stores(ports_t *p, int step, store_step_t *now)
{
    static const float values[] = {1, 2, 3, 4};
    static const size_t sizes[] = {4, 12, 16};
    /* Each inline width with a new value, then the same one again, then a
     * slice in place and one that does not fit. */
    int pos = step < 6 ? step / 2 : step == 6 ? 2 : 0;
    now->ran = true;
    now->status = step < 6 ? nmo_engine_block_set_local_value(&p->block, pos, values, sizes[pos])
                           : nmo_engine_block_set_local_bytes(&p->block, pos, step == 6 ? 4 : 5, values, 4);
    ASSERT_EQ(step == 7 ? NMO_ERR_INVALID_ARGUMENT : NMO_OK, now->status);
    now->expected[0] = (seen_t)WRITE_OF(p->ids[PORT_WORD + pos]);
    now->count = now->status == NMO_OK;
}

static void input_stores(ports_t *p, int step, store_step_t *now)
{
    if (step) return;
    now->ran = true;
    nmo_engine_block_reverse_input_string(&p->block, 0);
    char text[4];
    read_value(&p->f, p->ids[PORT_INPUT], text, sizeof(text));
    ASSERT_STR_EQ("cba", text);
    now->expected[0] = (seen_t)WRITE_OF(p->ids[PORT_INPUT]);
    now->count = 1;
}

/* The portal manager fills an output first and publishes it only on request. */
static void portal_stores(ports_t *p, int step, store_step_t *now)
{
    if (step > 1) return;
    now->ran = true;
    now->status = nmo_engine_portal_write_output(&p->block, 0, &p->f.owner_id, 1, step == 1);
    ASSERT_EQ(NMO_OK, now->status);
    if (step == 0) {
        now->expected[0] = (seen_t)WRITE_OF(p->ids[PORT_TEXT]);
        now->count = 1;
    } else {
        now->expected[0] = (seen_t)COPY_OF(p->ids[PORT_TEXT], p->ids[PORT_TEXT]);
        now->expected[1] = (seen_t)COPY_OF(p->ids[PORT_TEXT_DEST], p->ids[PORT_TEXT]);
        now->count = 2;
    }
}

TEST(engine_param_trace, clearing_a_value_is_a_write) { check_port_stores(clear_stores); }
TEST(engine_param_trace, local_stores_are_writes_at_every_width) { check_port_stores(local_stores); }
TEST(engine_param_trace, portal_outputs_are_reported_with_or_without_publishing) { check_port_stores(portal_stores); }
TEST(engine_param_trace, an_input_edited_in_place_is_a_write) { check_port_stores(input_stores); }

/* ---- Operation results ---- */

#define GUID_CUSTOM NMO_GUID(0x70423876, 0x99da1a31)

/* Writes the result and then refuses a negative operand. */
static nmo_status_t custom_twice(const void *a, const nmo_type_descriptor_t *ta, const void *b,
                                 const nmo_type_descriptor_t *tb, void *out,
                                 const nmo_type_descriptor_t *type, void *user)
{
    (void)ta, (void)b, (void)tb, (void)type, (void)user;
    int32_t value;
    memcpy(&value, a, sizeof(value));
    value *= 2;
    memcpy(out, &value, sizeof(value));
    return value < 0 ? NMO_ERR_VALIDATION_FAILED : NMO_OK;
}

static nmo_status_t install_custom(nmo_type_registry_t *types, nmo_operation_registry_t *ops, void *user)
{
    const nmo_operation_desc_t desc = {
        .operation_guid = GUID_CUSTOM, .name = "Twice", .p1_type_guid = CKPGUID_INT,
        .flags = NMO_OP_UNARY, .result_type_guid = CKPGUID_INT, .function = custom_twice, .user_data = user};
    return nmo_operation_registry_register(ops, &desc, types);
}

static void check_operation(nmo_guid_t guid, nmo_guid_t operand, nmo_guid_t result, int32_t left,
                            int32_t right, bool unary, nmo_status_t expected_status, int32_t expected_value)
{
    outcome_t baseline;
    for (int mode = TRACE_OFF; mode < TRACE_MODES; ++mode) {
        engine_fixture_t f = {0};
        f.ctx = nmo_context_create_with_catalog(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR},
                                                install_custom, NULL);
        ASSERT_NOT_NULL(f.ctx);
        f.document = nmo_document_create(f.ctx, NULL);
        ASSERT_NOT_NULL(f.document);
        f.repo = nmo_document_internal_repository(f.document);
        f.owner_id = fixture_create(&f, NMO_CID_3DENTITY, "Owner");
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        nmo_object_id_t ids[4] = {add_param(&f, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, operand, "Left"),
                                  add_param(&f, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, operand, "Right")};
        nmo_object_id_t op = 0;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, guid, ids[0], unary ? 0 : ids[1],
                                                        0, &op));
        const nmo_parameteroperation_state_t *state = fixture_state(&f, op);
        ids[2] = nmo_parameteroperation_out_id(state);
        ((nmo_parameterin_state_t *)fixture_state(&f, nmo_parameteroperation_in1_id(state)))->type_guid = operand;
        ((nmo_parameterin_state_t *)fixture_state(&f, nmo_parameteroperation_in2_id(state)))->type_guid =
            unary ? CKPGUID_NONE : operand;
        ((nmo_parameter_state_t *)fixture_state(&f, ids[2]))->type_guid = result;
        ids[3] = add_param(&f, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, result, "Dest");
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, ids[2], ids[3]));
        fixture_commit_nop(&f, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, ids[0], &left, sizeof(left)));
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, ids[1], &right, sizeof(right)));
        const int32_t old = 0x55;
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, ids[2], &old, sizeof(old)));

        trace_log_t log;
        uint64_t mask = begin_trace(&f, &log, mode);
        ASSERT_EQ(1u, f.engine->operations.count);
        nmo_status_t status = eng_operation_run(f.engine, f.engine->operations.data);
        ASSERT_EQ(expected_status, status);
        const seen_t expected[] = {WRITE_OF(ids[2]), COPY_OF(ids[3], ids[2])};
        check_events(&f, &log, mask, expected, status == NMO_OK ? 2 : 0);
        check_outcome(&f, ids, 4, status, mode, &baseline);
        int32_t actual = 0;
        read_value(&f, ids[3], &actual, sizeof(actual));
        ASSERT_EQ(expected_value, actual);
        fixture_end(&f);
    }
}

TEST(engine_param_trace, word_results_are_writes)
{
    const nmo_guid_t integer = CKPGUID_INT, boolean = CKPGUID_BOOL;
    check_operation(NMO_OP_GUID_ADD, integer, integer, 2, 3, false, NMO_OK, 5);
    check_operation(NMO_OP_GUID_MAX, integer, integer, 2, 3, false, NMO_OK, 3);
    check_operation(NMO_OP_GUID_LESS, integer, boolean, 2, 3, false, NMO_OK, 1);
    check_operation(NMO_OP_GUID_EQUAL, integer, boolean, 2, 3, false, NMO_OK, 0);
    check_operation(NMO_OP_GUID_AND, boolean, boolean, 1, 1, false, NMO_OK, 1);
    check_operation(NMO_OP_GUID_NOT, boolean, boolean, 0, 0, true, NMO_OK, 1);
}
TEST(engine_param_trace, custom_results_are_writes)
{
    check_operation(GUID_CUSTOM, CKPGUID_INT, CKPGUID_INT, 21, 0, true, NMO_OK, 42);
}
TEST(engine_param_trace, a_failed_custom_result_is_not_reported)
{
    check_operation(GUID_CUSTOM, CKPGUID_INT, CKPGUID_INT, -21, 0, true, NMO_ERR_VALIDATION_FAILED, 0x55);
}

/* ---- Stores the engine makes for other calls ---- */

TEST(engine_param_trace, object_copies_report_the_remapped_reference)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t child = fixture_create(&f, NMO_CID_3DENTITY, "Child");
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t reference = add_param(&f, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_3DENTITY, "Ref");
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, reference, &child, sizeof(child)));
    trace_log_t log;
    begin_trace(&f, &log, TRACE_BOTH);
    nmo_object_id_t originals[] = {f.owner_id, child, reference}, copies[3] = {0}, value = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, originals, 3, false, copies));
    read_value(&f, copies[2], &value, sizeof(value));
    ASSERT_EQ(copies[1], value);
    const seen_t *last = NULL;
    for (size_t i = 0; i < log.count; ++i)
        if (log.events[i].object == copies[2]) last = &log.events[i];
    ASSERT_NOT_NULL(last);
    ASSERT_EQ(0, memcmp(&copies[1], last->bytes, sizeof(value)));
    fixture_end(&f);
}

TEST(engine_param_trace, isolated_call_arguments_are_writes)
{
    outcome_t baseline;
    for (int mode = TRACE_OFF; mode < TRACE_MODES; ++mode) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t caller = fixture_block(&f, GUID_NOP, "Caller");
        nmo_object_id_t callee = fixture_block(&f, GUID_NOP, "Callee");
        nmo_object_id_t pin = add_param(&f, callee, NMO_SCRIPT_EDIT_PARAM_IN, CKPGUID_INT, "Argument");
        nmo_object_id_t local = add_param(&f, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_INT, "Storage");
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, local, pin));
        fixture_commit_nop(&f, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
        nmo_engine_block_t block = {f.engine, eng_map_get(&f.engine->node_map, caller)};
        nmo_engine_block_t target = {f.engine, eng_map_get(&f.engine->node_map, callee)};
        trace_log_t log;
        uint64_t mask = begin_trace(&f, &log, mode);
        const int32_t argument = 19;
        nmo_status_t status = nmo_engine_block_call_isolated(&block, "Callee", GUID_NOP,
                                                            nmo_engine_block_version(&target), &argument, 1);
        ASSERT_EQ(NMO_OK, status);
        const seen_t expected[] = {WRITE_OF(local)};
        check_events(&f, &log, mask, expected, 1);
        check_outcome(&f, &local, 1, status, mode, &baseline);
        fixture_end(&f);
    }
}

/* A diamond stores its join once, and no event shows a half-stored batch. */
TEST(engine_param_trace, a_batch_reports_each_slot_once)
{
    outcome_t baseline;
    for (int mode = TRACE_OFF; mode < TRACE_MODES; ++mode) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t ids[4];
        for (int i = 0; i < 4; ++i)
            ids[i] = add_param(&f, f.script_id, NMO_SCRIPT_EDIT_PARAM_OUT, CKPGUID_INT, "Slot");
        const int edges[4][2] = {{0, 1}, {0, 2}, {1, 3}, {2, 3}};
        for (int i = 0; i < 4; ++i)
            ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, ids[edges[i][0]], ids[edges[i][1]]));
        fixture_commit_nop(&f, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
        trace_log_t log;
        uint64_t mask = begin_trace(&f, &log, mode);
        const int32_t value = 77;
        eng_param_t *root = NMO_ARRAY_DATA(eng_param_t, &f.engine->params) + eng_map_get(&f.engine->param_map, ids[0]);
        eng_fixed_writes_t batch = {0};
        ASSERT_TRUE(eng_prepare_fixed_write(f.engine, &batch, root, &value, sizeof(value)));
        ASSERT_EQ(0u, log.count);
        eng_finish_fixed_writes(f.engine, &batch, true);
        const seen_t expected[] = {WRITE_OF(ids[0]), COPY_OF(ids[1], ids[0]), COPY_OF(ids[2], ids[0]),
                                   COPY_OF(ids[3], ids[1])};
        check_events(&f, &log, mask, expected, 4);
        check_outcome(&f, ids, 4, NMO_OK, mode, &baseline);
        batch = (eng_fixed_writes_t){0};
        ASSERT_TRUE(eng_prepare_fixed_write(f.engine, &batch, root, &value, sizeof(value)));
        eng_finish_fixed_writes(f.engine, &batch, false);
        ASSERT_EQ(0u, log.count);
        fixture_end(&f);
    }
}

/* A conversion works in a value that no ID names, so there is nothing to look up. */
TEST(engine_param_trace, unnamed_storage_is_not_reported)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t table = fixture_create(&f, NMO_CID_DATAARRAY, "Table");
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(f.engine, table, -1, CKARRAYTYPE_INT, CKPGUID_INT));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, table, -1, NULL));
    trace_log_t log;
    begin_trace(&f, &log, TRACE_BOTH);
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_column_type(f.engine, table, 0, CKARRAYTYPE_PARAMETER, CKPGUID_INT));
    for (size_t i = 0; i < log.count; ++i) ASSERT_NE(0u, log.events[i].object);
    fixture_end(&f);
}

static void request_shutdown(const nmo_engine_event_t *e, void *user)
{
    (void)e;
    nmo_engine_destroy(user);
}
TEST(engine_param_trace, a_callback_may_request_shutdown)
{
    ports_t p = {0};
    begin_ports(&p);
    nmo_engine_set_trace(p.f.engine, request_shutdown, p.f.engine);
    nmo_engine_set_trace_events(p.f.engine, WRITES);
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(p.f.engine, p.ids[PORT_TEXT], "bye", 4));
    char text[4];
    read_value(&p.f, p.ids[PORT_TEXT_DEST], text, sizeof(text));
    ASSERT_STR_EQ("bye", text);
    fixture_end(&p.f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_param_trace, parameter_trace_preserves_default_copy);
REGISTER_TEST(engine_param_trace, clearing_a_value_is_a_write);
REGISTER_TEST(engine_param_trace, local_stores_are_writes_at_every_width);
REGISTER_TEST(engine_param_trace, portal_outputs_are_reported_with_or_without_publishing);
REGISTER_TEST(engine_param_trace, an_input_edited_in_place_is_a_write);
REGISTER_TEST(engine_param_trace, word_results_are_writes);
REGISTER_TEST(engine_param_trace, custom_results_are_writes);
REGISTER_TEST(engine_param_trace, a_failed_custom_result_is_not_reported);
REGISTER_TEST(engine_param_trace, object_copies_report_the_remapped_reference);
REGISTER_TEST(engine_param_trace, isolated_call_arguments_are_writes);
REGISTER_TEST(engine_param_trace, a_batch_reports_each_slot_once);
REGISTER_TEST(engine_param_trace, unnamed_storage_is_not_reported);
REGISTER_TEST(engine_param_trace, a_callback_may_request_shutdown);
TEST_MAIN_END()

#include "engine_fixture.h"

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)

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
    int32_t actual;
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
    int32_t actual;
    read_value(&f, p.destination, &actual, sizeof(actual));
    ASSERT_EQ(123, actual);
    ASSERT_EQ(3u, p.copies);
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_param_trace, parameter_trace_preserves_default_copy);
TEST_MAIN_END()

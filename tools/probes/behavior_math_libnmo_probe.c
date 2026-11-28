/* Bounded audit sampler. Prints current results, including known incompatibilities. */
#include "behavior_math_cases.h"
#include "engine/engine_internal.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "type/nmo_operations.h"
#include "unit/engine_fixture.h"
#include <math.h>
static nmo_guid_t guid(const uint32_t g[2]) { return NMO_GUID(g[0], g[1]); }
static void dump(const char *name, int status, const void *data, unsigned size)
{
    printf("%s status=%d size=%u bytes=", name, status, size);
    const uint8_t *p = data;
    for (unsigned i = 0; i < size; i++)
        printf("%02x", p[i]);
    puts("");
}
static eng_param_t parameter(nmo_engine_t *e, const uint32_t g[2], const void *v, unsigned size)
{
    eng_param_t p = {0};
    p.kind = ENG_PARAM_LOCAL;
    p.type = guid(g);
    p.type_desc = nmo_type_registry_find_by_guid(e->types, p.type);
    p.source = p.operation = -1;
    p.size = size;
    p.data = calloc(1, size ? size : 1);
    if (size && v)
        memcpy(p.data, v, size);
    return p;
}
static void operation(nmo_engine_t *e, const behavior_math_case_t *t)
{
    eng_param_t a = parameter(e, t->input1, t->a, t->n1), b = parameter(e, t->input2, t->b, t->n2),
                r = parameter(e, t->result, NULL, t->result_size);
    r.kind = ENG_PARAM_OUTPUT;
    memset(r.data, 0xa5, r.size);
    int s = eng_operation_execute(e, guid(t->op), &a, t->n2 ? &b : NULL, &r, false);
    dump(t->name, s, r.data, r.size);
    free(a.data);
    free(b.data);
    free(r.data);
}
static void curve_samples(const char *prefix, const void *curve, unsigned size)
{
    const float xs[] = {0, .1f, .2f, .3f, .4f, .5f, .75f, .9f, 1};
    char name[128];
    for (unsigned i = 0; i < sizeof(xs) / sizeof(xs[0]); i++) {
        float y = nmo_engine_curve_y(curve, size, xs[i]);
        snprintf(name, sizeof(name), "%s_y_%u", prefix, i);
        dump(name, 0, &y, 4);
    }
    float len = -9;
    bool ok = eng_curve2d_length(curve, size, &len);
    snprintf(name, sizeof(name), "%s_length", prefix);
    dump(name, ok ? 0 : 1, &len, 4);
    const float ts[] = {0, .25f, .5f, 1};
    for (unsigned i = 0; i < 4; i++) {
        float p[2] = {-9, -9};
        ok = eng_curve2d_pos(curve, size, ts[i], p);
        snprintf(name, sizeof(name), "%s_pos_%u", prefix, i);
        dump(name, ok ? 0 : 1, p, 8);
    }
}
static bool mixed_curve(uint8_t **data, uint32_t *size)
{
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    nmo_chunk_t *inner = nmo_chunk_create(arena), *outer = nmo_chunk_create(arena);
    nmo_chunk_start_write(inner);
    nmo_chunk_set_data_version(inner, 7);
    nmo_chunk_write_identifier(inner, 0x100);
    nmo_chunk_write_int(inner, 3);
    for (int i = 0; i < 3; i++)
        nmo_chunk_write_int(inner, 0);
    nmo_chunk_write_float(inner, 0);
    const float xy[3][2] = {{0, 0}, {.4f, .9f}, {1, 1}};
    for (int i = 0; i < 3; i++) {
        nmo_chunk_write_dword(inner, 0x10000000u | 1u | (i == 0 ? 2u : 0u));
        const float vals[] = {xy[i][0], xy[i][1], 0, 0, 0, 0, 0, .3f, .7f, .3f, -.5f};
        for (unsigned j = 0; j < 11; j++)
            nmo_chunk_write_float(inner, vals[j]);
    }
    nmo_chunk_close(inner);
    nmo_chunk_start_write(outer);
    nmo_chunk_write_identifier(outer, 0x0e);
    nmo_chunk_write_sub_chunk(outer, inner);
    nmo_chunk_close(outer);
    nmo_parameter_state_t state = {0};
    state.mode = CKPARAM_MODE_SUBCHUNK;
    state.subchunk = outer;
    bool ok = eng_curve_value(NULL, &state, data, size);
    nmo_arena_destroy(arena);
    return ok;
}

static void run_bb(const char *name, nmo_guid_t guid, nmo_guid_t type, const float *a,
                   const float *b, const float *t, unsigned count)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t node = fixture_block(&f, guid, name);
    nmo_object_id_t pins[2] = {BLOCK_PIN(&f, node, 0), BLOCK_PIN(&f, node, 1)};
    for (int i = 0; i < 2; i++)
        nmo_script_edit_set_parameter_type(f.tx, pins[i], type);
    nmo_script_edit_set_parameter_type(
        f.tx, BLOCK_POUT(&f, node, 0),
        nmo_guid_equals(guid, NMO_GUID(0x6e800755, 0x57b64acb)) ? CKPGUID_BOX : type);
    fixture_input_value(&f, pins[0], a, count * 4);
    fixture_input_value(&f, pins[1], b, count * 4);
    if (t)
        fixture_input_value(&f, BLOCK_PIN(&f, node, 2), t, 4);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, node, 0), 0);
    fixture_commit(&f, NULL);
    nmo_engine_start(f.engine, NMO_ENGINE_START_ALL);
    int st = nmo_engine_step(f.engine, 16);
    float r[6] = {0};
    unsigned n = t ? 16 : 24;
    read_value(&f, BLOCK_POUT(&f, node, 0), r, n);
    dump(name, st, r, n);
    fixture_end(&f);
}
static void bb_samples(void)
{
    float lo[3] = {1, 2, 3}, hi[3] = {4, 5, 6};
    run_bb("bb_set_component_box", NMO_GUID(0x6e800755, 0x57b64acb), CKPGUID_VECTOR, lo, hi, NULL,
           3);
    float a[4] = {.18257418f, .36514837f, .54772258f, .73029673f},
          b[4] = {-.51639777f, .25819889f, .25819889f, .77459669f};
    for (int i = 0; i < 12; i++) {
        volatile float scaled = (float)i * .131f;
        float t = scaled - .1f;
        char name[64];
        snprintf(name, sizeof(name), "bb_slerp_%d", i);
        run_bb(name, NMO_GUID(0x35503950, 0x2dde7a65), CKPGUID_QUATERNION, a, b, &t, 4);
    }
}
static nmo_object_id_t trace_ops[3];
static char trace_text[32];
static unsigned trace_size;
static void trace_operation(const nmo_engine_event_t *ev, void *unused)
{
    (void)unused;
    if (ev->kind == NMO_ENGINE_EVENT_OPERATION)
        for (int i = 0; i < 3; i++)
            if (ev->object_id == trace_ops[i] && trace_size < 31)
                trace_text[trace_size++] = "ABT"[i];
}
static void bb_read_order(void)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t node =
        fixture_block(&f, NMO_GUID(0x17171700, 0x17171700), "Interpolator Float");
    nmo_object_id_t zero = 0;
    nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_FLOAT,
                                  "zero", &zero);
    for (int i = 0; i < 3; i++) {
        nmo_script_edit_add_operation(f.tx, f.script_id, NMO_OP_GUID_ADD, zero, zero, 0,
                                      &trace_ops[i]);
        const nmo_parameteroperation_state_t *state = fixture_state(&f, trace_ops[i]);
        nmo_script_edit_connect_parameter(f.tx, nmo_parameteroperation_out_id(state),
                                          BLOCK_PIN(&f, node, i));
    }
    fixture_link(&f, f.script_in, BLOCK_IN(&f, node, 0), 0);
    fixture_commit(&f, NULL);
    nmo_engine_start(f.engine, NMO_ENGINE_START_ALL);
    memset(trace_text, 0, sizeof(trace_text));
    trace_size = 0;
    nmo_engine_set_trace(f.engine, trace_operation, NULL);
    nmo_engine_step(f.engine, 16);
    printf("bb_interpolator_read_order trace=%s\n", trace_text);
    fixture_end(&f);
}
int main(void)
{
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit_bare(&f, NULL);
    for (unsigned i = 0; i < sizeof(behavior_math_cases) / sizeof(behavior_math_cases[0]); i++)
        operation(f.engine, &behavior_math_cases[i]);
    uint8_t *data = NULL;
    uint32_t size = 0;
    if (!eng_curve_value(NULL, NULL, &data, &size))
        return 2;
    curve_samples("curve_default", data, size);
    free(data);
    if (!mixed_curve(&data, &size))
        return 3;
    curve_samples("curve_mixed", data, size);
    free(data);
    fixture_end(&f);
    eng_vector_t magnitude_sample = {1.0e20f, 1.0e20f, 1.0e20f};
    float magnitude_result = eng_vector_magnitude_rounded_square(&magnitude_sample);
    dump("free_magnitude_large", 0, &magnitude_result, 4);
    bb_samples();
    bb_read_order();
    return 0;
}

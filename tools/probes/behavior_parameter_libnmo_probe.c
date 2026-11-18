/* Behavioral audit value sampler, not a passing conformance test.
 * Fixed baseline and out-of-tree build instructions:
 * docs/behavior-parameter-audit.md. Requires NMO_TEST_DATA_DIR pointing to the
 * repository data directory. Deliberately prints current libnmo results
 * (including known mismatches). Does not participate in default CI. */

#include "engine/engine_internal.h"
#include "type/nmo_operations.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"
#include "unit/engine_fixture.h"
#include <math.h>
#include <stdint.h>
static eng_param_t parameter(nmo_engine_t *e, nmo_guid_t g, const void *v, size_t n)
{
    eng_param_t p = {0};
    p.kind = ENG_PARAM_LOCAL;
    p.type = g;
    p.type_desc = nmo_type_registry_find_by_guid(e->types, g);
    p.source = p.operation = -1;
    p.size = (uint32_t)n;
    p.data = calloc(1, n ? n : 1);
    if (n && v)
        memcpy(p.data, v, n);
    return p;
}
static void run(nmo_engine_t *e, const char *name, nmo_guid_t op, nmo_guid_t t1, const void *a,
                size_t as, nmo_guid_t t2, const void *b, size_t bs, nmo_guid_t tr, size_t os)
{
    eng_param_t x = parameter(e, t1, a, as), y = parameter(e, t2, b, bs),
                r = parameter(e, tr, NULL, os);
    memset(r.data, 0xa5, os);
    r.kind = ENG_PARAM_OUTPUT;
    nmo_status_t s = eng_operation_execute(e, op, &x, bs ? &y : NULL, &r, false);
    uint32_t u = 0;
    float f = 0;
    if (r.size >= 4) {
        memcpy(&u, r.data, 4);
        memcpy(&f, r.data, 4);
    }
    printf("%s status=%d size=%u bits=%08x int=%d float=%.9g", name, s, r.size, u, (int32_t)u, f);
    if (r.size > 4) {
        printf(" bytes=");
        for (unsigned i = 0; i < r.size; i++)
            printf("%02x", r.data[i]);
    }
    puts("");
    free(x.data);
    free(y.data);
    free(r.data);
}
int main(void)
{
    engine_fixture_t fx;
    fixture_begin(&fx);
    fixture_commit_bare(&fx, NULL);
    nmo_engine_t *e = fx.engine;
    float f = -16777216.0f, g = -.75f, two = 2.f, z = 0.f;
    int32_t i = 16777217, j = 1, k = 0, m = -1, three = 3;
    run(e, "mixed_float_add", NMO_OP_GUID_ADD, CKPGUID_FLOAT, &f, 4, CKPGUID_INT, &i, 4,
        CKPGUID_FLOAT, 4);
    run(e, "mixed_int_add", NMO_OP_GUID_ADD, CKPGUID_INT, &j, 4, CKPGUID_FLOAT, &g, 4, CKPGUID_INT,
        4);
    float one = 1.f;
    run(e, "mixed_inferior_fi", NMO_OP_GUID_LESS, CKPGUID_FLOAT, &one, 4, CKPGUID_INT, &k, 4,
        CKPGUID_BOOL, 4);
    run(e, "asin_domain", NMO_OP_GUID_ASIN, CKPGUID_FLOAT, &two, 4, CKPGUID_NONE, NULL, 0,
        CKPGUID_FLOAT, 4);
    run(e, "negative_modulo", NMO_OP_GUID_MODULO, CKPGUID_INT, &m, 4, CKPGUID_INT, &three, 4,
        CKPGUID_INT, 4);
    run(e, "zero_modulo", NMO_OP_GUID_MODULO, CKPGUID_INT, &j, 4, CKPGUID_INT, &k, 4, CKPGUID_INT,
        4);
    float va[3] = {1, 2, 3}, vb[3] = {0, 1, 1};
    run(e, "vector_div_zero", NMO_OP_GUID_DIVIDE, CKPGUID_VECTOR, va, 12, CKPGUID_VECTOR, vb, 12,
        CKPGUID_VECTOR, 12);
    float na[3] = {NAN, 2, 3}, nb[3] = {1, 2, 3};
    run(e, "vector_max_nan", NMO_OP_GUID_MAX, CKPGUID_VECTOR, na, 12, CKPGUID_VECTOR, nb, 12,
        CKPGUID_VECTOR, 12);
    run(e, "float_equal_zero", NMO_OP_GUID_EQUAL, CKPGUID_FLOAT, &z, 4, CKPGUID_FLOAT, &z, 4,
        CKPGUID_BOOL, 4);
    int32_t bytezero = 256;
    run(e, "bool_not_first_byte", NMO_GUID(0x599c2cb6, 0x3e7d4de8), CKPGUID_BOOL, &bytezero, 4,
        CKPGUID_NONE, NULL, 0, CKPGUID_BOOL, 4);
    float boxa[6] = {3, 3, 3, 0, 0, 0}, boxb[6] = {2, 2, 2, 1, 1, 1};
    run(e, "box_add_order", NMO_OP_GUID_ADD, CKPGUID_BOX, boxa, 24, CKPGUID_BOX, boxb, 24,
        CKPGUID_BOX, 24);
    uint32_t ids[1] = {42};
    run(e, "array_sub_empty", NMO_OP_GUID_SUBTRACT, CKPGUID_OBJECTARRAY, ids, 4,
        CKPGUID_OBJECTARRAY, ids, 4, CKPGUID_OBJECTARRAY, 4);
    float singular[16] = {0};
    run(e, "singular_matrix_inverse", NMO_OP_GUID_INVERSE, CKPGUID_MATRIX, singular, 64,
        CKPGUID_NONE, NULL, 0, CKPGUID_MATRIX, 64);
    float nonsingular[16] = {3416, -4467, -1700, 0, 4557, -1909, 810, 0,
                             4690, -1435, 2740,  0, 0,    0,     0,   1};
    run(e, "matrix_inverse_rounding", NMO_OP_GUID_INVERSE, CKPGUID_MATRIX, nonsingular, 64,
        CKPGUID_NONE, NULL, 0, CKPGUID_MATRIX, 64);
    float phi = 1.0471975512f;
    run(e, "spheric_x", NMO_OP_GUID_SPHERIC_TO_CART, CKPGUID_FLOAT, &z, 4, CKPGUID_FLOAT, &phi, 4,
        CKPGUID_VECTOR, 12);

    float tau = 6.283185307179586f;
    eng_param_t angle = parameter(e, CKPGUID_ANGLE, &tau, 4);
    char *angle_text = eng_param_text(e, &angle);
    printf("angle_full_turn_text value=%s\n", angle_text ? angle_text : "<unsupported>");
    free(angle_text);
    free(angle.data);
    float quat[4] = {0};
    eng_param_t quaternion = parameter(e, CKPGUID_QUATERNION, quat, sizeof(quat));
    nmo_status_t text_status = eng_param_set_text(e, &quaternion, "1,2,3");
    memcpy(quat, quaternion.data, sizeof(quat));
    printf("quaternion_partial_text status=%d w=%g\n", text_status, quat[3]);
    free(quaternion.data);
    e->input.mouse[0] = -5.0f;
    e->input.mouse[1] = 1000.0f;
    int32_t absolute = 1;
    run(e, "mouse_absolute_no_render_context", NMO_GUID(0x06ea0201, 0x680e3a62), CKPGUID_BOOL,
        &absolute, 4, CKPGUID_NONE, NULL, 0, CKPGUID_2DVECTOR, 8);
    const nmo_type_descriptor_t *tf = nmo_type_registry_find_by_guid(e->types, CKPGUID_FLOAT),
                                *ti = nmo_type_registry_find_by_guid(e->types, CKPGUID_INT);
    const nmo_operation_tree_cell_t *untyped = NULL, *typed = NULL;
    nmo_guid_t inverse = NMO_OP_GUID_INVERSE;
    nmo_status_t us =
        nmo_operation_registry_find(e->operations_registry, &inverse, tf, NULL, e->types, &untyped);
    nmo_status_t ts = nmo_operation_registry_find_typed(e->operations_registry, &inverse, tf, NULL,
                                                        ti, e->types, &typed);
    printf("typed_after_untyped untyped_status=%d typed_status=%d "
           "result_is_int=%d same_cell=%d\n",
           us, ts, typed && nmo_guid_equals(typed->desc.result_type_guid, CKPGUID_INT),
           untyped == typed);
    fixture_end(&fx);
    return 0;
}

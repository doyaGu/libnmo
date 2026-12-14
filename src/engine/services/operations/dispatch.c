/**
 * @file dispatch.c
 * @brief How the parameter code runs the plugin's operations that read
 *        their operands the engine's own way (services/operations/operations.h).
 */

#include "operations_internal.h"
#include "type/nmo_builtin_operations.h"
#include "type/nmo_operations.h"
#include "type/nmo_type_guids.h"

static double eng_numeric_sample(const nmo_engine_t *engine, const eng_param_t *source, bool floating)
{
    if (source == NULL) return 0.0;
    if (!floating) return eng_param_read_int(engine, source);
    float value;
    eng_param_read_floats(engine, source, &value, 1);
    return value;
}

static bool eng_operation_done(nmo_status_t *status, nmo_status_t result)
{
    *status = result;
    return true;
}

bool eng_operation_run_special(nmo_engine_t *engine, const eng_op_lookup_t *binding,
                               eng_param_t *in1, eng_param_t *in2, eng_param_t *src1,
                               eng_param_t *src2, eng_param_t *out, nmo_status_t *status)
{
    const eng_scalar_reads_t order = eng_scalar_reads(binding);
    if (order != ENG_READ_DEFAULT)
        return eng_operation_done(status, eng_eval_sampled(engine, binding, order, binding->swap ? in2 : in1,
                                                           binding->swap ? in1 : in2, out));
    if (binding->builtin != NULL) {
        if (eng_per_second_binding(binding->builtin))
            return eng_operation_done(status, eng_per_second_active(engine, binding->builtin, src1, out));
        bool float_result, minimum;
        if (eng_mixed_extremum_binding(binding->builtin, &float_result, &minimum)) {
            return eng_operation_done(status, eng_mixed_extremum(engine, binding->swap ? in2 : in1,
                                                                 binding->swap ? in1 : in2, out,
                                                                 float_result, minimum, true));
        }
        bool float_first;
        eng_numeric_comparison_fn compare = eng_mixed_comparison_binding(binding->builtin, &float_first);
        if (compare) {
            eng_param_t *left = binding->swap ? src2 : src1;
            eng_param_t *right = binding->swap ? src1 : src2;
            eng_param_update(engine, left);
            if (engine->failed) return eng_operation_done(status, NMO_ERR_VALIDATION_FAILED);
            /* Retain the first value before the second demand can publish back into it. */
            const double lhs = eng_numeric_sample(engine, left, float_first);
            eng_param_update(engine, right);
            if (engine->failed) return eng_operation_done(status, NMO_ERR_VALIDATION_FAILED);
            const double rhs = eng_numeric_sample(engine, right, !float_first);
            return eng_operation_done(status, eng_publish_word(engine, out, compare(lhs, rhs)));
        }
    }
    return false;
}

/* A registered replacement may use a built-in GUID. Match the actual callee too. */
static bool describe_fast(const eng_op_lookup_t *b, eng_op_fast_desc_t *desc)
{
    if (!b->cell || b->builtin || b->swap || !b->t1 || b->t1 != b->t2 || !b->tr ||
        b->t1->size != 4 || b->tr->size < 4) return false;
    nmo_operation_fn fn = b->cell->desc.function;
    /* The selected function, not the declared pin GUID, determines how
       CK samples four-byte derived types (e.g. Time inherits Float). */
    bool floating;
    nmo_guid_t kind = nmo_builtin_arithmetic_kind(fn, &floating);
    if (!nmo_guid_is_null(kind)) {
        if (!nmo_guid_equals(kind, b->guid) || b->tr->size != 4) return false;
        *desc = (eng_op_fast_desc_t){.order = ENG_OP_ORDER_LR, .floating = floating,
            .op = nmo_guid_equals(kind, NMO_OP_GUID_ADD) ? ENG_SC_ADD :
                  nmo_guid_equals(kind, NMO_OP_GUID_SUBTRACT) ? ENG_SC_SUB : ENG_SC_MUL};
        return true;
    }
    bool fp = nmo_guid_equals(b->t1->guid, CKPGUID_FLOAT);
    bool boolean = nmo_guid_equals(b->t1->guid, CKPGUID_BOOL);
    if (!fp && !boolean && !nmo_guid_equals(b->t1->guid, CKPGUID_INT)) return false;
    eng_op_fast_desc_t d = {.order = ENG_OP_ORDER_LR, .floating = fp, .boolean = boolean};
    if (nmo_builtin_is_scalar_extremum(fn, &floating)) {
        if (fp != floating) return false;
        d.op = nmo_guid_equals(b->guid, NMO_OP_GUID_MIN) ? ENG_SC_MIN : ENG_SC_MAX;
        d.order = fp ? ENG_OP_ORDER_RL_RELOAD_R : ENG_OP_ORDER_RL_SNAP_R;
    } else if (nmo_builtin_is_int_order(fn) || nmo_builtin_is_float_order(fn)) {
        if (nmo_guid_equals(b->guid, NMO_OP_GUID_LESS)) d.op = ENG_SC_LT;
        else if (nmo_guid_equals(b->guid, NMO_OP_GUID_LESS_EQ)) d.op = ENG_SC_LE;
        else if (nmo_guid_equals(b->guid, NMO_OP_GUID_GREATER)) d.op = ENG_SC_GT;
        else if (nmo_guid_equals(b->guid, NMO_OP_GUID_GREATER_EQ)) d.op = ENG_SC_GE;
        else return false;
    } else if (fn == nmo_builtin_bool_and || fn == nmo_builtin_bool_or) {
        d.op = fn == nmo_builtin_bool_and ? ENG_SC_AND : ENG_SC_OR;
        d.order = d.op == ENG_SC_AND ? ENG_OP_ORDER_BOOL_AND_SC : ENG_OP_ORDER_BOOL_OR_SC;
    } else if (fn == nmo_builtin_bool_xor) d.op = ENG_SC_XOR;
    else if (fn == nmo_builtin_bool_equal || fn == nmo_builtin_dword_equal) d.op = ENG_SC_EQ_BITS;
    else if (fn == nmo_builtin_bool_not_equal || fn == nmo_builtin_dword_not_equal) d.op = ENG_SC_NE_BITS;
    else return false;
    *desc = d;
    return true;
}

const struct eng_builtin_operations eng_builtin_operations = {
    .describe_fast = describe_fast,
    .find = eng_operation_builtin,
    .find_text = eng_operation_builtin_text,
    .run_special = eng_operation_run_special,
};

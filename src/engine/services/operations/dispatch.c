/**
 * @file dispatch.c
 * @brief How the parameter code runs the plugin's operations that read
 *        their operands the engine's own way (services/operations/operations.h).
 */

#include "operations_internal.h"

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

const struct eng_builtin_operations eng_builtin_operations = {
    .find = eng_operation_builtin,
    .find_text = eng_operation_builtin_text,
    .run_special = eng_operation_run_special,
};

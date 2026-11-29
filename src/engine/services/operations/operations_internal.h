/** @file operations_internal.h What the engine's Parameter Operations files share. */

#ifndef ENG_SERVICES_OPERATIONS_OPERATIONS_INTERNAL_H
#define ENG_SERVICES_OPERATIONS_OPERATIONS_INTERNAL_H

#include "../../engine_internal.h"
#include "operations.h"

/* query.c: the operations that read objects' state (the getters) */
eng_builtin_op_fn eng_operation_builtin_query(nmo_guid_t operation, nmo_guid_t result,
                                              nmo_guid_t input1, nmo_guid_t input2);
/* The plugin's operations on values the registry lacks (values.c) */
eng_builtin_op_fn eng_operation_builtin_values(nmo_guid_t operation, nmo_guid_t result,
                                               nmo_guid_t input1, nmo_guid_t input2);
typedef bool (*eng_numeric_comparison_fn)(double left, double right);
eng_numeric_comparison_fn eng_mixed_comparison_binding(eng_builtin_op_fn fn, bool *float_first);
typedef enum eng_scalar_reads {
    ENG_READ_DEFAULT, ENG_READ_INT_MODULO, ENG_READ_LEFT_RIGHT, ENG_READ_RIGHT_LEFT, ENG_READ_INT_DIVISOR, ENG_READ_FLOAT_DIVISOR,
    ENG_READ_RANDOM_INT, ENG_READ_RANDOM_FLOAT
} eng_scalar_reads_t;
eng_scalar_reads_t eng_random_reads(eng_builtin_op_fn fn);
eng_scalar_reads_t eng_scalar_reads(const eng_op_lookup_t *binding);
nmo_status_t eng_eval_sampled(nmo_engine_t *engine, const eng_op_lookup_t *binding, eng_scalar_reads_t order,
                              eng_param_t *left_pin, eng_param_t *right_pin, eng_param_t *out);
bool eng_per_second_binding(eng_builtin_op_fn fn);
nmo_status_t eng_per_second_active(nmo_engine_t *engine, eng_builtin_op_fn fn, eng_param_t *src, eng_param_t *out);
bool eng_mixed_extremum_binding(eng_builtin_op_fn fn, bool *float_result, bool *minimum);
nmo_status_t eng_mixed_extremum(nmo_engine_t *engine, eng_param_t *first, eng_param_t *second,
                                eng_param_t *out, bool float_result, bool minimum, bool active);

#endif /* ENG_SERVICES_OPERATIONS_OPERATIONS_INTERNAL_H */

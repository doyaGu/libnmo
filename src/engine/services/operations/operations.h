/**
 * @file services/operations/operations.h
 * @brief The Parameter Operations the engine runs itself, as the parameter
 *        code finds and runs them (src/engine/operations/).
 *
 * Only the parameter code and the engine's composition (src/engine/modules.c,
 * which hands the parameter code eng_builtin_operations) include this header
 * (tests/layering_audit.cmake checks it): the rest of the engine runs
 * operations through eng_operation_run() and eng_operation_execute().
 */

#ifndef ENG_SERVICES_OPERATIONS_OPERATIONS_H
#define ENG_SERVICES_OPERATIONS_OPERATIONS_H

#include "../../engine_internal.h"

/*
 * The function the engine runs `operation` with itself (strings, objects);
 * NULL when the operation registry has to.
 */
eng_builtin_op_fn eng_operation_builtin(nmo_guid_t operation, nmo_guid_t result,
                                        nmo_guid_t input1, nmo_guid_t input2);
eng_builtin_op_fn eng_operation_builtin_text(nmo_guid_t operation, nmo_guid_t result,
                                             nmo_guid_t input1, nmo_guid_t input2);
/*
 * The plugin's operations whose operands the engine reads its own way: the
 * getters sampled in the plugin's order, Per Second, and the minimums,
 * maximums and comparisons of an integer with a float. Runs `binding`'s and
 * returns true with its result in `*status`; false for an operation the
 * caller runs the usual way. `in1` and `in2` are the operation's inputs,
 * `src1` and `src2` the values they read.
 */
bool eng_operation_run_special(nmo_engine_t *engine, const eng_op_lookup_t *binding,
                               eng_param_t *in1, eng_param_t *in2, eng_param_t *src1,
                               eng_param_t *src2, eng_param_t *out, nmo_status_t *status);

/* The functions above, as the parameter code calls them (engine->builtin_operations) */
struct eng_builtin_operations {
    bool (*describe_fast)(const eng_op_lookup_t *binding, eng_op_fast_desc_t *desc);
    eng_builtin_op_fn (*find)(nmo_guid_t operation, nmo_guid_t result, nmo_guid_t input1, nmo_guid_t input2);
    eng_builtin_op_fn (*find_text)(nmo_guid_t operation, nmo_guid_t result, nmo_guid_t input1,
                                   nmo_guid_t input2);
    bool (*run_special)(nmo_engine_t *engine, const eng_op_lookup_t *binding, eng_param_t *in1,
                        eng_param_t *in2, eng_param_t *src1, eng_param_t *src2, eng_param_t *out,
                        nmo_status_t *status);
};
extern const struct eng_builtin_operations eng_builtin_operations;

#endif /* ENG_SERVICES_OPERATIONS_OPERATIONS_H */

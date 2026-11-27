#ifndef NMO_BUILTIN_OPERATION_TABLE_H
#define NMO_BUILTIN_OPERATION_TABLE_H

#include "type/nmo_operation_system.h"

#include <stddef.h>

/* The engine recognizes the bound stock functions for operand order and CKBOOL
 * storage. A registry override of the same signature has its own implementation. */
nmo_status_t nmo_builtin_bool_and(const void *p1_data, const nmo_type_descriptor_t *p1_type,
                                  const void *p2_data, const nmo_type_descriptor_t *p2_type,
                                  void *result_data, const nmo_type_descriptor_t *result_type, void *user_data);
nmo_status_t nmo_builtin_bool_or(const void *p1_data, const nmo_type_descriptor_t *p1_type,
                                  const void *p2_data, const nmo_type_descriptor_t *p2_type,
                                  void *result_data, const nmo_type_descriptor_t *result_type, void *user_data);
nmo_status_t nmo_builtin_bool_not(const void *p1_data, const nmo_type_descriptor_t *p1_type,
                                  const void *p2_data, const nmo_type_descriptor_t *p2_type,
                                  void *result_data, const nmo_type_descriptor_t *result_type, void *user_data);
nmo_status_t nmo_builtin_bool_xor(const void *p1_data, const nmo_type_descriptor_t *p1_type,
                                  const void *p2_data, const nmo_type_descriptor_t *p2_type,
                                  void *result_data, const nmo_type_descriptor_t *result_type, void *user_data);
nmo_status_t nmo_builtin_bool_equal(const void *p1_data, const nmo_type_descriptor_t *p1_type,
                                  const void *p2_data, const nmo_type_descriptor_t *p2_type,
                                  void *result_data, const nmo_type_descriptor_t *result_type, void *user_data);
nmo_status_t nmo_builtin_bool_not_equal(const void *p1_data, const nmo_type_descriptor_t *p1_type,
                                  const void *p2_data, const nmo_type_descriptor_t *p2_type,
                                  void *result_data, const nmo_type_descriptor_t *result_type, void *user_data);
nmo_status_t nmo_builtin_dword_equal(const void *p1_data, const nmo_type_descriptor_t *p1_type,
                                  const void *p2_data, const nmo_type_descriptor_t *p2_type,
                                  void *result_data, const nmo_type_descriptor_t *result_type, void *user_data);
nmo_status_t nmo_builtin_dword_not_equal(const void *p1_data, const nmo_type_descriptor_t *p1_type,
                                  const void *p2_data, const nmo_type_descriptor_t *p2_type,
                                  void *result_data, const nmo_type_descriptor_t *result_type, void *user_data);
bool nmo_builtin_is_int_order(nmo_operation_fn fn);
bool nmo_builtin_is_float_order(nmo_operation_fn fn);
bool nmo_builtin_samples_arithmetic(nmo_operation_fn fn);
bool nmo_builtin_is_int_modulo(nmo_operation_fn fn);
nmo_operation_fn nmo_bound_trigonometry(nmo_operation_fn fn);
nmo_operation_fn nmo_bound_inverse(nmo_operation_fn fn);
bool nmo_builtin_is_scalar_division(nmo_operation_fn fn, bool *floating);
bool nmo_builtin_is_scalar_extremum(nmo_operation_fn fn, bool *floating);

/*
 * Row constructors for the builtin operation tables. Each row registers one
 * operation for a single scalar type. Row arguments:
 *   OP        operation family GUID (NMO_OP_GUID_*)
 *   NAME      operation name
 *   DESC      human-readable description
 *   TYPE      GUID of the operand type (both operands for binary rows)
 *   PRIO      priority for ambiguous matches (higher wins)
 *   FN        operation function
 */

/* (TYPE, TYPE) -> TYPE */
#define NMO_OP_ROW_BINARY(OP, NAME, DESC, TYPE, PRIO, FN) \
    { \
        .operation_guid = OP, \
        .p1_type_guid = TYPE, \
        .p2_type_guid = TYPE, \
        .result_type_guid = TYPE, \
        .function = FN, \
        .flags = NMO_OP_BINARY, \
        .priority = PRIO, \
        .name = NAME, \
        .description = DESC, \
    }

/* (TYPE, TYPE) -> BOOL */
#define NMO_OP_ROW_PREDICATE(OP, NAME, DESC, TYPE, PRIO, FN) \
    { \
        .operation_guid = OP, \
        .p1_type_guid = TYPE, \
        .p2_type_guid = TYPE, \
        .result_type_guid = CKPGUID_BOOL, \
        .function = FN, \
        .flags = NMO_OP_BINARY, \
        .priority = PRIO, \
        .name = NAME, \
        .description = DESC, \
    }

/* (TYPE) -> TYPE */
#define NMO_OP_ROW_UNARY(OP, NAME, DESC, TYPE, PRIO, FN) \
    { \
        .operation_guid = OP, \
        .p1_type_guid = TYPE, \
        .result_type_guid = TYPE, \
        .function = FN, \
        .flags = NMO_OP_UNARY, \
        .priority = PRIO, \
        .name = NAME, \
        .description = DESC, \
    }

/* Register every row in order; stops at the first failure. */
static inline nmo_status_t nmo_register_operation_table(
    nmo_operation_registry_t *operation_registry,
    const nmo_operation_desc_t *operations,
    size_t count,
    const nmo_type_registry_t *type_registry)
{
    for (size_t i = 0; i < count; ++i) {
        nmo_status_t status =
            nmo_operation_registry_register(operation_registry, &operations[i], type_registry);
        if (status != NMO_OK) {
            return status;
        }
    }
    return NMO_OK;
}

#endif /* NMO_BUILTIN_OPERATION_TABLE_H */

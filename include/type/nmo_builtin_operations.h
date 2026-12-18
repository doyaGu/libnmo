/** @file nmo_builtin_operations.h Built-in parameter operation predicates and table helpers. */

#ifndef NMO_TYPE_BUILTIN_OPERATIONS_H
#define NMO_TYPE_BUILTIN_OPERATIONS_H

#include "type/nmo_operation_system.h"

#include <stddef.h>

#define NMO_BUILTIN_OPERATIONS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_BUILTIN_OPERATIONS_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

NMO_API nmo_status_t nmo_builtin_bool_and(const void *p1_data, const nmo_type_descriptor_t *p1_type,
                                          const void *p2_data, const nmo_type_descriptor_t *p2_type,
                                          void *result_data, const nmo_type_descriptor_t *result_type, void *user_data);
NMO_API nmo_status_t nmo_builtin_bool_or(const void *p1_data, const nmo_type_descriptor_t *p1_type,
                                         const void *p2_data, const nmo_type_descriptor_t *p2_type,
                                         void *result_data, const nmo_type_descriptor_t *result_type, void *user_data);
NMO_API nmo_status_t nmo_builtin_bool_not(const void *p1_data, const nmo_type_descriptor_t *p1_type,
                                          const void *p2_data, const nmo_type_descriptor_t *p2_type,
                                          void *result_data, const nmo_type_descriptor_t *result_type, void *user_data);
NMO_API nmo_status_t nmo_builtin_bool_xor(const void *p1_data, const nmo_type_descriptor_t *p1_type,
                                          const void *p2_data, const nmo_type_descriptor_t *p2_type,
                                          void *result_data, const nmo_type_descriptor_t *result_type, void *user_data);
NMO_API nmo_status_t nmo_builtin_bool_equal(const void *p1_data, const nmo_type_descriptor_t *p1_type,
                                            const void *p2_data, const nmo_type_descriptor_t *p2_type,
                                            void *result_data, const nmo_type_descriptor_t *result_type, void *user_data);
NMO_API nmo_status_t nmo_builtin_bool_not_equal(const void *p1_data, const nmo_type_descriptor_t *p1_type,
                                                const void *p2_data, const nmo_type_descriptor_t *p2_type,
                                                void *result_data, const nmo_type_descriptor_t *result_type, void *user_data);
NMO_API nmo_status_t nmo_builtin_dword_equal(const void *p1_data, const nmo_type_descriptor_t *p1_type,
                                             const void *p2_data, const nmo_type_descriptor_t *p2_type,
                                             void *result_data, const nmo_type_descriptor_t *result_type, void *user_data);
NMO_API nmo_status_t nmo_builtin_dword_not_equal(const void *p1_data, const nmo_type_descriptor_t *p1_type,
                                                 const void *p2_data, const nmo_type_descriptor_t *p2_type,
                                                 void *result_data, const nmo_type_descriptor_t *result_type, void *user_data);
NMO_API bool nmo_builtin_is_int_order(nmo_operation_fn fn);
NMO_API bool nmo_builtin_is_float_order(nmo_operation_fn fn);
NMO_API bool nmo_builtin_samples_arithmetic(nmo_operation_fn fn);
/** Identify the arithmetic implementation, including inherited bindings. */
NMO_API nmo_guid_t nmo_builtin_arithmetic_kind(nmo_operation_fn fn, bool *floating);
NMO_API bool nmo_builtin_is_int_modulo(nmo_operation_fn fn);
NMO_API nmo_operation_fn nmo_bound_trigonometry(nmo_operation_fn fn);
NMO_API nmo_operation_fn nmo_bound_inverse(nmo_operation_fn fn);
NMO_API bool nmo_builtin_is_scalar_division(nmo_operation_fn fn, bool *floating);
NMO_API bool nmo_builtin_is_scalar_extremum(nmo_operation_fn fn, bool *floating);
/** Return the canonical comparison or extremum GUID for this scalar implementation. */
NMO_API nmo_guid_t nmo_builtin_scalar_order_kind(nmo_operation_fn fn, bool *floating);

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

#ifdef __cplusplus
}
#endif

#endif /* NMO_TYPE_BUILTIN_OPERATIONS_H */

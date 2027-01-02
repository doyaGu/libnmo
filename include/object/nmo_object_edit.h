#ifndef NMO_OBJECT_EDIT_H
#define NMO_OBJECT_EDIT_H

#include "document/nmo_document_edit.h"

#include <stdbool.h>
#include <stdint.h>

#define NMO_OBJECT_IMPORT_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_OBJECT_IMPORT_API_TIER NMO_API_TIER_ADVANCED_C

#include "core/nmo_guid.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_arena nmo_arena_t;
typedef struct nmo_type_registry nmo_type_registry_t;

typedef struct nmo_object_field_edit {
    const char *field_name;
    const char *value_str;
} nmo_object_field_edit_t;

typedef struct nmo_object_field_edit_result {
    size_t applied;
    size_t failed;
} nmo_object_field_edit_result_t;

typedef struct nmo_object_create_desc {
    nmo_class_id_t class_id;
    const char *name;
    nmo_guid_t type_guid;
} nmo_object_create_desc_t;

#define NMO_IMPORT_CREATE_MISSING  0x0001
#define NMO_IMPORT_DRY_RUN         0x0002

typedef struct nmo_import_result {
    size_t objects_updated;
    size_t objects_created;
    size_t fields_written;
    size_t fields_skipped;
    size_t errors;
} nmo_import_result_t;

typedef enum nmo_manager_entry_policy {
    NMO_MANAGER_ENTRY_POLICY_REQUIRE_EXISTING = 0,
    NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING = 1
} nmo_manager_entry_policy_t;

typedef enum nmo_manager_entry_schema {
    NMO_MANAGER_ENTRY_SCHEMA_AUTO = 0,
    NMO_MANAGER_ENTRY_SCHEMA_MESSAGE = 1,
    NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE = 2
} nmo_manager_entry_schema_t;

typedef struct nmo_manager_entry_create_options {
    bool enabled;
    nmo_guid_t attribute_type_guid;
    const char *category;
    bool has_compatible_class_id;
    uint32_t compatible_class_id;
    bool has_flags;
    uint32_t flags;
} nmo_manager_entry_create_options_t;

typedef struct nmo_manager_entry_options {
    nmo_manager_entry_policy_t policy;
    nmo_manager_entry_schema_t schema;
    nmo_guid_t manager_guid;
    const char *key;
    nmo_manager_entry_create_options_t create;
} nmo_manager_entry_options_t;

typedef struct nmo_parameter_write_options {
    bool resize;
    nmo_manager_entry_options_t manager_entry;
} nmo_parameter_write_options_t;

static inline nmo_manager_entry_options_t nmo_manager_entry_options_default(void)
{
    nmo_manager_entry_options_t options = {0};
    options.policy = NMO_MANAGER_ENTRY_POLICY_REQUIRE_EXISTING;
    options.schema = NMO_MANAGER_ENTRY_SCHEMA_AUTO;
    return options;
}

NMO_API nmo_status_t nmo_object_edit_set_fields(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    const nmo_object_field_edit_t *fields,
    size_t field_count,
    nmo_object_field_edit_result_t *out_result);

NMO_API nmo_status_t nmo_object_edit_create(
    nmo_document_edit_t *edit,
    const nmo_object_create_desc_t *desc,
    nmo_object_id_t *out_object_id);

/**
 * Copy `count` objects. out_ids[i] receives the copy of ids[i], or 0 for a
 * missing object (NMO_RUNTIME_REQUEST_STRICT makes a missing object an error).
 * A copy's references among the copied objects point at the copies. Rolling the
 * edit back removes the copies.
 */
NMO_API nmo_status_t nmo_object_edit_copy(
    nmo_document_edit_t *edit,
    const nmo_object_id_t *ids,
    size_t count,
    uint32_t flags,
    nmo_object_id_t *out_ids);

/**
 * Destroy `count` objects, and with NMO_RUNTIME_REQUEST_CASCADE what depends on
 * them, when the edit commits: destruction detaches references in other objects,
 * so it is not undone but deferred, and a rollback leaves the objects in place.
 * `out_count` (may be NULL) receives how many objects the commit destroys as the
 * document stands now.
 */
NMO_API nmo_status_t nmo_object_edit_destroy(
    nmo_document_edit_t *edit,
    const nmo_object_id_t *ids,
    size_t count,
    uint32_t flags,
    size_t *out_count);

/**
 * Preview which objects destroying `ids` (`count` entries) with `flags`
 * (such as NMO_RUNTIME_REQUEST_CASCADE) would remove from `document`, without
 * mutating the document. The returned ID array is allocated in `arena`.
 */
NMO_API nmo_status_t nmo_object_edit_preview_destroy(
    nmo_document_t *document,
    const nmo_object_id_t *ids,
    size_t count,
    uint32_t flags,
    nmo_arena_t *arena,
    nmo_object_id_t **out_ids,
    size_t *out_count);

/**
 * Replace `count` objects when the edit commits: every reference to from_ids[i]
 * in the document's other objects points at to_ids[i] instead, and the from
 * objects are destroyed as nmo_object_edit_destroy() destroys them. Each to
 * object must derive from its from object's class, and no object may be both
 * replaced and a replacement. Like destruction, the redirect is deferred, and a
 * rollback leaves every reference in place. The commit fails with
 * NMO_ERR_VALIDATION_FAILED when an object holds a from object where its class
 * is not expected, since such a reference keeps the index it was read with.
 */
NMO_API nmo_status_t nmo_object_edit_redirect(
    nmo_document_edit_t *edit,
    const nmo_object_id_t *from_ids,
    const nmo_object_id_t *to_ids,
    size_t count);

NMO_API nmo_status_t nmo_object_edit_rename(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    const char *new_name);

NMO_API nmo_status_t nmo_object_edit_bind_script(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    nmo_object_id_t behavior_id);

/* Take script `behavior_id` off the scripts of object `object_id` (the
 * behavior itself stays; NMO_ERR_NOT_FOUND when it is not one of them). */
NMO_API nmo_status_t nmo_object_edit_unbind_script(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    nmo_object_id_t behavior_id);

/* Put script `behavior_id` just before script `before_id` among the scripts
 * of object `object_id`. */
NMO_API nmo_status_t nmo_object_edit_move_script(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    nmo_object_id_t behavior_id,
    nmo_object_id_t before_id);

/* The object whose scripts list `behavior_id`, or NMO_ERR_NOT_FOUND. */
NMO_API nmo_status_t nmo_object_edit_find_script_owner(
    nmo_document_edit_t *edit,
    nmo_object_id_t behavior_id,
    nmo_object_id_t *out_object_id);

/* Append a behavioral object to a CKGroup. Adding a member twice is a no-op. */
NMO_API nmo_status_t nmo_object_edit_add_group_member(
    nmo_document_edit_t *edit,
    nmo_object_id_t group_id,
    nmo_object_id_t member_id);

/* Take an object out of a CKGroup; NMO_ERR_NOT_FOUND when it is not a member. */
NMO_API nmo_status_t nmo_object_edit_remove_group_member(
    nmo_document_edit_t *edit,
    nmo_object_id_t group_id,
    nmo_object_id_t member_id);

NMO_API nmo_status_t nmo_object_edit_set_parameter_value(
    nmo_document_edit_t *edit,
    nmo_object_id_t parameter_id,
    const char *value_str);

NMO_API nmo_status_t nmo_object_edit_set_parameter_value_ex(
    nmo_document_edit_t *edit,
    nmo_object_id_t parameter_id,
    const char *value_str,
    const nmo_parameter_write_options_t *options);

NMO_API nmo_status_t nmo_object_edit_set_parameter_bytes(
    nmo_document_edit_t *edit,
    nmo_object_id_t parameter_id,
    const uint8_t *bytes,
    size_t byte_count);

NMO_API nmo_status_t nmo_object_edit_set_parameter_bytes_ex(
    nmo_document_edit_t *edit,
    nmo_object_id_t parameter_id,
    const uint8_t *bytes,
    size_t byte_count,
    const nmo_parameter_write_options_t *options);

NMO_API nmo_status_t nmo_object_edit_set_dataarray_cell(
    nmo_document_edit_t *edit,
    nmo_object_id_t dataarray_id,
    uint32_t row,
    uint32_t col,
    const char *value_str);

/* Creates a CKParameter of type_guid holding its type's zero value (an
 * object reference parameter holds no object). */
NMO_API nmo_status_t nmo_object_edit_create_parameter(
    nmo_document_edit_t *edit,
    const char *name,
    nmo_guid_t type_guid,
    nmo_object_id_t *out_parameter_id);

/* Appends a column (column_type a CK_ARRAYTYPE; parameter_type_guid the
 * parameter type of a CKARRAYTYPE_PARAMETER column) to every row. */
NMO_API nmo_status_t nmo_object_edit_add_dataarray_column(
    nmo_document_edit_t *edit,
    nmo_object_id_t dataarray_id,
    const char *name,
    uint32_t column_type,
    nmo_guid_t parameter_type_guid);

/* Appends a row of zeroed cells; out_row (may be NULL) is its index. */
NMO_API nmo_status_t nmo_object_edit_add_dataarray_row(
    nmo_document_edit_t *edit,
    nmo_object_id_t dataarray_id,
    uint32_t *out_row);

NMO_API nmo_status_t nmo_object_edit_ensure_message_manager_entry(
    nmo_document_edit_t *edit,
    const char *name,
    uint32_t *out_value);

NMO_API nmo_status_t nmo_object_edit_ensure_attribute_manager_entry(
    nmo_document_edit_t *edit,
    const char *name,
    const nmo_manager_entry_create_options_t *create_options,
    uint32_t *out_value);

NMO_API nmo_status_t nmo_object_edit_import_json(
    nmo_document_t *document,
    const char *json_data,
    size_t json_size,
    uint32_t flags,
    nmo_import_result_t *result);

#ifdef __cplusplus
}
#endif

#endif /* NMO_OBJECT_EDIT_H */

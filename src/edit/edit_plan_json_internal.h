/**
 * @file edit_plan_json_internal.h
 * @brief Internal declarations shared across edit plan JSON translation units.
 */

#ifndef NMO_EDIT_PLAN_JSON_INTERNAL_H
#define NMO_EDIT_PLAN_JSON_INTERNAL_H

#include "edit/nmo_edit_plan_json.h"

#include "yyjson.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum edit_op_json_field_type {
    EDIT_OP_JSON_ID,            /**< Required non-zero uint32 */
    EDIT_OP_JSON_U32,           /**< Required uint32, zero allowed */
    EDIT_OP_JSON_OPT_U32,       /**< Optional uint32, defaults to zero */
    EDIT_OP_JSON_OPT_BOOL,      /**< Optional bool, defaults to false */
    EDIT_OP_JSON_STRING,        /**< Required non-empty string */
    EDIT_OP_JSON_OPT_STRING,    /**< Optional non-empty string, NULL when absent */
    EDIT_OP_JSON_GUID,          /**< Required non-null GUID string */
    EDIT_OP_JSON_ENUM,          /**< Required enum name */
    EDIT_OP_JSON_OPT_ENUM,      /**< Optional enum name, zero when absent */
    EDIT_OP_JSON_REF,           /**< A non-zero id, or an earlier operation and handle */
    EDIT_OP_JSON_OPT_REF,       /**< Like REF, but may be absent; the id may be zero */
    EDIT_OP_JSON_HEX,           /**< Required hex string, stored as bytes and a count */
    EDIT_OP_JSON_ID_ARRAY,      /**< Required non-empty array of non-zero ids and count */
    EDIT_OP_JSON_FOLD_MAPS,     /**< Optional array of fold maps and a count */
    EDIT_OP_JSON_MANAGER_ENTRY, /**< Optional manager entry options object */
    EDIT_OP_JSON_OPT_GUID,      /**< Optional GUID string, null when absent */
} edit_op_json_field_type_t;

typedef struct edit_op_json_enum_name {
    const char *name;
    int value;
} edit_op_json_enum_name_t;

typedef struct edit_op_json_field {
    const char *key;
    edit_op_json_field_type_t type;
    size_t offset;
    const edit_op_json_enum_name_t *names;
    const char *operation_key;
    const char *handle_key;
    size_t aux_offset;
    int map_kind;
    size_t presence_offset;
    uint32_t presence_mask;
} edit_op_json_field_t;

typedef nmo_status_t (*edit_op_json_build_fn)(nmo_edit_plan_t *plan,
                                              const nmo_edit_op_t *op);

typedef struct edit_op_json_codec {
    nmo_edit_op_kind_t kind;
    const edit_op_json_field_t *fields;
    size_t field_count;
    edit_op_json_build_fn build;
} edit_op_json_codec_t;

const edit_op_json_codec_t *edit_op_json_codec_find(nmo_edit_op_kind_t kind);

void edit_op_json_add_str_safe(yyjson_mut_doc *doc,
                               yyjson_mut_val *obj,
                               const char *key,
                               const char *value);
void edit_op_json_add_guid(yyjson_mut_doc *doc,
                           yyjson_mut_val *obj,
                           const char *key,
                           nmo_guid_t guid);
void edit_op_json_add_optional_id(yyjson_mut_doc *doc,
                                  yyjson_mut_val *obj,
                                  const char *key,
                                  nmo_object_id_t id);
void edit_op_json_add_manager_entry(yyjson_mut_doc *doc,
                                    yyjson_mut_val *obj,
                                    const nmo_manager_entry_options_t *options);
yyjson_mut_val *edit_op_json_fold_maps_to_json(
    yyjson_mut_doc *doc,
    const nmo_behavior_fold_map_t *maps,
    size_t count);
yyjson_mut_val *edit_op_json_probe_analysis_to_json(
    yyjson_mut_doc *doc,
    const nmo_probe_selector_result_t *analysis);

nmo_status_t edit_op_json_reject_unknown_fields(yyjson_val *obj,
                                                const char *where,
                                                const char *const *allowed,
                                                size_t allowed_count);
bool edit_op_json_read_required_u32(yyjson_val *obj,
                                    const char *key,
                                    uint32_t *out_value,
                                    bool allow_zero);
bool edit_op_json_read_optional_u32(yyjson_val *obj,
                                    const char *key,
                                    uint32_t *out_value);
bool edit_op_json_read_optional_bool(yyjson_val *obj,
                                     const char *key,
                                     bool default_value,
                                     bool *out_value);
bool edit_op_json_read_required_string(yyjson_val *obj,
                                       const char *key,
                                       const char **out_value);
bool edit_op_json_parse_manager_entry(
    yyjson_val *entry_val,
    nmo_manager_entry_options_t *out_options);
nmo_status_t edit_op_json_parse_fold_maps(
    yyjson_val *arr,
    nmo_behavior_fold_map_kind_t kind,
    nmo_behavior_fold_map_t **out_maps,
    size_t *out_count);
nmo_status_t edit_op_json_parse_probe_analysis(
    yyjson_val *obj,
    nmo_probe_selector_result_t *out_analysis);

#endif /* NMO_EDIT_PLAN_JSON_INTERNAL_H */

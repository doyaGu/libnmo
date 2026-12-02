#include "semantic_validator_internal.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static bool semantic_message_manager_has_name(nmo_document_t *document,
                                              const char *message_name)
{
    if (document == NULL || message_name == NULL ||
        message_name[0] == '\0') {
        return false;
    }
    const nmo_file_state_t *file_state =
        document != NULL ? nmo_document_get_file_state(document) : NULL;
    if (document == NULL || file_state == NULL ||
        file_state->manager_data == NULL) {
        return false;
    }

    for (uint32_t i = 0; i < file_state->manager_data_count; ++i) {
        const nmo_manager_data_t *manager = &file_state->manager_data[i];
        if (!nmo_guid_equals(manager->guid, NMO_MANAGER_GUID_MESSAGE) ||
            manager->chunk == NULL) {
            continue;
        }

        nmo_chunk_t *chunk =
            nmo_chunk_clone(manager->chunk, nmo_document_internal_arena(document));
        size_t section_dwords = 0u;
        if (chunk == NULL ||
            nmo_chunk_start_read(chunk) != NMO_OK ||
            nmo_chunk_seek_identifier_with_size(
                chunk, 0x53u, &section_dwords) != NMO_OK) {
            continue;
        }
        const size_t section_end =
            nmo_chunk_get_position(chunk) + section_dwords;

        int32_t count = 0;
        if (nmo_chunk_read_int(chunk, &count) != NMO_OK ||
            nmo_chunk_get_position(chunk) > section_end ||
            count < 0 || count > 10000 ||
            (size_t)count > section_end - nmo_chunk_get_position(chunk)) {
            continue;
        }
        for (int32_t index = 0; index < count; ++index) {
            char *name = NULL;
            if (nmo_chunk_read_string_checked(chunk, &name, NULL) != NMO_OK) {
                break;
            }
            if (nmo_chunk_get_position(chunk) > section_end) {
                break;
            }
            if (name != NULL && strcmp(name, message_name) == 0) {
                return true;
            }
        }
    }

    return false;
}

static bool semantic_attribute_manager_has_name(nmo_document_t *document,
                                                const char *attribute_name)
{
    if (document == NULL || attribute_name == NULL ||
        attribute_name[0] == '\0') {
        return false;
    }
    const nmo_file_state_t *file_state =
        document != NULL ? nmo_document_get_file_state(document) : NULL;
    if (document == NULL || file_state == NULL ||
        file_state->manager_data == NULL) {
        return false;
    }

    for (uint32_t i = 0; i < file_state->manager_data_count; ++i) {
        const nmo_manager_data_t *manager = &file_state->manager_data[i];
        if (!nmo_guid_equals(manager->guid, NMO_MANAGER_GUID_ATTRIBUTE) ||
            manager->chunk == NULL) {
            continue;
        }

        nmo_chunk_t *chunk =
            nmo_chunk_clone(manager->chunk, nmo_document_internal_arena(document));
        size_t section_dwords = 0u;
        if (chunk == NULL ||
            nmo_chunk_start_read(chunk) != NMO_OK ||
            nmo_chunk_seek_identifier_with_size(
                chunk, 0x52u, &section_dwords) != NMO_OK) {
            continue;
        }
        const size_t section_end =
            nmo_chunk_get_position(chunk) + section_dwords;

        int32_t category_count = 0;
        int32_t attribute_count = 0;
        if (nmo_chunk_read_int(chunk, &category_count) != NMO_OK ||
            nmo_chunk_read_int(chunk, &attribute_count) != NMO_OK ||
            nmo_chunk_get_position(chunk) > section_end ||
            category_count < 0 || category_count > 10000 ||
            attribute_count < 0 || attribute_count > 100000) {
            continue;
        }
        const size_t minimum_entry_dwords =
            (size_t)category_count + (size_t)attribute_count;
        if (minimum_entry_dwords >
            section_end - nmo_chunk_get_position(chunk)) {
            continue;
        }
        bool malformed = false;
        for (int32_t category = 0; category < category_count; ++category) {
            int32_t present = 0;
            if (nmo_chunk_read_int(chunk, &present) != NMO_OK) {
                malformed = true;
                break;
            }
            if (present != 0) {
                char *name = NULL;
                uint32_t flags = 0u;
                if (nmo_chunk_read_string_checked(chunk, &name, NULL) != NMO_OK ||
                    nmo_chunk_read_dword(chunk, &flags) != NMO_OK) {
                    malformed = true;
                    break;
                }
            }
            if (nmo_chunk_get_position(chunk) > section_end) {
                malformed = true;
                break;
            }
        }
        if (malformed) {
            continue;
        }
        for (int32_t attribute = 0; attribute < attribute_count; ++attribute) {
            int32_t present = 0;
            if (nmo_chunk_read_int(chunk, &present) != NMO_OK) {
                break;
            }
            if (nmo_chunk_get_position(chunk) > section_end) {
                break;
            }
            if (present == 0) {
                continue;
            }
            char *name = NULL;
            nmo_guid_t type_guid = NMO_GUID_NULL;
            int32_t category_index = 0;
            int32_t compatible_class_id = 0;
            uint32_t flags = 0u;
            if (nmo_chunk_read_string_checked(chunk, &name, NULL) != NMO_OK ||
                nmo_chunk_read_guid(chunk, &type_guid) != NMO_OK ||
                nmo_chunk_read_int(chunk, &category_index) != NMO_OK ||
                nmo_chunk_read_int(chunk, &compatible_class_id) != NMO_OK ||
                nmo_chunk_read_dword(chunk, &flags) != NMO_OK) {
                break;
            }
            if (nmo_chunk_get_position(chunk) > section_end) {
                break;
            }
            if (name != NULL && strcmp(name, attribute_name) == 0) {
                return true;
            }
        }
    }

    return false;
}

semantic_manager_target_t semantic_manager_target_for_parameter(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_object_id_t parameter_id)
{
    semantic_manager_target_t target = {0};
    nmo_object_t *object = repo != NULL
        ? nmo_object_repository_find_by_id(repo, parameter_id)
        : NULL;
    const nmo_parameter_state_t *state =
        (const nmo_parameter_state_t *)semantic_get_object_state(
            registry, object, NMO_CID_PARAMETER, CKPGUID_PARAMETER);
    if (state == NULL || !state->has_state) {
        return target;
    }
    target.has_parameter_state = true;
    target.type_guid = state->type_guid;
    target.manager_guid = state->manager_guid;
    target.is_manager_parameter = state->mode == CKPARAM_MODE_MANAGER;
    return target;
}

semantic_manager_target_t semantic_manager_target_for_type(
    const nmo_type_descriptor_t *type)
{
    semantic_manager_target_t target = {0};
    if (type == NULL) {
        return target;
    }
    target.has_parameter_state = true;
    target.type_guid = type->guid;
    target.is_manager_parameter =
        nmo_guid_equals(type->guid, CKPGUID_MESSAGE) ||
        nmo_guid_equals(type->guid, CKPGUID_ATTRIBUTE);
    if (nmo_guid_equals(type->guid, CKPGUID_MESSAGE)) {
        target.manager_guid = NMO_MANAGER_GUID_MESSAGE;
    } else if (nmo_guid_equals(type->guid, CKPGUID_ATTRIBUTE)) {
        target.manager_guid = NMO_MANAGER_GUID_ATTRIBUTE;
    }
    return target;
}

static nmo_manager_entry_schema_t semantic_resolve_manager_entry_schema(
    nmo_manager_entry_options_t manager_entry,
    semantic_manager_target_t target)
{
    if (manager_entry.schema != NMO_MANAGER_ENTRY_SCHEMA_AUTO) {
        return manager_entry.schema;
    }
    if (nmo_guid_equals(manager_entry.manager_guid, NMO_MANAGER_GUID_MESSAGE) ||
        nmo_guid_equals(target.manager_guid, NMO_MANAGER_GUID_MESSAGE) ||
        nmo_guid_equals(target.type_guid, CKPGUID_MESSAGE)) {
        return NMO_MANAGER_ENTRY_SCHEMA_MESSAGE;
    }
    if (nmo_guid_equals(manager_entry.manager_guid, NMO_MANAGER_GUID_ATTRIBUTE) ||
        nmo_guid_equals(target.manager_guid, NMO_MANAGER_GUID_ATTRIBUTE) ||
        nmo_guid_equals(target.type_guid, CKPGUID_ATTRIBUTE)) {
        return NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE;
    }
    return NMO_MANAGER_ENTRY_SCHEMA_AUTO;
}

static nmo_status_t semantic_add_manager_guid_mismatch_risk(
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id,
    const char *message)
{
    return semantic_add_risk(
        risks,
        risk_count,
        NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
        "manager_type_mismatch",
        message,
        object_id);
}

nmo_status_t semantic_add_manager_default_risks(
    nmo_document_t *document,
    nmo_context_t *ctx,
    const nmo_edit_plan_t *plan,
    size_t op_index,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t parent_behavior_id,
    nmo_guid_t bb_guid,
    nmo_manager_entry_options_t manager_entry)
{
    nmo_manager_entry_schema_t schema =
        semantic_resolve_manager_entry_schema(
            manager_entry,
            (semantic_manager_target_t){
                .has_parameter_state = true,
                .is_manager_parameter = true,
                .type_guid = CKPGUID_MESSAGE,
                .manager_guid = NMO_MANAGER_GUID_MESSAGE,
            });
    if (schema == NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE) {
        return semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "manager_type_mismatch",
            "Manager entry schema does not match CKMessageManager default values",
            parent_behavior_id);
    }
    if (!nmo_guid_is_null(manager_entry.manager_guid) &&
        !nmo_guid_equals(manager_entry.manager_guid, NMO_MANAGER_GUID_MESSAGE) &&
        manager_entry.policy == NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING) {
        return semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "unknown_manager_create_forbidden",
            "Creating entries for an unknown manager GUID is not supported",
            parent_behavior_id);
    }
    if (!nmo_guid_is_null(manager_entry.manager_guid) &&
        !nmo_guid_equals(manager_entry.manager_guid, NMO_MANAGER_GUID_MESSAGE)) {
        return semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "manager_type_mismatch",
            "Manager entry GUID does not match CKMessageManager",
            parent_behavior_id);
    }
    if (manager_entry.policy == NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING) {
        return NMO_OK;
    }

    const nmo_behavior_proto_t *proto =
        ctx != NULL
            ? nmo_behavior_registry_find(
                  nmo_context_get_bb_registry(ctx), bb_guid)
            : NULL;
    if (proto == NULL || proto->input_params == NULL) {
        return NMO_OK;
    }

    for (uint32_t i = 0; i < proto->input_param_count; ++i) {
        const nmo_behavior_param_desc_t *param = &proto->input_params[i];
        if (param->default_value == NULL || param->default_value[0] == '\0' ||
            !nmo_guid_equals(param->type_guid, CKPGUID_MESSAGE)) {
            continue;
        }
        /* a default a later step replaces is never looked up */
        if (edit_plan_gives_node_input(plan, op_index, proto, i)) {
            continue;
        }
        if (!semantic_message_manager_has_name(
                document, param->default_value)) {
            NMO_RETURN_IF_ERROR(semantic_add_risk(
                risks,
                risk_count,
                NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
                "message_entry_missing",
                "Building-block default references a missing message manager entry: "
                "give the input a message, or let the default be made (manager_entry "
                "policy create_missing)",
                parent_behavior_id));
            return semantic_add_risk(
                risks,
                risk_count,
                NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
                "missing_manager_entry",
                "Building-block default references a missing manager entry",
                parent_behavior_id);
        }
    }

    return NMO_OK;
}

static bool semantic_manager_entry_attribute_create_valid(
    const nmo_manager_entry_create_options_t *create)
{
    return create != NULL &&
           create->enabled &&
           !nmo_guid_is_null(create->attribute_type_guid) &&
           create->category != NULL &&
           create->category[0] != '\0' &&
           create->has_compatible_class_id &&
           create->has_flags;
}

nmo_status_t semantic_add_manager_value_risk(
    nmo_document_t *document,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id,
    const char *value,
    nmo_manager_entry_options_t manager_entry,
    semantic_manager_target_t target)
{
    nmo_manager_entry_schema_t schema =
        semantic_resolve_manager_entry_schema(manager_entry, target);
    if (!nmo_guid_is_null(manager_entry.manager_guid) &&
        !nmo_guid_equals(manager_entry.manager_guid, NMO_MANAGER_GUID_MESSAGE) &&
        !nmo_guid_equals(manager_entry.manager_guid, NMO_MANAGER_GUID_ATTRIBUTE) &&
        manager_entry.policy == NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING) {
        return semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "unknown_manager_create_forbidden",
            "Creating entries for an unknown manager GUID is not supported",
            object_id);
    }

    if (schema == NMO_MANAGER_ENTRY_SCHEMA_MESSAGE) {
        if ((!nmo_guid_is_null(manager_entry.manager_guid) &&
             !nmo_guid_equals(manager_entry.manager_guid,
                              NMO_MANAGER_GUID_MESSAGE)) ||
            (target.has_parameter_state &&
             target.is_manager_parameter &&
             !nmo_guid_equals(target.manager_guid, NMO_MANAGER_GUID_MESSAGE))) {
            return semantic_add_manager_guid_mismatch_risk(
                risks,
                risk_count,
                object_id,
                "Manager entry schema or GUID does not match CKMessageManager");
        }
    } else if (schema == NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE) {
        if ((!nmo_guid_is_null(manager_entry.manager_guid) &&
             !nmo_guid_equals(manager_entry.manager_guid,
                              NMO_MANAGER_GUID_ATTRIBUTE)) ||
            (target.has_parameter_state &&
             target.is_manager_parameter &&
             !nmo_guid_equals(target.manager_guid,
                              NMO_MANAGER_GUID_ATTRIBUTE))) {
            return semantic_add_manager_guid_mismatch_risk(
                risks,
                risk_count,
                object_id,
                "Manager entry schema or GUID does not match CKAttributeManager");
        }
        if (manager_entry.policy == NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING) {
            if (!semantic_manager_entry_attribute_create_valid(
                    &manager_entry.create)) {
                return semantic_add_risk(
                    risks,
                    risk_count,
                    NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
                    "invalid_manager_entry_schema",
                    "Attribute manager create requires type GUID, category, compatible class, and flags",
                    object_id);
            }
            return NMO_OK;
        }

        const char *entry_value =
            manager_entry.key != NULL && manager_entry.key[0] != '\0'
                ? manager_entry.key
                : value;
        if (entry_value == NULL ||
            entry_value[0] == '\0' ||
            strchr(entry_value, ':') != NULL ||
            strchr(entry_value, '=') != NULL) {
            return NMO_OK;
        }
        if (semantic_attribute_manager_has_name(document, entry_value)) {
            return NMO_OK;
        }
        return semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "missing_manager_entry",
            "Parameter value references a missing manager entry",
            object_id);
    } else if (!nmo_guid_is_null(manager_entry.manager_guid) &&
               manager_entry.policy == NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING) {
        return semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "unknown_manager_create_forbidden",
            "Creating entries for an unknown manager GUID is not supported",
            object_id);
    }

    const char *entry_value =
        manager_entry.key != NULL && manager_entry.key[0] != '\0'
            ? manager_entry.key
            : value;
    if (manager_entry.policy == NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING ||
        entry_value == NULL ||
        entry_value[0] == '\0' ||
        strchr(entry_value, ':') != NULL ||
        strchr(entry_value, '=') != NULL ||
        !(target.has_parameter_state &&
          nmo_guid_equals(target.type_guid, CKPGUID_MESSAGE))) {
        return NMO_OK;
    }

    const char *begin = entry_value;
    while (*begin != '\0' && isspace((unsigned char)*begin)) {
        ++begin;
    }
    const char *end = begin + strlen(begin);
    while (end > begin && isspace((unsigned char)end[-1])) {
        --end;
    }
    if (begin == end) {
        return NMO_OK;
    }

    char local_name[256];
    char *name = local_name;
    size_t name_len = (size_t)(end - begin);
    if (name_len >= sizeof(local_name)) {
        name = (char *)malloc(name_len + 1u);
        if (name == NULL) {
            return NMO_ERR_NOMEM;
        }
    }
    memcpy(name, begin, name_len);
    name[name_len] = '\0';
    bool exists = semantic_message_manager_has_name(document, name);
    if (name != local_name) {
        free(name);
    }
    if (exists) {
        return NMO_OK;
    }

    return semantic_add_risk(
        risks,
        risk_count,
        NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
        "missing_manager_entry",
        "Parameter value references a missing manager entry",
        object_id);
}

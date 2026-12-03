/**
 * @file script_edit_parameter.c
 * @brief Script edit primitives for parameters, defaults, and parameter values.
 */

#include "script_edit_internal.h"
#include "behavior/nmo_behavior_view.h"

#include "edit/nmo_behavior_edit.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "object/builtin/nmo_attributemanager_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_manager_guids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_view.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Prototype defaults use CKPercentageStringFunc's percent units; the public
 * value editor also accepts bare fractions, so keep this conversion here. */
static nmo_status_t script_edit_set_default_value(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t id,
    nmo_guid_t type,
    const char *text)
{
    if (nmo_guid_equals(type, CKPGUID_FLOAT)) {
        /* CKFloatStringFunc reads a numeric prefix: native prototypes include "1.0f". */
        float value = 0;
        if (sscanf(text, "%f", &value) != 1) {
            return NMO_ERR_INVALID_FORMAT;
        }
        return nmo_object_edit_set_parameter_bytes_ex(
            tx->edit, id, (const uint8_t *)&value, sizeof(value), NULL);
    }
    if (nmo_guid_equals(type, CKPGUID_QUATERNION)) {
        /* CKQuaternionStringFunc fills parsed components over constructor identity. */
        nmo_quaternion_t value = {0, 0, 0, 1};
        (void)sscanf(text, "%f,%f,%f,%f",
                     &value.x, &value.y, &value.z, &value.w);
        return nmo_object_edit_set_parameter_bytes_ex(
            tx->edit, id, (const uint8_t *)&value, sizeof(value), NULL);
    }
    if (nmo_guid_equals(type, CKPGUID_KEY)) {
        /* CKKeyStringFunc asks the input manager for the key of that name: 0 for a
         * name it does not know ("Up Arrow", "PREVIOUS"), which blocks read as their
         * default key. */
        uint32_t value = nmo_behavior_keyboard_key_from_name(text);
        return nmo_object_edit_set_parameter_bytes_ex(
            tx->edit, id, (const uint8_t *)&value, sizeof(value), NULL);
    }
    if (nmo_guid_equals(type, CKPGUID_PERCENTAGE)) {
        float value = 0;
        if (sscanf(text, "%f", &value) != 1) {
            return NMO_ERR_INVALID_FORMAT;
        }
        value *= .01f;
        return nmo_object_edit_set_parameter_bytes_ex(
            tx->edit, id, (const uint8_t *)&value, sizeof(value), NULL);
    }
    return nmo_object_edit_set_parameter_value_ex(tx->edit, id, text, NULL);
}

static bool script_edit_is_symbolic_manager_default_type(nmo_guid_t type_guid)
{
    return nmo_guid_equals(type_guid, CKPGUID_MESSAGE) ||
           nmo_guid_equals(type_guid, CKPGUID_ATTRIBUTE);
}

/*
 * A prototype default of an enum or flags type that is none of its names:
 * CK2 reads an enum's as an integer (CKEnumStringFunc falls back to
 * CKIntStringFunc), which leaves 0 for text like the system font names of a
 * Font Name enum, filled only at run time, and CKFlagsStringFunc skips the
 * names it does not know. An object's names no object of its class
 * ("NULL" in prototypes): CKObjectStringFunc then stores no object. A
 * structure's ("0;TRUE;0;FALSE;TRUE") goes to sub-parameters CK2 makes with
 * the parameter, which the editor does not make: blocks reading none use
 * their own defaults. A Registered Parameter's that names no type (CK's enum
 * of the registered types) holds the null GUID: no type. The parameter keeps
 * its zeroed value.
 */
static bool script_edit_named_default_reads_as_zero(
    nmo_script_edit_tx_t *tx,
    nmo_guid_t type_guid)
{
    if (nmo_guid_equals(type_guid, CKPGUID_PARAMETERTYPE)) {
        return true;
    }
    const nmo_type_registry_t *registry = nmo_context_get_type_registry(tx->ctx);
    const nmo_type_descriptor_t *type =
        registry != NULL ? nmo_type_registry_find_by_guid(registry, type_guid) : NULL;
    return type != NULL &&
           (type->category & (NMO_TYPE_CATEGORY_ENUM | NMO_TYPE_CATEGORY_FLAGS |
                              NMO_TYPE_CATEGORY_OBJECT_REF | NMO_TYPE_CATEGORY_STRUCT)) != 0u;
}

static nmo_status_t script_edit_find_message_manager_value(
    nmo_script_edit_tx_t *tx,
    const char *name,
    uint32_t *out_value)
{
    if (!tx || !tx->document || !name || !out_value) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_arena_t *scratch = nmo_arena_create(NULL, 4096u);
    if (!scratch) {
        return NMO_ERR_NOMEM;
    }
    const char **names = NULL;
    uint32_t count = 0u;
    nmo_status_t status = nmo_document_message_names(
        tx->document, scratch, &names, &count);
    if (status == NMO_OK) {
        status = NMO_ERR_NOT_FOUND;
        for (uint32_t index = 0u; index < count; ++index) {
            if (names[index] && strcmp(names[index], name) == 0) {
                *out_value = index;
                status = NMO_OK;
                break;
            }
        }
    }
    nmo_arena_destroy(scratch);
    return status;
}

static nmo_status_t script_edit_find_attribute_manager_value(
    nmo_script_edit_tx_t *tx,
    const char *name,
    uint32_t *out_value)
{
    if (!tx || !tx->document || !name || !out_value) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_arena_t *scratch = nmo_arena_create(NULL, 4096u);
    if (!scratch) {
        return NMO_ERR_NOMEM;
    }
    nmo_attributemanager_state_t state = {0};
    nmo_status_t status = nmo_document_attribute_types(
        tx->document, scratch, &state);
    if (status == NMO_OK) {
        status = NMO_ERR_NOT_FOUND;
        for (uint32_t index = 0u; index < state.attribute_count; ++index) {
            const nmo_attribute_descriptor_t *attr = &state.attributes[index];
            if (attr->present && attr->name && strcmp(attr->name, name) == 0) {
                *out_value = index;
                status = NMO_OK;
                break;
            }
        }
    }
    nmo_arena_destroy(scratch);
    return status;
}

static nmo_status_t script_edit_resolve_symbolic_manager_default(
    nmo_script_edit_tx_t *tx,
    nmo_guid_t type_guid,
    const char *default_value,
    nmo_guid_t *out_manager_guid,
    uint32_t *out_manager_value)
{
    if (!default_value || default_value[0] == '\0' ||
        !out_manager_guid || !out_manager_value) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (nmo_guid_equals(type_guid, CKPGUID_MESSAGE)) {
        *out_manager_guid = NMO_MANAGER_GUID_MESSAGE;
        return script_edit_find_message_manager_value(
            tx, default_value, out_manager_value);
    }
    if (nmo_guid_equals(type_guid, CKPGUID_ATTRIBUTE)) {
        *out_manager_guid = NMO_MANAGER_GUID_ATTRIBUTE;
        return script_edit_find_attribute_manager_value(
            tx, default_value, out_manager_value);
    }

    return NMO_ERR_INVALID_ARGUMENT;
}

static nmo_status_t script_edit_apply_symbolic_manager_default(
    nmo_script_edit_tx_t *tx,
    nmo_object_t *parameter_obj,
    nmo_guid_t type_guid,
    const char *default_value,
    const nmo_manager_entry_options_t *manager_entry)
{
    nmo_parameter_state_t *state = parameter_obj
        ? nmo_parameter_get_mutable_state(parameter_obj)
        : NULL;
    if (!state) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_guid_t manager_guid = NMO_GUID_NULL;
    uint32_t manager_value = 0u;
    nmo_manager_entry_options_t effective =
        manager_entry != NULL ? *manager_entry
                              : nmo_manager_entry_options_default();
    if (effective.schema == NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE ||
        (!nmo_guid_is_null(effective.manager_guid) &&
         !nmo_guid_equals(effective.manager_guid, NMO_MANAGER_GUID_MESSAGE))) {
        return NMO_ERR_NOT_SUPPORTED;
    }
    const char *entry_key =
        effective.key != NULL && effective.key[0] != '\0'
            ? effective.key
            : default_value;
    nmo_status_t rc = script_edit_resolve_symbolic_manager_default(
        tx, type_guid, entry_key, &manager_guid, &manager_value);
    if (rc != NMO_OK) {
        if (effective.policy != NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING ||
            !nmo_guid_equals(type_guid, CKPGUID_MESSAGE)) {
            return rc;
        }
        manager_guid = NMO_MANAGER_GUID_MESSAGE;
        rc = nmo_object_edit_ensure_message_manager_entry(
            tx->edit, entry_key, &manager_value);
        if (rc != NMO_OK) {
            return rc;
        }
        NMO_RETURN_IF_ERROR(script_edit_note_changed_id(
            tx, NMO_OBJECT_ID_INVALID));
    }

    nmo_array_dispose(&state->buffer_data);
    state->mode = CKPARAM_MODE_MANAGER;
    state->manager_guid = manager_guid;
    state->manager_value = manager_value;
    state->has_state = true;
    return NMO_OK;
}

static nmo_status_t script_edit_apply_default_value(
    nmo_script_edit_tx_t *tx,
    nmo_object_repository_t *repo,
    nmo_object_id_t param_id,
    nmo_guid_t type_guid,
    const char *default_value,
    const nmo_manager_entry_options_t *manager_entry)
{
    nmo_status_t rc = script_edit_set_default_value(
        tx, param_id, type_guid, default_value);
    if (rc != NMO_OK && script_edit_named_default_reads_as_zero(tx, type_guid)) {
        return NMO_OK;
    }
    if (rc != NMO_OK) {
        if (!script_edit_is_symbolic_manager_default_type(type_guid)) {
            return rc;
        }
        nmo_object_t *param_obj =
            nmo_object_repository_find_by_id(repo, param_id);
        return script_edit_apply_symbolic_manager_default(
            tx, param_obj, type_guid, default_value, manager_entry);
    }
    return NMO_OK;
}

static size_t script_edit_default_buffer_size(
    const nmo_type_descriptor_t *type_desc,
    nmo_guid_t type_guid)
{
    size_t buffer_size = type_desc->size;
    if (buffer_size == 0u && nmo_guid_equals(type_guid, CKPGUID_STRING)) {
        buffer_size = 1u;
    }
    return buffer_size;
}

static void script_edit_reset_parameter_storage(
    nmo_parameter_state_t *param,
    nmo_parameter_mode_t mode)
{
    param->mode = mode;
    param->object_ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    param->manager_guid = NMO_GUID_NULL;
    param->manager_value = 0;
    param->subchunk = NULL;
}

nmo_status_t script_edit_create_parameter_object(
    nmo_script_edit_tx_t *tx,
    nmo_class_id_t class_id,
    nmo_object_id_t owner_id,
    const char *name,
    nmo_guid_t type_guid,
    const char *default_value,
    const nmo_manager_entry_options_t *manager_entry,
    nmo_object_id_t *out_parameter_id)
{
    nmo_object_repository_t *repo = NULL;
    nmo_object_t *object = NULL;
    nmo_parameter_state_t *parameter = NULL;
    nmo_parameterin_state_t *input_state = NULL;
    const nmo_type_descriptor_t *type_desc = NULL;
    nmo_type_registry_t *registry = NULL;
    nmo_status_t rc = script_edit_create_runtime_object(
        tx, class_id, name, NMO_GUID_NULL, out_parameter_id);
    if (rc != NMO_OK) {
        return rc;
    }

    repo = nmo_document_internal_repository(tx->document);
    object = repo ? nmo_object_repository_find_by_id(repo, *out_parameter_id) : NULL;
    if (!object) {
        return NMO_ERR_INVALID_STATE;
    }

    registry = nmo_context_get_type_registry(tx->ctx);
    if (!registry) {
        return NMO_ERR_INVALID_STATE;
    }
    type_desc = nmo_type_registry_find_by_guid(registry, type_guid);
    if (!type_desc) {
        return NMO_ERR_NOT_FOUND;
    }

    if (class_id == NMO_CID_PARAMETERIN) {
        input_state = (nmo_parameterin_state_t *)nmo_object_get_state(object);
        if (!input_state) {
            return NMO_ERR_INVALID_STATE;
        }
        input_state->type_guid = type_guid;
        nmo_parameterin_set_owner_id(input_state, owner_id);
        nmo_parameterin_set_source_id(input_state, NMO_OBJECT_ID_NONE);
        input_state->is_shared = 0u;
        input_state->is_disabled = 0u;
        if (default_value != NULL) {
            nmo_object_id_t source_id = 0;
            rc = script_edit_create_parameter_object(
                tx, NMO_CID_PARAMETER, owner_id, name, type_guid, NULL,
                manager_entry,
                &source_id);
            if (rc != NMO_OK) {
                return rc;
            }
            if (default_value[0] != '\0') {
                rc = script_edit_apply_default_value(
                    tx, repo, source_id, type_guid, default_value,
                    manager_entry);
                if (rc != NMO_OK) {
                    return rc;
                }
            }
            nmo_parameterin_set_source_id(input_state, source_id);
            input_state->is_shared = 0u;
        }
    } else {
        parameter = nmo_parameter_get_mutable_state(object);
        if (!parameter) {
            return NMO_ERR_INVALID_STATE;
        }

        parameter->type_guid = type_guid;
        parameter->has_state = true;
        script_edit_reset_parameter_storage(parameter, CKPARAM_MODE_BUFFER);
        nmo_array_dispose(&parameter->buffer_data);

        if ((type_desc->category & NMO_TYPE_CATEGORY_OBJECT_REF) != 0u) {
            parameter->mode = CKPARAM_MODE_OBJECT;
        } else if (script_edit_is_symbolic_manager_default_type(type_guid)) {
            /* a message or attribute: an index its manager saves (CK's
               Saver_Manager), zero as CK starts it */
            parameter->mode = CKPARAM_MODE_MANAGER;
            parameter->manager_guid = nmo_guid_equals(type_guid, CKPGUID_MESSAGE)
                ? NMO_MANAGER_GUID_MESSAGE
                : NMO_MANAGER_GUID_ATTRIBUTE;
            parameter->manager_value = 0;
        } else if (nmo_guid_equals(type_guid, CKPGUID_VOIDBUF) ||
                   nmo_guid_equals(type_guid, CKPGUID_NONE)) {
            /* A void buffer has no size of its own: it starts empty. So does
               a None parameter (CK's DeclareLocalParameter(NULL,
               CKPGUID_NONE), a slot the block fills at run time). */
            parameter->mode = CKPARAM_MODE_BUFFER;
        } else {
            size_t buffer_size =
                script_edit_default_buffer_size(type_desc, type_guid);
            parameter->mode = CKPARAM_MODE_BUFFER;
            if (buffer_size != 0u) {
                rc = nmo_array_alloc(&parameter->buffer_data, sizeof(uint8_t),
                                     buffer_size, NULL);
                if (rc != NMO_OK) {
                    return rc;
                }
                memset(parameter->buffer_data.data, 0, buffer_size);
            }
        }
    }

    if (class_id == NMO_CID_PARAMETEROUT) {
        nmo_parameterout_state_t *state =
            (nmo_parameterout_state_t *)nmo_object_get_state(object);
        nmo_parameterout_set_owner_id(state, owner_id);
        state->destination_ids = NULL;
        state->destination_count = 0u;
    } else if (class_id == NMO_CID_PARAMETERLOCAL) {
        nmo_parameterlocal_state_t *state =
            (nmo_parameterlocal_state_t *)nmo_object_get_state(object);
        state->owner = nmo_ref_from_id(owner_id);
        state->is_myself = 0u;
        state->is_setting = 0u;
    }

    if (class_id != NMO_CID_PARAMETERIN &&
        default_value && default_value[0] != '\0') {
        rc = script_edit_apply_default_value(
            tx, repo, *out_parameter_id, type_guid, default_value,
            manager_entry);
        if (rc != NMO_OK) {
            return rc;
        }
    }

    nmo_script_edit_mark(tx, NMO_DOCUMENT_EDIT_OBJECT_STATE);
    return NMO_OK;
}

static bool script_edit_parameter_class_holds_value(nmo_class_id_t class_id)
{
    return class_id == NMO_CID_PARAMETER ||
           class_id == NMO_CID_PARAMETEROUT ||
           class_id == NMO_CID_PARAMETERLOCAL;
}

nmo_parameter_state_t *script_edit_get_value_parameter_state(
    const nmo_type_registry_t *registry,
    nmo_object_t *object)
{
    if (nmo_guid_is_null(nmo_object_get_type_guid(object))) {
        nmo_parameter_state_t *state =
            nmo_parameter_get_mutable_state(object);
        if (state != NULL) {
            return state;
        }
    }
    return (nmo_parameter_state_t *)script_edit_get_object_state(
        registry, object, NMO_CID_PARAMETER, CKPGUID_PARAMETER);
}

static nmo_status_t script_edit_validate_owned_value_parameter(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_id)
{
    const nmo_behavior_index_t *index = NULL;
    const nmo_type_registry_t *registry = NULL;
    nmo_object_t *object = NULL;
    nmo_parameter_state_t *state = NULL;
    nmo_status_t rc = script_edit_require_behavior_index(tx, &index);
    if (rc != NMO_OK) {
        return rc;
    }
    if (!script_edit_resolve_parameter_owner(tx, index, parameter_id, NULL)) {
        return NMO_ERR_NOT_FOUND;
    }

    registry = nmo_document_internal_type_registry(tx->document);
    if (!registry) {
        return NMO_ERR_INVALID_STATE;
    }
    object = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(tx->document), parameter_id);
    if (!object) {
        return NMO_ERR_NOT_FOUND;
    }
    state = script_edit_get_value_parameter_state(registry, object);
    if (!state) {
        return nmo_guid_is_null(nmo_object_get_type_guid(object)) &&
               script_edit_parameter_class_holds_value(
                   nmo_object_get_class_id(object))
            ? NMO_ERR_INVALID_STATE
            : NMO_ERR_INVALID_ARGUMENT;
    }
    return NMO_OK;
}

NMO_API nmo_status_t nmo_script_edit_add_parameter(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t owner_behavior_id,
    nmo_script_edit_parameter_kind_t kind,
    nmo_guid_t type_guid,
    const char *name,
    nmo_object_id_t *out_parameter_id)
{
    nmo_behavior_state_t *behavior = NULL;
    nmo_array_t *array = NULL;
    nmo_class_id_t class_id = 0;
    nmo_object_id_t parameter_id = 0;
    nmo_status_t rc = NMO_OK;

    if (out_parameter_id) {
        *out_parameter_id = 0u;
    }
    if (!tx || !tx->edit || owner_behavior_id == 0u ||
        (nmo_guid_is_null(type_guid) && kind != NMO_SCRIPT_EDIT_PARAM_THIS) || !name) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    behavior = script_edit_find_behavior_state_in_repo(
        nmo_document_internal_type_registry(tx->document),
        nmo_document_internal_repository(tx->document),
        owner_behavior_id,
        NULL);
    if (!behavior) {
        return NMO_ERR_NOT_FOUND;
    }

    switch (kind) {
    case NMO_SCRIPT_EDIT_PARAM_TARGET:
        if (!(behavior->flags & CKBEHAVIOR_TARGETABLE) ||
            nmo_behavior_target_parameter_id(behavior)) {
            return NMO_ERR_VALIDATION_FAILED;
        }
        class_id = NMO_CID_PARAMETERIN;
        break;
    case NMO_SCRIPT_EDIT_PARAM_IN:
    case NMO_SCRIPT_EDIT_PARAM_SHARED:
        class_id = NMO_CID_PARAMETERIN;
        array = &behavior->in_parameters;
        break;
    case NMO_SCRIPT_EDIT_PARAM_OUT:
        class_id = NMO_CID_PARAMETEROUT;
        array = &behavior->out_parameters;
        break;
    case NMO_SCRIPT_EDIT_PARAM_LOCAL:
    case NMO_SCRIPT_EDIT_PARAM_SETTING:
    case NMO_SCRIPT_EDIT_PARAM_THIS:
        class_id = NMO_CID_PARAMETERLOCAL;
        array = &behavior->local_parameters;
        break;
    default:
        return NMO_ERR_INVALID_ARGUMENT;
    }

    rc = nmo_document_edit_snapshot_behavior_state(tx->edit, behavior);
    if (rc != NMO_OK) {
        return rc;
    }

    if (kind == NMO_SCRIPT_EDIT_PARAM_THIS) {
        /* as Virtools Dev saves it: no type, no value, the myself flag; CK
           gives it its owner's class and the owner at load */
        rc = script_edit_create_runtime_object(
            tx, NMO_CID_PARAMETERLOCAL, name, NMO_GUID_NULL, &parameter_id);
        if (rc != NMO_OK) {
            return rc;
        }
        nmo_object_t *object = nmo_object_repository_find_by_id(
            nmo_document_internal_repository(tx->document), parameter_id);
        nmo_parameterlocal_state_t *local = object != NULL
            ? (nmo_parameterlocal_state_t *)nmo_object_get_state(object)
            : NULL;
        if (!local) {
            return NMO_ERR_INVALID_STATE;
        }
        local->base.type_guid = NMO_GUID_NULL;
        local->base.mode = CKPARAM_MODE_NONE;
        local->base.has_state = false;
        local->base.object_ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
        local->owner = nmo_ref_from_id(owner_behavior_id);
        local->is_myself = 1u;
        local->is_setting = 0u;
        goto listed;
    }

    rc = script_edit_create_parameter_object(
        tx, class_id, owner_behavior_id, name, type_guid, NULL, NULL,
        &parameter_id);
    if (rc != NMO_OK) {
        return rc;
    }

    if (kind == NMO_SCRIPT_EDIT_PARAM_SHARED) {
        nmo_parameterin_state_t *state =
            script_edit_find_parameterin_state_in_repo(
                nmo_document_internal_type_registry(tx->document),
                nmo_document_internal_repository(tx->document),
                parameter_id,
                NULL);
        if (!state) {
            return NMO_ERR_INVALID_STATE;
        }
        state->is_shared = 1u;
    }
    if (kind == NMO_SCRIPT_EDIT_PARAM_SETTING) {
        nmo_object_t *object = nmo_object_repository_find_by_id(
            nmo_document_internal_repository(tx->document), parameter_id);
        nmo_parameterlocal_state_t *state = object != NULL
            ? (nmo_parameterlocal_state_t *)nmo_object_get_state(object)
            : NULL;
        if (!state) {
            return NMO_ERR_INVALID_STATE;
        }
        state->is_setting = 1u;
    }

listed:
    if (kind == NMO_SCRIPT_EDIT_PARAM_TARGET) {
        nmo_behavior_set_target_parameter_id(behavior, parameter_id);
    } else {
        rc = nmo_behavior_ref_array_append(array, parameter_id, NULL);
    }
    if (rc != NMO_OK) {
        return rc;
    }
    script_edit_update_behavior_save_flags(behavior);
    (void)nmo_behavior_edit_mark_interface(tx->edit, owner_behavior_id);
    nmo_script_edit_mark(tx, NMO_DOCUMENT_EDIT_OBJECT_STATE |
                               NMO_DOCUMENT_EDIT_REFERENCES |
                               NMO_DOCUMENT_EDIT_BEHAVIOR_GRAPH |
                               NMO_DOCUMENT_EDIT_NAMES);

    if (out_parameter_id) {
        *out_parameter_id = parameter_id;
    }
    return NMO_OK;
}

NMO_API nmo_status_t nmo_script_edit_set_parameter_value(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_id,
    const char *value_str)
{
    if (!tx || !tx->edit || parameter_id == 0u || !value_str) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_status_t rc =
        script_edit_validate_owned_value_parameter(tx, parameter_id);
    if (rc != NMO_OK) {
        return rc;
    }

    rc = nmo_object_edit_set_parameter_value(tx->edit, parameter_id, value_str);
    if (rc != NMO_OK) {
        return rc;
    }
    nmo_script_edit_mark(tx, NMO_DOCUMENT_EDIT_OBJECT_STATE |
                               NMO_DOCUMENT_EDIT_REFERENCES);
    return NMO_OK;
}

NMO_API nmo_status_t nmo_script_edit_set_parameter_bytes(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_id,
    const uint8_t *bytes,
    size_t byte_count)
{
    if (!tx || !tx->edit || parameter_id == 0u ||
        (bytes == NULL && byte_count > 0u)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_status_t rc =
        script_edit_validate_owned_value_parameter(tx, parameter_id);
    if (rc != NMO_OK) {
        return rc;
    }

    rc = nmo_object_edit_set_parameter_bytes(
        tx->edit, parameter_id, bytes, byte_count);
    if (rc != NMO_OK) {
        return rc;
    }
    nmo_script_edit_mark(tx, NMO_DOCUMENT_EDIT_OBJECT_STATE |
                               NMO_DOCUMENT_EDIT_REFERENCES);
    return NMO_OK;
}

/* Undo for every field of a parameter's value but its buffer: a byte write
 * keeps its own undo of the buffer, and restoring the whole struct over it
 * would bring back a buffer pointer a later write has freed. */
static nmo_status_t script_edit_snapshot_parameter_fields(
    nmo_script_edit_tx_t *tx,
    nmo_parameter_state_t *param)
{
    NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(
        tx->edit, &param->type_guid, sizeof(param->type_guid)));
    NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(
        tx->edit, &param->mode, sizeof(param->mode)));
    NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(
        tx->edit, &param->has_state, sizeof(param->has_state)));
    NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(
        tx->edit, &param->object_ref, sizeof(param->object_ref)));
    NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(
        tx->edit, &param->manager_guid, sizeof(param->manager_guid)));
    NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(
        tx->edit, &param->manager_value, sizeof(param->manager_value)));
    return nmo_document_edit_snapshot_bytes(
        tx->edit, &param->subchunk, sizeof(param->subchunk));
}

NMO_API nmo_status_t nmo_script_edit_set_parameter_type(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_id,
    nmo_guid_t type_guid)
{
    if (tx == NULL || tx->edit == NULL || parameter_id == 0u ||
        nmo_guid_is_null(type_guid)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_object_repository_t *repo = nmo_document_internal_repository(tx->document);
    const nmo_type_registry_t *registry =
        nmo_document_internal_type_registry(tx->document);
    nmo_object_t *object = repo != NULL
        ? nmo_object_repository_find_by_id(repo, parameter_id)
        : NULL;
    if (object == NULL || registry == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    const nmo_type_descriptor_t *type =
        nmo_type_registry_find_by_guid(registry, type_guid);
    if (type == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "No parameter type has that GUID");
    }

    /* An input: its type only (its source keeps its own) */
    nmo_parameterin_state_t *input = (nmo_parameterin_state_t *)
        script_edit_get_object_state(
            registry, object, NMO_CID_PARAMETERIN, CKPGUID_PARAMETERIN);
    if (input != NULL) {
        NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(
            tx->edit, input, sizeof(*input)));
        input->type_guid = type_guid;
        nmo_script_edit_mark(
            tx, NMO_DOCUMENT_EDIT_OBJECT_STATE | NMO_DOCUMENT_EDIT_REFERENCES);
        /* its own value (the local of its graph named as it, as add_node and
         * Virtools Dev keep it) takes the type too, when no other input reads it */
        const nmo_object_id_t source_id = nmo_parameterin_source_id(input);
        nmo_object_t *source = source_id != 0u
            ? nmo_object_repository_find_by_id(repo, source_id)
            : NULL;
        const nmo_object_id_t holder_id =
            script_edit_input_value_holder(tx, nmo_parameterin_owner_id(input));
        const nmo_behavior_state_t *holder = holder_id != 0u
            ? script_edit_find_behavior_state_in_repo(
                  registry, repo, holder_id, NULL)
            : NULL;
        const char *input_name = nmo_object_get_name(object);
        const char *source_name =
            source != NULL ? nmo_object_get_name(source) : NULL;
        if (source != NULL && holder != NULL &&
            nmo_behavior_ref_array_find(&holder->local_parameters, source_id, NULL) &&
            input_name != NULL && source_name != NULL &&
            strcmp(input_name, source_name) == 0) {
            size_t count = nmo_object_repository_get_count(repo);
            bool shared = false;
            for (size_t i = 0; i < count && !shared; ++i) {
                nmo_object_t *other = nmo_object_repository_get_by_index(repo, i);
                const nmo_parameterin_state_t *reader =
                    (const nmo_parameterin_state_t *)script_edit_get_object_state(
                        registry, other, NMO_CID_PARAMETERIN, CKPGUID_PARAMETERIN);
                shared = reader != NULL && reader != input &&
                         nmo_parameterin_source_id(reader) == source_id;
            }
            if (!shared) {
                return nmo_script_edit_set_parameter_type(
                    tx, source_id, type_guid);
            }
        }
        return NMO_OK;
    }

    nmo_parameter_state_t *param =
        script_edit_get_value_parameter_state(registry, object);
    if (param == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    const bool to_object = (type->category & NMO_TYPE_CATEGORY_OBJECT_REF) != 0u;
    if (param->mode == CKPARAM_MODE_MANAGER && to_object) {
        NMO_RETURN_ERROR(
            NMO_ERR_NOT_SUPPORTED, NMO_SEVERITY_ERROR,
            "A parameter holding a manager entry cannot take an object type");
    }
    if (to_object != (param->mode == CKPARAM_MODE_OBJECT)) {
        /* between a value and an object reference: the new kind of storage,
           empty (a value is written below); undone with the edit */
        NMO_RETURN_IF_ERROR(script_edit_snapshot_parameter_fields(tx, param));
        param->mode = to_object ? CKPARAM_MODE_OBJECT : CKPARAM_MODE_BUFFER;
        param->object_ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    }
    if (!to_object) {
        /* the new type's zero value, at its size (the write is undone with the edit) */
        /* a type of no fixed size (a buffer, a structure the registry does not
         * size) starts empty, as a new parameter of it does */
        size_t size = script_edit_default_buffer_size(type, type_guid);
        uint8_t *zeros = size > 0u ? calloc(size, 1u) : NULL;
        if (size > 0u && zeros == NULL) {
            return NMO_ERR_NOMEM;
        }
        nmo_parameter_write_options_t options = {
            .resize = true,
            .manager_entry = nmo_manager_entry_options_default()};
        nmo_status_t rc = nmo_object_edit_set_parameter_bytes_ex(
            tx->edit, parameter_id, zeros, size, &options);
        free(zeros);
        if (rc != NMO_OK) {
            return rc;
        }
    }
    /* after the write: undo restores the type, then the buffer */
    NMO_RETURN_IF_ERROR(script_edit_snapshot_parameter_fields(tx, param));
    param->type_guid = type_guid;
    nmo_script_edit_mark(
        tx, NMO_DOCUMENT_EDIT_OBJECT_STATE | NMO_DOCUMENT_EDIT_REFERENCES);
    return NMO_OK;
}

NMO_API nmo_status_t nmo_script_edit_copy_parameter_value(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t target_id,
    nmo_object_id_t source_id)
{
    if (tx == NULL || tx->edit == NULL || target_id == 0u || source_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_object_repository_t *repo = nmo_document_internal_repository(tx->document);
    const nmo_type_registry_t *registry =
        nmo_document_internal_type_registry(tx->document);
    nmo_object_t *source = repo != NULL
        ? nmo_object_repository_find_by_id(repo, source_id)
        : NULL;
    nmo_object_t *target = repo != NULL
        ? nmo_object_repository_find_by_id(repo, target_id)
        : NULL;
    if (source == NULL || target == NULL || registry == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    const nmo_parameter_state_t *from =
        script_edit_get_value_parameter_state(registry, source);
    nmo_parameter_state_t *to =
        script_edit_get_value_parameter_state(registry, target);
    if (from == NULL || to == NULL) {
        NMO_RETURN_ERROR(
            NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
            "a value is copied between parameters that hold one (not inputs)");
    }
    if (!nmo_type_guids_compatible(registry, from->type_guid, to->type_guid)) {
        const char *from_name =
            nmo_type_registry_guid_to_name(registry, from->type_guid);
        const char *to_name =
            nmo_type_registry_guid_to_name(registry, to->type_guid);
        NMO_RETURN_ERROR(
            NMO_ERR_VALIDATION_FAILED, NMO_SEVERITY_ERROR,
            "parameter_type_mismatch: the source is %s, the target %s",
            from_name != NULL ? from_name : "?",
            to_name != NULL ? to_name : "?");
    }
    if (from->mode == CKPARAM_MODE_BUFFER) {
        /* bytes: written as a value is (its own undo); the struct is
           snapshot only to change how it is stored, never around the write */
        if (to->mode != CKPARAM_MODE_BUFFER) {
            NMO_RETURN_IF_ERROR(script_edit_snapshot_parameter_fields(tx, to));
            script_edit_reset_parameter_storage(to, CKPARAM_MODE_BUFFER);
        }
        nmo_parameter_write_options_t options = {
            .resize = true,
            .manager_entry = nmo_manager_entry_options_default()};
        NMO_RETURN_IF_ERROR(nmo_object_edit_set_parameter_bytes_ex(
            tx->edit, target_id, (const uint8_t *)from->buffer_data.data,
            from->buffer_data.count * from->buffer_data.element_size, &options));
    } else {
        /* an object, a manager entry, a sub-chunk: how it is stored, undone
           with the edit (its buffer, if any, stays as it is) */
        NMO_RETURN_IF_ERROR(script_edit_snapshot_parameter_fields(tx, to));
        to->mode = from->mode;
        to->has_state = from->has_state;
        to->object_ref = from->object_ref;
        to->manager_guid = from->manager_guid;
        to->manager_value = from->manager_value;
        to->subchunk = NULL;
        if (from->subchunk != NULL) {
            to->subchunk = nmo_chunk_clone(
                from->subchunk, nmo_document_internal_arena(tx->document));
            if (to->subchunk == NULL) {
                return NMO_ERR_NOMEM;
            }
        }
    }
    nmo_script_edit_mark(
        tx, NMO_DOCUMENT_EDIT_OBJECT_STATE | NMO_DOCUMENT_EDIT_REFERENCES);
    return script_edit_note_changed_id(tx, target_id);
}

NMO_API nmo_status_t nmo_script_edit_set_parameter_subchunk(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_id,
    const uint8_t *bytes,
    size_t byte_count)
{
    if (tx == NULL || tx->edit == NULL || parameter_id == 0u ||
        bytes == NULL || byte_count == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_object_repository_t *repo = nmo_document_internal_repository(tx->document);
    const nmo_type_registry_t *registry =
        nmo_document_internal_type_registry(tx->document);
    nmo_object_t *param = repo != NULL
        ? nmo_object_repository_find_by_id(repo, parameter_id)
        : NULL;
    if (param == NULL || registry == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    nmo_parameter_state_t *state =
        script_edit_get_value_parameter_state(registry, param);
    if (state == NULL) {
        NMO_RETURN_ERROR(
            NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
            "a sub-chunk is given to a parameter that holds a value (not an input)");
    }
    nmo_chunk_t *chunk = NULL;
    NMO_RETURN_IF_ERROR(nmo_chunk_deserialize(
        bytes, byte_count, nmo_document_internal_arena(tx->document), &chunk));
    /* Keep file reference tokens when embedding a file-encoded value. */
    if (chunk->chunk_options & NMO_CHUNK_OPTION_FILE) {
        chunk->chunk_options |= NMO_CHUNK_OPTION_FILE_KEPT;
    }
    /* how it is stored, undone with the edit (its buffer, if any, stays as
       it is), as nmo_script_edit_copy_parameter_value() copies a sub-chunk */
    NMO_RETURN_IF_ERROR(script_edit_snapshot_parameter_fields(tx, state));
    script_edit_reset_parameter_storage(state, CKPARAM_MODE_SUBCHUNK);
    state->has_state = true;
    state->subchunk = chunk;
    nmo_script_edit_mark(
        tx, NMO_DOCUMENT_EDIT_OBJECT_STATE | NMO_DOCUMENT_EDIT_REFERENCES);
    return script_edit_note_changed_id(tx, parameter_id);
}

NMO_API nmo_status_t nmo_script_edit_set_parameter_object(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_id,
    nmo_object_id_t object_id)
{
    if (tx == NULL || tx->edit == NULL || parameter_id == 0u ||
        object_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_object_repository_t *repo = nmo_document_internal_repository(tx->document);
    const nmo_type_registry_t *registry =
        nmo_document_internal_type_registry(tx->document);
    nmo_object_t *param = repo != NULL
        ? nmo_object_repository_find_by_id(repo, parameter_id)
        : NULL;
    nmo_object_t *object = repo != NULL
        ? nmo_object_repository_find_by_id(repo, object_id)
        : NULL;
    if (param == NULL || object == NULL || registry == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    nmo_parameter_state_t *state =
        script_edit_get_value_parameter_state(registry, param);
    if (state == NULL || state->mode != CKPARAM_MODE_OBJECT) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "only a parameter that holds an object is set to one");
    }
    /* the class its type holds, when the registry knows it */
    nmo_type_view_t view;
    if (nmo_type_view_from_guid(registry, state->type_guid, &view) == NMO_OK &&
        view.object_class_id != 0 &&
        !nmo_type_query_class_is_derived_from(
            registry, nmo_object_get_class_id(object), view.object_class_id)) {
        const char *type_name =
            nmo_type_registry_guid_to_name(registry, state->type_guid);
        const char *class_name = nmo_type_query_class_name_from_id(
            registry, nmo_object_get_class_id(object));
        NMO_RETURN_ERROR(
            NMO_ERR_VALIDATION_FAILED, NMO_SEVERITY_ERROR,
            "parameter_type_mismatch: a %s parameter does not hold a %s",
            type_name != NULL ? type_name : "?",
            class_name != NULL ? class_name : "?");
    }
    NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(
        tx->edit, &state->object_ref, sizeof(state->object_ref)));
    state->object_ref = nmo_ref_from_id(object_id);
    nmo_script_edit_mark(
        tx, NMO_DOCUMENT_EDIT_OBJECT_STATE | NMO_DOCUMENT_EDIT_REFERENCES);
    return script_edit_note_changed_id(tx, parameter_id);
}

NMO_API nmo_status_t nmo_script_edit_remove_parameter(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_id,
    bool detach)
{
    const nmo_behavior_index_t *index = NULL;
    const nmo_port_owner_t *owner = NULL;
    nmo_behavior_state_t *behavior = NULL;
    nmo_array_t *array = NULL;
    nmo_status_t rc = NMO_OK;

    if (!tx || !tx->edit || parameter_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    rc = script_edit_require_behavior_index(tx, &index);
    if (rc != NMO_OK) {
        return rc;
    }
    if (!script_edit_find_parameter_owner(index, parameter_id, &owner)) {
        return NMO_ERR_NOT_FOUND;
    }

    if (!detach &&
        script_edit_parameter_has_live_connections(tx, parameter_id)) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    if (detach) {
        rc = script_edit_detach_parameter_references(tx, parameter_id);
        if (rc != NMO_OK) {
            return rc;
        }
    }

    behavior = script_edit_find_behavior_state_in_repo(
        nmo_document_internal_type_registry(tx->document),
        nmo_document_internal_repository(tx->document),
        owner->owner_id,
        NULL);
    if (!behavior) {
        return NMO_ERR_INVALID_STATE;
    }

    rc = nmo_document_edit_snapshot_behavior_state(tx->edit, behavior);
    if (rc != NMO_OK) {
        return rc;
    }

    switch (owner->kind) {
    case NMO_PORT_PARAM_IN:
        array = &behavior->in_parameters;
        break;
    case NMO_PORT_PARAM_OUT:
        array = &behavior->out_parameters;
        break;
    case NMO_PORT_PARAM_LOCAL:
        array = &behavior->local_parameters;
        break;
    case NMO_PORT_PARAM_TARGET:
        /* the block then acts on its script's owner, as one saved without a target does */
        nmo_behavior_set_target_parameter_id(behavior, 0u);
        break;
    default:
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (array != NULL) {
        rc = nmo_array_remove(array, (size_t)owner->index, NULL);
        if (rc != NMO_OK) {
            return rc;
        }
    }
    script_edit_update_behavior_save_flags(behavior);

    rc = script_edit_append_deferred_destroy(tx, parameter_id);
    if (rc != NMO_OK) {
        return rc;
    }

    (void)nmo_behavior_edit_mark_interface(tx->edit, owner->owner_id);
    nmo_script_edit_mark(tx, NMO_DOCUMENT_EDIT_OBJECT_STATE |
                               NMO_DOCUMENT_EDIT_REFERENCES |
                               NMO_DOCUMENT_EDIT_BEHAVIOR_GRAPH);
    return NMO_OK;
}

/**
 * @file kernel/lifecycle/export_params.c
 * @brief Read-only projection of live engine parameter values and struct attributes.
 */

#include "export_internal.h"

#include "core/nmo_utils.h"
#include "format/nmo_chunk.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_manager_guids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_type_system.h"

#include <limits.h>
#include <string.h>

static void reset_param_non_buffer_lanes(nmo_parameter_state_t *dst)
{
    dst->subchunk = NULL;
    dst->object_ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    dst->manager_guid = NMO_GUID_NULL;
    dst->manager_value = 0u;
}

static nmo_status_t project_param_object_array(
    const nmo_engine_t *engine,
    const uint8_t *data,
    uint32_t size,
    nmo_parameter_state_t *dst,
    const eng_export_context_t *ctx)
{
    const size_t elem_count = data != NULL ? (size_t)size / sizeof(nmo_object_id_t) : 0u;
    if (elem_count > (size_t)INT32_MAX) {
        return NMO_ERR_LIMIT_EXCEEDED;
    }

    nmo_object_id_t *mapped_ids = NULL;
    if (elem_count > 0u) {
        size_t bytes = 0u;
        if (!nmo_safe_mul_size(elem_count, sizeof(*mapped_ids), &bytes)) {
            return NMO_ERR_LIMIT_EXCEEDED;
        }
        mapped_ids = (nmo_object_id_t *)eng_storage_alloc(engine->host_allocator, bytes);
        if (mapped_ids == NULL) {
            return NMO_ERR_NOMEM;
        }
        for (size_t i = 0u; i < elem_count; ++i) {
            nmo_object_id_t eid = 0u;
            memcpy(&eid, data + i * sizeof(eid), sizeof(eid));
            mapped_ids[i] = eid != 0u ? ctx->map_id(ctx->user, eid) : 0u;
        }
    }

    nmo_status_t st = nmo_parameter_set_object_array(dst, ctx->arena, mapped_ids, elem_count);
    eng_storage_free(engine->host_allocator, mapped_ids);
    return st;
}

nmo_status_t eng_export_project_param_value(
    const nmo_engine_t *engine,
    nmo_guid_t type_guid,
    const nmo_type_descriptor_t *type_desc,
    const uint8_t *data,
    uint32_t size,
    bool is_existing_param,
    nmo_parameter_state_t *dst,
    const eng_export_context_t *ctx)
{
    if (engine == NULL || dst == NULL || ctx == NULL || ctx->arena == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (type_desc == NULL && !nmo_guid_is_null(type_guid) && engine->types != NULL) {
        type_desc = nmo_type_registry_find_by_guid(engine->types, type_guid);
    }

    const nmo_guid_t old_type_guid = dst->type_guid;
    const bool same_type = is_existing_param && nmo_guid_equals(old_type_guid, type_guid);

    dst->type_guid = type_guid;
    dst->has_state = true;

    if (nmo_guid_equals(type_guid, CKPGUID_OBJECTARRAY)) {
        return project_param_object_array(engine, data, size, dst, ctx);
    }

    if (nmo_guid_equals(type_guid, CKPGUID_2DCURVE)) {
        const nmo_curve2d_point_t *pts = NULL;
        uint32_t pt_count = 0u;
        float fitting_coeff = 10.0f;
        if (eng_curve2d_points(data, size, &pts, &pt_count, &fitting_coeff)) {
            return nmo_parameter_set_2d_curve(
                dst, ctx->arena, pts, pt_count, fitting_coeff);
        }
        return nmo_parameter_set_2d_curve(dst, ctx->arena, NULL, 0u, 10.0f);
    }

    if (type_desc != NULL && type_desc->object_class_id != 0u) {
        nmo_object_id_t raw_id = 0u;
        if (data != NULL && size >= sizeof(raw_id)) {
            memcpy(&raw_id, data, sizeof(raw_id));
        }
        nmo_object_id_t mapped = raw_id != 0u ? ctx->map_id(ctx->user, raw_id) : 0u;
        reset_param_non_buffer_lanes(dst);
        dst->mode = CKPARAM_MODE_OBJECT;
        dst->object_ref = nmo_ref_from_id(mapped);
        nmo_array_clear(&dst->buffer_data);
        return NMO_OK;
    }

    /* A packed CKStructSaver value replaces the authored tuple on export. */
    if (eng_is_packed_struct(type_desc, data, size)) {
        nmo_chunk_t *chunk = NULL;
        NMO_RETURN_IF_ERROR(nmo_chunk_deserialize(data, size, ctx->arena, &chunk));
        reset_param_non_buffer_lanes(dst);
        nmo_array_clear(&dst->buffer_data);
        dst->mode = CKPARAM_MODE_SUBCHUNK;
        dst->subchunk = chunk;
        return nmo_parameter_remap_subchunk(dst, ctx->arena, ctx->map_id, ctx->user);
    }

    /* Preserve unchanged struct/custom plugin sub-chunks left unflattened in world. */
    if (same_type && dst->mode == CKPARAM_MODE_SUBCHUNK && dst->subchunk != NULL) {
        return NMO_OK;
    }

    const bool is_msg = nmo_guid_equals(type_guid, CKPGUID_MESSAGE) ||
                        nmo_guid_equals(type_guid, CKPGUID_OLDMESSAGE);
    const bool is_attr = nmo_guid_equals(type_guid, CKPGUID_ATTRIBUTE) ||
                         nmo_guid_equals(type_guid, CKPGUID_OLDATTRIBUTE);
    if (is_msg || is_attr || (same_type && dst->mode == CKPARAM_MODE_MANAGER)) {
        uint32_t val = 0u;
        if (data != NULL && size >= sizeof(val)) {
            memcpy(&val, data, sizeof(val));
        }
        nmo_guid_t mgr_guid = is_msg
            ? NMO_MANAGER_GUID_MESSAGE
            : (is_attr ? NMO_MANAGER_GUID_ATTRIBUTE : dst->manager_guid);
        if (mgr_guid.d1 <= (uint32_t)CKPARAM_MODE_NONE) {
            mgr_guid = NMO_MANAGER_GUID_MESSAGE;
        }
        reset_param_non_buffer_lanes(dst);
        dst->mode = CKPARAM_MODE_MANAGER;
        dst->manager_guid = mgr_guid;
        dst->manager_value = val;
        nmo_array_clear(&dst->buffer_data);
        return NMO_OK;
    }

    if (nmo_guid_equals(type_guid, CKPGUID_PARAMETERTYPE)) {
        uint32_t tid = UINT32_MAX;
        if (data != NULL && size >= sizeof(tid)) {
            memcpy(&tid, data, sizeof(tid));
        }
        const nmo_type_descriptor_t *target = (tid != UINT32_MAX && tid <= (uint32_t)INT32_MAX)
            ? nmo_type_registry_get_by_id(engine->types, (nmo_type_id_t)tid)
            : NULL;
        nmo_guid_t target_guid = target != NULL ? target->guid : NMO_GUID_NULL;
        if (target == NULL && same_type && dst->mode == CKPARAM_MODE_BUFFER &&
            dst->buffer_data.count == sizeof(target_guid) && dst->buffer_data.data != NULL) {
            nmo_guid_t original;
            memcpy(&original, dst->buffer_data.data, sizeof(original));
            if (tid == UINT32_MAX && nmo_type_registry_find_by_guid(engine->types, original) == NULL) {
                target_guid = original;
            }
        }
        reset_param_non_buffer_lanes(dst);
        dst->mode = CKPARAM_MODE_BUFFER;
        nmo_status_t st = nmo_array_resize(&dst->buffer_data, sizeof(target_guid));
        if (st != NMO_OK) {
            return st;
        }
        memcpy(dst->buffer_data.data, &target_guid, sizeof(target_guid));
        return NMO_OK;
    }

    if (size == 0u &&
        (nmo_guid_is_null(type_guid) || nmo_guid_equals(type_guid, CKPGUID_NONE) ||
         (same_type && dst->mode == CKPARAM_MODE_NONE))) {
        reset_param_non_buffer_lanes(dst);
        dst->mode = CKPARAM_MODE_NONE;
        nmo_array_clear(&dst->buffer_data);
        return NMO_OK;
    }

    reset_param_non_buffer_lanes(dst);
    dst->mode = CKPARAM_MODE_BUFFER;
    if (size == 0u) {
        nmo_array_clear(&dst->buffer_data);
        return NMO_OK;
    }
    nmo_status_t st = nmo_array_resize(&dst->buffer_data, size);
    if (st != NMO_OK) {
        return st;
    }
    if (data != NULL) {
        memcpy(dst->buffer_data.data, data, size);
    } else {
        memset(dst->buffer_data.data, 0, size);
    }
    return NMO_OK;
}

nmo_status_t eng_export_synthesize_value_parameter(
    const nmo_engine_t *engine,
    nmo_class_id_t class_id,
    const char *name,
    nmo_guid_t type_guid,
    const nmo_type_descriptor_t *type_desc,
    const uint8_t *data,
    uint32_t size,
    const eng_export_context_t *ctx,
    nmo_object_id_t *out_doc_id)
{
    *out_doc_id = NMO_OBJECT_ID_NONE;
    void *raw_state = NULL;
    nmo_object_id_t doc_id = NMO_OBJECT_ID_NONE;
    nmo_status_t st = ctx->add_synthetic_object(
        ctx->user, class_id, name != NULL ? name : "", 0u, &doc_id, &raw_state);
    if (st != NMO_OK) {
        return st;
    }
    nmo_parameter_state_t *pstate = nmo_parameter_state_from_raw(class_id, raw_state);
    if (pstate == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    st = eng_export_project_param_value(
        engine, type_guid, type_desc, data, size, false, pstate, ctx);
    if (st != NMO_OK) {
        return st;
    }
    *out_doc_id = doc_id;
    return NMO_OK;
}

nmo_status_t eng_export_project_attribute_struct(
    const nmo_engine_t *engine,
    const eng_attribute_t *attr,
    const char *attr_name,
    const eng_export_context_t *ctx,
    nmo_object_id_t *io_param_doc_id)
{
    if (engine == NULL || attr == NULL || ctx == NULL || ctx->arena == NULL ||
        io_param_doc_id == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    const eng_param_t *p = eng_attribute_read_parameter(engine, attr);
    nmo_guid_t type_guid = p != NULL ? p->type : attr->value.type;
    if (nmo_guid_is_null(type_guid) && attr->type >= 0 &&
        (size_t)attr->type < engine->attributes.types.count) {
        type_guid = NMO_ARRAY_DATA(eng_attribute_type_t,
                                   &engine->attributes.types)[attr->type].parameter_type;
    }

    nmo_parameter_state_t *pstate = NULL;
    nmo_object_id_t target_id = *io_param_doc_id;
    if (target_id != NMO_OBJECT_ID_NONE && ctx->find_exported_state != NULL) {
        nmo_class_id_t target_cid = 0u;
        void *raw = ctx->find_exported_state(ctx->user, target_id, &target_cid);
        pstate = nmo_parameter_state_from_raw(target_cid, raw);
    }

    size_t members_bytes = 0u;
    if (!nmo_safe_mul_size(attr->field_count, sizeof(nmo_parameter_struct_member_t),
                           &members_bytes)) {
        return NMO_ERR_LIMIT_EXCEEDED;
    }
    nmo_parameter_struct_member_t *members = (nmo_parameter_struct_member_t *)eng_storage_alloc(
        engine->host_allocator, members_bytes);
    if (members == NULL) {
        return NMO_ERR_NOMEM;
    }
    memset(members, 0, members_bytes);

    nmo_arena_t *scratch = NULL;
    nmo_parameter_struct_member_t *existing_members = NULL;
    size_t existing_count = 0u;
    if (attr->field_types == NULL && pstate != NULL &&
        pstate->mode == CKPARAM_MODE_SUBCHUNK && pstate->subchunk != NULL) {
        scratch = nmo_arena_create(engine->host_allocator, 4096u);
        if (scratch == NULL) {
            eng_storage_free(engine->host_allocator, members);
            return NMO_ERR_NOMEM;
        }
        nmo_status_t read_st = nmo_parameter_read_struct(
            pstate, scratch, &existing_members, &existing_count);
        if (read_st == NMO_ERR_NOMEM) {
            nmo_arena_destroy(scratch);
            eng_storage_free(engine->host_allocator, members);
            return read_st;
        }
        if (read_st != NMO_OK || existing_count != attr->field_count) {
            existing_members = NULL;
            existing_count = 0u;
        }
    }

    for (uint32_t k = 0u; k < attr->field_count; ++k) {
        nmo_guid_t member_type = CKPGUID_INT;
        if (attr->field_types != NULL && !nmo_guid_is_null(attr->field_types[k])) {
            member_type = attr->field_types[k];
        } else if (existing_members != NULL && !nmo_guid_is_null(existing_members[k].type_guid)) {
            member_type = existing_members[k].type_guid;
        }
        members[k] = (nmo_parameter_struct_member_t){
            .type_guid = member_type,
            .mode = CKPARAM_MODE_BUFFER,
            .buffer_data = &attr->fields[k],
            .buffer_size = sizeof(attr->fields[k]),
        };
    }
    if (scratch != NULL) {
        nmo_arena_destroy(scratch);
    }

    nmo_status_t st = NMO_OK;
    if (pstate == NULL) {
        void *raw_state = NULL;
        st = ctx->add_synthetic_object(
            ctx->user, NMO_CID_PARAMETEROUT, attr_name != NULL ? attr_name : "",
            0u, &target_id, &raw_state);
        if (st == NMO_OK) {
            pstate = nmo_parameter_state_from_raw(NMO_CID_PARAMETEROUT, raw_state);
            if (pstate == NULL) {
                st = NMO_ERR_INVALID_STATE;
            }
        }
    }
    if (st == NMO_OK) {
        st = nmo_parameter_set_struct(
            pstate, ctx->arena, type_guid, members, attr->field_count);
    }
    eng_storage_free(engine->host_allocator, members);
    if (st == NMO_OK) {
        *io_param_doc_id = target_id;
    }
    return st;
}

void eng_export_project_uncached_manager_param(
    const nmo_engine_t *engine,
    nmo_object_id_t engine_id,
    nmo_parameter_state_t *pstate)
{
    if (engine == NULL || pstate == NULL || pstate->mode != CKPARAM_MODE_MANAGER) {
        return;
    }
    const eng_module_t *mod = eng_module_of(engine, engine_id, NULL);
    if (mod == NULL || (mod->flags & ENG_MODULE_WORLD) != 0u) {
        return;
    }
    if (nmo_guid_equals(pstate->manager_guid, NMO_MANAGER_GUID_MESSAGE)) {
        int32_t mapped = eng_module_message_type(mod, (int32_t)pstate->manager_value);
        if (mapped >= 0) {
            pstate->manager_value = (uint32_t)mapped;
        }
    } else if (nmo_guid_equals(pstate->manager_guid, NMO_MANAGER_GUID_ATTRIBUTE)) {
        int32_t mapped = eng_module_attribute_type(mod, (int32_t)pstate->manager_value);
        if (mapped >= 0) {
            pstate->manager_value = (uint32_t)mapped;
        }
    }
}

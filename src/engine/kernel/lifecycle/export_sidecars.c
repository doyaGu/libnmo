/**
 * @file kernel/lifecycle/export_sidecars.c
 * @brief Read-only projection of kernel runtime sidecars and manager tables for export.
 */

#include "export_internal.h"

#include "core/nmo_utils.h"
#include "document/nmo_document.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_attributemanager_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_messagemanager_schemas.h"
#include "object/builtin/nmo_object_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_manager_guids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_type_system.h"

#include <limits.h>
#include <string.h>

static bool is_class_or_derived(
    const nmo_engine_t *engine,
    nmo_class_id_t class_id,
    nmo_class_id_t base_class_id)
{
    return class_id == base_class_id ||
           (class_id != 0u &&
            nmo_type_registry_is_class_derived_from(
                engine->types, class_id, base_class_id));
}

static nmo_parameter_state_t *extract_param_state(
    nmo_class_id_t class_id,
    void *exported_state)
{
    if (exported_state == NULL) {
        return NULL;
    }
    if (class_id == NMO_CID_PARAMETER) {
        return (nmo_parameter_state_t *)exported_state;
    }
    if (class_id == NMO_CID_PARAMETEROUT) {
        return &((nmo_parameterout_state_t *)exported_state)->base;
    }
    if (class_id == NMO_CID_PARAMETERLOCAL) {
        return &((nmo_parameterlocal_state_t *)exported_state)->base;
    }
    return NULL;
}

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
    const size_t elem_count = (size_t)size / sizeof(nmo_object_id_t);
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

static nmo_status_t project_param_value(
    const nmo_engine_t *engine,
    nmo_guid_t type_guid,
    const nmo_type_descriptor_t *type_desc,
    const uint8_t *data,
    uint32_t size,
    bool is_existing_param,
    nmo_parameter_state_t *dst,
    const eng_export_context_t *ctx)
{
    if (dst == NULL || ctx == NULL || ctx->arena == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (type_desc == NULL && !nmo_guid_is_null(type_guid) && engine->types != NULL) {
        type_desc = nmo_type_registry_find_by_guid(engine->types, type_guid);
    }

    dst->type_guid = type_guid;
    dst->has_state = true;

    if (nmo_guid_equals(type_guid, CKPGUID_OBJECTARRAY)) {
        return project_param_object_array(engine, data, size, dst, ctx);
    }

    if (nmo_guid_equals(type_guid, CKPGUID_2DCURVE)) {
        const nmo_curve2d_point_t *pts = NULL;
        uint32_t pt_count = 0u;
        if (eng_curve2d_points(data, size, &pts, &pt_count)) {
            return nmo_parameter_set_2d_curve(dst, ctx->arena, pts, pt_count, 10.0f);
        }
        if (data == NULL && is_existing_param &&
            dst->mode == CKPARAM_MODE_SUBCHUNK && dst->subchunk != NULL) {
            return NMO_OK;
        }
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

    /* Preserve struct/custom plugin sub-chunks that the engine left unflattened. */
    if (is_existing_param && dst->mode == CKPARAM_MODE_SUBCHUNK && dst->subchunk != NULL) {
        return NMO_OK;
    }

    const bool is_msg = nmo_guid_equals(type_guid, CKPGUID_MESSAGE) ||
                        nmo_guid_equals(type_guid, CKPGUID_OLDMESSAGE);
    const bool is_attr = nmo_guid_equals(type_guid, CKPGUID_ATTRIBUTE) ||
                         nmo_guid_equals(type_guid, CKPGUID_OLDATTRIBUTE);
    if (is_msg || is_attr || (is_existing_param && dst->mode == CKPARAM_MODE_MANAGER)) {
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
        reset_param_non_buffer_lanes(dst);
        dst->mode = CKPARAM_MODE_BUFFER;
        nmo_status_t st = nmo_array_resize(&dst->buffer_data, sizeof(target_guid));
        if (st != NMO_OK) {
            return st;
        }
        memcpy(dst->buffer_data.data, &target_guid, sizeof(target_guid));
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

static nmo_status_t synthesize_value_parameter(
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
    nmo_parameter_state_t *pstate = extract_param_state(class_id, raw_state);
    if (pstate == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    st = project_param_value(
        engine, type_guid, type_desc, data, size, false, pstate, ctx);
    if (st != NMO_OK) {
        return st;
    }
    *out_doc_id = doc_id;
    return NMO_OK;
}

static nmo_status_t project_attribute_struct_fields(
    const nmo_engine_t *engine,
    const eng_attribute_t *attr,
    const char *attr_name,
    const eng_export_context_t *ctx,
    nmo_object_id_t *out_param_id)
{
    *out_param_id = NMO_OBJECT_ID_NONE;
    size_t buf_bytes = 0u;
    if (!nmo_safe_mul_size(attr->field_count, sizeof(uint32_t), &buf_bytes)) {
        return NMO_ERR_LIMIT_EXCEEDED;
    }
    uint32_t *field_ids = (uint32_t *)eng_storage_alloc(engine->host_allocator, buf_bytes);
    if (field_ids == NULL) {
        return NMO_ERR_NOMEM;
    }

    nmo_status_t st = NMO_OK;
    for (uint32_t k = 0u; k < attr->field_count; ++k) {
        nmo_object_id_t sub_doc_id = NMO_OBJECT_ID_NONE;
        const int32_t val = attr->fields[k];
        st = synthesize_value_parameter(
            engine,
            NMO_CID_PARAMETEROUT,
            "Field",
            CKPGUID_INT,
            NULL,
            (const uint8_t *)&val,
            (uint32_t)sizeof(val),
            ctx,
            &sub_doc_id);
        if (st != NMO_OK) {
            eng_storage_free(engine->host_allocator, field_ids);
            return st;
        }
        field_ids[k] = (uint32_t)sub_doc_id;
    }

    const eng_param_t *p = eng_attribute_read_parameter(engine, attr);
    nmo_guid_t type_guid = p != NULL ? p->type : attr->value.type;
    if (nmo_guid_is_null(type_guid) && attr->type >= 0 &&
        (size_t)attr->type < engine->attributes.types.count) {
        type_guid = NMO_ARRAY_DATA(eng_attribute_type_t,
                                   &engine->attributes.types)[attr->type].parameter_type;
    }
    st = synthesize_value_parameter(
        engine,
        NMO_CID_PARAMETEROUT,
        attr_name,
        type_guid,
        NULL,
        (const uint8_t *)field_ids,
        (uint32_t)buf_bytes,
        ctx,
        out_param_id);
    eng_storage_free(engine->host_allocator, field_ids);
    return st;
}

static nmo_status_t project_beobject(
    const nmo_engine_t *engine,
    nmo_object_id_t engine_id,
    nmo_beobject_state_t *dst,
    const eng_export_context_t *ctx)
{
    const eng_object_t *be_rt = engine->beobject_cid != 0u
        ? (const eng_object_t *)nmo_world_get(
              engine->world, engine_id, engine->beobject_cid)
        : NULL;
    if (be_rt != NULL && !be_rt->destroyed) {
        nmo_beobject_set_priority(dst, be_rt->priority);

        size_t mapped_count = 0u;
        const int32_t *indexes = NMO_ARRAY_DATA(int32_t, &engine->indexes);
        const eng_node_t *nodes = NMO_ARRAY_DATA(eng_node_t, &engine->nodes);
        for (uint32_t j = 0u; j < be_rt->script_count; ++j) {
            int32_t node_idx = indexes[be_rt->first_script + j];
            if (node_idx < 0 || (size_t)node_idx >= engine->nodes.count) {
                continue;
            }
            nmo_object_id_t sid = nodes[node_idx].id;
            if (sid != 0u && ctx->map_id(ctx->user, sid) != 0u) {
                mapped_count++;
            }
        }
        nmo_status_t st = nmo_array_resize(&dst->scripts, mapped_count);
        if (st != NMO_OK) {
            return st;
        }
        nmo_ref_t *out_scripts = NMO_ARRAY_DATA(nmo_ref_t, &dst->scripts);
        size_t write_idx = 0u;
        for (uint32_t j = 0u; j < be_rt->script_count; ++j) {
            int32_t node_idx = indexes[be_rt->first_script + j];
            if (node_idx < 0 || (size_t)node_idx >= engine->nodes.count) {
                continue;
            }
            nmo_object_id_t sid = nodes[node_idx].id;
            nmo_object_id_t mapped = sid != 0u ? ctx->map_id(ctx->user, sid) : 0u;
            if (mapped != 0u) {
                out_scripts[write_idx++] = nmo_ref_from_id(mapped);
            }
        }
        dst->has_scripts_section = mapped_count > 0u ? 1u : 0u;
        if (dst->has_data_section && !dst->data_is_legacy) {
            dst->scripts_use_legacy_identifier = 0u;
        }
    }

    const eng_object_attributes_t *attrs = engine->attributes.object_cid != 0u
        ? (const eng_object_attributes_t *)nmo_world_get(
              engine->world, engine_id, engine->attributes.object_cid)
        : NULL;
    if (attrs != NULL) {
        dst->has_legacy_attributes = 0u;
        nmo_array_clear(&dst->legacy_attributes);

        size_t valid_count = 0u;
        const eng_attribute_t *items = NMO_ARRAY_DATA(eng_attribute_t, &attrs->items);
        for (size_t i = 0u; i < attrs->items.count; ++i) {
            if (items[i].type >= 0) {
                valid_count++;
            }
        }

        nmo_status_t st = nmo_array_resize(&dst->attributes, valid_count);
        if (st != NMO_OK) {
            return st;
        }
        nmo_beobject_attribute_t *out_attrs =
            NMO_ARRAY_DATA(nmo_beobject_attribute_t, &dst->attributes);
        const eng_attribute_type_t *attr_types =
            NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types);
        size_t out_idx = 0u;

        for (size_t i = 0u; i < attrs->items.count; ++i) {
            const eng_attribute_t *attr = &items[i];
            if (attr->type < 0) {
                continue;
            }
            const char *attr_name =
                (size_t)attr->type < engine->attributes.types.count &&
                attr_types[attr->type].name != NULL
                    ? attr_types[attr->type].name
                    : "";
            nmo_object_id_t param_doc_id = NMO_OBJECT_ID_NONE;

            if (attr->has_value) {
                if (attr->fields != NULL && attr->field_count > 0u) {
                    st = project_attribute_struct_fields(
                        engine, attr, attr_name, ctx, &param_doc_id);
                    if (st != NMO_OK) {
                        return st;
                    }
                } else {
                    nmo_object_id_t mapped_p = attr->parameter != 0u
                        ? ctx->map_id(ctx->user, attr->parameter)
                        : NMO_OBJECT_ID_NONE;
                    if (mapped_p != NMO_OBJECT_ID_NONE) {
                        param_doc_id = mapped_p;
                    } else {
                        const eng_param_t *p = eng_attribute_read_parameter(engine, attr);
                        if (p != NULL) {
                            const eng_value_t *val = eng_param_value(engine, p);
                            st = synthesize_value_parameter(
                                engine,
                                NMO_CID_PARAMETEROUT,
                                attr_name,
                                p->type,
                                p->type_desc,
                                val->data,
                                val->size,
                                ctx,
                                &param_doc_id);
                            if (st != NMO_OK) {
                                return st;
                            }
                        }
                    }
                }
            }

            out_attrs[out_idx++] = (nmo_beobject_attribute_t){
                .type_id = (uint32_t)attr->type,
                .parameter = nmo_ref_from_id(param_doc_id),
                .chunk = NULL,
            };
        }
        dst->has_attributes_section = valid_count > 0u ? 1u : 0u;
    }

    return NMO_OK;
}

static nmo_status_t project_3dentity(
    const nmo_engine_t *engine,
    nmo_object_id_t engine_id,
    nmo_3dentity_state_t *dst,
    const eng_export_context_t *ctx)
{
    const eng_entity_t *ent = engine->entity_cid != 0u
        ? (const eng_entity_t *)nmo_world_get(
              engine->world, engine_id, engine->entity_cid)
        : NULL;
    if (ent == NULL || ent->id != engine_id || ent->slot == 0u || ent->destroyed) {
        return NMO_OK;
    }

    for (size_t r = 0u; r < 4u; ++r) {
        for (size_t c = 0u; c < 4u; ++c) {
            dst->world_matrix[r * 4u + c] = ent->world.m[r][c];
        }
    }
    dst->moveable_flags = ent->moveable_flags;

    nmo_object_id_t mapped_parent = NMO_OBJECT_ID_NONE;
    if (ent->parent >= 0 && (size_t)ent->parent < engine->entity_ids.count) {
        nmo_object_id_t parent_eid =
            NMO_ARRAY_DATA(nmo_object_id_t, &engine->entity_ids)[ent->parent];
        if (parent_eid != 0u && !eng_destroyed(engine, parent_eid)) {
            mapped_parent = ctx->map_id(ctx->user, parent_eid);
        }
    }
    dst->parent = nmo_ref_from_id(mapped_parent);

    dst->z_order = ent->render_priority;
    dst->entity_flags = ent->entity_flags;
    nmo_3dentity_sync_flags_and_layout(dst);

    return NMO_OK;
}

static nmo_status_t project_group(
    const nmo_engine_t *engine,
    nmo_object_id_t engine_id,
    nmo_group_state_t *dst,
    const eng_export_context_t *ctx)
{
    const eng_group_t *grp = engine->group_cid != 0u
        ? (const eng_group_t *)nmo_world_get(
              engine->world, engine_id, engine->group_cid)
        : NULL;
    if (grp == NULL || grp->id != engine_id) {
        return NMO_OK;
    }

    nmo_status_t st = eng_export_map_ref_array(grp->objects, grp->count, &dst->object_ids, ctx);
    if (st != NMO_OK) {
        return st;
    }
    dst->has_group_data = (dst->object_ids.count > 0u || dst->has_group_data) ? 1u : 0u;
    return NMO_OK;
}

static nmo_status_t project_dataarray_cell(
    const nmo_engine_t *engine,
    const eng_column_t *col,
    const eng_cell_t *src_cell,
    nmo_dataarray_cell_t *dst_cell,
    const eng_export_context_t *ctx)
{
    switch (col->type) {
    case CKARRAYTYPE_INT:
        dst_cell->int_value = (int32_t)src_cell->value;
        return NMO_OK;
    case CKARRAYTYPE_FLOAT:
        memcpy(&dst_cell->float_value, &src_cell->value, sizeof(dst_cell->float_value));
        return NMO_OK;
    case CKARRAYTYPE_STRING:
        if (src_cell->text != NULL) {
            dst_cell->string_value = nmo_arena_strdup(ctx->arena, src_cell->text);
            if (dst_cell->string_value == NULL) {
                return NMO_ERR_NOMEM;
            }
        } else {
            dst_cell->string_value = NULL;
        }
        return NMO_OK;
    case CKARRAYTYPE_OBJECT: {
        nmo_object_id_t raw = (nmo_object_id_t)src_cell->value;
        nmo_object_id_t mapped = raw != 0u ? ctx->map_id(ctx->user, raw) : 0u;
        dst_cell->object_ref = nmo_ref_from_id(mapped);
        return NMO_OK;
    }
    case CKARRAYTYPE_PARAMETER: {
        dst_cell->parameter.chunk = NULL;
        if (src_cell->parameter != 0u) {
            nmo_object_id_t mapped = ctx->map_id(ctx->user, src_cell->parameter);
            if (mapped != NMO_OBJECT_ID_NONE) {
                dst_cell->parameter.ref = nmo_ref_from_id(mapped);
                return NMO_OK;
            }
            const eng_param_t *p = eng_live_value_parameter(engine, src_cell->parameter);
            if (p != NULL) {
                const eng_value_t *val = eng_param_value(engine, p);
                nmo_object_id_t synth_id = NMO_OBJECT_ID_NONE;
                nmo_status_t st = synthesize_value_parameter(
                    engine,
                    NMO_CID_PARAMETEROUT,
                    col->name,
                    p->type,
                    p->type_desc,
                    val->data,
                    val->size,
                    ctx,
                    &synth_id);
                if (st != NMO_OK) {
                    return st;
                }
                dst_cell->parameter.ref = nmo_ref_from_id(synth_id);
                return NMO_OK;
            }
            dst_cell->parameter.ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
            return NMO_OK;
        }
        nmo_guid_t cell_guid = !nmo_guid_is_null(src_cell->param_type)
            ? src_cell->param_type
            : col->param_type;
        nmo_object_id_t synth_id = NMO_OBJECT_ID_NONE;
        nmo_status_t st = synthesize_value_parameter(
            engine,
            NMO_CID_PARAMETEROUT,
            col->name,
            cell_guid,
            NULL,
            src_cell->data,
            src_cell->size,
            ctx,
            &synth_id);
        if (st != NMO_OK) {
            return st;
        }
        dst_cell->parameter.ref = nmo_ref_from_id(synth_id);
        return NMO_OK;
    }
    default:
        return NMO_ERR_INVALID_STATE;
    }
}

static nmo_status_t project_dataarray(
    const nmo_engine_t *engine,
    nmo_object_id_t engine_id,
    nmo_dataarray_state_t *dst,
    const eng_export_context_t *ctx)
{
    const eng_array_t *arr = engine->array_cid != 0u
        ? (const eng_array_t *)nmo_world_get(
              engine->world, engine_id, engine->array_cid)
        : NULL;
    if (arr == NULL || arr->id != engine_id) {
        return NMO_OK;
    }
    if (arr->row_count > (size_t)INT32_MAX || arr->column_count > (uint32_t)INT32_MAX) {
        return NMO_ERR_LIMIT_EXCEEDED;
    }

    dst->key_column = arr->key_column;
    dst->order = arr->sorted ? 1 : 0;
    dst->column_index = arr->sort_column >= 0 ? (uint32_t)arr->sort_column : 0u;
    dst->column_count = arr->column_count;
    dst->row_count = (uint32_t)arr->row_count;
    dst->column_formats = NULL;
    dst->rows = NULL;

    if (arr->column_count > 0u) {
        size_t col_bytes = 0u;
        if (!nmo_safe_mul_size(arr->column_count, sizeof(*dst->column_formats), &col_bytes)) {
            return NMO_ERR_LIMIT_EXCEEDED;
        }
        dst->column_formats = (nmo_dataarray_column_format_t *)nmo_arena_alloc(
            ctx->arena, col_bytes, _Alignof(nmo_dataarray_column_format_t));
        if (dst->column_formats == NULL) {
            return NMO_ERR_NOMEM;
        }
        memset(dst->column_formats, 0, col_bytes);
        for (uint32_t c = 0u; c < arr->column_count; ++c) {
            const eng_column_t *sc = &arr->columns[c];
            nmo_dataarray_column_format_t *dc = &dst->column_formats[c];
            if (sc->name != NULL) {
                dc->name = nmo_arena_strdup(ctx->arena, sc->name);
                if (dc->name == NULL) {
                    return NMO_ERR_NOMEM;
                }
            }
            dc->type = (CK_ARRAYTYPE)sc->type;
            dc->parameter_type_guid =
                sc->type == CKARRAYTYPE_PARAMETER ? sc->param_type : NMO_GUID_NULL;
        }
    }

    if (arr->row_count > 0u) {
        size_t row_bytes = 0u;
        if (!nmo_safe_mul_size(arr->row_count, sizeof(*dst->rows), &row_bytes)) {
            return NMO_ERR_LIMIT_EXCEEDED;
        }
        dst->rows = (nmo_dataarray_row_t *)nmo_arena_alloc(
            ctx->arena, row_bytes, _Alignof(nmo_dataarray_row_t));
        if (dst->rows == NULL) {
            return NMO_ERR_NOMEM;
        }
        memset(dst->rows, 0, row_bytes);

        size_t cells_bytes = 0u;
        if (arr->column_count > 0u &&
            !nmo_safe_mul_size(arr->column_count, sizeof(nmo_dataarray_cell_t), &cells_bytes)) {
            return NMO_ERR_LIMIT_EXCEEDED;
        }

        for (size_t r = 0u; r < arr->row_count; ++r) {
            nmo_dataarray_row_t *dr = &dst->rows[r];
            dr->column_count = arr->column_count;
            if (arr->column_count == 0u) {
                dr->cells = NULL;
                continue;
            }
            dr->cells = (nmo_dataarray_cell_t *)nmo_arena_alloc(
                ctx->arena, cells_bytes, _Alignof(nmo_dataarray_cell_t));
            if (dr->cells == NULL) {
                return NMO_ERR_NOMEM;
            }
            memset(dr->cells, 0, cells_bytes);
            for (uint32_t c = 0u; c < arr->column_count; ++c) {
                const eng_cell_t *sc = &arr->cells[r * (size_t)arr->column_count + c];
                nmo_status_t st = project_dataarray_cell(
                    engine, &arr->columns[c], sc, &dr->cells[c], ctx);
                if (st != NMO_OK) {
                    return st;
                }
            }
        }
    }

    return NMO_OK;
}

nmo_status_t eng_export_project_kernel_sidecars(
    const nmo_engine_t *engine,
    nmo_object_id_t engine_id,
    nmo_class_id_t class_id,
    void *exported_state,
    const eng_export_context_t *ctx)
{
    if (engine == NULL || engine_id == 0u || class_id == 0u ||
        exported_state == NULL || ctx == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (engine->visibility_cid != 0u) {
        const uint8_t *vis = (const uint8_t *)nmo_world_get(
            engine->world, engine_id, engine->visibility_cid);
        if (vis != NULL) {
            ((nmo_object_state_t *)exported_state)->visibility_flags = *vis;
        }
    }

    nmo_parameter_state_t *pstate = extract_param_state(class_id, exported_state);
    if (pstate != NULL) {
        const eng_param_t *p = eng_live_value_parameter(engine, engine_id);
        if (p != NULL) {
            const eng_value_t *val = eng_param_value(engine, p);
            nmo_status_t st = project_param_value(
                engine, p->type, p->type_desc, val->data, val->size, true, pstate, ctx);
            if (st != NMO_OK) {
                return st;
            }
        }
    }

    if (is_class_or_derived(engine, class_id, NMO_CID_BEOBJECT)) {
        nmo_status_t st = project_beobject(
            engine, engine_id, (nmo_beobject_state_t *)exported_state, ctx);
        if (st != NMO_OK) {
            return st;
        }
    }

    if (is_class_or_derived(engine, class_id, NMO_CID_3DENTITY)) {
        nmo_status_t st = project_3dentity(
            engine, engine_id, (nmo_3dentity_state_t *)exported_state, ctx);
        if (st != NMO_OK) {
            return st;
        }
    }

    if (is_class_or_derived(engine, class_id, NMO_CID_GROUP)) {
        nmo_status_t st = project_group(
            engine, engine_id, (nmo_group_state_t *)exported_state, ctx);
        if (st != NMO_OK) {
            return st;
        }
    }

    if (is_class_or_derived(engine, class_id, NMO_CID_DATAARRAY)) {
        nmo_status_t st = project_dataarray(
            engine, engine_id, (nmo_dataarray_state_t *)exported_state, ctx);
        if (st != NMO_OK) {
            return st;
        }
    }

    return NMO_OK;
}

typedef struct attr_cat_hint {
    const char *attr_name;
    nmo_guid_t param_guid;
    int32_t cat_index;
} attr_cat_hint_t;

static int32_t add_or_find_attr_category(
    nmo_arena_t *scratch,
    nmo_attribute_category_t **cats,
    uint32_t *cat_count,
    uint32_t *cat_cap,
    const char *name,
    uint32_t flags)
{
    for (uint32_t i = 0u; i < *cat_count; ++i) {
        if ((*cats)[i].present && (*cats)[i].name != NULL &&
            strcmp((*cats)[i].name, name) == 0) {
            return (int32_t)i;
        }
    }
    if (*cat_count >= *cat_cap) {
        uint32_t new_cap = *cat_cap != 0u ? *cat_cap * 2u : 16u;
        size_t bytes = 0u;
        if (!nmo_safe_mul_size(new_cap, sizeof(**cats), &bytes)) {
            return -1;
        }
        nmo_attribute_category_t *grown = (nmo_attribute_category_t *)nmo_arena_alloc(
            scratch, bytes, _Alignof(nmo_attribute_category_t));
        if (grown == NULL) {
            return -1;
        }
        if (*cat_count > 0u) {
            memcpy(grown, *cats, (size_t)*cat_count * sizeof(**cats));
        }
        *cats = grown;
        *cat_cap = new_cap;
    }
    const char *copy = nmo_arena_strdup(scratch, name);
    if (copy == NULL) {
        return -1;
    }
    (*cats)[*cat_count] = (nmo_attribute_category_t){
        .name = copy,
        .flags = flags,
        .present = true,
    };
    return (int32_t)(*cat_count)++;
}

static nmo_status_t collect_module_attr_categories(
    const nmo_engine_t *engine,
    nmo_arena_t *scratch,
    nmo_attribute_category_t **out_cats,
    uint32_t *out_cat_count,
    attr_cat_hint_t **out_hints,
    size_t *out_hint_count)
{
    *out_cats = NULL;
    *out_cat_count = 0u;
    *out_hints = NULL;
    *out_hint_count = 0u;
    if (engine->modules.count == 0u) {
        return NMO_OK;
    }

    int32_t *seen_owners = (int32_t *)eng_storage_calloc(
        engine->host_allocator, engine->modules.count, sizeof(*seen_owners));
    if (seen_owners == NULL) {
        return NMO_ERR_NOMEM;
    }
    size_t seen_count = 0u;

    nmo_attribute_category_t *cats = NULL;
    uint32_t cat_count = 0u;
    uint32_t cat_cap = 0u;
    attr_cat_hint_t *hints = NULL;
    size_t hint_count = 0u;
    size_t hint_cap = 0u;
    nmo_status_t st = NMO_OK;

    const eng_module_t *mods = NMO_ARRAY_DATA(eng_module_t, &engine->modules);
    for (size_t m = 0u; m < engine->modules.count && st == NMO_OK; ++m) {
        const eng_module_t *mod = &mods[m];
        if ((mod->flags & ENG_MODULE_WORLD) != 0u || mod->document == NULL) {
            continue;
        }
        int32_t owner = mod->owner >= 0 ? mod->owner : (int32_t)m;
        bool seen = false;
        for (size_t k = 0u; k < seen_count; ++k) {
            if (seen_owners[k] == owner) {
                seen = true;
                break;
            }
        }
        if (seen) {
            continue;
        }
        seen_owners[seen_count++] = owner;

        nmo_attributemanager_state_t src_state = {0};
        if (nmo_document_attribute_types(mod->document, scratch, &src_state) != NMO_OK ||
            src_state.attribute_count == 0u) {
            continue;
        }

        for (uint32_t c = 0u; c < src_state.category_count; ++c) {
            const nmo_attribute_category_t *sc = &src_state.categories[c];
            if (!sc->present || sc->name == NULL) {
                continue;
            }
            if (add_or_find_attr_category(
                    scratch, &cats, &cat_count, &cat_cap, sc->name, sc->flags) < 0) {
                st = NMO_ERR_NOMEM;
                break;
            }
        }
        for (uint32_t a = 0u; a < src_state.attribute_count && st == NMO_OK; ++a) {
            const nmo_attribute_descriptor_t *sa = &src_state.attributes[a];
            if (!sa->present || sa->name == NULL || sa->category_index < 0 ||
                (uint32_t)sa->category_index >= src_state.category_count) {
                continue;
            }
            const nmo_attribute_category_t *sc = &src_state.categories[sa->category_index];
            if (!sc->present || sc->name == NULL) {
                continue;
            }
            int32_t merged_cat = add_or_find_attr_category(
                scratch, &cats, &cat_count, &cat_cap, sc->name, sc->flags);
            if (merged_cat < 0) {
                st = NMO_ERR_NOMEM;
                break;
            }
            if (hint_count >= hint_cap) {
                size_t new_cap = hint_cap != 0u ? hint_cap * 2u : 32u;
                if (!eng_storage_reserve(engine->host_allocator, (void **)&hints,
                                         &hint_cap, new_cap, sizeof(*hints))) {
                    st = NMO_ERR_NOMEM;
                    break;
                }
            }
            hints[hint_count++] = (attr_cat_hint_t){
                .attr_name = nmo_arena_strdup(scratch, sa->name),
                .param_guid = sa->parameter_type_guid,
                .cat_index = merged_cat,
            };
        }
    }

    eng_storage_free(engine->host_allocator, seen_owners);
    if (st != NMO_OK) {
        eng_storage_free(engine->host_allocator, hints);
        return st;
    }
    *out_cats = cats;
    *out_cat_count = cat_count;
    *out_hints = hints;
    *out_hint_count = hint_count;
    return NMO_OK;
}

static nmo_status_t emit_attribute_manager(
    const nmo_engine_t *engine,
    nmo_document_builder_t *builder)
{
    size_t type_count = engine->attributes.types.count;
    if (type_count == 0u) {
        return NMO_OK;
    }
    if (type_count > (size_t)INT32_MAX) {
        return NMO_ERR_LIMIT_EXCEEDED;
    }

    nmo_arena_t *scratch = nmo_arena_create(engine->host_allocator, 8192u);
    if (scratch == NULL) {
        return NMO_ERR_NOMEM;
    }

    nmo_attribute_category_t *cats = NULL;
    uint32_t cat_count = 0u;
    attr_cat_hint_t *hints = NULL;
    size_t hint_count = 0u;
    nmo_status_t st = collect_module_attr_categories(
        engine, scratch, &cats, &cat_count, &hints, &hint_count);

    size_t attr_bytes = 0u;
    nmo_attribute_descriptor_t *descs = NULL;
    if (st == NMO_OK) {
        if (!nmo_safe_mul_size(type_count, sizeof(*descs), &attr_bytes)) {
            st = NMO_ERR_LIMIT_EXCEEDED;
        } else {
            descs = (nmo_attribute_descriptor_t *)nmo_arena_alloc(
                scratch, attr_bytes, _Alignof(nmo_attribute_descriptor_t));
            if (descs == NULL) {
                st = NMO_ERR_NOMEM;
            }
        }
    }

    if (st == NMO_OK) {
        memset(descs, 0, attr_bytes);
        const eng_attribute_type_t *types =
            NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types);
        for (size_t i = 0u; i < type_count; ++i) {
            const eng_attribute_type_t *at = &types[i];
            if (!at->present) {
                descs[i].present = false;
                continue;
            }
            const char *name = at->name != NULL ? at->name : "";
            int32_t cat_idx = -1;
            for (size_t h = 0u; h < hint_count; ++h) {
                if (hints[h].attr_name != NULL &&
                    strcmp(hints[h].attr_name, name) == 0 &&
                    nmo_guid_equals(hints[h].param_guid, at->parameter_type)) {
                    cat_idx = hints[h].cat_index;
                    break;
                }
            }
            descs[i] = (nmo_attribute_descriptor_t){
                .name = name,
                .parameter_type_guid = at->parameter_type,
                .category_index = cat_idx,
                .compatible_class_id = at->compatible_class_id,
                .flags = at->flags,
                .present = true,
            };
        }

        nmo_attributemanager_state_t am_state = {
            .category_count = cat_count,
            .categories = cats,
            .attribute_count = (uint32_t)type_count,
            .attributes = descs,
        };
        st = nmo_document_builder_add_manager_state(
            builder, NMO_MANAGER_GUID_ATTRIBUTE, &am_state, 0u,
            NMO_DOCUMENT_BUILD_MANAGER_REPLACE);
    }

    eng_storage_free(engine->host_allocator, hints);
    nmo_arena_destroy(scratch);
    return st;
}

static nmo_status_t emit_message_manager(
    const nmo_engine_t *engine,
    nmo_document_builder_t *builder)
{
    size_t count = engine->messages.names.count;
    if (count == 0u) {
        return NMO_OK;
    }
    if (count > (size_t)INT32_MAX) {
        return NMO_ERR_LIMIT_EXCEEDED;
    }

    size_t names_bytes = 0u;
    if (!nmo_safe_mul_size(count, sizeof(const char *), &names_bytes)) {
        return NMO_ERR_LIMIT_EXCEEDED;
    }
    const char **names = (const char **)eng_storage_alloc(engine->host_allocator, names_bytes);
    if (names == NULL) {
        return NMO_ERR_NOMEM;
    }
    char *const *src_names = NMO_ARRAY_DATA(char *, &engine->messages.names);
    for (size_t i = 0u; i < count; ++i) {
        names[i] = src_names[i] != NULL ? src_names[i] : "";
    }

    const nmo_messagemanager_state_t mm_state = {
        .message_type_count = (uint32_t)count,
        .message_type_names = names,
    };
    nmo_status_t st = nmo_document_builder_add_manager_state(
        builder, NMO_MANAGER_GUID_MESSAGE, &mm_state, 0u,
        NMO_DOCUMENT_BUILD_MANAGER_REPLACE);
    eng_storage_free(engine->host_allocator, (void *)names);
    return st;
}

nmo_status_t eng_export_emit_authoritative_managers(
    const nmo_engine_t *engine,
    nmo_document_builder_t *builder)
{
    if (engine == NULL || builder == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_status_t st = emit_attribute_manager(engine, builder);
    if (st != NMO_OK) {
        return st;
    }
    return emit_message_manager(engine, builder);
}

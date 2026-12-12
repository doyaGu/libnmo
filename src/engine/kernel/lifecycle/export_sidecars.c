/**
 * @file kernel/lifecycle/export_sidecars.c
 * @brief Read-only projection of kernel entity, BeObject, Group, DataArray, and
 *        visibility sidecars for engine document export.
 */

#include "export_internal.h"

#include "core/nmo_utils.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_object_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_statesave_ids.h"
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

static bool param_object_is_excluded_real_object(
    const nmo_engine_t *engine,
    nmo_object_id_t engine_param_id,
    const eng_export_context_t *ctx)
{
    if (engine_param_id == NMO_OBJECT_ID_NONE) {
        return false;
    }
    if (ctx->map_id(ctx->user, engine_param_id) != NMO_OBJECT_ID_NONE) {
        return false;
    }
    return eng_find_object(engine, engine_param_id) != NULL ||
           nmo_world_has(engine->world, engine_param_id);
}

static nmo_status_t project_beobject(
    const nmo_engine_t *engine,
    nmo_object_id_t engine_id,
    nmo_beobject_state_t *dst,
    const eng_export_context_t *ctx)
{
    nmo_beobject_promote_for_modern_save(dst);

    const eng_object_t *be_rt = engine->beobject_cid != 0u
        ? (const eng_object_t *)nmo_world_get(
              engine->world, engine_id, engine->beobject_cid)
        : NULL;
    if (be_rt != NULL && !be_rt->destroyed) {
        nmo_beobject_set_priority(dst, be_rt->priority);

        size_t mapped_count = 0u;
        const int32_t *indexes = NMO_ARRAY_DATA(int32_t, &engine->indexes);
        const eng_node_t *nodes = NMO_ARRAY_DATA(eng_node_t, &engine->nodes);
        const size_t max_scripts =
            be_rt->first_script < engine->indexes.count
                ? (engine->indexes.count - be_rt->first_script)
                : 0u;
        const size_t script_count =
            (size_t)be_rt->script_count <= max_scripts
                ? (size_t)be_rt->script_count
                : max_scripts;
        for (size_t j = 0u; j < script_count; ++j) {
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
        for (size_t j = 0u; j < script_count; ++j) {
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
    }

    const eng_object_attributes_t *attrs = engine->attributes.object_cid != 0u
        ? (const eng_object_attributes_t *)nmo_world_get(
              engine->world, engine_id, engine->attributes.object_cid)
        : NULL;
    if (attrs != NULL) {
        dst->has_legacy_attributes = 0u;
        nmo_array_clear(&dst->legacy_attributes);

        const eng_attribute_type_t *attr_types =
            NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types);
        const eng_attribute_t *items = NMO_ARRAY_DATA(eng_attribute_t, &attrs->items);

        size_t valid_count = 0u;
        for (size_t i = 0u; i < attrs->items.count; ++i) {
            const int32_t t = items[i].type;
            if (t >= 0 && (size_t)t < engine->attributes.types.count &&
                attr_types[t].present &&
                (attr_types[t].flags & CK_ATTRIBUT_DONOTSAVE) == 0u) {
                valid_count++;
            }
        }

        nmo_status_t st = nmo_array_resize(&dst->attributes, valid_count);
        if (st != NMO_OK) {
            return st;
        }
        nmo_beobject_attribute_t *out_attrs =
            NMO_ARRAY_DATA(nmo_beobject_attribute_t, &dst->attributes);
        size_t out_idx = 0u;

        for (size_t i = 0u; i < attrs->items.count; ++i) {
            const eng_attribute_t *attr = &items[i];
            if (attr->type < 0 ||
                (size_t)attr->type >= engine->attributes.types.count ||
                !attr_types[attr->type].present ||
                (attr_types[attr->type].flags & CK_ATTRIBUT_DONOTSAVE) != 0u) {
                continue;
            }
            const char *attr_name =
                attr_types[attr->type].name != NULL ? attr_types[attr->type].name : "";
            nmo_object_id_t param_doc_id = NMO_OBJECT_ID_NONE;

            if (attr->has_value) {
                const bool excluded_real =
                    param_object_is_excluded_real_object(engine, attr->parameter, ctx);
                const nmo_object_id_t mapped_p =
                    attr->parameter != 0u ? ctx->map_id(ctx->user, attr->parameter)
                                          : NMO_OBJECT_ID_NONE;
                if (!excluded_real) {
                    if (attr->fields != NULL && attr->field_count > 0u) {
                        param_doc_id = mapped_p;
                        st = eng_export_project_attribute_struct(
                            engine, attr, attr_name, ctx, &param_doc_id);
                        if (st != NMO_OK) {
                            return st;
                        }
                    } else if (mapped_p != NMO_OBJECT_ID_NONE) {
                        param_doc_id = mapped_p;
                    } else {
                        const eng_param_t *p = eng_attribute_read_parameter(engine, attr);
                        if (p != NULL) {
                            const eng_value_t *val = eng_param_value(engine, p);
                            st = eng_export_synthesize_value_parameter(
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

    if (dst->mesh_ids != NULL && dst->mesh_count > 0u) {
        uint32_t kept_meshes = 0u;
        for (uint32_t i = 0u; i < dst->mesh_count; ++i) {
            if (nmo_ref_runtime_id(&dst->mesh_ids[i]) != NMO_OBJECT_ID_NONE) {
                dst->mesh_ids[kept_meshes++] = dst->mesh_ids[i];
            }
        }
        dst->mesh_count = kept_meshes;
        if (kept_meshes == 0u) {
            dst->mesh_ids = NULL;
            dst->current_mesh = nmo_ref_from_id(NMO_OBJECT_ID_NONE);
            dst->has_mesh_chunk = 0u;
        }
    }
    if (dst->animation_ids != NULL && dst->animation_count > 0u) {
        uint32_t kept_anims = 0u;
        for (uint32_t i = 0u; i < dst->animation_count; ++i) {
            if (nmo_ref_runtime_id(&dst->animation_ids[i]) != NMO_OBJECT_ID_NONE) {
                dst->animation_ids[kept_anims++] = dst->animation_ids[i];
            }
        }
        dst->animation_count = kept_anims;
        if (kept_anims == 0u) {
            dst->animation_ids = NULL;
            dst->has_animation_chunk = 0u;
        }
    }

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
    nmo_arena_t *arena,
    bool embed_param_chunks,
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
            dst_cell->string_value = nmo_arena_strdup(arena, src_cell->text);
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
        if (embed_param_chunks) {
            nmo_guid_t pguid = !nmo_guid_is_null(src_cell->param_type)
                ? src_cell->param_type
                : col->param_type;
            const nmo_type_descriptor_t *tdesc = NULL;
            const uint8_t *pdata = src_cell->data;
            uint32_t psize = src_cell->size;
            if (src_cell->parameter != 0u) {
                const eng_param_t *p = eng_live_value_parameter(engine, src_cell->parameter);
                if (p != NULL) {
                    const eng_value_t *v = eng_param_value(engine, p);
                    pguid = p->type;
                    tdesc = p->type_desc;
                    pdata = v->data;
                    psize = v->size;
                }
            }
            nmo_parameterout_state_t pout;
            memset(&pout, 0, sizeof(pout));
            nmo_status_t st = nmo_parameterout_vtable.create(&pout, NULL, NULL);
            if (st != NMO_OK) {
                return st;
            }
            st = eng_export_project_param_value(
                engine, src_cell->parameter, pguid, tdesc, pdata, psize, false, &pout.base, ctx);
            if (st == NMO_OK) {
                st = ctx->serialize_state_chunk(
                    ctx->user, NMO_CID_PARAMETEROUT, &pout,
                    CK_STATESAVE_PARAMETEROUT_ALL, &dst_cell->parameter.chunk);
            }
            nmo_parameterout_vtable.destroy(&pout, NULL, NULL);
            return st;
        }
        dst_cell->parameter.chunk = NULL;
        if (src_cell->parameter != 0u) {
            nmo_object_id_t mapped = ctx->map_id(ctx->user, src_cell->parameter);
            if (mapped != NMO_OBJECT_ID_NONE) {
                dst_cell->parameter.ref = nmo_ref_from_id(mapped);
                return NMO_OK;
            }
            if (param_object_is_excluded_real_object(engine, src_cell->parameter, ctx)) {
                dst_cell->parameter.ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
                return NMO_OK;
            }
            const eng_param_t *p = eng_live_value_parameter(engine, src_cell->parameter);
            if (p != NULL) {
                const eng_value_t *val = eng_param_value(engine, p);
                nmo_object_id_t synth_id = NMO_OBJECT_ID_NONE;
                nmo_status_t st = eng_export_synthesize_value_parameter(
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
        nmo_status_t st = eng_export_synthesize_value_parameter(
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

nmo_status_t eng_export_populate_dataarray(
    const nmo_engine_t *engine,
    const eng_array_t *arr,
    nmo_arena_t *arena,
    bool embed_param_chunks,
    nmo_dataarray_state_t *dst,
    const eng_export_context_t *ctx)
{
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
            arena, col_bytes, _Alignof(nmo_dataarray_column_format_t));
        if (dst->column_formats == NULL) {
            return NMO_ERR_NOMEM;
        }
        memset(dst->column_formats, 0, col_bytes);
        for (uint32_t c = 0u; c < arr->column_count; ++c) {
            const eng_column_t *sc = &arr->columns[c];
            nmo_dataarray_column_format_t *dc = &dst->column_formats[c];
            if (sc->name != NULL) {
                dc->name = nmo_arena_strdup(arena, sc->name);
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
            arena, row_bytes, _Alignof(nmo_dataarray_row_t));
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
                arena, cells_bytes, _Alignof(nmo_dataarray_cell_t));
            if (dr->cells == NULL) {
                return NMO_ERR_NOMEM;
            }
            memset(dr->cells, 0, cells_bytes);
            for (uint32_t c = 0u; c < arr->column_count; ++c) {
                const eng_cell_t *sc = &arr->cells[r * (size_t)arr->column_count + c];
                nmo_status_t st = project_dataarray_cell(
                    engine, &arr->columns[c], sc, arena, embed_param_chunks,
                    &dr->cells[c], ctx);
                if (st != NMO_OK) {
                    return st;
                }
            }
        }
    }

    return NMO_OK;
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
    return eng_export_populate_dataarray(engine, arr, ctx->arena, false, dst, ctx);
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

    nmo_parameter_state_t *pstate = nmo_parameter_state_from_raw(class_id, exported_state);
    if (pstate != NULL) {
        if (class_id == NMO_CID_PARAMETERLOCAL &&
            ((const nmo_parameterlocal_state_t *)exported_state)->is_myself != 0) {
            /* is_myself parameters serialize without a value payload. */
        } else {
            const eng_param_t *p = eng_live_value_parameter(engine, engine_id);
            if (p != NULL) {
                const eng_value_t *val = eng_param_value(engine, p);
                nmo_status_t st = eng_export_project_param_value(
                    engine, engine_id, p->type, p->type_desc, val->data, val->size, true, pstate, ctx);
                if (st != NMO_OK) {
                    return st;
                }
            } else {
                eng_export_project_uncached_manager_param(engine, engine_id, pstate);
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

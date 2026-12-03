/**
 * @file kernel/lifecycle/export_scene.c
 * @brief Read-only projection of live CKScene, CKLevel, and Initial Condition
 *        (object_descs[].initial_value) state for engine document export.
 */

#include "export_internal.h"

#include "core/nmo_utils.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_id_remap.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_curve_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_object_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_deserialize_context.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_statesave_ids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_system.h"

#include <limits.h>
#include <string.h>

typedef struct level_src_ic_entry {
    nmo_object_id_t engine_id;
    const nmo_chunk_t *file_ic;
} level_src_ic_entry_t;

typedef struct preserved_reserved_entry {
    nmo_object_id_t doc_id;
    nmo_chunk_t *reserved;
} preserved_reserved_entry_t;

static int32_t module_index_of(const nmo_engine_t *engine, nmo_object_id_t engine_id)
{
    const eng_module_t *mod = eng_module_of(engine, engine_id, NULL);
    if (mod == NULL || engine->modules.count == 0u) {
        return -1;
    }
    const eng_module_t *base = NMO_ARRAY_DATA(eng_module_t, &engine->modules);
    const ptrdiff_t diff = mod - base;
    if (diff < 0 || (size_t)diff >= engine->modules.count) {
        return -1;
    }
    return (int32_t)diff;
}

static uint32_t visibility_to_schema_flags(int32_t visibility)
{
    uint32_t flags = 0u;
    if ((visibility & CK_OBJECT_VISIBLE) != 0) {
        flags |= NMO_CKOBJECT_VISIBLE;
    }
    if ((visibility & CK_OBJECT_HIERACHICALHIDE) != 0) {
        flags |= NMO_CKOBJECT_HIERARCHICAL;
    }
    return flags;
}

static nmo_arena_t *ensure_scene_scratch(eng_export_scene_ctx_t *sctx)
{
    if (sctx->scratch == NULL) {
        sctx->scratch = nmo_arena_create(sctx->engine->host_allocator, 16384u);
    } else {
        nmo_arena_reset(sctx->scratch);
    }
    return sctx->scratch;
}

static nmo_status_t clone_and_remap_source_chunk(
    eng_export_scene_ctx_t *sctx,
    const nmo_chunk_t *src_chunk,
    int32_t source_mod_idx,
    nmo_chunk_t **out_chunk)
{
    *out_chunk = NULL;
    if (src_chunk == NULL) {
        return NMO_OK;
    }

    nmo_document_build_chunk_mode_t mode = NMO_DOCUMENT_BUILD_CHUNK_SELF_CONTAINED;
    nmo_document_build_chunk_remap_t remap = {0};
    const nmo_document_build_chunk_remap_t *remap_ptr = NULL;

    if (source_mod_idx >= 0 && (size_t)source_mod_idx < sctx->engine->modules.count &&
        (size_t)source_mod_idx < sctx->module_count) {
        const eng_module_t *mod =
            &NMO_ARRAY_DATA(eng_module_t, &sctx->engine->modules)[source_mod_idx];
        if ((mod->flags & ENG_MODULE_WORLD) == 0u) {
            const eng_export_module_remap_t *mod_remap = &sctx->module_remaps[source_mod_idx];
            if (!mod_remap->identity_preserved) {
                mode = NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED;
                remap.file_index_remap = mod_remap->file_index_remap;
                remap.object_id_remap = mod_remap->object_id_remap;
                remap_ptr = &remap;
            }
        } else if (sctx->engine_to_export_remap != NULL) {
            mode = NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED;
            remap.object_id_remap = sctx->engine_to_export_remap;
            remap_ptr = &remap;
        }
    } else if (sctx->engine_to_export_remap != NULL) {
        mode = NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED;
        remap.object_id_remap = sctx->engine_to_export_remap;
        remap_ptr = &remap;
    }

    bool opaque_shifted = false;
    nmo_status_t st = nmo_document_builder_clone_chunk(
        sctx->builder, src_chunk, mode, remap_ptr, out_chunk, &opaque_shifted);
    if (st == NMO_OK && opaque_shifted) {
        sctx->unremappable_ic_chunks++;
    }
    return st;
}

static nmo_status_t ensure_level_source_ics(eng_export_scene_ctx_t *sctx)
{
    if (sctx->level_src_loaded) {
        return NMO_OK;
    }
    sctx->level_src_loaded = true;
    sctx->level_src_mod_index = -1;

    const nmo_engine_t *engine = sctx->engine;
    if (!engine->has_level_scene || engine->level_id == NMO_OBJECT_ID_NONE) {
        return NMO_OK;
    }

    const nmo_level_state_t *level = (const nmo_level_state_t *)
        nmo_world_get(engine->world, engine->level_id, NMO_CID_LEVEL);
    if (level == NULL || level->level_scene_chunk == NULL) {
        return NMO_OK;
    }

    const int32_t level_mod_idx = module_index_of(engine, engine->level_id);
    const eng_module_t *level_mod = level_mod_idx >= 0
        ? &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[level_mod_idx]
        : NULL;
    if (level_mod == NULL) {
        return NMO_OK;
    }

    sctx->level_src_arena = nmo_arena_create(engine->host_allocator, 8192u);
    if (sctx->level_src_arena == NULL) {
        return NMO_ERR_NOMEM;
    }

    nmo_chunk_t *read_chunk = nmo_chunk_clone(level->level_scene_chunk, sctx->level_src_arena);
    if (read_chunk == NULL) {
        return NMO_ERR_NOMEM;
    }

    nmo_scene_state_t decoded;
    memset(&decoded, 0, sizeof(decoded));
    nmo_status_t st = nmo_scene_vtable.create(&decoded, NULL, NULL);
    if (st != NMO_OK) {
        return st;
    }

    const nmo_type_runtime_t runtime = {
        .types = engine->types,
        .ops = engine->operations_registry,
    };
    nmo_deserialize_context_t dctx = nmo_deserialize_context_create(
        sctx->level_src_arena, NULL, &runtime, 0u);
    st = nmo_chunk_start_read(read_chunk);
    if (st == NMO_OK) {
        st = nmo_scene_deserialize(&decoded, read_chunk, NULL, &dctx);
    }
    if (st != NMO_OK) {
        nmo_scene_vtable.destroy(&decoded, NULL, &dctx);
        return NMO_OK;
    }

    const eng_saved_refs_t refs = (read_chunk->chunk_options & NMO_CHUNK_OPTION_FILE) == 0u
        ? ENG_SAVED_REFS_EMBEDDED_FILE_ID
        : ENG_SAVED_REFS_EMBEDDED_RUNTIME;
    const nmo_scene_object_desc_t *descs =
        NMO_ARRAY_DATA(nmo_scene_object_desc_t, &decoded.object_descs);
    size_t ic_count = 0u;
    for (size_t i = 0u; i < decoded.object_descs.count; ++i) {
        if (descs[i].initial_value != NULL) {
            ic_count++;
        }
    }
    if (ic_count > 0u) {
        size_t bytes = 0u;
        if (!nmo_safe_mul_size(ic_count, sizeof(level_src_ic_entry_t), &bytes)) {
            nmo_scene_vtable.destroy(&decoded, NULL, &dctx);
            return NMO_ERR_LIMIT_EXCEEDED;
        }
        level_src_ic_entry_t *entries = (level_src_ic_entry_t *)nmo_arena_alloc(
            sctx->level_src_arena, bytes, _Alignof(level_src_ic_entry_t));
        if (entries == NULL || !eng_map_reserve(&sctx->level_src_ic_map, ic_count)) {
            nmo_scene_vtable.destroy(&decoded, NULL, &dctx);
            return NMO_ERR_NOMEM;
        }
        size_t write_idx = 0u;
        for (size_t i = 0u; i < decoded.object_descs.count; ++i) {
            if (descs[i].initial_value == NULL) {
                continue;
            }
            nmo_object_id_t eid = eng_resolve_saved_ref(level_mod, refs, &descs[i].ref);
            if (eid == NMO_OBJECT_ID_NONE || eng_map_get(&sctx->level_src_ic_map, eid) >= 0) {
                continue;
            }
            nmo_chunk_t *kept = nmo_chunk_clone(descs[i].initial_value, sctx->level_src_arena);
            if (kept == NULL) {
                nmo_scene_vtable.destroy(&decoded, NULL, &dctx);
                return NMO_ERR_NOMEM;
            }
            entries[write_idx] = (level_src_ic_entry_t){
                .engine_id = eid,
                .file_ic = kept,
            };
            if (!eng_map_put(&sctx->level_src_ic_map, eid, (int32_t)write_idx)) {
                nmo_scene_vtable.destroy(&decoded, NULL, &dctx);
                return NMO_ERR_NOMEM;
            }
            write_idx++;
        }
        sctx->level_src_ics = entries;
        sctx->level_src_ic_count = write_idx;
        sctx->level_src_mod_index = level_mod_idx;
    }

    nmo_scene_vtable.destroy(&decoded, NULL, &dctx);
    return NMO_OK;
}

static const nmo_chunk_t *find_level_source_ic(
    eng_export_scene_ctx_t *sctx,
    nmo_object_id_t engine_id,
    nmo_status_t *out_status)
{
    *out_status = ensure_level_source_ics(sctx);
    if (*out_status != NMO_OK || sctx->level_src_ics == NULL) {
        return NULL;
    }
    int32_t idx = eng_map_get(&sctx->level_src_ic_map, engine_id);
    if (idx < 0 || (size_t)idx >= sctx->level_src_ic_count) {
        return NULL;
    }
    const level_src_ic_entry_t *entries = (const level_src_ic_entry_t *)sctx->level_src_ics;
    return entries[idx].file_ic;
}

static nmo_status_t serialize_behavior_ic(
    eng_export_scene_ctx_t *sctx,
    const eng_behavior_snapshot_t *snap,
    nmo_chunk_t **out_chunk)
{
    *out_chunk = NULL;
    if (snap == NULL) {
        return NMO_OK;
    }

    const nmo_engine_t *engine = sctx->engine;
    nmo_behavior_state_t state;
    memset(&state, 0, sizeof(state));
    nmo_status_t st = nmo_behavior_vtable.create(&state, NULL, NULL);
    if (st != NMO_OK) {
        return st;
    }

    state.base.base.visibility_flags = visibility_to_schema_flags(snap->visibility);
    int32_t node_idx = eng_map_get(&engine->node_map, snap->id);
    bool is_bb = false;
    if (node_idx >= 0 && (size_t)node_idx < engine->nodes.count) {
        const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node_idx];
        is_bb = (node->flags & CKBEHAVIOR_BUILDINGBLOCK) != 0u;
    }
    if (is_bb) {
        state.flags |= CKBEHAVIOR_BUILDINGBLOCK;
    }

    for (uint32_t i = 0u; i < snap->child_count; ++i) {
        const eng_behavior_snapshot_t *child = snap->children[i];
        if (child == NULL) {
            continue;
        }
        nmo_object_id_t child_doc = sctx->exp->map_id(sctx->exp->user, child->id);
        if (child_doc == NMO_OBJECT_ID_NONE) {
            continue;
        }
        nmo_chunk_t *child_chunk = NULL;
        st = serialize_behavior_ic(sctx, child, &child_chunk);
        if (st != NMO_OK) {
            nmo_behavior_vtable.destroy(&state, NULL, NULL);
            return st;
        }
        nmo_behavior_ref_t *slot = NULL;
        st = nmo_array_extend(&state.sub_behaviors, 1u, (void **)&slot);
        if (st != NMO_OK) {
            if (child_chunk != NULL) {
                nmo_chunk_destroy(child_chunk);
            }
            nmo_behavior_vtable.destroy(&state, NULL, NULL);
            return st;
        }
        *slot = (nmo_behavior_ref_t){
            .ref = nmo_ref_from_id(child_doc),
            .chunk = child_chunk,
        };
    }

    if (!is_bb) {
        for (uint32_t i = 0u; i < snap->local_count; ++i) {
            const eng_saved_local_t *loc = &snap->locals[i];
            nmo_object_id_t loc_doc = sctx->exp->map_id(sctx->exp->user, loc->id);
            if (loc_doc == NMO_OBJECT_ID_NONE) {
                continue;
            }
            nmo_parameterlocal_state_t pstate;
            memset(&pstate, 0, sizeof(pstate));
            st = nmo_parameterlocal_vtable.create(&pstate, NULL, NULL);
            if (st != NMO_OK) {
                nmo_behavior_vtable.destroy(&state, NULL, NULL);
                return st;
            }
            pstate.is_myself = loc->myself ? 1u : 0u;
            pstate.is_setting = loc->setting ? 1u : 0u;
            if (!loc->myself) {
                if (loc->custom != NULL) {
                    nmo_chunk_t *remapped_custom = NULL;
                    st = clone_and_remap_source_chunk(sctx, loc->custom, -1, &remapped_custom);
                    if (st == NMO_OK) {
                        pstate.base.type_guid = loc->type;
                        pstate.base.has_state = true;
                        pstate.base.mode = CKPARAM_MODE_SUBCHUNK;
                        pstate.base.subchunk = remapped_custom;
                    }
                } else if (loc->has_value) {
                    st = eng_export_project_param_value(
                        engine, loc->type, NULL, loc->data, loc->size, false,
                        &pstate.base, sctx->exp);
                }
            }
            nmo_chunk_t *loc_chunk = NULL;
            if (st == NMO_OK) {
                st = nmo_document_builder_serialize_state_chunk(
                    sctx->builder, NMO_CID_PARAMETERLOCAL, &pstate,
                    CK_STATESAVE_PARAMETEROUT_ALL, &loc_chunk);
            }
            nmo_parameterlocal_vtable.destroy(&pstate, NULL, NULL);
            if (st != NMO_OK) {
                nmo_behavior_vtable.destroy(&state, NULL, NULL);
                return st;
            }
            nmo_behavior_ref_t *slot = NULL;
            st = nmo_array_extend(&state.local_parameters, 1u, (void **)&slot);
            if (st != NMO_OK) {
                if (loc_chunk != NULL) {
                    nmo_chunk_destroy(loc_chunk);
                }
                nmo_behavior_vtable.destroy(&state, NULL, NULL);
                return st;
            }
            *slot = (nmo_behavior_ref_t){
                .ref = nmo_ref_from_id(loc_doc),
                .chunk = loc_chunk,
            };
        }
    }

    st = nmo_document_builder_serialize_state_chunk(
        sctx->builder, NMO_CID_BEHAVIOR, &state, CK_STATESAVE_BEHAVIORALL, out_chunk);
    nmo_behavior_vtable.destroy(&state, NULL, NULL);
    return st;
}

static char *arena_dup_mut_string(nmo_arena_t *arena, const char *str)
{
    if (str == NULL) {
        return NULL;
    }
    const size_t len = strlen(str) + 1u;
    char *copy = (char *)nmo_arena_alloc(arena, len, 1u);
    if (copy != NULL) {
        memcpy(copy, str, len);
    }
    return copy;
}

static nmo_status_t populate_legacy_attributes_ic(
    eng_export_scene_ctx_t *sctx,
    nmo_object_id_t engine_id,
    const eng_legacy_attribute_ic_t *src_attr,
    nmo_beobject_state_t *dst_be,
    nmo_arena_t *scratch)
{
    const nmo_engine_t *engine = sctx->engine;
    const int32_t obj_mod_idx = module_index_of(engine, engine_id);
    const eng_module_t *obj_mod = obj_mod_idx >= 0
        ? &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[obj_mod_idx]
        : NULL;
    const size_t count = src_attr->state.legacy_attributes.count;
    nmo_status_t st = nmo_array_resize(&dst_be->legacy_attributes, count);
    if (st != NMO_OK) {
        return st;
    }
    const nmo_beobject_legacy_attribute_t *src_items = NMO_ARRAY_DATA(
        nmo_beobject_legacy_attribute_t, &src_attr->state.legacy_attributes);
    nmo_beobject_legacy_attribute_t *dst_items = NMO_ARRAY_DATA(
        nmo_beobject_legacy_attribute_t, &dst_be->legacy_attributes);
    for (size_t i = 0u; i < count; ++i) {
        dst_items[i] = src_items[i];
        dst_items[i].name = arena_dup_mut_string(scratch, src_items[i].name);
        dst_items[i].category = arena_dup_mut_string(scratch, src_items[i].category);
        if ((src_items[i].name != NULL && dst_items[i].name == NULL) ||
            (src_items[i].category != NULL && dst_items[i].category == NULL)) {
            return NMO_ERR_NOMEM;
        }
        nmo_object_id_t param_eid = obj_mod != NULL
            ? eng_resolve_saved_ref(obj_mod, src_attr->refs, &src_items[i].parameter)
            : NMO_OBJECT_ID_NONE;
        nmo_object_id_t mapped_param = param_eid != NMO_OBJECT_ID_NONE
            ? sctx->exp->map_id(sctx->exp->user, param_eid)
            : NMO_OBJECT_ID_NONE;
        dst_items[i].parameter = nmo_ref_from_id(mapped_param);
        dst_items[i].chunk = NULL;
        if (src_items[i].chunk != NULL) {
            st = clone_and_remap_source_chunk(
                sctx, src_items[i].chunk, obj_mod_idx, &dst_items[i].chunk);
            if (st != NMO_OK) {
                return st;
            }
        }
    }
    dst_be->has_legacy_attributes = count > 0u ? 1u : 0u;
    dst_be->legacy_attr_old_version = src_attr->state.legacy_attr_old_version;
    return NMO_OK;
}

static nmo_status_t populate_dataarray_ic(
    eng_export_scene_ctx_t *sctx,
    const eng_array_t *arr,
    nmo_dataarray_state_t *dst,
    nmo_arena_t *scratch)
{
    const nmo_engine_t *engine = sctx->engine;
    dst->order = arr->sorted ? 1 : 0;
    dst->column_index = (uint32_t)(arr->sort_column >= 0 ? arr->sort_column : 0);
    dst->key_column = arr->key_column;
    dst->column_count = arr->column_count;
    dst->row_count = arr->row_count;
    dst->column_formats = NULL;
    dst->rows = NULL;

    if (arr->column_count > 0u) {
        size_t col_bytes = 0u;
        if (!nmo_safe_mul_size(arr->column_count, sizeof(*dst->column_formats), &col_bytes)) {
            return NMO_ERR_LIMIT_EXCEEDED;
        }
        dst->column_formats = (nmo_dataarray_column_format_t *)nmo_arena_alloc(
            scratch, col_bytes, _Alignof(nmo_dataarray_column_format_t));
        if (dst->column_formats == NULL) {
            return NMO_ERR_NOMEM;
        }
        memset(dst->column_formats, 0, col_bytes);
        for (uint32_t c = 0u; c < arr->column_count; ++c) {
            const eng_column_t *sc = &arr->columns[c];
            dst->column_formats[c].type = (uint32_t)sc->type;
            dst->column_formats[c].parameter_type_guid = sc->param_type;
            if (sc->name != NULL) {
                dst->column_formats[c].name = nmo_arena_strdup(scratch, sc->name);
                if (dst->column_formats[c].name == NULL) {
                    return NMO_ERR_NOMEM;
                }
            }
        }
    }

    if (arr->row_count > 0u) {
        size_t row_bytes = 0u;
        if (!nmo_safe_mul_size(arr->row_count, sizeof(*dst->rows), &row_bytes)) {
            return NMO_ERR_LIMIT_EXCEEDED;
        }
        dst->rows = (nmo_dataarray_row_t *)nmo_arena_alloc(
            scratch, row_bytes, _Alignof(nmo_dataarray_row_t));
        if (dst->rows == NULL) {
            return NMO_ERR_NOMEM;
        }
        memset(dst->rows, 0, row_bytes);

        size_t cell_row_bytes = 0u;
        if (arr->column_count > 0u &&
            !nmo_safe_mul_size(arr->column_count, sizeof(nmo_dataarray_cell_t), &cell_row_bytes)) {
            return NMO_ERR_LIMIT_EXCEEDED;
        }
        for (uint32_t r = 0u; r < arr->row_count; ++r) {
            dst->rows[r].column_count = arr->column_count;
            if (arr->column_count == 0u) {
                continue;
            }
            dst->rows[r].cells = (nmo_dataarray_cell_t *)nmo_arena_alloc(
                scratch, cell_row_bytes, _Alignof(nmo_dataarray_cell_t));
            if (dst->rows[r].cells == NULL) {
                return NMO_ERR_NOMEM;
            }
            memset(dst->rows[r].cells, 0, cell_row_bytes);

            for (uint32_t c = 0u; c < arr->column_count; ++c) {
                const eng_column_t *col = &arr->columns[c];
                const eng_cell_t *sc = &arr->cells[(size_t)r * arr->column_count + c];
                nmo_dataarray_cell_t *dc = &dst->rows[r].cells[c];
                switch (col->type) {
                case CKARRAYTYPE_INT:
                    dc->int_value = (int32_t)sc->value;
                    break;
                case CKARRAYTYPE_FLOAT:
                    memcpy(&dc->float_value, &sc->value, sizeof(dc->float_value));
                    break;
                case CKARRAYTYPE_STRING:
                    if (sc->text != NULL) {
                        dc->string_value = nmo_arena_strdup(scratch, sc->text);
                        if (dc->string_value == NULL) {
                            return NMO_ERR_NOMEM;
                        }
                    }
                    break;
                case CKARRAYTYPE_OBJECT: {
                    nmo_object_id_t raw = (nmo_object_id_t)sc->value;
                    nmo_object_id_t mapped =
                        raw != 0u ? sctx->exp->map_id(sctx->exp->user, raw) : 0u;
                    dc->object_ref = nmo_ref_from_id(mapped);
                    break;
                }
                case CKARRAYTYPE_PARAMETER: {
                    nmo_guid_t pguid = !nmo_guid_is_null(sc->param_type)
                        ? sc->param_type
                        : col->param_type;
                    const nmo_type_descriptor_t *tdesc = NULL;
                    const uint8_t *pdata = sc->data;
                    uint32_t psize = sc->size;
                    if (sc->parameter != 0u) {
                        const eng_param_t *p = eng_live_value_parameter(engine, sc->parameter);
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
                        engine, pguid, tdesc, pdata, psize, false, &pout.base, sctx->exp);
                    if (st == NMO_OK) {
                        st = nmo_document_builder_serialize_state_chunk(
                            sctx->builder, NMO_CID_PARAMETEROUT, &pout,
                            CK_STATESAVE_PARAMETEROUT_ALL, &dc->parameter.chunk);
                    }
                    nmo_parameterout_vtable.destroy(&pout, NULL, NULL);
                    if (st != NMO_OK) {
                        return st;
                    }
                    break;
                }
                default:
                    return NMO_ERR_INVALID_STATE;
                }
            }
        }
    }
    return NMO_OK;
}

static nmo_class_id_t select_ic_serialize_class(
    const nmo_engine_t *engine,
    const eng_ic_t *ic,
    nmo_class_id_t class_id)
{
    if (ic->attributes_only) {
        return NMO_CID_BEOBJECT;
    }
    const bool has_model_payload =
        ic->parts.count > 0u || ic->has_array || ic->has_matrix ||
        ic->has_parent || ic->has_entity_flags || ic->curve_mask != 0u ||
        ic->has_curve_points || ic->curvepoint_mask != 0u;
    if (!has_model_payload) {
        return ic->legacy_attributes != NULL ? NMO_CID_BEOBJECT : NMO_CID_OBJECT;
    }
    if (class_id == NMO_CID_SPRITETEXT) {
        return NMO_CID_2DENTITY;
    }
    if (nmo_type_registry_find_by_class_id(engine->types, class_id) == NULL) {
        return ic->legacy_attributes != NULL ? NMO_CID_BEOBJECT : NMO_CID_OBJECT;
    }
    return class_id;
}

static nmo_status_t serialize_live_ic(
    eng_export_scene_ctx_t *sctx,
    const eng_ic_t *ic,
    nmo_chunk_t **out_chunk)
{
    *out_chunk = NULL;
    if (ic == NULL) {
        return NMO_OK;
    }
    if (ic->behavior != NULL) {
        return serialize_behavior_ic(sctx, ic->behavior, out_chunk);
    }
    if (ic->attributes_only && ic->legacy_attributes == NULL) {
        return NMO_OK;
    }

    const nmo_engine_t *engine = sctx->engine;
    const nmo_class_id_t obj_class_id = nmo_world_class(engine->world, ic->id);
    if (obj_class_id == 0u) {
        return NMO_OK;
    }
    const nmo_class_id_t ser_class_id = select_ic_serialize_class(engine, ic, obj_class_id);
    const nmo_type_descriptor_t *type =
        nmo_type_registry_find_by_class_id(engine->types, ser_class_id);
    if (type == NULL || type->vtable == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    const size_t state_size = (type->ext != NULL && type->ext->total_state_size > 0u)
        ? type->ext->total_state_size
        : type->size;
    if (state_size == 0u || state_size > UINT32_MAX) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_arena_t *scratch = ensure_scene_scratch(sctx);
    if (scratch == NULL) {
        return NMO_ERR_NOMEM;
    }
    void *state = nmo_arena_alloc(scratch, state_size, NMO_MAX_ALIGN);
    if (state == NULL) {
        return NMO_ERR_NOMEM;
    }
    memset(state, 0, state_size);

    const nmo_type_runtime_t runtime = {
        .types = engine->types,
        .ops = engine->operations_registry,
    };
    nmo_deserialize_context_t dctx = nmo_deserialize_context_create(scratch, NULL, &runtime, 0u);
    nmo_status_t st = type->vtable->create != NULL
        ? type->vtable->create(state, type, &dctx)
        : NMO_OK;
    if (st != NMO_OK) {
        return st;
    }

    nmo_object_t stub = {
        .id = 0u,
        .class_id = type->class_id,
        .type_guid = type->guid,
        .state = state,
        .state_size = (uint32_t)state_size,
    };
    uint32_t save_flags = 0u;

    if (!ic->attributes_only) {
        nmo_object_state_t *obj_base = (nmo_object_state_t *)
            nmo_type_query_object_get_ancestor_state_by_guid(engine->types, &stub, CKPGUID_OBJECT);
        if (obj_base != NULL) {
            obj_base->visibility_flags = visibility_to_schema_flags(ic->visibility);
        }
    }

    if (ic->legacy_attributes != NULL) {
        nmo_beobject_state_t *be = (nmo_beobject_state_t *)
            nmo_type_query_object_get_ancestor_state_by_guid(
                engine->types, &stub, CKPGUID_BEOBJECT);
        if (be != NULL) {
            st = populate_legacy_attributes_ic(sctx, ic->id, ic->legacy_attributes, be, scratch);
            if (st == NMO_OK && be->has_legacy_attributes) {
                save_flags |= CK_STATESAVE_BEOBJECTONLY;
            }
        }
    }

    if (st == NMO_OK && !ic->attributes_only &&
        (ic->has_matrix || ic->has_parent || ic->has_entity_flags)) {
        nmo_3dentity_state_t *ent = (nmo_3dentity_state_t *)
            nmo_type_query_object_get_ancestor_state_by_guid(
                engine->types, &stub, CKPGUID_3DENTITY);
        if (ent != NULL) {
            const eng_entity_t *live_ent = engine->entity_cid != 0u
                ? (const eng_entity_t *)nmo_world_get(engine->world, ic->id, engine->entity_cid)
                : NULL;
            if (live_ent != NULL && live_ent->id == ic->id && !live_ent->destroyed) {
                ent->moveable_flags = live_ent->moveable_flags;
            }
            if (ic->has_matrix) {
                memcpy(ent->world_matrix, ic->world, sizeof(ent->world_matrix));
            }
            if (ic->has_parent) {
                nmo_object_id_t mapped_parent = ic->parent != 0u
                    ? sctx->exp->map_id(sctx->exp->user, ic->parent)
                    : NMO_OBJECT_ID_NONE;
                ent->parent = nmo_ref_from_id(mapped_parent);
            }
            if (ic->has_entity_flags) {
                ent->entity_flags = ic->entity_flags &
                    ~(uint32_t)(CK_3DENTITY_PLACEVALID | CK_3DENTITY_ZORDERVALID);
            }
            if (ic->has_matrix && ic->has_parent && ic->has_entity_flags) {
                ent->has_entityndata_chunk = 1u;
                ent->has_matrix_chunk = 0u;
                ent->has_parent_chunk = 0u;
                ent->has_flags_chunk = 0u;
            } else {
                ent->has_entityndata_chunk = 0u;
                ent->has_matrix_chunk = ic->has_matrix ? 1u : 0u;
                ent->has_parent_chunk = ic->has_parent ? 1u : 0u;
                ent->has_flags_chunk = ic->has_entity_flags ? 1u : 0u;
            }
            save_flags |= CK_STATESAVE_3DENTITYONLY;
        }
    }

    if (st == NMO_OK && !ic->attributes_only && ic->has_array &&
        ser_class_id == NMO_CID_DATAARRAY) {
        st = populate_dataarray_ic(sctx, &ic->array, (nmo_dataarray_state_t *)state, scratch);
    }

    if (st == NMO_OK && !ic->attributes_only &&
        (ic->curve_mask != 0u || ic->has_curve_points)) {
        nmo_curve_state_t *curve = (nmo_curve_state_t *)
            nmo_type_query_object_get_ancestor_state_by_guid(engine->types, &stub, CKPGUID_CURVE);
        if (curve != NULL) {
            const nmo_curve_state_t *live_curve = (const nmo_curve_state_t *)
                nmo_world_get(engine->world, ic->id, NMO_CID_CURVE);
            if (live_curve != NULL) {
                curve->opened = live_curve->opened;
                curve->step_count = live_curve->step_count;
                curve->fitting_coeff = live_curve->fitting_coeff;
            }
            if ((ic->curve_mask & ENG_CURVE_OPEN) != 0u) {
                curve->opened = (uint32_t)(ic->curve_properties.opened != 0 ? 1u : 0u);
            }
            if ((ic->curve_mask & ENG_CURVE_STEPS) != 0u) {
                curve->step_count = (uint32_t)(ic->curve_properties.step_count > 0
                    ? ic->curve_properties.step_count : 0);
            }
            if ((ic->curve_mask & ENG_CURVE_FITTING) != 0u) {
                curve->fitting_coeff = ic->curve_properties.fitting_coeff;
            }
            curve->control_point_ids = NULL;
            curve->control_point_count = 0u;
            if (ic->has_curve_points && ic->curve_points.count > 0u) {
                size_t kept = 0u;
                for (size_t i = 0u; i < ic->curve_points.count; ++i) {
                    if (ic->curve_points.ids[i] != 0u &&
                        sctx->exp->map_id(sctx->exp->user, ic->curve_points.ids[i]) != 0u) {
                        kept++;
                    }
                }
                if (kept > 0u) {
                    size_t ref_bytes = 0u;
                    if (!nmo_safe_mul_size(kept, sizeof(nmo_ref_t), &ref_bytes)) {
                        st = NMO_ERR_LIMIT_EXCEEDED;
                    } else {
                        curve->control_point_ids = (nmo_ref_t *)nmo_arena_alloc(
                            scratch, ref_bytes, _Alignof(nmo_ref_t));
                        if (curve->control_point_ids == NULL) {
                            st = NMO_ERR_NOMEM;
                        } else {
                            size_t w = 0u;
                            for (size_t i = 0u; i < ic->curve_points.count; ++i) {
                                nmo_object_id_t mapped = ic->curve_points.ids[i] != 0u
                                    ? sctx->exp->map_id(sctx->exp->user, ic->curve_points.ids[i])
                                    : NMO_OBJECT_ID_NONE;
                                if (mapped != NMO_OBJECT_ID_NONE) {
                                    curve->control_point_ids[w++] = nmo_ref_from_id(mapped);
                                }
                            }
                            curve->control_point_count = (uint32_t)w;
                        }
                    }
                }
            }
            curve->has_curve_data = 1u;
            curve->has_curveonly_chunk = 1u;
            curve->has_savepoints_chunk = 0u;
            save_flags |= CK_STATESAVE_CURVEONLY;
        }
    }

    if (st == NMO_OK && !ic->attributes_only && ic->curvepoint_mask != 0u) {
        nmo_curvepoint_state_t *cp = (nmo_curvepoint_state_t *)
            nmo_type_query_object_get_ancestor_state_by_guid(
                engine->types, &stub, CKPGUID_CURVEPOINT);
        if (cp != NULL) {
            const nmo_curvepoint_state_t *live_cp = (const nmo_curvepoint_state_t *)
                nmo_world_get(engine->world, ic->id, NMO_CID_CURVEPOINT);
            if (live_cp != NULL) {
                nmo_object_id_t live_curve_eid =
                    nmo_world_ref(engine->world, ic->id, &live_cp->curve);
                nmo_object_id_t mapped_curve = live_curve_eid != 0u
                    ? sctx->exp->map_id(sctx->exp->user, live_curve_eid)
                    : NMO_OBJECT_ID_NONE;
                cp->curve = nmo_ref_from_id(mapped_curve);
                cp->tangent_mode = live_cp->tangent_mode;
                cp->tangent_in = live_cp->tangent_in;
                cp->tangent_out = live_cp->tangent_out;
                cp->linear = live_cp->linear;
                cp->bias = live_cp->bias;
                cp->tension = live_cp->tension;
                cp->continuity = live_cp->continuity;
            }
            if ((ic->curvepoint_mask & ENG_CURVEPOINT_TCB) != 0u) {
                cp->bias = ic->curvepoint_properties.bias;
                cp->tension = ic->curvepoint_properties.tension;
                cp->continuity = ic->curvepoint_properties.continuity;
            }
            if ((ic->curvepoint_mask & ENG_CURVEPOINT_LINEAR) != 0u) {
                cp->linear = ic->curvepoint_properties.linear;
            }
            if ((ic->curvepoint_mask & ENG_CURVEPOINT_LINEAR) != 0u) {
                cp->has_default_data = 1u;
                cp->defaultdata_is_modern =
                    (ic->curvepoint_mask & ENG_CURVEPOINT_TCB) != 0u ? 1u : 0u;
                cp->has_tcb_chunk = 0u;
            } else {
                cp->has_default_data = 0u;
                cp->defaultdata_is_modern = 0u;
                cp->has_tcb_chunk = 1u;
            }
            save_flags |= CK_STATESAVE_CURVEONLY;
        }
    }

    if (st == NMO_OK && !ic->attributes_only && ic->parts.count > 0u) {
        st = eng_saved_parts_export_ic(
            engine, ic->id, ser_class_id, &ic->parts, state, &save_flags, sctx->exp);
    }

    if (st == NMO_OK) {
        st = nmo_document_builder_serialize_state_chunk(
            sctx->builder, ser_class_id, state, save_flags, out_chunk);
    }

    if (type->vtable->destroy != NULL) {
        type->vtable->destroy(state, type, &dctx);
    }
    return st;
}

static const eng_ic_t *find_scene_ic(const eng_scene_t *scene, nmo_object_id_t id)
{
    int32_t idx = eng_map_get(&scene->ics.map, id);
    if (idx < 0 || (size_t)idx >= scene->ics.list.count) {
        return NULL;
    }
    const eng_ic_t *ic = &NMO_ARRAY_DATA(eng_ic_t, &scene->ics.list)[idx];
    return ic->id == id ? ic : NULL;
}

static nmo_chunk_t *take_preserved_reserved(
    preserved_reserved_entry_t *entries,
    size_t count,
    nmo_object_id_t doc_id)
{
    for (size_t i = 0u; i < count; ++i) {
        if (entries[i].doc_id == doc_id && entries[i].reserved != NULL) {
            nmo_chunk_t *chunk = entries[i].reserved;
            entries[i].reserved = NULL;
            return chunk;
        }
    }
    return NULL;
}

static nmo_status_t project_scene_state(
    eng_export_scene_ctx_t *sctx,
    const eng_scene_t *scene,
    int32_t scene_mod_idx,
    nmo_scene_state_t *dst)
{
    const nmo_engine_t *engine = sctx->engine;
    const bool is_level_scene = (scene == &engine->level_scene);

    if (engine->level_id != NMO_OBJECT_ID_NONE) {
        nmo_object_id_t mapped_level = sctx->exp->map_id(sctx->exp->user, engine->level_id);
        dst->level = nmo_ref_from_id(mapped_level);
    }

    dst->environment_settings = scene->environment_settings;
    dst->background_color = scene->background_color;
    dst->ambient_light_color = scene->ambient_color;
    dst->fog_mode = (uint32_t)scene->fog_mode;
    dst->fog_color = scene->fog_color;
    dst->fog_start = scene->fog_start;
    dst->fog_end = scene->fog_end;
    dst->fog_density = scene->fog_density;
    dst->background_texture = nmo_ref_from_id(
        scene->background_texture != 0u
            ? sctx->exp->map_id(sctx->exp->user, scene->background_texture)
            : NMO_OBJECT_ID_NONE);
    dst->starting_camera = nmo_ref_from_id(
        scene->starting_camera != 0u
            ? sctx->exp->map_id(sctx->exp->user, scene->starting_camera)
            : NMO_OBJECT_ID_NONE);

    /* Preserve any non-NULL reserved companion sub-chunks copied in Pass A. */
    preserved_reserved_entry_t *preserved = NULL;
    size_t preserved_count = 0u;
    if (dst->object_descs.count > 0u) {
        nmo_scene_object_desc_t *old_descs =
            NMO_ARRAY_DATA(nmo_scene_object_desc_t, &dst->object_descs);
        size_t non_null_reserved = 0u;
        for (size_t i = 0u; i < dst->object_descs.count; ++i) {
            if (old_descs[i].reserved != NULL) {
                non_null_reserved++;
            }
        }
        if (non_null_reserved > 0u) {
            preserved = (preserved_reserved_entry_t *)eng_storage_calloc(
                engine->host_allocator, non_null_reserved, sizeof(*preserved));
            if (preserved == NULL) {
                return NMO_ERR_NOMEM;
            }
            for (size_t i = 0u; i < dst->object_descs.count; ++i) {
                if (old_descs[i].reserved != NULL) {
                    preserved[preserved_count++] = (preserved_reserved_entry_t){
                        .doc_id = nmo_ref_runtime_id(&old_descs[i].ref),
                        .reserved = old_descs[i].reserved,
                    };
                    old_descs[i].reserved = NULL;
                }
            }
        }
    }

    const eng_scene_member_t *members = NMO_ARRAY_DATA(eng_scene_member_t, &scene->members);
    size_t out_count = 0u;
    for (size_t i = 0u; i < scene->members.count; ++i) {
        if (members[i].id != 0u &&
            sctx->exp->map_id(sctx->exp->user, members[i].id) != NMO_OBJECT_ID_NONE) {
            out_count++;
        }
    }

    nmo_array_clear(&dst->object_descs);
    nmo_status_t st = nmo_array_resize(&dst->object_descs, out_count);
    if (st == NMO_OK && out_count > 0u) {
        nmo_scene_object_desc_t *out_descs =
            NMO_ARRAY_DATA(nmo_scene_object_desc_t, &dst->object_descs);
        memset(out_descs, 0, out_count * sizeof(*out_descs));

        size_t write_idx = 0u;
        for (size_t i = 0u; i < scene->members.count; ++i) {
            const eng_scene_member_t *m = &members[i];
            nmo_object_id_t doc_id =
                m->id != 0u ? sctx->exp->map_id(sctx->exp->user, m->id) : NMO_OBJECT_ID_NONE;
            if (doc_id == NMO_OBJECT_ID_NONE) {
                continue;
            }

            nmo_chunk_t *ic_chunk = NULL;
            const eng_ic_t *ic = find_scene_ic(scene, m->id);
            if (ic != NULL && !ic->from_file) {
                st = serialize_live_ic(sctx, ic, &ic_chunk);
            } else if (m->file_ic != NULL) {
                st = clone_and_remap_source_chunk(sctx, m->file_ic, scene_mod_idx, &ic_chunk);
            } else if (m->had_file_ic && is_level_scene) {
                const nmo_chunk_t *src_ic = find_level_source_ic(sctx, m->id, &st);
                if (st == NMO_OK && src_ic != NULL) {
                    st = clone_and_remap_source_chunk(
                        sctx, src_ic, sctx->level_src_mod_index, &ic_chunk);
                } else if (st == NMO_OK && ic != NULL) {
                    st = serialize_live_ic(sctx, ic, &ic_chunk);
                }
            } else if (ic != NULL) {
                st = serialize_live_ic(sctx, ic, &ic_chunk);
            }
            if (st != NMO_OK) {
                break;
            }

            out_descs[write_idx++] = (nmo_scene_object_desc_t){
                .ref = nmo_ref_from_id(doc_id),
                .initial_value = ic_chunk,
                .reserved = take_preserved_reserved(preserved, preserved_count, doc_id),
                .flags = m->flags & ~(uint32_t)CK_SCENEOBJECT_INTERNAL_IC,
            };
        }
    }

    for (size_t i = 0u; i < preserved_count; ++i) {
        if (preserved[i].reserved != NULL) {
            nmo_chunk_destroy(preserved[i].reserved);
        }
    }
    eng_storage_free(engine->host_allocator, preserved);
    return st;
}

static bool doc_id_in_ref_list(const nmo_ref_t *refs, size_t count, nmo_object_id_t doc_id)
{
    for (size_t i = 0u; i < count; ++i) {
        if (nmo_ref_runtime_id(&refs[i]) == doc_id) {
            return true;
        }
    }
    return false;
}

static bool is_live_scene_doc_id(
    const eng_export_scene_ctx_t *sctx,
    nmo_object_id_t doc_id)
{
    const nmo_engine_t *engine = sctx->engine;
    if (engine->has_level_scene && engine->level_scene.id != 0u &&
        sctx->exp->map_id(sctx->exp->user, engine->level_scene.id) == doc_id) {
        return true;
    }
    const eng_scene_t *add = NMO_ARRAY_DATA(eng_scene_t, &engine->additional_scenes);
    for (size_t i = 0u; i < engine->additional_scenes.count; ++i) {
        if (add[i].id != 0u && sctx->exp->map_id(sctx->exp->user, add[i].id) == doc_id) {
            return true;
        }
    }
    return false;
}

static nmo_status_t project_level_state(
    eng_export_scene_ctx_t *sctx,
    nmo_object_id_t level_engine_id,
    nmo_level_state_t *dst)
{
    const nmo_engine_t *engine = sctx->engine;
    if (!engine->has_level_scene || level_engine_id != engine->level_id) {
        return NMO_OK;
    }

    const nmo_object_id_t mapped_level_scene = engine->level_scene.id != 0u
        ? sctx->exp->map_id(sctx->exp->user, engine->level_scene.id)
        : NMO_OBJECT_ID_NONE;
    const nmo_object_id_t live_current = eng_current_scene_id(engine);
    const nmo_object_id_t mapped_current_scene = live_current != 0u
        ? sctx->exp->map_id(sctx->exp->user, live_current)
        : NMO_OBJECT_ID_NONE;

    dst->level_scene = nmo_ref_from_id(mapped_level_scene);
    dst->current_scene = nmo_ref_from_id(mapped_current_scene);

    /* Preserve original scene_ids order for live scenes, then append any new live scenes. */
    size_t kept = 0u;
    nmo_ref_t *existing = NMO_ARRAY_DATA(nmo_ref_t, &dst->scene_ids);
    for (size_t i = 0u; i < dst->scene_ids.count; ++i) {
        nmo_object_id_t doc_id = nmo_ref_runtime_id(&existing[i]);
        if (doc_id != NMO_OBJECT_ID_NONE && is_live_scene_doc_id(sctx, doc_id) &&
            !doc_id_in_ref_list(existing, kept, doc_id)) {
            existing[kept++] = nmo_ref_from_id(doc_id);
        }
    }
    dst->scene_ids.count = kept;

    if (mapped_level_scene != NMO_OBJECT_ID_NONE &&
        !doc_id_in_ref_list(NMO_ARRAY_DATA(nmo_ref_t, &dst->scene_ids),
                            dst->scene_ids.count, mapped_level_scene)) {
        nmo_ref_t *slot = NULL;
        nmo_status_t st = nmo_array_extend(&dst->scene_ids, 1u, (void **)&slot);
        if (st != NMO_OK) {
            return st;
        }
        *slot = nmo_ref_from_id(mapped_level_scene);
    }

    const eng_scene_t *add = NMO_ARRAY_DATA(eng_scene_t, &engine->additional_scenes);
    for (size_t i = 0u; i < engine->additional_scenes.count; ++i) {
        if (add[i].id == 0u || add[i].id == engine->level_scene.id) {
            continue;
        }
        nmo_object_id_t doc_id = sctx->exp->map_id(sctx->exp->user, add[i].id);
        if (doc_id == NMO_OBJECT_ID_NONE ||
            doc_id_in_ref_list(NMO_ARRAY_DATA(nmo_ref_t, &dst->scene_ids),
                               dst->scene_ids.count, doc_id)) {
            continue;
        }
        nmo_ref_t *slot = NULL;
        nmo_status_t st = nmo_array_extend(&dst->scene_ids, 1u, (void **)&slot);
        if (st != NMO_OK) {
            return st;
        }
        *slot = nmo_ref_from_id(doc_id);
    }

    /* Reconcile inactive manager GUIDs with live registered manager activity while
       preserving unknown external Virtools manager GUIDs carried from the source file. */
    const eng_manager_t *mgrs = NMO_ARRAY_DATA(eng_manager_t, &engine->managers);
    if (dst->inactive_manager_guids.count > 0u) {
        nmo_guid_t *guids = NMO_ARRAY_DATA(nmo_guid_t, &dst->inactive_manager_guids);
        size_t kept_inactive = 0u;
        for (size_t i = 0u; i < dst->inactive_manager_guids.count; ++i) {
            bool active_registered = false;
            for (size_t m = 0u; m < engine->managers.count; ++m) {
                if (mgrs[m].desc != NULL && nmo_guid_equals(mgrs[m].desc->guid, guids[i])) {
                    if (mgrs[m].active) {
                        active_registered = true;
                        break;
                    }
                }
            }
            if (!active_registered) {
                guids[kept_inactive++] = guids[i];
            }
        }
        dst->inactive_manager_guids.count = kept_inactive;
    }
    for (size_t i = 0u; i < engine->managers.count; ++i) {
        if (mgrs[i].active || mgrs[i].desc == NULL || nmo_guid_is_null(mgrs[i].desc->guid)) {
            continue;
        }
        bool present = false;
        const nmo_guid_t *guids = NMO_ARRAY_DATA(nmo_guid_t, &dst->inactive_manager_guids);
        for (size_t k = 0u; k < dst->inactive_manager_guids.count; ++k) {
            if (nmo_guid_equals(guids[k], mgrs[i].desc->guid)) {
                present = true;
                break;
            }
        }
        if (!present) {
            nmo_guid_t *slot = NULL;
            nmo_status_t st = nmo_array_extend(
                &dst->inactive_manager_guids, 1u, (void **)&slot);
            if (st != NMO_OK) {
                return st;
            }
            *slot = mgrs[i].desc->guid;
        }
    }
    if (dst->inactive_manager_guids.count > 0u) {
        dst->has_inactive_manager_section = 1u;
    }

    /* Rebuild embedded level_scene_chunk from live engine->level_scene via nmo_level_scene_set. */
    if (dst->level_scene_chunk != NULL &&
        ((dst->level_scene_chunk->chunk_options & NMO_CHUNK_OPTION_FILE) == 0u ||
         dst->level_scene_chunk->data_version < 8u)) {
        dst->level_scene_chunk = NULL;
    }
    nmo_scene_state_t level_scene_state;
    memset(&level_scene_state, 0, sizeof(level_scene_state));
    nmo_status_t st = nmo_scene_vtable.create(&level_scene_state, NULL, NULL);
    if (st != NMO_OK) {
        return st;
    }
    if (engine->level_scene.id != 0u && nmo_world_has(engine->world, engine->level_scene.id)) {
        st = eng_export_project_kernel_sidecars(
            engine, engine->level_scene.id, NMO_CID_SCENE, &level_scene_state, sctx->exp);
    }
    if (st == NMO_OK) {
        int32_t ls_mod_idx = engine->level_scene.id != 0u
            ? module_index_of(engine, engine->level_scene.id)
            : module_index_of(engine, engine->level_id);
        st = project_scene_state(sctx, &engine->level_scene, ls_mod_idx, &level_scene_state);
    }
    if (st == NMO_OK) {
        st = nmo_level_scene_set(dst, sctx->exp->arena, &level_scene_state);
    }
    nmo_scene_vtable.destroy(&level_scene_state, NULL, NULL);
    return st;
}

nmo_status_t eng_export_scene_init(
    const nmo_engine_t *engine,
    nmo_document_builder_t *builder,
    const eng_export_context_t *exp,
    const eng_export_module_remap_t *module_remaps,
    size_t module_count,
    const nmo_id_remap_t *engine_to_export_remap,
    eng_export_scene_ctx_t *out_ctx)
{
    if (engine == NULL || builder == NULL || exp == NULL || out_ctx == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    memset(out_ctx, 0, sizeof(*out_ctx));
    out_ctx->engine = engine;
    out_ctx->builder = builder;
    out_ctx->exp = exp;
    out_ctx->module_remaps = module_remaps;
    out_ctx->module_count = module_count;
    out_ctx->engine_to_export_remap = engine_to_export_remap;
    out_ctx->level_src_ic_map.allocator = engine->host_allocator;
    out_ctx->level_src_mod_index = -1;
    return NMO_OK;
}

void eng_export_scene_dispose(eng_export_scene_ctx_t *sctx)
{
    if (sctx == NULL) {
        return;
    }
    eng_map_release(&sctx->level_src_ic_map);
    if (sctx->level_src_arena != NULL) {
        nmo_arena_destroy(sctx->level_src_arena);
    }
    if (sctx->scratch != NULL) {
        nmo_arena_destroy(sctx->scratch);
    }
    memset(sctx, 0, sizeof(*sctx));
}

nmo_status_t eng_export_project_scene_object(
    eng_export_scene_ctx_t *sctx,
    nmo_object_id_t engine_id,
    nmo_class_id_t class_id,
    int32_t module_index,
    void *exported_state)
{
    if (sctx == NULL || exported_state == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (class_id == NMO_CID_SCENE) {
        const eng_scene_t *live_scene = eng_find_scene(sctx->engine, engine_id);
        if (live_scene == NULL) {
            return NMO_OK;
        }
        return project_scene_state(
            sctx, live_scene, module_index, (nmo_scene_state_t *)exported_state);
    }
    if (class_id == NMO_CID_LEVEL) {
        return project_level_state(sctx, engine_id, (nmo_level_state_t *)exported_state);
    }
    return NMO_OK;
}

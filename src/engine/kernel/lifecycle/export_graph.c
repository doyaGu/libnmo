/**
 * @file kernel/lifecycle/export_graph.c
 * @brief Read-only projection of live engine behavior graphs (CKBehavior,
 *        CKBehaviorIO, CKBehaviorLink, CKParameterIn/Out/Local, and
 *        CKParameterOperation) for engine document export.
 */

#include "export_internal.h"

#include "core/nmo_utils.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_id_remap.h"
#include "format/nmo_interface_chunk.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_behaviorio_schemas.h"
#include "object/builtin/nmo_behaviorlink_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_object_repository.h"

#include <limits.h>
#include <stdalign.h>
#include <string.h>

#define GRAPH_SCRATCH_ARENA_BLOCK 8192u
#define GRAPH_CHUNK_ID_SEQ_MARKER 0xFFFFFFFFu

typedef nmo_object_id_t (*graph_index_resolver_fn)(
    const nmo_engine_t *engine,
    const eng_export_context_t *exp,
    int32_t index);

typedef struct graph_iface_lookup {
    const nmo_object_repository_t *repo;
    bool prefer_runtime_ids;
} graph_iface_lookup_t;

typedef struct graph_runtime_id_map {
    const nmo_engine_t *engine;
    const eng_export_context_t *exp;
    const eng_module_t *source_module;
} graph_runtime_id_map_t;

static int16_t clamp_delay_i16(int32_t value)
{
    if (value < INT16_MIN) {
        return INT16_MIN;
    }
    if (value > INT16_MAX) {
        return INT16_MAX;
    }
    return (int16_t)value;
}

static bool is_exported_engine_id(
    const nmo_engine_t *engine,
    const eng_map_t *engine_to_export,
    nmo_object_id_t eid)
{
    if (eid == 0u || eng_destroyed(engine, eid)) {
        return false;
    }
    if (engine_to_export == NULL) {
        return true;
    }
    return eng_map_get(engine_to_export, eid) > 0;
}

static nmo_arena_t *ensure_graph_scratch(eng_export_graph_ctx_t *gctx)
{
    if (gctx->scratch == NULL) {
        gctx->scratch = nmo_arena_create(
            gctx->engine->host_allocator, GRAPH_SCRATCH_ARENA_BLOCK);
    } else {
        nmo_arena_reset(gctx->scratch);
    }
    return gctx->scratch;
}

static nmo_object_id_t resolve_node_doc_id(
    const nmo_engine_t *engine,
    const eng_export_context_t *exp,
    int32_t node_idx)
{
    if (node_idx < 0 || (size_t)node_idx >= engine->nodes.count) {
        return NMO_OBJECT_ID_NONE;
    }
    const nmo_object_id_t eid = NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node_idx].id;
    if (eid == 0u || eng_destroyed(engine, eid)) {
        return NMO_OBJECT_ID_NONE;
    }
    return exp->map_id(exp->user, eid);
}

static nmo_object_id_t resolve_io_doc_id(
    const nmo_engine_t *engine,
    const eng_export_context_t *exp,
    int32_t io_idx)
{
    if (io_idx < 0 || (size_t)io_idx >= engine->ios.count) {
        return NMO_OBJECT_ID_NONE;
    }
    const nmo_object_id_t eid = NMO_ARRAY_DATA(eng_io_t, &engine->ios)[io_idx].id;
    if (eid == 0u || eng_destroyed(engine, eid)) {
        return NMO_OBJECT_ID_NONE;
    }
    return exp->map_id(exp->user, eid);
}

static nmo_object_id_t resolve_param_doc_id(
    const nmo_engine_t *engine,
    const eng_export_context_t *exp,
    int32_t param_idx)
{
    if (param_idx < 0 || (size_t)param_idx >= engine->params.count) {
        return NMO_OBJECT_ID_NONE;
    }
    const nmo_object_id_t eid = NMO_ARRAY_DATA(eng_param_t, &engine->params)[param_idx].id;
    if (eid == 0u || eng_destroyed(engine, eid)) {
        return NMO_OBJECT_ID_NONE;
    }
    return exp->map_id(exp->user, eid);
}

static nmo_object_id_t resolve_op_doc_id(
    const nmo_engine_t *engine,
    const eng_export_context_t *exp,
    int32_t op_idx)
{
    if (op_idx < 0 || (size_t)op_idx >= engine->operations.count) {
        return NMO_OBJECT_ID_NONE;
    }
    const nmo_object_id_t eid = NMO_ARRAY_DATA(eng_operation_t, &engine->operations)[op_idx].id;
    if (eid == 0u || eng_destroyed(engine, eid)) {
        return NMO_OBJECT_ID_NONE;
    }
    return exp->map_id(exp->user, eid);
}

static nmo_status_t project_positional_ref_array(
    const nmo_engine_t *engine,
    const eng_export_context_t *exp,
    uint32_t first,
    uint32_t count,
    graph_index_resolver_fn resolver,
    nmo_array_t *dst_array)
{
    nmo_array_clear(dst_array);
    if (count == 0u) {
        return NMO_OK;
    }
    const size_t avail = first < engine->indexes.count ? (engine->indexes.count - first) : 0u;
    const size_t limit = (size_t)count <= avail ? (size_t)count : avail;
    nmo_status_t st = nmo_array_reserve(dst_array, limit);
    if (st != NMO_OK) {
        return st;
    }
    const int32_t *indexes = NMO_ARRAY_DATA(int32_t, &engine->indexes);
    for (size_t i = 0u; i < limit; ++i) {
        const nmo_object_id_t mapped = resolver(engine, exp, indexes[first + i]);
        st = nmo_behavior_ref_array_append(dst_array, mapped, NULL);
        if (st != NMO_OK) {
            return st;
        }
    }
    return NMO_OK;
}

static const nmo_object_t *iface_find_behavior_obj(
    const graph_iface_lookup_t *lookup,
    nmo_object_id_t id)
{
    if (id == NMO_OBJECT_ID_NONE || lookup == NULL || lookup->repo == NULL) {
        return NULL;
    }
    const nmo_object_t *obj = lookup->prefer_runtime_ids
        ? nmo_object_repository_read_by_id(lookup->repo, id)
        : nmo_object_repository_find_by_file_id(lookup->repo, id);
    if (obj == NULL) {
        obj = lookup->prefer_runtime_ids
            ? nmo_object_repository_find_by_file_id(lookup->repo, id)
            : nmo_object_repository_read_by_id(lookup->repo, id);
    }
    return (obj != NULL && obj->class_id == NMO_CID_BEHAVIOR) ? obj : NULL;
}

static bool iface_is_known_cb(nmo_object_id_t id, void *user)
{
    if (id == NMO_OBJECT_ID_NONE) {
        return false;
    }
    const graph_iface_lookup_t *lookup = (const graph_iface_lookup_t *)user;
    if (lookup == NULL || lookup->repo == NULL) {
        return true;
    }
    return iface_find_behavior_obj(lookup, id) != NULL;
}

static bool iface_is_script_cb(nmo_object_id_t id, void *user)
{
    if (id == NMO_OBJECT_ID_NONE) {
        return true;
    }
    const graph_iface_lookup_t *lookup = (const graph_iface_lookup_t *)user;
    const nmo_object_t *obj = iface_find_behavior_obj(lookup, id);
    if (obj == NULL) {
        return true;
    }
    const nmo_behavior_state_t *st = (const nmo_behavior_state_t *)nmo_object_read_state(obj);
    return st == NULL || (st->flags & CKBEHAVIOR_SCRIPT) != 0u;
}

static bool iface_is_building_block_cb(nmo_object_id_t id, void *user)
{
    if (id == NMO_OBJECT_ID_NONE) {
        return false;
    }
    const graph_iface_lookup_t *lookup = (const graph_iface_lookup_t *)user;
    const nmo_object_t *obj = iface_find_behavior_obj(lookup, id);
    if (obj == NULL) {
        return false;
    }
    const nmo_behavior_state_t *st = (const nmo_behavior_state_t *)nmo_object_read_state(obj);
    return st != NULL && (st->flags & CKBEHAVIOR_BUILDINGBLOCK) != 0u;
}

static bool iface_script_id_matches_source(
    const nmo_interface_data_t *data,
    const nmo_object_t *obj,
    bool prefer_runtime_ids)
{
    if (data == NULL || obj == NULL || data->script.behavior_id == NMO_OBJECT_ID_NONE) {
        return false;
    }
    if (prefer_runtime_ids) {
        return data->script.behavior_id == obj->id;
    }
    if (obj->file_id != NMO_OBJECT_ID_NONE) {
        return data->script.behavior_id == obj->file_id;
    }
    return data->script.behavior_id == obj->id;
}

static nmo_object_id_t map_raw_interface_id(nmo_object_id_t id, void *user)
{
    const nmo_id_remap_t *remap = (const nmo_id_remap_t *)user;
    if (id == NMO_OBJECT_ID_NONE || id == NMO_OBJECT_ID_INVALID || remap == NULL) {
        return NMO_OBJECT_ID_NONE;
    }
    nmo_object_id_t mapped = NMO_OBJECT_ID_NONE;
    return nmo_id_remap_lookup_id(remap, id, &mapped) == NMO_OK ? mapped : NMO_OBJECT_ID_NONE;
}

static nmo_object_id_t map_runtime_interface_id(nmo_object_id_t id, void *user)
{
    const graph_runtime_id_map_t *ctx = (const graph_runtime_id_map_t *)user;
    if (ctx == NULL || id == NMO_OBJECT_ID_NONE || id == NMO_OBJECT_ID_INVALID) {
        return NMO_OBJECT_ID_NONE;
    }
    nmo_object_id_t eid = id;
    if (ctx->source_module != NULL) {
        eid = eng_export_resolve_module_local_id(ctx->engine, ctx->source_module, id);
    }
    if (eid == NMO_OBJECT_ID_NONE || eng_destroyed(ctx->engine, eid)) {
        return NMO_OBJECT_ID_NONE;
    }
    return ctx->exp->map_id(ctx->exp->user, eid);
}

static void clear_behavior_interface(nmo_behavior_state_t *dst)
{
    if (dst->interface_chunk != NULL) {
        nmo_chunk_destroy(dst->interface_chunk);
        dst->interface_chunk = NULL;
    }
    dst->interface_data = NULL;
    dst->has_interface = false;
    dst->interface_ids_are_runtime = false;
}

static nmo_status_t record_runtime_chunk_id(
    nmo_object_id_t raw,
    const graph_runtime_id_map_t *map_ctx,
    nmo_id_remap_t *remap)
{
    if (raw == NMO_OBJECT_ID_NONE || raw == NMO_OBJECT_ID_INVALID) {
        return NMO_OK;
    }
    nmo_object_id_t existing = NMO_OBJECT_ID_NONE;
    if (nmo_id_remap_lookup_id(remap, raw, &existing) == NMO_OK) {
        return NMO_OK;
    }
    const nmo_object_id_t mapped = map_runtime_interface_id(raw, (void *)map_ctx);
    if (mapped == NMO_OBJECT_ID_NONE) {
        return NMO_OK;
    }
    return nmo_id_remap_add(remap, raw, mapped);
}

static nmo_status_t remap_runtime_interface_chunk(
    eng_export_graph_ctx_t *gctx,
    const eng_export_graph_source_t *src,
    nmo_behavior_state_t *dst)
{
    nmo_chunk_t *chunk = dst->interface_chunk;
    nmo_arena_t *scratch = ensure_graph_scratch(gctx);
    if (scratch == NULL) {
        return NMO_ERR_NOMEM;
    }
    nmo_id_remap_t *remap = nmo_id_remap_create(scratch);
    if (remap == NULL) {
        return NMO_ERR_NOMEM;
    }
    const graph_runtime_id_map_t map_ctx = {
        .engine = gctx->engine,
        .exp = gctx->exp,
        .source_module = src->from_doc_state ? src->source_module : NULL,
    };
    const uint32_t *data = (const uint32_t *)chunk->data.data;
    const uint32_t *ids = (const uint32_t *)chunk->ids.data;
    for (size_t i = 0u; i < chunk->ids.count; ++i) {
        const uint32_t entry = ids[i];
        if (entry == GRAPH_CHUNK_ID_SEQ_MARKER) {
            if (i + 1u >= chunk->ids.count) {
                return NMO_ERR_CORRUPT;
            }
            const size_t seq_pos = (size_t)ids[++i];
            if (seq_pos >= chunk->data.count) {
                return NMO_ERR_CORRUPT;
            }
            const uint32_t seq_count = data[seq_pos];
            const size_t seq_start = seq_pos + 1u;
            if ((size_t)seq_count > chunk->data.count - seq_start) {
                return NMO_ERR_CORRUPT;
            }
            for (uint32_t k = 0u; k < seq_count; ++k) {
                NMO_RETURN_IF_ERROR(record_runtime_chunk_id(
                    (nmo_object_id_t)data[seq_start + k], &map_ctx, remap));
            }
            continue;
        }
        if ((size_t)entry >= chunk->data.count) {
            return NMO_ERR_CORRUPT;
        }
        NMO_RETURN_IF_ERROR(record_runtime_chunk_id(
            (nmo_object_id_t)data[entry], &map_ctx, remap));
    }

    NMO_RETURN_IF_ERROR(nmo_chunk_remap_object_ids_or(
        chunk, remap, NMO_OBJECT_ID_INVALID, scratch));
    nmo_chunk_set_file_context(chunk, NULL);
    dst->has_interface = true;
    dst->interface_ids_are_runtime = true;
    return NMO_OK;
}

static nmo_status_t try_parse_source_interface_chunk(
    eng_export_graph_ctx_t *gctx,
    const eng_export_graph_source_t *src,
    nmo_behavior_state_t *dst,
    bool *out_handled)
{
    *out_handled = false;
    if (!src->from_doc_state || src->source_module == NULL ||
        src->source_module->repo == NULL || src->source_obj == NULL) {
        return NMO_OK;
    }

    nmo_arena_t *scratch = ensure_graph_scratch(gctx);
    if (scratch == NULL) {
        return NMO_ERR_NOMEM;
    }

    const nmo_behavior_state_t *src_beh =
        (const nmo_behavior_state_t *)nmo_object_read_state(src->source_obj);
    const nmo_chunk_file_context_t *src_file_ctx =
        (src_beh != NULL && src_beh->interface_chunk != NULL)
            ? nmo_chunk_get_file_context(src_beh->interface_chunk)
            : NULL;

    nmo_chunk_t *chunk = dst->interface_chunk;
    const uint32_t saved_opts = chunk->chunk_options;

    graph_iface_lookup_t lookup = {
        .repo = src->source_module->repo,
        .prefer_runtime_ids = (src_file_ctx != NULL) || dst->interface_ids_are_runtime,
    };
    const nmo_interface_parse_ctx_t pctx = {
        .is_building_block = iface_is_building_block_cb,
        .is_script = iface_is_script_cb,
        .is_known = iface_is_known_cb,
        .user_data = &lookup,
    };

    nmo_interface_data_t parsed;
    memset(&parsed, 0, sizeof(parsed));
    if (src_file_ctx != NULL) {
        nmo_chunk_set_file_context(chunk, src_file_ctx);
    }
    nmo_status_t st = nmo_interface_chunk_parse(chunk, scratch, &pctx, &parsed);
    if (st == NMO_OK &&
        !iface_script_id_matches_source(&parsed, src->source_obj, lookup.prefer_runtime_ids)) {
        st = NMO_ERR_INVALID_FORMAT;
    }

    if (st != NMO_OK && st != NMO_ERR_NOMEM &&
        !dst->interface_ids_are_runtime && src_file_ctx != NULL) {
        nmo_chunk_set_file_context(chunk, NULL);
        chunk->chunk_options = saved_opts;
        nmo_arena_reset(scratch);
        memset(&parsed, 0, sizeof(parsed));
        lookup.prefer_runtime_ids = false;
        st = nmo_interface_chunk_parse(chunk, scratch, &pctx, &parsed);
        if (st == NMO_OK &&
            !iface_script_id_matches_source(&parsed, src->source_obj, false)) {
            st = NMO_ERR_INVALID_FORMAT;
        }
    }

    nmo_chunk_set_file_context(chunk, NULL);
    chunk->chunk_options = saved_opts;
    if (st == NMO_ERR_NOMEM) {
        return st;
    }
    if (st != NMO_OK) {
        return NMO_OK;
    }

    nmo_interface_data_t *dst_data = NULL;
    NMO_RETURN_IF_ERROR(nmo_interface_data_copy(gctx->exp->arena, &dst_data, &parsed));
    if (lookup.prefer_runtime_ids) {
        const graph_runtime_id_map_t map_ctx = {
            .engine = gctx->engine,
            .exp = gctx->exp,
            .source_module = src->source_module,
        };
        nmo_interface_data_map_ids(dst_data, map_runtime_interface_id, (void *)&map_ctx);
    } else if (!src->module_identity_preserved) {
        if (src->module_object_id_remap == NULL) {
            clear_behavior_interface(dst);
            *out_handled = true;
            return NMO_OK;
        }
        nmo_interface_data_map_ids(
            dst_data, map_raw_interface_id, (void *)src->module_object_id_remap);
    }

    if (dst_data->script.behavior_id != src->document_id) {
        clear_behavior_interface(dst);
        *out_handled = true;
        return NMO_OK;
    }

    nmo_chunk_destroy(dst->interface_chunk);
    dst->interface_chunk = NULL;
    dst->interface_data = dst_data;
    dst->interface_ids_are_runtime = true;
    dst->has_interface = true;
    *out_handled = true;
    return NMO_OK;
}

static nmo_status_t reconcile_behavior_interface(
    eng_export_graph_ctx_t *gctx,
    const eng_export_graph_source_t *src,
    nmo_behavior_state_t *dst)
{
    if (dst->interface_data != NULL) {
        if (!dst->interface_ids_are_runtime) {
            if (!src->from_doc_state) {
                clear_behavior_interface(dst);
                return NMO_OK;
            }
            if (!src->module_identity_preserved) {
                if (src->module_object_id_remap == NULL) {
                    clear_behavior_interface(dst);
                    return NMO_OK;
                }
                nmo_interface_data_map_ids(
                    dst->interface_data,
                    map_raw_interface_id,
                    (void *)src->module_object_id_remap);
            }
            dst->interface_ids_are_runtime = true;
        }
        if (dst->interface_data->script.behavior_id != src->document_id) {
            clear_behavior_interface(dst);
            return NMO_OK;
        }
        if (dst->interface_chunk != NULL) {
            nmo_chunk_destroy(dst->interface_chunk);
            dst->interface_chunk = NULL;
        }
        dst->has_interface = true;
        return NMO_OK;
    }

    if (dst->interface_chunk == NULL || dst->interface_chunk->data.count == 0u) {
        return NMO_OK;
    }

    if (dst->interface_ids_are_runtime && dst->interface_chunk->ids.count > 0u) {
        return remap_runtime_interface_chunk(gctx, src, dst);
    }

    if (!dst->interface_ids_are_runtime &&
        src->from_doc_state && src->module_identity_preserved) {
        return NMO_OK;
    }

    if (src->from_doc_state) {
        bool handled = false;
        NMO_RETURN_IF_ERROR(try_parse_source_interface_chunk(gctx, src, dst, &handled));
        if (handled) {
            return NMO_OK;
        }
        gctx->unremappable_interface_chunks++;
    }

    clear_behavior_interface(dst);
    return NMO_OK;
}

static nmo_status_t project_behavior(
    eng_export_graph_ctx_t *gctx,
    nmo_object_id_t engine_id,
    const eng_export_graph_source_t *src,
    nmo_behavior_state_t *dst)
{
    const nmo_engine_t *engine = gctx->engine;
    const eng_export_context_t *exp = gctx->exp;

    NMO_RETURN_IF_ERROR(reconcile_behavior_interface(gctx, src, dst));

    const int32_t node_idx = eng_map_get(&engine->node_map, engine_id);
    if (node_idx < 0 || (size_t)node_idx >= engine->nodes.count) {
        return NMO_OK;
    }

    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node_idx];
    if (gctx->keep_runtime_flags) {
        dst->runtime_flags = eng_node_flags(engine, node) & ENG_EXPORT_BEHAVIOR_SERIALIZED_RUNTIME_FLAGS;
        dst->flags = eng_node_flags(engine, node) &
            ~(ENG_EXPORT_BEHAVIOR_SERIALIZED_RUNTIME_FLAGS |
              ENG_EXPORT_BEHAVIOR_INTERNAL_FLAGS);
    } else {
        dst->runtime_flags = 0u;
        dst->flags = eng_node_flags(engine, node) &
            ~(ENG_EXPORT_BEHAVIOR_RUNTIME_FLAGS | ENG_EXPORT_BEHAVIOR_INTERNAL_FLAGS);
    }
    dst->priority = node->priority;
    dst->compatible_class_id = (int32_t)node->compatible_class_id;
    const bool is_bb = (dst->flags & CKBEHAVIOR_BUILDINGBLOCK) != 0u;
    if ((dst->flags & CKBEHAVIOR_SCRIPT) != 0u) {
        dst->behavior_type = CKBEHAVIORTYPE_SCRIPT;
    } else {
        dst->behavior_type = is_bb ? CKBEHAVIORTYPE_BASE : CKBEHAVIORTYPE_BEHAVIOR;
    }

    const nmo_object_id_t mapped_owner =
        node->owner != 0u && !eng_destroyed(engine, node->owner)
            ? exp->map_id(exp->user, node->owner)
            : NMO_OBJECT_ID_NONE;
    nmo_behavior_set_owner_id(dst, mapped_owner);

    if (is_bb) {
        if (!nmo_guid_is_null(node->prototype)) {
            dst->block_guid = node->prototype;
        }
        dst->block_version = node->version;
    }

    const nmo_object_id_t mapped_target = resolve_param_doc_id(engine, exp, node->target);
    nmo_behavior_set_target_parameter_id(dst, mapped_target);

    NMO_RETURN_IF_ERROR(project_positional_ref_array(
        engine, exp, node->first_input, node->input_count,
        resolve_io_doc_id, &dst->inputs));
    NMO_RETURN_IF_ERROR(project_positional_ref_array(
        engine, exp, node->first_output, node->output_count,
        resolve_io_doc_id, &dst->outputs));
    NMO_RETURN_IF_ERROR(project_positional_ref_array(
        engine, exp, node->first_pin, node->pin_count,
        resolve_param_doc_id, &dst->in_parameters));
    NMO_RETURN_IF_ERROR(project_positional_ref_array(
        engine, exp, node->first_pout, node->pout_count,
        resolve_param_doc_id, &dst->out_parameters));
    NMO_RETURN_IF_ERROR(project_positional_ref_array(
        engine, exp, node->first_local, node->local_count,
        resolve_param_doc_id, &dst->local_parameters));

    if (is_bb) {
        nmo_array_clear(&dst->sub_behaviors);
        nmo_array_clear(&dst->sub_behavior_links);
        nmo_array_clear(&dst->operations);
        return NMO_OK;
    }

    nmo_array_clear(&dst->sub_behaviors);
    if (node->child_count > 0u && node->first_child < engine->indexes.count) {
        const size_t avail = engine->indexes.count - node->first_child;
        const size_t limit =
            (size_t)node->child_count <= avail ? (size_t)node->child_count : avail;
        NMO_RETURN_IF_ERROR(nmo_array_reserve(&dst->sub_behaviors, limit));
        const int32_t *indexes = NMO_ARRAY_DATA(int32_t, &engine->indexes);
        for (size_t i = 0u; i < limit; ++i) {
            const nmo_object_id_t mapped =
                resolve_node_doc_id(engine, exp, indexes[node->first_child + i]);
            if (mapped != NMO_OBJECT_ID_NONE) {
                NMO_RETURN_IF_ERROR(
                    nmo_behavior_ref_array_append(&dst->sub_behaviors, mapped, NULL));
            }
        }
    }

    nmo_array_clear(&dst->sub_behavior_links);
    if (node->link_count > 0u && node->first_link < engine->links.count) {
        const size_t avail = engine->links.count - node->first_link;
        const size_t limit =
            (size_t)node->link_count <= avail ? (size_t)node->link_count : avail;
        NMO_RETURN_IF_ERROR(nmo_array_reserve(&dst->sub_behavior_links, limit));
        const eng_link_t *links = NMO_ARRAY_DATA(eng_link_t, &engine->links);
        for (size_t i = 0u; i < limit; ++i) {
            const nmo_object_id_t lid = links[node->first_link + i].id;
            if (lid == 0u || eng_destroyed(engine, lid)) {
                continue;
            }
            const nmo_object_id_t mapped = exp->map_id(exp->user, lid);
            if (mapped != NMO_OBJECT_ID_NONE) {
                NMO_RETURN_IF_ERROR(
                    nmo_behavior_ref_array_append(&dst->sub_behavior_links, mapped, NULL));
            }
        }
    }

    /* Operations were remapped by Pass A; drop any destroyed/excluded slots. */
    for (size_t i = 0u; i < dst->operations.count;) {
        nmo_behavior_ref_t *ops = NMO_ARRAY_DATA(nmo_behavior_ref_t, &dst->operations);
        if (nmo_behavior_ref_runtime_id(&ops[i]) == NMO_OBJECT_ID_NONE) {
            NMO_RETURN_IF_ERROR(nmo_array_remove(&dst->operations, i, NULL));
            continue;
        }
        if (ops[i].chunk != NULL) {
            nmo_chunk_destroy(ops[i].chunk);
            ops[i].chunk = NULL;
        }
        ++i;
    }

    return NMO_OK;
}

static nmo_status_t project_behaviorio(
    const eng_export_graph_ctx_t *gctx,
    nmo_object_id_t engine_id,
    nmo_behaviorio_state_t *dst)
{
    const nmo_engine_t *engine = gctx->engine;
    const int32_t io_idx = eng_map_get(&engine->io_map, engine_id);
    if (io_idx < 0 || (size_t)io_idx >= engine->ios.count) {
        return NMO_OK;
    }

    const eng_io_t *io = &NMO_ARRAY_DATA(eng_io_t, &engine->ios)[io_idx];
    uint32_t flags = dst->old_flags &
        ~(uint32_t)(NMO_BEHAVIORIO_OLD_IN | NMO_BEHAVIORIO_OLD_OUT | NMO_BEHAVIORIO_OLD_ACTIVE);
    flags |= io->is_output ? NMO_BEHAVIORIO_OLD_OUT : NMO_BEHAVIORIO_OLD_IN;
    if (gctx->keep_runtime_flags && eng_io_active(engine, io_idx)) {
        flags |= NMO_BEHAVIORIO_OLD_ACTIVE;
    }
    dst->old_flags = flags;
    dst->has_flags = true;
    return NMO_OK;
}

static nmo_status_t project_behaviorlink(
    const eng_export_graph_ctx_t *gctx,
    nmo_object_id_t engine_id,
    nmo_behaviorlink_state_t *dst)
{
    const nmo_engine_t *engine = gctx->engine;
    const int32_t link_idx = eng_map_get(&gctx->link_map, engine_id);
    if (link_idx < 0 || (size_t)link_idx >= engine->links.count) {
        return NMO_OK;
    }

    const eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &engine->links)[link_idx];
    const nmo_object_id_t mapped_in = resolve_io_doc_id(engine, gctx->exp, link->source);
    const nmo_object_id_t mapped_out = resolve_io_doc_id(engine, gctx->exp, link->target);
    nmo_behaviorlink_set_in_io_id(dst, mapped_in);
    nmo_behaviorlink_set_out_io_id(dst, mapped_out);

    dst->initial_activation_delay = clamp_delay_i16(link->initial_delay);
    dst->activation_delay = gctx->keep_runtime_flags
        ? clamp_delay_i16(eng_link_delay(engine, link_idx))
        : dst->initial_activation_delay;
    dst->has_format = true;
    dst->use_new_format = true;
    dst->has_legacy_curdelay = false;
    dst->has_legacy_ios = false;
    dst->has_legacy_delay = false;
    return NMO_OK;
}

static nmo_status_t project_parameterin(
    const eng_export_graph_ctx_t *gctx,
    nmo_object_id_t engine_id,
    nmo_parameterin_state_t *dst)
{
    const nmo_engine_t *engine = gctx->engine;
    const int32_t param_idx = eng_map_get(&engine->param_map, engine_id);
    if (param_idx < 0 || (size_t)param_idx >= engine->params.count) {
        return NMO_OK;
    }

    const eng_param_t *param = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[param_idx];
    if (param->kind != ENG_PARAM_INPUT) {
        return NMO_OK;
    }

    if (!nmo_guid_equals(dst->type_guid, param->type)) {
        dst->type_guid = param->type;
        dst->file_type_guid = NMO_GUID_NULL;
        dst->has_file_type_guid = 0u;
    }

    const nmo_object_id_t mapped_source = resolve_param_doc_id(engine, gctx->exp, param->source);
    dst->source = nmo_ref_from_id(mapped_source);
    dst->is_shared = (mapped_source != NMO_OBJECT_ID_NONE && param->shared) ? 1u : 0u;
    dst->is_disabled = param->disabled ? 1u : 0u;

    if (param->owner_node >= 0) {
        const nmo_object_id_t mapped_owner =
            resolve_node_doc_id(engine, gctx->exp, param->owner_node);
        dst->owner = nmo_ref_from_id(mapped_owner);
        dst->has_owner = mapped_owner != NMO_OBJECT_ID_NONE ? 1u : 0u;
    }

    dst->has_data = 1u;
    dst->has_source = 1u;
    dst->has_legacy_layout = 0u;
    dst->legacy_prefix_ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    return NMO_OK;
}

static nmo_status_t project_parameterout(
    const eng_export_graph_ctx_t *gctx,
    nmo_object_id_t engine_id,
    nmo_parameterout_state_t *dst)
{
    const nmo_engine_t *engine = gctx->engine;
    const eng_export_context_t *exp = gctx->exp;
    const int32_t param_idx = eng_map_get(&engine->param_map, engine_id);
    if (param_idx < 0 || (size_t)param_idx >= engine->params.count) {
        return NMO_OK;
    }

    const eng_param_t *param = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[param_idx];
    if (param->kind != ENG_PARAM_OUTPUT) {
        return NMO_OK;
    }

    if (param->owner_node >= 0) {
        nmo_parameterout_set_owner_id(dst, resolve_node_doc_id(engine, exp, param->owner_node));
    } else if (param->operation >= 0) {
        nmo_parameterout_set_owner_id(dst, resolve_op_doc_id(engine, exp, param->operation));
    }

    const size_t avail = param->first_destination < engine->indexes.count
        ? (engine->indexes.count - param->first_destination)
        : 0u;
    const size_t limit =
        (size_t)param->destination_count <= avail ? (size_t)param->destination_count : avail;
    const int32_t *indexes = NMO_ARRAY_DATA(int32_t, &engine->indexes);

    size_t mapped_count = 0u;
    for (size_t i = 0u; i < limit; ++i) {
        if (resolve_param_doc_id(engine, exp, indexes[param->first_destination + i]) !=
            NMO_OBJECT_ID_NONE) {
            mapped_count++;
        }
    }
    if (mapped_count > (size_t)INT32_MAX) {
        return NMO_ERR_LIMIT_EXCEEDED;
    }

    if (mapped_count == 0u) {
        dst->destination_ids = NULL;
        dst->destination_count = 0u;
        dst->has_destinations = 0u;
        return NMO_OK;
    }

    size_t bytes = 0u;
    if (!nmo_safe_mul_size(mapped_count, sizeof(nmo_ref_t), &bytes)) {
        return NMO_ERR_LIMIT_EXCEEDED;
    }
    nmo_ref_t *dests = (nmo_ref_t *)nmo_arena_alloc(exp->arena, bytes, alignof(nmo_ref_t));
    if (dests == NULL) {
        return NMO_ERR_NOMEM;
    }

    size_t out_idx = 0u;
    for (size_t i = 0u; i < limit; ++i) {
        const nmo_object_id_t mapped =
            resolve_param_doc_id(engine, exp, indexes[param->first_destination + i]);
        if (mapped != NMO_OBJECT_ID_NONE) {
            dests[out_idx++] = nmo_ref_from_id(mapped);
        }
    }
    dst->destination_ids = dests;
    dst->destination_count = (uint32_t)out_idx;
    dst->has_destinations = 1u;
    return NMO_OK;
}

static nmo_status_t project_parameterlocal(
    const eng_export_graph_ctx_t *gctx,
    nmo_object_id_t engine_id,
    nmo_parameterlocal_state_t *dst)
{
    const nmo_engine_t *engine = gctx->engine;
    const eng_export_context_t *exp = gctx->exp;
    const int32_t param_idx = eng_map_get(&engine->param_map, engine_id);
    if (param_idx < 0 || (size_t)param_idx >= engine->params.count) {
        return NMO_OK;
    }

    const eng_param_t *param = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[param_idx];
    if (param->kind != ENG_PARAM_LOCAL) {
        return NMO_OK;
    }

    dst->is_myself = param->myself ? 1u : 0u;
    dst->is_setting = param->setting ? 1u : 0u;

    nmo_object_id_t mapped_owner = NMO_OBJECT_ID_NONE;
    if (param->myself && param->myself_of != 0u && !eng_destroyed(engine, param->myself_of)) {
        mapped_owner = exp->map_id(exp->user, param->myself_of);
    } else if (param->owner_node >= 0) {
        mapped_owner = resolve_node_doc_id(engine, exp, param->owner_node);
    }
    if (mapped_owner != NMO_OBJECT_ID_NONE || param->owner_node >= 0 || param->myself) {
        nmo_parameterlocal_set_owner_id(dst, mapped_owner);
    }

    if (param->myself) {
        dst->base.has_state = false;
        dst->base.mode = CKPARAM_MODE_NONE;
        dst->base.type_guid = NMO_GUID_NULL;
        dst->base.object_ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
        dst->base.manager_guid = NMO_GUID_NULL;
        dst->base.manager_value = 0u;
        if (dst->base.subchunk != NULL) {
            nmo_chunk_destroy(dst->base.subchunk);
            dst->base.subchunk = NULL;
        }
        nmo_array_clear(&dst->base.buffer_data);
    }

    return NMO_OK;
}

static nmo_status_t project_parameteroperation(
    const eng_export_graph_ctx_t *gctx,
    nmo_object_id_t engine_id,
    nmo_parameteroperation_state_t *dst)
{
    const nmo_engine_t *engine = gctx->engine;
    const eng_export_context_t *exp = gctx->exp;
    const int32_t op_idx = eng_map_get(&engine->operation_map, engine_id);
    if (op_idx < 0 || (size_t)op_idx >= engine->operations.count) {
        return NMO_OK;
    }

    const eng_operation_t *op = &NMO_ARRAY_DATA(eng_operation_t, &engine->operations)[op_idx];
    if (!nmo_guid_equals(dst->operation_guid, op->guid)) {
        dst->operation_guid = op->guid;
        dst->file_operation_guid = NMO_GUID_NULL;
        dst->has_file_operation_guid = 0u;
    }

    nmo_parameteroperation_set_in1_id(dst, resolve_param_doc_id(engine, exp, op->in1));
    nmo_parameteroperation_set_in2_id(dst, resolve_param_doc_id(engine, exp, op->in2));
    nmo_parameteroperation_set_out_id(dst, resolve_param_doc_id(engine, exp, op->out));
    if (dst->in1.chunk != NULL) {
        nmo_chunk_destroy(dst->in1.chunk);
        dst->in1.chunk = NULL;
    }
    if (dst->in2.chunk != NULL) {
        nmo_chunk_destroy(dst->in2.chunk);
        dst->in2.chunk = NULL;
    }
    if (dst->out.chunk != NULL) {
        nmo_chunk_destroy(dst->out.chunk);
        dst->out.chunk = NULL;
    }

    dst->has_new_data = 1u;
    dst->has_in1 = 1u;
    dst->has_in2 = 1u;
    dst->has_out = 1u;
    dst->has_legacy_prefix = 0u;
    dst->legacy_prefix_ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    return NMO_OK;
}

nmo_status_t eng_export_graph_init(
    const nmo_engine_t *engine,
    const eng_export_context_t *exp,
    bool keep_runtime_flags,
    eng_export_graph_ctx_t *out_ctx)
{
    if (engine == NULL || exp == NULL || out_ctx == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    memset(out_ctx, 0, sizeof(*out_ctx));
    out_ctx->engine = engine;
    out_ctx->exp = exp;
    out_ctx->keep_runtime_flags = keep_runtime_flags;
    out_ctx->link_map.allocator = engine->host_allocator;

    if (engine->links.count > 0u) {
        if (engine->links.count > (size_t)INT32_MAX) {
            return NMO_ERR_LIMIT_EXCEEDED;
        }
        if (!eng_map_reserve(&out_ctx->link_map, engine->links.count)) {
            return NMO_ERR_NOMEM;
        }
        const eng_link_t *links = NMO_ARRAY_DATA(eng_link_t, &engine->links);
        for (size_t i = 0u; i < engine->links.count; ++i) {
            if (links[i].id != 0u && !eng_destroyed(engine, links[i].id)) {
                if (!eng_map_put(&out_ctx->link_map, links[i].id, (int32_t)i)) {
                    eng_map_release(&out_ctx->link_map);
                    return NMO_ERR_NOMEM;
                }
            }
        }
    }
    return NMO_OK;
}

void eng_export_graph_dispose(eng_export_graph_ctx_t *gctx)
{
    if (gctx == NULL) {
        return;
    }
    if (gctx->scratch != NULL) {
        nmo_arena_destroy(gctx->scratch);
    }
    eng_map_release(&gctx->link_map);
    memset(gctx, 0, sizeof(*gctx));
}

uint32_t eng_export_graph_adjust_object_flags(
    const nmo_engine_t *engine,
    const eng_map_t *engine_to_export,
    nmo_object_id_t engine_id,
    nmo_class_id_t class_id,
    uint32_t flags,
    bool keep_runtime_flags)
{
    if (engine == NULL || engine_id == 0u) {
        return flags;
    }

    if (class_id == NMO_CID_BEHAVIORIO) {
        const int32_t io_idx = eng_map_get(&engine->io_map, engine_id);
        if (io_idx >= 0 && (size_t)io_idx < engine->ios.count) {
            const eng_io_t *io = &NMO_ARRAY_DATA(eng_io_t, &engine->ios)[io_idx];
            flags &= ~(uint32_t)(CK_BEHAVIORIO_IN | CK_BEHAVIORIO_OUT | CK_BEHAVIORIO_ACTIVE);
            flags |= io->is_output ? (uint32_t)CK_BEHAVIORIO_OUT : (uint32_t)CK_BEHAVIORIO_IN;
            if (keep_runtime_flags && eng_io_active(engine, io_idx)) {
                flags |= (uint32_t)CK_BEHAVIORIO_ACTIVE;
            }
        }
        return flags;
    }

    if (class_id == NMO_CID_PARAMETER || class_id == NMO_CID_PARAMETERIN ||
        class_id == NMO_CID_PARAMETEROUT || class_id == NMO_CID_PARAMETERLOCAL) {
        const int32_t param_idx = eng_map_get(&engine->param_map, engine_id);
        if (param_idx >= 0 && (size_t)param_idx < engine->params.count) {
            const eng_param_t *params = NMO_ARRAY_DATA(eng_param_t, &engine->params);
            const eng_param_t *param = &params[param_idx];
            if (param->disabled) {
                flags |= (uint32_t)CK_PARAMETERIN_DISABLED;
            } else {
                flags &= ~(uint32_t)CK_PARAMETERIN_DISABLED;
            }
            if (class_id == NMO_CID_PARAMETERIN && param->kind == ENG_PARAM_INPUT) {
                const bool has_shared_source =
                    param->shared && param->source >= 0 &&
                    (size_t)param->source < engine->params.count &&
                    is_exported_engine_id(
                        engine, engine_to_export, params[param->source].id);
                if (has_shared_source) {
                    flags |= (uint32_t)CK_PARAMETERIN_SHARED;
                } else {
                    flags &= ~(uint32_t)CK_PARAMETERIN_SHARED;
                }
            } else if (class_id == NMO_CID_PARAMETERLOCAL && param->kind == ENG_PARAM_LOCAL) {
                if (param->setting) {
                    flags |= (uint32_t)CK_PARAMETEROUT_SETTINGS;
                } else {
                    flags &= ~(uint32_t)CK_PARAMETEROUT_SETTINGS;
                }
                if (param->myself) {
                    flags |= (uint32_t)CK_PARAMETERIN_THIS;
                } else {
                    flags &= ~(uint32_t)CK_PARAMETERIN_THIS;
                }
            } else if (class_id == NMO_CID_PARAMETEROUT && param->kind == ENG_PARAM_OUTPUT) {
                const eng_operation_t *ops =
                    NMO_ARRAY_DATA(eng_operation_t, &engine->operations);
                const bool has_live_op =
                    param->operation >= 0 &&
                    (size_t)param->operation < engine->operations.count &&
                    is_exported_engine_id(
                        engine, engine_to_export, ops[param->operation].id);
                if (has_live_op) {
                    flags |= (uint32_t)CK_PARAMETEROUT_PARAMOP;
                } else {
                    flags &= ~(uint32_t)CK_PARAMETEROUT_PARAMOP;
                }
            }
        }
    }

    return flags;
}

nmo_status_t eng_export_project_graph_object(
    eng_export_graph_ctx_t *gctx,
    nmo_object_id_t engine_id,
    nmo_class_id_t class_id,
    const eng_export_graph_source_t *source,
    void *exported_state)
{
    if (gctx == NULL || gctx->engine == NULL || gctx->exp == NULL ||
        source == NULL || engine_id == 0u || exported_state == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    switch (class_id) {
    case NMO_CID_BEHAVIOR:
        return project_behavior(
            gctx, engine_id, source, (nmo_behavior_state_t *)exported_state);
    case NMO_CID_BEHAVIORIO:
        return project_behaviorio(
            gctx, engine_id, (nmo_behaviorio_state_t *)exported_state);
    case NMO_CID_BEHAVIORLINK:
        return project_behaviorlink(
            gctx, engine_id, (nmo_behaviorlink_state_t *)exported_state);
    case NMO_CID_PARAMETERIN:
        return project_parameterin(
            gctx, engine_id, (nmo_parameterin_state_t *)exported_state);
    case NMO_CID_PARAMETEROUT:
        return project_parameterout(
            gctx, engine_id, (nmo_parameterout_state_t *)exported_state);
    case NMO_CID_PARAMETERLOCAL:
        return project_parameterlocal(
            gctx, engine_id, (nmo_parameterlocal_state_t *)exported_state);
    case NMO_CID_PARAMETEROPERATION:
        return project_parameteroperation(
            gctx, engine_id, (nmo_parameteroperation_state_t *)exported_state);
    default:
        return NMO_OK;
    }
}

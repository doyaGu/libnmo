/**
 * @file kernel/lifecycle/export.c
 * @brief Export live engine state to a fresh standalone nmo_document_t or file.
 */

#include "../../engine_internal.h"
#include "engine/nmo_engine_export.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "export_internal.h"

#include "core/nmo_path.h"
#include "document/nmo_document_build.h"
#include "document/nmo_document_file_state.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_save.h"
#include "document/nmo_save_options.h"
#include "format/nmo_chunk.h"
#include "format/nmo_data.h"
#include "format/nmo_id_remap.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_behaviorio_schemas.h"
#include "object/builtin/nmo_behaviorlink_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_manager_guids.h"
#include "object/nmo_object_enum_defs.h"

#include <limits.h>
#include <string.h>

#define EXPORT_KNOWN_FLAGS                                                                 \
    ((uint32_t)(NMO_ENGINE_EXPORT_INCLUDE_DYNAMIC | NMO_ENGINE_EXPORT_INCLUDE_RUNTIME_FLAGS | \
                NMO_ENGINE_EXPORT_SKIP_UNMODELED |                                         \
                NMO_ENGINE_EXPORT_ALLOW_OPAQUE_CHUNK_SHIFT |                               \
                NMO_ENGINE_EXPORT_NO_SAVE_HOOKS))

#define EXPORT_TRANSIENT_OBJECT_FLAGS                                                      \
    ((uint32_t)(CK_OBJECT_FREEID | CK_OBJECT_TOBEDELETED | CK_OBJECT_DYNAMIC |             \
                CK_OBJECT_UPTODATE | CK_OBJECT_TEMPMARKER))

typedef enum export_source_kind {
    EXPORT_SRC_WORLD_STATE = 0,
    EXPORT_SRC_DOC_STATE = 1,
    EXPORT_SRC_RAW_CHUNK = 2
} export_source_kind_t;

typedef struct export_candidate {
    nmo_object_id_t engine_id;
    nmo_object_id_t document_id;
    nmo_class_id_t class_id;
    int32_t module_index;
    const nmo_object_t *source_obj;
    const void *world_state;
    export_source_kind_t source_kind;
} export_candidate_t;

typedef struct export_id_map_ctx {
    const eng_module_t *source_module;
    const eng_map_t *engine_to_export;
} export_id_map_ctx_t;

typedef struct export_collect_ctx {
    const nmo_engine_t *engine;
    uint32_t export_flags;
    const eng_map_t *allowed;
    eng_map_t *seen;
    export_candidate_t **candidates;
    size_t *count;
    size_t *capacity;
    nmo_engine_export_stats_t *stats;
    nmo_status_t *status;
} export_collect_ctx_t;

typedef struct eng_export_save_session {
    const nmo_engine_export_options_t *options;
    const nmo_save_options_t *save_options;
    const char *save_path;
    nmo_document_builder_t *builder;
    nmo_document_t *exported_doc;
    eng_map_t engine_to_export;
    nmo_arena_t *remap_scratch;
    nmo_id_remap_t *engine_to_export_remap;
    nmo_id_remap_t *engine_to_export_file_index_remap;
    nmo_engine_export_stats_t stats;
    size_t extra_unremappable_raw_chunks;
    nmo_status_t manager_error;
    bool has_build_stats;
    bool has_level;
    nmo_document_build_stats_t build_stats;
} export_session_t;

nmo_object_id_t eng_export_resolve_module_local_id(
    const nmo_engine_t *engine,
    const eng_module_t *mod,
    nmo_object_id_t local)
{
    if (local == NMO_OBJECT_ID_NONE || mod == NULL) {
        return NMO_OBJECT_ID_NONE;
    }
    if (eng_module_has(mod, local)) {
        return local + mod->offset;
    }
    for (size_t i = 0u; engine != NULL && i < engine->modules.count; ++i) {
        const eng_module_t *other = &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[i];
        if (other->owner == mod->owner &&
            (other->flags & ENG_MODULE_WORLD) == 0u &&
            eng_module_has(other, local)) {
            return local + other->offset;
        }
    }
    return NMO_OBJECT_ID_NONE;
}

static nmo_object_id_t map_exported_id(void *user, nmo_object_id_t id)
{
    if (id == NMO_OBJECT_ID_NONE) {
        return NMO_OBJECT_ID_NONE;
    }
    const export_id_map_ctx_t *ctx = (const export_id_map_ctx_t *)user;
    nmo_object_id_t engine_id = id;
    if (ctx->source_module != NULL) {
        engine_id = eng_export_resolve_module_local_id(
            ctx->source_module->engine, ctx->source_module, id);
        if (engine_id == NMO_OBJECT_ID_NONE) {
            return NMO_OBJECT_ID_NONE;
        }
    }
    int32_t mapped = eng_map_get(ctx->engine_to_export, engine_id);
    return mapped > 0 ? (nmo_object_id_t)mapped : NMO_OBJECT_ID_NONE;
}

static bool manager_guid_has_no_object_ids(nmo_guid_t guid)
{
    static const nmo_guid_t metadata_managers[] = {
        NMO_MANAGER_GUID_MESSAGE,
        NMO_MANAGER_GUID_ATTRIBUTE,
        NMO_MANAGER_GUID_BEHAVIOR,
        NMO_MANAGER_GUID_TIME,
        NMO_MANAGER_GUID_PARAMETER,
        NMO_MANAGER_GUID_GRID,
        NMO_MANAGER_GUID_FLOOR,
    };
    for (size_t i = 0; i < sizeof(metadata_managers) / sizeof(metadata_managers[0]); ++i) {
        if (nmo_guid_equals(guid, metadata_managers[i])) {
            return true;
        }
    }
    return false;
}

static const void *resolve_world_object_state(const nmo_world_t *world, nmo_object_id_t id)
{
    nmo_world_row_t row;
    if (!nmo_world_resolve(world, id, &row) || row.layer_column_of == NULL) {
        return NULL;
    }
    for (nmo_component_id_t c = 1u; c < row.layer_limit; ++c) {
        if (row.layer_column_of[c] != NMO_WORLD_NO_COLUMN) {
            return nmo_world_row_get(&row, c);
        }
    }
    return NULL;
}

static uint32_t sanitize_export_flags(
    uint32_t raw_flags,
    nmo_class_id_t class_id,
    bool keep_runtime_flags)
{
    if (keep_runtime_flags) {
        return raw_flags;
    }
    uint32_t flags = raw_flags & ~EXPORT_TRANSIENT_OBJECT_FLAGS;
    if (class_id == NMO_CID_BEHAVIORIO) {
        flags &= ~(uint32_t)CK_BEHAVIORIO_ACTIVE;
    } else if (class_id == NMO_CID_BEHAVIORLINK) {
        flags &= ~(uint32_t)CKBEHAVIORLINK_ACTIVATEDLASTFRAME;
    }
    return flags;
}

static void sanitize_exported_object_state(nmo_class_id_t class_id, void *state)
{
    if (state == NULL) {
        return;
    }
    if (class_id == NMO_CID_BEHAVIOR) {
        nmo_behavior_state_t *beh = (nmo_behavior_state_t *)state;
        beh->runtime_flags = 0u;
        beh->flags &= ~ENG_EXPORT_BEHAVIOR_RUNTIME_FLAGS;
    } else if (class_id == NMO_CID_BEHAVIORIO) {
        nmo_behaviorio_state_t *io = (nmo_behaviorio_state_t *)state;
        io->old_flags &= ~(uint32_t)NMO_BEHAVIORIO_OLD_ACTIVE;
    } else if (class_id == NMO_CID_BEHAVIORLINK) {
        nmo_behaviorlink_state_t *link = (nmo_behaviorlink_state_t *)state;
        if (link->activation_delay != link->initial_activation_delay) {
            link->activation_delay = link->initial_activation_delay;
            if (link->has_format && !link->use_new_format && !link->has_legacy_curdelay) {
                link->has_legacy_curdelay = true;
            }
        }
    }
}

static nmo_guid_t resolve_object_type_guid(const export_candidate_t *cand)
{
    if (cand->source_obj != NULL) {
        return nmo_object_get_type_guid(cand->source_obj);
    }
    return NMO_GUID_NULL;
}

static nmo_file_info_t resolve_export_file_info(
    const nmo_engine_t *engine,
    const nmo_engine_export_options_t *opts)
{
    if (opts->document_desc != NULL && opts->document_desc->file_info != NULL) {
        return *opts->document_desc->file_info;
    }

    if (engine->modules.count > 0u) {
        const eng_module_t *primary = &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[0];
        if ((primary->flags & ENG_MODULE_WORLD) == 0u && primary->document != NULL) {
            nmo_file_info_t info = nmo_document_get_file_info(primary->document);
            if (info.file_version != 0u) {
                info.file_size = 0u;
                info.object_count = 0u;
                info.manager_count = 0u;
                info.crc_status = NMO_CRC_NOT_CHECKED;
                info.crc_stored = 0u;
                info.crc_computed = 0u;
                return info;
            }
        }
    }

    nmo_file_info_t fallback;
    memset(&fallback, 0, sizeof(fallback));
    fallback.file_version = NMO_FILE_VERSION_8;
    fallback.ck_version = 0x13022002u;
    return fallback;
}

static bool record_candidate(
    export_collect_ctx_t *ctx,
    nmo_object_id_t eid,
    int32_t module_index,
    const nmo_object_t *source_obj)
{
    const nmo_engine_t *engine = ctx->engine;
    if (ctx->allowed != NULL && eng_map_get(ctx->allowed, eid) < 0) {
        return true;
    }
    if (eid == NMO_OBJECT_ID_NONE || !nmo_world_has(engine->world, eid) ||
        eng_map_get(ctx->seen, eid) >= 0) {
        return true;
    }
    if (!eng_map_put(ctx->seen, eid, 1)) {
        *ctx->status = NMO_ERR_NOMEM;
        return false;
    }

    nmo_class_id_t class_id = nmo_world_class(engine->world, eid);
    if (class_id == 0u) {
        return true;
    }

    uint32_t obj_flags = nmo_world_flags(engine->world, eid);
    if ((obj_flags & CK_OBJECT_NOTTOBESAVED) != 0u) {
        return true;
    }

    const bool is_dynamic =
        eng_is_dynamic(engine, eid) ||
        (obj_flags & CK_OBJECT_DYNAMIC) == CK_OBJECT_DYNAMIC;
    if (is_dynamic && (ctx->export_flags & NMO_ENGINE_EXPORT_INCLUDE_DYNAMIC) == 0u) {
        ctx->stats->skipped_dynamic++;
        return true;
    }

    const bool source_has_state = source_obj != NULL &&
                                  nmo_object_get_state(source_obj) != NULL &&
                                  source_obj->state_size > 0u;
    const void *world_state = (source_obj == NULL || source_has_state)
        ? resolve_world_object_state(engine->world, eid)
        : NULL;
    export_source_kind_t source_kind;
    if (world_state != NULL) {
        source_kind = EXPORT_SRC_WORLD_STATE;
    } else if (source_has_state) {
        source_kind = EXPORT_SRC_DOC_STATE;
    } else if (source_obj != NULL && source_obj->chunk != NULL) {
        source_kind = EXPORT_SRC_RAW_CHUNK;
    } else {
        if (ctx->stats->first_skipped_id == NMO_OBJECT_ID_NONE) {
            ctx->stats->first_skipped_id = eid;
            ctx->stats->first_skipped_class_id = class_id;
        }
        ctx->stats->skipped_unmodeled++;
        if ((ctx->export_flags & NMO_ENGINE_EXPORT_SKIP_UNMODELED) == 0u) {
            *ctx->status = NMO_ERR_INVALID_STATE;
            return false;
        }
        return true;
    }

    if (!eng_storage_reserve(engine->host_allocator, (void **)ctx->candidates, ctx->capacity,
                             *ctx->count + 1u, sizeof(**ctx->candidates))) {
        *ctx->status = NMO_ERR_NOMEM;
        return false;
    }

    (*ctx->candidates)[(*ctx->count)++] = (export_candidate_t){
        .engine_id = eid,
        .document_id = 0u,
        .class_id = class_id,
        .module_index = module_index,
        .source_obj = source_obj,
        .world_state = world_state,
        .source_kind = source_kind,
    };
    return true;
}

static nmo_status_t collect_export_candidates(
    const nmo_engine_t *engine,
    const nmo_engine_export_options_t *opts,
    export_candidate_t **out_candidates,
    size_t *out_count,
    nmo_engine_export_stats_t *stats)
{
    *out_candidates = NULL;
    *out_count = 0u;

    const bool has_subset = opts->include_ids != NULL || opts->include_count > 0u;
    if (has_subset && opts->include_count == 0u) {
        return NMO_OK;
    }

    eng_map_t allowed = {.allocator = engine->host_allocator};
    if (has_subset) {
        nmo_status_t dep_st = eng_export_expand_include_set(engine, opts, &allowed);
        if (dep_st != NMO_OK) {
            return dep_st;
        }
    }

    export_candidate_t *candidates = NULL;
    size_t count = 0u;
    size_t capacity = 0u;
    eng_map_t seen = {.allocator = engine->host_allocator};
    nmo_status_t status = NMO_OK;
    export_collect_ctx_t ctx = {
        .engine = engine,
        .export_flags = opts->flags,
        .allowed = has_subset ? &allowed : NULL,
        .seen = &seen,
        .candidates = &candidates,
        .count = &count,
        .capacity = &capacity,
        .stats = stats,
        .status = &status,
    };

    for (size_t m = 0u; m < engine->modules.count && status == NMO_OK; ++m) {
        const eng_module_t *mod = &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[m];
        if ((mod->flags & ENG_MODULE_WORLD) != 0u) {
            nmo_world_query_desc_t window = {
                .order = NMO_WORLD_ORDER_ENGINE,
                .first_id = mod->first_local,
                .last_id = mod->last_local,
            };
            nmo_object_id_t *ids = NULL;
            size_t n = 0;
            status = nmo_world_collect_checked(engine->world, &window, &ids, &n);
            for (size_t i = 0u; i < n; ++i) {
                if (!record_candidate(&ctx, ids[i], (int32_t)m, NULL)) {
                    break;
                }
            }
            eng_storage_free(engine->host_allocator, ids);
            continue;
        }

        if (mod->repo == NULL || mod->first_local == 0u || mod->last_local < mod->first_local) {
            continue;
        }
        size_t total = nmo_object_repository_get_count(mod->repo);
        for (size_t i = 0u; i < total; ++i) {
            const nmo_object_t *obj = nmo_object_repository_get_by_index(mod->repo, i);
            nmo_object_id_t local = obj != NULL ? nmo_object_get_id(obj) : NMO_OBJECT_ID_NONE;
            if (local == NMO_OBJECT_ID_NONE || !eng_module_has(mod, local)) {
                continue;
            }
            nmo_object_id_t eid = eng_module_id(mod, local);
            if (!record_candidate(&ctx, eid, (int32_t)m, obj)) {
                break;
            }
        }
    }

    eng_map_release(&seen);
    eng_map_release(&allowed);
    if (status != NMO_OK) {
        eng_storage_free(engine->host_allocator, candidates);
        return status;
    }

    *out_candidates = candidates;
    *out_count = count;
    return NMO_OK;
}

static nmo_status_t build_module_remaps(
    const nmo_engine_t *engine,
    const eng_map_t *engine_to_export,
    nmo_arena_t *scratch,
    eng_export_module_remap_t *module_remaps)
{
    for (size_t m = 0u; m < engine->modules.count; ++m) {
        const eng_module_t *mod = &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[m];
        if ((mod->flags & ENG_MODULE_WORLD) != 0u || mod->repo == NULL) {
            module_remaps[m].identity_preserved = true;
            continue;
        }

        size_t total = nmo_object_repository_get_count(mod->repo);
        uint32_t original_count = nmo_document_get_file_info(mod->document).object_count;
        size_t surviving = 0;
        bool identical = true;
        for (size_t i = 0u; i < total; ++i) {
            const nmo_object_t *obj = nmo_object_repository_get_by_index(mod->repo, i);
            if (obj == NULL) continue;
            nmo_object_id_t local = nmo_object_get_id(obj);
            nmo_object_id_t eid = eng_export_resolve_module_local_id(engine, mod, local);
            int32_t export_id = eid != NMO_OBJECT_ID_NONE
                ? eng_map_get(engine_to_export, eid)
                : -1;
            nmo_object_id_t src_file_idx = obj->fidelity_load_count != 0u
                ? obj->fidelity_load_index
                : (nmo_object_id_t)i;
            nmo_object_id_t src_file_id = obj->file_id != NMO_OBJECT_ID_NONE
                ? obj->file_id
                : local;
            if (obj->fidelity_load_count != 0u) {
                surviving++;
                if (original_count < obj->fidelity_load_count) original_count = obj->fidelity_load_count;
            }
            if (export_id <= 0 ||
                (nmo_object_id_t)(export_id - 1) != src_file_idx ||
                (nmo_object_id_t)export_id != src_file_id) {
                identical = false;
            }
        }
        if (original_count != 0u && surviving != original_count) identical = false;
        module_remaps[m].identity_preserved = identical;
        if (identical) {
            continue;
        }

        nmo_id_remap_t *file_index_remap = nmo_id_remap_create(scratch);
        nmo_id_remap_t *object_id_remap = nmo_id_remap_create(scratch);
        if (file_index_remap == NULL || object_id_remap == NULL) {
            return NMO_ERR_NOMEM;
        }
        for (size_t i = 0u; i < total; ++i) {
            const nmo_object_t *obj = nmo_object_repository_get_by_index(mod->repo, i);
            if (obj == NULL) continue;
            nmo_object_id_t local = nmo_object_get_id(obj);
            nmo_object_id_t eid = eng_export_resolve_module_local_id(engine, mod, local);
            int32_t export_id = eid != NMO_OBJECT_ID_NONE
                ? eng_map_get(engine_to_export, eid)
                : -1;
            nmo_object_id_t src_file_idx = obj->fidelity_load_count != 0u
                ? obj->fidelity_load_index
                : (nmo_object_id_t)i;
            nmo_object_id_t src_file_id = obj->file_id != NMO_OBJECT_ID_NONE
                ? obj->file_id
                : local;
            nmo_object_id_t existing = 0u;
            /* New objects in an edited document never occupy a slot in the source file. */
            if ((original_count == 0u || obj->fidelity_load_count != 0u) &&
                nmo_id_remap_lookup_id(file_index_remap, src_file_idx, &existing) != NMO_OK) {
                nmo_status_t st = nmo_id_remap_add(
                    file_index_remap, src_file_idx,
                    export_id > 0 ? (nmo_object_id_t)(export_id - 1) : NMO_OBJECT_ID_INVALID);
                if (st != NMO_OK) {
                    return st;
                }
            }
            if (export_id > 0 && src_file_id != NMO_OBJECT_ID_NONE &&
                nmo_id_remap_lookup_id(object_id_remap, src_file_id, &existing) != NMO_OK) {
                nmo_status_t st = nmo_id_remap_add(
                    object_id_remap, src_file_id, (nmo_object_id_t)export_id);
                if (st != NMO_OK) {
                    return st;
                }
            }
        }
        NMO_RETURN_IF_ERROR(nmo_id_remap_mark_missing_indices(file_index_remap, original_count));
        module_remaps[m].file_index_remap = file_index_remap;
        module_remaps[m].object_id_remap = object_id_remap;
    }
    return NMO_OK;
}

static bool included_name_seen(const char *const *names, size_t count, const char *name)
{
    for (size_t i = 0u; i < count; ++i) {
        if (strcmp(names[i], name) == 0) {
            return true;
        }
    }
    return false;
}

static nmo_status_t merge_module_file_states(
    const nmo_engine_t *engine,
    nmo_document_builder_t *builder,
    const eng_map_t *engine_to_export,
    const eng_export_module_remap_t *module_remaps)
{
    if (engine->modules.count == 0u) {
        return NMO_OK;
    }

    eng_export_module_iter_t mod_it;
    if (!eng_export_module_iter_init(engine, &mod_it)) {
        return NMO_ERR_NOMEM;
    }

    const char **seen_names = NULL;
    size_t seen_name_count = 0u;
    size_t seen_name_capacity = 0u;
    nmo_object_id_t *owner_buf = NULL;
    size_t owner_capacity = 0u;
    nmo_status_t status = NMO_OK;

    for (const eng_module_t *mod;
         status == NMO_OK && (mod = eng_export_module_iter_next(&mod_it)) != NULL;) {
        const size_t m = mod_it.index - 1u;

        const nmo_document_t *doc = mod->document;
        const nmo_file_state_t *fstate = nmo_document_get_file_state(doc);
        if (fstate != NULL) {
            for (uint32_t i = 0u; i < fstate->plugin_dep_count; ++i) {
                status = nmo_document_builder_add_plugin_dep(
                    builder, fstate->plugin_deps[i]);
                if (status != NMO_OK) {
                    break;
                }
            }
            if (status != NMO_OK) {
                break;
            }

            const eng_export_module_remap_t *mod_remap = &module_remaps[m];
            for (uint32_t i = 0u; i < fstate->manager_data_count; ++i) {
                const nmo_manager_data_t *mgr = &fstate->manager_data[i];
                if (mgr->chunk == NULL) {
                    continue;
                }
                if (nmo_guid_equals(mgr->guid, NMO_MANAGER_GUID_TIME)) continue;
                bool self_contained = mod_remap->identity_preserved ||
                                      manager_guid_has_no_object_ids(mgr->guid);
                nmo_document_build_chunk_mode_t chunk_mode = self_contained
                    ? NMO_DOCUMENT_BUILD_CHUNK_SELF_CONTAINED
                    : NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED;
                nmo_document_build_chunk_remap_t chunk_remap = {
                    .file_index_remap = mod_remap->file_index_remap,
                    .object_id_remap = mod_remap->object_id_remap,
                };
                status = nmo_document_builder_add_manager_chunk(
                    builder,
                    mgr->guid,
                    mgr->chunk,
                    mgr->flags,
                    NMO_DOCUMENT_BUILD_MANAGER_KEEP_EXISTING,
                    chunk_mode,
                    self_contained ? NULL : &chunk_remap);
                if (status != NMO_OK) {
                    break;
                }
            }
            if (status != NMO_OK) {
                break;
            }
        }

        uint32_t inc_count = 0u;
        const nmo_included_file_t *inc_files = nmo_document_get_included_files(doc, &inc_count);
        for (uint32_t i = 0u; i < inc_count; ++i) {
            const nmo_included_file_t *entry = &inc_files[i];
            if (entry->name == NULL) {
                continue;
            }
            const char *base_name = nmo_path_basename(entry->name);
            if (included_name_seen(seen_names, seen_name_count, base_name)) {
                continue;
            }

            uint32_t raw_owner_count = (uint32_t)entry->owner_ids.count;
            uint32_t out_owner_count = 0u;
            if (raw_owner_count > 0u) {
                if (!eng_storage_reserve(engine->host_allocator, (void **)&owner_buf,
                                         &owner_capacity, raw_owner_count,
                                         sizeof(*owner_buf))) {
                    status = NMO_ERR_NOMEM;
                    break;
                }
                const nmo_object_id_t *raw_owners = NMO_ARENA_ARRAY_DATA(
                    nmo_object_id_t, &entry->owner_ids);
                for (uint32_t k = 0u; k < raw_owner_count; ++k) {
                    nmo_object_id_t eid = eng_export_resolve_module_local_id(
                        engine, mod, raw_owners[k]);
                    int32_t mapped = eid != NMO_OBJECT_ID_NONE
                        ? eng_map_get(engine_to_export, eid)
                        : -1;
                    if (mapped > 0) {
                        owner_buf[out_owner_count++] = (nmo_object_id_t)mapped;
                    }
                }
                if (out_owner_count == 0u) {
                    continue;
                }
            }

            nmo_included_file_metadata_t meta = {
                .owner_ids = out_owner_count > 0u ? owner_buf : NULL,
                .owner_count = out_owner_count,
                .attributes = entry->attributes & ~NMO_INCLUDED_FILE_ATTR_BORROWED,
            };
            status = nmo_document_builder_add_included_file(
                builder, entry->name, entry->data, entry->size, &meta);
            if (status != NMO_OK) {
                break;
            }

            if (!eng_storage_reserve(engine->host_allocator, (void **)&seen_names,
                                     &seen_name_capacity, seen_name_count + 1u,
                                     sizeof(*seen_names))) {
                status = NMO_ERR_NOMEM;
                break;
            }
            seen_names[seen_name_count++] = base_name;
        }
    }

    eng_storage_free(engine->host_allocator, owner_buf);
    eng_storage_free(engine->host_allocator, (void *)seen_names);
    eng_export_module_iter_dispose(&mod_it);
    return status;
}

static nmo_status_t export_stage_prepare(const nmo_engine_t *engine, void *user)
{
    (void)engine;
    const export_session_t *session = (const export_session_t *)user;
    if (session->save_path != NULL && session->save_path[0] == '\0') {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return NMO_OK;
}

typedef struct export_proj_ctx {
    nmo_document_builder_t *builder;
    const eng_map_t *engine_to_export;
    nmo_object_id_t next_synth_id;
    bool keep_runtime_flags;
} export_proj_ctx_t;

static nmo_object_id_t proj_map_id(void *user, nmo_object_id_t engine_id)
{
    if (engine_id == NMO_OBJECT_ID_NONE) {
        return NMO_OBJECT_ID_NONE;
    }
    const export_proj_ctx_t *pctx = (const export_proj_ctx_t *)user;
    int32_t mapped = eng_map_get(pctx->engine_to_export, engine_id);
    return mapped > 0 ? (nmo_object_id_t)mapped : NMO_OBJECT_ID_NONE;
}

static nmo_status_t proj_add_synthetic_object(
    void *user,
    nmo_class_id_t class_id,
    const char *name,
    uint32_t flags,
    nmo_object_id_t *out_doc_id,
    void **out_state)
{
    if (user == NULL || out_doc_id == NULL || out_state == NULL || class_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_doc_id = NMO_OBJECT_ID_NONE;
    *out_state = NULL;
    export_proj_ctx_t *pctx = (export_proj_ctx_t *)user;
    if (pctx->next_synth_id == 0u || pctx->next_synth_id > (nmo_object_id_t)INT32_MAX) {
        return NMO_ERR_LIMIT_EXCEEDED;
    }

    const nmo_object_id_t doc_id = pctx->next_synth_id++;
    const nmo_document_build_object_desc_t desc = {
        .id = doc_id,
        .class_id = class_id,
        .name = name != NULL ? name : "",
        .flags = sanitize_export_flags(flags, class_id, pctx->keep_runtime_flags),
        .save_flags = 0u,
        .creation_flags = 0u,
        .type_guid = NMO_GUID_NULL,
        .file_id = doc_id,
    };
    void *state = NULL;
    nmo_status_t st = nmo_document_builder_add_object(
        pctx->builder, &desc, &state, NULL);
    if (st != NMO_OK) {
        return st;
    }
    *out_doc_id = doc_id;
    *out_state = state;
    return NMO_OK;
}

static void *proj_find_exported_state(
    void *user,
    nmo_object_id_t doc_id,
    nmo_class_id_t *out_class_id)
{
    if (out_class_id != NULL) {
        *out_class_id = 0u;
    }
    if (user == NULL || doc_id == NMO_OBJECT_ID_NONE) {
        return NULL;
    }
    export_proj_ctx_t *pctx = (export_proj_ctx_t *)user;
    return nmo_document_builder_find_object_state(pctx->builder, doc_id, out_class_id);
}

static nmo_status_t proj_serialize_state_chunk(
    void *user,
    nmo_class_id_t class_id,
    const void *state,
    uint32_t save_flags,
    nmo_chunk_t **out_chunk)
{
    if (out_chunk != NULL) {
        *out_chunk = NULL;
    }
    if (user == NULL || class_id == 0u || state == NULL || out_chunk == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    export_proj_ctx_t *pctx = (export_proj_ctx_t *)user;
    return nmo_document_builder_serialize_state_chunk(
        pctx->builder, class_id, state, save_flags, out_chunk);
}

static nmo_status_t export_stage_capture(const nmo_engine_t *engine, void *user)
{
    export_session_t *session = (export_session_t *)user;
    const nmo_engine_export_options_t *opts = session->options;
    const bool keep_runtime_flags =
        (opts->flags & NMO_ENGINE_EXPORT_INCLUDE_RUNTIME_FLAGS) != 0u;

    export_candidate_t *candidates = NULL;
    size_t count = 0u;
    nmo_status_t status = collect_export_candidates(
        engine, opts, &candidates, &count, &session->stats);
    if (status != NMO_OK) {
        return status;
    }
    if (count > (size_t)INT32_MAX) {
        eng_storage_free(engine->host_allocator, candidates);
        return NMO_ERR_LIMIT_EXCEEDED;
    }

    /* The serializer filter names document IDs, assigned consecutively from one. */
    const nmo_save_options_t *save = session->save_options;
    bool filtered = save != NULL && save->include_ids != NULL && save->include_count > 0;
    size_t selected_count = filtered ? save->include_count : count;
    for (size_t i = 0; i < selected_count; ++i) {
        size_t slot = filtered ? (size_t)save->include_ids[i] - 1u : i;
        if (slot < count && candidates[slot].class_id == NMO_CID_LEVEL) {
            session->has_level = true;
            break;
        }
    }

    session->engine_to_export.allocator = engine->host_allocator;
    eng_export_graph_ctx_t graph_ctx;
    memset(&graph_ctx, 0, sizeof(graph_ctx));
    eng_export_scene_ctx_t scene_ctx;
    memset(&scene_ctx, 0, sizeof(scene_ctx));
    nmo_engine_export_id_entry_t *id_entries = NULL;
    void **exported_states = NULL;
    eng_export_module_remap_t *module_remaps = NULL;

    if (count > 0u) {
        if (!eng_map_reserve(&session->engine_to_export, count)) {
            status = NMO_ERR_NOMEM;
            goto cleanup;
        }
        id_entries = (nmo_engine_export_id_entry_t *)eng_storage_calloc(
            engine->host_allocator, count, sizeof(*id_entries));
        exported_states = (void **)eng_storage_calloc(
            engine->host_allocator, count, sizeof(*exported_states));
        if (id_entries == NULL || exported_states == NULL) {
            status = NMO_ERR_NOMEM;
            goto cleanup;
        }
        for (size_t i = 0u; i < count; ++i) {
            nmo_object_id_t doc_id = (nmo_object_id_t)(i + 1u);
            candidates[i].document_id = doc_id;
            if (!eng_map_put(&session->engine_to_export, candidates[i].engine_id,
                             (int32_t)doc_id)) {
                status = NMO_ERR_NOMEM;
                goto cleanup;
            }
            id_entries[i] = (nmo_engine_export_id_entry_t){
                .engine_id = candidates[i].engine_id,
                .document_id = doc_id,
                .class_id = candidates[i].class_id,
            };
        }
    }

    size_t mod_count = engine->modules.count > 0u ? engine->modules.count : 1u;
    module_remaps = (eng_export_module_remap_t *)eng_storage_calloc(
        engine->host_allocator, mod_count, sizeof(*module_remaps));
    session->remap_scratch = nmo_arena_create(engine->host_allocator, 8192u);
    if (module_remaps == NULL || session->remap_scratch == NULL) {
        status = NMO_ERR_NOMEM;
        goto cleanup;
    }

    session->engine_to_export_remap = nmo_id_remap_create(session->remap_scratch);
    session->engine_to_export_file_index_remap = nmo_id_remap_create(session->remap_scratch);
    if (session->engine_to_export_remap == NULL ||
        session->engine_to_export_file_index_remap == NULL) {
        status = NMO_ERR_NOMEM;
        goto cleanup;
    }
    for (size_t i = 0u; i < count; ++i) {
        status = nmo_id_remap_add(
            session->engine_to_export_remap,
            candidates[i].engine_id,
            candidates[i].document_id);
        if (status != NMO_OK) {
            goto cleanup;
        }
        status = nmo_id_remap_add(
            session->engine_to_export_file_index_remap,
            candidates[i].engine_id,
            (nmo_object_id_t)(candidates[i].document_id - 1u));
        if (status != NMO_OK) {
            goto cleanup;
        }
    }

    status = build_module_remaps(
        engine, &session->engine_to_export, session->remap_scratch, module_remaps);
    if (status != NMO_OK) {
        goto cleanup;
    }

    nmo_document_desc_t doc_desc = opts->document_desc != NULL
        ? *opts->document_desc
        : (nmo_document_desc_t){0};
    if (doc_desc.allocator == NULL) {
        doc_desc.allocator = engine->host_allocator;
    }
    nmo_file_info_t file_info = resolve_export_file_info(engine, opts);
    doc_desc.file_info = &file_info;

    uint32_t builder_flags =
        (opts->flags & NMO_ENGINE_EXPORT_ALLOW_OPAQUE_CHUNK_SHIFT) != 0u
            ? NMO_DOCUMENT_BUILD_ALLOW_OPAQUE_CHUNK_SHIFT
            : NMO_DOCUMENT_BUILD_DEFAULT;

    status = nmo_document_builder_create(
        engine->context, &doc_desc, builder_flags, &session->builder);
    if (status != NMO_OK) {
        goto cleanup;
    }
    if (count > 0u) {
        status = nmo_document_builder_reserve_objects(session->builder, count);
        if (status != NMO_OK) {
            goto cleanup;
        }
    }

    if (opts->on_id_map != NULL) {
        status = opts->on_id_map(opts->on_id_map_user_data, id_entries, count);
        if (status != NMO_OK) {
            goto cleanup;
        }
    }

    /* Pass A: materialize real engine objects at contiguous document IDs 1..count. */
    for (size_t i = 0u; i < count; ++i) {
        const export_candidate_t *cand = &candidates[i];
        const eng_module_t *mod =
            cand->module_index >= 0 && (size_t)cand->module_index < engine->modules.count
                ? &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[cand->module_index]
                : NULL;
        uint32_t obj_flags = sanitize_export_flags(
            nmo_world_flags(engine->world, cand->engine_id),
            cand->class_id,
            keep_runtime_flags);
        obj_flags = eng_export_graph_adjust_object_flags(
            engine, &session->engine_to_export, cand->engine_id, cand->class_id,
            obj_flags, keep_runtime_flags);
        nmo_document_build_object_desc_t obj_desc = {
            .id = cand->document_id,
            .class_id = cand->class_id,
            .name = nmo_world_name(engine->world, cand->engine_id),
            .flags = obj_flags,
            .save_flags = cand->source_obj != NULL ? cand->source_obj->save_flags : 0u,
            .creation_flags = cand->source_obj != NULL ? cand->source_obj->creation_flags : 0u,
            .type_guid = resolve_object_type_guid(cand),
            .file_id = cand->document_id,
        };

        if (cand->source_kind == EXPORT_SRC_WORLD_STATE ||
            cand->source_kind == EXPORT_SRC_DOC_STATE) {
            bool from_doc = cand->source_kind == EXPORT_SRC_DOC_STATE;
            export_id_map_ctx_t map_ctx = {
                .source_module = from_doc ? mod : NULL,
                .engine_to_export = &session->engine_to_export,
            };
            const void *src_ptr = from_doc
                ? nmo_object_get_state(cand->source_obj)
                : cand->world_state;
            size_t src_size = from_doc ? cand->source_obj->state_size : 0u;
            void *copied_state = NULL;
            status = nmo_document_builder_add_object_copy(
                session->builder, &obj_desc, src_ptr, src_size,
                map_exported_id, &map_ctx, &copied_state);
            if (status == NMO_OK && !keep_runtime_flags && copied_state != NULL) {
                sanitize_exported_object_state(cand->class_id, copied_state);
            }
            if (status == NMO_OK) {
                exported_states[i] = copied_state;
            }
        } else {
            if (cand->module_index < 0 ||
                (size_t)cand->module_index >= engine->modules.count) {
                status = NMO_ERR_INVALID_STATE;
                goto cleanup;
            }
            const eng_export_module_remap_t *mod_remap = &module_remaps[cand->module_index];
            nmo_document_build_chunk_mode_t mode = mod_remap->identity_preserved
                ? NMO_DOCUMENT_BUILD_CHUNK_SELF_CONTAINED
                : NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED;
            nmo_document_build_chunk_remap_t chunk_remap = {
                .file_index_remap = mod_remap->file_index_remap,
                .object_id_remap = mod_remap->object_id_remap,
            };
            status = nmo_document_builder_add_object_chunk(
                session->builder, &obj_desc, cand->source_obj->chunk, mode,
                mod_remap->identity_preserved ? NULL : &chunk_remap);
        }
        if (status != NMO_OK) {
            goto cleanup;
        }
    }

    /* Pass B: project live behavior graphs, kernel sidecars, domain sidecars, and
       scenes/levels/ICs onto exported states, appending synthetic parameter objects
       at count + 1.. without disturbing 1..count source alignment. */
    if (count > 0u) {
        export_proj_ctx_t proj_ctx = {
            .builder = session->builder,
            .engine_to_export = &session->engine_to_export,
            .next_synth_id = (nmo_object_id_t)(count + 1u),
            .keep_runtime_flags = keep_runtime_flags,
        };
        const eng_export_context_t exp_ctx = {
            .arena = nmo_document_builder_get_arena(session->builder),
            .map_id = proj_map_id,
            .add_synthetic_object = proj_add_synthetic_object,
            .find_exported_state = proj_find_exported_state,
            .serialize_state_chunk = proj_serialize_state_chunk,
            .user = &proj_ctx,
        };
        status = eng_export_graph_init(engine, &exp_ctx, keep_runtime_flags, &graph_ctx);
        if (status != NMO_OK) {
            goto cleanup;
        }
        status = eng_export_scene_init(
            engine, session->builder, &exp_ctx, module_remaps, mod_count,
            session->engine_to_export_remap, &scene_ctx);
        if (status != NMO_OK) {
            goto cleanup;
        }
        for (size_t i = 0u; i < count; ++i) {
            if (exported_states[i] == NULL) {
                continue;
            }
            const export_candidate_t *cand = &candidates[i];
            const eng_module_t *mod =
                cand->module_index >= 0 && (size_t)cand->module_index < engine->modules.count
                    ? &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[cand->module_index]
                    : NULL;
            const eng_export_module_remap_t *mod_remap =
                cand->module_index >= 0 && (size_t)cand->module_index < mod_count
                    ? &module_remaps[cand->module_index]
                    : NULL;
            const eng_export_graph_source_t graph_src = {
                .document_id = cand->document_id,
                .source_module = mod,
                .source_obj = cand->source_obj,
                .from_doc_state = cand->source_kind == EXPORT_SRC_DOC_STATE,
                .module_identity_preserved =
                    mod_remap != NULL ? mod_remap->identity_preserved : false,
                .module_object_id_remap =
                    mod_remap != NULL ? mod_remap->object_id_remap : NULL,
            };
            status = eng_export_project_graph_object(
                &graph_ctx,
                cand->engine_id,
                cand->class_id,
                &graph_src,
                exported_states[i]);
            if (status != NMO_OK) {
                goto cleanup;
            }
            status = eng_export_project_kernel_sidecars(
                engine, cand->engine_id, cand->class_id, exported_states[i], &exp_ctx);
            if (status != NMO_OK) {
                goto cleanup;
            }
        }
        /* Material effects can refer to parameters that follow them in the file.
           Compare against their final projected values regardless of candidate order. */
        for (size_t i = 0; i < count; ++i) {
            if (exported_states[i] == NULL) continue;
            const export_candidate_t *cand = &candidates[i];
            status = eng_object_kinds_export(
                engine, cand->engine_id, cand->class_id, exported_states[i], &exp_ctx);
            if (status != NMO_OK) {
                goto cleanup;
            }
            if (cand->class_id != NMO_CID_LEVEL) {
                status = eng_export_project_scene_object(
                    &scene_ctx, cand->engine_id, cand->class_id, cand->module_index,
                    exported_states[i]);
                if (status != NMO_OK) {
                    goto cleanup;
                }
            }
            if (!keep_runtime_flags) {
                sanitize_exported_object_state(cand->class_id, exported_states[i]);
            }
        }
        /* Project CKLevel after CKScene so embedded level_scene mirrors the already
           projected exported CKScene state without duplicating synthetic objects. */
        for (size_t i = 0u; i < count; ++i) {
            if (exported_states[i] == NULL || candidates[i].class_id != NMO_CID_LEVEL) {
                continue;
            }
            const export_candidate_t *cand = &candidates[i];
            status = eng_export_project_scene_object(
                &scene_ctx, cand->engine_id, cand->class_id, cand->module_index,
                exported_states[i]);
            if (status != NMO_OK) {
                goto cleanup;
            }
        }
        session->extra_unremappable_raw_chunks =
            graph_ctx.unremappable_interface_chunks + scene_ctx.unremappable_ic_chunks;
        eng_export_scene_dispose(&scene_ctx);
        eng_export_graph_dispose(&graph_ctx);
    }

    const bool strict_fidelity = session->save_options != NULL &&
        (session->save_options->flags & NMO_SAVE_STRICT_FIDELITY) != 0;
    for (size_t i = 0; i < count; ++i) {
        const export_candidate_t *cand = &candidates[i];
        if (exported_states[i] == NULL || cand->source_obj == NULL) continue;
        const eng_module_t *mod = &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[cand->module_index];
        status = nmo_document_builder_preserve_object_residue(
            session->builder, cand->document_id, mod->document, cand->source_obj->id,
            module_remaps[cand->module_index].file_index_remap, strict_fidelity);
        if (status != NMO_OK) goto cleanup;
    }

    /* Carry source metadata before manager SaveData replaces its records. */
    status = merge_module_file_states(
        engine, session->builder, &session->engine_to_export, module_remaps);

cleanup:
    eng_export_scene_dispose(&scene_ctx);
    eng_export_graph_dispose(&graph_ctx);
    if (status != NMO_OK && session->builder != NULL) {
        nmo_document_builder_destroy(session->builder);
        session->builder = NULL;
    }
    eng_storage_free(engine->host_allocator, module_remaps);
    eng_storage_free(engine->host_allocator, (void *)exported_states);
    eng_storage_free(engine->host_allocator, id_entries);
    eng_storage_free(engine->host_allocator, candidates);
    return status;
}

static nmo_status_t export_stage_managers(const nmo_engine_t *engine, void *user)
{
    export_session_t *session = user;
    return eng_export_emit_authoritative_managers(engine, session->builder, session->has_level);
}

static nmo_status_t export_stage_write(const nmo_engine_t *engine, void *user)
{
    (void)engine;
    export_session_t *session = (export_session_t *)user;
    if (session->manager_error != NMO_OK) return session->manager_error;
    if (session->builder == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_document_t *doc = NULL;
    nmo_status_t status = nmo_document_builder_finish(
        session->builder, &doc, &session->build_stats);
    session->has_build_stats = true;

    nmo_document_builder_destroy(session->builder);
    session->builder = NULL;

    if (status != NMO_OK) {
        if (doc != NULL) {
            nmo_document_release(doc);
        }
        return status;
    }

    if (session->extra_unremappable_raw_chunks > 0u &&
        (session->options->flags & NMO_ENGINE_EXPORT_ALLOW_OPAQUE_CHUNK_SHIFT) == 0u) {
        nmo_document_release(doc);
        return NMO_ERR_VALIDATION_FAILED;
    }

    if (session->save_path != NULL) {
        status = nmo_document_save_file(doc, session->save_path, session->save_options);
        nmo_document_release(doc);
        return status;
    }

    session->exported_doc = doc;
    return NMO_OK;
}

static nmo_status_t resolve_export_options(
    const nmo_engine_export_options_t *options,
    nmo_engine_export_options_t *out_resolved)
{
    *out_resolved = nmo_engine_export_options_default();
    if (options == NULL) {
        return NMO_OK;
    }
    if (options->struct_size != 0u && options->struct_size != sizeof(*out_resolved)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_resolved = *options;
    out_resolved->struct_size = sizeof(*out_resolved);
    if ((out_resolved->flags & ~EXPORT_KNOWN_FLAGS) != 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (out_resolved->include_count > 0u && out_resolved->include_ids == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (out_resolved->dependencies != NULL) {
        const nmo_engine_export_dependencies_t *deps = out_resolved->dependencies;
        switch (deps->mode) {
        case NMO_ENGINE_EXPORT_DEPS_DEFAULT:
        case NMO_ENGINE_EXPORT_DEPS_NONE:
        case NMO_ENGINE_EXPORT_DEPS_FULL:
        case NMO_ENGINE_EXPORT_DEPS_CUSTOM:
            break;
        default:
            return NMO_ERR_INVALID_ARGUMENT;
        }
        if (deps->override_count > 0u &&
            (deps->overrides == NULL || deps->mode != NMO_ENGINE_EXPORT_DEPS_CUSTOM)) {
            return NMO_ERR_INVALID_ARGUMENT;
        }
        for (size_t i = 0u; i < deps->override_count; ++i) {
            if (deps->overrides[i].class_id == 0u) {
                return NMO_ERR_INVALID_ARGUMENT;
            }
        }
    }
    return NMO_OK;
}

static nmo_status_t run_export_session(
    nmo_engine_t *engine,
    const nmo_engine_export_options_t *options,
    const char *save_path,
    const nmo_save_options_t *save_options,
    nmo_document_t **out_document,
    nmo_engine_export_stats_t *out_stats)
{
    if (out_document != NULL) {
        *out_document = NULL;
    }
    if (out_stats != NULL) {
        memset(out_stats, 0, sizeof(*out_stats));
    }

    nmo_engine_export_options_t resolved;
    nmo_status_t status = resolve_export_options(options, &resolved);
    if (status != NMO_OK) {
        return status;
    }

    export_session_t session;
    memset(&session, 0, sizeof(session));
    session.options = &resolved;
    session.save_options = save_options;
    session.save_path = save_path;

    const nmo_engine_save_callbacks_t callbacks = {
        .prepare = export_stage_prepare,
        .capture_objects = export_stage_capture,
        .write = export_stage_write,
        .user = &session,
    };
    const bool run_hooks = (resolved.flags & NMO_ENGINE_EXPORT_NO_SAVE_HOOKS) == 0u;
    const bool bind_save_export =
        run_hooks && eng_engine_on_owner_thread(engine) &&
        engine->active_save_export == NULL && !engine->saving;
    if (bind_save_export) {
        engine->active_save_export = &session;
    }
    status = eng_engine_save_ex(engine, &callbacks, export_stage_managers, run_hooks);
    if (bind_save_export) {
        engine->active_save_export = NULL;
    }

    if (session.builder != NULL) {
        nmo_document_builder_destroy(session.builder);
        session.builder = NULL;
    }
    if (session.remap_scratch != NULL) {
        nmo_arena_destroy(session.remap_scratch);
        session.remap_scratch = NULL;
        session.engine_to_export_remap = NULL;
        session.engine_to_export_file_index_remap = NULL;
    }
    eng_map_release(&session.engine_to_export);

    if (session.has_build_stats) {
        session.stats.exported_objects = session.build_stats.object_count;
        session.stats.state_objects = session.build_stats.state_objects;
        session.stats.raw_chunk_objects = session.build_stats.raw_chunk_objects;
        session.stats.unremappable_raw_chunks =
            session.build_stats.unremappable_raw_chunks + session.extra_unremappable_raw_chunks;
        session.stats.manager_chunks = session.build_stats.manager_chunks;
        session.stats.plugin_deps = session.build_stats.plugin_deps;
        session.stats.included_files = session.build_stats.included_files;
    } else if (session.extra_unremappable_raw_chunks > 0u) {
        session.stats.unremappable_raw_chunks = session.extra_unremappable_raw_chunks;
    }

    if (status != NMO_OK && session.exported_doc != NULL) {
        nmo_document_release(session.exported_doc);
        session.exported_doc = NULL;
    }
    if (out_stats != NULL) {
        *out_stats = session.stats;
    }
    if (status == NMO_OK && out_document != NULL) {
        *out_document = session.exported_doc;
    }
    return status;
}

nmo_engine_export_options_t nmo_engine_export_options_default(void)
{
    nmo_engine_export_options_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.struct_size = sizeof(opts);
    return opts;
}

nmo_status_t nmo_engine_export_document(
    nmo_engine_t *engine,
    const nmo_engine_export_options_t *options,
    nmo_document_t **out_document,
    nmo_engine_export_stats_t *out_stats)
{
    if (out_document != NULL) {
        *out_document = NULL;
    }
    if (out_stats != NULL) {
        memset(out_stats, 0, sizeof(*out_stats));
    }
    if (engine == NULL || out_document == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return run_export_session(engine, options, NULL, NULL, out_document, out_stats);
}

nmo_status_t nmo_engine_save_file(
    nmo_engine_t *engine,
    const char *path,
    const nmo_engine_export_options_t *export_options,
    const nmo_save_options_t *save_options,
    nmo_engine_export_stats_t *out_stats)
{
    if (out_stats != NULL) {
        memset(out_stats, 0, sizeof(*out_stats));
    }
    if (engine == NULL || path == NULL || path[0] == '\0') {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return run_export_session(engine, export_options, path, save_options, NULL, out_stats);
}

nmo_object_id_t nmo_engine_save_map_object_id(
    const nmo_engine_t *engine,
    nmo_object_id_t engine_id)
{
    if (engine == NULL || engine_id == NMO_OBJECT_ID_NONE ||
        !eng_engine_on_owner_thread(engine) || !engine->in_save_data ||
        engine->active_save_export == NULL) {
        return NMO_OBJECT_ID_NONE;
    }
    int32_t mapped = eng_map_get(&engine->active_save_export->engine_to_export, engine_id);
    return mapped > 0 ? (nmo_object_id_t)mapped : NMO_OBJECT_ID_NONE;
}

static nmo_status_t manager_result(export_session_t *session, nmo_status_t result)
{
    if (session->manager_error == NMO_OK) session->manager_error = result;
    return result;
}

nmo_status_t nmo_engine_save_abort(nmo_engine_t *engine, nmo_status_t reason)
{
    if (reason == NMO_OK || engine == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (!eng_engine_on_owner_thread(engine) || !engine->in_save_data ||
        engine->active_save_export == NULL) return NMO_ERR_INVALID_STATE;
    return manager_result(engine->active_save_export, reason);
}

nmo_status_t nmo_engine_save_begin_manager_chunk(
    nmo_engine_t *engine,
    nmo_arena_t *arena,
    nmo_chunk_t **out_chunk)
{
    if (out_chunk != NULL) {
        *out_chunk = NULL;
    }
    if (engine == NULL || arena == NULL || out_chunk == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (!eng_engine_on_owner_thread(engine) || !engine->in_save_data ||
        engine->active_save_export == NULL ||
        engine->active_save_export->builder == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    return manager_result(engine->active_save_export, nmo_document_builder_begin_manager_chunk(
        engine->active_save_export->builder, arena, out_chunk));
}

nmo_status_t nmo_engine_save_emit_manager_chunk(
    nmo_engine_t *engine,
    nmo_guid_t guid,
    const nmo_chunk_t *chunk,
    uint32_t manager_flags,
    bool remap_engine_ids)
{
    if (engine == NULL || chunk == NULL || nmo_guid_is_null(guid)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (!eng_engine_on_owner_thread(engine) || !engine->in_save_data ||
        engine->active_save_export == NULL ||
        engine->active_save_export->builder == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    if (remap_engine_ids && (chunk->chunk_options & NMO_CHUNK_OPTION_FILE) != 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    export_session_t *session = engine->active_save_export;
    if (!remap_engine_ids) {
        const uint32_t out_flags = (chunk->chunk_options & NMO_CHUNK_OPTION_FILE) != 0u
            ? (manager_flags & ~(uint32_t)NMO_MANAGER_DATA_FLAG_ORIGINAL_NO_FILE)
            : manager_flags;
        return manager_result(session, nmo_document_builder_add_manager_chunk(
            session->builder,
            guid,
            chunk,
            out_flags,
            NMO_DOCUMENT_BUILD_MANAGER_REPLACE,
            NMO_DOCUMENT_BUILD_CHUNK_SELF_CONTAINED,
            NULL));
    }

    nmo_arena_t *tmp = nmo_arena_create(engine->host_allocator, 4096u);
    if (tmp == NULL) {
        return manager_result(session, NMO_ERR_NOMEM);
    }
    nmo_chunk_t *prepared = nmo_chunk_clone(chunk, tmp);
    if (prepared == NULL) {
        nmo_arena_destroy(tmp);
        return manager_result(session, NMO_ERR_NOMEM);
    }
    prepared->chunk_options |= NMO_CHUNK_OPTION_FILE;

    const nmo_document_build_chunk_remap_t remap = {
        .file_index_remap = session->engine_to_export_file_index_remap,
        .object_id_remap = session->engine_to_export_remap,
    };
    const uint32_t out_flags =
        manager_flags & ~(uint32_t)NMO_MANAGER_DATA_FLAG_ORIGINAL_NO_FILE;
    nmo_status_t st = nmo_document_builder_add_manager_chunk(
        session->builder,
        guid,
        prepared,
        out_flags,
        NMO_DOCUMENT_BUILD_MANAGER_REPLACE,
        NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED,
        &remap);
    nmo_arena_destroy(tmp);
    return manager_result(session, st);
}

nmo_status_t nmo_engine_save_emit_manager_state(
    nmo_engine_t *engine,
    nmo_guid_t guid,
    const void *manager_state,
    uint32_t manager_flags)
{
    if (engine == NULL || manager_state == NULL || nmo_guid_is_null(guid)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (!eng_engine_on_owner_thread(engine) || !engine->in_save_data ||
        engine->active_save_export == NULL ||
        engine->active_save_export->builder == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    return manager_result(engine->active_save_export, nmo_document_builder_add_manager_state(
        engine->active_save_export->builder,
        guid,
        manager_state,
        manager_flags,
        NMO_DOCUMENT_BUILD_MANAGER_REPLACE));
}

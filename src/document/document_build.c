/**
 * @file document_build.c
 * @brief Incremental builder for standalone documents from states and raw chunks.
 */

#include "document/nmo_document_build.h"

#include "document_internal.h"
#include "../core/arena_internal.h"
#include "core/nmo_allocator_util.h"
#include "core/nmo_utils.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_chunk_residue.h"
#include "format/nmo_data.h"
#include "format/nmo_id_remap.h"
#include "nmo_runtime_kernel.h"
#include "object/nmo_object_index.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_object_system.h"
#include "object/nmo_shadow_storage.h"
#include "object/nmo_serialize_context.h"
#include "type/nmo_type_system.h"

#include <string.h>

#define BUILDER_KNOWN_FLAGS ((uint32_t)NMO_DOCUMENT_BUILD_ALLOW_OPAQUE_CHUNK_SHIFT)
#define BUILDER_DEFAULT_ARENA_BLOCK (64u * 1024u)
#define BUILDER_SCRATCH_ARENA_BLOCK (16u * 1024u)

typedef struct builder_manager_entry {
    nmo_guid_t guid;
    nmo_chunk_t *chunk;
    uint32_t flags;
    bool opaque_shifted;
} builder_manager_entry_t;

struct nmo_document_builder {
    nmo_document_t *document;
    nmo_allocator_t allocator;
    nmo_arena_t *scratch;
    uint32_t flags;
    nmo_plugin_dep_t *plugin_deps;
    size_t plugin_dep_count;
    size_t plugin_dep_capacity;
    builder_manager_entry_t *managers;
    size_t manager_count;
    size_t manager_capacity;
    size_t state_objects;
    size_t raw_chunk_objects;
    size_t opaque_object_chunks;
    nmo_chunk_file_context_t *file_context;
    size_t mapped_object_count;
    bool finished;
};

static nmo_object_id_t identity_id_map(void *user, nmo_object_id_t id)
{
    (void)user;
    return id;
}

static bool valid_chunk_mode(nmo_document_build_chunk_mode_t mode)
{
    return mode == NMO_DOCUMENT_BUILD_CHUNK_SELF_CONTAINED ||
           mode == NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED;
}

static bool valid_manager_policy(nmo_document_build_manager_policy_t policy)
{
    return policy == NMO_DOCUMENT_BUILD_MANAGER_REPLACE ||
           policy == NMO_DOCUMENT_BUILD_MANAGER_KEEP_EXISTING;
}

static nmo_status_t builder_ensure_scratch(nmo_document_builder_t *builder)
{
    if (builder->scratch == NULL) {
        builder->scratch = nmo_arena_create(
            &builder->allocator, BUILDER_SCRATCH_ARENA_BLOCK);
        if (builder->scratch == NULL) {
            return NMO_ERR_NOMEM;
        }
    } else {
        nmo_arena_reset(builder->scratch);
    }
    return NMO_OK;
}

static nmo_status_t builder_build_object_remaps(
    const nmo_document_t *doc,
    nmo_arena_t *arena,
    nmo_id_remap_t **out_rt_to_file,
    nmo_id_remap_t **out_file_to_rt)
{
    nmo_id_remap_t *rt_to_file = NULL;
    nmo_id_remap_t *file_to_rt = NULL;
    if (out_rt_to_file != NULL) {
        *out_rt_to_file = NULL;
        rt_to_file = nmo_id_remap_create(arena);
        if (rt_to_file == NULL) {
            return NMO_ERR_NOMEM;
        }
    }
    if (out_file_to_rt != NULL) {
        *out_file_to_rt = NULL;
        file_to_rt = nmo_id_remap_create(arena);
        if (file_to_rt == NULL) {
            return NMO_ERR_NOMEM;
        }
    }
    if (doc != NULL && doc->repository != NULL) {
        size_t obj_count = nmo_object_repository_get_count(doc->repository);
        for (size_t i = 0u; i < obj_count; ++i) {
            const nmo_object_t *obj =
                nmo_object_repository_get_by_index(doc->repository, i);
            if (obj == NULL) {
                continue;
            }
            nmo_object_id_t doc_id = nmo_object_get_id(obj);
            if (doc_id == NMO_OBJECT_ID_NONE) {
                continue;
            }
            if (rt_to_file != NULL) {
                nmo_status_t st = nmo_id_remap_add(rt_to_file, doc_id, (nmo_object_id_t)i);
                if (st != NMO_OK) {
                    return st;
                }
            }
            if (file_to_rt != NULL) {
                nmo_status_t st = nmo_id_remap_add(file_to_rt, (nmo_object_id_t)i, doc_id);
                if (st != NMO_OK) {
                    return st;
                }
            }
        }
    }
    if (out_rt_to_file != NULL) {
        *out_rt_to_file = rt_to_file;
    }
    if (out_file_to_rt != NULL) {
        *out_file_to_rt = file_to_rt;
    }
    return NMO_OK;
}

/* Object order is append-only. A context published on a finished chunk must
   outlive the builder, including when another object is added later. */
static nmo_status_t builder_ensure_file_context(nmo_document_builder_t *builder)
{
    nmo_document_t *doc = builder->document;
    size_t count = nmo_object_repository_get_count(doc->repository);
    if (builder->file_context != NULL && builder->mapped_object_count == count) return NMO_OK;
    nmo_chunk_file_context_t *ctx = nmo_arena_alloc(
        doc->arena, sizeof(*ctx), _Alignof(nmo_chunk_file_context_t));
    if (ctx == NULL) return NMO_ERR_NOMEM;
    nmo_id_remap_t *to_file, *from_file;
    NMO_RETURN_IF_ERROR(builder_build_object_remaps(doc, doc->arena, &to_file, &from_file));
    *ctx = (nmo_chunk_file_context_t){
        .runtime_to_file = to_file,
        .file_to_runtime = from_file,
        .ref_tokens = nmo_object_repository_ref_tokens(doc->repository),
    };
    builder->file_context = ctx;
    builder->mapped_object_count = count;
    return NMO_OK;
}

static nmo_status_t prepare_cloned_chunk(
    nmo_document_builder_t *builder,
    const nmo_chunk_t *source_chunk,
    uint32_t remap_flags,
    nmo_document_build_chunk_mode_t chunk_mode,
    const nmo_document_build_chunk_remap_t *chunk_remap,
    nmo_chunk_t **out_chunk,
    bool *out_opaque_shifted)
{
    *out_chunk = NULL;
    *out_opaque_shifted = false;

    if (source_chunk == NULL || !valid_chunk_mode(chunk_mode)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_chunk_t *cloned = nmo_chunk_clone(source_chunk, builder->document->arena);
    if (cloned == NULL) {
        return NMO_ERR_NOMEM;
    }
    nmo_chunk_clear_file_context_recursive(cloned);

    if (chunk_mode == NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED) {
        nmo_chunk_remap_info_t info = {0};
        nmo_status_t st = nmo_chunk_analyze_remap(cloned, remap_flags, &info);
        if (st != NMO_OK) {
            return st;
        }
        *out_opaque_shifted = info.has_opaque_file_data;
        if (info.needs_file_index_remap &&
            (chunk_remap == NULL || chunk_remap->file_index_remap == NULL)) {
            return NMO_ERR_INVALID_ARGUMENT;
        }
        if (info.needs_object_id_remap &&
            (chunk_remap == NULL || chunk_remap->object_id_remap == NULL)) {
            return NMO_ERR_INVALID_ARGUMENT;
        }
        if (info.needs_file_index_remap || info.needs_object_id_remap) {
            st = builder_ensure_scratch(builder);
            if (st != NMO_OK) {
                return st;
            }
            st = nmo_chunk_remap_mixed_ids(
                cloned,
                chunk_remap->file_index_remap,
                chunk_remap->object_id_remap,
                remap_flags,
                builder->scratch);
            if (st != NMO_OK) {
                return st;
            }
            nmo_chunk_clear_file_context_recursive(cloned);
        }
    }

    *out_chunk = cloned;
    return NMO_OK;
}

static nmo_status_t validate_new_object_desc(
    const nmo_document_builder_t *builder,
    const nmo_document_build_object_desc_t *desc)
{
    if (builder == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (builder->finished || builder->document == NULL ||
        builder->document->repository == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    if (desc == NULL || desc->id == NMO_OBJECT_ID_NONE || desc->class_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (nmo_object_repository_find_by_id(builder->document->repository, desc->id) != NULL) {
        return NMO_ERR_ALREADY_EXISTS;
    }
    return NMO_OK;
}

static nmo_object_t *create_object_shell(
    nmo_document_t *doc,
    const nmo_document_build_object_desc_t *desc,
    nmo_status_t *out_status)
{
    nmo_object_t *obj = nmo_object_create(&doc->allocator, desc->id, desc->class_id);
    if (obj == NULL) {
        *out_status = NMO_ERR_NOMEM;
        return NULL;
    }
    obj->flags = desc->flags;
    obj->save_flags = desc->save_flags;
    obj->creation_flags = desc->creation_flags;
    obj->type_guid = desc->type_guid;
    obj->file_id = desc->file_id;
    if (desc->name != NULL) {
        nmo_status_t st = nmo_object_set_name(obj, desc->name);
        if (st != NMO_OK) {
            nmo_object_destroy(obj);
            *out_status = st;
            return NULL;
        }
    }
    *out_status = NMO_OK;
    return obj;
}

nmo_status_t nmo_document_builder_create(
    nmo_context_t *ctx,
    const nmo_document_desc_t *desc,
    uint32_t flags,
    nmo_document_builder_t **out_builder)
{
    if (out_builder != NULL) {
        *out_builder = NULL;
    }
    if (ctx == NULL || out_builder == NULL || (flags & ~BUILDER_KNOWN_FLAGS) != 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_document_desc_t resolved = desc != NULL ? *desc : (nmo_document_desc_t){0};
    if (resolved.arena_block_size == 0) {
        resolved.arena_block_size = BUILDER_DEFAULT_ARENA_BLOCK;
    }

    nmo_document_t *document = nmo_document_create(ctx, &resolved);
    if (document == NULL) {
        return NMO_ERR_NOMEM;
    }
    /* Always keep deep-copied resizable arrays inside this document's own
     * allocator, even when desc->allocator was NULL (source arrays may live in
     * an engine checkpoint region whose lifetime ends before the export). */
    nmo_arena_use_destination_allocator_for_copies(document->arena);

    nmo_document_builder_t *builder = (nmo_document_builder_t *)nmo_alloc_zeroed_array(
        &document->allocator, 1u, sizeof(*builder), _Alignof(nmo_document_builder_t));
    if (builder == NULL) {
        nmo_document_release(document);
        return NMO_ERR_NOMEM;
    }

    builder->document = document;
    builder->allocator = document->allocator;
    builder->flags = flags;
    *out_builder = builder;
    return NMO_OK;
}

void nmo_document_builder_destroy(nmo_document_builder_t *builder)
{
    if (builder == NULL) {
        return;
    }
    nmo_allocator_t alloc = builder->allocator;
    if (builder->scratch != NULL) {
        nmo_arena_destroy(builder->scratch);
    }
    nmo_free(&alloc, builder->plugin_deps);
    nmo_free(&alloc, builder->managers);
    if (builder->document != NULL) {
        nmo_document_release(builder->document);
    }
    nmo_free(&alloc, builder);
}

nmo_arena_t *nmo_document_builder_get_arena(nmo_document_builder_t *builder)
{
    if (builder == NULL || builder->finished || builder->document == NULL) {
        return NULL;
    }
    return builder->document->arena;
}

nmo_status_t nmo_document_builder_reserve_objects(
    nmo_document_builder_t *builder,
    size_t count)
{
    if (builder == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (builder->finished || builder->document == NULL ||
        builder->document->repository == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    return nmo_object_repository_reserve(builder->document->repository, count);
}

nmo_status_t nmo_document_builder_set_file_info(
    nmo_document_builder_t *builder,
    const nmo_file_info_t *info)
{
    if (builder == NULL || info == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (builder->finished || builder->document == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    return nmo_document_internal_set_file_info(builder->document, info);
}

nmo_status_t nmo_document_builder_add_plugin_dep(
    nmo_document_builder_t *builder,
    nmo_plugin_dep_t dep)
{
    if (builder == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (builder->finished || builder->document == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    for (size_t i = 0; i < builder->plugin_dep_count; ++i) {
        nmo_plugin_dep_t *existing = &builder->plugin_deps[i];
        if (existing->category == dep.category && nmo_guid_equals(existing->guid, dep.guid)) {
            if (dep.version > existing->version) {
                existing->version = dep.version;
            }
            return NMO_OK;
        }
    }
    if (!nmo_reserve_items(&builder->allocator, (void **)&builder->plugin_deps,
                           builder->plugin_dep_count, &builder->plugin_dep_capacity,
                           builder->plugin_dep_count + 1u, sizeof(*builder->plugin_deps))) {
        return NMO_ERR_NOMEM;
    }
    builder->plugin_deps[builder->plugin_dep_count++] = dep;
    return NMO_OK;
}

nmo_status_t nmo_document_builder_add_included_file(
    nmo_document_builder_t *builder,
    const char *name,
    const void *data,
    uint32_t size,
    const nmo_included_file_metadata_t *meta)
{
    if (builder == NULL || name == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (builder->finished || builder->document == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    nmo_included_file_metadata_t clean_meta;
    const nmo_included_file_metadata_t *meta_ptr = NULL;
    if (meta != NULL) {
        clean_meta = *meta;
        clean_meta.attributes &= ~NMO_INCLUDED_FILE_ATTR_BORROWED;
        meta_ptr = &clean_meta;
    }
    return nmo_document_internal_add_included_file_ex(
        builder->document, name, data, size, meta_ptr);
}

static bool find_manager_entry(
    const nmo_document_builder_t *builder,
    nmo_guid_t guid,
    size_t *out_index)
{
    for (size_t i = 0; i < builder->manager_count; ++i) {
        if (nmo_guid_equals(builder->managers[i].guid, guid)) {
            *out_index = i;
            return true;
        }
    }
    return false;
}

static nmo_status_t store_manager_entry(
    nmo_document_builder_t *builder,
    nmo_guid_t guid,
    nmo_chunk_t *chunk,
    uint32_t manager_flags,
    bool opaque_shifted,
    bool found,
    size_t existing_index)
{
    uint32_t sanitized_flags = manager_flags & ~NMO_MANAGER_DATA_FLAG_DISPATCHED;
    if (found) {
        builder_manager_entry_t *entry = &builder->managers[existing_index];
        entry->chunk = chunk;
        entry->flags = sanitized_flags;
        entry->opaque_shifted = opaque_shifted;
        return NMO_OK;
    }

    if (!nmo_reserve_items(&builder->allocator, (void **)&builder->managers,
                           builder->manager_count, &builder->manager_capacity,
                           builder->manager_count + 1u, sizeof(*builder->managers))) {
        return NMO_ERR_NOMEM;
    }
    builder->managers[builder->manager_count++] = (builder_manager_entry_t){
        .guid = guid,
        .chunk = chunk,
        .flags = sanitized_flags,
        .opaque_shifted = opaque_shifted,
    };
    return NMO_OK;
}

nmo_status_t nmo_document_builder_add_manager_chunk(
    nmo_document_builder_t *builder,
    nmo_guid_t guid,
    const nmo_chunk_t *source_chunk,
    uint32_t manager_flags,
    nmo_document_build_manager_policy_t policy,
    nmo_document_build_chunk_mode_t chunk_mode,
    const nmo_document_build_chunk_remap_t *chunk_remap)
{
    if (builder == NULL || source_chunk == NULL ||
        !valid_manager_policy(policy) || !valid_chunk_mode(chunk_mode)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (builder->finished || builder->document == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    size_t existing_index = 0u;
    bool found = find_manager_entry(builder, guid, &existing_index);
    if (found && policy == NMO_DOCUMENT_BUILD_MANAGER_KEEP_EXISTING) {
        return NMO_OK;
    }

    uint32_t remap_flags = (manager_flags & NMO_MANAGER_DATA_FLAG_ORIGINAL_NO_FILE) != 0u
        ? NMO_CHUNK_REMAP_ORIGINAL_NO_FILE
        : NMO_CHUNK_REMAP_DEFAULT;
    nmo_chunk_t *cloned = NULL;
    bool opaque_shifted = false;
    nmo_status_t st = prepare_cloned_chunk(
        builder, source_chunk, remap_flags, chunk_mode, chunk_remap,
        &cloned, &opaque_shifted);
    if (st != NMO_OK) {
        return st;
    }

    return store_manager_entry(
        builder, guid, cloned, manager_flags, opaque_shifted, found, existing_index);
}

nmo_status_t nmo_document_builder_add_manager_state(
    nmo_document_builder_t *builder,
    nmo_guid_t guid,
    const void *manager_state,
    uint32_t manager_flags,
    nmo_document_build_manager_policy_t policy)
{
    if (builder == NULL || manager_state == NULL ||
        nmo_guid_is_null(guid) || !valid_manager_policy(policy)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (builder->finished || builder->document == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    size_t existing_index = 0u;
    bool found = find_manager_entry(builder, guid, &existing_index);
    if (found && policy == NMO_DOCUMENT_BUILD_MANAGER_KEEP_EXISTING) {
        return NMO_OK;
    }

    const nmo_type_registry_t *types =
        nmo_document_internal_type_registry(builder->document);
    const nmo_type_descriptor_t *type =
        types != NULL ? nmo_type_registry_find_by_guid(types, guid) : NULL;
    if (type == NULL || type->vtable == NULL || type->vtable->serialize == NULL) {
        return NMO_ERR_NOT_FOUND;
    }

    if (type->vtable->validate != NULL) {
        nmo_status_t val_st = type->vtable->validate(manager_state, type, NULL);
        if (val_st != NMO_OK) {
            return val_st;
        }
    }

    nmo_status_t st = builder_ensure_scratch(builder);
    if (st != NMO_OK) {
        return st;
    }

    nmo_id_remap_t *rt_to_file = NULL;
    st = builder_build_object_remaps(
        builder->document, builder->scratch, &rt_to_file, NULL);
    if (st != NMO_OK) {
        return st;
    }

    nmo_chunk_t *chunk = nmo_chunk_create(builder->document->arena);
    if (chunk == NULL) {
        return NMO_ERR_NOMEM;
    }
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    const nmo_chunk_file_context_t file_ctx = {
        .file_to_runtime = NULL,
        .runtime_to_file = rt_to_file,
        .ref_tokens = NULL,
    };
    nmo_chunk_set_file_context(chunk, &file_ctx);

    nmo_serialize_context_t ser_ctx = nmo_serialize_context_create_with_scratch(
        builder->document->arena,
        builder->scratch,
        builder->document->repository,
        NMO_SERIALIZE_FLAG_NONE,
        0);
    ser_ctx.type_registry = types;

    st = nmo_chunk_start_write(chunk);
    if (st == NMO_OK) {
        st = type->vtable->serialize(manager_state, chunk, type, &ser_ctx);
    }
    nmo_chunk_clear_file_context_recursive(chunk);
    if (st != NMO_OK) {
        nmo_chunk_destroy(chunk);
        return st;
    }
    nmo_chunk_close(chunk);

    const uint32_t out_flags =
        manager_flags & ~(uint32_t)NMO_MANAGER_DATA_FLAG_ORIGINAL_NO_FILE;
    return store_manager_entry(
        builder, guid, chunk, out_flags, false, found, existing_index);
}

nmo_status_t nmo_document_builder_begin_manager_chunk(
    nmo_document_builder_t *builder,
    nmo_arena_t *arena,
    nmo_chunk_t **out_chunk)
{
    if (out_chunk != NULL) {
        *out_chunk = NULL;
    }
    if (builder == NULL || arena == NULL || out_chunk == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (builder->finished || builder->document == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_id_remap_t *rt_to_file = NULL;
    nmo_status_t st = builder_build_object_remaps(
        builder->document, arena, &rt_to_file, NULL);
    if (st != NMO_OK) {
        return st;
    }

    nmo_chunk_file_context_t *file_ctx = (nmo_chunk_file_context_t *)nmo_arena_alloc(
        arena, sizeof(*file_ctx), _Alignof(nmo_chunk_file_context_t));
    if (file_ctx == NULL) {
        return NMO_ERR_NOMEM;
    }
    memset(file_ctx, 0, sizeof(*file_ctx));
    file_ctx->runtime_to_file = rt_to_file;

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    if (chunk == NULL) {
        return NMO_ERR_NOMEM;
    }
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(chunk, file_ctx);

    st = nmo_chunk_start_write(chunk);
    if (st != NMO_OK) {
        nmo_chunk_clear_file_context_recursive(chunk);
        nmo_chunk_destroy(chunk);
        return st;
    }

    *out_chunk = chunk;
    return NMO_OK;
}

nmo_status_t nmo_document_builder_add_object(
    nmo_document_builder_t *builder,
    const nmo_document_build_object_desc_t *desc,
    void **out_state,
    size_t *out_state_size)
{
    if (out_state != NULL) {
        *out_state = NULL;
    }
    if (out_state_size != NULL) {
        *out_state_size = 0u;
    }

    nmo_status_t st = validate_new_object_desc(builder, desc);
    if (st != NMO_OK) {
        return st;
    }

    nmo_document_t *doc = builder->document;
    const nmo_type_registry_t *types = nmo_document_internal_type_registry(doc);
    nmo_object_t *obj = create_object_shell(doc, desc, &st);
    if (obj == NULL) {
        return st;
    }

    const nmo_type_descriptor_t *type =
        types != NULL ? nmo_type_query_find_for_object(types, obj) : NULL;
    size_t state_size = 0u;
    if (type != NULL) {
        state_size = (type->ext != NULL && type->ext->total_state_size > 0u)
            ? type->ext->total_state_size
            : type->size;
    }

    bool state_initialized = false;
    if (state_size > 0u) {
        if (state_size > UINT32_MAX) {
            nmo_object_destroy(obj);
            return NMO_ERR_LIMIT_EXCEEDED;
        }
        st = nmo_object_alloc_state(obj, (uint32_t)state_size);
        if (st != NMO_OK) {
            nmo_object_destroy(obj);
            return st;
        }
        nmo_allocator_t storage;
        st = nmo_arena_get_allocator(doc->arena, &storage);
        if (st == NMO_OK) {
            st = nmo_runtime_create_state(types, type, obj->state, doc->arena, &storage);
        }
        if (st != NMO_OK) {
            nmo_object_destroy(obj);
            return st;
        }
        state_initialized = true;
    }

    void *state_ptr = obj->state;
    st = nmo_object_repository_add(doc->repository, &obj);
    if (st != NMO_OK) {
        if (obj != NULL) {
            if (state_initialized) {
                nmo_runtime_destroy_object_state(doc, obj);
            }
            nmo_object_destroy(obj);
        }
        return st;
    }

    if (state_initialized) {
        builder->state_objects++;
    }
    if (out_state != NULL) {
        *out_state = state_ptr;
    }
    if (out_state_size != NULL) {
        *out_state_size = state_size;
    }
    return NMO_OK;
}

nmo_status_t nmo_document_builder_add_object_copy(
    nmo_document_builder_t *builder,
    const nmo_document_build_object_desc_t *desc,
    const void *source_state,
    size_t source_state_size,
    nmo_object_id_map_fn id_map,
    void *id_map_user,
    void **out_state)
{
    if (out_state != NULL) {
        *out_state = NULL;
    }
    nmo_status_t st = validate_new_object_desc(builder, desc);
    if (st != NMO_OK) {
        return st;
    }
    if (source_state == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_document_t *doc = builder->document;
    const nmo_type_registry_t *types = nmo_document_internal_type_registry(doc);
    if (types == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_object_t stub = {
        .id = desc->id,
        .class_id = desc->class_id,
        .type_guid = desc->type_guid,
    };
    const nmo_type_descriptor_t *type = nmo_type_query_find_for_object(types, &stub);
    if (type == NULL) {
        return NMO_ERR_NOT_FOUND;
    }

    size_t schema_size = (type->ext != NULL && type->ext->total_state_size > 0u)
        ? type->ext->total_state_size
        : type->size;
    if (schema_size == 0u) {
        return NMO_ERR_NOT_FOUND;
    }
    if (schema_size > UINT32_MAX ||
        (source_state_size != 0u && source_state_size < schema_size)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    stub.state = (void *)source_state;
    stub.state_size = (uint32_t)schema_size;

    nmo_object_t *obj = create_object_shell(doc, desc, &st);
    if (obj == NULL) {
        return st;
    }
    st = nmo_object_alloc_state(obj, (uint32_t)schema_size);
    if (st != NMO_OK) {
        nmo_object_destroy(obj);
        return st;
    }

    st = nmo_object_state_copy(
        types,
        &stub,
        doc->arena,
        id_map != NULL ? id_map : identity_id_map,
        id_map_user,
        0u,
        obj->state,
        schema_size);
    if (st != NMO_OK) {
        nmo_runtime_destroy_object_state(doc, obj);
        nmo_object_destroy(obj);
        return st;
    }
    nmo_runtime_clear_chunk_file_contexts(type, obj->state);

    void *state_ptr = obj->state;
    st = nmo_object_repository_add(doc->repository, &obj);
    if (st != NMO_OK) {
        if (obj != NULL) {
            nmo_runtime_destroy_object_state(doc, obj);
            nmo_object_destroy(obj);
        }
        return st;
    }

    builder->state_objects++;
    if (out_state != NULL) {
        *out_state = state_ptr;
    }
    return NMO_OK;
}

nmo_status_t nmo_document_builder_add_object_chunk(
    nmo_document_builder_t *builder,
    const nmo_document_build_object_desc_t *desc,
    const nmo_chunk_t *source_chunk,
    nmo_document_build_chunk_mode_t chunk_mode,
    const nmo_document_build_chunk_remap_t *chunk_remap)
{
    nmo_status_t st = validate_new_object_desc(builder, desc);
    if (st != NMO_OK) {
        return st;
    }
    if (source_chunk == NULL || !valid_chunk_mode(chunk_mode)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_document_t *doc = builder->document;
    nmo_chunk_t *cloned = NULL;
    bool opaque_shifted = false;
    st = prepare_cloned_chunk(
        builder, source_chunk, NMO_CHUNK_REMAP_DEFAULT, chunk_mode, chunk_remap,
        &cloned, &opaque_shifted);
    if (st != NMO_OK) {
        return st;
    }

    nmo_object_t *obj = create_object_shell(doc, desc, &st);
    if (obj == NULL) {
        return st;
    }
    obj->chunk = cloned;

    st = nmo_object_repository_add(doc->repository, &obj);
    if (st != NMO_OK) {
        if (obj != NULL) {
            nmo_object_destroy(obj);
        }
        return st;
    }

    builder->raw_chunk_objects++;
    if (opaque_shifted) {
        builder->opaque_object_chunks++;
    }
    return NMO_OK;
}

void *nmo_document_builder_find_object_state(
    nmo_document_builder_t *builder,
    nmo_object_id_t id,
    nmo_class_id_t *out_class_id)
{
    if (out_class_id != NULL) {
        *out_class_id = 0u;
    }
    if (builder == NULL || builder->finished || builder->document == NULL ||
        builder->document->repository == NULL || id == NMO_OBJECT_ID_NONE) {
        return NULL;
    }
    nmo_object_t *obj = nmo_object_repository_find_by_id(
        builder->document->repository, id);
    if (obj == NULL) {
        return NULL;
    }
    if (out_class_id != NULL) {
        *out_class_id = nmo_object_get_class_id(obj);
    }
    return nmo_object_get_state(obj);
}

nmo_status_t nmo_document_builder_serialize_state_chunk(
    nmo_document_builder_t *builder,
    nmo_class_id_t class_id,
    const void *state,
    uint32_t save_flags,
    nmo_chunk_t **out_chunk)
{
    if (out_chunk != NULL) {
        *out_chunk = NULL;
    }
    if (builder == NULL || class_id == 0u || state == NULL || out_chunk == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (builder->finished || builder->document == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    const nmo_type_registry_t *types =
        nmo_document_internal_type_registry(builder->document);
    const nmo_type_descriptor_t *type =
        types != NULL ? nmo_type_registry_find_by_class_id(types, class_id) : NULL;
    if (type == NULL || type->vtable == NULL || type->vtable->serialize == NULL) {
        return NMO_ERR_NOT_FOUND;
    }

    nmo_status_t scratch_st = builder_ensure_scratch(builder);
    if (scratch_st != NMO_OK) {
        return scratch_st;
    }

    nmo_chunk_t *chunk = nmo_chunk_create(builder->document->arena);
    if (chunk == NULL) {
        return NMO_ERR_NOMEM;
    }
    chunk->class_id = class_id;
    chunk->chunk_class_id = (uint8_t)(class_id & 0xFFu);
    chunk->chunk_version = NMO_CHUNK_VERSION4;
    chunk->data_version = NMO_CHUNK_DATA_VERSION_CURRENT;

    nmo_serialize_context_t ser_ctx = nmo_serialize_context_create_with_scratch(
        builder->document->arena,
        builder->scratch,
        builder->document->repository,
        NMO_SERIALIZE_FLAG_NONE,
        save_flags);
    ser_ctx.type_registry = types;

    nmo_status_t st = nmo_chunk_start_write(chunk);
    if (st == NMO_OK) {
        st = type->vtable->serialize(state, chunk, type, &ser_ctx);
    }
    if (st != NMO_OK) {
        nmo_chunk_destroy(chunk);
        return st;
    }
    nmo_chunk_close(chunk);
    chunk->chunk_options =
        (chunk->chunk_options & ~(uint32_t)NMO_CHUNK_OPTION_FILE) |
        NMO_CHUNK_OPTION_FILE_KEPT;
    *out_chunk = chunk;
    return NMO_OK;
}

nmo_status_t nmo_document_builder_clone_chunk(
    nmo_document_builder_t *builder,
    const nmo_chunk_t *source_chunk,
    nmo_document_build_chunk_mode_t chunk_mode,
    const nmo_document_build_chunk_remap_t *chunk_remap,
    nmo_chunk_t **out_chunk,
    bool *out_opaque_shifted)
{
    if (out_chunk != NULL) {
        *out_chunk = NULL;
    }
    if (out_opaque_shifted != NULL) {
        *out_opaque_shifted = false;
    }
    if (builder == NULL || source_chunk == NULL || out_chunk == NULL ||
        !valid_chunk_mode(chunk_mode)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (builder->finished || builder->document == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_chunk_t *cloned = NULL;
    bool opaque_shifted = false;
    nmo_status_t st = prepare_cloned_chunk(
        builder, source_chunk, NMO_CHUNK_REMAP_DEFAULT, chunk_mode, chunk_remap,
        &cloned, &opaque_shifted);
    if (st != NMO_OK) {
        return st;
    }
    if ((cloned->chunk_options & NMO_CHUNK_OPTION_FILE) == 0u) {
        cloned->chunk_options |= NMO_CHUNK_OPTION_FILE_KEPT;
    }
    *out_chunk = cloned;
    if (out_opaque_shifted != NULL) {
        *out_opaque_shifted = opaque_shifted;
    }
    return NMO_OK;
}

nmo_status_t nmo_document_builder_preserve_object_residue(
    nmo_document_builder_t *builder, nmo_object_id_t id,
    const nmo_document_t *source, nmo_object_id_t source_id,
    const nmo_id_remap_t *source_to_file, bool strict)
{
    if (builder == NULL || source == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (builder->finished || builder->document == NULL) return NMO_ERR_INVALID_STATE;
    nmo_document_t *doc = builder->document;
    const nmo_object_t *src = nmo_object_repository_find_by_id(source->repository, source_id);
    nmo_object_t *dst = nmo_object_repository_find_by_id(doc->repository, id);
    if (src == NULL || dst == NULL) return NMO_ERR_NOT_FOUND;
    if (dst->state == NULL || dst->class_id != src->class_id) return NMO_ERR_INVALID_ARGUMENT;

    size_t tail_size = 0;
    const void *tail = nmo_shadow_get_chunk_tail(source->shadow_storage, source_id, &tail_size);
    /* A deserializer can finish in any section. Its remaining bytes may
       include sections the schema already writes. Prefer the section-aware
       comparison whenever the source has a canonical baseline. */
    const bool has_tail = !src->fidelity_captured && tail != NULL && tail_size > 0;
    if (strict && (src->fidelity_unserializable ||
                   (has_tail && !nmo_id_remap_is_identity(source_to_file)))) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    if (!has_tail && (src->chunk == NULL || src->fidelity_canonical == NULL)) return NMO_OK;
    NMO_RETURN_IF_ERROR(builder_ensure_file_context(builder));
    NMO_RETURN_IF_ERROR(builder_ensure_scratch(builder));

    const nmo_type_runtime_t *types = nmo_context_get_type_runtime(doc->context);
    nmo_object_t view = *dst;
    /* Preserve the source wire version when comparing its sections. The
       encoder reads the header from this chunk and writes a fresh chunk. */
    view.chunk = src->chunk;
    nmo_status_t st = NMO_OK;
    nmo_chunk_t *canonical = nmo_object_system_serialize_object_state(
        &view, types, builder->scratch, builder->scratch, doc->repository, NULL, &st);
    if (canonical == NULL) return st != NMO_OK ? st : NMO_ERR_NOT_SUPPORTED;
    /* Read the tail by its source key. Publish it only after the new chunk
       and its fidelity metadata have both been prepared successfully. */
    view.id = source_id;
    nmo_chunk_t *encoded = nmo_object_system_serialize_object_chunk(
        &view, types, builder->scratch, builder->scratch, doc->repository, NULL,
        has_tail ? source->shadow_storage : NULL, builder->file_context, &st);
    if (encoded == NULL || encoded == src->chunk) return st != NMO_OK ? st : NMO_ERR_NOT_SUPPORTED;
    if (!has_tail) {
        if (strict && (encoded->data_version != src->chunk->data_version ||
                       src->fidelity_canonical->data_version != src->chunk->data_version ||
                       encoded->chunk_version != src->chunk->chunk_version ||
                       src->fidelity_canonical->chunk_version != src->chunk->chunk_version)) {
            return NMO_ERR_VALIDATION_FAILED;
        }
        nmo_chunk_residue_stats_t stats;
        NMO_RETURN_IF_ERROR(nmo_chunk_merge_residue(
            encoded, src->chunk, src->fidelity_canonical, source_to_file, builder->scratch, &stats));
        if (strict && stats.ids_unknown != 0) return NMO_ERR_VALIDATION_FAILED;
    }
    nmo_object_id_t index;
    NMO_RETURN_IF_ERROR(nmo_id_remap_lookup_id(builder->file_context->runtime_to_file, id, &index));
    /* Schema writers may cache borrowed sub-chunks. Give every published child
       document storage and the file context for the indices it now contains. */
    const void *previous_context = nmo_arena_clone_file_context(doc->arena);
    nmo_arena_set_clone_file_context(doc->arena, builder->file_context);
    encoded = nmo_chunk_clone(encoded, doc->arena);
    nmo_arena_set_clone_file_context(doc->arena, previous_context);
    if (encoded == NULL) return NMO_ERR_NOMEM;
    view = *dst;
    view.storage_arena = nmo_object_get_storage_arena(dst);
    if (view.storage_arena == NULL) return NMO_ERR_NOMEM;
    NMO_RETURN_IF_ERROR(nmo_object_system_fidelity_commit(
        &view, encoded, NULL, canonical, NULL, doc->arena, index,
        (uint32_t)builder->mapped_object_count, NULL));
    if (has_tail) {
        NMO_RETURN_IF_ERROR(nmo_shadow_capture_chunk_tail(doc->shadow_storage, id, tail, tail_size));
    }
    view.chunk = encoded;
    *dst = view;
    return NMO_OK;
}

static void bind_file_chunk_tree(nmo_chunk_t *chunk, const nmo_chunk_file_context_t *context)
{
    if (chunk == NULL) return;
    if ((chunk->chunk_options & NMO_CHUNK_OPTION_FILE) == 0u) context = NULL;
    nmo_chunk_set_file_context(chunk, context);
    nmo_chunk_t **children = NMO_ARENA_ARRAY_DATA(nmo_chunk_t *, &chunk->chunks);
    for (size_t i = 0; i < chunk->chunks.count; ++i) {
        bind_file_chunk_tree(children[i], context);
    }
}

nmo_status_t nmo_document_builder_finish(
    nmo_document_builder_t *builder,
    nmo_document_t **out_document,
    nmo_document_build_stats_t *out_stats)
{
    if (out_document != NULL) {
        *out_document = NULL;
    }
    if (builder == NULL || out_document == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (builder->finished || builder->document == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_document_t *doc = builder->document;
    size_t obj_count = doc->repository != NULL
        ? nmo_object_repository_get_count(doc->repository)
        : 0u;
    size_t unremappable = builder->opaque_object_chunks;
    for (size_t i = 0; i < builder->manager_count; ++i) {
        if (builder->managers[i].opaque_shifted) {
            unremappable++;
        }
    }

    uint32_t included_count = 0u;
    (void)nmo_document_get_included_files(doc, &included_count);

    nmo_document_build_stats_t stats = {
        .object_count = obj_count,
        .state_objects = builder->state_objects,
        .raw_chunk_objects = builder->raw_chunk_objects,
        .manager_chunks = builder->manager_count,
        .plugin_deps = builder->plugin_dep_count,
        .included_files = included_count,
        .unremappable_raw_chunks = unremappable,
    };
    if (out_stats != NULL) {
        *out_stats = stats;
    }

    if (unremappable > 0u &&
        (builder->flags & NMO_DOCUMENT_BUILD_ALLOW_OPAQUE_CHUNK_SHIFT) == 0u) {
        return NMO_ERR_VALIDATION_FAILED;
    }

    if (builder->plugin_dep_count > UINT32_MAX ||
        builder->manager_count > UINT32_MAX ||
        obj_count > UINT32_MAX) {
        return NMO_ERR_LIMIT_EXCEEDED;
    }

    nmo_plugin_dep_t *doc_deps = NULL;
    if (builder->plugin_dep_count > 0u) {
        size_t deps_bytes = 0u;
        if (!nmo_safe_mul_size(builder->plugin_dep_count, sizeof(*doc_deps), &deps_bytes)) {
            return NMO_ERR_LIMIT_EXCEEDED;
        }
        doc_deps = (nmo_plugin_dep_t *)nmo_arena_alloc(
            doc->arena, deps_bytes, _Alignof(nmo_plugin_dep_t));
        if (doc_deps == NULL) {
            return NMO_ERR_NOMEM;
        }
        memcpy(doc_deps, builder->plugin_deps, deps_bytes);
    }

    nmo_status_t st = nmo_document_internal_set_plugin_dependencies(
        doc, doc_deps, (uint32_t)builder->plugin_dep_count);
    if (st != NMO_OK) {
        return st;
    }

    nmo_manager_data_t *doc_mgrs = NULL;
    if (builder->manager_count > 0u) {
        size_t mgrs_bytes = 0u;
        if (!nmo_safe_mul_size(builder->manager_count, sizeof(*doc_mgrs), &mgrs_bytes)) {
            return NMO_ERR_LIMIT_EXCEEDED;
        }
        doc_mgrs = (nmo_manager_data_t *)nmo_arena_alloc(
            doc->arena, mgrs_bytes, _Alignof(nmo_manager_data_t));
        if (doc_mgrs == NULL) {
            return NMO_ERR_NOMEM;
        }
        memset(doc_mgrs, 0, mgrs_bytes);

        for (size_t i = 0; i < builder->manager_count; ++i) {
            nmo_chunk_t *mchunk = builder->managers[i].chunk;
            if (mchunk != NULL && (mchunk->chunk_options & NMO_CHUNK_OPTION_FILE) != 0u) {
                NMO_RETURN_IF_ERROR(builder_ensure_file_context(builder));
                bind_file_chunk_tree(mchunk, builder->file_context);
            }
            doc_mgrs[i].guid = builder->managers[i].guid;
            doc_mgrs[i].chunk = mchunk;
            doc_mgrs[i].data_size = 0u;
            doc_mgrs[i].flags = builder->managers[i].flags;
        }
    }
    nmo_document_internal_set_manager_data(
        doc, doc_mgrs, (uint32_t)builder->manager_count);

    doc->file_state.info.object_count = (uint32_t)obj_count;
    doc->file_state.info.manager_count = (uint32_t)builder->manager_count;

    for (size_t i = 0; i < obj_count; ++i) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(doc->repository, i);
        if (obj != NULL) {
            obj->fidelity_load_index = (uint32_t)i;
            obj->fidelity_load_count = (uint32_t)obj_count;
            if (obj->chunk != NULL && (obj->chunk->chunk_options & NMO_CHUNK_OPTION_FILE)) {
                NMO_RETURN_IF_ERROR(builder_ensure_file_context(builder));
                bind_file_chunk_tree(obj->chunk, builder->file_context);
            }
        }
    }

    st = nmo_document_internal_rebuild_indexes(doc, NMO_INDEX_BUILD_ALL);
    if (st != NMO_OK) {
        return st;
    }

    builder->finished = true;
    builder->document = NULL;
    *out_document = doc;
    return NMO_OK;
}

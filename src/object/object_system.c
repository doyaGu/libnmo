/**
 * @file object_system.c
 * @brief Object-layer serialization/deserialization core.
 */

#include "object_storage_internal.h"
#include "object/nmo_object_system.h"
#include "object_system_internal.h"

#include "object/nmo_object_repository.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_shadow_storage.h"

#include "format/nmo_object.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_chunk_context.h"
#include "../format/chunk_internal.h"
#include "format/nmo_chunk_residue.h"

#include "object/nmo_deserialize_context.h"
#include "object/nmo_serialize_context.h"
#include "object/builtin/nmo_animation_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"

#include "type/nmo_type_system.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_runtime.h"

#include "core/nmo_logger.h"
#include "core/nmo_error.h"

#include <string.h>

static const char *object_system_name_or_default(const nmo_object_t *obj) {
    return (obj != NULL && obj->name != NULL && obj->name[0] != '\0')
        ? obj->name
        : "(null)";
}

typedef struct object_system_created_layer {
    const nmo_type_descriptor_t *type;
    uint32_t offset;
} object_system_created_layer_t;

#define OBJECT_SYSTEM_MAX_HIERARCHY_DEPTH 64u

static size_t object_system_build_create_plan(
    const nmo_type_descriptor_t *schema_type,
    object_system_created_layer_t *layers,
    size_t layer_cap)
{
    if (schema_type == NULL || layers == NULL || layer_cap == 0) {
        return 0;
    }

    if (schema_type->ext == NULL ||
        schema_type->ext->hierarchy == NULL ||
        schema_type->ext->hierarchy_depth == 0) {
        layers[0].type = schema_type;
        layers[0].offset = 0;
        return 1;
    }

    if (schema_type->ext->hierarchy_depth > layer_cap) {
        /* Hierarchy too deep for static buffer; caller should log warning */
        return 0;
    }

    size_t count = 0;
    for (size_t idx = schema_type->ext->hierarchy_depth; idx > 0; --idx) {
        const size_t i = idx - 1;
        const nmo_type_descriptor_t *layer_type = schema_type->ext->hierarchy[i];
        if (layer_type == NULL) {
            continue;
        }

        uint32_t offset = 0;
        if (schema_type->ext->state_offsets != NULL) {
            offset = schema_type->ext->state_offsets[i];
        }

        if (count < layer_cap) {
            layers[count].type = layer_type;
            layers[count].offset = offset;
            count++;
        }
    }

    if (count == 0) {
        layers[0].type = schema_type;
        layers[0].offset = 0;
        return 1;
    }

    return count;
}

static nmo_status_t object_system_create_state_layers(
    void *state,
    nmo_deserialize_context_t *deser_ctx,
    const object_system_created_layer_t *plan,
    size_t plan_count,
    object_system_created_layer_t *out_created_layers,
    size_t out_created_cap,
    size_t *out_created_count)
{
    if (state == NULL || deser_ctx == NULL || plan == NULL || plan_count == 0 ||
        out_created_layers == NULL || out_created_cap == 0 ||
        out_created_count == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    *out_created_count = 0;

    for (size_t i = 0; i < plan_count; ++i) {
        const nmo_type_descriptor_t *layer_type = plan[i].type;
        if (layer_type == NULL || layer_type->vtable == NULL ||
            layer_type->vtable->create == NULL) {
            continue;
        }

        uint8_t *layer_state = (uint8_t *)state + plan[i].offset;
        nmo_status_t result = nmo_object_create_state_layer(
            layer_state, layer_type, deser_ctx, &deser_ctx->object->allocator);
        if (result != NMO_OK) {
            return result;
        }

        if (*out_created_count < out_created_cap) {
            out_created_layers[*out_created_count] = plan[i];
            (*out_created_count)++;
        } else {
            return NMO_ERR_INTERNAL;
        }
    }

    return NMO_OK;
}

static void object_system_destroy_state_layers(
    void *state,
    nmo_deserialize_context_t *deser_ctx,
    const object_system_created_layer_t *created_layers,
    size_t created_count)
{
    if (state == NULL || deser_ctx == NULL || created_layers == NULL || created_count == 0) {
        return;
    }

    for (size_t idx = created_count; idx > 0; --idx) {
        const size_t i = idx - 1;
        const nmo_type_descriptor_t *layer_type = created_layers[i].type;
        if (layer_type == NULL || layer_type->vtable == NULL ||
            layer_type->vtable->destroy == NULL) {
            continue;
        }

        uint8_t *layer_state = (uint8_t *)state + created_layers[i].offset;
        layer_type->vtable->destroy(layer_state, layer_type, deser_ctx);
    }
}

static nmo_class_id_t object_system_default_chunk_class_id(const nmo_object_t *obj) {
    /* CK3dObject inherits CK3dEntity::Save and writes a CK3dEntity chunk. */
    return obj->class_id == NMO_CID_3DOBJECT ? NMO_CID_3DENTITY : obj->class_id;
}

/* The chunk of an object that has nothing to write: no state, and no data in
 * the file it was loaded from. */
static nmo_chunk_t *object_system_empty_chunk(
    const nmo_object_t *obj,
    nmo_arena_t *arena,
    const nmo_chunk_file_context_t *file_ctx,
    nmo_status_t *out_status)
{
    nmo_chunk_t *empty_chunk = nmo_chunk_create(arena);
    if (empty_chunk == NULL) {
        if (out_status != NULL) {
            *out_status = NMO_ERR_NOMEM;
        }
        return NULL;
    }
    empty_chunk->class_id = object_system_default_chunk_class_id(obj);
    empty_chunk->chunk_version = NMO_CHUNK_VERSION4;
    empty_chunk->data_version = NMO_CHUNK_DATA_VERSION_CURRENT;
    empty_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    if (file_ctx != NULL) {
        nmo_chunk_set_file_context(empty_chunk, file_ctx);
    }
    nmo_status_t empty_result = nmo_chunk_start_write(empty_chunk);
    if (empty_result != NMO_OK) {
        if (out_status != NULL) {
            *out_status = empty_result;
        }
        return NULL;
    }
    nmo_chunk_close(empty_chunk);
    return empty_chunk;
}

static void object_system_clear_failed_object_state(nmo_object_t *obj)
{
    if (obj != NULL) {
        (void)nmo_object_alloc_state(obj, 0);
        /* The arena held what the failed state took, and any serialization
         * kept for fidelity: release it, and the next state that needs one
         * creates it again. */
        nmo_arena_destroy(obj->storage_arena);
        obj->storage_arena = NULL;
        if (obj->fidelity_canonical != NULL) {
            obj->fidelity_canonical = NULL;
            obj->fidelity_captured = 0;
        }
    }
}


nmo_status_t nmo_object_system_deserialize_repository(
    nmo_object_repository_t *repo,
    const nmo_type_runtime_t *type_rt,
    nmo_arena_t *arena,
    nmo_logger_t *logger,
    nmo_shadow_storage_t *shadow_storage,
    uint32_t deser_flags,
    nmo_object_system_deserialize_stats_t *out_stats)
{
    if (repo == NULL || type_rt == NULL || type_rt->types == NULL || arena == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_object_system_deserialize_stats_t stats = {0};

    size_t repo_count = nmo_object_repository_get_count(repo);

    nmo_deserialize_context_t deser_ctx = nmo_deserialize_context_create(
        arena, repo, type_rt, deser_flags);

    for (size_t i = 0; i < repo_count; i++) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(repo, i);

        if (obj == NULL) {
            stats.skipped_null++;
            continue;
        }

        if (obj->chunk == NULL) {
            stats.skipped_no_chunk++;
            continue;
        }

        size_t chunk_buffer_size = 0;
        const void *chunk_buffer = nmo_chunk_get_data(obj->chunk, &chunk_buffer_size);
        const bool has_chunk_data = (chunk_buffer != NULL && chunk_buffer_size > 0);
        if (!has_chunk_data) {
            stats.skipped_empty_chunk++;
            if (logger) {
                nmo_log(logger, NMO_LOG_WARN,
                        "  Object %zu (ID=%u, file_id=%u, class=0x%08X, name='%s'): chunk has no data buffer, deserializing defaults",
                        i, obj->id, obj->file_id, obj->class_id, object_system_name_or_default(obj));
            }
        }

        const nmo_type_descriptor_t *schema_type =
            nmo_type_query_find_for_object(type_rt->types, obj);

        if (schema_type == NULL || schema_type->vtable == NULL ||
            schema_type->vtable->deserialize == NULL) {
            stats.no_schema++;
            if (logger) {
                nmo_log(logger, NMO_LOG_WARN,
                        "  Object %zu (ID=%u, file_id=%u, class=0x%08X, name='%s'): no readable schema found",
                        i, obj->id, obj->file_id, obj->class_id, object_system_name_or_default(obj));
            }
            nmo_chunk_close(obj->chunk);
            continue;
        }

        uint32_t state_size = schema_type->size;
        if (schema_type->ext && schema_type->ext->total_state_size > 0) {
            state_size = schema_type->ext->total_state_size;
        }

        nmo_status_t alloc_result = nmo_object_alloc_state(obj, state_size);
        if (alloc_result != NMO_OK) {
            stats.errors++;
            if (logger) {
                nmo_log(logger, NMO_LOG_ERROR,
                        "  Object %zu (ID=%u, file_id=%u, class=0x%08X, name='%s'): failed to allocate %u bytes for state",
                        i, obj->id, obj->file_id, obj->class_id, object_system_name_or_default(obj), state_size);
            }
            nmo_chunk_close(obj->chunk);
            if (out_stats != NULL) {
                *out_stats = stats;
            }
            if (alloc_result == NMO_ERR_NOMEM || alloc_result == NMO_ERR_INTERNAL) {
                return alloc_result;
            }
            continue;
        }

        void *state = nmo_object_get_state(obj);
        nmo_deserialize_context_set_object(&deser_ctx, obj);
        deser_ctx.chunk_version = nmo_chunk_get_data_version(obj->chunk);

        object_system_created_layer_t create_plan[OBJECT_SYSTEM_MAX_HIERARCHY_DEPTH];
        object_system_created_layer_t created_layers[OBJECT_SYSTEM_MAX_HIERARCHY_DEPTH];
        size_t plan_count = object_system_build_create_plan(
            schema_type, create_plan, OBJECT_SYSTEM_MAX_HIERARCHY_DEPTH);

        if (plan_count == 0) {
            /* Hierarchy too deep; fall back to single-layer */
            if (logger) {
                nmo_log(logger, NMO_LOG_WARN,
                        "  Object %zu (schema=%s): hierarchy depth exceeds %u, using single-layer fallback",
                        i, schema_type->name ? schema_type->name : "<unnamed>",
                        (unsigned)OBJECT_SYSTEM_MAX_HIERARCHY_DEPTH);
            }
            create_plan[0].type = schema_type;
            create_plan[0].offset = 0;
            plan_count = 1;
        }

        size_t created_count = 0;

        nmo_status_t create_result = object_system_create_state_layers(
            state, &deser_ctx, create_plan, plan_count,
            created_layers, OBJECT_SYSTEM_MAX_HIERARCHY_DEPTH, &created_count);
        if (create_result != NMO_OK) {
            stats.errors++;
            if (logger) {
                char error_msg[1024];
                nmo_last_error_message_copy(error_msg, sizeof(error_msg));
                nmo_log(logger, NMO_LOG_ERROR,
                        "  Object %zu (ID=%u, file_id=%u, class=0x%08X, name='%s', schema=%s): create failed: %s",
                        i, obj->id, obj->file_id, obj->class_id, object_system_name_or_default(obj),
                        schema_type->name ? schema_type->name : "<unnamed>",
                        error_msg);
            }

            object_system_destroy_state_layers(
                state, &deser_ctx, created_layers, created_count);
            object_system_clear_failed_object_state(obj);
            nmo_chunk_close(obj->chunk);
            if (create_result == NMO_ERR_NOMEM || create_result == NMO_ERR_INTERNAL) {
                if (out_stats != NULL) {
                    *out_stats = stats;
                }
                return create_result;
            }
            continue;
        }

        if (!has_chunk_data) {
            stats.deserialized++;
            nmo_chunk_close(obj->chunk);
            continue;
        }

        nmo_status_t read_result = nmo_chunk_start_read(obj->chunk);
        if (read_result != NMO_OK) {
            stats.errors++;
            if (logger) {
                nmo_log(logger, NMO_LOG_ERROR,
                        "  Object %zu (ID=%u, file_id=%u, class=0x%08X, name='%s'): failed to start chunk read: %d",
                        i, obj->id, obj->file_id, obj->class_id, object_system_name_or_default(obj), read_result);
            }
            object_system_destroy_state_layers(
                state, &deser_ctx, created_layers, created_count);
            object_system_clear_failed_object_state(obj);
            nmo_chunk_close(obj->chunk);
            if (read_result == NMO_ERR_NOMEM ||
                read_result == NMO_ERR_INTERNAL) {
                if (out_stats != NULL) {
                    *out_stats = stats;
                }
                return read_result;
            }
            continue;
        }

        nmo_status_t deser_result = nmo_object_decode_state(
            state, obj->chunk, schema_type, &deser_ctx);

        if (deser_result == NMO_OK) {
            stats.deserialized++;

            if ((deser_flags & NMO_DESER_FLAG_PRESERVE_RAW) != 0 && shadow_storage != NULL) {
                size_t data_size = nmo_chunk_get_data_size(obj->chunk);
                size_t pos_dwords = nmo_chunk_get_position(obj->chunk);
                size_t pos_bytes = pos_dwords * sizeof(uint32_t);

                if (pos_bytes < data_size) {
                    size_t tail_size = data_size - pos_bytes;
                    size_t buffer_size = 0;
                    const uint8_t *data = (const uint8_t *)nmo_chunk_get_data(obj->chunk, &buffer_size);

                    if (data != NULL && pos_bytes + tail_size <= buffer_size) {
                        int tail_result = nmo_shadow_capture_chunk_tail(
                            shadow_storage, obj->id, data + pos_bytes, tail_size);
                        if (tail_result != NMO_OK) {
                            if (logger) {
                                nmo_log(logger, NMO_LOG_ERROR,
                                        "  Object %zu (ID=%u, file_id=%u, class=0x%08X, name='%s'): failed to capture chunk tail in shadow (code=%d)",
                                        i, obj->id, obj->file_id, obj->class_id, object_system_name_or_default(obj), tail_result);
                            }
                            nmo_chunk_close(obj->chunk);
                            if (out_stats != NULL) {
                                *out_stats = stats;
                            }
                            return tail_result;
                        }
                    }
                }
            }

            nmo_chunk_close(obj->chunk);
        } else {
            stats.errors++;
            if (logger) {
                char error_msg[1024];
                nmo_last_error_message_copy(error_msg, sizeof(error_msg));
                nmo_log(logger, NMO_LOG_ERROR,
                        "  Object %zu (ID=%u, file_id=%u, class=0x%08X, name='%s', schema=%s): deserialization failed: %s",
                        i, obj->id, obj->file_id, obj->class_id, object_system_name_or_default(obj),
                        schema_type->name ? schema_type->name : "<unnamed>",
                        error_msg);
            }

            object_system_destroy_state_layers(
                state, &deser_ctx, created_layers, created_count);

            object_system_clear_failed_object_state(obj);

            nmo_chunk_close(obj->chunk);
            if (deser_result == NMO_ERR_NOMEM || deser_result == NMO_ERR_INTERNAL) {
                if (out_stats != NULL) {
                    *out_stats = stats;
                }
                return deser_result;
            }
        }
    }

    if (out_stats != NULL) {
        *out_stats = stats;
    }

    return NMO_OK;
}

nmo_status_t nmo_object_system_deserialize_object(
    nmo_object_t *obj,
    nmo_object_repository_t *repo,
    const nmo_type_runtime_t *type_rt,
    nmo_arena_t *arena,
    uint32_t deser_flags)
{
    if (obj == NULL || repo == NULL || type_rt == NULL || type_rt->types == NULL ||
        arena == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (obj->state != NULL || obj->chunk == NULL) {
        return NMO_OK;
    }

    const nmo_type_descriptor_t *schema_type =
        nmo_type_query_find_for_object(type_rt->types, obj);
    if (schema_type == NULL || schema_type->vtable == NULL ||
        schema_type->vtable->deserialize == NULL) {
        return NMO_ERR_NOT_SUPPORTED;
    }

    uint32_t state_size = schema_type->size;
    if (schema_type->ext && schema_type->ext->total_state_size > 0) {
        state_size = schema_type->ext->total_state_size;
    }
    nmo_status_t result = nmo_object_alloc_state(obj, state_size);
    if (result != NMO_OK) {
        return result;
    }

    nmo_deserialize_context_t deser_ctx = nmo_deserialize_context_create(
        arena, repo, type_rt, deser_flags);
    void *state = nmo_object_get_state(obj);
    nmo_deserialize_context_set_object(&deser_ctx, obj);
    deser_ctx.chunk_version = nmo_chunk_get_data_version(obj->chunk);

    object_system_created_layer_t create_plan[OBJECT_SYSTEM_MAX_HIERARCHY_DEPTH];
    object_system_created_layer_t created_layers[OBJECT_SYSTEM_MAX_HIERARCHY_DEPTH];
    size_t plan_count = object_system_build_create_plan(
        schema_type, create_plan, OBJECT_SYSTEM_MAX_HIERARCHY_DEPTH);
    if (plan_count == 0) {
        create_plan[0].type = schema_type;
        create_plan[0].offset = 0;
        plan_count = 1;
    }
    size_t created_count = 0;
    result = object_system_create_state_layers(
        state, &deser_ctx, create_plan, plan_count,
        created_layers, OBJECT_SYSTEM_MAX_HIERARCHY_DEPTH, &created_count);

    /* An empty chunk leaves the state as created, with its defaults */
    size_t data_size = 0;
    if (result == NMO_OK && nmo_chunk_get_data(obj->chunk, &data_size) != NULL && data_size > 0) {
        result = nmo_chunk_start_read(obj->chunk);
        if (result == NMO_OK) {
            result = nmo_object_decode_state(state, obj->chunk, schema_type, &deser_ctx);
        }
    }
    if (result != NMO_OK) {
        object_system_destroy_state_layers(state, &deser_ctx, created_layers, created_count);
        object_system_clear_failed_object_state(obj);
    }
    nmo_chunk_close(obj->chunk);
    return result;
}

/* With state_only the chunk is always the schema's serialization of the state:
 * an object the schema cannot write yields NULL instead of its old chunk. */
static nmo_chunk_t *object_system_serialize_impl(
    nmo_object_t *obj,
    const nmo_type_runtime_t *type_rt,
    nmo_arena_t *arena,
    nmo_arena_t *scratch,
    nmo_object_repository_t *repo,
    nmo_logger_t *logger,
    const nmo_shadow_storage_t *shadow_storage,
    const nmo_chunk_file_context_t *file_ctx,
    bool state_only,
    nmo_status_t *out_status)
{
    if (out_status != NULL) {
        *out_status = NMO_ERR_INVALID_ARGUMENT;
    }
    if (obj == NULL || arena == NULL || type_rt == NULL || type_rt->types == NULL) {
        return NULL;
    }

    if (out_status != NULL) {
        *out_status = NMO_OK;
    }

    void *state = nmo_object_get_state(obj);

    if (state_only && state == NULL) {
        if (out_status != NULL) *out_status = NMO_ERR_INVALID_STATE;
        return NULL;
    }

    if (obj->chunk != NULL && state == NULL) {
        if (logger) {
            nmo_log(logger, NMO_LOG_DEBUG,
                    "    Reusing existing chunk for object %u (unmodified)", obj->id);
        }
        return obj->chunk;
    }

    const nmo_type_descriptor_t *schema_type =
        nmo_type_query_find_for_object(type_rt->types, obj);

    /* Without a schema that writes it, an object keeps the chunk it was
     * loaded with; one that had no data in the file gets an empty chunk. */
    if (schema_type == NULL) {
        if (logger) {
            nmo_log(logger, NMO_LOG_WARN,
                    "    No schema found for class 0x%08X, preserving raw chunk", obj->class_id);
        }
        if (state_only) {
            if (out_status != NULL) *out_status = NMO_ERR_NOT_SUPPORTED;
            return NULL;
        }
        if (obj->chunk == NULL) {
            return object_system_empty_chunk(obj, arena, file_ctx, out_status);
        }
        return obj->chunk;
    }

    if (schema_type->vtable == NULL || schema_type->vtable->serialize == NULL) {
        if (logger) {
            nmo_log(logger, NMO_LOG_WARN,
                    "    Schema '%s' has no write vtable, preserving raw chunk",
                    schema_type->name ? schema_type->name : "<unnamed>");
        }
        if (state_only) {
            if (out_status != NULL) *out_status = NMO_ERR_NOT_SUPPORTED;
            return NULL;
        }
        if (obj->chunk == NULL) {
            return object_system_empty_chunk(obj, arena, file_ctx, out_status);
        }
        return obj->chunk;
    }

    if (state == NULL) {
        if (logger) {
            nmo_log(logger, NMO_LOG_WARN,
                    "    Object %u has no state to serialize", obj->id);
        }

        if (obj->chunk == NULL) {
            return object_system_empty_chunk(obj, arena, file_ctx, out_status);
        }

        return obj->chunk;
    }

    nmo_chunk_t *new_chunk = nmo_chunk_create(arena);
    if (new_chunk == NULL) {
        if (logger) {
            nmo_log(logger, NMO_LOG_ERROR,
                    "    Failed to create chunk for object %u", obj->id);
        }
        if (out_status != NULL) {
            *out_status = NMO_ERR_NOMEM;
        }
        return NULL;
    }

    const nmo_chunk_t *old_chunk = obj->chunk;

    new_chunk->class_id = old_chunk != NULL
        ? old_chunk->class_id : object_system_default_chunk_class_id(obj);
    new_chunk->chunk_class_id = old_chunk != NULL
        ? old_chunk->chunk_class_id : 0;
    if (old_chunk != NULL) {
        new_chunk->chunk_version = old_chunk->chunk_version;
        new_chunk->data_version = old_chunk->data_version;
        new_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    } else {
        new_chunk->chunk_version = NMO_CHUNK_VERSION4;
        new_chunk->data_version = NMO_CHUNK_DATA_VERSION_CURRENT;
        if (obj->class_id == NMO_CID_OBJECTANIMATION &&
            ((const nmo_objectanimation_state_t *)state)->format == CKOBJANIM_FORMAT_LEGACY) {
            new_chunk->data_version = 0u;
        }
        new_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    }
    if (file_ctx != NULL) {
        nmo_chunk_set_file_context(new_chunk, file_ctx);
    }

    nmo_status_t result = nmo_chunk_start_write(new_chunk);
    if (result != NMO_OK) {
        if (logger) {
            nmo_log(logger, NMO_LOG_ERROR,
                    "    Failed to start chunk write for object %u", obj->id);
        }
        if (out_status != NULL) {
            *out_status = result;
        }
        return NULL;
    }

    if (old_chunk != NULL && old_chunk->data.count > 0) {
        result = nmo_chunk_array_reserve(
            &new_chunk->data, arena, sizeof(uint32_t), old_chunk->data.count);
        if (result != NMO_OK) {
            nmo_chunk_set_file_context(new_chunk, NULL);
            if (out_status != NULL) {
                *out_status = result;
            }
            return NULL;
        }
        ((nmo_chunk_parser_state_t *)new_chunk->parser_state)->data_size =
            new_chunk->data.capacity;
    }

    nmo_serialize_context_t ser_ctx = nmo_serialize_context_create_with_scratch(
        arena, scratch, repo, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    ser_ctx.type_registry = type_rt->types;

    result = schema_type->vtable->serialize(state, new_chunk, schema_type, &ser_ctx);

    if (result != NMO_OK) {
        if (logger) {
            char error_msg[1024];
            nmo_last_error_message_copy(error_msg, sizeof(error_msg));
            nmo_log(logger, NMO_LOG_ERROR,
                    "    Failed to serialize object %u (class=0x%08X) with schema '%s': %s",
                    obj->id,
                    obj->class_id,
                    schema_type->name ? schema_type->name : "<unnamed>",
                    error_msg[0] ? error_msg : "<no error>");
        }
        /* Clear file_context on the orphaned new_chunk so it does not hold
           a dangling pointer into scratch-arena memory. */
        nmo_chunk_set_file_context(new_chunk, NULL);
        if (out_status != NULL) {
            *out_status = result;
        }
        return NULL;
    }

    if (shadow_storage != NULL) {
        size_t tail_size = 0;
        const void *tail = nmo_shadow_get_chunk_tail(shadow_storage, obj->id, &tail_size);
        if (tail != NULL && tail_size > 0) {
            nmo_status_t tail_result = nmo_chunk_write_buffer_no_size(new_chunk, tail, tail_size);
            if (tail_result != NMO_OK) {
                if (logger) {
                    nmo_log(logger, NMO_LOG_ERROR,
                            "    Failed to append shadow tail for object %u (code=%d)",
                            obj->id, tail_result);
                }
                nmo_chunk_set_file_context(new_chunk, NULL);
                if (out_status != NULL) {
                    *out_status = tail_result;
                }
                return NULL;
            }
        }
    }

    /* Only these writers encode every file-dependent scalar as a tracked ID.
     * Other writers may use the file context directly, including extensions. */
    if (state_only && schema_type->vtable->serialize != nmo_mesh_serialize &&
        schema_type->vtable->serialize != nmo_objectanimation_serialize) {
        nmo_chunk_mark_non_id_file_ctx(new_chunk);
    }
    nmo_chunk_close(new_chunk);

    if (logger) {
        nmo_log(logger, NMO_LOG_DEBUG,
                "    Serialized object %u using schema '%s' (%zu bytes)",
                obj->id,
                schema_type->name ? schema_type->name : "<unnamed>",
                new_chunk->data.count * 4);
    }

    return new_chunk;
}

nmo_chunk_t *nmo_object_system_serialize_object_chunk(
    nmo_object_t *obj,
    const nmo_type_runtime_t *type_rt,
    nmo_arena_t *arena,
    nmo_arena_t *scratch,
    nmo_object_repository_t *repo,
    nmo_logger_t *logger,
    const nmo_shadow_storage_t *shadow_storage,
    const nmo_chunk_file_context_t *file_ctx,
    nmo_status_t *out_status)
{
    return object_system_serialize_impl(
        obj, type_rt, arena, scratch, repo, logger, shadow_storage, file_ctx,
        false, out_status);
}

nmo_chunk_t *nmo_object_system_serialize_object_state(
    nmo_object_t *obj,
    const nmo_type_runtime_t *type_rt,
    nmo_arena_t *arena,
    nmo_arena_t *scratch,
    nmo_object_repository_t *repo,
    nmo_logger_t *logger,
    nmo_status_t *out_status)
{
    return object_system_serialize_impl(
        obj, type_rt, arena, scratch, repo, logger, NULL, NULL, true, out_status);
}

/* ============================================================================
 * Fidelity: original chunks of unchanged objects, residue of changed ones
 * ============================================================================ */

nmo_status_t nmo_object_system_capture_fidelity(
    nmo_object_repository_t *repo,
    const nmo_type_runtime_t *type_rt,
    nmo_logger_t *logger,
    nmo_object_system_fidelity_stats_t *out_stats)
{
    if (repo == NULL || type_rt == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_object_system_fidelity_stats_t stats = {0};
    const size_t count = nmo_object_repository_get_count(repo);
    nmo_arena_t *work = nmo_arena_create(NULL, 64u * 1024u);
    nmo_arena_t *scratch = nmo_arena_create(NULL, 16u * 1024u);
    if (work == NULL || scratch == NULL) {
        nmo_arena_destroy(work);
        nmo_arena_destroy(scratch);
        return NMO_ERR_NOMEM;
    }

    for (size_t i = 0; i < count; ++i) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(repo, i);
        if (obj == NULL) continue;
        obj->fidelity_load_index = (uint32_t)i;
        obj->fidelity_load_count = (uint32_t)count;
        obj->fidelity_captured = 0;
        obj->fidelity_unserializable = 0;
        obj->fidelity_canonical = NULL;
        if (obj->chunk == NULL || nmo_object_get_state(obj) == NULL) {
            stats.skipped++;
            continue;
        }

        nmo_arena_reset(work);
        nmo_arena_reset(scratch);
        nmo_status_t status = NMO_OK;
        nmo_chunk_t *canonical = nmo_object_system_serialize_object_state(
            obj, type_rt, work, scratch, repo, logger, &status);
        if (canonical == NULL) {
            stats.skipped++;
            /* A state the schema refuses to write (the engine tolerates what
               its checks reject): the loaded chunk is all there is of it. */
            obj->fidelity_unserializable =
                nmo_object_get_state(obj) != NULL &&
                status != NMO_OK && status != NMO_ERR_NOT_SUPPORTED;
            continue;
        }

        obj->fidelity_digest = nmo_chunk_digest(canonical);
        obj->fidelity_captured = 1;
        stats.captured++;
        if (!nmo_chunk_equivalent_to_tracked(obj->chunk, canonical)) {
            nmo_arena_t *storage = nmo_object_get_storage_arena(obj);
            obj->fidelity_canonical = storage != NULL ? nmo_chunk_clone(canonical, storage) : NULL;
            if (obj->fidelity_canonical != NULL) {
                stats.with_residue++;
            } else {
                obj->fidelity_captured = 0;   /* cannot keep the residue: treat as unknown */
                stats.captured--;
            }
        }
    }

    nmo_arena_destroy(work);
    nmo_arena_destroy(scratch);
    if (out_stats != NULL) *out_stats = stats;
    return NMO_OK;
}

nmo_fidelity_outcome_t nmo_object_system_compare_canonical(
    const nmo_object_t *object, const nmo_chunk_t *current, uint64_t *out_digest)
{
    if (!object || !current || !object->fidelity_captured) return NMO_FIDELITY_UNKNOWN;
    const uint64_t digest = nmo_chunk_digest(current);
    if (out_digest) *out_digest = digest;
    return digest == object->fidelity_digest
        ? NMO_FIDELITY_UNCHANGED : NMO_FIDELITY_CHANGED;
}

nmo_fidelity_outcome_t nmo_object_system_fidelity_inspect_ex(
    nmo_object_t *obj,
    const nmo_type_runtime_t *type_rt,
    nmo_arena_t *arena,
    nmo_arena_t *scratch,
    nmo_object_repository_t *repo,
    nmo_logger_t *logger,
    nmo_chunk_t **out_current,
    uint64_t *out_digest)
{
    if (out_current != NULL) *out_current = NULL;
    if (out_digest != NULL) *out_digest = 0u;
    if (obj == NULL || !obj->fidelity_captured || obj->chunk == NULL) {
        return NMO_FIDELITY_UNKNOWN;
    }
    nmo_status_t status = NMO_OK;
    nmo_chunk_t *current = nmo_object_system_serialize_object_state(
        obj, type_rt, arena, scratch, repo, logger, &status);
    if (current == NULL) {
        return NMO_FIDELITY_UNKNOWN;
    }
    if (out_current != NULL) *out_current = current;
    return nmo_object_system_compare_canonical(obj, current, out_digest);
}

nmo_fidelity_outcome_t nmo_object_system_fidelity_inspect(
    nmo_object_t *obj,
    const nmo_type_runtime_t *type_rt,
    nmo_arena_t *arena,
    nmo_arena_t *scratch,
    nmo_object_repository_t *repo,
    nmo_logger_t *logger,
    nmo_chunk_t **out_current)
{
    return nmo_object_system_fidelity_inspect_ex(
        obj, type_rt, arena, scratch, repo, logger, out_current, NULL);
}

nmo_chunk_t *nmo_object_system_fidelity_reuse(
    nmo_object_t *obj,
    const nmo_chunk_t *current,
    const nmo_id_remap_t *load_to_file,
    nmo_arena_t *arena,
    uint32_t file_index,
    uint32_t file_count)
{
    if (obj == NULL || obj->chunk == NULL || !obj->fidelity_captured) return NULL;
    nmo_chunk_t *chunk = obj->chunk;
    if (load_to_file != NULL && nmo_id_remap_get_count(load_to_file) > 0) {
        /* The ids of a chunk read from a file are not tracked; their places are
           those of the object's current state, which has the same layout
           unless the original holds more than the schema writes. */
        if (arena == NULL || current == NULL || obj->fidelity_canonical != NULL) return NULL;
        /* Sub-chunks and manager references sit inside the data; only the
           ids of the chunk itself are known. */
        if (obj->chunk->chunk_refs.count != 0 || obj->chunk->managers.count != 0) return NULL;
        chunk = nmo_chunk_clone(obj->chunk, arena);
        if (chunk == NULL) return NULL;
        chunk->file_context = NULL;
        bool unresolved = false;
        if (nmo_chunk_translate_ids_with_layout(chunk, current, load_to_file,
                                                obj->fidelity_load_count,
                                                &unresolved) != NMO_OK || unresolved) {
            return NULL;
        }
    }
    obj->fidelity_load_index = file_index;
    obj->fidelity_load_count = file_count;
    return chunk;
}

nmo_status_t nmo_object_system_fidelity_commit_with_digest(
    nmo_object_t *obj,
    nmo_chunk_t *chunk,
    const nmo_chunk_t *original,
    const nmo_chunk_t *current,
    uint64_t current_digest,
    bool known_equivalent,
    const nmo_id_remap_t *load_to_file,
    nmo_arena_t *arena,
    uint32_t file_index,
    uint32_t file_count,
    size_t *out_ids_unknown)
{
    if (out_ids_unknown != NULL) *out_ids_unknown = 0;
    if (obj == NULL || chunk == NULL || current == NULL || arena == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (obj->fidelity_canonical != NULL && original != NULL) {
        known_equivalent = false;
        nmo_chunk_residue_stats_t stats;
        nmo_status_t status = nmo_chunk_merge_residue(
            chunk, original, obj->fidelity_canonical, load_to_file, arena, &stats);
        if (status != NMO_OK) return status;
        if (out_ids_unknown != NULL) *out_ids_unknown = stats.ids_unknown;
    }

    nmo_arena_t *storage = nmo_object_get_storage_arena(obj);
    nmo_chunk_t *previous = obj->fidelity_canonical;
    nmo_chunk_t *canonical = NULL;
    if (!known_equivalent && storage != NULL && !nmo_chunk_equivalent_to_tracked(chunk, current)) {
        /* Saving again without touching the object must not pile up copies. */
        canonical =
            previous != NULL && nmo_chunk_equivalent(previous, current)
                ? previous
                : nmo_chunk_clone(current, storage);
        if (canonical == NULL) {
            return NMO_ERR_NOMEM;
        }
    }
    obj->fidelity_canonical = canonical;
    obj->fidelity_digest = current_digest;
    obj->fidelity_captured = 1;
    obj->fidelity_load_index = file_index;
    obj->fidelity_load_count = file_count;
    return NMO_OK;
}

nmo_status_t nmo_object_system_fidelity_commit(
    nmo_object_t *obj,
    nmo_chunk_t *chunk,
    const nmo_chunk_t *original,
    const nmo_chunk_t *current,
    const nmo_id_remap_t *load_to_file,
    nmo_arena_t *arena,
    uint32_t file_index,
    uint32_t file_count,
    size_t *out_ids_unknown)
{
    if (current == NULL) {
        if (out_ids_unknown != NULL) *out_ids_unknown = 0;
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return nmo_object_system_fidelity_commit_with_digest(
        obj, chunk, original, current, nmo_chunk_digest(current), false,
        load_to_file, arena, file_index, file_count, out_ids_unknown);
}

#include "../../engine_internal.h"
#include <string.h>

#ifdef NMO_HAS_CHECKPOINTS
#include "../../../region/memory_region_internal.h"
#include "../../../platform/platform.h"
#include <stdlib.h>

struct nmo_engine_checkpoint {
    size_t refs;
    nmo_engine_checkpoint_t *root;
    uint32_t flags, type_version, operation_version;
    const nmo_engine_checkpoint_provider_t *ops;
    /* The managers' shared data (checkpoint_shared), retained */
    struct eng_checkpoint_share { const eng_manager_desc_t *desc; void *data; } *shares;
    size_t share_count;
    nmo_engine_module_cache_t *module_cache;
    nmo_region_image_t *engine;
    void *physics;
};

static bool has_external_state(const nmo_engine_t *engine) {
    const eng_host_t *host = &engine->host;
    const nmo_engine_file_system_t *files = &host->files;
    if (nmo_type_registry_get_plugin_type_count(engine->types) || engine->trace ||
        engine->host.pick || engine->monotonic.read || engine->host_world_write_observer.write ||
        engine->param_delete_hooks.count || host->resolve_file || host->write_file ||
        host->player_command || files->exists || files->copy || files->remove_file ||
        files->create_directory || files->remove_directory || files->set_current_directory ||
        files->list)
        return true;
    for (size_t i = 0; i < engine->blocks.count; ++i) {
        const eng_block_entry_t *block = &engine->blocks.data[i];
        if (!(block->registration_flags & NMO_ENGINE_BLOCK_CHECKPOINT_SAFE) || block->callback_arg)
            return true;
    }
    return false;
}

static nmo_engine_checkpoint_binding_t checkpoint_binding(const nmo_engine_t *engine) {
    for (size_t i = 0; i < engine->managers.count; ++i) {
        const eng_manager_t *manager = &engine->managers.data[i];
        if (manager->active && manager->desc->checkpoint_binding)
            return manager->desc->checkpoint_binding(manager->state);
    }
    return (nmo_engine_checkpoint_binding_t){0};
}

static nmo_status_t checkpoint_status(const nmo_engine_t *engine, uint32_t flags,
                                      bool capturing, nmo_engine_checkpoint_binding_t *binding) {
    if (!engine || (flags & ~NMO_ENGINE_CHECKPOINT_HOST_MANAGED))
        return NMO_ERR_INVALID_ARGUMENT;
    if (!eng_engine_on_owner_thread(engine))
        return NMO_ERR_INVALID_STATE;
    if (!engine->runtime_region)
        return NMO_ERR_NOT_SUPPORTED;
    *binding = checkpoint_binding(engine);
    if (!binding->ops)
        return NMO_ERR_NOT_SUPPORTED;
    if (!engine->started || !nmo_engine_at_checkpoint_boundary(engine) || !binding->quiescent ||
        (capturing && !binding->ready))
        return NMO_ERR_INVALID_STATE;
    if (!(flags & NMO_ENGINE_CHECKPOINT_HOST_MANAGED) && has_external_state(engine))
        return NMO_ERR_NOT_SUPPORTED;
    return NMO_OK;
}

nmo_status_t nmo_engine_checkpoint_status(const nmo_engine_t *engine, uint32_t flags) {
    nmo_engine_checkpoint_binding_t binding;
    return checkpoint_status(engine, flags, true, &binding);
}

/* The managers' data a checkpoint keeps (eng_manager_desc_t::checkpoint_shared), retained;
   false out of memory, with what was retained in `image` for nmo_engine_checkpoint_destroy() */
static bool retain_shares(const nmo_engine_t *engine, nmo_engine_checkpoint_t *image) {
    size_t count = 0;
    for (size_t i = 0; i < engine->managers.count; ++i)
        if (engine->managers.data[i].active && engine->managers.data[i].desc->checkpoint_shared)
            ++count;
    if (count == 0)
        return true;
    image->shares = calloc(count, sizeof(*image->shares));
    if (!image->shares)
        return false;
    for (size_t i = 0; i < engine->managers.count; ++i) {
        const eng_manager_t *manager = &engine->managers.data[i];
        if (!manager->active || !manager->desc->checkpoint_shared)
            continue;
        void *data = manager->desc->checkpoint_shared(engine, manager->state);
        if (!manager->desc->retain_shared(data))
            return false;
        image->shares[image->share_count++] = (struct eng_checkpoint_share){manager->desc, data};
    }
    return true;
}

static void release_shares(struct eng_checkpoint_share *shares, size_t count) {
    for (size_t i = 0; i < count; ++i)
        shares[i].desc->release_shared(shares[i].data);
}

/* Retain the image's shares again for a restore; false (nothing retained) out of memory */
static bool reretain_shares(const nmo_engine_checkpoint_t *image) {
    for (size_t i = 0; i < image->share_count; ++i) {
        if (!image->shares[i].desc->retain_shared(image->shares[i].data)) {
            release_shares(image->shares, i);
            return false;
        }
    }
    return true;
}

static const void *share_of(const nmo_engine_checkpoint_t *image, const eng_manager_desc_t *desc) {
    for (size_t i = 0; image && i < image->share_count; ++i)
        if (image->shares[i].desc == desc)
            return image->shares[i].data;
    return NULL;
}

static nmo_status_t capture(nmo_engine_t *engine, uint32_t flags, nmo_engine_checkpoint_t *root,
                            nmo_engine_checkpoint_t **out) {
    if (!out)
        return NMO_ERR_INVALID_ARGUMENT;
    *out = NULL;
    nmo_engine_checkpoint_binding_t binding;
    nmo_status_t status = checkpoint_status(engine, flags, true, &binding);
    if (status != NMO_OK)
        return status;
    if (root && (root->root || root->refs == SIZE_MAX || root->ops != binding.ops ||
                 root->type_version != engine->types->registry_version ||
                 root->operation_version != engine->operations_registry->registry_version ||
                 !nmo_region_image_belongs(root->engine, engine->runtime_region) ||
                 !root->ops->belongs(binding.provider, root->physics)))
        return NMO_ERR_INVALID_STATE;
    nmo_engine_checkpoint_t *image = calloc(1, sizeof(*image));
    if (!image)
        return NMO_ERR_NOMEM;
    image->refs = 1;
    image->root = root;
    if (root)
        ++root->refs;
    image->flags = flags;
    image->type_version = engine->types->registry_version;
    image->operation_version = engine->operations_registry->registry_version;
    image->ops = binding.ops;
    image->engine =
        nmo_memory_region_capture_relative(engine->runtime_region, root ? root->engine : NULL);
    if (image->engine)
        image->physics =
            image->ops->capture(binding.provider, root ? root->physics : NULL);
    if (!image->physics || !retain_shares(engine, image)) {
        nmo_engine_checkpoint_destroy(image);
        return NMO_ERR_NOMEM;
    }
    if (!eng_module_cache_retain(engine->module_cache)) {
        nmo_engine_checkpoint_destroy(image);
        return NMO_ERR_NOMEM;
    }
    image->module_cache = engine->module_cache;
    *out = image;
    return NMO_OK;
}

nmo_status_t nmo_engine_checkpoint_capture(nmo_engine_t *engine, uint32_t flags,
                                           nmo_engine_checkpoint_t **out) {
    return capture(engine, flags, NULL, out);
}

nmo_status_t nmo_engine_checkpoint_capture_sector_root(nmo_engine_t *engine, uint32_t flags,
                                                       nmo_engine_checkpoint_t **out) {
    nmo_status_t status = capture(engine, flags, NULL, out);
    if (status == NMO_OK)
        nmo_region_image_track_root((*out)->engine);
    return status;
}

nmo_status_t nmo_engine_checkpoint_capture_relative(nmo_engine_t *engine,
                                                    nmo_engine_checkpoint_t *root,
                                                    nmo_engine_checkpoint_t **out) {
    if (!root) {
        if (out)
            *out = NULL;
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return capture(engine, root->flags, root, out);
}

nmo_engine_checkpoint_stats_t nmo_engine_checkpoint_stats(const nmo_engine_checkpoint_t *image) {
    nmo_engine_checkpoint_stats_t stats = {0};
    if (image) {
        stats.engine_bytes = nmo_region_image_bytes(image->engine);
        stats.engine_raw_bytes = nmo_region_image_size(image->engine);
        stats.physics_bytes = image->ops->bytes(image->physics, &stats);
        for (size_t i = 0; i < image->share_count; ++i)
            if (image->shares[i].desc->shared_stats)
                image->shares[i].desc->shared_stats(image->shares[i].data,
                                                    share_of(image->root, image->shares[i].desc), &stats);
        stats.handle_bytes = nmo_platform_heap_bytes(image, sizeof(*image)) +
                             (image->shares != NULL
                                  ? nmo_platform_heap_bytes(image->shares,
                                                            image->share_count * sizeof(*image->shares))
                                  : 0u);
    }
    return stats;
}

size_t nmo_engine_checkpoint_workspace_bytes(const nmo_engine_t *engine) {
    if (!engine || !engine->runtime_region)
        return 0;
    size_t bytes = nmo_memory_region_buffer_bytes(engine->runtime_region);
    nmo_engine_checkpoint_binding_t binding = checkpoint_binding(engine);
    if (binding.ops)
        bytes += binding.ops->workspace_bytes(binding.provider);
    return bytes;
}

bool nmo_engine_checkpoint_matches(nmo_engine_t *engine, const nmo_engine_checkpoint_t *image) {
    nmo_engine_checkpoint_binding_t binding;
    return image && checkpoint_status(engine, image->flags, false, &binding) == NMO_OK &&
           binding.ops == image->ops &&
           nmo_region_image_matches(engine->runtime_region, image->engine) &&
           image->ops->matches(binding.provider, image->physics);
}

nmo_status_t nmo_engine_checkpoint_restore(nmo_engine_t *engine,
                                           const nmo_engine_checkpoint_t *image) {
    return nmo_engine_checkpoint_restore_timed(engine, image, NULL, NULL);
}

nmo_status_t nmo_engine_checkpoint_restore_timed(nmo_engine_t *engine,
                                                 const nmo_engine_checkpoint_t *image,
                                                 const nmo_engine_checkpoint_t *source,
                                                 nmo_engine_checkpoint_timings_t *timings) {
    uint64_t begin = 0, prepared = 0, imported = 0, end = 0;
    bool measured = timings && nmo_platform_monotonic_ns(&begin);
    if (timings)
        *timings = (nmo_engine_checkpoint_timings_t){0};
    if (!image)
        return NMO_ERR_INVALID_ARGUMENT;
    nmo_engine_checkpoint_binding_t binding;
    /* A valid image can repair a world whose latest open attempt failed. */
    nmo_status_t status = checkpoint_status(engine, image->flags, false, &binding);
    if (status != NMO_OK)
        return status;
    nmo_memory_region_t *region = engine->runtime_region;
    if (binding.ops != image->ops ||
        image->type_version != engine->types->registry_version ||
        image->operation_version != engine->operations_registry->registry_version)
        return NMO_ERR_INVALID_STATE;
    if (source && !nmo_region_image_belongs(source->engine, region))
        return NMO_ERR_INVALID_STATE;
    status = nmo_memory_region_prepare(region, image->engine);
    if (status != NMO_OK)
        return status;
    struct eng_checkpoint_share *previous = NULL;
    if (image->share_count != 0) {
        previous = calloc(image->share_count, sizeof(*previous));
        if (!previous)
            return NMO_ERR_NOMEM;
    }
    if (!reretain_shares(image)) {
        free(previous);
        return NMO_ERR_NOMEM;
    }
    if (!eng_module_cache_retain(image->module_cache)) {
        release_shares(image->shares, image->share_count);
        free(previous);
        return NMO_ERR_NOMEM;
    }
    for (size_t i = 0; i < image->share_count; ++i) {
        const eng_manager_desc_t *desc = image->shares[i].desc;
        previous[i] = (struct eng_checkpoint_share){
            desc, desc->checkpoint_shared(engine, eng_manager_state(engine, desc))};
    }
    nmo_engine_module_cache_t *previous_modules = engine->module_cache;
    measured = measured && nmo_platform_monotonic_ns(&prepared);
    if (!image->ops->restore(binding.provider, image->physics)) {
        eng_module_cache_release(image->module_cache);
        release_shares(image->shares, image->share_count);
        free(previous);
        return NMO_ERR_INVALID_STATE;
    }
    /* The registry owns this intrusive link. Destroying a sibling world can
     * unlink the next listener while this checkpoint is retained. */
    measured = measured && nmo_platform_monotonic_ns(&imported);
    nmo_type_retirement_listener_t *next = engine->type_retirement.next;
    nmo_memory_region_commit(region, image->engine, source ? source->engine : NULL);
    engine->type_retirement.next = next;
    release_shares(previous, image->share_count);
    free(previous);
    eng_module_cache_release(previous_modules);
    if (measured && nmo_platform_monotonic_ns(&end) &&
        begin <= prepared && prepared <= imported && imported <= end) {
        *timings = (nmo_engine_checkpoint_timings_t){
            .prepare_ns = prepared - begin,
            .physics_ns = imported - prepared,
            .commit_ns = end - imported,
            .available = true,
        };
    }
    return NMO_OK;
}

void nmo_engine_checkpoint_destroy(nmo_engine_checkpoint_t *image) {
    if (!image || --image->refs)
        return;
    eng_module_cache_release(image->module_cache);
    release_shares(image->shares, image->share_count);
    free(image->shares);
    image->ops->destroy(image->physics);
    nmo_region_image_destroy(image->engine);
    nmo_engine_checkpoint_destroy(image->root);
    free(image);
}
#endif

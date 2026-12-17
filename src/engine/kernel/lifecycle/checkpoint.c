#include "../../engine_internal.h"
#include <string.h>

#ifdef NMO_HAS_CHECKPOINTS
#include "region/nmo_memory_region_checkpoint.h"
#include "platform/nmo_platform.h"
#include <stdlib.h>

enum { ENG_CHECKPOINT_INLINE_CAP = 8 };

typedef struct eng_checkpoint_provider_image {
    const eng_manager_desc_t *desc;
    const nmo_engine_checkpoint_provider_t *ops;
    void *image;
} eng_checkpoint_provider_image_t;

typedef struct eng_checkpoint_binding_entry {
    const eng_manager_desc_t *desc;
    const nmo_engine_checkpoint_provider_t *ops;
    void *provider;
} eng_checkpoint_binding_entry_t;

typedef struct eng_checkpoint_bindings {
    eng_checkpoint_binding_entry_t inline_entries[ENG_CHECKPOINT_INLINE_CAP];
    eng_checkpoint_binding_entry_t *entries;
    size_t count;
    size_t capacity;
    bool unsupported;
    bool quiescent;
    bool ready;
} eng_checkpoint_bindings_t;

struct nmo_engine_checkpoint {
    size_t refs;
    size_t handle_bytes;
    nmo_allocator_t allocator;
    nmo_engine_checkpoint_t *root;
    uint32_t flags, type_version, operation_version;
    uint64_t topology_epoch; /* identity only, never imported into the host */
    eng_checkpoint_provider_image_t inline_provider;
    eng_checkpoint_provider_image_t *heap_providers;
    size_t provider_count;
    /* The managers' shared data (checkpoint_shared), retained */
    struct eng_checkpoint_share {
        const eng_manager_desc_t *desc;
        void (*release_shared)(void *data);
        void *data;
    } *shares;
    size_t share_count;
    nmo_engine_module_cache_t *module_cache;
    nmo_region_image_t *engine;
};

static const eng_checkpoint_provider_image_t *image_providers(const nmo_engine_checkpoint_t *image) {
    return image->provider_count <= 1 ? &image->inline_provider : image->heap_providers;
}

static eng_checkpoint_provider_image_t *image_providers_mut(nmo_engine_checkpoint_t *image) {
    return image->provider_count <= 1 ? &image->inline_provider : image->heap_providers;
}

static bool provider_ops_valid(const nmo_engine_checkpoint_provider_t *ops) {
    return ops != NULL && ops->ready != NULL && ops->capture != NULL &&
           ops->belongs != NULL && ops->matches != NULL && ops->bytes != NULL &&
           ops->workspace_bytes != NULL && ops->prepare != NULL &&
           ops->abort != NULL && ops->commit != NULL && ops->destroy != NULL;
}

static bool has_external_state(const nmo_engine_t *engine) {
    /* vm_host is exempt. Its epoch, register scratch and compiled programs have
       no observable state, and a successful import invalidates all programs. */
    const eng_host_t *host = &engine->host;
    const nmo_engine_file_system_t *files = &host->files;
    if (nmo_type_registry_get_plugin_type_count(engine->types) || engine->trace || engine->activity_observer ||
        engine->host.pick || engine->monotonic.read || engine->host_world_write_observer.write ||
        engine->param_delete_hooks.count || host->resolve_file || host->write_file ||
        host->player_command || files->exists || files->copy || files->remove_file ||
        files->create_directory || files->remove_directory || files->set_current_directory ||
        files->list)
        return true;
    if (engine->unsafe_block_count != 0u) {
        return true;
    }
    return false;
}

static void release_bindings(nmo_allocator_t *scratch, eng_checkpoint_bindings_t *bindings) {
    if (bindings->entries != bindings->inline_entries) {
        nmo_free(scratch, bindings->entries);
    }
    bindings->entries = NULL;
    bindings->count = 0;
    bindings->capacity = 0;
}

static bool collect_bindings(const nmo_engine_t *engine, eng_checkpoint_bindings_t *out) {
    *out = (eng_checkpoint_bindings_t){
        .entries = out->inline_entries,
        .capacity = ENG_CHECKPOINT_INLINE_CAP,
        .quiescent = true,
        .ready = true,
    };
    for (size_t i = 0; i < engine->managers.count; ++i) {
        const eng_manager_t *manager = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[i];
        if (!manager->active || !manager->desc->checkpoint_binding)
            continue;
        nmo_engine_checkpoint_binding_t binding =
            manager->desc->checkpoint_binding(eng_manager_resolve(engine, manager->state));
        out->quiescent = out->quiescent && binding.quiescent;
        if (binding.kind == NMO_CHECKPOINT_BINDING_ABSENT)
            continue;
        if (binding.kind == NMO_CHECKPOINT_BINDING_UNSUPPORTED ||
            !provider_ops_valid(binding.ops)) {
            out->unsupported = true;
            out->ready = false;
            continue;
        }
        out->ready = out->ready && binding.ready;
        if (out->count == out->capacity) {
            size_t next = out->capacity * 2u;
            eng_checkpoint_binding_entry_t *grown =
                out->entries == out->inline_entries
                    ? (eng_checkpoint_binding_entry_t *)nmo_alloc(
                          engine->host_allocator, next * sizeof(*grown),
                          _Alignof(eng_checkpoint_binding_entry_t))
                    : (eng_checkpoint_binding_entry_t *)nmo_realloc_copy(
                          engine->host_allocator, out->entries, out->capacity * sizeof(*grown),
                          next * sizeof(*grown), _Alignof(eng_checkpoint_binding_entry_t));
            if (!grown) {
                release_bindings(engine->host_allocator, out);
                return false;
            }
            if (out->entries == out->inline_entries) {
                memcpy(grown, out->inline_entries, out->count * sizeof(*grown));
            }
            out->entries = grown;
            out->capacity = next;
        }
        out->entries[out->count++] = (eng_checkpoint_binding_entry_t){
            .desc = manager->desc,
            .ops = binding.ops,
            .provider = binding.provider,
        };
    }
    return true;
}

static bool bindings_match_image(const eng_checkpoint_bindings_t *bindings,
                                 const nmo_engine_checkpoint_t *image) {
    if (bindings->count != image->provider_count)
        return false;
    const eng_checkpoint_provider_image_t *providers = image_providers(image);
    for (size_t i = 0; i < image->provider_count; ++i) {
        if (bindings->entries[i].desc != providers[i].desc ||
            bindings->entries[i].ops != providers[i].ops)
            return false;
    }
    return true;
}

static nmo_status_t checkpoint_status(const nmo_engine_t *engine, uint32_t flags,
                                      bool capturing, eng_checkpoint_bindings_t *bindings) {
    if (!engine || (flags & ~NMO_ENGINE_CHECKPOINT_HOST_MANAGED))
        return NMO_ERR_INVALID_ARGUMENT;
    if (!eng_engine_on_owner_thread(engine))
        return NMO_ERR_INVALID_STATE;
    if (!engine->runtime_region)
        return NMO_ERR_NOT_SUPPORTED;
    if (!collect_bindings(engine, bindings))
        return NMO_ERR_NOMEM;
    if (bindings->unsupported) {
        release_bindings(engine->host_allocator, bindings);
        return NMO_ERR_NOT_SUPPORTED;
    }
    if (!engine->started || !nmo_engine_at_checkpoint_boundary(engine) || !bindings->quiescent ||
        (capturing && !bindings->ready)) {
        release_bindings(engine->host_allocator, bindings);
        return NMO_ERR_INVALID_STATE;
    }
    if (!(flags & NMO_ENGINE_CHECKPOINT_HOST_MANAGED) && has_external_state(engine)) {
        release_bindings(engine->host_allocator, bindings);
        return NMO_ERR_NOT_SUPPORTED;
    }
    return NMO_OK;
}

nmo_status_t nmo_engine_checkpoint_status(const nmo_engine_t *engine, uint32_t flags) {
    eng_checkpoint_bindings_t bindings;
    nmo_status_t status = checkpoint_status(engine, flags, true, &bindings);
    if (status == NMO_OK)
        release_bindings(engine->host_allocator, &bindings);
    return status;
}

/* The managers' data a checkpoint keeps (eng_manager_desc_t::checkpoint_shared), retained;
   false out of memory, with what was retained in `image` for nmo_engine_checkpoint_destroy() */
static bool retain_shares(const nmo_engine_t *engine, nmo_engine_checkpoint_t *image) {
    size_t count = 0;
    for (size_t i = 0; i < engine->managers.count; ++i)
        if (NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[i].active && NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[i].desc->checkpoint_shared)
            ++count;
    if (count == 0)
        return true;
    image->shares = (struct eng_checkpoint_share *)nmo_alloc_zeroed_array(
        &image->allocator, count, sizeof(*image->shares),
        _Alignof(struct eng_checkpoint_share));
    if (!image->shares)
        return false;
    for (size_t i = 0; i < engine->managers.count; ++i) {
        const eng_manager_t *manager = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[i];
        if (!manager->active || !manager->desc->checkpoint_shared)
            continue;
        void *data = manager->desc->checkpoint_shared(engine, eng_manager_resolve(engine, manager->state));
        if (!manager->desc->retain_shared(data))
            return false;
        image->shares[image->share_count++] =
            (struct eng_checkpoint_share){manager->desc, manager->desc->release_shared, data};
    }
    return true;
}

static void release_shares(struct eng_checkpoint_share *shares, size_t count) {
    for (size_t i = 0; i < count; ++i)
        shares[i].release_shared(shares[i].data);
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

static bool root_compatible(const nmo_engine_t *engine, const eng_checkpoint_bindings_t *bindings,
                            const nmo_engine_checkpoint_t *root) {
    if (root->root || root->refs == SIZE_MAX || !bindings_match_image(bindings, root) ||
        root->type_version != engine->types->registry_version ||
        root->operation_version != engine->operations_registry->registry_version ||
        !nmo_region_image_belongs(root->engine, engine->runtime_region))
        return false;
    const eng_checkpoint_provider_image_t *root_providers = image_providers(root);
    for (size_t i = 0; i < root->provider_count; ++i) {
        if (!root_providers[i].ops->belongs(bindings->entries[i].provider,
                                            root_providers[i].image))
            return false;
    }
    return true;
}

static nmo_status_t capture(nmo_engine_t *engine, uint32_t flags, nmo_engine_checkpoint_t *root,
                            nmo_engine_checkpoint_t **out) {
    if (!out)
        return NMO_ERR_INVALID_ARGUMENT;
    *out = NULL;
    eng_checkpoint_bindings_t bindings;
    nmo_status_t status = checkpoint_status(engine, flags, true, &bindings);
    if (status != NMO_OK)
        return status;
    if (root && !root_compatible(engine, &bindings, root)) {
        release_bindings(engine->host_allocator, &bindings);
        return NMO_ERR_INVALID_STATE;
    }
    size_t init_bytes = 0;
    nmo_allocator_t boot = nmo_allocator_heap_counting(&init_bytes);
    nmo_engine_checkpoint_t *image = (nmo_engine_checkpoint_t *)nmo_alloc_zeroed_array(
        &boot, 1u, sizeof(*image), _Alignof(nmo_engine_checkpoint_t));
    if (!image) {
        release_bindings(engine->host_allocator, &bindings);
        return NMO_ERR_NOMEM;
    }
    image->handle_bytes = init_bytes;
    image->allocator = nmo_allocator_heap_counting(&image->handle_bytes);
    image->refs = 1;
    image->root = root;
    if (root)
        ++root->refs;
    image->flags = flags;
    if (engine->vm_host->region_generation == nmo_memory_region_restore_generation(engine->runtime_region))
        image->topology_epoch = engine->vm_host->topology_epoch;
    image->type_version = engine->types->registry_version;
    image->operation_version = engine->operations_registry->registry_version;
    if (bindings.count > 1) {
        image->heap_providers = (eng_checkpoint_provider_image_t *)nmo_alloc_zeroed_array(
            &image->allocator, bindings.count, sizeof(*image->heap_providers),
            _Alignof(eng_checkpoint_provider_image_t));
        if (!image->heap_providers) {
            release_bindings(engine->host_allocator, &bindings);
            nmo_engine_checkpoint_destroy(image);
            return NMO_ERR_NOMEM;
        }
    }
    image->provider_count = bindings.count;
    eng_checkpoint_provider_image_t *providers = image_providers_mut(image);
    for (size_t i = 0; i < bindings.count; ++i) {
        providers[i].desc = bindings.entries[i].desc;
        providers[i].ops = bindings.entries[i].ops;
    }
    image->engine =
        nmo_memory_region_capture_relative(engine->runtime_region, root ? root->engine : NULL);
    if (!image->engine) {
        release_bindings(engine->host_allocator, &bindings);
        nmo_engine_checkpoint_destroy(image);
        return NMO_ERR_NOMEM;
    }
    const eng_checkpoint_provider_image_t *root_providers = root ? image_providers(root) : NULL;
    for (size_t i = 0; i < bindings.count; ++i) {
        void *root_image = root_providers ? root_providers[i].image : NULL;
        providers[i].image = providers[i].ops->capture(bindings.entries[i].provider, root_image);
        if (!providers[i].image) {
            release_bindings(engine->host_allocator, &bindings);
            nmo_engine_checkpoint_destroy(image);
            return NMO_ERR_NOMEM;
        }
    }
    release_bindings(engine->host_allocator, &bindings);
    if (!retain_shares(engine, image)) {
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
        const eng_checkpoint_provider_image_t *providers = image_providers(image);
        for (size_t i = 0; i < image->provider_count; ++i)
            stats.physics_bytes += providers[i].ops->bytes(providers[i].image, &stats);
        for (size_t i = 0; i < image->share_count; ++i)
            if (image->shares[i].desc->shared_stats)
                image->shares[i].desc->shared_stats(image->shares[i].data,
                                                    share_of(image->root, image->shares[i].desc), &stats);
        stats.handle_bytes = image->handle_bytes;
    }
    return stats;
}

size_t nmo_engine_checkpoint_workspace_bytes(const nmo_engine_t *engine) {
    if (!engine || !engine->runtime_region)
        return 0;
    size_t bytes = nmo_memory_region_buffer_bytes(engine->runtime_region);
    eng_checkpoint_bindings_t bindings;
    if (collect_bindings(engine, &bindings)) {
        for (size_t i = 0; i < bindings.count; ++i)
            bytes += bindings.entries[i].ops->workspace_bytes(bindings.entries[i].provider);
        release_bindings(engine->host_allocator, &bindings);
    }
    return bytes;
}

bool nmo_engine_checkpoint_matches(nmo_engine_t *engine, const nmo_engine_checkpoint_t *image) {
    eng_checkpoint_bindings_t bindings;
    if (!image || checkpoint_status(engine, image->flags, false, &bindings) != NMO_OK)
        return false;
    bool ok = bindings_match_image(&bindings, image) &&
              nmo_region_image_matches(engine->runtime_region, image->engine);
    const eng_checkpoint_provider_image_t *providers = image_providers(image);
    for (size_t i = 0; ok && i < image->provider_count; ++i) {
        if (!providers[i].ops->matches(bindings.entries[i].provider, providers[i].image))
            ok = false;
    }
    release_bindings(engine->host_allocator, &bindings);
    return ok;
}

#ifdef NMO_COW_ENABLED
/* The receiver resolves the same field identifiers in its own world.
 * No source address, raw image or manager instance enters the packet. */
enum { TRANSFER_FIELDS = 128, TRANSFER_LIMIT = 262144 };
typedef struct transfer_schema {
    size_t bytes, count;
    struct { size_t size; uint32_t id; } fields[TRANSFER_FIELDS];
} transfer_schema_t;

struct nmo_engine_transfer {
    uint64_t lineage;
    uint32_t types, operations;
    transfer_schema_t schema;
    const nmo_engine_transfer_codec_t *codec;
    void *dynamics;
    unsigned char data[];
};

static bool add_field(transfer_schema_t *s, nmo_region_field_t *fields,
                      uint32_t id, void *data, size_t size) {
    if (!data || !size || size > TRANSFER_LIMIT - s->bytes || s->count == TRANSFER_FIELDS)
        return false;
    size_t i = s->count++;
    /* Region order may differ from manager registration order. */
    while (i && (uintptr_t)fields[i - 1].data > (uintptr_t)data) {
        s->fields[i] = s->fields[i - 1];
        fields[i] = fields[i - 1];
        --i;
    }
    s->fields[i].id = id;
    s->fields[i].size = size;
    fields[i] = (nmo_region_field_t){.data = data, .size = size};
    s->bytes += size;
    return true;
}

static bool transfer_schema(nmo_engine_t *e, transfer_schema_t *s, nmo_region_field_t *fields) {
    if (!add_field(s, fields, 0, &e->frame, offsetof(nmo_engine_t, stepping) - offsetof(nmo_engine_t, frame)) ||
        !add_field(s, fields, 1, &e->random_state, sizeof(e->random_state)) ||
        !add_field(s, fields, 2, &e->profile, sizeof(e->profile)) ||
        !add_field(s, fields, 3, &e->block_executions, sizeof(e->block_executions)) ||
        !add_field(s, fields, 4, &e->trace_events, sizeof(e->trace_events))) return false;
    for (uint32_t i = 1; i < ENG_MANAGER_BUILTIN_SLOT_COUNT; ++i) {
        const eng_manager_desc_t *d = e->manager_slot_descs[i];
        if (!d) continue;
        for (uint32_t j = 0; j < 2; ++j) {
            size_t n = d->transfer_fields[j].size;
            if (!n) continue;
            size_t at = d->transfer_fields[j].offset;
            unsigned char *state = eng_manager_slot_state(e, i);
            if (!state || at > d->state_size || n > d->state_size - at ||
                !add_field(s, fields, 8 + 2 * i + j, state + at, n)) return false;
        }
    }
    /* These pages contain only scheduler bits, delays and execution counts.
     * Borrowed pages require detachment, so reject them before any write. */
    const eng_paged_table_t *tables[] = {
        &e->hot.node_active_bits, &e->hot.node_wait_msg_bits, &e->hot.node_in_stack_bits,
        &e->hot.node_exec_last_bits, &e->hot.io_active_bits, &e->hot.link_delay_hot,
        &e->hot.node_executions_hot
    };
    for (size_t i = 0; i < sizeof(tables) / sizeof(tables[0]); ++i) {
        const eng_paged_table_t *table = tables[i];
        for (uint32_t j = 0; j < table->page_count; ++j) {
            uint32_t id = 1024u + (uint32_t)i * TRANSFER_FIELDS + j;
            if ((table->page_shared && table->page_shared[j]) ||
                !add_field(s, fields, id, table->pages[j],
                           (size_t)table->elem_size << table->page_shift)) return false;
        }
    }
    return true;
}

void nmo_engine_transfer_release(nmo_engine_transfer_t *t) {
    if (!t) return;
    if (t->dynamics) t->codec->release(t->dynamics);
    nmo_allocator_t heap = nmo_allocator_default();
    nmo_free(&heap, t);
}

nmo_engine_transfer_t *nmo_engine_transfer_capture(nmo_engine_t *e,
        const nmo_engine_checkpoint_t *child, uint64_t lineage,
        const nmo_engine_transfer_codec_t *codec, size_t *bytes) {
    if (!e || !lineage || !child || !child->root || !bytes || !eng_engine_on_owner_thread(e))
        return NULL;
    const nmo_engine_checkpoint_t *root = child->root;
    if (!root->topology_epoch || child->topology_epoch != root->topology_epoch ||
        child->topology_epoch != e->vm_host->topology_epoch ||
        child->module_cache != root->module_cache || child->share_count != root->share_count ||
        child->provider_count > 1 || !nmo_region_image_belongs(child->engine, e->runtime_region))
        return NULL;
    for (size_t i = 0; i < child->share_count; ++i)
        if (child->shares[i].data != share_of(root, child->shares[i].desc)) return NULL;
    transfer_schema_t s = {0};
    nmo_region_field_t fields[TRANSFER_FIELDS];
    if (!transfer_schema(e, &s, fields) ||
        !nmo_region_project_fields(e->runtime_region, child->engine, fields, s.count) ||
        !nmo_engine_checkpoint_matches(e, child)) return NULL;
    /* Keep both versions of changed fields only. Unchanged pages stay local. */
    size_t changed = 0, used = 0;
    for (size_t i = 0; i < s.count; ++i) {
        if (memcmp(fields[i].before, fields[i].data, fields[i].size)) {
            used += fields[i].size;
            fields[changed] = fields[i];
            s.fields[changed] = s.fields[i];
            ++changed;
        }
    }
    s.count = changed;
    s.bytes = used;
    size_t total = sizeof(nmo_engine_transfer_t) + 2 * s.bytes;
    nmo_allocator_t heap = nmo_allocator_default();
    nmo_engine_transfer_t *t = nmo_alloc_zeroed_array(&heap, 1, total, _Alignof(nmo_engine_transfer_t));
    if (!t) return NULL;
    t->lineage = lineage;
    t->schema = s;
    t->types = child->type_version;
    t->operations = child->operation_version;
    size_t pos = 0;
    for (size_t i = 0; i < s.count; ++i) {
        memcpy(t->data + pos, fields[i].before, fields[i].size);
        memcpy(t->data + s.bytes + pos, fields[i].data, fields[i].size);
        pos += fields[i].size;
    }
    if (child->provider_count) {
        eng_checkpoint_bindings_t b;
        if (!codec || !codec->capture || !codec->apply || !codec->release ||
            codec->ops != child->inline_provider.ops ||
            checkpoint_status(e, child->flags, true, &b) != NMO_OK) goto fail;
        size_t cost = 0;
        t->codec = codec;
        if (root_compatible(e, &b, root))
            t->dynamics = codec->capture(b.entries[0].provider, root->inline_provider.image,
                                          child->inline_provider.image, lineage, &cost);
        release_bindings(e->host_allocator, &b);
        if (!t->dynamics || cost > SIZE_MAX - total) goto fail;
        total += cost;
    }
    *bytes = total;
    return t;
fail:
    nmo_engine_transfer_release(t);
    return NULL;
}

bool nmo_engine_transfer_apply(nmo_engine_t *e, const nmo_engine_checkpoint_t *root,
                               uint64_t lineage, const nmo_engine_transfer_t *t) {
    if (!t || lineage != t->lineage || !root || root->root ||
        root->type_version != t->types || root->operation_version != t->operations ||
        root->provider_count != (size_t)(t->dynamics != NULL) ||
        !nmo_engine_checkpoint_matches(e, root)) return false;
    transfer_schema_t s = {0};
    nmo_region_field_t fields[TRANSFER_FIELDS];
    if (!transfer_schema(e, &s, fields)) return false;
    size_t pos = 0, next = 0;
    for (size_t i = 0; i < s.count && next < t->schema.count; ++i) {
        if (s.fields[i].id != t->schema.fields[next].id) continue;
        if (fields[i].size != t->schema.fields[next].size ||
            memcmp(fields[i].data, t->data + pos, fields[i].size)) return false;
        pos += fields[i].size;
        fields[next++] = fields[i];
    }
    if (next != t->schema.count || pos != t->schema.bytes) return false;
    eng_checkpoint_bindings_t b;
    if (checkpoint_status(e, root->flags, false, &b) != NMO_OK) return false;
    bool ok = root_compatible(e, &b, root) && (!t->dynamics ||
        (b.entries[0].ops == t->codec->ops &&
         t->codec->apply(b.entries[0].provider, lineage, t->dynamics)));
    release_bindings(e->host_allocator, &b);
    if (!ok) return false;
    /* All remaining writes are infallible, after root and provider validation. */
    for (size_t i = 0; i < next; ++i) {
        memcpy(fields[i].data, t->data + pos, fields[i].size);
        pos += fields[i].size;
    }
    e->vm_host->binding_epoch = ++e->vm_host->vm_epoch;
    ++e->vm_host->keyboard_epoch;
    e->vm_host->verification_size = 0;
    return true;
}
#endif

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
    eng_checkpoint_bindings_t bindings;
    /* A valid image can repair a world whose latest open attempt failed. */
    nmo_status_t status = checkpoint_status(engine, image->flags, false, &bindings);
    if (status != NMO_OK)
        return status;
    nmo_memory_region_t *region = engine->runtime_region;
    if (!bindings_match_image(&bindings, image) ||
        image->type_version != engine->types->registry_version ||
        image->operation_version != engine->operations_registry->registry_version ||
        (source && !nmo_region_image_belongs(source->engine, region))) {
        release_bindings(engine->host_allocator, &bindings);
        return NMO_ERR_INVALID_STATE;
    }
    status = nmo_memory_region_prepare(region, image->engine);
    if (status != NMO_OK) {
        release_bindings(engine->host_allocator, &bindings);
        return status;
    }
    struct eng_checkpoint_share inline_previous[ENG_CHECKPOINT_INLINE_CAP];
    struct eng_checkpoint_share *previous = inline_previous;
    if (image->share_count > ENG_CHECKPOINT_INLINE_CAP) {
        previous = (struct eng_checkpoint_share *)eng_storage_calloc(
            engine->host_allocator, image->share_count, sizeof(*previous));
        if (!previous) {
            release_bindings(engine->host_allocator, &bindings);
            return NMO_ERR_NOMEM;
        }
    }
    void *inline_tokens[ENG_CHECKPOINT_INLINE_CAP];
    void **tokens = inline_tokens;
    if (image->provider_count > ENG_CHECKPOINT_INLINE_CAP) {
        tokens = (void **)eng_storage_calloc(
            engine->host_allocator, image->provider_count, sizeof(*tokens));
        if (!tokens) {
            if (previous != inline_previous)
                eng_storage_free(engine->host_allocator, previous);
            release_bindings(engine->host_allocator, &bindings);
            return NMO_ERR_NOMEM;
        }
    }
    if (!reretain_shares(image)) {
        if (tokens != inline_tokens)
            eng_storage_free(engine->host_allocator, tokens);
        if (previous != inline_previous)
            eng_storage_free(engine->host_allocator, previous);
        release_bindings(engine->host_allocator, &bindings);
        return NMO_ERR_NOMEM;
    }
    if (!eng_module_cache_retain(image->module_cache)) {
        release_shares(image->shares, image->share_count);
        if (tokens != inline_tokens)
            eng_storage_free(engine->host_allocator, tokens);
        if (previous != inline_previous)
            eng_storage_free(engine->host_allocator, previous);
        release_bindings(engine->host_allocator, &bindings);
        return NMO_ERR_NOMEM;
    }
    for (size_t i = 0; i < image->share_count; ++i) {
        const eng_manager_desc_t *desc = image->shares[i].desc;
        previous[i] = (struct eng_checkpoint_share){
            desc, desc->release_shared,
            desc->checkpoint_shared(engine, eng_manager_state(engine, desc))};
    }
    nmo_engine_module_cache_t *previous_modules = engine->module_cache;
    measured = measured && nmo_platform_monotonic_ns(&prepared);
    const eng_checkpoint_provider_image_t *providers = image_providers(image);
    size_t prepared_providers = 0;
    while (prepared_providers < image->provider_count) {
        tokens[prepared_providers] = NULL;
        if (!providers[prepared_providers].ops->prepare(
                bindings.entries[prepared_providers].provider,
                providers[prepared_providers].image,
                &tokens[prepared_providers])) {
            while (prepared_providers > 0) {
                --prepared_providers;
                providers[prepared_providers].ops->abort(
                    bindings.entries[prepared_providers].provider,
                    tokens[prepared_providers]);
            }
            eng_module_cache_release(image->module_cache);
            release_shares(image->shares, image->share_count);
            if (tokens != inline_tokens)
                eng_storage_free(engine->host_allocator, tokens);
            if (previous != inline_previous)
                eng_storage_free(engine->host_allocator, previous);
            release_bindings(engine->host_allocator, &bindings);
            return NMO_ERR_INVALID_STATE;
        }
        ++prepared_providers;
    }
    for (size_t i = 0; i < image->provider_count; ++i)
        providers[i].ops->commit(bindings.entries[i].provider, tokens[i]);
    measured = measured && nmo_platform_monotonic_ns(&imported);
    eng_vm_host_t *host = engine->vm_host;
    bool same_topology = image->topology_epoch != 0 && image->topology_epoch == host->topology_epoch &&
                         host->region_generation == nmo_memory_region_restore_generation(region);
    nmo_memory_region_commit(region, image->engine, source ? source->engine : NULL);
    /* Always invalidate the live dispatch indexes. A direct region restore or
       any structural edit also invalidates the immutable program. */
    if (same_topology) host->binding_epoch = ++host->vm_epoch;
    else eng_bump_vm_epoch(engine);
    engine->vm_host->verification_size = 0;
    engine->vm_host->region_generation = nmo_memory_region_restore_generation(region);
    release_shares(previous, image->share_count);
    if (tokens != inline_tokens)
        eng_storage_free(engine->host_allocator, tokens);
    if (previous != inline_previous)
        eng_storage_free(engine->host_allocator, previous);
    release_bindings(engine->host_allocator, &bindings);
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
    nmo_free(&image->allocator, image->shares);
    const eng_checkpoint_provider_image_t *providers = image_providers(image);
    for (size_t i = 0; i < image->provider_count; ++i) {
        if (providers[i].ops && providers[i].ops->destroy)
            providers[i].ops->destroy(providers[i].image);
    }
    nmo_free(&image->allocator, image->heap_providers);
    nmo_region_image_destroy(image->engine);
    nmo_engine_checkpoint_destroy(image->root);
    nmo_allocator_t alloc = image->allocator;
    alloc.user_data = NULL;
    nmo_free(&alloc, image);
}
#endif

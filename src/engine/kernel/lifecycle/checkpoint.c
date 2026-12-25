#include "../../engine_internal.h"
#include <string.h>

#ifdef NMO_HAS_CHECKPOINTS
#include "region/nmo_memory_region_checkpoint.h"
#include "platform/nmo_platform.h"
#include <stdlib.h>

#include "checkpoint_internal.h"

#ifdef NMO_COW_ENABLED
#include "checkpoint_copy.h"
#endif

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

/* Enumerate the live owners independently of the target image. Registration
 * and activation can both change which managers own shared resources. */
static size_t live_shares(const nmo_engine_t *engine, struct eng_checkpoint_share *shares) {
    size_t count = 0;
    for (size_t i = 0; i < engine->managers.count; ++i) {
        const eng_manager_t *manager = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[i];
        const eng_manager_desc_t *desc = manager->desc;
        if (!manager->active || !desc->checkpoint_shared)
            continue;
        if (shares) {
            shares[count] = (struct eng_checkpoint_share){
                .identity = manager->sdk_desc ? (const void *)manager->sdk_desc : (const void *)desc,
                .retain_shared = desc->retain_shared,
                .release_shared = desc->release_shared,
                .shared_stats = desc->shared_stats,
                .data = desc->checkpoint_shared(engine, eng_manager_resolve(engine, manager->state)),
            };
        }
        ++count;
    }
    return count;
}

static void release_shares(struct eng_checkpoint_share *shares, size_t count) {
    for (size_t i = 0; i < count; ++i)
        shares[i].release_shared(shares[i].data);
}

/* On failure unwind only the references acquired by this call. */
static bool retain_shares(const nmo_engine_checkpoint_t *image) {
    for (size_t i = 0; i < image->share_count; ++i) {
        if (!image->shares[i].retain_shared(image->shares[i].data)) {
            release_shares(image->shares, i);
            return false;
        }
    }
    return true;
}

static const void *share_of(const nmo_engine_checkpoint_t *image, const void *identity) {
    for (size_t i = 0; image && i < image->share_count; ++i)
        if (image->shares[i].identity == identity)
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

typedef struct checkpoint_projection {
    const nmo_engine_checkpoint_provider_t *ops;
    void *(*project)(void *provider, const void *root);
#ifdef NMO_COW_ENABLED
    nmo_engine_transfer_status_t *status;
#endif
} checkpoint_projection_t;

static uint64_t live_topology(const nmo_engine_t *engine) {
    const eng_vm_host_t *host = engine->vm_host;
    if (host->region_generation != nmo_memory_region_restore_generation(engine->runtime_region)) return 0;
    return host->restored_topology ? host->restored_topology : host->topology_epoch;
}

static nmo_status_t capture(nmo_engine_t *engine, uint32_t flags, nmo_engine_checkpoint_t *root,
                            nmo_engine_checkpoint_t **out, const checkpoint_projection_t *project) {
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
    const uint64_t topology = live_topology(engine);
#ifdef NMO_COW_ENABLED
    /* Reject only proven incompatibilities, after ownership and root checks.
     * Leave dirty views intact for the caller's local capture. The saved
     * image path still validates all invariants after projection. */
    const nmo_engine_checkpoint_t *basis = root;
    if (project && topology && topology != root->topology_epoch)
        basis = copy_basis(engine, root, NULL, root->copy_cache);
    if (project && (!topology || !basis ||
                    nmo_memory_region_used(engine->runtime_region) != nmo_region_image_size(basis->engine))) {
        if (project->status)
            *project->status = !topology || topology != root->topology_epoch
                ? NMO_ENGINE_TRANSFER_TOPOLOGY : NMO_ENGINE_TRANSFER_REGION_SIZE;
        release_bindings(engine->host_allocator, &bindings);
        return NMO_ERR_INVALID_STATE;
    }
#endif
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
    image->topology_epoch = topology;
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
#ifdef NMO_COW_ENABLED
    /* Unregistered slots and noncanonical padding must be checked by
     * the ordinary region proof, never exposed to a different worker. */
    if (project && basis != root) image->basis = basis;
    if (engine->param_delta &&
        (!project || !basis->ranges || !basis->origin ||
         !eng_param_delta_filter(engine, engine->param_delta, basis->param_widths, basis->param_count)))
        eng_param_delta_close(engine, true);
    if (project && basis->ranges && basis->origin) {
        /* The region retains its local page addresses. Owned pages stay
         * outside both the region delta and the rollback directory. */
        eng_param_delta_t *delta = engine->param_delta;
        engine->param_delta = NULL;
        eng_page_view_t *views = eng_page_view_suspend(engine);
        image->engine = nmo_region_project_changes(engine->runtime_region, basis->engine);
        eng_page_view_install(engine, views);
        engine->param_delta = delta;
        image->projected = true;
        image->page_materializations = engine->vm_host->page_materializations;
    } else {
        if (engine->vm_host->page_view) eng_page_view_close(engine, true);
        if (project) image->engine = nmo_region_project_changes(engine->runtime_region, root->engine);
    }
#endif
    if (!project)
        image->engine = nmo_memory_region_capture_relative(engine->runtime_region, root ? root->engine : NULL);
    if (!image->engine) {
        release_bindings(engine->host_allocator, &bindings);
        nmo_engine_checkpoint_destroy(image);
        return NMO_ERR_NOMEM;
    }
    const eng_checkpoint_provider_image_t *root_providers = root ? image_providers(root) : NULL;
    for (size_t i = 0; i < bindings.count; ++i) {
        void *root_image = root_providers ? root_providers[i].image : NULL;
        void *provider = bindings.entries[i].provider;
        providers[i].image = project && project->ops == providers[i].ops && project->project
            ? project->project(provider, root_image) : providers[i].ops->capture(provider, root_image);
        if (!providers[i].image) {
            release_bindings(engine->host_allocator, &bindings);
            nmo_engine_checkpoint_destroy(image);
            return NMO_ERR_NOMEM;
        }
    }
    release_bindings(engine->host_allocator, &bindings);
    size_t count = live_shares(engine, NULL);
    if (count) {
        image->shares = nmo_alloc_zeroed_array(&image->allocator, count, sizeof(*image->shares),
                                                _Alignof(struct eng_checkpoint_share));
        if (!image->shares) {
            nmo_engine_checkpoint_destroy(image);
            return NMO_ERR_NOMEM;
        }
        image->share_count = live_shares(engine, image->shares);
        if (!retain_shares(image)) {
            image->share_count = 0;
            nmo_engine_checkpoint_destroy(image);
            return NMO_ERR_NOMEM;
        }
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
    return capture(engine, flags, NULL, out, NULL);
}

static nmo_status_t capture_tracked_root(nmo_engine_t *engine, uint32_t flags,
                                         nmo_engine_checkpoint_t **out) {
    nmo_status_t status = capture(engine, flags, NULL, out, NULL);
    if (status == NMO_OK) nmo_region_image_track_root((*out)->engine);
    return status;
}

#ifdef NMO_COW_ENABLED
nmo_status_t nmo_engine_checkpoint_capture_local_root(nmo_engine_t *engine, uint32_t flags,
                                                      nmo_engine_checkpoint_t **out) {
    return capture_tracked_root(engine, flags, out);
}
#endif

nmo_status_t nmo_engine_checkpoint_capture_sector_root(nmo_engine_t *engine, uint32_t flags,
                                                       nmo_engine_checkpoint_t **out) {
    nmo_status_t status = capture_tracked_root(engine, flags, out);
#ifdef NMO_COW_ENABLED
    if (status == NMO_OK) {
        index_transfer_root(engine, *out);
        (*out)->copy_cache = nmo_alloc_zeroed_array(&(*out)->allocator, 1, sizeof(struct copy_cache),
                                                    _Alignof(struct copy_cache));
    }
#endif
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
    return capture(engine, root->flags, root, out, NULL);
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
            if (image->shares[i].shared_stats)
                image->shares[i].shared_stats(image->shares[i].data,
                                              share_of(image->root, image->shares[i].identity), &stats);
        stats.handle_bytes = image->handle_bytes;
#ifdef NMO_COW_ENABLED
        if (image->origin) stats.handle_bytes += 64 + image->origin_size;
        /* The local layout is retained once by its sector root. It adds
         * storage, but does not change the decoded size of this checkpoint. */
        if (image->copy_cache && image->copy_cache->index) {
            const nmo_engine_checkpoint_t *index = image->copy_cache->index;
            stats.engine_bytes += nmo_region_image_bytes(index->engine);
            stats.handle_bytes += index->handle_bytes + 64 + index->origin_size;
        }
#endif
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
#ifdef NMO_COW_ENABLED
    if (engine->vm_host->page_view) eng_page_view_close(engine, true);
    eng_param_delta_close(engine, true);
#endif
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
#include "type/nmo_type_guids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_object_guids.h"
#include "object/nmo_class_ids.h"
#include "object/builtin/nmo_object_schemas.h"
/* Fields are named by traversal order, never by the sender's address.
 * Match the complete layout before accepting the selected changes. */
#include "checkpoint_fields.h"

typedef struct transfer_schema {
    eng_transfer_visitor_t visitor;
    const nmo_region_image_t *root;
    const nmo_engine_transfer_t *packet;
    size_t bytes, count;
    uint32_t ordinal;
    uint64_t layout;
    nmo_engine_checkpoint_t *index;
    const transfer_slot_t *indexed;
    bool failed, binding, sample;
    uint8_t column;
    uint32_t page;
    size_t page_count, page_bytes;
    bool samples[TRANSFER_FIELDS];
    transfer_page_t pages[TRANSFER_LIMIT / ENG_GRAPH_PAGE_BYTES];
    void *resolved[TRANSFER_FIELDS];
    nmo_region_field_t fields[TRANSFER_FIELDS];
    transfer_record_t records[TRANSFER_FIELDS];
} transfer_schema_t;

static void visit_field(eng_transfer_visitor_t *visitor, const void *data, size_t n)
{
    transfer_schema_t *s = (transfer_schema_t *)visitor;
    /* Bound the unchanged interior retained between two distant writes
     * in a queue or mesh. The receiver indexes the same fixed extents. */
    if (n > UINT32_MAX - 512) { s->failed = true; return; }
    if (n > 512 && data) {
        for (size_t at = 0; at < n && !s->failed; at += 512)
            visit_field(visitor, (const unsigned char *)data + at, n - at < 512 ? n - at : 512);
        return;
    }
    uint32_t id = ++s->ordinal;
    if (!id || n > UINT32_MAX || (n && !data)) s->failed = true;
    if (s->failed || !n) return;
    if (!s->indexed)
        s->layout = (s->layout ^ ((uint64_t)id << 32) ^ n ^ s->binding ^
                     ((uint64_t)s->page << 10) ^ ((uint64_t)s->sample << 63)) * UINT64_C(1099511628211);
    if (s->index) {
        if (s->index->slots) {
            if (id > s->index->slot_count) s->failed = true;
            else s->index->slots[id - 1] = (transfer_slot_t){
                data, (uint32_t)n, 0, s->binding, s->sample, s->column, false, s->page};
        }
        return;
    }
    const void *base = NULL;
    uint32_t extent = (uint32_t)n, start = 0;
    if (s->packet) {
        if (s->count == s->packet->count || s->packet->records[s->count].ordinal != id) return;
        const transfer_record_t *r = &s->packet->records[s->count];
        if ((r->binding != 0) != s->binding || !nmo_region_root_field(s->root, data, n) ||
            r->extent != n || r->offset > n || r->size > n - r->offset) {
            s->failed = true;
            return;
        }
        start = r->offset;
        n = r->size;
    } else {
        base = nmo_region_root_field(s->root, data, n);
        /* External immutable storage does not participate in this region. */
        if (!base || (!s->sample && !memcmp(data, base, n))) return;
        const unsigned char *src = data, *ref = base;
        if (!s->sample) {
            while (n - start >= 64 && !memcmp(src + start, ref + start, 64)) start += 64;
            while (n - start >= 64 && !memcmp(src + n - 64, ref + n - 64, 64)) n -= 64;
        }
        base = ref + start;
        n -= start;
    }
    if (s->count == TRANSFER_FIELDS || n > TRANSFER_LIMIT - s->bytes) {
        s->failed = true;
        return;
    }
    s->samples[s->count] = s->sample;
    s->fields[s->count] = (nmo_region_field_t){(unsigned char *)data + start, n, base};
    /* Resolve the origin while the range index entry is still hot. */
    uint32_t origin = s->indexed ? s->indexed[id - 1].origin + start : 0;
    s->records[s->count++] = (transfer_record_t){id, origin, s->binding, extent, start, (uint32_t)n, 0, 0};
    s->bytes += n;
}

static void visit_sample(eng_transfer_visitor_t *v, const void *data, size_t n)
{
    transfer_schema_t *s = (transfer_schema_t *)v;
    s->sample = true;
    visit_field(v, data, n);
    s->sample = false;
}

static void visit_constraint(eng_transfer_visitor_t *v, void *const *handle)
{
    transfer_schema_t *s = (transfer_schema_t *)v;
    s->binding = true;
    visit_field(v, handle, sizeof(*handle));
    s->binding = false;
}

static int field_order(const void *lhs, const void *rhs)
{
    uintptr_t a = (uintptr_t)((const nmo_region_field_t *)lhs)->data;
    uintptr_t b = (uintptr_t)((const nmo_region_field_t *)rhs)->data;
    return (a > b) - (a < b);
}

static void visit_queue(eng_transfer_visitor_t *v, const nmo_array_t *a, size_t width)
{
    ENG_TRANSFER(v, a->count);
    v->visit(v, a->data, a->capacity * width);
}

/* Data array values without pointers, held by a cell or by its parameter object. */
static bool portable_cell(nmo_guid_t type, size_t size)
{
    return (size == 2 * sizeof(float) && nmo_guid_equals(type, CKPGUID_2DVECTOR)) ||
           (size == 16 * sizeof(float) && nmo_guid_equals(type, CKPGUID_MATRIX)) ||
           (size == sizeof(uint32_t) && (nmo_guid_equals(type, CKPGUID_BOOL) ||
            nmo_guid_equals(type, CKPGUID_3DENTITY) || nmo_guid_equals(type, CKPGUID_GROUP)));
}

static void visit_execution(nmo_engine_t *e, eng_transfer_visitor_t *v)
{
    eng_messages_t *m = &e->messages;
    visit_queue(v, &m->received, sizeof(eng_received_t));
    visit_queue(v, &m->sent, sizeof(uint32_t));
    visit_queue(v, &m->waits, sizeof(eng_wait_t));
    ENG_TRANSFER(v, m->free_slot);
    for (size_t i = 0; i < m->pages.count; ++i) {
        const nmo_engine_message_t *page = NMO_ARRAY_DATA(nmo_engine_message_t *, &m->pages)[i];
        for (uint32_t j = 0; j < ENG_MESSAGES_PER_PAGE; ++j) {
            const nmo_engine_message_t *msg = &page[j];
            v->visit(v, &msg->slot, offsetof(nmo_engine_message_t, parameter_capacity) -
                                   offsetof(nmo_engine_message_t, slot));
            if (msg->parameters)
                v->visit(v, msg->parameters, msg->parameter_capacity * sizeof(nmo_object_id_t));
        }
    }
    visit_queue(v, &e->listed, sizeof(eng_listed_t));
    visit_queue(v, &e->pending_objects, sizeof(nmo_object_id_t));
    visit_queue(v, &e->scratch_io, sizeof(int32_t));
    visit_queue(v, &e->indexes, sizeof(int32_t));
    visit_queue(v, &e->links, sizeof(eng_link_t));
    ENG_TRANSFER(v, e->activity_capacity);
    ENG_TRANSFER(v, e->pending_scripts);
    uint32_t count;
    eng_object_t *objects = eng_beobjects_slice(e, &count);
    v->visit(v, objects, (size_t)count * sizeof(*objects));
    for (size_t i = 0; i < e->nodes.count; ++i) {
        const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &e->nodes)[i];
        if (node->state_portable && node->state.value)
            v->visit(v, eng_blob_resolve(e, node->state), node->state_size);
        ENG_TRANSFER(v, node->flags);
        ENG_TRANSFER(v, node->reset_generation);
        ENG_TRANSFER(v, node->physics_binding);
        ENG_TRANSFER(v, node->scene_active);
        ENG_TRANSFER(v, node->delayed_count);
        ENG_TRANSFER(v, node->stack_count);
    }
    for (size_t i = 0; i <= e->additional_scenes.count; ++i) {
        const eng_scene_t *scene = i ? &NMO_ARRAY_DATA(eng_scene_t, &e->additional_scenes)[i - 1]
                                     : &e->level_scene;
        for (size_t j = 0; j < scene->members.count; ++j)
            ENG_TRANSFER(v, NMO_ARRAY_DATA(eng_scene_member_t, &scene->members)[j].flags);
    }
    nmo_world_iter_t it;
    nmo_world_query_begin(e->world, &(nmo_world_query_desc_t){.class_id = NMO_CID_BEOBJECT,
                                                               .derived = true}, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; ++i) {
            nmo_world_row_t row = nmo_world_iter_row(&it, i);
            const nmo_object_state_t *obj = nmo_world_row_get(&row, NMO_CID_OBJECT);
            if (obj) ENG_TRANSFER(v, obj->visibility_flags);
        }
    }
    nmo_world_query_begin(e->world, &(nmo_world_query_desc_t){.class_id = NMO_CID_DATAARRAY}, &it);
    while (nmo_world_query_next(&it)) {
        const eng_array_t *arrays = nmo_world_row_get(&it.row, e->array_cid);
        if (!arrays) continue;
        for (size_t i = 0; i < it.count; ++i) {
            const eng_array_t *array = &arrays[i];
            for (size_t j = 0; j < array->row_count * array->column_count; ++j) {
                const eng_cell_t *cell = &array->cells[j];
                ENG_TRANSFER(v, cell->value);
                if (!cell->data) continue;
                nmo_guid_t type = array->columns[j % array->column_count].param_type;
                if (portable_cell(type, cell->size)) v->visit(v, cell->data, cell->size);
            }
        }
    }
}

static bool transfer_schema(nmo_engine_t *e, transfer_schema_t *s)
{
    eng_transfer_visitor_t *v = &s->visitor;
    v->visit = visit_field;
    v->constraint = visit_constraint;
    v->sample = visit_sample;
    s->layout = UINT64_C(14695981039346656037);
    /* Last clock sample is process-monotonic and can differ at a common root. */
    visit_sample(v, &e->monotonic.last, sizeof(e->monotonic.last));
    ENG_TRANSFER(v, e->monotonic.seen);
    ENG_TRANSFER(v, e->frame);
    ENG_TRANSFER(v, e->time);
    ENG_TRANSFER(v, e->frame_start_time);
    ENG_TRANSFER(v, e->delta);
    ENG_TRANSFER(v, e->raw_delta);
    ENG_TRANSFER(v, e->random_state);
    ENG_TRANSFER(v, e->profile);
    ENG_TRANSFER(v, e->block_executions);
    ENG_TRANSFER(v, e->trace_events);
    for (size_t i = 0; i < e->managers.count; ++i) {
        const eng_manager_t *m = &NMO_ARRAY_DATA(eng_manager_t, &e->managers)[i];
        const eng_manager_desc_t *d = m->desc;
        unsigned char *state = eng_manager_resolve(e, m->state);
        for (uint32_t j = 0; j < 2; ++j) {
            size_t n = d->transfer_fields[j].size;
            if (!n) continue;
            size_t at = d->transfer_fields[j].offset;
            if (!state || at > d->state_size || n > d->state_size - at) return false;
            visit_field(v, state + at, n);
        }
        if (d->visit_transfer) d->visit_transfer(e, state, v);
    }
    eng_paged_table_t *tables[TRANSFER_COLUMNS];
    transfer_columns(e, tables);
    for (size_t i = 0; i < sizeof(tables) / sizeof(tables[0]); ++i) {
        const eng_paged_table_t *t = tables[i];
        for (uint32_t j = 0; j < t->page_count; ++j) {
            if (t->page_shared && t->page_shared[j]) return false;
            if (((size_t)t->elem_size << t->page_shift) != column_bytes(i)) return false;
            s->column = s->index ? (uint8_t)(i + 1) : 0;
            s->page = j;
            visit_field(v, t->pages[j], (size_t)t->elem_size << t->page_shift);
        }
    }
    s->column = 0;
    s->page = 0;
    for (size_t i = 0; i < eng_entity_count(e); ++i) {
        const eng_entity_slot_t *slot = eng_entity_slot(e, i);
        if (slot->transform_offset) ENG_TRANSFER(v, *eng_entity_at(e, i));
        if (slot->render_offset) ENG_TRANSFER(v, *eng_entity_render_at(e, (int32_t)i));
    }
    /* Only standard value types. A custom inline parameter can hide a pointer. */
    for (uint32_t i = 0; i < e->params.count; ++i) {
        const eng_param_t *p = &NMO_ARRAY_DATA(eng_param_t, &e->params)[i];
        if (p->slot_plus_one == i + 1 && p->value.payload &&
            ((p->value.size == 16 * sizeof(float) && nmo_guid_equals(p->type, CKPGUID_MATRIX)) ||
             (p->array_value && !p->deletion_shortcuts.value && portable_cell(p->type, p->value.size)))) {
            visit_field(v, eng_param_payload(e, p), p->value.size);
            continue;
        }
        if (p->slot_plus_one == i + 1 && p->value.reserved_bytes &&
            nmo_guid_equals(p->type, CKPGUID_MESH)) {
            ENG_TRANSFER(v, p->value.size);
            visit_field(v, eng_param_payload(e, p), sizeof(nmo_object_id_t));
            continue;
        }
        if (p->slot_plus_one == i + 1 && p->value.reserved_bytes &&
            nmo_guid_equals(p->type, CKPGUID_STRING)) {
            ENG_TRANSFER(v, p->value.size);
            visit_field(v, eng_param_payload(e, p), p->value.reserved_bytes);
            continue;
        }
        if (p->slot_plus_one == i + 1 && !p->value.payload && !p->array_value &&
            !p->deletion_shortcuts.value && (nmo_guid_equals(p->type, CKPGUID_STRING) ||
            nmo_guid_equals(p->type, CKPGUID_MESH) || nmo_guid_equals(p->type, CKPGUID_OBJECTARRAY))) {
            uint32_t page = i >> ENG_HOT_PAGE_SHIFT;
            if (e->param_slots.page_shared && e->param_slots.page_shared[page]) return false;
            ENG_TRANSFER(v, p->value.size);
            s->page = i + 1u;
            visit_field(v, eng_param_slot_ro(e, i), sizeof(eng_param_hot_slot_t));
            s->page = 0;
            continue;
        }
        if (p->slot_plus_one != i + 1 || p->value.payload || p->array_value ||
            p->deletion_shortcuts.value || p->value.size > 16 || !p->value.size) continue;
        nmo_guid_t type = p->type;
        if (nmo_guid_equals(type, CKPGUID_INT) || nmo_guid_equals(type, CKPGUID_BOOL) ||
            nmo_guid_equals(type, CKPGUID_FLOAT) || nmo_guid_equals(type, CKPGUID_ANGLE) ||
            nmo_guid_equals(type, CKPGUID_PERCENTAGE) || nmo_guid_equals(type, CKPGUID_TIME) ||
            nmo_guid_equals(type, CKPGUID_VECTOR) || nmo_guid_equals(type, CKPGUID_QUATERNION) ||
            nmo_guid_equals(type, CKPGUID_COLOR) || nmo_guid_equals(type, CKPGUID_BEOBJECT) ||
            nmo_guid_equals(type, CKPGUID_OBJECT3D) || nmo_guid_equals(type, CKPGUID_OBJECT) ||
            nmo_guid_equals(type, CKPGUID_GROUP) ||
            nmo_guid_equals(type, CKPGUID_SCRIPT) || nmo_guid_equals(type, CKPGUID_MATERIAL) ||
            nmo_guid_equals(type, CKPGUID_SOUND) || nmo_guid_equals(type, CKPGUID_2DVECTOR) ||
            nmo_guid_equals(type, CKPGUID_3DENTITY) || nmo_guid_equals(type, CKPGUID_WAVESOUND)) {
            uint32_t page = i >> ENG_HOT_PAGE_SHIFT;
            if (e->param_slots.page_shared && e->param_slots.page_shared[page]) return false;
            s->page = i + 1u;
            visit_field(v, eng_param_slot_ro(e, i), p->value.size);
            s->page = 0;
        }
    }
    visit_execution(e, v);
    return !s->failed;
}

static int range_order(const void *lhs, const void *rhs)
{
    uintptr_t a = ((const transfer_range_t *)lhs)->start;
    uintptr_t b = ((const transfer_range_t *)rhs)->start;
    return (a > b) - (a < b);
}

/* A transferable allocation has a single owner. Reject aliases here so
 * the dirty-run walk never has to guess which field names a changed byte. */
static bool index_ranges(nmo_engine_checkpoint_t *image)
{
    image->ranges = nmo_alloc_zeroed_array(&image->allocator, image->slot_count,
                                            sizeof(*image->ranges), _Alignof(transfer_range_t));
    if (!image->ranges) return false;
    for (uint32_t i = 0; i < image->slot_count; ++i) {
        const transfer_slot_t *slot = &image->slots[i];
        if (!slot->extent || !nmo_region_root_field(image->engine, slot->data, slot->extent))
            continue;
        image->slots[i].local = true;
        if (slot->column && !slot->page) image->column_first[slot->column - 1] = i + 1;
        if (slot->sample) {
            if (image->sample_count == sizeof(image->sample_slots) / sizeof(*image->sample_slots))
                return false;
            image->sample_slots[image->sample_count++] = i + 1;
        }
        image->ranges[image->range_count++] = (transfer_range_t){(uintptr_t)slot->data, i + 1, slot->extent};
    }
    qsort(image->ranges, image->range_count, sizeof(*image->ranges), range_order);
    for (uint32_t i = 1; i < image->range_count; ++i) {
        const transfer_range_t *prev = &image->ranges[i - 1];
        if (image->ranges[i].start - prev->start < image->slots[prev->ordinal - 1].extent)
            return false;
    }
    /* Only declared value bytes go into the shared baseline. Opaque
     * bindings stay local. No foreign region or allocator is retained. */
    for (uint32_t i = 0; i < image->range_count; ++i) {
        transfer_slot_t *slot = &image->slots[image->ranges[i].ordinal - 1];
        if (slot->binding || slot->sample) continue;
        if (!slot->column && slot->page && slot->page <= image->param_count) {
            uint32_t idx = slot->page - 1u;
            static const unsigned char zero[16] = {0};
            if (!memcmp((const unsigned char *)slot->data + slot->extent, zero, 16 - slot->extent))
                image->param_widths[idx] = (uint8_t)slot->extent;
            slot->origin = idx * sizeof(eng_param_hot_slot_t);
            continue;
        }
        slot->origin = (uint32_t)image->origin_size;
        image->origin_size += slot->extent;
    }
    image->origin = eng_shared_page_new(NULL, image->origin_size);
    if (image->origin) {
#ifdef NMO_COMPACT_CHECKPOINTS
        image->dictionary = nmo_alloc_zeroed_array(&image->allocator, 1, sizeof(*image->dictionary),
                                                     _Alignof(field_dictionary_t));
#endif
        for (uint32_t i = 0; i < image->range_count; ++i) {
            const transfer_slot_t *slot = &image->slots[image->ranges[i].ordinal - 1];
            if (!slot->binding && !slot->sample)
                memcpy(image->origin + slot->origin, slot->data, slot->extent);
        }
    }
    return true;
}

/* Pre-resolve receiver addresses once. The index can only be used after
 * proving that all live bytes still match this exact local root. */
static void index_transfer_root(nmo_engine_t *engine, nmo_engine_checkpoint_t *image)
{
    transfer_schema_t s = {.index = image};
    if (!image->topology_epoch || !transfer_schema(engine, &s) || !s.ordinal ||
        s.ordinal > 131072) return;
    if (engine->param_slots.count && engine->param_slots.count <= 131072u) {
        image->param_widths = nmo_alloc_zeroed_array(&image->allocator, engine->param_slots.count, 1, 1);
        if (image->param_widths) {
            image->param_count = engine->param_slots.count;
            image->origin_size = (size_t)image->param_count * sizeof(eng_param_hot_slot_t);
        }
    }
    image->slot_count = s.ordinal;
    image->layout = s.layout;
    image->slots = nmo_alloc_zeroed_array(&image->allocator, s.ordinal, sizeof(*image->slots),
                                          _Alignof(transfer_slot_t));
    if (!image->slots) return;
    s.ordinal = 0;
    if (!transfer_schema(engine, &s) || image->slot_count != s.ordinal || image->layout != s.layout) {
        nmo_free(&image->allocator, image->slots);
        image->slots = NULL;
    } else if (!index_ranges(image)) {
        nmo_free(&image->allocator, image->ranges);
        image->ranges = NULL;
    }
}

typedef struct projection {
    const nmo_engine_checkpoint_t *root;
    transfer_schema_t *schema;
    const eng_param_delta_t *params;
    uint32_t cursor, last;
    eng_paged_table_t *columns[TRANSFER_COLUMNS];
} projection_t;

/* Owned pages bypass migration records and the value stream entirely.
 * A NULL entry denotes a region-backed page that needs one private copy. */
static void add_page(projection_t *p, uint32_t ordinal, void *page)
{
    transfer_schema_t *s = p->schema;
    if (s->page_count == TRANSFER_LIMIT / ENG_GRAPH_PAGE_BYTES) {
        s->failed = true;
        return;
    }
    s->page_bytes += p->root->slots[ordinal - 1].extent;
    s->pages[s->page_count++] = (transfer_page_t){page, ordinal, p->root->slots[ordinal - 1].origin};
}

static void project_pages(projection_t *p)
{
    for (size_t i = 0; i < TRANSFER_COLUMNS; ++i) {
        eng_paged_table_t *table = p->columns[i];
        if (!table->page_shared) continue;
        uint32_t count = 0;
        const uint32_t *indices = eng_page_view_indices(table, &count);
        for (uint32_t k = 0; k < count; ++k) {
            uint32_t j = indices[k];
            void *page = eng_page_view_owned(table, j);
            if (!page) continue;
            uint32_t id = p->root->column_first[i] + j;
            if (!id || id > p->root->slot_count) {
                p->schema->failed = true;
                return;
            }
            const transfer_slot_t *slot = &p->root->slots[id - 1];
            if (slot->column != i + 1 || slot->page != j || !slot->local) {
                p->schema->failed = true;
                return;
            }
            add_page(p, id, page);
        }
    }
}

static void select_slot(projection_t *p, uint32_t ordinal)
{
    const transfer_slot_t *slot = &p->root->slots[ordinal - 1];
    transfer_schema_t *s = p->schema;
    if (slot->column && p->root->origin) {
        if (!eng_page_view_owned(p->columns[slot->column - 1], slot->page) &&
            memcmp(slot->data, p->root->origin + slot->origin, slot->extent))
            add_page(p, ordinal, NULL);
        return;
    }
    if (!slot->column && slot->page && p->params) {
        uint16_t pos = p->params->positions[slot->page - 1u];
        if (pos && pos != UINT16_MAX) return;
    }
    s->ordinal = ordinal - 1;
    s->binding = slot->binding;
    s->sample = slot->sample;
    visit_field(&s->visitor, slot->data, slot->extent);
}

/* The captured directory proves equality outside these runs. Check every
 * gap INSIDE each run, including padding, pointers and allocator metadata.
 * A slot crossing multiple changed lines only needs one comparison. */
static bool project_run(void *ctx, const unsigned char *live,
                        const unsigned char *before, size_t length)
{
    projection_t *p = ctx;
    const nmo_engine_checkpoint_t *root = p->root;
    uintptr_t start = (uintptr_t)live, end = start + length;
    /* Runs arrive in address order. Bracket the next range from the
     * cursor, keeping the search on the compact range array. */
    uint32_t lo = p->cursor, hi = lo;
    for (uint32_t step = 1; hi < root->range_count; step *= 2) {
        const transfer_range_t *r = &root->ranges[hi];
        if (r->start + r->extent > start) break;
        lo = hi + 1;
        hi += step;
    }
    if (hi > root->range_count) hi = root->range_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        const transfer_range_t *r = &root->ranges[mid];
        if (r->start + r->extent <= start) lo = mid + 1;
        else hi = mid;
    }
    size_t pos = 0;
    for (; lo < root->range_count; ++lo) {
        const transfer_range_t *r = &root->ranges[lo];
        if (r->start >= end) break;
        const transfer_slot_t *slot = &root->slots[r->ordinal - 1];
        size_t at = r->start > start ? r->start - start : 0;
        if (at > pos && memcmp(live + pos, before + pos, at - pos)) return false;
        if (!slot->sample && p->last != r->ordinal) {
            select_slot(p, r->ordinal);
            p->last = r->ordinal;
        }
        pos = r->start + slot->extent - start;
        if (pos >= length) break;
    }
    p->cursor = lo;
    return !p->schema->failed && (pos >= length || !memcmp(live + pos, before + pos, length - pos));
}

static bool resolve_fields(nmo_engine_t *e, const nmo_engine_checkpoint_t *root, transfer_schema_t *s)
{
    if (!root->slots) return transfer_schema(e, s);
    const nmo_engine_transfer_t *t = s->packet;
    if (root->layout != t->layout || t->count > TRANSFER_FIELDS) return false;
    for (size_t i = 0; i < t->count; ++i) {
        const transfer_record_t *r = &t->records[i];
        if (!r->ordinal || r->ordinal > root->slot_count) return false;
        const transfer_slot_t *slot = &root->slots[r->ordinal - 1];
        if (!slot->data || slot->extent != r->extent || slot->binding != (r->binding != 0) ||
            r->offset > r->extent || r->size > r->extent - r->offset ||
            (!slot->local && !nmo_region_root_field(s->root, slot->data, r->extent))) return false;
        s->samples[i] = slot->sample;
        /* The caller proved that live stores equal this root. Read its
         * dense mirror instead of faulting in scattered live pages twice. */
        unsigned char *dst = (unsigned char *)slot->data + r->offset;
        const void *before = root->origin && slot->local && !slot->sample && !slot->binding
            ? root->origin + slot->origin + r->offset : dst;
        s->fields[i] = (nmo_region_field_t){dst, r->size, before};
        s->bytes += r->size;
        ++s->count;
    }
    s->layout = root->layout;
    return true;
}

void nmo_engine_transfer_release(nmo_engine_transfer_t *t) {
    if (!t) return;
    if (t->overlay) {
        fields_free(t->overlay);
    } else {
        for (size_t i = 0; i < t->page_count; ++i) eng_shared_page_release(t->pages[i].data);
    }
    fields_drop(t);
    if (t->origin) eng_shared_page_release(t->origin);
    eng_param_batch_release(t->params);
    if (t->dynamics) t->codec->release(t->dynamics);
    nmo_allocator_t heap = nmo_allocator_default();
    nmo_free(&heap, t->copy);
    nmo_free(&heap, t->pages);
    nmo_free(&heap, t);
}

nmo_engine_transfer_t *nmo_engine_transfer_capture(nmo_engine_t *e,
        const nmo_engine_checkpoint_t *child, uint64_t lineage,
        const nmo_engine_transfer_codec_t *codec, size_t *bytes) {
    if (!child || !child->root || !nmo_engine_checkpoint_matches(e, child)) return NULL;
    return nmo_engine_transfer_capture_saved(e, child, lineage, codec, bytes);
}

nmo_engine_transfer_t *nmo_engine_transfer_capture_saved(nmo_engine_t *e,
        const nmo_engine_checkpoint_t *child, uint64_t lineage,
        const nmo_engine_transfer_codec_t *codec, size_t *bytes) {
    return nmo_engine_transfer_capture_saved_ex(e, child, lineage, codec, bytes, NULL);
}

void nmo_engine_transfer_begin(nmo_engine_t *engine)
{
    if (!nmo_engine_at_checkpoint_boundary(engine)) return;
    eng_paged_table_t *tables[TRANSFER_COLUMNS];
    transfer_columns(engine, tables);
    eng_page_view_begin(engine, tables, TRANSFER_COLUMNS);
    if (engine->runtime_region && !engine->param_delta)
        engine->param_delta = eng_param_delta_open(engine->param_slots.count);
}

nmo_engine_transfer_t *nmo_engine_transfer_publish(nmo_engine_t *engine,
    nmo_engine_checkpoint_t *root, uint64_t lineage, const nmo_engine_transfer_codec_t *codec,
    size_t *bytes, nmo_engine_transfer_status_t *status, nmo_engine_checkpoint_stats_t *stats,
    nmo_engine_checkpoint_t **undo) {
    if (status) *status = NMO_ENGINE_TRANSFER_BOUNDARY;
    nmo_engine_checkpoint_t *image;
    if (undo) *undo = NULL;
    checkpoint_projection_t projection = {codec ? codec->ops : NULL, codec ? codec->project : NULL, status};
    if (!root || !stats || !lineage || !bytes ||
        capture(engine, root->flags, root, &image, &projection) != NMO_OK) return NULL;
    nmo_engine_transfer_t *t = nmo_engine_transfer_capture_saved_ex(
        engine, image, lineage, codec, bytes, status);
    if (t) {
        *stats = nmo_engine_checkpoint_stats(image);
        /* Only the packet owns node data. The optional undo directory is worker scratch. */
        stats->engine_bytes = 0;
        if (undo) {
            /* A source needs only the root and the changed line masks.
             * Drop the short-lived provider image and its native pins. */
            if (image->provider_count) {
                image->inline_provider.ops->destroy(image->inline_provider.image);
                image->provider_count = 0;
            }
            *undo = image;
            return t;
        }
    }
    nmo_engine_checkpoint_destroy(image);
    return t;
}

nmo_engine_transfer_t *nmo_engine_transfer_capture_saved_ex(nmo_engine_t *e,
        const nmo_engine_checkpoint_t *child, uint64_t lineage,
        const nmo_engine_transfer_codec_t *codec, size_t *bytes, nmo_engine_transfer_status_t *status) {
    nmo_engine_transfer_status_t ignored;
    if (!status) status = &ignored;
    *status = NMO_ENGINE_TRANSFER_BOUNDARY;
    if (!e || !lineage || !child || !child->root || !bytes || !eng_engine_on_owner_thread(e) ||
        ((e->vm_host->page_view || e->param_delta) && !child->projected))
        return NULL;
    const nmo_engine_checkpoint_t *root = child->root;
    *status = NMO_ENGINE_TRANSFER_TOPOLOGY;
    if (!root->topology_epoch || (!child->basis && child->topology_epoch != root->topology_epoch) ||
        child->topology_epoch != live_topology(e)) return NULL;
    *status = NMO_ENGINE_TRANSFER_RESOURCES;
    if (child->module_cache != root->module_cache || child->share_count != root->share_count ||
        child->provider_count > 1 || !nmo_region_image_belongs(child->engine, e->runtime_region))
        return NULL;
    for (size_t i = 0; i < child->share_count; ++i)
        if (child->shares[i].data != share_of(root, child->shares[i].identity)) return NULL;
    *status = NMO_ENGINE_TRANSFER_REGION_SIZE;
    if (child->basis) root = child->basis;
    if (nmo_region_image_size(child->engine) != nmo_region_image_size(root->engine)) return NULL;
    *status = NMO_ENGINE_TRANSFER_SCHEMA;
    /* Only the header needs clearing. visit_field initializes each selected
     * record in full, and the receiver resolves each binding before use. */
    transfer_schema_t s;
    memset(&s, 0, offsetof(transfer_schema_t, samples));
    s.root = root->engine;
    if (root->ranges) {
        s.indexed = root->slots;
        projection_t p = {.root = root, .schema = &s, .params = e->param_delta};
        transfer_columns(e, p.columns);
        if (e->vm_host->page_view) project_pages(&p);
        if (!nmo_region_visit_saved_changes(child->engine, project_run, &p)) {
            if (!s.failed) *status = NMO_ENGINE_TRANSFER_UNMAPPED;
            return NULL;
        }
        for (uint32_t i = 0; i < root->sample_count; ++i) select_slot(&p, root->sample_slots[i]);
        s.layout = root->layout;
        if (s.failed) return NULL;
    } else {
        if (!transfer_schema(e, &s)) return NULL;
        nmo_region_field_t sorted[TRANSFER_FIELDS];
        memcpy(sorted, s.fields, s.count * sizeof(*sorted));
        qsort(sorted, s.count, sizeof(*sorted), field_order);
        *status = NMO_ENGINE_TRANSFER_UNMAPPED;
        if (!nmo_region_project_fields(e->runtime_region, child->engine, sorted, s.count)) return NULL;
    }
    *status = NMO_ENGINE_TRANSFER_STORAGE;
    if (s.page_bytes > TRANSFER_LIMIT - s.bytes) return NULL;
    size_t total = sizeof(nmo_engine_transfer_t) + s.count * sizeof(transfer_record_t) +
                   s.bytes * (root->origin ? 1 : 2);
    nmo_allocator_t heap = nmo_allocator_default();
    /* Records and payload are written once below. Only the ownership
     * header and opaque binding holes need zero initialization. */
    nmo_engine_transfer_t *t = nmo_alloc(&heap, total, _Alignof(nmo_engine_transfer_t));
    if (!t) return NULL;
    *t = (nmo_engine_transfer_t){0};
    if (child->basis) {
        t->copy = nmo_alloc(&heap, sizeof(*t->copy), _Alignof(copy_request_t));
        if (!t->copy) goto fail;
        *t->copy = child->root->copy_cache->request;
        total += sizeof(*t->copy);
    }
    if (root->origin) {
        if (!eng_shared_page_retain(root->origin)) goto fail;
        t->origin = root->origin;
    }
    eng_param_delta_t *delta = e->param_delta;
    if (delta && delta->count) {
        if (!t->origin || delta->count * sizeof(eng_param_hot_slot_t) >
            TRANSFER_LIMIT - s.bytes - s.page_bytes) goto fail;
        t->param_count = delta->limit;
        t->params = eng_param_delta_publish(delta, &total);
        if (!t->params) goto fail;
    }
    if (s.page_count) {
        t->pages = nmo_alloc_zeroed_array(&heap, s.page_count, sizeof(*t->pages), _Alignof(transfer_page_t));
        if (!t->pages) goto fail;
        total += s.page_bytes + s.page_count * (64 + sizeof(*t->pages));
        for (size_t i = 0; i < s.page_count; ++i) {
            transfer_page_t item = s.pages[i];
            if (item.data) {
                if (!eng_shared_page_retain(item.data)) goto fail;
            } else {
                const transfer_slot_t *slot = &root->slots[item.ordinal - 1];
                item.data = eng_shared_page_new(slot->data, slot->extent);
                if (!item.data) goto fail;
            }
            t->pages[t->page_count++] = item;
        }
    }
    t->lineage = lineage;
    t->layout = s.layout;
    t->bytes = s.bytes;
    t->count = s.count;
    memcpy(t->records, s.records, s.count * sizeof(*s.records));
    unsigned char *data = (unsigned char *)(t->records + s.count);
    const nmo_region_field_t *fields = s.fields;
    t->types = child->type_version;
    t->operations = child->operation_version;
    /* Keep live field spans as the packet input. For large transfers
     * gather the residual directly without first copying every page. */
    const nmo_engine_checkpoint_t *basis = root;
    const size_t frontier = 176u * 1024u;
    const size_t physics = t->origin && s.bytes >= 4096 ? nmo_engine_checkpoint_stats(child).physics_bytes : 0;
    const bool gather = basis->dictionary && s.bytes >= 48u * 1024u &&
                        (total >= frontier || physics > frontier - total);
    size_t pos = 0;
    for (size_t i = 0; i < s.count; ++i) {
        if (s.records[i].binding) {
            *status = NMO_ENGINE_TRANSFER_BINDING;
            if (!child->provider_count || !codec || !codec->constraint_key ||
                !codec->constraint_at || codec->ops != child->inline_provider.ops) goto fail;
            void *before;
            memcpy(&before, fields[i].before, sizeof(before));
            /* Old and new proxies may both be occupied after compaction.
             * Only the occupancy bit crosses the boundary. The codec validates
             * the complete prior binding map before installing replacements. */
            t->records[i].occupied = before != NULL;
            if (!gather) memset(data + pos, 0, fields[i].size);
            if (!t->origin) memset(data + s.bytes + pos, 0, fields[i].size);
            t->records[i].value = UINT32_MAX;
            *status = NMO_ENGINE_TRANSFER_STORAGE;
        } else if (!gather) {
            if (!t->origin) memcpy(data + s.bytes + pos, fields[i].before, fields[i].size);
            memcpy(data + pos, fields[i].data, fields[i].size);
        }
        pos += fields[i].size;
    }
    if (child->provider_count) {
        *status = NMO_ENGINE_TRANSFER_PROVIDER;
        eng_checkpoint_bindings_t b;
        if (!codec || !codec->capture || !codec->apply || !codec->release ||
            codec->ops != child->inline_provider.ops ||
            checkpoint_status(e, child->flags, true, &b) != NMO_OK) goto fail;
        size_t cost = 0;
        t->codec = codec;
        root = child->root;
        bool ok = root_compatible(e, &b, root);
        for (size_t i = 0; ok && i < s.count; ++i) {
            if (!s.records[i].binding) continue;
            void *handle = *(void **)fields[i].data;
            if (!handle) continue;
            uint32_t key = codec->constraint_key(b.entries[0].provider, handle);
            ok = key && key != UINT32_MAX;
            t->records[i].value = key;
        }
        if (ok)
            t->dynamics = codec->capture(b.entries[0].provider, root->inline_provider.image,
                                          child->inline_provider.image, lineage, &cost);
        release_bindings(e->host_allocator, &b);
        if (!t->dynamics || cost > SIZE_MAX - total) goto fail;
        total += cost;
    }
    /* Keep hot snapshots directly readable. Reserve headroom for the
     * host edge and compact only large snapshots, including native pages
     * in the decision. Bindings have zero-filled payloads, never pointers. */
    if (basis->dictionary && s.bytes >= 48u * 1024u &&
        (total >= frontier || physics > frontier - total)) {
        nmo_engine_transfer_t *small = fields_pack(t, basis->dictionary, fields, &total);
        if (small) {
            nmo_free(&heap, t);
            t = small;
        } else if (gather) {
            pos = 0;
            for (size_t i = 0; i < s.count; ++i) {
                if (s.records[i].binding) memset(data + pos, 0, fields[i].size);
                else memcpy(data + pos, fields[i].data, fields[i].size);
                pos += fields[i].size;
            }
        }
    }
    const bool large = t->origin && s.bytes >= 4096 && (total >= frontier || physics > frontier - total);
    if (large && !t->anchors) {
        size_t packed;
        const void *block = nmo_region_pack_values(e->runtime_region, data, pos, &packed);
        if (block) {
            size_t header = (size_t)(data - (unsigned char *)t);
            nmo_engine_transfer_t *small = nmo_alloc(&heap, header + packed,
                                                       _Alignof(nmo_engine_transfer_t));
            if (small) {
                memcpy(small, t, header);
                memcpy((unsigned char *)small + header, block, packed);
                small->raw = pos;
                small->packed = packed;
                nmo_free(&heap, t);
                t = small;
                total -= pos - packed;
            }
        }
    }
    if (large && t->anchors)
        fields_compact_overlay(t, basis, &total);
    *status = NMO_ENGINE_TRANSFER_OK;
    *bytes = total;
    return t;
fail:
    nmo_engine_transfer_release(t);
    return NULL;
}

bool nmo_engine_transfer_apply(nmo_engine_t *e, const nmo_engine_checkpoint_t *root,
                               uint64_t lineage, const nmo_engine_transfer_t *t) {
    return t && root && !root->root && lineage == t->lineage &&
           nmo_engine_checkpoint_matches(e, root) &&
           nmo_engine_transfer_apply_saved_root(e, root, lineage, t);
}

bool nmo_engine_transfer_apply_saved_root(nmo_engine_t *e, const nmo_engine_checkpoint_t *root,
                                          uint64_t lineage, const nmo_engine_transfer_t *t) {
    if (!e || !t || lineage != t->lineage || !root || root->root ||
        !eng_engine_on_owner_thread(e) || !e->runtime_region || e->vm_host->page_view || e->param_delta ||
        !nmo_region_image_belongs(root->engine, e->runtime_region) ||
        nmo_memory_region_used(e->runtime_region) != nmo_region_image_size(root->engine) ||
        root->type_version != t->types || root->operation_version != t->operations ||
        root->provider_count != (size_t)(t->dynamics != NULL)) return false;
    const nmo_engine_checkpoint_t *basis = root;
    struct copy_cache pending = {0};
    if (t->copy) {
        /* A rejected packet must not claim the root's one layout slot. */
        struct copy_cache *cache = root->copy_cache;
        if (!cache) return false;
        basis = copy_basis(e, root, t->copy, cache->index ? cache : &pending);
        if (!basis || nmo_memory_region_prepare(e->runtime_region, basis->engine) != NMO_OK) {
            nmo_engine_checkpoint_destroy(pending.index);
            return false;
        }
        nmo_memory_region_commit(e->runtime_region, basis->engine, root->engine);
        eng_bump_vm_epoch(e);
        e->vm_host->region_generation = nmo_memory_region_restore_generation(e->runtime_region);
    }
    bool ok = apply_fields(e, root, basis, lineage, t);
    if (!ok && basis != root) {
        nmo_memory_region_commit(e->runtime_region, root->engine, NULL);
        reset_basis_epoch(e, root->topology_epoch);
        nmo_engine_checkpoint_destroy(pending.index);
    } else if (pending.index) {
        *root->copy_cache = pending;
    }
    return ok;
}

static bool apply_decoded_fields(nmo_engine_t *e, const nmo_engine_checkpoint_t *owner,
                                 const nmo_engine_checkpoint_t *root, uint64_t lineage,
                                 const nmo_engine_transfer_t *packet, nmo_engine_transfer_t *decoded)
{
    const nmo_engine_transfer_t *t = decoded ? decoded : packet;
    transfer_schema_t s;
    memset(&s, 0, offsetof(transfer_schema_t, samples));
    s.root = root->engine;
    s.packet = t;
    if (!resolve_fields(e, root, &s) || s.layout != t->layout || s.bytes != t->bytes ||
        s.count != t->count) return false;
    const nmo_region_field_t *fields = s.fields;
    const unsigned char *data = (const unsigned char *)(t->records + t->count);
    size_t pos = 0;
    for (size_t i = 0; i < s.count; ++i) {
        uint32_t key = t->records[i].binding ? t->records[i].value : 0;
        if (key) {
            if (!t->dynamics || owner->inline_provider.ops != t->codec->ops ||
                (*(void **)fields[i].data != NULL) != t->records[i].occupied) return false;
        } else if (!s.samples[i] &&
            memcmp(fields[i].before ? fields[i].before : fields[i].data,
                   t->origin ? t->origin + t->records[i].value : data + t->bytes + pos,
                   fields[i].size)) return false;
        pos += fields[i].size;
    }
    /* First prove the receiving layout and baseline. Only then materialize
     * residuals and acquire views. No writes can fail after provider commit. */
    if (decoded && !fields_stage(root, decoded, s.resolved)) return false;
    eng_checkpoint_bindings_t b;
    if (t->packed) {
        data = nmo_region_unpack_values(e->runtime_region, data, t->packed, t->raw);
        if (!data) return false;
    }
    if (checkpoint_status(e, owner->flags, false, &b) != NMO_OK) return false;
    bool ok = root_compatible(e, &b, owner);
    eng_page_view_t *views = NULL;
    if (ok && t->page_count) {
        eng_paged_table_t *columns[TRANSFER_COLUMNS];
        transfer_columns(e, columns);
        ok = root->ranges && t->origin;
        for (size_t i = 0; ok && i < t->page_count; ++i) {
            const transfer_page_t *page = &t->pages[i];
            if (!page->ordinal || page->ordinal > root->slot_count) { ok = false; break; }
            const transfer_slot_t *slot = &root->slots[page->ordinal - 1];
            ok = slot->local && slot->column && slot->column <= TRANSFER_COLUMNS &&
                 slot->extent == column_bytes(slot->column - 1) &&
                 !memcmp(root->origin ? root->origin + slot->origin : slot->data,
                         t->origin + page->origin, slot->extent) &&
                 eng_page_view_stage(&views, columns[slot->column - 1], slot->page, page->data);
        }
    }
    eng_param_delta_t *params = NULL;
    if (ok && t->params) {
        if (root->ranges && t->origin && root->param_count == t->param_count &&
            root->param_count == e->param_slots.count)
            params = eng_param_delta_stage(e, t->params, root->param_widths, t->origin, root->origin);
        ok = params != NULL;
    }
    if (ok && t->dynamics) {
        ok = b.entries[0].ops == t->codec->ops;
        for (size_t i = 0; ok && i < s.count; ++i) {
            uint32_t key = t->records[i].binding ? t->records[i].value : 0;
            if (!key) continue;
            if (key == UINT32_MAX) {
                s.resolved[i] = NULL;
                continue;
            }
            s.resolved[i] = t->codec->constraint_at(b.entries[0].provider, t->dynamics, key);
            ok = s.resolved[i] != NULL;
        }
        if (ok) ok = t->codec->apply(b.entries[0].provider, lineage, t->dynamics);
    }
    release_bindings(e->host_allocator, &b);
    if (!ok) {
        eng_param_delta_drop(params);
        eng_page_view_cancel(views);
        return false;
    }
    eng_page_view_install(e, views);
    e->param_delta = params;
    /* All remaining writes are infallible, after root and provider validation. */
    pos = 0;
    for (size_t i = 0; i < s.count; ++i) {
        if (t->records[i].binding) *(void **)fields[i].data = s.resolved[i];
        else memcpy(fields[i].data, decoded ? s.resolved[i] : data + pos, fields[i].size);
        pos += fields[i].size;
    }
    e->vm_host->binding_epoch = ++e->vm_host->vm_epoch;
    ++e->vm_host->keyboard_epoch;
    e->vm_host->verification_size = 0;
    return true;
}

static bool apply_fields(nmo_engine_t *e, const nmo_engine_checkpoint_t *owner,
                         const nmo_engine_checkpoint_t *root, uint64_t lineage,
                         const nmo_engine_transfer_t *t)
{
    if (!t->anchors) return apply_decoded_fields(e, owner, root, lineage, t, NULL);
    nmo_engine_transfer_t *raw = fields_unpack(t);
    if (!raw) return false;
    bool ok = (!t->overlay || fields_expand_overlay(raw, t, root)) &&
              apply_decoded_fields(e, owner, root, lineage, t, raw);
    if (t->overlay) fields_drop_overlay(raw);
    fields_free(raw);
    return ok;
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
    size_t previous_count = live_shares(engine, NULL);
    if (previous_count > ENG_CHECKPOINT_INLINE_CAP) {
        previous = (struct eng_checkpoint_share *)eng_storage_calloc(
            engine->host_allocator, previous_count, sizeof(*previous));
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
    if (!retain_shares(image)) {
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
    if (previous_count)
        live_shares(engine, previous);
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
#ifdef NMO_COW_ENABLED
    /* A full capture or matches() can materialize the view without
     * advancing a frame. Its backing bytes then need a full root restore. */
    if (source && source->projected && source->page_materializations != host->page_materializations)
        source = NULL;
    if (host->page_view) eng_page_view_close(engine, false);
    eng_param_delta_close(engine, false);
#endif
    nmo_memory_region_commit(region, image->engine, source ? source->engine : NULL);
    /* Always invalidate the live dispatch indexes. A direct region restore or
       any structural edit also invalidates the immutable program. */
    if (same_topology) host->binding_epoch = ++host->vm_epoch;
    else eng_bump_vm_epoch(engine);
    /* A failed speculative edit must not permanently invalidate projections
     * of the restored topology. VM cache epochs remain monotonic. */
    host->restored_topology = image->topology_epoch;
    engine->vm_host->verification_size = 0;
    engine->vm_host->region_generation = nmo_memory_region_restore_generation(region);
    release_shares(previous, previous_count);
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
#ifdef NMO_COW_ENABLED
    if (image->copy_cache) {
        nmo_engine_checkpoint_destroy(image->copy_cache->index);
        nmo_free(&image->allocator, image->copy_cache);
    }
    fields_forget(image->dictionary, &image->allocator);
    nmo_free(&image->allocator, image->dictionary);
    if (image->origin) eng_shared_page_release(image->origin);
    nmo_free(&image->allocator, image->param_widths);
    nmo_free(&image->allocator, image->ranges);
    nmo_free(&image->allocator, image->slots);
#endif
    nmo_free(&image->allocator, image->heap_providers);
    nmo_region_image_destroy(image->engine);
    nmo_engine_checkpoint_destroy(image->root);
    nmo_allocator_t alloc = image->allocator;
    alloc.user_data = NULL;
    nmo_free(&alloc, image);
}
#endif

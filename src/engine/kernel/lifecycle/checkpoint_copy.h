#ifndef ENG_KERNEL_LIFECYCLE_CHECKPOINT_COPY_H
#define ENG_KERNEL_LIFECYCLE_CHECKPOINT_COPY_H

#include "checkpoint_internal.h"
#include "region/nmo_memory_region_checkpoint.h"
#include "object/nmo_object_enum_defs.h"

/* Private to checkpoint.c. A local structural index for a script-free copy.
 * No addresses or region allocation contents travel with the recipe. */
typedef struct copy_request {
    eng_copy_recipe_t recipe;
    nmo_object_id_t group, array;
    size_t rows;
} copy_request_t;

struct copy_cache {
    copy_request_t request;
    nmo_engine_checkpoint_t *index;
};

static uint64_t live_topology(const nmo_engine_t *engine);
static bool apply_fields(nmo_engine_t *e, const nmo_engine_checkpoint_t *owner,
                         const nmo_engine_checkpoint_t *root, uint64_t lineage,
                         const nmo_engine_transfer_t *t);

static void reset_basis_epoch(nmo_engine_t *e, uint64_t topology)
{
    eng_bump_vm_epoch(e);
    e->vm_host->restored_topology = topology;
    e->vm_host->region_generation = nmo_memory_region_restore_generation(e->runtime_region);
}

/* An appended row can own parameter buffers. Recreate those allocations
 * through the array API, then transfer only the typed cell payloads. */
static void find_append(nmo_engine_t *e, const nmo_engine_checkpoint_t *root, copy_request_t *request)
{
    nmo_world_iter_t it;
    nmo_world_query_begin(e->world, &(nmo_world_query_desc_t){.class_id = NMO_CID_GROUP}, &it);
    while (nmo_world_query_next(&it)) {
        const eng_group_t *groups = nmo_world_row_get(&it.row, e->group_cid);
        if (!groups) continue;
        for (size_t i = 0; i < it.count; ++i) {
            const eng_group_t *g = &groups[i];
            if (g->count && g->objects[g->count - 1] == request->recipe.copies[0])
                request->group = g->id;
        }
    }
    nmo_world_query_begin(e->world, &(nmo_world_query_desc_t){.class_id = NMO_CID_DATAARRAY}, &it);
    while (nmo_world_query_next(&it)) {
        const eng_array_t *arrays = nmo_world_row_get(&it.row, e->array_cid);
        if (!arrays) continue;
        for (size_t i = 0; i < it.count; ++i) {
            const eng_array_t *a = &arrays[i];
            const size_t *n = nmo_region_root_field(root->engine, &a->row_count, sizeof(size_t));
            if (!n || a->row_count <= *n || a->row_count - *n != 1) continue;
            for (size_t j = 0; j < a->column_count; ++j) {
                if (a->columns[j].type == CKARRAYTYPE_OBJECT &&
                    eng_array_cell(a, *n, j)->value == request->recipe.copies[0]) {
                    request->array = a->id;
                    request->rows = *n;
                    return;
                }
            }
        }
    }
}

static const nmo_engine_checkpoint_t *copy_basis(nmo_engine_t *e, const nmo_engine_checkpoint_t *root,
                                                 const copy_request_t *packet)
{
    struct copy_cache *cache = root->copy_cache;
    const eng_copy_recipe_t *recipe = packet ? &packet->recipe : &e->last_copy;
    if (!cache || !root->ranges || !root->topology_epoch || !recipe->count) return NULL;
    if (cache->index)
        return memcmp(recipe, &cache->request.recipe, sizeof(*recipe)) ||
               (packet && (packet->group != cache->request.group || packet->array != cache->request.array ||
                           packet->rows != cache->request.rows))
            ? NULL : cache->index;
    nmo_memory_region_t *region = e->runtime_region;
    if (nmo_memory_region_prepare(region, root->engine) != NMO_OK) return NULL;
    cache->request = packet ? *packet : (copy_request_t){.recipe = *recipe};
    if (!packet) find_append(e, root, &cache->request);
    uint64_t topology = live_topology(e);
    eng_param_delta_t *delta = e->param_delta;
    e->param_delta = NULL;
    eng_page_view_t *views = eng_page_view_suspend(e);
    nmo_region_image_t *save = NULL;
    nmo_engine_checkpoint_t *index = NULL;
    if (!packet) {
        save = nmo_memory_region_capture_relative(region, root->engine);
        if (!save || nmo_memory_region_prepare(region, save) != NMO_OK) goto done;
        nmo_memory_region_commit(region, root->engine, NULL);
        reset_basis_epoch(e, root->topology_epoch);
    }
    /* Construction must not emit host events. Reinstate observer bindings
     * before indexing the template and before returning to the caller. */
    nmo_engine_trace_fn activity = e->activity_observer, trace = e->trace;
    e->activity_observer = NULL;
    e->trace = NULL;
    bool built = eng_rebuild_copy(e, &cache->request.recipe);
    if (built && cache->request.group) {
        nmo_object_id_t id = cache->request.recipe.copies[0];
        eng_group_t *g = eng_find_group(e, cache->request.group);
        built = g && ((g->count && g->objects[g->count - 1] == id) || eng_group_add(e, g->id, id));
    }
    if (built && cache->request.array) {
        eng_array_t *a = eng_find_array(e, cache->request.array);
        built = a && a->row_count == cache->request.rows &&
                nmo_engine_array_insert_row(e, a->id, -1, NULL) == NMO_OK;
    }
    e->activity_observer = activity;
    e->trace = trace;
    if (built) {
        size_t bytes = 0;
        nmo_allocator_t heap = nmo_allocator_heap_counting(&bytes);
        index = nmo_alloc_zeroed_array(&heap, 1, sizeof(*index), _Alignof(nmo_engine_checkpoint_t));
        if (index) {
            index->handle_bytes = bytes;
            index->allocator = nmo_allocator_heap_counting(&index->handle_bytes);
            index->refs = 1;
            index->topology_epoch = live_topology(e);
            index->engine = nmo_region_derive(region, root->engine);
            if (index->engine) index_transfer_root(e, index);
            if (!index->ranges || !index->origin) {
                nmo_engine_checkpoint_destroy(index);
                index = NULL;
            }
        }
    }
    nmo_memory_region_commit(region, save ? save : root->engine, NULL);
    reset_basis_epoch(e, topology);
    cache->index = index;
done:
    nmo_region_image_destroy(save);
    eng_page_view_install(e, views);
    e->param_delta = delta;
    return index;
}
#endif

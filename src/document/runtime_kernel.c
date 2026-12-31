#include "nmo_runtime_kernel.h"
#include "../object/object_storage_internal.h"

#include "object/nmo_context.h"
#include "document_internal.h"
#include "nmo_document_pipeline.h"
#include "object/nmo_edit_flags.h"
#include "core/nmo_arena.h"
#include "core/nmo_logger.h"
#include "format/nmo_id_remap.h"
#include "format/nmo_manager.h"
#include "format/nmo_manager_registry.h"
#include "format/nmo_object.h"
#include "object/nmo_object_index.h"
#include "object/nmo_object_repository.h"
#include "object/builtin/nmo_grid_schemas.h"
#include "object/builtin/nmo_layer_schemas.h"
#include "nmo_deserializer.h"
#include "nmo_reference_resolver.h"
#include "type/nmo_reflection.h"
#include "type/nmo_type_runtime.h"
#include "type/nmo_type_system.h"
#include "type/nmo_object_guids.h"
#include <string.h>

/* ── Report init ───────────────────────────────────────────────── */

static int runtime_init_report(nmo_runtime_report_t *report)
{
    if (report == NULL) {
        return NMO_OK;
    }
    memset(report, 0, sizeof(*report));
    report->status = NMO_OK;
    return NMO_OK;
}

/* ── Manager event dispatch ────────────────────────────────────── */

static nmo_load_perf_stats_t *runtime_load_perf_stats(const nmo_runtime_request_t *request)
{
    if (request == NULL || request->payload.load.options == NULL ||
        !request->payload.load.options->collect_perf_stats) {
        return NULL;
    }
    return request->payload.load.options->perf_stats;
}

static uint64_t runtime_load_perf_begin(nmo_load_perf_stats_t *stats)
{
    return (stats != NULL) ? nmo_perf_now_ticks() : 0u;
}

static void runtime_load_perf_end(nmo_load_perf_stats_t *stats,
                                  nmo_load_perf_phase_t phase,
                                  uint64_t start_ticks)
{
    if (stats == NULL) {
        return;
    }
    uint64_t end_ticks = nmo_perf_now_ticks();
    nmo_load_perf_stats_record(stats, phase, nmo_perf_elapsed_ms(start_ticks, end_ticks));
}

static int runtime_dispatch_manager_event(
    nmo_document_t *document,
    nmo_runtime_event_kind_t event_kind,
    const nmo_runtime_event_ctx_t *template_ctx,
    uint32_t *out_errors)
{
    if (document == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_context_t *ctx = nmo_document_get_context(document);
    if (ctx == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_manager_registry_t *manager_reg = nmo_context_get_manager_registry(ctx);
    if (manager_reg == NULL) {
        if (out_errors != NULL) {
            *out_errors = 0;
        }
        return NMO_OK;
    }

    uint32_t errors = 0;
    uint32_t manager_count = nmo_manager_registry_get_count(manager_reg);
    for (uint32_t i = 0; i < manager_count; i++) {
        uint32_t manager_id = nmo_manager_registry_get_id_at(manager_reg, i);
        nmo_manager_t *manager = (nmo_manager_t *)nmo_manager_registry_get(manager_reg, manager_id);
        if (manager == NULL) {
            continue;
        }

        nmo_runtime_event_ctx_t event_ctx;
        memset(&event_ctx, 0, sizeof(event_ctx));
        if (template_ctx != NULL) {
            event_ctx = *template_ctx;
        }
        event_ctx.event = event_kind;
        if (event_ctx.manager_id == 0) {
            event_ctx.manager_id = manager_id;
        }
        if (nmo_guid_is_null(event_ctx.manager_guid)) {
            event_ctx.manager_guid = manager->guid;
        }

        int event_result = nmo_manager_invoke_event(manager, document, &event_ctx);
        if (event_result != NMO_OK) {
            errors++;
        }
    }

    if (out_errors != NULL) {
        *out_errors = errors;
    }
    return NMO_OK;
}

/* ── State layer management ────────────────────────────────────── */

typedef struct runtime_created_layer {
    const nmo_type_descriptor_t *type;
    uint32_t offset;
} runtime_created_layer_t;

#define RUNTIME_MAX_HIERARCHY_DEPTH 64

static size_t runtime_build_create_plan(
    const nmo_type_registry_t *types,
    const nmo_type_descriptor_t *type,
    runtime_created_layer_t *layers,
    size_t layer_cap)
{
    if (types == NULL || type == NULL || layers == NULL || layer_cap == 0) {
        return 0;
    }

    const nmo_type_descriptor_t *lineage[RUNTIME_MAX_HIERARCHY_DEPTH];
    uint32_t lineage_offsets[RUNTIME_MAX_HIERARCHY_DEPTH];
    size_t depth = 0;
    const nmo_type_descriptor_t *current = type;
    uint32_t current_offset = 0;

    while (current != NULL && depth < layer_cap && depth < RUNTIME_MAX_HIERARCHY_DEPTH) {
        lineage[depth++] = current;
        lineage_offsets[depth - 1] = current_offset;
        if (nmo_guid_is_null(current->base_type)) {
            break;
        }

        const nmo_type_descriptor_t *base =
            nmo_type_registry_find_by_guid(types, current->base_type);
        if (base == NULL) {
            break;
        }

        const nmo_type_field_t *base_field = nmo_type_get_field_by_name(current, "base");
        if (base_field != NULL && nmo_guid_equals(base_field->type_guid, base->guid)) {
            current_offset += (uint32_t)base_field->offset;
        } else {
            uint32_t offset = nmo_type_get_state_offset(types, type, base);
            if (offset == (uint32_t)-1) {
                break;
            }
            current_offset = offset;
        }

        current = base;
    }

    if (depth == 0) {
        layers[0].type = type;
        layers[0].offset = 0;
        return 1;
    }

    for (size_t i = 0; i < depth; ++i) {
        layers[i].type = lineage[i];
        layers[i].offset = lineage_offsets[i];
    }

    return depth;
}

static int runtime_create_state_layers(
    void *state,
    void *context,
    const nmo_allocator_t *storage,
    const runtime_created_layer_t *plan,
    size_t plan_count,
    runtime_created_layer_t *out_created_layers,
    size_t out_created_cap,
    size_t *out_created_count)
{
    if (state == NULL || plan == NULL || plan_count == 0 ||
        out_created_layers == NULL || out_created_cap == 0 || out_created_count == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    *out_created_count = 0;

    for (size_t i = 0; i < plan_count; ++i) {
        const nmo_type_descriptor_t *layer_type = plan[i].type;
        if (layer_type == NULL || layer_type->vtable == NULL || layer_type->vtable->create == NULL) {
            continue;
        }

        uint8_t *layer_state = (uint8_t *)state + plan[i].offset;
        int result = nmo_object_create_state_layer(layer_state, layer_type, context, storage);
        if (result != NMO_OK) {
            return result;
        }

        if (*out_created_count >= out_created_cap) {
            return NMO_ERR_INTERNAL;
        }

        out_created_layers[*out_created_count] = plan[i];
        (*out_created_count)++;
    }

    return NMO_OK;
}

static void runtime_destroy_state_layers(
    void *state,
    void *context,
    const runtime_created_layer_t *created_layers,
    size_t created_count)
{
    if (state == NULL || created_layers == NULL || created_count == 0) {
        return;
    }

    for (size_t idx = created_count; idx > 0; --idx) {
        size_t i = idx - 1;
        const nmo_type_descriptor_t *layer_type = created_layers[i].type;
        if (layer_type == NULL || layer_type->vtable == NULL || layer_type->vtable->destroy == NULL) {
            continue;
        }

        uint8_t *layer_state = (uint8_t *)state + created_layers[i].offset;
        layer_type->vtable->destroy(layer_state, layer_type, context);
    }
}

nmo_status_t nmo_runtime_create_state(const nmo_type_registry_t *types,
                                      const nmo_type_descriptor_t *type, void *state,
                                      void *context, const nmo_allocator_t *storage)
{
    if (types == NULL || type == NULL || state == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    runtime_created_layer_t create_plan[RUNTIME_MAX_HIERARCHY_DEPTH];
    runtime_created_layer_t created_layers[RUNTIME_MAX_HIERARCHY_DEPTH];
    size_t created_count = 0;
    size_t plan_count = runtime_build_create_plan(types, type, create_plan, RUNTIME_MAX_HIERARCHY_DEPTH);
    int result = runtime_create_state_layers(state, context, storage, create_plan, plan_count,
                                             created_layers, RUNTIME_MAX_HIERARCHY_DEPTH,
                                             &created_count);
    if (result != NMO_OK) {
        runtime_destroy_state_layers(state, context, created_layers, created_count);
    }
    return result;
}

/* ── Create operation ──────────────────────────────────────────── */

/* Each layer of the object's type destroyed, the last first */
void nmo_runtime_destroy_state(const nmo_type_registry_t *types,
                               const nmo_type_descriptor_t *type,
                               void *state,
                               void *context)
{
    if (types == NULL || type == NULL || state == NULL) {
        return;
    }
    runtime_created_layer_t destroy_plan[RUNTIME_MAX_HIERARCHY_DEPTH];
    size_t destroy_count = runtime_build_create_plan(
        types, type, destroy_plan, RUNTIME_MAX_HIERARCHY_DEPTH);
    runtime_destroy_state_layers(state, context, destroy_plan, destroy_count);
}

static void runtime_destroy_state(const nmo_type_registry_t *types, const nmo_object_t *object,
                                  void *context)
{
    const nmo_type_descriptor_t *type =
        types != NULL ? nmo_type_query_find_for_object(types, object) : NULL;
    if (type == NULL) {
        return;
    }
    nmo_runtime_destroy_state(types, type, object->state, context);
}

void nmo_runtime_destroy_object_state(
    nmo_document_t *document,
    nmo_object_t *object)
{
    if (document == NULL || object == NULL || object->state == NULL) {
        return;
    }

    nmo_context_t *ctx = nmo_document_get_context(document);
    const nmo_type_runtime_t *type_rt =
        (ctx != NULL) ? nmo_context_get_type_runtime(ctx) : NULL;
    runtime_destroy_state(type_rt != NULL ? type_rt->types : NULL, object, document);
}

void nmo_object_state_release(const nmo_type_registry_t *types, const nmo_object_t *object)
{
    if (object == NULL || object->state == NULL) {
        return;
    }
    runtime_destroy_state(types, object, NULL);
}

static int runtime_execute_create(
    nmo_document_t *document,
    const nmo_runtime_request_t *request,
    nmo_runtime_report_t *report)
{
    if (document == NULL || request == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_context_t *ctx = nmo_document_get_context(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_arena_t *arena = nmo_document_internal_arena(document);
    if (ctx == NULL || repo == NULL || arena == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    const nmo_allocator_t *alloc = &document->allocator;
    nmo_object_t *object = nmo_object_create(
        alloc,
        NMO_OBJECT_ID_NONE,
        request->payload.create.class_id);
    if (object == NULL) {
        return NMO_ERR_NOMEM;
    }

    if (request->payload.create.name != NULL) {
        int name_result = nmo_object_set_name(object, request->payload.create.name);
        if (name_result != NMO_OK) {
            nmo_object_destroy(object);
            return name_result;
        }
    }
    if (!nmo_guid_is_null(request->payload.create.type_guid)) {
        int guid_result = nmo_object_set_type_guid(
            object, request->payload.create.type_guid);
        if (guid_result != NMO_OK) {
            nmo_object_destroy(object);
            return guid_result;
        }
    }

    const nmo_type_runtime_t *type_rt = nmo_context_get_type_runtime(ctx);
    const nmo_type_descriptor_t *type = runtime_find_type_for_object(type_rt, object);
    if (type != NULL && type->size > 0) {
        uint32_t state_size = type->size;
        if (type->ext != NULL && type->ext->total_state_size > 0) {
            state_size = type->ext->total_state_size;
        }

        int alloc_result = nmo_object_alloc_state(object, state_size);
        if (alloc_result != NMO_OK) {
            nmo_object_destroy(object);
            return alloc_result;
        }

        if (object->state != NULL) {
            int create_result = nmo_runtime_create_state(type_rt->types, type, object->state,
                                                         document, &document->allocator);
            if (create_result != NMO_OK) {
                nmo_object_destroy(object);
                return create_result;
            }
        }
    }

    nmo_object_t *owned = object;
    int add_result = nmo_object_repository_add(repo, &owned);
    if (add_result != NMO_OK) {
        nmo_runtime_destroy_object_state(document, object);
        nmo_object_destroy(object);
        return add_result;
    }

    if (request->payload.create.out_created_id != NULL) {
        *request->payload.create.out_created_id = object->id;
    }

    if (report != NULL) {
        report->created_objects = 1;
        report->affected_objects = 1;
    }
    return NMO_OK;
}

/* ── Clone + Copy operation ────────────────────────────────────── */

static int runtime_clone_object(
    nmo_document_t *document,
    const nmo_object_t *source,
    const nmo_type_descriptor_t *type,
    nmo_object_t **out_clone)
{
    if (document == NULL || source == NULL || out_clone == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_clone = NULL;

    const nmo_allocator_t *alloc = &document->allocator;
    nmo_arena_t *arena = nmo_document_internal_arena(document);
    if (arena == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_object_t *clone = nmo_object_create(alloc, NMO_OBJECT_ID_NONE, source->class_id);
    if (clone == NULL) {
        return NMO_ERR_NOMEM;
    }

    if (source->name != NULL) {
        int name_result = nmo_object_set_name(clone, source->name);
        if (name_result != NMO_OK) {
            nmo_object_destroy(clone);
            return name_result;
        }
    }
    clone->flags = source->flags;
    clone->creation_flags = source->creation_flags;
    clone->save_flags = source->save_flags;
    clone->type_guid = source->type_guid;

    if (source->chunk != NULL) {
        nmo_chunk_t *cloned_chunk = nmo_chunk_clone(source->chunk, arena);
        if (cloned_chunk == NULL) {
            nmo_object_destroy(clone);
            return NMO_ERR_NOMEM;
        }
        clone->chunk = cloned_chunk;
    }

    if (source->state != NULL && source->state_size > 0) {
        if (nmo_object_alloc_state(clone, source->state_size) != NMO_OK) {
            nmo_object_destroy(clone);
            return NMO_ERR_NOMEM;
        }

        if (type != NULL && type->vtable != NULL && type->vtable->copy != NULL) {
            int copy_result = type->vtable->copy(source->state, clone->state, type, arena);
            if (copy_result != NMO_OK) {
                nmo_object_destroy(clone);
                return copy_result;
            }
        } else {
            memcpy(clone->state, source->state, source->state_size);
        }
    }

    *out_clone = clone;
    return NMO_OK;
}

static int runtime_rollback_copies(
    nmo_document_t *document,
    nmo_object_repository_t *repo,
    nmo_object_t **clones,
    size_t clone_count)
{
    int rollback_result = NMO_OK;
    for (size_t i = clone_count; i > 0; --i) {
        nmo_object_t *clone = clones[i - 1];
        if (clone == NULL ||
            nmo_object_repository_find_by_id(repo, clone->id) != clone) {
            continue;
        }

        nmo_object_t *detached = NULL;
        int take_result = nmo_object_repository_take(repo, clone->id, &detached);
        if (take_result == NMO_OK && detached != NULL) {
            nmo_runtime_destroy_object_state(document, detached);
            nmo_object_destroy(detached);
        } else if (rollback_result == NMO_OK) {
            rollback_result = take_result != NMO_OK
                ? take_result
                : NMO_ERR_INVALID_STATE;
        }
    }
    return rollback_result;
}

static int runtime_abort_copy(
    nmo_document_t *document,
    nmo_object_repository_t *repo,
    nmo_object_t **clones,
    size_t clone_count,
    int operation_result)
{
    int rollback_result = runtime_rollback_copies(
        document, repo, clones, clone_count);
    return rollback_result != NMO_OK ? rollback_result : operation_result;
}

static nmo_status_t runtime_fit_layer_cells(
    nmo_document_t *document, nmo_object_repository_t *repo,
    const nmo_type_registry_t *types, nmo_object_t *const *objects, size_t count);

static int runtime_execute_copy(
    nmo_document_t *document,
    const nmo_runtime_request_t *request,
    nmo_runtime_report_t *report)
{
    if (document == NULL || request == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    const nmo_object_id_t *ids = request->payload.copy.ids;
    size_t count = request->payload.copy.count;
    if (ids == NULL || count == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_context_t *ctx = nmo_document_get_context(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    const nmo_type_runtime_t *type_rt = (ctx != NULL) ? nmo_context_get_type_runtime(ctx) : NULL;
    if (repo == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_arena_t *arena = nmo_document_internal_arena(document);
    if (arena == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    if (count > SIZE_MAX / sizeof(nmo_object_t *) ||
        count > SIZE_MAX / sizeof(nmo_type_descriptor_t *)) {
        return NMO_ERR_NOMEM;
    }

    for (size_t i = 0; i < count; ++i) {
        for (size_t j = 0; j < i; ++j) {
            if (ids[i] == ids[j]) {
                return NMO_ERR_INVALID_ARGUMENT;
            }
        }
    }

    nmo_object_t **sources = (nmo_object_t **)nmo_arena_alloc(
        arena,
        sizeof(nmo_object_t *) * count,
        _Alignof(nmo_object_t *));
    nmo_object_t **clones = (nmo_object_t **)nmo_arena_alloc(
        arena,
        sizeof(nmo_object_t *) * count,
        _Alignof(nmo_object_t *));
    const nmo_type_descriptor_t **types = (const nmo_type_descriptor_t **)nmo_arena_alloc(
        arena,
        sizeof(nmo_type_descriptor_t *) * count,
        _Alignof(nmo_type_descriptor_t *));
    if (sources == NULL || clones == NULL || types == NULL) {
        return NMO_ERR_NOMEM;
    }

    nmo_object_id_t *out_ids = request->payload.copy.out_ids;
    size_t *source_of = NULL;
    if (out_ids != NULL) {
        if (count > SIZE_MAX / sizeof(size_t)) return NMO_ERR_NOMEM;
        source_of = (size_t *)nmo_arena_alloc(arena, sizeof(size_t) * count, _Alignof(size_t));
        if (source_of == NULL) return NMO_ERR_NOMEM;
    }

    size_t source_count = 0;
    for (size_t i = 0; i < count; i++) {
        nmo_object_t *src = nmo_object_repository_find_by_id(repo, ids[i]);
        if (source_of != NULL) source_of[i] = src != NULL ? source_count : SIZE_MAX;
        if (src == NULL) {
            if (request->flags & NMO_RUNTIME_REQUEST_STRICT) {
                return NMO_ERR_NOT_FOUND;
            }
            continue;
        }

        sources[source_count] = src;
        types[source_count] = runtime_find_type_for_object(type_rt, src);
        source_count++;
    }

    if (source_count == 0) {
        for (size_t i = 0; out_ids != NULL && i < count; i++) out_ids[i] = 0;
        return NMO_OK;
    }

    size_t copied_count = 0;
    for (size_t i = 0; i < source_count; ++i) {
        nmo_object_t *src = sources[i];
        const nmo_type_descriptor_t *type = types[i];
        nmo_object_t *clone = NULL;
        int clone_result = runtime_clone_object(document, src, type, &clone);
        if (clone_result != NMO_OK) {
            return runtime_abort_copy(
                document, repo, clones, copied_count, clone_result);
        }

        nmo_object_t *owned = clone;
        int add_result = nmo_object_repository_add(repo, &owned);
        if (add_result != NMO_OK) {
            nmo_runtime_destroy_object_state(document, clone);
            nmo_object_destroy(clone);
            return runtime_abort_copy(
                document, repo, clones, copied_count, add_result);
        }

        clones[copied_count] = clone;
        copied_count++;
    }

    nmo_id_remap_t *copy_remap = nmo_id_remap_create(arena);
    if (copy_remap == NULL) {
        return runtime_abort_copy(
            document, repo, clones, copied_count, NMO_ERR_NOMEM);
    }

    for (size_t i = 0; i < copied_count; i++) {
        nmo_status_t add_st = nmo_id_remap_add(copy_remap, sources[i]->id, clones[i]->id);
        if (add_st != NMO_OK) {
            return runtime_abort_copy(
                document, repo, clones, copied_count, add_st);
        }
    }

    for (size_t i = 0; i < copied_count; i++) {
        nmo_object_t *clone = clones[i];
        const nmo_type_descriptor_t *type = types[i];
        if (clone == NULL || clone->state == NULL || type == NULL) {
            continue;
        }

        nmo_status_t hook_result = nmo_runtime_remap_copy_refs(
            type_rt,
            type,
            clone->state,
            copy_remap);
        if (hook_result != NMO_OK) {
            if (report != NULL) {
                report->object_hook_errors++;
            }
            return runtime_abort_copy(
                document, repo, clones, copied_count, hook_result);
        }

        hook_result = runtime_fit_layer_cells(
            document, repo, type_rt->types, &clone, 1u);
        if (hook_result != NMO_OK) {
            return runtime_abort_copy(
                document, repo, clones, copied_count, hook_result);
        }

        if (type->vtable != NULL && type->vtable->prepare_dependencies != NULL) {
            hook_result = type->vtable->prepare_dependencies(
                clone->state, type, repo);
            if (hook_result != NMO_OK) {
                if (report != NULL) {
                    report->object_hook_errors++;
                }
                return runtime_abort_copy(
                    document, repo, clones, copied_count, hook_result);
            }
        }

        if (type->vtable != NULL && type->vtable->remap_dependencies != NULL) {
            hook_result = type->vtable->remap_dependencies(
                clone->state, type, repo);
            if (hook_result != NMO_OK) {
                if (report != NULL) {
                    report->object_hook_errors++;
                }
                return runtime_abort_copy(
                    document, repo, clones, copied_count, hook_result);
            }
        }
    }

    if (report != NULL) {
        report->copied_objects += copied_count;
        report->affected_objects += copied_count;
    }
    for (size_t i = 0; out_ids != NULL && i < count; i++) {
        out_ids[i] = source_of[i] != SIZE_MAX ? clones[source_of[i]]->id : 0;
    }

    return NMO_OK;
}

/* ── Finalize load ─────────────────────────────────────────────── */

/* Match CKLayer's owner-sized cell copies once all states and reference
 * mappings are available, independently of load/copy order. */
static nmo_status_t runtime_fit_layer_cells(nmo_document_t *document,
                                            nmo_object_repository_t *repo,
                                            const nmo_type_registry_t *types,
                                            nmo_object_t *const *objects,
                                            size_t count)
{
    for (size_t i = 0u; i < count; ++i) {
        nmo_object_t *object = objects != NULL ? objects[i]
            : nmo_object_repository_get_by_index(repo, i);
        nmo_layer_state_t *layer = nmo_type_query_object_get_ancestor_state_by_guid(
            types, object, CKPGUID_LAYER);
        if (layer == NULL || !layer->has_layer_data || layer->format != 0 ||
            layer->grid.state != NMO_REF_RESOLVED) continue;
        nmo_object_t *owner = nmo_object_repository_find_by_id(repo, layer->grid.id);
        const nmo_grid_state_t *grid = nmo_type_query_object_get_ancestor_state_by_guid(
            types, owner, CKPGUID_GRID);
        if (grid == NULL) continue;
        if (grid->width < 0 || grid->length < 0 ||
            (grid->length > 0 && grid->width > INT32_MAX / grid->length)) {
            return NMO_ERR_INVALID_FORMAT;
        }
        const size_t cells = (size_t)grid->width * (size_t)grid->length;
        if (cells == 0u) continue; /* Owner dimensions may still be pending. */
        if (cells > SIZE_MAX / sizeof(uint32_t)) return NMO_ERR_INVALID_FORMAT;
        const size_t bytes = cells * sizeof(uint32_t);
        if (layer->square_data_size == bytes && layer->square_data != NULL) continue;
        NMO_VALIDATE_BYTES(layer->square_data, layer->square_data_size, "layer cells");
        if ((layer->square_data_size & 3u) != 0u) return NMO_ERR_INVALID_FORMAT;
        nmo_arena_t *arena = nmo_object_get_storage_arena(object);
        if (arena == NULL) arena = nmo_document_internal_arena(document);
        void *fitted = nmo_arena_alloc(arena, bytes, _Alignof(uint32_t));
        if (fitted == NULL) return NMO_ERR_NOMEM;
        memset(fitted, 0, bytes);
        const size_t kept = layer->square_data_size < bytes ? layer->square_data_size : bytes;
        if (kept != 0u) memcpy(fitted, layer->square_data, kept);
        layer->square_data = fitted;
        layer->square_data_size = bytes;
        layer->has_square_data = 1u;
    }
    return NMO_OK;
}

/* Resolves the registered references and puts their counts, with up to 8 of
 * those that do not resolve, in stats->references. */
static nmo_status_t runtime_fill_reference_stats(
    nmo_reference_resolver_t *resolver,
    nmo_runtime_load_stats_t *stats)
{
    nmo_status_t resolve_result = nmo_reference_resolver_resolve_all(resolver);
    if (resolve_result != NMO_OK) {
        return resolve_result;
    }

    nmo_reference_stats_t resolver_stats;
    if (nmo_reference_resolver_get_stats(resolver, &resolver_stats) == NMO_OK) {
        stats->references.total = resolver_stats.total_count;
        stats->references.resolved = resolver_stats.resolved_count;
        stats->references.unresolved = resolver_stats.unresolved_count;
        stats->references.ambiguous = resolver_stats.ambiguous_count;
    }

    stats->references.unresolved_preview_count = 0;
    if (stats->references.unresolved > 0) {
        nmo_object_ref_t **unresolved_refs = NULL;
        size_t unresolved_count = 0;
        if (nmo_reference_resolver_get_unresolved(resolver, &unresolved_refs,
                                                   &unresolved_count) == NMO_OK) {
            size_t preview_count = unresolved_count < 8 ? unresolved_count : 8;
            stats->references.unresolved_preview_count = (uint32_t)preview_count;
            for (size_t i = 0; i < preview_count; i++) {
                stats->references.unresolved_preview[i].id = unresolved_refs[i]->id;
                stats->references.unresolved_preview[i].class_id =
                    unresolved_refs[i]->class_id;
            }
        }
    }
    return NMO_OK;
}

nmo_status_t nmo_document_internal_count_references(
    const nmo_document_t *document,
    nmo_runtime_load_stats_t *stats)
{
    if (document == NULL || stats == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    /* Counting only reads the document: the resolver is a temporary one. */
    nmo_document_t *readable = (nmo_document_t *)document;
    nmo_context_t *ctx = nmo_document_get_context(readable);
    nmo_object_repository_t *repo = nmo_document_internal_repository(readable);
    const nmo_type_runtime_t *type_rt = ctx != NULL ? nmo_context_get_type_runtime(ctx) : NULL;
    nmo_arena_t *session_arena = nmo_document_internal_arena(readable);
    if (repo == NULL || type_rt == NULL || type_rt->types == NULL || session_arena == NULL) {
        return NMO_OK;
    }

    nmo_allocator_t allocator;
    if (nmo_arena_get_allocator(session_arena, &allocator) != NMO_OK) {
        return NMO_ERR_INVALID_STATE;
    }
    nmo_arena_t *arena = nmo_arena_create(&allocator, 4096);
    if (arena == NULL) {
        return NMO_ERR_NOMEM;
    }
    nmo_reference_resolver_t *resolver = nmo_reference_resolver_create(repo, arena);
    if (resolver == NULL) {
        nmo_arena_destroy(arena);
        return NMO_ERR_NOMEM;
    }
    nmo_status_t status = nmo_object_system_capture_references(
        repo, type_rt, resolver, nmo_context_get_logger(ctx));
    if (status == NMO_OK) {
        status = runtime_fill_reference_stats(resolver, stats);
    }
    nmo_reference_resolver_destroy(resolver);
    nmo_arena_destroy(arena);
    return status;
}

nmo_status_t nmo_runtime_kernel_finalize_load(
    nmo_document_t *document,
    const nmo_runtime_request_t *request,
    nmo_runtime_report_t *out_report)
{
    if (document == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    runtime_init_report(out_report);

    /* Extract strict flag from load options if available */
    int strict_mode = 0;
    if (request != NULL &&
        request->payload.load.options != NULL &&
        (request->payload.load.options->flags & NMO_LOAD_STRICT)) {
        strict_mode = 1;
    }

    nmo_context_t *ctx = nmo_document_get_context(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_logger_t *logger = (ctx != NULL) ? nmo_context_get_logger(ctx) : NULL;
    const nmo_type_runtime_t *type_rt = (ctx != NULL) ? nmo_context_get_type_runtime(ctx) : NULL;

    nmo_runtime_load_stats_t finish_stats;
    memset(&finish_stats, 0, sizeof(finish_stats));
    nmo_load_perf_stats_t *perf_stats = runtime_load_perf_stats(request);

    /* A strict load registered its references in the document's resolver. */
    int references_counted = 0;
    nmo_reference_resolver_t *resolver = nmo_document_internal_reference_resolver(document);
    if (resolver != NULL) {
        uint64_t reference_start = runtime_load_perf_begin(perf_stats);
        nmo_status_t resolve_result = runtime_fill_reference_stats(resolver, &finish_stats);
        runtime_load_perf_end(perf_stats, NMO_LOAD_PERF_REFERENCE_RESOLVE, reference_start);
        if (resolve_result != NMO_OK) {
            return resolve_result;
        }
        references_counted = 1;

        /* The references were registered to count what resolves; nothing
         * points into them, so they go with the load instead of the document. */
        nmo_document_internal_reset_reference_resolver(document);
    }

    /* Strict mode: fail if any references are unresolved */
    if (strict_mode && finish_stats.references.unresolved > 0) {
        nmo_document_internal_set_runtime_load_stats(document, &finish_stats);
        if (logger != NULL) {
            nmo_log(logger, NMO_LOG_ERROR,
                    "Strict mode: %u unresolved references",
                    finish_stats.references.unresolved);
        }
        return NMO_ERR_VALIDATION_FAILED;
    }

    if (repo != NULL && type_rt != NULL && type_rt->types != NULL) {
        size_t object_count = nmo_object_repository_get_count(repo);
        finish_stats.total_objects = object_count;

        for (size_t i = 0; i < object_count; i++) {
            nmo_object_t *obj = nmo_object_repository_get_by_index(repo, i);
            if (obj == NULL || obj->state == NULL) {
                continue;
            }

            const nmo_type_descriptor_t *type = runtime_find_type_for_object(type_rt, obj);
            if (type == NULL) {
                continue;
            }

            nmo_status_t hook_result = NMO_OK;
            if (type->vtable != NULL && type->vtable->prepare_dependencies != NULL) {
                hook_result = type->vtable->prepare_dependencies(obj->state, type, repo);
                if (hook_result != NMO_OK) {
                    finish_stats.object_postload.errors++;
                    if (out_report != NULL) {
                        out_report->object_hook_errors++;
                    }
                    if (logger != NULL) {
                        nmo_log(logger, NMO_LOG_WARN,
                                "Runtime prepare hook failed for object %u: %d",
                                obj->id,
                                hook_result);
                    }
                    if (hook_result == NMO_ERR_NOMEM ||
                        hook_result == NMO_ERR_INTERNAL) {
                        return hook_result;
                    }
                    continue;
                }
            }

            if (type->vtable != NULL && type->vtable->remap_dependencies != NULL) {
                finish_stats.object_postload.invoked++;
                hook_result = type->vtable->remap_dependencies(obj->state, type, repo);
            }

            if (hook_result != NMO_OK) {
                finish_stats.object_postload.errors++;
                if (out_report != NULL) {
                    out_report->object_hook_errors++;
                }
                if (logger != NULL) {
                    nmo_log(logger, NMO_LOG_WARN,
                            "Runtime remap/post hook failed for object %u: %d",
                            obj->id,
                            hook_result);
                }
                if (hook_result == NMO_ERR_NOMEM ||
                    hook_result == NMO_ERR_INTERNAL) {
                    return hook_result;
                }
            }
        }
    }

    if (repo != NULL && type_rt != NULL && type_rt->types != NULL) {
        NMO_RETURN_IF_ERROR(runtime_fit_layer_cells(
            document, repo, type_rt->types, NULL, nmo_object_repository_get_count(repo)));
    }

    /* Post-load callback (e.g., build behavior index) */
    {
        const nmo_runtime_ops_t *ops = nmo_document_internal_runtime_ops(document);
        if (ops && ops->post_load) {
            uint64_t behavior_start = runtime_load_perf_begin(perf_stats);
            ops->post_load(document);
            runtime_load_perf_end(perf_stats, NMO_LOAD_PERF_BEHAVIOR_POST_LOAD, behavior_start);
        }
    }

    uint32_t manager_errors = 0;
    uint64_t manager_start = runtime_load_perf_begin(perf_stats);
    (void)runtime_dispatch_manager_event(
        document,
        NMO_RUNTIME_EVENT_POST_LOAD,
        NULL,
        &manager_errors);
    runtime_load_perf_end(perf_stats, NMO_LOAD_PERF_MANAGER_POST_LOAD, manager_start);
    finish_stats.manager_errors = manager_errors;

    if (out_report != NULL) {
        out_report->manager_event_errors += manager_errors;
    }

    uint64_t index_start = runtime_load_perf_begin(perf_stats);
    nmo_status_t index_result = nmo_document_internal_rebuild_indexes(document, NMO_INDEX_BUILD_ALL);
    runtime_load_perf_end(perf_stats, NMO_LOAD_PERF_INDEX_REBUILD, index_start);
    if (index_result != NMO_OK && logger != NULL) {
        nmo_log(logger, NMO_LOG_WARN,
                "Runtime index rebuild failed: %d", index_result);
    }
    if (index_result != NMO_OK) {
        return index_result;
    }

    finish_stats.flags = 0;
    nmo_document_internal_set_load_stats(document, &finish_stats, references_counted);

    if (out_report != NULL) {
        out_report->status = NMO_OK;
    }
    return NMO_OK;
}

/* ── Kernel dispatcher ─────────────────────────────────────────── */

nmo_status_t nmo_runtime_kernel_execute(
    nmo_document_t *document,
    const nmo_runtime_request_t *request,
    nmo_runtime_report_t *out_report)
{
    if (document == NULL || request == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    runtime_init_report(out_report);

    nmo_status_t result = NMO_OK;
    switch (request->kind) {
        case NMO_RUNTIME_OP_LOAD: {
            const nmo_runtime_ops_t *ops = nmo_document_internal_runtime_ops(document);
            if (ops && ops->load_file)
                result = ops->load_file(document,
                    request->payload.load.path,
                    request->payload.load.options);
            else
                result = NMO_ERR_NOT_IMPLEMENTED;
            break;
        }
        case NMO_RUNTIME_OP_SAVE: {
            /* Edits apply some writes immediately and defer others until commit. */
            if (!nmo_document_begin_write(document)) {
                result = NMO_ERR_INVALID_STATE;
                break;
            }
            const nmo_runtime_ops_t *ops = nmo_document_internal_runtime_ops(document);
            if (ops && ops->save_file)
                result = ops->save_file(document,
                    request->payload.save.path,
                    request->payload.save.options);
            else
                result = NMO_ERR_NOT_IMPLEMENTED;
            nmo_document_end_write(document);
            break;
        }
        case NMO_RUNTIME_OP_CREATE:
            result = runtime_execute_create(document, request, out_report);
            if (result == NMO_OK &&
                (request->flags & NMO_RUNTIME_REQUEST_DEFER_CACHE_INVALIDATION) == 0u) {
                (void)nmo_document_internal_apply_edit_flags(
                    document,
                    NMO_DOCUMENT_EDIT_BEHAVIOR_GRAPH | NMO_DOCUMENT_EDIT_REFERENCES);
            }
            break;
        case NMO_RUNTIME_OP_COPY:
            (void)runtime_dispatch_manager_event(
                document, NMO_RUNTIME_EVENT_PRE_COPY, NULL,
                out_report != NULL ? &out_report->manager_event_errors : NULL);
            result = runtime_execute_copy(document, request, out_report);
            if (result == NMO_OK &&
                (request->flags & NMO_RUNTIME_REQUEST_DEFER_CACHE_INVALIDATION) == 0u) {
                (void)nmo_document_internal_apply_edit_flags(
                    document,
                    NMO_DOCUMENT_EDIT_BEHAVIOR_GRAPH | NMO_DOCUMENT_EDIT_REFERENCES);
            }
            (void)runtime_dispatch_manager_event(
                document, NMO_RUNTIME_EVENT_POST_COPY, NULL,
                out_report != NULL ? &out_report->manager_event_errors : NULL);
            break;
        case NMO_RUNTIME_OP_DELETE:
            (void)runtime_dispatch_manager_event(
                document, NMO_RUNTIME_EVENT_PRE_DELETE, NULL,
                out_report != NULL ? &out_report->manager_event_errors : NULL);
            result = nmo_runtime_execute_delete(document, request, out_report);
            if (result == NMO_OK &&
                (request->flags & NMO_RUNTIME_REQUEST_DEFER_CACHE_INVALIDATION) == 0u) {
                (void)nmo_document_internal_apply_edit_flags(
                    document,
                    NMO_DOCUMENT_EDIT_BEHAVIOR_GRAPH | NMO_DOCUMENT_EDIT_REFERENCES);
            }
            (void)runtime_dispatch_manager_event(
                document, NMO_RUNTIME_EVENT_POST_DELETE, NULL,
                out_report != NULL ? &out_report->manager_event_errors : NULL);
            break;
        default:
            result = NMO_ERR_INVALID_ARGUMENT;
            break;
    }

    if (out_report != NULL) {
        out_report->status = result;
    }
    return result;
}


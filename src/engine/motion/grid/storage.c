/**
 * @file storage.c
 * @brief The grid manager (GridManager of Grids.dll) and the grids and layers
 *        it reads (CKGrid, CKLayer).
 *
 * The layer types are numbered by name: 1 is "- default -", and a layer
 * that names a type the manager does not have registers it at the end
 * (CKLayer::Load), in the order the layers were loaded. The grids are the
 * CKGrid objects, each of which has the Grid attribute from its creation;
 * those of the scene are the ones the level scene has. Their layers' values
 * are kept here once read, since blocks change them.
 *
 * Not modelled: the type's random color RegisterType draws (it would take
 * numbers from rand()), and the remapping GridManager::LoadData makes of the
 * layer type parameters of a second file whose layers number the types
 * otherwise.
 */

#include "../../engine_internal.h"
#include "grid.h"
#include "core/nmo_allocator_util.h"
#include "core/nmo_arena.h"
#include "core/nmo_utils.h"
#include "object/builtin/nmo_grid_schemas.h"
#include "object/builtin/nmo_layer_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_statesave_ids.h"
#include "type/nmo_type_guids.h"

#include <stdlib.h>
#include <string.h>

typedef struct eng_grids {
    nmo_array_t /* char * */ type_names; /* the layer types by number: 0 none, 1 "- default -" */
    nmo_array_t /* nmo_guid_t */ type_params; /* each type's associated parameter (GetAssociatedParam) */
    nmo_component_id_t grid_cid;
    nmo_component_id_t layer_cid;
    nmo_array_t /* nmo_object_id_t */ grid_ids; /* in the order they were loaded */
    nmo_object_id_t synced;     /* the next engine ID when the objects were last read */
} eng_grids_t;

static inline eng_grids_t *grids_state(const nmo_engine_t *engine)
{
    return (eng_grids_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_GRIDS);
}

static void grid_column_remove(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)user;
    (void)world;
    (void)id;
    eng_grid_t *grid = (eng_grid_t *)data;
    nmo_array_dispose(&grid->layers);
    grid->id = 0;
}

static void layer_column_remove(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)world;
    (void)id;
    nmo_engine_t *engine = (nmo_engine_t *)user;
    eng_layer_t *layer = (eng_layer_t *)data;
    nmo_free(engine->world_allocator, layer->squares);
    layer->squares = NULL;
    layer->count = 0;
    layer->id = 0;
}

static void grids_manager_init(nmo_engine_t *engine, void *manager_state)
{
    eng_grids_t *grids = (eng_grids_t *)manager_state;
    const nmo_class_id_t grid_cls = NMO_CID_GRID;
    const nmo_component_desc_t grid_desc = {
        .kind = NMO_COMPONENT_COLUMN,
        .size = sizeof(eng_grid_t),
        .align = _Alignof(eng_grid_t),
        .classes = &grid_cls,
        .class_count = 1u,
        .hooks = {.user = engine, .remove = grid_column_remove},
    };
    (void)nmo_world_register_component(engine->world, &grid_desc, &grids->grid_cid);

    const nmo_class_id_t layer_cls = NMO_CID_LAYER;
    const nmo_component_desc_t layer_desc = {
        .kind = NMO_COMPONENT_COLUMN,
        .size = sizeof(eng_layer_t),
        .align = _Alignof(eng_layer_t),
        .classes = &layer_cls,
        .class_count = 1u,
        .hooks = {.user = engine, .remove = layer_column_remove},
    };
    (void)nmo_world_register_component(engine->world, &layer_desc, &grids->layer_cid);
}

static bool append_grid_type(nmo_engine_t *engine, const char *name, nmo_guid_t type)
{
    eng_grids_t *grids = grids_state(engine);
    if (grids == NULL) return false;
    size_t count = grids->type_names.count;
    if (!NMO_ARRAY_RESERVE(char *, &grids->type_names, count + 1u, engine->world_allocator) ||
        !NMO_ARRAY_RESERVE(nmo_guid_t, &grids->type_params, count + 1u, engine->world_allocator)) return false;
    char *copy = eng_storage_strdup(engine->world_allocator, name);
    if (copy == NULL) return false;
    NMO_ARRAY_DATA(char *, &grids->type_names)[grids->type_names.count++] = copy;
    NMO_ARRAY_DATA(nmo_guid_t, &grids->type_params)[grids->type_params.count++] = type;
    return true;
}

bool eng_grids_init(nmo_engine_t *engine)
{
    /* InitData, then OnCKInit's SetTypeName(1, DEFAULT_LAYER_NAME). */
    return append_grid_type(engine, "invalid layer type", (nmo_guid_t){0}) &&
           append_grid_type(engine, ENG_DEFAULT_LAYER_NAME, CKPGUID_INT);
}

static void free_grids(nmo_engine_t *engine, void *manager_state)
{
    eng_grids_t *grids = (eng_grids_t *)manager_state;
    if (grids == NULL) return;
    for (size_t i = 0; i < grids->type_names.count; i++) {
        eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(char *, &grids->type_names)[i]);
    }
    nmo_array_dispose(&grids->type_names);
    nmo_array_dispose(&grids->type_params);
    nmo_array_dispose(&grids->grid_ids);
}

static void grids_sync(nmo_engine_t *engine);

static int32_t type_from_name(nmo_engine_t *engine, const char *name)
{
    const eng_grids_t *grids = grids_state(engine);
    if (grids == NULL || name == NULL) {
        return 0;
    }
    int32_t type = (int32_t)grids->type_names.count;
    while (type > 0) {
        const char *known = NMO_ARRAY_DATA(char *, &grids->type_names)[--type];
        if (known != NULL && strcmp(known, name) == 0) {
            break;
        }
    }
    return type;
}

int32_t eng_grid_type_from_name(nmo_engine_t *engine, const char *name)
{
    grids_sync(engine);
    return type_from_name(engine, name);
}

int32_t eng_grid_register_type(nmo_engine_t *engine, const char *name)
{
    eng_grids_t *grids = grids_state(engine);
    if (grids == NULL || name == NULL) {
        return 0;
    }
    int32_t type = type_from_name(engine, name);
    if (type != 0) {
        return type;
    }
    if (!append_grid_type(engine, name, CKPGUID_INT)) return 0;
    return (int32_t)grids->type_names.count - 1;
}

int32_t eng_grid_type_count(nmo_engine_t *engine)
{
    const eng_grids_t *grids = grids_state(engine);
    if (grids == NULL) return 0;
    grids_sync(engine);
    return (int32_t)grids->type_names.count;
}

const char *eng_grid_type_name(nmo_engine_t *engine, int32_t type)
{
    const eng_grids_t *grids = grids_state(engine);
    if (grids == NULL) return NULL;
    grids_sync(engine);
    return type >= 0 && (size_t)type < grids->type_names.count ? NMO_ARRAY_DATA(char *, &grids->type_names)[type] : NULL;
}

nmo_guid_t eng_grid_type_param(nmo_engine_t *engine, int32_t type)
{
    const eng_grids_t *grids = grids_state(engine);
    if (grids == NULL) return NMO_GUID(0u, 0u);
    grids_sync(engine);
    return type >= 0 && (size_t)type < grids->type_params.count ? NMO_ARRAY_DATA(nmo_guid_t, &grids->type_params)[type]
                                                                : NMO_GUID(0u, 0u);
}

static eng_layer_t *layer_of(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_grids_t *grids = grids_state(engine);
    if (grids == NULL || grids->layer_cid == 0 || id == 0) return NULL;
    eng_layer_t *layer = nmo_world_get_mut(engine->world, id, grids->layer_cid);
    return layer != NULL && layer->id == id ? layer : NULL;
}

static eng_grid_t *grid_of(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_grids_t *grids = grids_state(engine);
    if (grids == NULL || grids->grid_cid == 0 || id == 0) return NULL;
    eng_grid_t *grid = nmo_world_get_mut(engine->world, id, grids->grid_cid);
    return grid != NULL && grid->id == id ? grid : NULL;
}

/* CKLayer::Load: its type from its name, its grid and the squares it saved */
static void add_layer(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_grids_t *grids = grids_state(engine);
    if (grids == NULL || grids->layer_cid == 0) return;
    nmo_world_row_t object_row;
    nmo_world_resolve(engine->world, id, &object_row);
    const nmo_layer_state_t *state =
        nmo_world_row_get(&object_row, NMO_CID_LAYER);
    eng_layer_t *layer = nmo_world_get_mut(engine->world, id, grids->layer_cid);
    if (state == NULL || layer == NULL) {
        return;
    }
    memset(layer, 0, sizeof(*layer));
    layer->id = id;
    const char *name = nmo_engine_object_name(engine, id);
    layer->type = type_from_name(engine, name);
    if (layer->type == 0) {
        layer->type = eng_grid_register_type(engine, name);
    }
    /* the file's associated parameter: its own from version 3, INT before, none before 2 */
    if (layer->type > 0 && (size_t)layer->type < grids->type_params.count && state->has_version &&
        state->version >= 2) {
        NMO_ARRAY_DATA(nmo_guid_t, &grids->type_params)[layer->type] = state->version >= 3 ? state->param_guid : CKPGUID_INT;
    }
    layer->grid = nmo_world_ref(engine->world, id, &state->grid);
    int32_t count = state->square_data != NULL ? (int32_t)(state->square_data_size / 4u) : 0;
    if (count > 0) {
        layer->squares = nmo_alloc(engine->world_allocator,
                                   (size_t)count * sizeof(*layer->squares), _Alignof(int32_t));
        if (layer->squares != NULL) {
            memcpy(layer->squares, state->square_data, (size_t)count * sizeof(int32_t));
            layer->count = count;
        }
    }
}

static void add_grid(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_grids_t *grids = grids_state(engine);
    if (grids == NULL || grids->grid_cid == 0) return;
    nmo_world_row_t object_row;
    nmo_world_resolve(engine->world, id, &object_row);
    const nmo_grid_state_t *state =
        nmo_world_row_get(&object_row, NMO_CID_GRID);
    eng_grid_t *grid = nmo_world_get_mut(engine->world, id, grids->grid_cid);
    if (state == NULL || grid == NULL) {
        return;
    }
    nmo_object_id_t *id_slot = NULL;
    if (!NMO_ARRAY_PUSH(&grids->grid_ids, engine->world_allocator, id_slot)) {
        return;
    }
    *id_slot = id;
    memset(grid, 0, sizeof(*grid));
    grid->id = id;
    grid->width = state->width;
    grid->length = state->length;
    grid->priority = state->priority;
    for (size_t i = 0; i < state->layers.count; i++) {
        const nmo_grid_layer_t *entry = (const nmo_grid_layer_t *)nmo_array_get(&state->layers, i);
        nmo_object_id_t layer = entry != NULL ? nmo_world_ref(engine->world, id, &entry->ref) : 0;
        nmo_object_id_t *slot = NULL;
        if (layer != 0 && NMO_ARRAY_PUSH(&grid->layers, engine->world_allocator, slot)) {
            *slot = layer;
        }
    }
}

/* FitSquareArrayForLoad: a layer of a grid with a size has a square for each, the saved ones
   first and the rest 0 */
static void fit_layer(nmo_allocator_t *allocator, eng_layer_t *layer, const eng_grid_t *grid)
{
    int64_t count = (int64_t)grid->width * grid->length;
    if (grid->width <= 0 || grid->length <= 0 || count > INT32_MAX || count == layer->count) {
        return;
    }
    int32_t *squares = nmo_alloc_zeroed_array(allocator, (size_t)count, sizeof(*squares), _Alignof(int32_t));
    if (squares == NULL) {
        return;
    }
    int32_t kept = layer->count < (int32_t)count ? layer->count : (int32_t)count;
    if (kept > 0) {
        memcpy(squares, layer->squares, (size_t)kept * sizeof(int32_t));
    }
    nmo_free(allocator, layer->squares);
    layer->squares = squares;
    layer->count = (int32_t)count;
}

/* The layers, then the grids, loaded since the last time */
static void grids_sync(nmo_engine_t *engine)
{
    eng_grids_t *grids = grids_state(engine);
    if (grids == NULL) return;
    nmo_object_id_t next = eng_next_engine_id(engine);
    if (next == grids->synced) {
        return;
    }
    grids->synced = next;
    nmo_object_id_t *ids = NULL;
    nmo_world_query_desc_t of_class = {.class_id = NMO_CID_LAYER};
    size_t count = nmo_world_collect(engine->world, &of_class, &ids);
    for (size_t i = 0; i < count; i++) {
        if (layer_of(engine, ids[i]) == NULL) {
            add_layer(engine, ids[i]);
        }
    }
    nmo_free(engine->host_allocator, ids);
    ids = NULL;
    of_class.class_id = NMO_CID_GRID;
    count = nmo_world_collect(engine->world, &of_class, &ids);
    for (size_t i = 0; i < count; i++) {
        if (grid_of(engine, ids[i]) == NULL) {
            add_grid(engine, ids[i]);
        }
    }
    nmo_free(engine->host_allocator, ids);
    if (grids->layer_cid != 0) {
        nmo_world_iter_t it;
        nmo_world_query_begin(engine->world,
                              &(nmo_world_query_desc_t){.class_id = NMO_CID_LAYER, .derived = false},
                              &it);
        while (nmo_world_query_next(&it)) {
            for (uint32_t i = 0; i < it.count; i++) {
                eng_layer_t *layer = nmo_world_get_mut(engine->world, it.ids[i], grids->layer_cid);
                const eng_grid_t *grid = layer != NULL && layer->id != 0 && layer->grid != 0
                    ? grid_of(engine, layer->grid) : NULL;
                if (grid != NULL) {
                    fit_layer(engine->world_allocator, layer, grid);
                }
            }
        }
    }
    size_t kept = 0u;
    for (size_t i = 0; i < grids->grid_ids.count; i++) {
        if (grid_of(engine, NMO_ARRAY_DATA(nmo_object_id_t, &grids->grid_ids)[i]) != NULL) {
            NMO_ARRAY_DATA(nmo_object_id_t, &grids->grid_ids)[kept++] = NMO_ARRAY_DATA(nmo_object_id_t, &grids->grid_ids)[i];
        }
    }
    grids->grid_ids.count = kept;
}

size_t eng_grid_count(nmo_engine_t *engine)
{
    eng_grids_t *grids = grids_state(engine);
    if (grids == NULL) return 0u;
    grids_sync(engine);
    return grids->grid_ids.count;
}

eng_grid_t *eng_grid_at(nmo_engine_t *engine, size_t index)
{
    eng_grids_t *grids = grids_state(engine);
    if (grids == NULL) return NULL;
    grids_sync(engine);
    return index < grids->grid_ids.count ? grid_of(engine, NMO_ARRAY_DATA(nmo_object_id_t, &grids->grid_ids)[index]) : NULL;
}

eng_grid_t *eng_grid(nmo_engine_t *engine, nmo_object_id_t id)
{
    grids_sync(engine);
    return id != 0 ? grid_of(engine, id) : NULL;
}

struct eng_grid_snapshot {
    nmo_arena_t *arena;
    int32_t width, length, priority;
    size_t count;
    eng_layer_t *layers;
};

eng_grid_snapshot_t *eng_grid_capture(nmo_engine_t *engine, nmo_object_id_t id)
{
    const eng_grid_t *grid = eng_grid(engine, id);
    if (grid == NULL) return NULL;
    nmo_arena_t *arena = nmo_arena_create(engine->world_allocator, 1024u);
    if (arena == NULL) return NULL;
    eng_grid_snapshot_t *snapshot = nmo_arena_alloc(arena, sizeof(*snapshot), _Alignof(eng_grid_snapshot_t));
    if (snapshot == NULL) goto fail;
    *snapshot = (eng_grid_snapshot_t){
        .arena = arena, .width = grid->width, .length = grid->length, .priority = grid->priority,
    };
    if (grid->layers.count == 0) return snapshot;
    if (grid->layers.count > SIZE_MAX / sizeof(*snapshot->layers)) goto fail;
    snapshot->layers = nmo_arena_alloc(arena, grid->layers.count * sizeof(*snapshot->layers),
                                       _Alignof(eng_layer_t));
    if (snapshot->layers == NULL) goto fail;
    for (size_t i = 0; i < grid->layers.count; i++) {
        const eng_layer_t *layer = layer_of(engine, NMO_ARRAY_DATA(nmo_object_id_t, &grid->layers)[i]);
        if (layer == NULL || !nmo_world_has(engine->world, layer->id)) continue;
        eng_layer_t *saved = &snapshot->layers[snapshot->count++];
        *saved = *layer;
        if (layer->count > 0) {
            size_t bytes = (size_t)layer->count * sizeof(*layer->squares);
            saved->squares = nmo_arena_alloc(arena, bytes, _Alignof(int32_t));
            if (saved->squares == NULL) goto fail;
            memcpy(saved->squares, layer->squares, bytes);
        }
    }
    return snapshot;
fail:
    nmo_arena_destroy(arena);
    return NULL;
}

void eng_grid_release_snapshot(eng_grid_snapshot_t *snapshot)
{
    if (snapshot != NULL) nmo_arena_destroy(snapshot->arena);
}

static void install_layer_squares(nmo_allocator_t *allocator, eng_layer_t *dest,
                                  const eng_layer_t *source, int32_t *replacement)
{
    if (dest->count != source->count) {
        nmo_free(allocator, dest->squares);
        dest->squares = replacement;
        dest->count = source->count;
    } else {
        nmo_free(allocator, replacement);
    }
    if (source->count > 0) {
        memcpy(dest->squares, source->squares, (size_t)source->count * sizeof(*dest->squares));
    }
    dest->type = source->type;
}

static eng_layer_t *layer_to_restore(nmo_engine_t *engine, nmo_object_id_t grid, nmo_object_id_t id)
{
    eng_layer_t *layer = layer_of(engine, id);
    return layer != NULL && layer->grid == grid && nmo_world_has(engine->world, id) ? layer : NULL;
}

void eng_grid_restore(nmo_engine_t *engine, nmo_object_id_t id, const eng_grid_snapshot_t *snapshot)
{
    eng_grid_t *grid = eng_grid(engine, id);
    if (grid == NULL || snapshot == NULL) return;
    nmo_allocator_t *allocator = engine->world_allocator;
    int32_t **replacements = NULL;
    /* Allocate all resized layers before changing any live values. */
    for (size_t i = 0; i < snapshot->count; i++) {
        const eng_layer_t *saved = &snapshot->layers[i];
        eng_layer_t *layer = layer_to_restore(engine, id, saved->id);
        if (layer == NULL || layer->count == saved->count || saved->count == 0) continue;
        if (replacements == NULL) {
            replacements = nmo_alloc_zeroed_array(engine->host_allocator, snapshot->count, sizeof(*replacements),
                                                   _Alignof(int32_t *));
            if (replacements == NULL) return;
        }
        replacements[i] = nmo_alloc(allocator, (size_t)saved->count * sizeof(int32_t), _Alignof(int32_t));
        if (replacements[i] == NULL) {
            for (size_t j = 0; j < i; j++) nmo_free(allocator, replacements[j]);
            nmo_free(engine->host_allocator, replacements);
            return;
        }
    }
    for (size_t i = 0; i < snapshot->count; i++) {
        const eng_layer_t *saved = &snapshot->layers[i];
        eng_layer_t *layer = layer_to_restore(engine, id, saved->id);
        if (layer != NULL) {
            int32_t *replacement = replacements != NULL ? replacements[i] : NULL;
            install_layer_squares(allocator, layer, saved, replacement);
        }
    }
    nmo_free(engine->host_allocator, replacements);
    grid->width = snapshot->width;
    grid->length = snapshot->length;
    grid->priority = snapshot->priority;
}

bool eng_grid_copy_values(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy)
{
    grids_sync(engine);
    const eng_grid_t *source_grid = grid_of(engine, original);
    if (source_grid != NULL) {
        eng_grid_t *copy_grid = grid_of(engine, copy);
        if (copy_grid == NULL) return false;
        copy_grid->width = source_grid->width;
        copy_grid->length = source_grid->length;
        copy_grid->priority = source_grid->priority;
    }
    const eng_layer_t *source_layer = layer_of(engine, original);
    if (source_layer == NULL) return true;
    eng_layer_t *copy_layer = layer_of(engine, copy);
    if (copy_layer == NULL) return false;
    nmo_allocator_t *allocator = engine->world_allocator;
    int32_t *replacement = NULL;
    if (copy_layer->count != source_layer->count && source_layer->count > 0) {
        replacement = nmo_alloc(allocator, (size_t)source_layer->count * sizeof(int32_t), _Alignof(int32_t));
        if (replacement == NULL) return false;
    }
    install_layer_squares(allocator, copy_layer, source_layer, replacement);
    return true;
}

bool eng_grid_active(nmo_engine_t *engine, const eng_grid_t *grid)
{
    return grid != NULL && nmo_world_has(engine->world, grid->id) && eng_in_scene(engine, grid->id) &&
           nmo_engine_object_is_active(engine, grid->id);
}

eng_vector_t eng_grid_local(nmo_engine_t *engine, const eng_grid_t *grid, const eng_vector_t *position,
                            int32_t ref)
{
    eng_vector_t local = *position;
    int32_t index = eng_entity_index(engine, grid->id);
    if (index >= 0) {
        eng_entity_inverse_transform(engine, index, &local, position, ref);
    }
    return local;
}

bool eng_grid_contains(nmo_engine_t *engine, const eng_grid_t *grid, const eng_vector_t *position,
                       int32_t ref)
{
    if (!eng_grid_active(engine, grid)) {
        return false;
    }
    eng_vector_t local = eng_grid_local(engine, grid, position, ref);
    return local.x >= 0.0f && local.x < (float)grid->width && local.z >= 0.0f &&
           local.z < (float)grid->length && local.y >= 0.0f && local.y < 1.0f;
}

eng_grid_t *eng_grid_preferred(nmo_engine_t *engine, const eng_vector_t *position, int32_t ref)
{
    eng_grids_t *grids = grids_state(engine);
    if (grids == NULL) return NULL;
    grids_sync(engine);
    eng_grid_t *preferred = NULL;
    int32_t best = -100000000;
    for (size_t i = 0; i < grids->grid_ids.count; i++) {
        eng_grid_t *grid = grid_of(engine, NMO_ARRAY_DATA(nmo_object_id_t, &grids->grid_ids)[i]);
        if (grid != NULL && eng_grid_contains(engine, grid, position, ref) && grid->priority > best) {
            best = grid->priority;
            preferred = grid;
        }
    }
    return preferred;
}

eng_layer_t *eng_grid_layer(nmo_engine_t *engine, const eng_grid_t *grid, int32_t type)
{
    grids_sync(engine);
    for (size_t i = 0; grid != NULL && i < grid->layers.count; i++) {
        eng_layer_t *layer = layer_of(engine, NMO_ARRAY_DATA(nmo_object_id_t, &grid->layers)[i]);
        if (layer != NULL && layer->type == type) {
            return layer;
        }
    }
    return NULL;
}

int32_t eng_layer_value(const eng_grid_t *grid, const eng_layer_t *layer, int32_t x, int32_t y)
{
    int64_t at = (int64_t)y * grid->width + x;
    return at >= 0 && at < layer->count ? layer->squares[at] : 0;
}

void eng_layer_set_value(const eng_grid_t *grid, eng_layer_t *layer, int32_t x, int32_t y, int32_t value)
{
    int64_t at = (int64_t)y * grid->width + x;
    if (at >= 0 && at < layer->count) {
        layer->squares[at] = value;
    }
}

/* The copy values of a grid or layer (its kind's copy) */
static nmo_status_t grids_copy_values(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy,
                                     const eng_copy_t *set)
{
    (void)set;
    const nmo_class_id_t class_id = nmo_world_class(engine->world, original);
    return ((class_id != NMO_CID_GRID && class_id != NMO_CID_LAYER) || eng_grid_copy_values(engine, original, copy)) ? NMO_OK : NMO_ERR_NOMEM;
}

const eng_manager_desc_t eng_grids_desc = {
    .name = "grids",
    .state_size = sizeof(eng_grids_t),
    .slot = ENG_MANAGER_SLOT_GRIDS,
    .init = grids_manager_init,
    .destroy = free_grids,
};

/* A grid's layers in a saved object state */
typedef struct grid_saved {
    eng_grid_snapshot_t *snapshot;
} grid_saved_t;

static nmo_status_t grid_capture(nmo_engine_t *engine, nmo_object_id_t id, void *data)
{
    grid_saved_t *saved = data;
    saved->snapshot = eng_grid_capture(engine, id);
    return saved->snapshot != NULL ? NMO_OK : NMO_ERR_NOMEM;
}

static void grid_apply(nmo_engine_t *engine, nmo_object_id_t id, const void *data)
{
    eng_grid_restore(engine, id, ((const grid_saved_t *)data)->snapshot);
}

static void grid_release(void *data)
{
    eng_grid_release_snapshot(((grid_saved_t *)data)->snapshot);
}

static nmo_status_t grid_export_state(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    void *exported_state,
    const eng_export_context_t *ctx)
{
    (void)class_id;
    const eng_grids_t *grids = grids_state(engine);
    const eng_grid_t *g = (grids != NULL && grids->grid_cid != 0u)
        ? (const eng_grid_t *)nmo_world_get(engine->world, id, grids->grid_cid)
        : NULL;
    if (g == NULL || g->id != id) {
        return NMO_OK;
    }

    nmo_grid_state_t *dst = (nmo_grid_state_t *)exported_state;
    dst->width = g->width;
    dst->length = g->length;
    dst->priority = g->priority;
    dst->has_grid_data = 1u;

    size_t mapped_count = 0u;
    const nmo_object_id_t *layer_ids = NMO_ARRAY_DATA(nmo_object_id_t, &g->layers);
    for (size_t i = 0u; i < g->layers.count; ++i) {
        if (layer_ids[i] != 0u && ctx->map_id(ctx->user, layer_ids[i]) != 0u) {
            mapped_count++;
        }
    }
    nmo_status_t st = nmo_array_resize(&dst->layers, mapped_count);
    if (st != NMO_OK) {
        return st;
    }
    nmo_grid_layer_t *out_layers = NMO_ARRAY_DATA(nmo_grid_layer_t, &dst->layers);
    size_t write_idx = 0u;
    for (size_t i = 0u; i < g->layers.count; ++i) {
        nmo_object_id_t mapped =
            layer_ids[i] != 0u ? ctx->map_id(ctx->user, layer_ids[i]) : 0u;
        if (mapped != 0u) {
            out_layers[write_idx++] = (nmo_grid_layer_t){
                .ref = nmo_ref_from_id(mapped),
                .chunk = NULL,
            };
        }
    }
    return NMO_OK;
}

static nmo_status_t layer_export_state(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    void *exported_state,
    const eng_export_context_t *ctx)
{
    (void)class_id;
    const eng_grids_t *grids = grids_state(engine);
    const eng_layer_t *l = (grids != NULL && grids->layer_cid != 0u)
        ? (const eng_layer_t *)nmo_world_get(engine->world, id, grids->layer_cid)
        : NULL;
    if (l == NULL || l->id != id) {
        return NMO_OK;
    }

    nmo_layer_state_t *dst = (nmo_layer_state_t *)exported_state;
    nmo_object_id_t mapped_grid =
        l->grid != 0u ? ctx->map_id(ctx->user, l->grid) : NMO_OBJECT_ID_NONE;
    dst->grid = nmo_ref_from_id(mapped_grid);
    dst->has_layer_data = 1u;
    if (l->type > 0 && (size_t)l->type < grids->type_params.count) {
        dst->param_guid = NMO_ARRAY_DATA(nmo_guid_t, &grids->type_params)[l->type];
        dst->has_param_guid = 1u;
        dst->has_version = 1u;
        if (dst->version < 3) {
            dst->version = 3;
        }
    }
    if (l->squares != NULL && l->count > 0) {
        size_t bytes = 0u;
        if (!nmo_safe_mul_size((size_t)l->count, sizeof(int32_t), &bytes)) {
            return NMO_ERR_LIMIT_EXCEEDED;
        }
        void *buf = nmo_arena_alloc(ctx->arena, bytes, _Alignof(int32_t));
        if (buf == NULL) {
            return NMO_ERR_NOMEM;
        }
        memcpy(buf, l->squares, bytes);
        dst->square_data = buf;
        dst->square_data_size = bytes;
        dst->has_square_data = 1u;
    } else {
        dst->square_data = NULL;
        dst->square_data_size = 0u;
        dst->has_square_data = 0u;
    }
    return NMO_OK;
}

static nmo_status_t grid_export_ic(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const void *data,
    void *dst_state,
    uint32_t *io_save_flags,
    const eng_export_context_t *ctx)
{
    (void)class_id;
    const eng_grid_snapshot_t *snap = ((const grid_saved_t *)data)->snapshot;
    if (snap == NULL || ctx->serialize_state_chunk == NULL) {
        return NMO_OK;
    }

    nmo_grid_state_t *dst = (nmo_grid_state_t *)dst_state;
    const nmo_grid_state_t *live = (const nmo_grid_state_t *)
        nmo_world_get(engine->world, id, NMO_CID_GRID);
    if (live != NULL) {
        dst->orientation_mode = live->orientation_mode;
        dst->reserved_value = live->reserved_value;
    }
    dst->width = snap->width;
    dst->length = snap->length;
    dst->priority = snap->priority;
    dst->has_grid_data = 1u;

    const nmo_object_id_t mapped_grid = ctx->map_id(ctx->user, id);
    size_t mapped_count = 0u;
    for (size_t i = 0u; i < snap->count; ++i) {
        if (snap->layers[i].id != 0u && ctx->map_id(ctx->user, snap->layers[i].id) != 0u) {
            mapped_count++;
        }
    }
    nmo_status_t st = nmo_array_resize(&dst->layers, mapped_count);
    if (st != NMO_OK) {
        return st;
    }
    nmo_grid_layer_t *out_layers = NMO_ARRAY_DATA(nmo_grid_layer_t, &dst->layers);
    size_t write_idx = 0u;
    for (size_t i = 0u; i < snap->count; ++i) {
        const eng_layer_t *sl = &snap->layers[i];
        nmo_object_id_t mapped_layer =
            sl->id != 0u ? ctx->map_id(ctx->user, sl->id) : NMO_OBJECT_ID_NONE;
        if (mapped_layer == NMO_OBJECT_ID_NONE) {
            continue;
        }
        size_t bytes = 0u;
        if (sl->count > 0 && sl->squares != NULL) {
            if (!nmo_safe_mul_size((size_t)sl->count, sizeof(int32_t), &bytes)) {
                return NMO_ERR_LIMIT_EXCEEDED;
            }
        }
        nmo_layer_state_t lstate;
        memset(&lstate, 0, sizeof(lstate));
        lstate.base.visibility_flags = NMO_CKOBJECT_VISIBLE;
        lstate.grid = nmo_ref_from_id(mapped_grid);
        lstate.type = sl->type;
        lstate.has_type = 1u;
        lstate.format = 0;
        lstate.flags = 1u;
        lstate.has_flags = 1u;
        lstate.has_layer_data = 1u;
        lstate.square_data = bytes > 0u ? sl->squares : NULL;
        lstate.square_data_size = bytes;
        lstate.has_square_data = bytes > 0u ? 1u : 0u;

        nmo_chunk_t *layer_chunk = NULL;
        st = ctx->serialize_state_chunk(
            ctx->user, NMO_CID_LAYER, &lstate, CK_STATESAVE_LAYERDATA, &layer_chunk);
        if (st != NMO_OK) {
            return st;
        }
        out_layers[write_idx++] = (nmo_grid_layer_t){
            .ref = nmo_ref_from_id(mapped_layer),
            .chunk = layer_chunk,
        };
    }

    *io_save_flags |= CK_STATESAVE_GRIDONLY;
    return NMO_OK;
}

static void grid_export_dependencies(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const eng_export_dep_collector_t *deps)
{
    (void)class_id;
    if ((deps->class_mask(deps->user, NMO_CID_GRID) & 1u) == 0u) {
        return;
    }
    const eng_grids_t *grids = grids_state(engine);
    const eng_grid_t *g = (grids != NULL && grids->grid_cid != 0u)
        ? (const eng_grid_t *)nmo_world_get(engine->world, id, grids->grid_cid)
        : NULL;
    if (g != NULL && g->id == id) {
        const nmo_object_id_t *layer_ids = NMO_ARRAY_DATA(nmo_object_id_t, &g->layers);
        for (size_t i = 0u; i < g->layers.count; ++i) {
            deps->add_id(deps->user, layer_ids[i]);
        }
        return;
    }
    const nmo_grid_state_t *state =
        (const nmo_grid_state_t *)nmo_world_get(engine->world, id, NMO_CID_GRID);
    if (state != NULL) {
        const nmo_grid_layer_t *entries = NMO_ARRAY_DATA(nmo_grid_layer_t, &state->layers);
        for (size_t i = 0u; i < state->layers.count; ++i) {
            deps->add_ref(deps->user, &entries[i].ref);
        }
    }
}

static void layer_export_dependencies(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const eng_export_dep_collector_t *deps)
{
    (void)class_id;
    if ((deps->class_mask(deps->user, NMO_CID_LAYER) & 1u) == 0u) {
        return;
    }
    const eng_grids_t *grids = grids_state(engine);
    const eng_layer_t *l = (grids != NULL && grids->layer_cid != 0u)
        ? (const eng_layer_t *)nmo_world_get(engine->world, id, grids->layer_cid)
        : NULL;
    if (l != NULL && l->id == id) {
        deps->add_id(deps->user, l->grid);
        return;
    }
    const nmo_layer_state_t *state =
        (const nmo_layer_state_t *)nmo_world_get(engine->world, id, NMO_CID_LAYER);
    if (state != NULL) {
        deps->add_ref(deps->user, &state->grid);
    }
}

const eng_object_kind_t eng_grid_kind = {
    .name = "grid",
    .class_id = NMO_CID_GRID,
    .saved_size = sizeof(grid_saved_t),
    .capture = grid_capture,
    .apply = grid_apply,
    .release = grid_release,
    .copy = grids_copy_values,
    .export_state = grid_export_state,
    .export_ic = grid_export_ic,
    .export_dependencies = grid_export_dependencies,
};

/* A grid's layer copies its values with it */
const eng_object_kind_t eng_layer_kind = {
    .name = "layer",
    .class_id = NMO_CID_LAYER,
    .copy = grids_copy_values,
    .export_state = layer_export_state,
    .export_dependencies = layer_export_dependencies,
};

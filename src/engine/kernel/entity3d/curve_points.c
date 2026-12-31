#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_curve.h"
#include "object/builtin/nmo_curve_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

#include <stddef.h>

typedef struct eng_curves {
    nmo_object_id_t *view;
    size_t view_capacity;
    eng_curve_points_t points;
} eng_curves_t;

static inline eng_curves_t *curves_state(const nmo_engine_t *engine)
{
    return (eng_curves_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_CURVES);
}

static const nmo_curve_state_t *curve_state(const nmo_engine_t *engine, nmo_object_id_t curve)
{
    return eng_entity_index(engine,curve) >= 0 ? nmo_world_get(engine->world, curve, NMO_CID_CURVE) : NULL;
}

static bool live_point(const nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_curvepoint_properties_t properties;
    return eng_curvepoint_get_properties(engine,id,&properties);
}

bool eng_curve_clone_points(nmo_allocator_t *storage, eng_curve_points_t *out, const eng_curve_points_t *points)
{
    if (points->count > INT32_MAX || points->count > SIZE_MAX/sizeof(*points->ids) || (points->count != 0 && points->ids == NULL)) return false;
    nmo_object_id_t *ids = points->count != 0 ? eng_storage_calloc(storage, points->count, sizeof(*ids)) : NULL;
    if (points->count != 0 && ids == NULL) return false;
    if (ids != NULL) memcpy(ids,points->ids,points->count*sizeof(*ids));
    *out = (eng_curve_points_t){ids,points->count};
    return true;
}

const eng_curve_points_t *eng_curve_points(nmo_engine_t *engine, nmo_object_id_t curve)
{
    const nmo_curve_state_t *state = curve_state(engine,curve);
    if (state == NULL) return NULL;
    if (state->control_point_count > INT32_MAX || (state->control_point_count != 0 && state->control_point_ids == NULL)) return NULL;
    eng_curves_t *curves = curves_state(engine);
    if (curves == NULL) return NULL;
    if (state->control_point_count > curves->view_capacity) {
        nmo_object_id_t *view = eng_storage_calloc(engine->world_allocator, state->control_point_count, sizeof(*view));
        if (view == NULL) return NULL;
        eng_storage_free(engine->world_allocator, curves->view);
        curves->view = view;
        curves->view_capacity = state->control_point_count;
    }
    size_t count = 0;
    for (uint32_t i = 0; i < state->control_point_count; i++) {
        nmo_object_id_t id = nmo_world_ref(engine->world, curve, &state->control_point_ids[i]);
        if (live_point(engine,id)) curves->view[count++] = id;
    }
    curves->points = (eng_curve_points_t){curves->view, count};
    return &curves->points;
}

/* The curve's control points made `ids` (those the world can reference), in its array when they
   fit (an array of references is always the world's own, never a document's), else in a new one
   of the world's; false, the curve unchanged, when it is out of memory */
static bool store_points(nmo_engine_t *engine, nmo_object_id_t curve, const nmo_object_id_t *ids, size_t count)
{
    nmo_curve_state_t *state = curve_state(engine,curve) != NULL
        ? eng_world_layer_mut(engine->world, curve, NMO_CID_CURVE) : NULL;
    if (state == NULL || count > INT32_MAX) return false;
    nmo_ref_t *refs = count <= state->control_point_count ? state->control_point_ids : NULL;
    if (count != 0 && refs == NULL) {
        nmo_arena_t *arena = nmo_world_arena(engine->world, curve);
        refs = arena != NULL ? nmo_arena_alloc(arena, count * sizeof(*refs), _Alignof(nmo_ref_t)) : NULL;
        if (refs == NULL) return false;
    }
    uint32_t stored = 0;
    for (size_t i = 0; i < count; i++) {
        if (nmo_world_ref_to(engine->world, curve, ids[i], &refs[stored])) stored++;
    }
    state->control_point_ids = stored != 0 ? refs : NULL;
    state->control_point_count = stored;
    /* The section a save writes them in: CURVEONLY, or in a file's older layout their own */
    state->has_curve_data = 1;
    if (state->has_controlpoints_chunk || state->has_fitting_chunk || state->has_steps_chunk ||
        state->has_open_chunk) {
        state->has_controlpoints_chunk = 1;
    } else {
        state->has_curveonly_chunk = 1;
    }
    return true;
}

bool eng_curve_set_points(nmo_engine_t *engine, nmo_object_id_t curve, const eng_curve_points_t *points)
{
    eng_curve_points_t saved;
    if (curve_state(engine,curve) == NULL || points == NULL || !eng_curve_clone_points(engine->world_allocator, &saved, points)) return false;
    size_t kept = 0;
    for (size_t i = 0; i < saved.count; i++) if (live_point(engine,saved.ids[i])) saved.ids[kept++] = saved.ids[i];
    bool stored = store_points(engine,curve,saved.ids,kept);
    eng_storage_free(engine->world_allocator, saved.ids);
    return stored;
}

bool eng_curve_remove_point(nmo_engine_t *engine, nmo_object_id_t curve, nmo_object_id_t point)
{
    if (!live_point(engine,point)) return false;
    const eng_curve_points_t *points = eng_curve_points(engine,curve);
    if (points == NULL) return false;
    for (size_t i = 0; i < points->count; i++) if (points->ids[i] == point) {
        /* the view is the engine's scratch, so it can lose the point in place */
        memmove(&points->ids[i],&points->ids[i+1],(points->count-i-1)*sizeof(*points->ids));
        if (!store_points(engine,curve,points->ids,points->count-1)) return false;
        nmo_curvepoint_state_t *pt = eng_world_layer_mut(engine->world, point, NMO_CID_CURVEPOINT);
        if (pt != NULL && nmo_world_ref(engine->world, point, &pt->curve) == curve) {
            pt->curve = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
        }
        break;
    }
    /* CKCurvePoint::SetCurve(NULL) leaves its 3D parent and world matrix alone. */
    return true;
}

nmo_status_t nmo_engine_curve_remove_point(nmo_engine_t *engine,
                                           nmo_object_id_t curve_id,
                                           nmo_object_id_t point_id)
{
    if (engine == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (!live_point(engine,point_id) || eng_curve_points(engine,curve_id) == NULL)
        return NMO_ERR_NOT_FOUND;
    return eng_curve_remove_point(engine,curve_id,point_id) ? NMO_OK : NMO_ERR_INTERNAL;
}

bool eng_curve_insert_point(nmo_engine_t *engine, nmo_object_id_t curve, nmo_object_id_t precursor, nmo_object_id_t point)
{
    if (!live_point(engine,point)) return false;
    const eng_curve_points_t *points = eng_curve_points(engine,curve);
    if (points == NULL || points->count >= INT32_MAX || points->count+1 > SIZE_MAX/sizeof(*points->ids)) return false;
    size_t at = points->count;
    for (size_t i = 0; i < points->count; i++) {
        if (points->ids[i] == point) return false;
        if (points->ids[i] == precursor && at == points->count) at = i;
    }
    eng_curve_points_t saved = {eng_storage_calloc(engine->world_allocator, points->count + 1, sizeof(*saved.ids)),points->count+1};
    if (saved.ids == NULL) return false;
    if (at != 0) memcpy(saved.ids,points->ids,at*sizeof(*saved.ids));
    saved.ids[at] = point;
    if (at < points->count) memcpy(&saved.ids[at+1],&points->ids[at],(points->count-at)*sizeof(*saved.ids));
    bool stored = store_points(engine,curve,saved.ids,saved.count);
    eng_storage_free(engine->world_allocator, saved.ids);
    if (!stored) return false;
    nmo_curvepoint_state_t *pt = eng_world_layer_mut(engine->world, point, NMO_CID_CURVEPOINT);
    if (pt != NULL) {
        nmo_ref_t ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
        if (nmo_world_ref_to(engine->world, point, curve, &ref)) {
            pt->curve = ref;
            if (!pt->has_default_data) {
                pt->has_default_data = 1u;
                pt->defaultdata_is_modern = 1u;
            }
        }
    }
    /* SetCurve assigns the 3D parent with KeepWorld=TRUE. */
    eng_entity_set_parent(engine,eng_entity_index(engine,point),eng_entity_index(engine,curve),true);
    return true;
}

nmo_object_id_t eng_curve_of_point(nmo_engine_t *engine, nmo_object_id_t point)
{
    const nmo_world_query_desc_t desc = {.class_id = NMO_CID_CURVE, .derived = true, .order = NMO_WORLD_ORDER_ENGINE};
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world, &desc, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            nmo_object_id_t curve = it.ids[i];
            const nmo_curve_state_t *state = curve_state(engine, curve);
            for (uint32_t p = 0; state != NULL && p < state->control_point_count; p++) {
                if (nmo_world_ref(engine->world, curve, &state->control_point_ids[p]) == point) return curve;
            }
        }
    }
    const nmo_curvepoint_state_t *state = nmo_world_get(engine->world, point, NMO_CID_CURVEPOINT);
    return state != NULL ? nmo_world_ref(engine->world, point, &state->curve) : 0;
}

static void free_curves(nmo_engine_t *engine, void *manager_state)
{
    eng_curves_t *curves = (eng_curves_t *)manager_state;
    if (curves != NULL) {
        eng_storage_free(engine->world_allocator, curves->view);
    }
}

const eng_manager_desc_t eng_curves_desc = {
    .name = "curves",
    .state_size = sizeof(eng_curves_t),
    .slot = ENG_MANAGER_SLOT_CURVES,
    .destroy = free_curves,
};

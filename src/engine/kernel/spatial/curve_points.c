#include "../../engine_internal.h"
#include "engine/nmo_engine_curve.h"
#include "object/builtin/nmo_curve_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

static const nmo_curve_state_t *curve_state(const nmo_engine_t *engine, nmo_object_id_t curve)
{
    nmo_object_t *object = eng_entity_index(engine,curve) >= 0 ? eng_find_object(engine,curve) : NULL;
    return object != NULL ? nmo_type_query_object_get_ancestor_state_by_guid(engine->types,object,CKPGUID_CURVE) : NULL;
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

/* Takes the array only on success. Allocate before touching an aliased view. */
static eng_curve_points_t *store_points(nmo_engine_t *engine, nmo_object_id_t curve, eng_curve_points_t points)
{
    int32_t index = eng_map_get(&engine->curves.topology_map,curve);
    eng_curve_topology_t *entry = NULL;
    if (index >= 0) entry = &engine->curves.topologies.data[index];
    else {
        index = (int32_t)engine->curves.topologies.count;
        if (!ENG_RUNTIME_PUSH(engine, engine->curves.topologies,entry)) return NULL;
        if (!eng_map_put(&engine->curves.topology_map,curve,index)) {
            engine->curves.topologies.count--;
            return NULL;
        }
        entry->id = curve;
    }
    eng_storage_free(engine->region_storage, entry->points.ids);
    entry->points = points;
    return &entry->points;
}

const eng_curve_points_t *eng_curve_points(nmo_engine_t *engine, nmo_object_id_t curve)
{
    const nmo_curve_state_t *state = curve_state(engine,curve);
    if (state == NULL) return NULL;
    int32_t index = eng_map_get(&engine->curves.topology_map,curve);
    if (index >= 0) return &engine->curves.topologies.data[index].points;
    eng_curve_points_t points = {0};
    if (state->control_point_count > INT32_MAX || (state->control_point_count != 0 && state->control_point_ids == NULL)) return NULL;
    if (state->control_point_count != 0) {
        points.ids = eng_storage_calloc(engine->region_storage, state->control_point_count, sizeof(*points.ids));
        if (points.ids == NULL) return NULL;
    }
    const eng_module_t *module = eng_module_of(engine,curve,NULL);
    for (uint32_t i = 0; i < state->control_point_count; i++) {
        nmo_object_id_t id = eng_module_id(module,nmo_ref_runtime_id(&state->control_point_ids[i]));
        if (live_point(engine,id)) points.ids[points.count++] = id;
    }
    eng_curve_points_t *stored = store_points(engine,curve,points);
    if (stored == NULL) eng_storage_free(engine->region_storage, points.ids);
    return stored;
}

bool eng_curve_set_points(nmo_engine_t *engine, nmo_object_id_t curve, const eng_curve_points_t *points)
{
    eng_curve_points_t saved;
    if (curve_state(engine,curve) == NULL || points == NULL || !eng_curve_clone_points(engine->region_storage, &saved, points)) return false;
    size_t kept = 0;
    for (size_t i = 0; i < saved.count; i++) if (live_point(engine,saved.ids[i])) saved.ids[kept++] = saved.ids[i];
    saved.count = kept;
    if (store_points(engine,curve,saved) != NULL) return true;
    eng_storage_free(engine->region_storage, saved.ids);
    return false;
}

bool eng_curve_remove_point(nmo_engine_t *engine, nmo_object_id_t curve, nmo_object_id_t point)
{
    if (!live_point(engine,point) || eng_curve_points(engine,curve) == NULL) return false;
    eng_curve_points_t *points = &engine->curves.topologies.data[eng_map_get(&engine->curves.topology_map,curve)].points;
    for (size_t i = 0; i < points->count; i++) if (points->ids[i] == point) {
        memmove(&points->ids[i],&points->ids[i+1],(points->count-i-1)*sizeof(*points->ids));
        points->count--;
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
    eng_curve_points_t saved = {eng_storage_calloc(engine->region_storage, points->count + 1, sizeof(*saved.ids)),points->count+1};
    if (saved.ids == NULL) return false;
    if (at != 0) memcpy(saved.ids,points->ids,at*sizeof(*saved.ids));
    saved.ids[at] = point;
    if (at < points->count) memcpy(&saved.ids[at+1],&points->ids[at],(points->count-at)*sizeof(*saved.ids));
    /* SetCurve assigns the 3D parent with KeepWorld=TRUE. */
    eng_entity_set_parent(engine,eng_entity_index(engine,point),eng_entity_index(engine,curve),true);
    store_points(engine,curve,saved); /* The topology entry already exists. */
    return true;
}

nmo_status_t nmo_engine_curve_create_point(
    nmo_engine_t *engine, nmo_object_id_t curve_id,
    const nmo_engine_curve_point_create_t *create,
    nmo_object_id_t *out_point_id)
{
    if (engine == NULL || create == NULL || out_point_id == NULL)
        return NMO_ERR_INVALID_ARGUMENT;
    *out_point_id = 0;
    eng_curve_properties_t properties;
    if (!eng_curve_get_properties(engine,curve_id,&properties)) return NMO_ERR_NOT_FOUND;
    const eng_curve_points_t *points = eng_curve_points(engine,curve_id);
    if (points == NULL) return NMO_ERR_NOMEM;
    if (create->index > (int32_t)points->count) return NMO_ERR_OUT_OF_BOUNDS;
    nmo_object_id_t precursor = create->index >= 0 && (size_t)create->index < points->count
        ? points->ids[create->index] : 0;
    nmo_object_id_t point = eng_create_related_object_with_options(
        engine,curve_id,NMO_CID_CURVEPOINT,create->name,create->dynamic);
    if (point == 0) return NMO_ERR_NOMEM;
    int32_t entity = eng_entity_index(engine,point);
    if (entity < 0) {
        nmo_engine_destroy_object(engine,point);
        return NMO_ERR_INTERNAL;
    }
    const eng_vector_t position = {
        create->position[0],create->position[1],create->position[2]};
    eng_entity_set_position(engine,entity,&position,
                            eng_entity_index(engine,create->reference_id),false);
    eng_entity_set_scale(engine,entity,&(eng_vector_t){.4f,.4f,.4f},false,true);
    if (!eng_curve_insert_point(engine,curve_id,precursor,point)) {
        nmo_engine_destroy_object(engine,point);
        return NMO_ERR_NOMEM;
    }
    *out_point_id = point;
    return NMO_OK;
}

void eng_copy_curve_points(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target,
                            const nmo_object_id_t *originals, const nmo_object_id_t *copies, size_t count)
{
    const eng_curve_points_t *points = eng_curve_points(engine,source);
    eng_curve_points_t saved;
    if (points == NULL || !eng_curve_clone_points(NULL, &saved, points)) return;
    for (size_t i = 0; i < saved.count; i++) for (size_t j = 0; j < count; j++) if (saved.ids[i] == originals[j]) {
        saved.ids[i] = copies[j];
        break;
    }
    eng_curve_set_points(engine,target,&saved);
    free(saved.ids);
}

static void curve_forget_object(nmo_engine_t *engine, void *manager_state, nmo_object_id_t id)
{
    (void)manager_state;
    for (size_t i = 0; i < engine->curves.topologies.count; i++) {
        eng_curve_topology_t *entry = &engine->curves.topologies.data[i];
        if (entry->id == id) continue;
        size_t kept = 0;
        for (size_t p = 0; p < entry->points.count; p++) if (entry->points.ids[p] != id) entry->points.ids[kept++] = entry->points.ids[p];
        entry->points.count = kept;
    }
}

void eng_curve_pre_delete(nmo_engine_t *engine, nmo_object_id_t id)
{
    for (size_t i = 0; i < engine->curves.topologies.count; i++) {
        eng_curve_topology_t *entry = &engine->curves.topologies.data[i];
        if (entry->id != id) continue;
        eng_storage_free(engine->region_storage, entry->points.ids);
        entry->points = (eng_curve_points_t){0};
    }
}

static void free_curves(nmo_engine_t *engine, void *manager_state)
{
    (void)manager_state;
    eng_storage_free(engine->region_storage, engine->curves.overrides.data);
    eng_map_release(&engine->curves.map);
    eng_storage_free(engine->region_storage, engine->curves.point_overrides.data);
    eng_map_release(&engine->curves.point_map);
    for (size_t i = 0; i < engine->curves.topologies.count; i++) eng_storage_free(engine->region_storage, engine->curves.topologies.data[i].points.ids);
    eng_storage_free(engine->region_storage, engine->curves.topologies.data);
    eng_map_release(&engine->curves.topology_map);
}

const eng_manager_desc_t eng_curves_desc = {
    .name = "curves",
    .forget_object = curve_forget_object,
    .destroy = free_curves,
};

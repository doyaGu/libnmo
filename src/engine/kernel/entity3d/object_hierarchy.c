/** @file object_hierarchy.c Entity hierarchy ordering and dynamic initial conditions. */

#include "../../engine_block_util.h"
#include "engine/nmo_engine_object.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_type_query.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_object_guids.h"

/* CK3dEntity::GetZOrder: its scene graph node's highest priority, its own or a descendant's */
static int32_t hierarchy_z_order(const nmo_engine_t *engine, int32_t index)
{
    int32_t z = engine->entities.data[index].render_priority;
    for (int32_t c = engine->entities.data[index].first_child; c >= 0; c = engine->entities.data[c].next_sibling) {
        int32_t child = hierarchy_z_order(engine, c);
        z = child > z ? child : z;
    }
    return z;
}

/* The 3D entity classes whose hierarchy TT Restore Dynamic IC takes (the DLL's list) */
static bool restore_hierarchy_class(int32_t class_id)
{
    switch (class_id) {
    case NMO_CID_3DENTITY: case NMO_CID_CAMERA: case NMO_CID_TARGETCAMERA: case NMO_CID_CURVEPOINT:
    case NMO_CID_SPRITE3D: case NMO_CID_LIGHT: case NMO_CID_TARGETLIGHT: case NMO_CID_CHARACTER:
    case NMO_CID_3DOBJECT: case NMO_CID_BODYPART: case NMO_CID_CURVE:
        return true;
    default:
        return false;
    }
}

static bool is_dynamic(const nmo_engine_t *engine, nmo_object_id_t id)
{
    for (size_t i = 0; i < engine->dynamic.objects.count; i++) {
        if (engine->dynamic.objects.data[i] == id) {
            return true;
        }
    }
    return false;
}

static nmo_object_id_t current_mesh_of(nmo_engine_t *engine, nmo_object_id_t id)
{
    const nmo_3dentity_state_t *state = (const nmo_3dentity_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(
        engine->types, eng_find_object(engine, id), CKPGUID_3DENTITY);
    return state != NULL ? eng_object_ref(engine, id, &state->current_mesh) : 0;
}

/* The object's initial value read back, a dynamic one's current mesh kept; false without one */
static bool restore_dynamic(nmo_engine_t *engine, nmo_object_id_t id, bool keep_mesh)
{
    if (!eng_in_scene(engine, id) || !eng_has_scene_ic(eng_current_scene(engine), id)) {
        return false;
    }
    nmo_object_id_t mesh = keep_mesh && is_dynamic(engine, id) ? current_mesh_of(engine, id) : 0;
    eng_restore_ic(engine, id);
    if (mesh != 0) {
        eng_entity_set_current_mesh(engine, id, mesh);
    }
    return true;
}


int32_t nmo_engine_entity_hierarchy_z_order(const nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t target = eng_entity_index(engine, id);
    return target >= 0 ? hierarchy_z_order(engine, target) : 0;
}

int32_t nmo_engine_entity_immediate_child_count(const nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t target = eng_entity_index(engine, id);
    if (target < 0) return 0;
    int32_t count = 0;
    for (int32_t c = engine->entities.data[target].first_child; c >= 0; c = engine->entities.data[c].next_sibling) {
        count++;
    }
    return count;
}

nmo_object_id_t nmo_engine_entity_immediate_child(const nmo_engine_t *engine, nmo_object_id_t id, int32_t index)
{
    int32_t target = eng_entity_index(engine, id);
    if (target < 0 || index < 0) return 0;
    int32_t child = engine->entities.data[target].first_child;
    for (int32_t i = 0; child >= 0 && i < index; i++) {
        child = engine->entities.data[child].next_sibling;
    }
    return child < 0 ? 0 : engine->entities.data[child].id;
}

bool nmo_engine_restore_dynamic_condition(nmo_engine_t *engine, nmo_object_id_t id)
{
    bool restore_children = restore_hierarchy_class(nmo_engine_object_class(engine, id));
    restore_dynamic(engine, id, restore_children);
    return restore_children && eng_entity_index(engine, id) >= 0;
}

void nmo_engine_restore_first_child_conditions(nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t entity = eng_entity_index(engine, id);
    if (entity < 0) return;
    int32_t count = 0;
    for (int32_t c = engine->entities.data[entity].first_child; c >= 0; c = engine->entities.data[c].next_sibling) {
        count++;
    }
    for (int32_t i = 0; i < count; i++) {
        int32_t first = engine->entities.data[entity].first_child;
        if (first < 0) {
            break;
        }
        nmo_object_id_t child = engine->entities.data[first].id;
        bool dynamic = is_dynamic(engine, child);
        if (!restore_dynamic(engine, child, true)) {
            break;
        }
        if (dynamic) {
            eng_entity_set_parent(engine, eng_entity_index(engine, child), entity, true);
        }
    }
}

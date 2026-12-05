/**
 * @file manager.c Obstacle lifecycle, collision sweeps and impact collection.
 *
 * Candidates are considered in obstacle registration order. Fixed obstacles
 * keep their original bounds. Moving obstacles retain the pose and hierarchy
 * bounds saved at the end of the preceding frame.
 */

#include "collision_internal.h"

#include "../animation/animation.h"
#include "../animation/animation_character.h"
#include "type/nmo_param_guids.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static void cm_destroy(nmo_engine_t *engine, void *state);
static void cm_pre_process(nmo_engine_t *engine, void *state);
static void cm_post_process(nmo_engine_t *engine, void *state);
static void cm_reset(nmo_engine_t *engine, void *state);

static const eng_manager_desc_t collision_manager_desc = {
    .name = "Collision Manager",
    .guid = NMO_GUID_INIT(0x38244712, 0),
    .state_size = sizeof(collision_manager_t),
    .slot = ENG_MANAGER_SLOT_COLLISION,
    .destroy = cm_destroy,
    .pre_process = cm_pre_process,
    .post_process = cm_post_process,
    .reset = cm_reset,
};

collision_manager_t *eng_collision_manager(nmo_engine_t *engine)
{
    return (collision_manager_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_COLLISION);
}

static int32_t attribute_named(const nmo_engine_t *engine, const char *name)
{
    for (size_t t = 0; t < engine->attributes.types.count; t++) {
        const eng_attribute_type_t *type = &NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types)[t];
        if (type->present && type->name != NULL && strcmp(type->name, name) == 0) {
            return (int32_t)t;
        }
    }
    return -1;
}

static void cm_refresh_attr_ids(const nmo_engine_t *engine, collision_manager_t *cm)
{
    if (cm == NULL) {
        return;
    }
    if (cm->attr_ids_cached && cm->cached_attr_type_version == engine->attributes.type_version) {
        return;
    }
    cm->fixed_attr = attribute_named(engine, "Fixed Obstacle");
    cm->moving_attr = attribute_named(engine, "Moving Obstacle");
    cm->cached_attr_type_version = engine->attributes.type_version;
    cm->attr_ids_cached = true;
}

int32_t eng_collision_fixed_attribute(const nmo_engine_t *engine)
{
    const collision_manager_t *cm =
        (const collision_manager_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_COLLISION);
    if (cm != NULL && cm->attr_ids_cached &&
        cm->cached_attr_type_version == engine->attributes.type_version) {
        return cm->fixed_attr;
    }
    return attribute_named(engine, "Fixed Obstacle");
}

int32_t eng_collision_moving_attribute(const nmo_engine_t *engine)
{
    const collision_manager_t *cm =
        (const collision_manager_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_COLLISION);
    if (cm != NULL && cm->attr_ids_cached &&
        cm->cached_attr_type_version == engine->attributes.type_version) {
        return cm->moving_attr;
    }
    return attribute_named(engine, "Moving Obstacle");
}

static bool has_attribute(const nmo_engine_t *engine, nmo_object_id_t id, int32_t type)
{
    return type >= 0 && eng_attribute_find(engine, id, type) != NULL;
}

/* ReadAttributeValues: the obstacle's precision and hierarchy (the moving attribute's first); false when
   it is no obstacle. A field without its parameter is left as it is. */
static bool read_obstacle(nmo_engine_t *engine, nmo_object_id_t id, int32_t *precision, int32_t *hierarchy)
{
    const eng_attribute_t *attribute = eng_attribute_find(engine, id, eng_collision_moving_attribute(engine));
    if (attribute == NULL) {
        attribute = eng_attribute_find(engine, id, eng_collision_fixed_attribute(engine));
    }
    if (attribute == NULL) {
        return false;
    }
    int32_t *fields[2] = {precision, hierarchy};
    if (attribute->fields != NULL) {
        for (uint32_t i = 0; i < 2 && i < attribute->field_count; i++) {
            *fields[i] = attribute->fields[i];
        }
        return true;
    }
    const eng_param_t *value = eng_attribute_read_parameter(engine, attribute);
    if (value == NULL || !nmo_guid_equals(value->type, CKPGUID_OBSTACLE)) {
        *precision = CKCOLLISION_BOX;
        *hierarchy = 0;
        return true;
    }
    uint32_t ids[2] = {0, 0};
    memcpy(ids, eng_param_value(engine, value)->data, eng_param_value(engine, value)->size < sizeof(ids) ? eng_param_value(engine, value)->size : sizeof(ids));
    if (ids[0] == 0 && ids[1] == 0) { /* set at run time: the attribute's default, "2;TRUE" */
        *precision = CKCOLLISION_FACE;
        *hierarchy = 1;
        return true;
    }
    for (uint32_t i = 0; i < 2; i++) {
        eng_struct_field(engine, id, eng_param_value(engine, value)->data, eng_param_value(engine, value)->size, i, fields[i]);
    }
    return true;
}

/* The box the manager takes for an obstacle: its hierarchy's when it is a hierarchical one */
static void obstacle_box(nmo_engine_t *engine, int32_t index, eng_vector_t *min, eng_vector_t *max)
{
    if (eng_entity_at(engine, index)->entity_flags & CK_3DENTITY_HIERARCHICALOBSTACLE) {
        if (!eng_entity_hierarchical_box(engine, index, min, max)) {
            *min = *max = eng_entity_position(engine, index, -1);
        }
    } else {
        eng_collision_bounding_box(engine, index, min, max);
    }
}

/* BoundariesManager::Add */
static void cm_add(nmo_engine_t *engine, collision_manager_t *cm, nmo_object_id_t id, bool moving)
{
    int32_t index = eng_entity_index(engine, id);
    if (index < 0) {
        return;
    }
    if (cm->obstacle_map.allocator == NULL) {
        cm->obstacle_map.allocator = engine->world_allocator;
    }
    if (eng_map_get(&cm->obstacle_map, id) >= 0) {
        return;
    }
    size_t slot_index = cm->obstacles.count;
    obstacle_t *obstacle = NULL;
    if (!NMO_ARRAY_PUSH(&cm->obstacles, engine->world_allocator, obstacle)) {
        return;
    }
    if (!eng_map_put(&cm->obstacle_map, id, (int32_t)slot_index)) {
        cm->obstacles.count--;
        return;
    }
    obstacle->id = id;
    obstacle->moving = moving;
    obstacle_box(engine, index, &obstacle->min, &obstacle->max);
}

static void cm_remove_at(collision_manager_t *cm, size_t i)
{
    obstacle_t *items = NMO_ARRAY_DATA(obstacle_t, &cm->obstacles);
    nmo_object_id_t removed_id = items[i].id;
    eng_map_remove(&cm->obstacle_map, removed_id);
    memmove(&items[i], &items[i + 1], (cm->obstacles.count - i - 1) * sizeof(obstacle_t));
    cm->obstacles.count--;
    for (size_t j = i; j < cm->obstacles.count; j++) {
        (void)eng_map_put(&cm->obstacle_map, items[j].id, (int32_t)j);
    }
}

/*
 * PostLaunchScene (once, at the first frame), then the attributes'
 * callbacks: the fixed obstacles then the moving ones, their hierarchical
 * flag from their attribute; afterwards, obstacles that lost their
 * attribute leave and new ones are added after the others.
 */
static void cm_sync(nmo_engine_t *engine, collision_manager_t *cm)
{
    cm_refresh_attr_ids(engine, cm);
    if (cm->launched &&
        cm->synced_attr_version == engine->attributes.version &&
        cm->synced_entity_version == engine->entity_membership_version) {
        return;
    }
    int32_t fixed = cm->fixed_attr;
    int32_t moving = cm->moving_attr;
    cm->moving_ids.count = 0;
    if (!cm->launched) {
        cm->launched = true;
        cm->obstacles.count = 0;
        eng_map_release(&cm->obstacle_map);
        cm->obstacle_map.allocator = engine->world_allocator;
        for (int pass = 0; pass < 2; pass++) {
            int32_t type = pass == 0 ? fixed : moving;
            eng_attr_iter_t it = eng_attr_iter_init(engine);
            for (const eng_attribute_t *attribute; type >= 0 && (attribute = eng_attr_iter_next(&it)) != NULL;) {
                int32_t index = attribute->type == type ? eng_entity_index(engine, attribute->object) : -1;
                if (index < 0) {
                    continue;
                }
                nmo_object_id_t id = attribute->object;
                if (pass == 1) {
                    nmo_object_id_t *mslot = NULL;
                    if (NMO_ARRAY_PUSH(&cm->moving_ids, engine->world_allocator, mslot)) {
                        *mslot = id;
                    }
                }
                cm_add(engine, cm, id, pass == 1);
                int32_t precision = CKCOLLISION_BOX, hierarchy = 0;
                read_obstacle(engine, id, &precision, &hierarchy);
                if (hierarchy) {
                    eng_entity_at(engine, index)->entity_flags |= CK_3DENTITY_HIERARCHICALOBSTACLE;
                } else {
                    eng_entity_at(engine, index)->entity_flags &= ~(uint32_t)CK_3DENTITY_HIERARCHICALOBSTACLE;
                }
            }
        }
        cm->synced_attr_version = engine->attributes.version;
        cm->synced_entity_version = engine->entity_membership_version;
        return;
    }
    for (size_t i = 0; i < cm->obstacles.count;) {
        const obstacle_t *obstacle = &NMO_ARRAY_DATA(obstacle_t, &cm->obstacles)[i];
        bool kept = eng_entity_index(engine, obstacle->id) >= 0 &&
                    has_attribute(engine, obstacle->id, obstacle->moving ? moving : fixed);
        if (kept) {
            i++;
        } else {
            cm_remove_at(cm, i);
        }
    }
    if (fixed >= 0 || moving >= 0) {
        eng_attr_iter_t it = eng_attr_iter_init(engine);
        for (const eng_attribute_t *attribute; (attribute = eng_attr_iter_next(&it)) != NULL;) {
            if (attribute->type >= 0 && (attribute->type == fixed || attribute->type == moving)) {
                bool is_moving = (attribute->type == moving);
                if (is_moving && eng_entity_index(engine, attribute->object) >= 0) {
                    nmo_object_id_t *mslot = NULL;
                    if (NMO_ARRAY_PUSH(&cm->moving_ids, engine->world_allocator, mslot)) {
                        *mslot = attribute->object;
                    }
                }
                cm_add(engine, cm, attribute->object, is_moving);
            }
        }
    }
    cm->synced_attr_version = engine->attributes.version;
    cm->synced_entity_version = engine->entity_membership_version;
}

/* AddObstacle: the attribute (the other one removed, as its callback does), then its fields */
static void cm_add_obstacle(nmo_engine_t *engine, nmo_object_id_t id, bool moving, int32_t precision,
                            int32_t hierarchy)
{
    int32_t type = moving ? eng_collision_moving_attribute(engine) : eng_collision_fixed_attribute(engine);
    int32_t other = moving ? eng_collision_fixed_attribute(engine) : eng_collision_moving_attribute(engine);
    if (type < 0 || eng_entity_index(engine, id) < 0) {
        return;
    }
    if (eng_attribute_find(engine, id, type) == NULL) {
        if (other >= 0) {
            nmo_engine_object_remove_attribute(engine, id, other);
        }
        nmo_engine_object_set_attribute(engine, id, type);
        collision_manager_t *cm = eng_collision_manager(engine);
        if (cm != NULL && cm->launched) {
            cm_sync(engine, cm);
        }
    }
    eng_attribute_t *attribute = eng_attribute_find(engine, id, type);
    if (attribute == NULL || !attribute->has_value) {
        return;
    }
    if (attribute->fields == NULL) {
        attribute->fields = eng_storage_calloc(engine->world_allocator, 2, sizeof(*attribute->fields));
        if (attribute->fields == NULL) {
            return;
        }
        attribute->field_count = 2;
    }
    attribute->fields[0] = precision;
    attribute->fields[1] = hierarchy;
}

static void cm_destroy(nmo_engine_t *engine, void *state)
{
    collision_manager_t *cm = (collision_manager_t *)state;
    eng_map_release(&cm->obstacle_map);
    nmo_array_dispose(&cm->obstacles);
    nmo_array_dispose(&cm->moving_ids);
    nmo_array_dispose(&cm->movings);
    eng_storage_free(engine->world_allocator, cm->impacts);
    for (size_t i = 0; i < cm->graphs.count; i++) {
        eng_collision_graph_free(engine, &NMO_ARRAY_DATA(struct nodal_graph, &cm->graphs)[i]);
    }
    nmo_array_dispose(&cm->graphs);
}

static void cm_pre_process(nmo_engine_t *engine, void *state)
{
    cm_sync(engine, (collision_manager_t *)state);
}

/* PostProcess: the moving obstacles' matrices and boxes saved, their bounds taken anew (UpdateStartMovings)
 */
static void cm_post_process(nmo_engine_t *engine, void *state)
{
    collision_manager_t *cm = (collision_manager_t *)state;
    cm_sync(engine, cm);
    cm->movings.count = 0;
    const nmo_object_id_t *moving_ids = NMO_ARRAY_DATA(nmo_object_id_t, &cm->moving_ids);
    obstacle_t *obstacles = NMO_ARRAY_DATA(obstacle_t, &cm->obstacles);
    for (size_t i = 0; i < cm->moving_ids.count; i++) {
        nmo_object_id_t id = moving_ids[i];
        int32_t index = eng_entity_index(engine, id);
        if (index < 0) {
            continue;
        }
        eng_vector_t hmin, hmax;
        if (!eng_entity_hierarchical_box(engine, index, &hmin, &hmax)) {
            hmin = hmax = eng_entity_position(engine, index, -1);
        }
        saved_moving_t *saved = NULL;
        if (NMO_ARRAY_PUSH(&cm->movings, engine->world_allocator, saved)) {
            saved->id = id;
            saved->world = eng_entity_at(engine, index)->world;
            saved->min = hmin;
            saved->max = hmax;
        }
        int32_t obs_idx = eng_map_get(&cm->obstacle_map, id);
        if (obs_idx >= 0 && (size_t)obs_idx < cm->obstacles.count && obstacles[obs_idx].moving) {
            if (eng_entity_at(engine, index)->entity_flags & CK_3DENTITY_HIERARCHICALOBSTACLE) {
                obstacles[obs_idx].min = hmin;
                obstacles[obs_idx].max = hmax;
            } else {
                eng_collision_bounding_box(engine, index, &obstacles[obs_idx].min, &obstacles[obs_idx].max);
            }
        }
    }
}

/* OnCKReset: the moving obstacles keep their last frame's matrix */
static void cm_reset(nmo_engine_t *engine, void *state)
{
    cm_refresh_attr_ids(engine, (collision_manager_t *)state);
    int32_t moving = eng_collision_moving_attribute(engine);
    eng_attr_iter_t it = eng_attr_iter_init(engine);
    for (const eng_attribute_t *attribute; moving >= 0 && (attribute = eng_attr_iter_next(&it)) != NULL;) {
        int32_t index = attribute->type == moving ? eng_entity_index(engine, attribute->object) : -1;
        if (index >= 0) {
            eng_entity_at(engine, index)->entity_flags |= CK_3DENTITY_UPDATELASTFRAME;
            eng_entity_note_last_frame(engine, index);
        }
    }
}

/* SeekMovingMatrix: the saved moving obstacle; NULL when it is none */
static const saved_moving_t *cm_saved(const collision_manager_t *cm, nmo_object_id_t id)
{
    for (size_t i = 0; i < cm->movings.count; i++) {
        if (NMO_ARRAY_DATA(saved_moving_t, &cm->movings)[i].id == id) {
            return &NMO_ARRAY_DATA(saved_moving_t, &cm->movings)[i];
        }
    }
    return NULL;
}

/* UpdateEndMovings: the moving obstacles' bounds grown by their boxes now */
static void cm_update_end_movings(nmo_engine_t *engine, collision_manager_t *cm)
{
    for (size_t i = 0; i < cm->obstacles.count; i++) {
        obstacle_t *o = &NMO_ARRAY_DATA(obstacle_t, &cm->obstacles)[i];
        int32_t index = eng_entity_index(engine, o->id);
        if (!o->moving || index < 0) {
            continue;
        }
        eng_vector_t min, max;
        obstacle_box(engine, index, &min, &max);
        o->min = v3(fminf(o->min.x, min.x), fminf(o->min.y, min.y), fminf(o->min.z, min.z));
        o->max = v3(fmaxf(o->max.x, max.x), fmaxf(o->max.y, max.y), fmaxf(o->max.z, max.z));
    }
}

/* FindOverlapping: the obstacles (but `self`) whose bounds meet the box, in the list's order */
static size_t cm_overlapping(nmo_engine_t *engine, collision_manager_t *cm, nmo_object_id_t self,
                             eng_vector_t min, eng_vector_t max, nmo_object_id_t **out)
{
    *out = (nmo_object_id_t *)eng_storage_calloc(engine->host_allocator, cm->obstacles.count + 1,
                                                 sizeof(nmo_object_id_t));
    size_t count = 0;
    for (size_t i = 0; *out != NULL && i < cm->obstacles.count; i++) {
        const obstacle_t *o = &NMO_ARRAY_DATA(obstacle_t, &cm->obstacles)[i];
        if (o->id != self && eng_entity_index(engine, o->id) >= 0 &&
            eng_collision_boxes_meet(min, max, o->min, o->max)) {
            (*out)[count++] = o->id;
        }
    }
    return count;
}

/* The center and half largest size of an entity's hierarchy box (world, or with `local` its own space) */
static float hierarchy_sphere(nmo_engine_t *engine, int32_t index, bool local, eng_vector_t *center)
{
    eng_vector_t min, max;
    bool valid = local ? eng_collision_local_hierarchical_box(engine, index, &min, &max)
                       : eng_entity_hierarchical_box(engine, index, &min, &max);
    if (!valid) {
        min = max = local ? v3(0.0f, 0.0f, 0.0f) : eng_entity_position(engine, index, -1);
    }
    *center = v3((max.x + min.x) * 0.5f, (max.y + min.y) * 0.5f, (max.z + min.z) * 0.5f);
    return fmaxf(fmaxf(max.x - min.x, max.y - min.y), max.z - min.z) * 0.5f;
}

/* The DLL's filter: the fixed obstacles whose hierarchy box's center is farther from the line the
   entity's moved along (start to now, the direction not normalized) than both half sizes */
static size_t cm_filter(nmo_engine_t *engine, const collision_manager_t *cm, int32_t entity,
                        nmo_object_id_t *ids, size_t count)
{
    eng_vector_t now, start, local;
    float radius = hierarchy_sphere(engine, entity, false, &now);
    const saved_moving_t *saved = cm_saved(cm, eng_entity_at(engine, entity)->id);
    if (saved == NULL) {
        start = now;
    } else {
        hierarchy_sphere(engine, entity, true, &local);
        eng_vector_transform(&start, &saved->world, &local);
    }
    eng_vector_t dir = vsub(now, start);
    int32_t moving = eng_collision_moving_attribute(engine);
    for (size_t i = 0; i < count;) {
        int32_t index = eng_entity_index(engine, ids[i]);
        eng_vector_t center = {0.0f, 0.0f, 0.0f};
        float r = index >= 0 ? hierarchy_sphere(engine, index, false, &center) : 0.0f;
        float d2 = 0.0f;
        if (!has_attribute(engine, ids[i], moving)) {
            eng_vector_t d = vsub(center, start);
            float t = dir.z * d.z + d.y * dir.y + d.x * dir.x;
            d2 = d.z * d.z + d.y * d.y + d.x * d.x - t * t;
        }
        if (d2 <= (r + radius) * (r + radius)) {
            i++;
        } else {
            memmove(&ids[i], &ids[i + 1], (count - i - 1) * sizeof(nmo_object_id_t));
            count--;
        }
    }
    return count;
}

/* The box BoxBoxIntersection takes for an entity: a character's root body part's hierarchy, else its
   own or its hierarchy's; local (with the matrix) or world */

/* VxOBB::Create: a box through a matrix */

/* An axis-aligned box as an OBB, for VxIntersect::AABBOBB */

/* CollisionManager::BoxBoxIntersection: world boxes compared aligned, local ones through their matrices */

/* IsInCollision: box against box, faces against faces, or the box one's local box against the other's faces
 */
static bool cm_in_collision(nmo_engine_t *engine, collision_manager_t *cm, int32_t e1, int32_t p1, int32_t e2,
                            int32_t p2)
{
    switch (p1 | p2) {
    case CKCOLLISION_BOX:
        return eng_collision_manager_boxes(engine, e1, false, false, e2, false, false);
    case CKCOLLISION_FACE:
        return eng_collision_face_face_intersection(engine, e1, e2, &cm->touching_face, &cm->touched_face);
    case CKCOLLISION_BOX | CKCOLLISION_FACE:
        return (p1 & CKCOLLISION_BOX) ? eng_collision_box_face_intersection(engine, e1, false, true, e2)
                                      : eng_collision_box_face_intersection(engine, e2, false, true, e1);
    default:
        return false;
    }
}

/* The root to test of an entity: a character's root body part */
static int32_t collision_root(nmo_engine_t *engine, int32_t index)
{
    nmo_object_id_t id = eng_entity_at(engine, index)->id;
    return nmo_world_class(engine->world, id) == NMO_CID_CHARACTER
               ? eng_entity_index(engine, nmo_engine_character_root(engine, id))
               : index;
}

/* IsInCollisionWithHierarchy: the first entity of `e2`'s hierarchy (depth first) `e1` collides with; -1 for
 * none */
static int32_t cm_with_hierarchy(nmo_engine_t *engine, collision_manager_t *cm, int32_t e1, int32_t p1,
                                 int32_t e2, int32_t p2)
{
    e2 = collision_root(engine, e2);
    if (e2 < 0 || !eng_collision_manager_boxes(engine, e1, false, false, e2, true, false)) {
        return -1;
    }
    if (cm_in_collision(engine, cm, e1, p1, e2, p2)) {
        return e2;
    }
    for (int32_t child = eng_entity_at(engine, e2)->first_child; child >= 0;
         child = eng_entity_at(engine, child)->next_sibling) {
        int32_t hit = cm_with_hierarchy(engine, cm, e1, p1, child, p2);
        if (hit >= 0) {
            return hit;
        }
    }
    return -1;
}

/* IsHierarchyInCollisionWithHierarchy: the parts of each hierarchy that collide */
static bool cm_hierarchies(nmo_engine_t *engine, collision_manager_t *cm, int32_t e1, int32_t p1, int32_t e2,
                           int32_t p2, int32_t *sub1, int32_t *sub2)
{
    e1 = collision_root(engine, e1);
    e2 = e1 >= 0 ? collision_root(engine, e2) : -1;
    if (e2 < 0 || !eng_collision_manager_boxes(engine, e1, true, false, e2, true, false)) {
        return false;
    }
    int32_t hit = cm_with_hierarchy(engine, cm, e1, p1, e2, p2);
    if (hit >= 0) {
        *sub1 = e1;
        *sub2 = hit;
        return true;
    }
    for (int32_t child = eng_entity_at(engine, e1)->first_child; child >= 0;
         child = eng_entity_at(engine, child)->next_sibling) {
        if (cm_hierarchies(engine, cm, child, p1, e2, p2, sub1, sub2)) {
            return true;
        }
    }
    return false;
}

/* GetNearestVertex: the vertex of the entity's mesh nearest a world position; -1 without one */

/*
 * FillImpactStructure, the DLL's: the vertices nearest the other side's
 * center, the faces the face test met, the touching vertex projected on the
 * touched face for the point, that face's normal. As in the DLL, the Object
 * Part is only given when the Touched Sub Obstacle is not asked for.
 */
static void cm_fill_impact(nmo_engine_t *engine, const collision_manager_t *cm, uint32_t flags,
                           nmo_engine_collision_impact_t *imp, int32_t ent, int32_t sub, int32_t ob,
                           int32_t subob, const eng_matrix_t *replacement)
{
    imp->entity = eng_entity_at(engine, ent)->id;
    imp->obstacle = eng_entity_at(engine, ob)->id;
    if (flags & SUBOBSTACLETOUCHED) {
        imp->sub_obstacle = subob >= 0 ? eng_entity_at(engine, subob)->id : 0;
    } else if (flags & OWNERENTITY) {
        imp->owner = sub >= 0 ? eng_entity_at(engine, sub)->id : 0;
    }
    int32_t obstacle = subob >= 0 ? subob : ob, entity = sub >= 0 ? sub : ent;
    eng_vector_t center;
    if (flags & TOUCHEDVERTEX) {
        eng_entity_bary_center(engine, entity, &center);
        imp->touched_vertex = eng_collision_nearest_vertex(engine, obstacle, center);
    }
    if (flags & (TOUCHINGVERTEX | IMPACTPOINT)) {
        eng_entity_bary_center(engine, obstacle, &center);
        imp->touching_vertex = eng_collision_nearest_vertex(engine, entity, center);
    }
    if (flags & (TOUCHEDFACE | IMPACTPOINT | IMPACTNORMAL)) {
        imp->touched_face = cm->touched_face;
    }
    if (flags & TOUCHINGFACE) {
        imp->touching_face = cm->touching_face;
    }
    entity_faces_t of, ef;
    bool has_of = eng_collision_entity_faces(engine, eng_entity_at(engine, obstacle)->id, &of) &&
                  of.vertices != of.sprite;
    bool has_ef =
        eng_collision_entity_faces(engine, eng_entity_at(engine, entity)->id, &ef) && ef.vertices != ef.sprite;
    if ((flags & IMPACTPOINT) && imp->touched_face >= 0 && imp->touching_vertex >= 0 && has_of && has_ef &&
        imp->touched_face < of.face_count) {
        eng_vector_t world, pos, vertex = eng_collision_face_vertex(&ef, imp->touching_vertex);
        eng_entity_transform(engine, entity, &world, &vertex, -1);
        eng_entity_inverse_transform(engine, obstacle, &pos, &world, -1);
        eng_vector_t n = eng_collision_face_normal(&of, imp->touched_face);
        eng_vector_normalize(&n);
        eng_vector_t a = eng_collision_face_vertex(&of, of.indices[imp->touched_face * 3]);
        float d = n.z * (pos.z - a.z) + n.y * (pos.y - a.y) + (pos.x - a.x) * n.x;
        eng_vector_t local = v3(pos.x - n.x * d, pos.y - n.y * d, pos.z - n.z * d);
        eng_entity_transform(engine, obstacle, &imp->point, &local, -1);
    }
    if ((flags & IMPACTNORMAL) && imp->touched_face >= 0 && has_of && imp->touched_face < of.face_count) {
        eng_vector_t n = eng_collision_face_normal(&of, imp->touched_face);
        eng_entity_transform_vector(engine, obstacle, &imp->normal, &n, -1, false);
        eng_vector_normalize(&imp->normal);
    }
    if (flags & IMPACTWORLDMATRIX) {
        imp->matrix = *replacement;
    }
}

/* The test of the entity against an obstacle, by their hierarchical flags */
static bool cm_test(nmo_engine_t *engine, collision_manager_t *cm, int32_t ent, int32_t enttype, int32_t ob,
                    int32_t colltype, int32_t *sub, int32_t *subob)
{
    bool ent_hierarchy = (eng_entity_at(engine, ent)->entity_flags & CK_3DENTITY_HIERARCHICALOBSTACLE) != 0;
    bool ob_hierarchy = (eng_entity_at(engine, ob)->entity_flags & CK_3DENTITY_HIERARCHICALOBSTACLE) != 0;
    if (ent_hierarchy && ob_hierarchy) {
        return cm_hierarchies(engine, cm, ent, enttype, ob, colltype, sub, subob);
    }
    if (ent_hierarchy) {
        *sub =
            cm_with_hierarchy(engine, cm, ob, colltype, ent, enttype); /* on a character's root body part */
        return *sub >= 0;
    }
    if (ob_hierarchy) {
        *subob = cm_with_hierarchy(engine, cm, ent, enttype, ob, colltype);
        return *subob >= 0;
    }
    return cm_in_collision(engine, cm, ent, enttype, ob, colltype);
}

static void set_world(nmo_engine_t *engine, int32_t index, const eng_matrix_t *m)
{
    eng_entity_set_world_matrix(engine, index, m, false);
}

static void interpolate(float step, const eng_matrix_t *a, const eng_matrix_t *c, eng_matrix_t *out)
{
    nmo_matrix_interpolate(out, a, c, step);
}

/* A character's active animation set back one frame, as when it touched an obstacle */
static void rewind_character(nmo_engine_t *engine, nmo_object_id_t character)
{
    if (nmo_world_class(engine->world, character) != NMO_CID_CHARACTER ||
        !eng_character_automatic(engine, character)) {
        return;
    }
    nmo_object_id_t animation = eng_character_active_animation(engine, character);
    float step = 0.0f;
    if (animation == 0 || !eng_animation_current_step(engine, animation, &step)) {
        return;
    }
    const nmo_animation_state_t *state = eng_animation_playback_state(engine, animation);
    if (state != NULL && (state->flags & CKANIMATION_LINKTOFRAMERATE)) {
        float frame = 0.0f;
        eng_animation_next_frame(engine, animation, -engine->delta, &frame);
        eng_animation_set_frame(engine, animation, frame);
        eng_keyed_animation_center(engine, animation, frame);
        eng_animation_set_current_step(engine, animation, step);
    } else {
        eng_animation_set_step(engine, animation, step - 1.0f);
        eng_keyed_animation_center(engine, animation, step);
    }
}

/*
 * DetectCollision: the entity (an obstacle, or any entity against them) is
 * tested against the obstacles its bounds meet, moved from where it was
 * last frame in Detection Tests + 1 steps (moving obstacles too); at the
 * first one touched, the safe place is looked for in Safe Position Tests
 * halvings, and the impact filled. The entity ends where it was.
 */
static bool cm_detect(nmo_engine_t *engine, int32_t ent, int32_t precision, int32_t replacing,
                      int32_t detecting, uint32_t flags, nmo_engine_collision_impact_t *imp)
{
    collision_manager_t *cm = eng_collision_manager(engine);
    if (cm == NULL) {
        return false;
    }
    cm_sync(engine, cm);
    detecting = detecting < 0 ? 0 : detecting;
    replacing = replacing < 0 ? 0 : replacing;
    cm_update_end_movings(engine, cm);
    nmo_object_id_t id = eng_entity_at(engine, ent)->id;
    eng_matrix_t start, end = eng_entity_at(engine, ent)->world;
    int32_t enttype = CKCOLLISION_BOX, enthierarchy = 0;
    nmo_object_id_t *candidates = NULL;
    size_t count = 0;
    if (read_obstacle(engine, id, &enttype, &enthierarchy)) {
        const saved_moving_t *saved = cm_saved(cm, id);
        start = saved != NULL ? saved->world : end;
        const obstacle_t *self = NULL;
        for (size_t i = 0; i < cm->obstacles.count && self == NULL; i++) {
            self = NMO_ARRAY_DATA(obstacle_t, &cm->obstacles)[i].id == id ? &NMO_ARRAY_DATA(obstacle_t, &cm->obstacles)[i] : NULL;
        }
        if (self != NULL) {
            count = cm_overlapping(engine, cm, id, self->min, self->max, &candidates);
        }
    } else {
        enttype = CKCOLLISION_BOX;
        eng_vector_t min, max;
        eng_collision_bounding_box(engine, ent, &min, &max);
        if (eng_entity_at(engine, ent)->entity_flags & CK_3DENTITY_UPDATELASTFRAME) {
            start = *eng_entity_last_frame_matrix(engine, ent);
            eng_vector_t lmin, lmax, omin, omax;
            eng_collision_local_bounding_box(engine, ent, &lmin, &lmax);
            eng_collision_box_transform_from(&omin, &omax, lmin, lmax, &start);
            min = v3(fminf(min.x, omin.x), fminf(min.y, omin.y), fminf(min.z, omin.z));
            max = v3(fmaxf(max.x, omax.x), fmaxf(max.y, omax.y), fmaxf(max.z, omax.z));
        } else {
            start = end;
        }
        count = cm_overlapping(engine, cm, 0, min, max, &candidates);
    }
    if (precision != 0) {
        enttype = precision;
    }
    if (count == 0) {
        eng_storage_free(engine->host_allocator, candidates);
        return false;
    }
    count = cm_filter(engine, cm, ent, candidates, count);
    cm->touched_face = cm->touching_face = -1;
    int32_t sub = -1, moving = eng_collision_moving_attribute(engine);
    for (size_t i = 0; i < count; i++) {
        int32_t ob = eng_entity_index(engine, candidates[i]);
        if (ob < 0) {
            continue;
        }
        int32_t subob = -1, colltype = CKCOLLISION_BOX, obhierarchy = 0;
        bool obmoving = has_attribute(engine, candidates[i], moving);
        eng_matrix_t ob_start, ob_end = eng_entity_at(engine, ob)->world, current = start, ob_current = ob_end;
        if (obmoving) {
            const saved_moving_t *saved = cm_saved(cm, candidates[i]);
            ob_start = saved != NULL ? saved->world : ob_end;
        }
        float step = 1.0f / (float)(detecting + 1), slerp = 0.0f;
        eng_matrix_t safe = start;
        bool collision = false;
        for (int32_t k = detecting + 1; k > 0; k--) {
            slerp += step;
            read_obstacle(engine, candidates[i], &colltype, &obhierarchy);
            if (precision != 0) {
                colltype = precision;
            }
            interpolate(slerp, &start, &end, &current);
            set_world(engine, ent, &current);
            if (obmoving) {
                interpolate(slerp, &ob_start, &ob_end, &ob_current);
                set_world(engine, ob, &ob_current);
            }
            collision = cm_test(engine, cm, ent, enttype, ob, colltype, &sub, &subob);
            if (collision) {
                break;
            }
            safe = current;
        }
        if (!collision) {
            if (obmoving) {
                set_world(engine, ob, &ob_end);
            }
            continue;
        }
        rewind_character(engine, id);
        float back = 1.0f, back_step = 0.5f;
        eng_matrix_t replacement = safe, temp, ob_temp;
        for (int32_t k = replacing; k > 0; k--) {
            back = collision ? back - back_step : back + back_step;
            interpolate(back, &start, &current, &temp);
            set_world(engine, ent, &temp);
            if (obmoving) {
                interpolate(back, &ob_start, &ob_current, &ob_temp);
                set_world(engine, ob, &ob_temp);
            }
            collision = cm_test(engine, cm, ent, enttype, ob, colltype, &sub, &subob);
            back_step *= 0.5f;
            if (!collision) {
                replacement = temp;
            }
        }
        if (collision) {
            replacement = safe;
        }
        if (imp != NULL) {
            cm_fill_impact(engine, cm, flags, imp, ent, sub, ob, subob, &replacement);
        }
        set_world(engine, ent, &end);
        if (obmoving) {
            set_world(engine, ob, &ob_end);
        }
        eng_storage_free(engine->host_allocator, candidates);
        return true;
    }
    set_world(engine, ent, &end);
    eng_storage_free(engine->host_allocator, candidates);
    return false;
}

static void cm_set_moving(nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t moving = eng_collision_moving_attribute(engine), fixed = eng_collision_fixed_attribute(engine);
    if (moving < 0 || eng_attribute_find(engine, id, moving) != NULL) {
        return;
    }
    if (fixed >= 0) {
        nmo_engine_object_remove_attribute(engine, id, fixed);
    }
    nmo_engine_object_set_attribute(engine, id, moving);
    collision_manager_t *cm = eng_collision_manager(engine);
    if (cm != NULL && cm->launched) {
        cm_sync(engine, cm);
    }
}

static eng_vector_t estimated_velocity(nmo_engine_t *engine, nmo_object_id_t character, float delta)
{
    nmo_object_id_t active = eng_character_active_animation(engine, character);
    if (active == 0 || nmo_world_class(engine->world, active) != NMO_CID_KEYEDANIMATION) {
        return v3(0.0f, 0.0f, 0.0f);
    }
    nmo_object_id_t root =
        eng_keyed_animation_part(engine, active, nmo_engine_character_root(engine, character));
    float frame = 0.0f, next = 0.0f;
    nmo_vector_t p1 = {0, 0, 0}, p2 = {0, 0, 0};
    if (root == 0 || !eng_animation_frame(engine, active, &frame) ||
        !eng_animation_next_frame(engine, active, delta, &next)) {
        return v3(0.0f, 0.0f, 0.0f);
    }
    eng_animation_position(engine, root, frame, &p1);
    eng_animation_position(engine, root, next, &p2);
    return v3(p2.x - p1.x, p2.y - p1.y, p2.z - p1.z);
}

/* A bound on an axis of the pair finder: its object (in the list) and whether it opens it */
typedef struct sweep_bound {
    float value;
    int32_t object;
    bool opening;
} sweep_bound_t;

static int compare_bounds(const void *a, const void *b)
{
    const sweep_bound_t *x = (const sweep_bound_t *)a, *y = (const sweep_bound_t *)b;
    if (x->value != y->value) {
        return x->value < y->value ? -1 : 1;
    }
    /* the list's order for ties (the DLL keeps the order its sorts left) */
    int64_t kx = (int64_t)x->object * 2 + (x->opening ? 0 : 1),
            ky = (int64_t)y->object * 2 + (y->opening ? 0 : 1);
    return kx < ky ? -1 : kx > ky ? 1 : 0;
}

/*
 * The DLL's FindOverlapping for every pair: the bounds swept along X then
 * Y, each closing one marking the objects still open with it; along Z a
 * closing one gives a pair with each object open, marked on both axes, in
 * the order they opened.
 */
static size_t cm_pairs(nmo_engine_t *engine, collision_manager_t *cm, nmo_object_id_t **out)
{
    size_t n = cm->obstacles.count;
    *out = NULL;
    uint8_t *marks = (uint8_t *)eng_storage_calloc(engine->host_allocator, n * n + 1, 1);
    sweep_bound_t *bounds =
        (sweep_bound_t *)eng_storage_calloc(engine->host_allocator, 2 * n + 1, sizeof(sweep_bound_t));
    int32_t *open = (int32_t *)eng_storage_calloc(engine->host_allocator, n + 1, sizeof(int32_t));
    nmo_object_id_t *pairs =
        (nmo_object_id_t *)eng_storage_calloc(engine->host_allocator, (n * n + 1) * 2, sizeof(nmo_object_id_t));
    size_t count = 0;
    for (int axis = 0; marks != NULL && bounds != NULL && open != NULL && pairs != NULL && axis < 3; axis++) {
        for (size_t i = 0; i < n; i++) {
            const obstacle_t *o = &NMO_ARRAY_DATA(obstacle_t, &cm->obstacles)[i];
            bounds[2 * i] = (sweep_bound_t){eng_collision_vector_component(&o->min, axis), (int32_t)i, true};
            bounds[2 * i + 1] =
                (sweep_bound_t){eng_collision_vector_component(&o->max, axis), (int32_t)i, false};
        }
        qsort(bounds, 2 * n, sizeof(sweep_bound_t), compare_bounds);
        size_t opened = 0;
        for (size_t k = 0; k < 2 * n; k++) {
            int32_t self = bounds[k].object;
            if (bounds[k].opening) {
                open[opened++] = self;
                continue;
            }
            for (size_t j = 0; j < opened; j++) {
                if (open[j] == self) {
                    memmove(&open[j], &open[j + 1], (opened - j - 1) * sizeof(int32_t));
                    opened--;
                    break;
                }
            }
            for (size_t j = 0; j < opened; j++) {
                int32_t other = open[j];
                if (axis < 2) {
                    marks[(size_t)other * n + (size_t)self] |= (uint8_t)(1 << axis);
                    marks[(size_t)self * n + (size_t)other] |= (uint8_t)(1 << axis);
                } else if (marks[(size_t)other * n + (size_t)self] == 3 &&
                           eng_entity_index(engine, NMO_ARRAY_DATA(obstacle_t, &cm->obstacles)[self].id) >= 0 &&
                           eng_entity_index(engine, NMO_ARRAY_DATA(obstacle_t, &cm->obstacles)[other].id) >= 0) {
                    pairs[count * 2] = NMO_ARRAY_DATA(obstacle_t, &cm->obstacles)[self].id;
                    pairs[count * 2 + 1] = NMO_ARRAY_DATA(obstacle_t, &cm->obstacles)[other].id;
                    count++;
                }
            }
        }
    }
    eng_storage_free(engine->host_allocator, marks);
    eng_storage_free(engine->host_allocator, bounds);
    eng_storage_free(engine->host_allocator, open);
    *out = pairs;
    return count;
}

/* TestPair: the two obstacles by their attributes (or both at the precision given, without hierarchy) */
static bool cm_test_pair(nmo_engine_t *engine, collision_manager_t *cm, int32_t precision, int32_t e1,
                         int32_t e2, uint32_t flags, nmo_engine_collision_impact_t *imp)
{
    int32_t p1 = precision, p2 = precision, h1 = 0, h2 = 0, sub1 = -1, sub2 = -1;
    if (precision == 0) {
        read_obstacle(engine, eng_entity_at(engine, e1)->id, &p1, &h1);
        read_obstacle(engine, eng_entity_at(engine, e2)->id, &p2, &h2);
    }
    bool collide;
    if (h1 && h2) {
        collide = cm_hierarchies(engine, cm, e1, p1, e2, p2, &sub1, &sub2);
    } else if (h1) {
        sub1 = cm_with_hierarchy(engine, cm, e2, p2, e1, p1);
        collide = sub1 >= 0;
    } else if (h2) {
        sub2 = cm_with_hierarchy(engine, cm, e1, p1, e2, p2);
        collide = sub2 >= 0;
    } else {
        collide = cm_in_collision(engine, cm, e1, p1, e2, p2);
    }
    eng_matrix_t identity;
    eng_matrix_identity(&identity);
    cm_fill_impact(engine, cm, flags, imp, e1, sub1, e2, sub2, &identity);
    return collide;
}

/*
 * The DLL's DetectCollision of every pair of obstacles: the impacts of the
 * pairs colliding, in the array; as in the DLL, each pair's two objects are
 * also written over the Object Part and Touched Obstacle of the entry of
 * its rank, colliding or not.
 */
static void cm_detect_pairs(nmo_engine_t *engine, collision_manager_t *cm, int32_t precision, uint32_t flags)
{
    cm_sync(engine, cm);
    cm->impact_count = 0;
    cm_update_end_movings(engine, cm);
    nmo_object_id_t *pairs = NULL;
    size_t count = cm_pairs(engine, cm, &pairs);
    if (!pairs || !eng_storage_reserve(engine->world_allocator, (void **)&cm->impacts, &cm->impact_capacity,
                                       count + 1, sizeof(*cm->impacts))) {
        eng_storage_free(engine->host_allocator, pairs);
        return;
    }
    nmo_engine_collision_impact_t *impacts = cm->impacts;
    memset(impacts, 0, (count + 1) * sizeof(nmo_engine_collision_impact_t));
    for (size_t i = 0; i < count; i++) {
        int32_t e1 = eng_entity_index(engine, pairs[i * 2]), e2 = eng_entity_index(engine, pairs[i * 2 + 1]);
        if (cm_test_pair(engine, cm, precision, e1, e2, flags, &impacts[cm->impact_count])) {
            cm->impact_count++;
        }
        impacts[i].owner = pairs[i * 2];
        impacts[i].obstacle = pairs[i * 2 + 1];
    }
    eng_storage_free(engine->host_allocator, pairs);
}

nmo_status_t nmo_engine_collision_register(nmo_engine_t *engine)
{
    return eng_add_manager(engine, &collision_manager_desc, NULL);
}

bool nmo_engine_collision_available(nmo_engine_t *engine)
{
    return eng_collision_manager(engine) != NULL;
}

void nmo_engine_collision_add_obstacle(nmo_engine_t *engine, nmo_object_id_t id, bool moving,
                                       int32_t precision, int32_t hierarchy)
{
    if (engine != NULL) {
        cm_add_obstacle(engine, id, moving, precision, hierarchy);
    }
}

void nmo_engine_collision_declare_obstacles(nmo_engine_t *engine, const char *key, bool moving,
                                            int32_t precision, int32_t hierarchy)
{
    if (engine == NULL || key == NULL) {
        return;
    }
    for (size_t i = 0; i < eng_entity_count(engine); i++) {
        const eng_entity_t *entity = eng_entity_at(engine, i);
        const char *name = entity->destroyed ? NULL : nmo_engine_object_name(engine, entity->id);
        if (name != NULL && strstr(name, key) != NULL) {
            cm_add_obstacle(engine, entity->id, moving, precision, hierarchy);
        }
    }
}

bool nmo_engine_collision_mark_moving(nmo_engine_t *engine, nmo_object_id_t id, bool character)
{
    if (engine == NULL) {
        return false;
    }
    cm_set_moving(engine, id);
    if (!character) {
        return true;
    }
    eng_attribute_t *attribute = eng_attribute_find(engine, id, eng_collision_moving_attribute(engine));
    if (attribute == NULL) {
        return false;
    }
    if (attribute->has_value) {
        int32_t precision = CKCOLLISION_FACE, hierarchy = 1;
        read_obstacle(engine, id, &precision, &hierarchy);
        if (attribute->fields == NULL) {
            attribute->fields = eng_storage_calloc(engine->world_allocator, 2, sizeof(*attribute->fields));
            attribute->field_count = attribute->fields != NULL ? 2 : 0;
        }
        if (attribute->field_count >= 2) {
            attribute->fields[0] = precision;
            attribute->fields[1] = 1;
        }
    }
    return true;
}

bool nmo_engine_collision_detect(nmo_engine_t *engine, nmo_object_id_t id, int32_t precision,
                                 int32_t detecting, int32_t replacing, uint32_t fields,
                                 nmo_engine_collision_impact_t *impact)
{
    int32_t entity = engine != NULL ? eng_entity_index(engine, id) : -1;
    if (impact != NULL) {
        *impact = (nmo_engine_collision_impact_t){0};
    }
    return entity >= 0 && cm_detect(engine, entity, precision, replacing, detecting, fields, impact);
}

bool nmo_engine_collision_prevent(nmo_engine_t *engine, nmo_object_id_t id, int32_t precision,
                                  int32_t detecting, int32_t replacing)
{
    nmo_engine_collision_impact_t impact;
    if (!nmo_engine_collision_detect(engine, id, precision, detecting, replacing, IMPACTWORLDMATRIX,
                                     &impact)) {
        return false;
    }
    set_world(engine, eng_entity_index(engine, id), &impact.matrix);
    return true;
}

bool nmo_engine_collision_prevent_character(nmo_engine_t *engine, nmo_object_id_t id, int32_t precision,
                                            int32_t detecting, int32_t replacing, float delta,
                                            nmo_engine_collision_impact_t *impact)
{
    uint32_t fields = IMPACTWORLDMATRIX | OWNERENTITY | OBSTACLETOUCHED | SUBOBSTACLETOUCHED | IMPACTNORMAL;
    if (impact == NULL ||
        !nmo_engine_collision_detect(engine, id, precision, detecting, replacing, fields, impact)) {
        return false;
    }
    int32_t entity = eng_entity_index(engine, id);
    /* "avoid hooking", an input the prototype does not have: on */
    eng_vector_t local = estimated_velocity(engine, id, delta), velocity;
    eng_entity_transform_vector(engine, entity, &velocity, &local, -1, false);
    int32_t ob =
        eng_entity_index(engine, impact->sub_obstacle != 0 ? impact->sub_obstacle : impact->obstacle);
    if (ob >= 0) {
        eng_vector_t pos = eng_entity_position(engine, entity, -1), center, lpos, min, max;
        eng_entity_bary_center(engine, ob, &center);
        pos.y = center.y;
        eng_entity_inverse_transform(engine, ob, &lpos, &pos, -1);
        eng_collision_local_bounding_box(engine, ob, &min, &max);
        const float v[3] = {lpos.x - (min.x + max.x) * 0.5f, lpos.y - (min.y + max.y) * 0.5f,
                            lpos.z - (min.z + max.z) * 0.5f};
        const float half[3] = {(max.x - min.x) * 0.5f, (max.y - min.y) * 0.5f, (max.z - min.z) * 0.5f};
        float n[3] = {0.0f, 0.0f, 0.0f};
        for (int i = 0; i < 3; i++) {
            if (fabsf(v[i]) > half[i]) {
                n[i] += v[i] > 0.0f ? 1.0f : -1.0f;
            }
        }
        eng_vector_t normal = v3(n[0], n[1], n[2]), world;
        eng_entity_transform_vector(engine, ob, &world, &normal, -1, false);
        eng_vector_normalize(&world);
        if (world.z * velocity.z + world.y * velocity.y + world.x * velocity.x <= 0.0f) {
            set_world(engine, entity, &impact->matrix);
        }
    }
    return true;
}

void nmo_engine_collision_find_pairs(nmo_engine_t *engine, int32_t precision, uint32_t fields)
{
    collision_manager_t *cm = eng_collision_manager(engine);
    if (cm != NULL) {
        cm_detect_pairs(engine, cm, precision, fields);
    }
}

bool nmo_engine_collision_pair(nmo_engine_t *engine, int32_t index, nmo_engine_collision_impact_t *impact)
{
    const collision_manager_t *cm = eng_collision_manager(engine);
    if (cm == NULL || impact == NULL || index < 0 || (size_t)index >= cm->impact_count) {
        return false;
    }
    *impact = cm->impacts[index];
    return true;
}

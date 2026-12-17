/**
 * @file physics_internal.h
 * @brief Internal helpers shared across the physics runtime translation units.
 */

#ifndef ENG_MOTION_PHYSICS_PHYSICS_INTERNAL_H
#define ENG_MOTION_PHYSICS_PHYSICS_INTERNAL_H

#include "runtime.h"
#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_block.h"

#include "format/nmo_object.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_type_query.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static inline eng_physics_t *eng_physics_of(const nmo_engine_t *engine)
{
    return (eng_physics_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_PHYSICS);
}

static inline const nmo_engine_physics_provider_t *eng_physics_provider_of(const nmo_engine_t *engine)
{
    const eng_physics_t *physics = eng_physics_of(engine);
    return physics && physics->provider.installed ? &physics->provider.callbacks : NULL;
}

static inline bool eng_physics_busy(const eng_physics_t *physics)
{
    return physics->active_call != NULL || physics->simulating || physics->releasing ||
           physics->inspecting_calls != 0 || physics->provider_callbacks != 0;
}

static inline int32_t eng_physics_object_index(const nmo_engine_t *engine, nmo_object_id_t entity)
{
    const eng_physics_t *physics = eng_physics_of(engine);
    const eng_physics_object_t *objects = NMO_ARRAY_DATA(eng_physics_object_t, &physics->objects);
    if (!entity) return -1;
    for (uint8_t bucket = (uint8_t)entity; physics->body_index[bucket]; ++bucket) {
        unsigned i = physics->body_index[bucket] - 1u;
        if (objects[i].desc.entity == entity) return (int32_t)i;
    }
    for (size_t i = 128; i < physics->objects.count; i++) {
        if (objects[i].desc.entity == entity) {
            return (int32_t)i;
        }
    }
    return -1;
}

static inline int32_t eng_physics_live_object(const nmo_engine_t *engine, nmo_object_id_t entity)
{
    int32_t index = eng_physics_object_index(engine, entity);
    return index >= 0 && !NMO_ARRAY_DATA(eng_physics_object_t, &eng_physics_of(engine)->objects)[index].retiring
        ? index : -1;
}

static inline void eng_physics_reset_profiler(eng_physics_t *physics)
{
    physics->has_physics_calls = 0;
    physics->physicalize_calls = 0;
    physics->dephysicalize_calls = 0;
    physics->has_physics_time = 0.0f;
    physics->dephysicalize_time = 0.0f;
}

static inline bool eng_physics_has_surface(const nmo_engine_t *engine, const char *name)
{
#ifdef NMO_COW_ENABLED
    const eng_physics_t *physics = eng_physics_of(engine);
    for (size_t i = 0; i < physics->cached_count; ++i)
        if (!strcmp(physics->cached_names[i], name)) return true;
#endif
    for (size_t i = 0; i < eng_physics_of(engine)->surfaces.count; i++) {
        if (strcmp(eng_blob_resolve(engine, NMO_ARRAY_DATA(eng_blob_h, &eng_physics_of(engine)->surfaces)[i]), name) == 0) {
            return true;
        }
    }
    return false;
}

static inline int32_t eng_physics_entity_of(nmo_engine_t *engine, nmo_object_id_t id)
{
    return id != 0 ? eng_entity_index(engine, id) : -1;
}

static inline eng_vector_t eng_physics_to_world(nmo_engine_t *engine, nmo_object_id_t referential, eng_vector_t p)
{
    int32_t index = eng_physics_entity_of(engine, referential);
    if (index >= 0) {
        eng_vector_t world;
        eng_entity_transform(engine, index, &world, &p, -1);
        return world;
    }
    return p;
}

static inline void eng_physics_set3(float out[3], eng_vector_t v)
{
    out[0] = v.x;
    out[1] = v.y;
    out[2] = v.z;
}

void eng_physics_discard_calls(nmo_engine_t *engine, eng_physics_t *physics);
void eng_physics_clear_calls(nmo_engine_t *engine, eng_physics_t *physics, nmo_object_id_t behavior);
void eng_physics_free_object(nmo_engine_t *engine, eng_physics_object_t *object);
int32_t eng_physics_profiled_object(nmo_engine_t *engine, nmo_object_id_t entity);

void eng_physics_cancel_calls_on(nmo_engine_t *engine, eng_physics_t *physics, nmo_object_id_t entity);
void eng_physics_release_constraint(eng_physics_constraint_t *record,
                                    const nmo_engine_physics_provider_t *provider);
/* Do not keep this borrow across callbacks that can grow the graph. */
static inline int32_t *eng_physics_binding(nmo_engine_block_t *block)
{
    if (!block || !block->engine || (size_t)block->node >= block->engine->nodes.count) return NULL;
    return &NMO_ARRAY_DATA(eng_node_t, &block->engine->nodes)[block->node].physics_binding;
}

void eng_physics_clear_block_constraint(nmo_engine_t *engine, int32_t *slot);
bool eng_physics_call_constraint(nmo_engine_t *engine, eng_physics_call_t *call,
                                 nmo_engine_physics_constraint_kind_t kind);
bool eng_physics_call_wake_up(nmo_engine_t *engine, int32_t node);
void eng_physics_clear_collision_surfaces(nmo_engine_t *engine, eng_physics_t *physics,
                                          const nmo_engine_physics_provider_t *provider);
bool eng_physics_call_delete_surfaces(nmo_engine_t *engine);

void eng_physics_init(nmo_engine_t *engine);
void eng_physics_manager_play(nmo_engine_t *engine, void *state);
void eng_physics_reset_world(nmo_engine_t *engine, eng_physics_world_reset_t mode);
void eng_physics_step(nmo_engine_t *engine);
void eng_physics_retire_physical_object(nmo_engine_t *engine, eng_physics_t *physics, nmo_object_id_t id);

#endif /* ENG_MOTION_PHYSICS_PHYSICS_INTERNAL_H */

/** @file particles_internal.h Runtime emitter data shared by the particle modules. */

#ifndef ENG_SERVICES_PARTICLES_PARTICLES_INTERNAL_H
#define ENG_SERVICES_PARTICLES_PARTICLES_INTERNAL_H

#include "../../engine_internal.h"
#include "../../render/context/context.h"
#include "../../render/view/view.h"
#include "../../objects/mesh/mesh.h"
#include "../../objects/material/material.h"
#include "../../objects/sprite3d/sprite3d.h"
#include "../../objects/texture/texture.h"
#include "../../motion/floor/floor.h"
#include "engine/sdk/nmo_engine_particles.h"
#include "object/builtin/nmo_sprite3d_schemas.h"

#include <string.h>

/* A particle (Particle), in world space */
typedef struct eng_particle {
    /* The non-animated integrator only writes this prefix in place. */
    float pos[3], angle;
    float color[4];
    float size, life;
    float dt;             /* the time it last moved by (m_DeltaTime) */
    float dsize;
    float dir[3], dangle;
    float dcolor[4];
    int32_t frame;
    float frame_time, dframe_time;
    float bounce;         /* m_Bounce: how much a deflector sends it back */
    float weight;         /* m_Weight: how much gravity and tunnels pull it */
    float surface;        /* m_Surface: how much the winds and the atmosphere take it */
} eng_particle_t;

/* A particle system's emitter (ParticleEmitter): its particles, and how they draw */
typedef struct eng_emitter {
    int32_t node;
    nmo_object_id_t entity;
    nmo_object_id_t texture;
    int32_t render_mode;
    int32_t source_blend, dest_blend;
    int32_t frame_count;
    uint32_t random;      /* the emitter's own rand() */
    bool shown;           /* ShowParticles */
    uint64_t updated;     /* the engine frame + 1 it last moved its particles in */
    /* TimePointEmitter: where the entity was at its last emission, and the time since */
    float trail_pos[3];
    float trail_time;
    bool trail_started;
    size_t packed; /* complete four-lane tiles, in particle units */
    nmo_array_t /* eng_particle_t */ particles;
    /* The deflector impacts of its last update (ParticleImpact), and the next one to output */
    nmo_array_t /* nmo_engine_particle_impact_t */ impacts;
    size_t current_impact;
} eng_emitter_t;

typedef struct eng_particles {
    nmo_array_t /* eng_emitter_t */ emitters;
#ifdef NMO_COW_ENABLED
    size_t reserved;
#endif
} eng_particles_t;

const eng_particles_t *eng_particles_state(const nmo_engine_t *engine);
/* The emitter's independent generator. The two unit conversions have distinct rounding. */
static inline int32_t eng_particle_rand_u15(eng_emitter_t *e)
{
    e->random = e->random * 1103515245u + 12345u;
    return (int32_t)((e->random >> 16) & 0x7FFF);
}

static inline float eng_particle_rand01(eng_emitter_t *e)
{
    return (float)eng_particle_rand_u15(e) / 32767.0f;
}

static inline float eng_particle_rand_inv(eng_emitter_t *e)
{
    return (float)eng_particle_rand_u15(e) * 0.000030518499f;
}

static inline float eng_particle_rand(eng_emitter_t *e)
{
    return eng_particle_rand01(e) * 2.0f - 1.0f;
}

void eng_particle_spawn(nmo_engine_t *engine, eng_emitter_t *emitter,
    const nmo_engine_particle_settings_t *settings, nmo_engine_particle_shape_t shape, int32_t limit);
void eng_particle_spawn_trail(nmo_engine_t *engine, eng_emitter_t *emitter,
    const nmo_engine_particle_settings_t *settings, const nmo_engine_particle_emission_t *emission, float delta);
void eng_particle_apply_interactors(nmo_engine_t *engine, eng_emitter_t *emitter, int32_t flags, float delta);
void eng_particle_apply_deflectors(nmo_engine_t *engine, eng_emitter_t *emitter,
    const nmo_engine_particle_settings_t *settings, float delta);
size_t eng_particle_integrate_size_color(eng_particle_t *particles, size_t count, float delta,
                                         float low[4], float high[4]);
const eng_particle_t *eng_particle_read(const eng_emitter_t *e, size_t index, eng_particle_t *scratch);
void eng_particle_evolve(nmo_engine_t *engine, eng_emitter_t *emitter,
    const nmo_engine_particle_settings_t *settings, float delta, bool wave);
void eng_particle_draw(nmo_engine_t *engine, const eng_emitter_t *emitter, const float view[16]);


/* The attribute type of that name; -1 when the documents have none */
static inline int32_t eng_particle_attribute(const nmo_engine_t *engine, const char *name)
{
    for (size_t t = 0; t < engine->attributes.types.count; t++) {
        const eng_attribute_type_t *type = &NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types)[t];
        if (type->present && type->name != NULL && strcmp(type->name, name) == 0) {
            return (int32_t)t;
        }
    }
    return -1;
}

/* A structure attribute's field (its sub-parameter's value) */
static inline void eng_particle_attribute_field(nmo_engine_t *engine, const eng_attribute_t *attribute, uint32_t field, void *out,
                            uint32_t size)
{
    memset(out, 0, size);
    const eng_param_t *value = eng_attribute_read_parameter(engine, attribute);
    if (value != NULL) {
        eng_struct_field_bytes(engine, attribute->object, eng_param_value(engine, value)->data, eng_param_value(engine, value)->size, field, out, size);
    }
}

/* CK3dEntity::GetBoundingBox(FALSE): a meshless entity's is its position */
static inline void eng_particle_world_box(nmo_engine_t *engine, int32_t index, eng_vector_t *min, eng_vector_t *max)
{
    if (!eng_entity_world_box(engine, index, min, max)) {
        *min = *max = eng_entity_position(engine, index, -1);
    }
}

static inline bool eng_particle_boxes_meet(const eng_vector_t *amin, const eng_vector_t *amax, const eng_vector_t *bmin,
                       const eng_vector_t *bmax)
{
    return amin->x <= bmax->x && amax->x >= bmin->x && amin->y <= bmax->y && amax->y >= bmin->y &&
           amin->z <= bmax->z && amax->z >= bmin->z;
}

/* Each object with the interactor's attribute, in the attribute list's order, with its entity */
#define FOR_EACH_INTERACTOR(engine, type, attribute, at)                                                     \
    for (eng_attr_iter_t ait_ = eng_attr_iter_init(engine), *pait_ = &ait_; (type) >= 0 && pait_ != NULL;   \
         pait_ = NULL)                                                                                       \
        for (const eng_attribute_t *attribute; (attribute = eng_attr_iter_next(&ait_)) != NULL;)            \
            for (int32_t at = attribute->type == (type) ? eng_entity_index((engine), attribute->object) : -1; \
                 at >= 0; at = -1)

#endif /* ENG_SERVICES_PARTICLES_PARTICLES_INTERNAL_H */

/** @file nmo_engine_particles.h Particle emitter controls and simulation settings. */

#ifndef NMO_ENGINE_PARTICLES_H
#define NMO_ENGINE_PARTICLES_H

#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_PARTICLES_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_PARTICLES_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

enum nmo_engine_particle_deflectors {
    NMO_ENGINE_PARTICLE_DEFLECT_PLANE = 0x01,
    NMO_ENGINE_PARTICLE_DEFLECT_INFINITE_PLANE = 0x02,
    NMO_ENGINE_PARTICLE_DEFLECT_CYLINDER = 0x04,
    NMO_ENGINE_PARTICLE_DEFLECT_SPHERE = 0x08,
    NMO_ENGINE_PARTICLE_DEFLECT_BOX = 0x10,
    NMO_ENGINE_PARTICLE_DEFLECT_OBJECT = 0x20,
    NMO_ENGINE_PARTICLE_DEFLECT_ALL = 0x3F,
    NMO_ENGINE_PARTICLE_DEFLECT_IMPACTS = 0x40,
    NMO_ENGINE_PARTICLE_DEFLECT_DIE_ON_IMPACT = 0x80,
};

enum nmo_engine_particle_interactors {
    NMO_ENGINE_PARTICLE_INTERACT_GRAVITY = 0x001,
    NMO_ENGINE_PARTICLE_INTERACT_GLOBAL_WIND = 0x002,
    NMO_ENGINE_PARTICLE_INTERACT_LOCAL_WIND = 0x004,
    NMO_ENGINE_PARTICLE_INTERACT_MAGNET = 0x008,
    NMO_ENGINE_PARTICLE_INTERACT_VORTEX = 0x010,
    NMO_ENGINE_PARTICLE_INTERACT_DISRUPTION_BOX = 0x020,
    NMO_ENGINE_PARTICLE_INTERACT_ATMOSPHERE = 0x040,
    NMO_ENGINE_PARTICLE_INTERACT_MUTATION_BOX = 0x080,
    NMO_ENGINE_PARTICLE_INTERACT_TUNNEL = 0x100,
    NMO_ENGINE_PARTICLE_INTERACT_PROJECTOR = 0x200,
    NMO_ENGINE_PARTICLE_INTERACT_SURFACES = NMO_ENGINE_PARTICLE_INTERACT_LOCAL_WIND |
        NMO_ENGINE_PARTICLE_INTERACT_GLOBAL_WIND | NMO_ENGINE_PARTICLE_INTERACT_ATMOSPHERE,
};

enum nmo_engine_particle_evolutions {
    NMO_ENGINE_PARTICLE_EVOLVE_SIZE = 0x1,
    NMO_ENGINE_PARTICLE_EVOLVE_COLOR = 0x2,
    NMO_ENGINE_PARTICLE_EVOLVE_TEXTURE = 0x4,
};

enum nmo_engine_particle_variances {
    NMO_ENGINE_PARTICLE_VARY_SPEED = 0x1,
    NMO_ENGINE_PARTICLE_VARY_ANGULAR_SPEED = 0x2,
    NMO_ENGINE_PARTICLE_VARY_LIFESPAN = 0x4,
    NMO_ENGINE_PARTICLE_VARY_EMISSION = 0x8,
    NMO_ENGINE_PARTICLE_VARY_INITIAL_SIZE = 0x10,
    NMO_ENGINE_PARTICLE_VARY_ENDING_SIZE = 0x20,
    NMO_ENGINE_PARTICLE_VARY_BOUNCE = 0x40,
    NMO_ENGINE_PARTICLE_VARY_WEIGHT = 0x80,
    NMO_ENGINE_PARTICLE_VARY_SURFACE = 0x100,
    NMO_ENGINE_PARTICLE_VARY_INITIAL_COLOR = 0x200,
    NMO_ENGINE_PARTICLE_VARY_ENDING_COLOR = 0x400,
    NMO_ENGINE_PARTICLE_VARY_INITIAL_TEXTURE = 0x800,
    NMO_ENGINE_PARTICLE_VARY_TEXTURE_SPEED = 0x1000,
};

enum nmo_engine_particle_render_mode {
    NMO_ENGINE_PARTICLE_DRAW_LINE = 2,
    NMO_ENGINE_PARTICLE_DRAW_SPRITE = 3,
    NMO_ENGINE_PARTICLE_DRAW_OBJECT = 4,
    NMO_ENGINE_PARTICLE_DRAW_ORIENTED_SPRITE = 5,
    NMO_ENGINE_PARTICLE_DRAW_FAST_SPRITE = 7,
    NMO_ENGINE_PARTICLE_DRAW_COMET = 8,
};

enum nmo_engine_particle_frame_loop {
    NMO_ENGINE_PARTICLE_FRAMES_NO_LOOP = 0,
    NMO_ENGINE_PARTICLE_FRAMES_LOOP = 1,
    NMO_ENGINE_PARTICLE_FRAMES_PING_PONG = 2,
};

typedef enum nmo_engine_particle_shape {
    NMO_ENGINE_PARTICLE_POINT,
    NMO_ENGINE_PARTICLE_PLANAR,
    NMO_ENGINE_PARTICLE_SPHERICAL,
    NMO_ENGINE_PARTICLE_TIME_POINT,
    NMO_ENGINE_PARTICLE_WAVE,
    NMO_ENGINE_PARTICLE_LINEAR,
    NMO_ENGINE_PARTICLE_CUBIC,
    NMO_ENGINE_PARTICLE_DISC,
    NMO_ENGINE_PARTICLE_OBJECT,
    NMO_ENGINE_PARTICLE_CURVE,
    NMO_ENGINE_PARTICLE_CYLINDRICAL,
} nmo_engine_particle_shape_t;

typedef struct nmo_engine_particle_settings {
    float yaw, pitch, speed, speed_var, ang_speed, ang_speed_var;
    float life, life_var;
    int32_t number, emission, emission_var;
    float start_size, start_size_var, end_size, end_size_var;
    float start_color[4], start_color_var[4], end_color[4], end_color_var[4];
    int32_t start_frame, start_frame_var, frame_speed, frame_speed_var, frame_count, frame_loop;
    int32_t evolutions, variances, render_mode;
    int32_t interactors;          /* nmo_engine_particle_interactors flags */
    int32_t deflectors;           /* nmo_engine_particle_deflectors flags */
    int32_t message;              /* Message To Deflectors: the type, -1 for none */
    float bounce, bounce_var;     /* with deflectors */
    float weight, weight_var;     /* with gravity */
    float surface, surface_var;   /* with the winds or the atmosphere */
} nmo_engine_particle_settings_t;

typedef struct nmo_engine_particle_impact {
    float position[3], direction[3];
    nmo_object_id_t object;
    float uv[2];
} nmo_engine_particle_impact_t;

typedef struct nmo_engine_particle_delay_reader {
    float (*read_delay)(void *user);
    float (*read_delay_variance)(void *user);
} nmo_engine_particle_delay_reader_t;

/* Emission limit and lazy delay readers evaluated only when spawning particles. */
typedef struct nmo_engine_particle_emission {
    const nmo_engine_particle_delay_reader_t *delay;
    void *user;
    int32_t limit;
} nmo_engine_particle_emission_t;

/** Install the particle manager in render-manager order. */
NMO_API nmo_status_t nmo_engine_particles_register(nmo_engine_t *engine);
/** Reserve the block's emitter with its deterministic seed if it has no emitter yet. */
NMO_API bool nmo_engine_block_prepare_particles(nmo_engine_block_t *block);
/** Clear the living particles, preserving the emission history and random stream. */
NMO_API void nmo_engine_block_reset_particles(nmo_engine_block_t *block);
NMO_API void nmo_engine_block_show_particles(nmo_engine_block_t *block, bool shown);
NMO_API void nmo_engine_block_set_particle_target(nmo_engine_block_t *block, nmo_object_id_t target);
NMO_API void nmo_engine_block_set_particle_appearance(nmo_engine_block_t *block, nmo_object_id_t texture,
    int32_t render_mode, int32_t source_blend, int32_t dest_blend, int32_t frame_count);
/**
 * Spawn and evolve particles at most once per frame. Return true when the
 * update ran and the caller should store the returned emission time.
 */
NMO_API bool nmo_engine_block_step_particles(nmo_engine_block_t *block, nmo_engine_particle_shape_t shape,
    const nmo_engine_particle_settings_t *settings, const nmo_engine_particle_emission_t *emission,
    float delta, bool emitting, float *emission_time);

/** Fully resolved appearance and emission parameters. Use only for plain
 * inputs and non-trail shapes. The target is resolved against the live world. */
typedef struct nmo_engine_particle_batch {
    nmo_engine_particle_settings_t settings;
    nmo_object_id_t texture;
    int32_t source_blend, dest_blend, limit;
    float delay, variance;
} nmo_engine_particle_batch_t;
NMO_API bool nmo_engine_block_step_particle_batch(nmo_engine_block_t *block, nmo_engine_particle_shape_t shape,
    const nmo_engine_particle_batch_t *batch, float delta, bool emitting, float *emission_time);
/** Take the next impact in the order collisions recorded them. */
NMO_API bool nmo_engine_block_next_particle_impact(nmo_engine_block_t *block, nmo_engine_particle_impact_t *impact);
NMO_API bool nmo_engine_block_has_particles(const nmo_engine_block_t *block);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_PARTICLES_H */

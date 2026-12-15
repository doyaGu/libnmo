/** @file system.c Flow, parameter reads and lifecycle for the TT emitters. */

#include "particles.h"

#include "engine/nmo_engine_render.h"
#include "object/nmo_object_enum_defs.h"

/* GeneralParticleSystem's inputs and its Activity local */
#define PS_EMISSION_DELAY 0
#define PS_EMISSION_DELAY_VARIANCE 1
#define PS_EMISSION_LIMIT_LOCAL 3
#define PS_LIFE 8
#define PS_LIFE_VARIATION 9
#define PS_REAL_TIME_MODE 34
#define PS_DELTA_TIME 35
#define PS_ACTIVE 1
#define PS_FROZEN 2
/* The inputs ParticleEmitter::ReadInputs reads (Particle.h) */
enum {
    PI_YAW = 2, PI_PITCH, PI_SPEED, PI_SPEED_VAR, PI_ANG_SPEED, PI_ANG_SPEED_VAR,
    PI_NUMBER = 10, PI_EMISSION, PI_EMISSION_VAR, PI_START_SIZE, PI_START_SIZE_VAR, PI_END_SIZE,
    PI_END_SIZE_VAR, PI_START_COLOR = 23, PI_START_COLOR_VAR, PI_END_COLOR, PI_END_COLOR_VAR,
    PI_TEXTURE, PI_START_FRAME, PI_START_FRAME_VAR, PI_FRAME_SPEED, PI_FRAME_SPEED_VAR,
    PI_FRAME_COUNT, PI_FRAME_LOOP
};
/* Its settings, after the Emitter, Activity and EmissionTime locals */
enum { PL_RENDER = 4, PL_SRC_BLEND, PL_DEST_BLEND, PL_EVOLUTIONS = 8, PL_VARIANCES, PL_DEFLECTORS, PL_MESSAGE,
       PL_INTERACTORS };
/* The inputs the deflectors and interactors add (Particle.h BOUNCE..SURFACEVARIATION) */
enum { PI_BOUNCE = 17, PI_BOUNCE_VAR, PI_WEIGHT, PI_WEIGHT_VAR, PI_SURFACE, PI_SURFACE_VAR };

static void decode_settings(nmo_engine_block_t *b, void *result)
{
    nmo_engine_particle_settings_t *in = result;
    memset(in, 0, sizeof(*in));
    in->evolutions = bb_local_int(b, PL_EVOLUTIONS, NMO_ENGINE_PARTICLE_EVOLVE_SIZE | NMO_ENGINE_PARTICLE_EVOLVE_COLOR | NMO_ENGINE_PARTICLE_EVOLVE_TEXTURE);
    in->variances = bb_local_int(b, PL_VARIANCES, 0);
    in->render_mode = bb_local_int(b, PL_RENDER, NMO_ENGINE_PARTICLE_DRAW_SPRITE);
    /* These fields follow the input layout, except for the deflector group
       and the texture. Only plain stored inputs may bypass the read order. */
    _Static_assert(offsetof(nmo_engine_particle_settings_t, start_color) == 15 * 4 &&
                   offsetof(nmo_engine_particle_settings_t, start_frame) == 15 * 4 + 4 * 16 &&
                   offsetof(nmo_engine_particle_settings_t, evolutions) == 21 * 4 + 4 * 16,
                   "particle input layout");
    if (nmo_engine_block_try_read_inputs(b, PI_YAW, 15, 4, in) &&
        nmo_engine_block_try_read_inputs(b, PI_START_COLOR, 4, 16,
            (uint8_t *)in + offsetof(nmo_engine_particle_settings_t, start_color)) &&
        nmo_engine_block_try_read_inputs(b, PI_START_FRAME, 6, 4,
            (uint8_t *)in + offsetof(nmo_engine_particle_settings_t, start_frame))) {
        if (!(in->variances & NMO_ENGINE_PARTICLE_VARY_SPEED)) in->speed_var = 0;
        if (!(in->variances & NMO_ENGINE_PARTICLE_VARY_ANGULAR_SPEED)) in->ang_speed_var = 0;
        if (!(in->variances & NMO_ENGINE_PARTICLE_VARY_INITIAL_SIZE)) in->start_size_var = 0;
        if (!(in->variances & NMO_ENGINE_PARTICLE_VARY_ENDING_SIZE)) in->end_size_var = 0;
        if (!(in->variances & NMO_ENGINE_PARTICLE_VARY_LIFESPAN)) in->life_var = 0;
        if (!(in->variances & NMO_ENGINE_PARTICLE_VARY_EMISSION)) in->emission_var = 0;
    } else {
        memset(in, 0, offsetof(nmo_engine_particle_settings_t, evolutions));
        in->yaw = bb_input_float(b, PI_YAW, 0.0f);
        in->pitch = bb_input_float(b, PI_PITCH, 0.0f);
        in->speed = bb_input_float(b, PI_SPEED, 0.005f);
        in->speed_var = in->variances & NMO_ENGINE_PARTICLE_VARY_SPEED ? bb_input_float(b, PI_SPEED_VAR, 0.0f) : 0.0f;
        in->ang_speed = bb_input_float(b, PI_ANG_SPEED, 0.0f);
        in->ang_speed_var = in->variances & NMO_ENGINE_PARTICLE_VARY_ANGULAR_SPEED ? bb_input_float(b, PI_ANG_SPEED_VAR, 0.0f) : 0.0f;
        in->start_size = bb_input_float(b, PI_START_SIZE, 1.0f);
        in->start_size_var = in->variances & NMO_ENGINE_PARTICLE_VARY_INITIAL_SIZE ? bb_input_float(b, PI_START_SIZE_VAR, 0.0f) : 0.0f;
        in->end_size = bb_input_float(b, PI_END_SIZE, 0.1f);
        in->end_size_var = in->variances & NMO_ENGINE_PARTICLE_VARY_ENDING_SIZE ? bb_input_float(b, PI_END_SIZE_VAR, 0.0f) : 0.0f;
        in->life = bb_input_float(b, PS_LIFE, 1000.0f);
        in->life_var = in->variances & NMO_ENGINE_PARTICLE_VARY_LIFESPAN ? bb_input_float(b, PS_LIFE_VARIATION, 0.0f) : 0.0f;
        in->number = bb_input_int(b, PI_NUMBER, 100);
        in->emission = bb_input_int(b, PI_EMISSION, 10);
        in->emission_var = in->variances & NMO_ENGINE_PARTICLE_VARY_EMISSION ? bb_input_int(b, PI_EMISSION_VAR, 0) : 0;
        nmo_engine_block_get_input_value(b, PI_START_COLOR, in->start_color, sizeof(in->start_color));
        nmo_engine_block_get_input_value(b, PI_START_COLOR_VAR, in->start_color_var,
                                         sizeof(in->start_color_var));
        nmo_engine_block_get_input_value(b, PI_END_COLOR, in->end_color, sizeof(in->end_color));
        nmo_engine_block_get_input_value(b, PI_END_COLOR_VAR, in->end_color_var,
                                         sizeof(in->end_color_var));
        in->start_frame = bb_input_int(b, PI_START_FRAME, 0);
        in->start_frame_var = bb_input_int(b, PI_START_FRAME_VAR, 0);
        in->frame_speed = bb_input_int(b, PI_FRAME_SPEED, 100);
        in->frame_speed_var = bb_input_int(b, PI_FRAME_SPEED_VAR, 0);
        in->frame_count = bb_input_int(b, PI_FRAME_COUNT, 1);
        in->frame_loop = bb_input_int(b, PI_FRAME_LOOP, NMO_ENGINE_PARTICLE_FRAMES_NO_LOOP);
    }
    /* the settings' defaults name every deflector and interactor */
    in->deflectors = bb_local_int(b, PL_DEFLECTORS, NMO_ENGINE_PARTICLE_DEFLECT_ALL);
    in->message = bb_local_int(b, PL_MESSAGE, -1);
    if (in->deflectors) {
        in->bounce = bb_input_float(b, PI_BOUNCE, 0.0f);
        if (in->variances & NMO_ENGINE_PARTICLE_VARY_BOUNCE) {
            in->bounce_var = bb_input_float(b, PI_BOUNCE_VAR, 0.0f);
        }
    }
    in->interactors = bb_local_int(b, PL_INTERACTORS, 0x3FF);
    if (in->interactors & NMO_ENGINE_PARTICLE_INTERACT_GRAVITY) {
        in->weight = bb_input_float(b, PI_WEIGHT, 0.0f);
        if (in->variances & NMO_ENGINE_PARTICLE_VARY_WEIGHT) {
            in->weight_var = bb_input_float(b, PI_WEIGHT_VAR, 0.0f);
        }
    }
    if (in->interactors & NMO_ENGINE_PARTICLE_INTERACT_SURFACES) {
        in->surface = bb_input_float(b, PI_SURFACE, 0.0f);
        if (in->variances & NMO_ENGINE_PARTICLE_VARY_SURFACE) {
            in->surface_var = bb_input_float(b, PI_SURFACE_VAR, 0.0f);
        }
    }
}

static void read_inputs(nmo_engine_block_t *b, nmo_engine_particle_settings_t *in)
{
    /* Delay, texture and timing are sampled separately at their original
       use sites. Include conditional fields even when currently disabled. */
    const uint64_t inputs = ((UINT64_C(1) << (PI_FRAME_LOOP + 1)) - (UINT64_C(1) << PI_YAW))
                          & ~(UINT64_C(1) << PI_TEXTURE);
    const uint64_t locals = (1u << PL_EVOLUTIONS) | (1u << PL_VARIANCES) | (1u << PL_RENDER) |
                            (1u << PL_DEFLECTORS) | (1u << PL_INTERACTORS) | (1u << PL_MESSAGE);
    nmo_engine_block_decode_parameters(b, inputs, locals, decode_settings, in, sizeof(*in));
}

static float read_particle_delay(void *user)
{
    return bb_input_float((nmo_engine_block_t *)user, PS_EMISSION_DELAY, 0.0f);
}

static float read_particle_delay_variance(void *user)
{
    return bb_input_float((nmo_engine_block_t *)user, PS_EMISSION_DELAY_VARIANCE, 0.0f);
}

static const nmo_engine_particle_delay_reader_t particle_delay_reader = {
    .read_delay = read_particle_delay,
    .read_delay_variance = read_particle_delay_variance,
};

static void decode_batch(nmo_engine_block_t *b, void *result)
{
    nmo_engine_particle_batch_t *batch = result;
    decode_settings(b, &batch->settings);
    batch->texture = nmo_engine_block_get_input_object(b, PI_TEXTURE);
    batch->source_blend = bb_local_int(b, PL_SRC_BLEND, 5);
    batch->dest_blend = bb_local_int(b, PL_DEST_BLEND, 2);
    batch->limit = bb_local_int(b, PS_EMISSION_LIMIT_LOCAL, 100);
    batch->delay = read_particle_delay(b);
    batch->variance = read_particle_delay_variance(b);
}

typedef struct particle_tick {
    nmo_engine_particle_batch_t batch;
    bool continuous;
} particle_tick_t;

static const uint64_t batch_inputs = (UINT64_C(1) << (PI_FRAME_LOOP + 1)) - 1;
static const uint64_t batch_locals = (1u << PS_EMISSION_LIMIT_LOCAL) | (1u << PL_RENDER) |
    (1u << PL_SRC_BLEND) | (1u << PL_DEST_BLEND) | (1u << PL_EVOLUTIONS) |
    (1u << PL_VARIANCES) | (1u << PL_DEFLECTORS) | (1u << PL_INTERACTORS) | (1u << PL_MESSAGE);

static void decode_tick(nmo_engine_block_t *b, void *result)
{
    particle_tick_t *tick = result;
    memset(tick, 0, sizeof(*tick));
    decode_batch(b, &tick->batch);
    size_t size;
    const void *data = nmo_engine_block_local_data(b, 1, &size, NULL);
    int32_t activity;
    if (data && size == sizeof(activity)) {
        memcpy(&activity, data, sizeof(activity));
        tick->continuous = activity == PS_ACTIVE && bb_input_int(b, PS_REAL_TIME_MODE, 1);
    }
}

static void advance_batch(nmo_engine_block_t *b, nmo_engine_particle_shape_t shape,
                          const nmo_engine_particle_batch_t *batch, float delta, bool emitting)
{
    float time = 0;
    nmo_engine_block_get_local_value(b, 2, &time, sizeof(time));
    time += delta;
    if (nmo_engine_block_step_particle_batch(b, shape, batch, delta, emitting, &time))
        nmo_engine_block_set_local_value(b, 2, &time, sizeof(time));
}

static bool step_bound(nmo_engine_block_t *b, float delta, bool emitting)
{
    nmo_engine_particle_shape_t shape = tt_particle_shape(nmo_engine_block_prototype(b));
    /* Trail emitters need the lazy rate reader. Never move delay or texture
       reads across a target operation or an indirect parameter operation. */
    if (shape == NMO_ENGINE_PARTICLE_TIME_POINT) return false;
    particle_tick_t tick;
    if (!(nmo_engine_block_output_count(b) <= 3 &&
          nmo_engine_block_try_decode_parameters(b, batch_inputs | (UINT64_C(1) << PS_REAL_TIME_MODE),
              batch_locals | (1u << 1), decode_tick, &tick, sizeof(tick))) &&
        !nmo_engine_block_try_decode_parameters(b, batch_inputs, batch_locals,
                                               decode_batch, &tick.batch, sizeof(tick.batch)))
        return false;
    advance_batch(b, shape, &tick.batch, delta, emitting);
    return true;
}

int tt_particle_system(nmo_engine_block_t *b)
{
    /* A successful prior decode follows emitter creation. With no impact
       port, no pulse and unchanged real-time activity, the control path
       has no remaining effect. Time, target, RNG and all particles stay live. */
    particle_tick_t tick;
    if (nmo_engine_block_resume_parameters(b, batch_inputs | (UINT64_C(1) << PS_REAL_TIME_MODE),
            batch_locals | (1u << 1), decode_tick, &tick, sizeof(tick)) && tick.continuous) {
        advance_batch(b, tt_particle_shape(nmo_engine_block_prototype(b)), &tick.batch,
                      nmo_engine_block_delta_time(b), true);
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    if (!nmo_engine_block_prepare_particles(b)) {
        return NMO_ENGINE_BR_PARAMETERERROR; /* no emitter, as the original returns */
    }
    int32_t activity = 0;
    nmo_engine_block_get_local_value(b, 1, &activity, sizeof(activity));
    float delta = bb_input_int(b, PS_REAL_TIME_MODE, 1) ? nmo_engine_block_delta_time(b)
                                                      : bb_input_float(b, PS_DELTA_TIME, 20.0f);
    if (nmo_engine_block_input_count(b) > 3 && bb_input_active(b, 3)) {
        bb_deactivate_input(b, 3);
    } else {
        if (bb_input_active(b, 2)) {
            bb_deactivate_input(b, 2);
            bb_activate_output(b, 2);
            activity ^= PS_FROZEN;
        } else if (bb_input_active(b, 0)) {
            bb_deactivate_input(b, 0);
            bb_activate_output(b, 0);
            float emission_time = bb_input_float(b, PS_EMISSION_DELAY, 0.0f);
            nmo_engine_block_set_local_value(b, 2, &emission_time, sizeof(emission_time));
            activity |= PS_ACTIVE;
            nmo_engine_block_show_particles(b, true);
            nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, nmo_engine_block_target(b), 0);
        } else if (bb_input_active(b, 1)) {
            bb_deactivate_input(b, 1);
            activity = 0;
        }
        nmo_engine_block_set_local_value(b, 1, &activity, sizeof(activity));
        if (activity & PS_FROZEN) {
            return NMO_ENGINE_BR_OK;
        }
        if (!step_bound(b, delta, activity != 0)) {
            nmo_engine_particle_settings_t in;
            read_inputs(b, &in);
            nmo_engine_block_set_particle_target(b, nmo_engine_block_target(b));
            nmo_object_id_t texture = nmo_engine_block_get_input_object(b, PI_TEXTURE);
            int32_t source_blend = bb_local_int(b, PL_SRC_BLEND, 5);
            int32_t dest_blend = bb_local_int(b, PL_DEST_BLEND, 2);
            nmo_engine_block_set_particle_appearance(b, texture, in.render_mode, source_blend, dest_blend, in.frame_count);
            float emission_time = 0.0f;
            nmo_engine_block_get_local_value(b, 2, &emission_time, sizeof(emission_time));
            emission_time += delta;
            const nmo_engine_particle_emission_t emission = {
                .delay = &particle_delay_reader,
                .user = b,
                .limit = bb_local_int(b, PS_EMISSION_LIMIT_LOCAL, 100),
            };
            if (nmo_engine_block_step_particles(b, tt_particle_shape(nmo_engine_block_prototype(b)),
                                                &in, &emission, delta, activity != 0, &emission_time)) {
                nmo_engine_block_set_local_value(b, 2, &emission_time, sizeof(emission_time));
            }
        }
    }
    /* Deflector impacts: the next one on the outputs, through Impacts Loop Out */
    nmo_engine_particle_impact_t impact;
    if (nmo_engine_block_output_count(b) > 3 && nmo_engine_block_output_parameter_count(b) >= 4 &&
        nmo_engine_block_next_particle_impact(b, &impact)) {
        nmo_engine_block_set_output_value(b, 0, impact.position, sizeof(impact.position));
        nmo_engine_block_set_output_value(b, 1, impact.direction, sizeof(impact.direction));
        nmo_engine_block_set_output_value(b, 2, &impact.object, sizeof(impact.object));
        nmo_engine_block_set_output_value(b, 3, impact.uv, sizeof(impact.uv));
        bb_activate_output(b, 3);
    }
    if (!activity && !nmo_engine_block_has_particles(b)) {
        nmo_engine_block_show_particles(b, false);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int tt_particle_system_callback(nmo_engine_block_t *block, uint32_t message)
{
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    if (message == NMO_ENGINE_MSG_NEWSCENE) {
        /* Attach the particle draws to the owner's place in the transparent order. */
        nmo_object_id_t owner = nmo_engine_block_owner(block);
        uint32_t flags;
        if (nmo_engine_entity_render_flags(engine, owner, &flags)) {
            nmo_engine_entity_set_render_flags(engine, owner, flags | VX_MOVEABLE_RENDERLAST);
        }
    }
    if (message == NMO_ENGINE_MSG_RESET) {
        nmo_engine_block_reset_particles(block);
    } else if (message == NMO_ENGINE_MSG_PAUSE || message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        nmo_engine_block_show_particles(block, false);
    } else if ((message == NMO_ENGINE_MSG_ACTIVATESCRIPT || message == NMO_ENGINE_MSG_RESUME) &&
               nmo_engine_parent_script_is_active(engine, nmo_engine_block_id(block))) {
        nmo_engine_block_show_particles(block, true);
    }
    return NMO_ENGINE_BR_OK;
}

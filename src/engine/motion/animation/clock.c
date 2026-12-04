/* CKAnimation's clock and playback settings, the world's; SetCurrentStep does not apply a pose. */
#include "../../engine_internal.h"
#include "animation.h"
#include "animation_internal.h"
#include "animation_character.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_statesave_ids.h"

#include <math.h>

const nmo_animation_state_t *eng_animation_state(const nmo_engine_t *engine, nmo_object_id_t animation)
{
    if (eng_destroyed(engine, animation)) return NULL;
    nmo_world_row_t row;
    uint32_t type = nmo_world_resolve(engine->world, animation, &row) ? row.class_id : 0;
    return type == NMO_CID_ANIMATION || type == NMO_CID_KEYEDANIMATION ? nmo_world_row_get(&row, NMO_CID_ANIMATION) : NULL;
}

float eng_animation_length(const nmo_animation_state_t *state)
{
    return state->has_length ? state->length : 100;
}

/* The animation's state to change: the world's CKAnimation layer; NULL for no animation */
static nmo_animation_state_t *animation_mut(nmo_engine_t *engine, nmo_object_id_t animation)
{
    return eng_animation_state(engine, animation) != NULL
        ? nmo_world_get_mut(engine->world, animation, NMO_CID_ANIMATION) : NULL;
}

const nmo_animation_state_t *eng_animation_playback_state(const nmo_engine_t *engine, nmo_object_id_t animation)
{
    return eng_animation_state(engine, animation);
}

bool eng_animation_set_playback(nmo_engine_t *engine, nmo_object_id_t animation,
    uint32_t mask, uint32_t flags, float frame_rate)
{
    if (!isfinite(frame_rate)) return false;
    nmo_animation_state_t *state = animation_mut(engine, animation);
    if (state == NULL) return false;
    state->flags = (state->flags & ~mask) | (flags & mask);
    state->frame_rate = frame_rate;
    /* the older section keeps only these two flags as integers; others need the newer one */
    if (state->flags & ~(uint32_t)(CKANIMATION_LINKTOFRAMERATE | CKANIMATION_CANBEBREAK)) state->data_is_legacy = 0;
    return true;
}

bool eng_animation_current_step(nmo_engine_t *engine, nmo_object_id_t animation, float *out)
{
    const nmo_animation_state_t *state = eng_animation_state(engine, animation);
    if (state == NULL) return false;
    *out = state->has_current_step ? state->current_step : 0;
    return true;
}

bool eng_animation_set_current_step(nmo_engine_t *engine, nmo_object_id_t animation, float step)
{
    if (!isfinite(step)) return false;
    nmo_animation_state_t *state = animation_mut(engine, animation);
    if (state == NULL) return false;
    state->current_step = step;
    state->has_current_step = 1;
    return true;
}

bool eng_animation_frame(nmo_engine_t *engine, nmo_object_id_t animation, float *out)
{
    float step;
    const nmo_animation_state_t *state = eng_animation_state(engine, animation);
    if (state == NULL || !eng_animation_current_step(engine, animation, &step)) return false;
    *out = step * eng_animation_length(state);
    return true;
}

bool eng_animation_set_frame(nmo_engine_t *engine, nmo_object_id_t animation, float frame)
{
    const nmo_animation_state_t *state = eng_animation_state(engine, animation);
    if (state == NULL || !isfinite(frame)) return false;
    float length = eng_animation_length(state);
    if (!isfinite(length)) return false;
    return eng_animation_set_step(engine, animation, length != 0 ? frame / length : 0);
}

bool eng_animation_next_frame(nmo_engine_t *engine, nmo_object_id_t animation, float delta, float *out)
{
    const nmo_animation_state_t *state = eng_animation_playback_state(engine, animation);
    float current, step;
    if (state == NULL || !isfinite(delta) || delta < 0 || !eng_animation_frame(engine, animation, &current)) return false;
    if (state->flags & CKANIMATION_LINKTOFRAMERATE) {
        if (!isfinite(state->frame_rate) || !eng_animation_current_step(engine, animation, &step)) return false;
        double frame = isfinite(current) ? current : (double)step * eng_animation_length(state);
        /* Round the millisecond advance before accumulating it. Contracting
         * this into an FMA can turn an exact reverse endpoint into a tiny
         * negative frame, prematurely consuming a strict playback boundary. */
        volatile double advance = (double)delta * state->frame_rate * 0.001;
        *out = (float)(frame + advance);
    } else *out = current + 1;
    return isfinite(*out);
}

/* An animation's current step in a saved object state */
static nmo_status_t animation_capture(nmo_engine_t *engine, nmo_object_id_t id, void *saved)
{
    return eng_animation_current_step(engine, id, saved) ? NMO_OK : NMO_ERR_NOT_FOUND;
}

static void animation_apply(nmo_engine_t *engine, nmo_object_id_t id, const void *saved)
{
    eng_animation_set_current_step(engine, id, *(const float *)saved);
}

static nmo_status_t animation_export_ic(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const void *saved,
    void *dst_state,
    uint32_t *io_save_flags,
    const eng_export_context_t *ctx)
{
    (void)engine;
    (void)id;
    (void)class_id;
    (void)ctx;
    nmo_animation_state_t *dst = (nmo_animation_state_t *)dst_state;
    dst->current_step = *(const float *)saved;
    dst->has_current_step = 1u;
    *io_save_flags |= CK_STATESAVE_ANIMATIONCURRENTSTEP;
    return NMO_OK;
}

const eng_object_kind_t eng_animation_kind = {
    .name = "animation",
    .class_id = NMO_CID_ANIMATION,
    .saved_size = sizeof(float),
    .capture = animation_capture,
    .apply = animation_apply,
    .copy = eng_animations_copy,
    .export_ic = animation_export_ic,
};

static void object_animation_export_dependencies(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const eng_export_dep_collector_t *deps)
{
    (void)class_id;
    const nmo_objectanimation_state_t *state = (const nmo_objectanimation_state_t *)
        nmo_world_get(engine->world, id, NMO_CID_OBJECTANIMATION);
    if (state == NULL) {
        return;
    }
    if (state->has_shared_anim) {
        deps->add_ref(deps->user, &state->shared_anim);
    }
    if (state->has_merge) {
        deps->add_ref(deps->user, &state->anim1);
        deps->add_ref(deps->user, &state->anim2);
    }
    if ((deps->class_mask(deps->user, NMO_CID_OBJECTANIMATION) & 1u) != 0u) {
        deps->add_ref(deps->user, &state->entity);
    }
}

/* An object animation (CKObjectAnimation is no CKAnimation) copies its binding, blend and keys
   the same way */
const eng_object_kind_t eng_object_animation_kind = {
    .name = "object animation",
    .class_id = NMO_CID_OBJECTANIMATION,
    .copy = eng_animations_copy,
    .pre_delete = eng_animation_keys_pre_delete,
    .export_state = eng_object_animation_export_state,
    .export_dependencies = object_animation_export_dependencies,
};

/** @file query_media.c Parameter operations for curves, characters, places, picking, sounds and misc queries. */

#include "query_internal.h"

/* ============================================================================
 * Curves
 * ============================================================================ */

/* CKVectorGetCurvePosFloatCurve */
nmo_status_t eng_qop_get_curve_position(nmo_engine_t *engine, eng_param_t *src1,
                                          eng_param_t *src2, eng_param_t *out)
{
    nmo_object_id_t curve = (nmo_object_id_t)param_u32(engine, src2);
    eng_vector_t position;
    return curve != 0 && eng_curve_position(engine, curve, param_float(engine, src1), &position)
               ? write_vector(engine, out, &position)
               : NMO_OK;
}

/* CKVectorGetCurveTangentFloatCurve: the way from the step to a thousandth further */
nmo_status_t eng_qop_get_curve_tangent(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    nmo_object_id_t curve = (nmo_object_id_t)param_u32(engine, src2);
    float step = param_float(engine, src1);
    if (step == 1.0f) {
        step = 0.999f;
    }
    eng_vector_t from, to;
    if (curve == 0 || !eng_curve_position(engine, curve, step, &from) ||
        !eng_curve_position(engine, curve, step + 0.001f, &to)) {
        return NMO_OK;
    }
    const eng_vector_t tangent = {to.x - from.x, to.y - from.y, to.z - from.z};
    return write_vector(engine, out, &tangent);
}

/* CKVectorGetInTangentCurvePoint, CKVectorGetOutTangentCurvePoint */
static nmo_status_t op_get_point_tangent(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *out, bool outgoing)
{
    nmo_object_id_t point = param_object_of_class(engine, src1, NMO_CID_CURVEPOINT);
    eng_vector_t in, outward;
    if (point == 0 || !eng_curve_point_tangents(engine, point, &in, &outward)) {
        return NMO_OK;
    }
    return write_vector(engine, out, outgoing ? &outward : &in);
}

nmo_status_t eng_qop_get_in_tangent(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                      eng_param_t *out)
{
    (void)src2;
    return op_get_point_tangent(engine, src1, out, false);
}

nmo_status_t eng_qop_get_out_tangent(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                       eng_param_t *out)
{
    (void)src2;
    return op_get_point_tangent(engine, src1, out, true);
}

/* CKCurvePointGetPointCurveInt: the control point at the index, 0 past the end or for no curve */
nmo_status_t eng_qop_get_curve_point(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                       eng_param_t *out)
{
    nmo_object_id_t curve = param_object_of_class(engine, src1, NMO_CID_CURVE);
    const eng_curve_points_t *points = curve != 0 ? eng_curve_points(engine, curve) : NULL;
    int32_t index = (int32_t)param_u32(engine, src2);
    nmo_object_id_t point = points != NULL && index >= 0 && (size_t)index < points->count ? points->ids[index] : 0;
    return write_u32(engine, out, (uint32_t)point);
}

/* ============================================================================
 * Characters and places
 * ============================================================================ */


/* CKCharacterGetCharacter3dEntity: a body part's character, a character itself, else 0 */
nmo_status_t eng_qop_get_character(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                     eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t id = (nmo_object_id_t)param_u32(engine, src1);
    nmo_object_id_t character = 0;
    if (object_is_of_class(engine, id, NMO_CID_BODYPART)) {
        character = eng_character_of_bodypart(engine, id);
    } else if (object_is_of_class(engine, id, NMO_CID_CHARACTER)) {
        character = id;
    }
    return write_u32(engine, out, (uint32_t)character);
}

/* CK3dEntityGetRootCharacter */
nmo_status_t eng_qop_get_root(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t character = param_object_of_class(engine, src1, NMO_CID_CHARACTER);
    return character != 0 ? write_u32(engine, out, (uint32_t)nmo_engine_character_root(engine, character))
                          : NMO_OK;
}

/* CKObjectArrayGetBodyPartCharacter */
nmo_status_t eng_qop_get_bodyparts(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                     eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t character = param_object_of_class(engine, src1, NMO_CID_CHARACTER);
    if (character == 0) {
        return NMO_OK;
    }
    size_t count = eng_character_bodypart_count(engine, character);
    uint32_t *ids =
        count > 0 ? (uint32_t *)eng_storage_alloc(engine->host_allocator, count * sizeof(uint32_t)) : NULL;
    if (count > 0 && ids == NULL) {
        return NMO_ERR_NOMEM;
    }
    for (size_t i = 0; i < count; i++) {
        ids[i] = (uint32_t)eng_character_bodypart(engine, character, i);
    }
    nmo_status_t status = write_ids(engine, out, ids, count);
    eng_storage_free(engine->host_allocator, ids);
    return status;
}

/* CKBodyPartGetBodyPartByIncludedNameCharacterString: the first whose name contains the string */
nmo_status_t eng_qop_get_bodypart_named(nmo_engine_t *engine, eng_param_t *src1,
                                          eng_param_t *src2, eng_param_t *out)
{
    nmo_object_id_t character = param_object_of_class(engine, src1, NMO_CID_CHARACTER);
    const char *wanted = param_string(engine, src2);
    if (character == 0 || wanted == NULL) {
        return NMO_OK;
    }
    size_t count = eng_character_bodypart_count(engine, character);
    for (size_t i = 0; i < count; i++) {
        nmo_object_id_t bodypart = eng_character_bodypart(engine, character, i);
        const char *name = bodypart != 0 ? nmo_engine_object_name(engine, bodypart) : NULL;
        if (name != NULL && strstr(name, wanted) != NULL) {
            return write_u32(engine, out, (uint32_t)bodypart);
        }
    }
    return NMO_OK;
}

/* CKBoolIsBodyPartOfBodyPartCharacter */
nmo_status_t eng_qop_is_bodypart_of(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                      eng_param_t *out)
{
    nmo_object_id_t bodypart = (nmo_object_id_t)param_u32(engine, src1);
    nmo_object_id_t character = param_object_of_class(engine, src2, NMO_CID_CHARACTER);
    if (bodypart == 0 || character == 0) {
        return NMO_OK;
    }
    return write_u32(engine, out, eng_character_of_bodypart(engine, bodypart) == character ? 1u : 0u);
}

/* CKObjectArrayGetAnimationsCharacter */
nmo_status_t eng_qop_get_character_animations(nmo_engine_t *engine, eng_param_t *src1,
                                                eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t character = param_object_of_class(engine, src1, NMO_CID_CHARACTER);
    if (character == 0) {
        return NMO_OK;
    }
    size_t count = eng_character_animation_count(engine, character);
    uint32_t *ids =
        count > 0 ? (uint32_t *)eng_storage_alloc(engine->host_allocator, count * sizeof(uint32_t)) : NULL;
    if (count > 0 && ids == NULL) {
        return NMO_ERR_NOMEM;
    }
    for (size_t i = 0; i < count; i++) {
        ids[i] = (uint32_t)eng_character_animation(engine, character, i);
    }
    nmo_status_t status = write_ids(engine, out, ids, count);
    eng_storage_free(engine->host_allocator, ids);
    return status;
}

/* CKAnimationGetAnimationCharacterString: the first whose name contains the string */
nmo_status_t eng_qop_get_character_animation_named(nmo_engine_t *engine, eng_param_t *src1,
                                                     eng_param_t *src2, eng_param_t *out)
{
    nmo_object_id_t character = param_object_of_class(engine, src1, NMO_CID_CHARACTER);
    const char *wanted = param_string(engine, src2);
    if (character == 0 || wanted == NULL) {
        return NMO_OK;
    }
    size_t count = eng_character_animation_count(engine, character);
    for (size_t i = 0; i < count; i++) {
        nmo_object_id_t animation = eng_character_animation(engine, character, i);
        const char *name = animation != 0 ? nmo_engine_object_name(engine, animation) : NULL;
        if (name != NULL && strstr(name, wanted) != NULL) {
            return write_u32(engine, out, (uint32_t)animation);
        }
    }
    return NMO_OK;
}

/* CKObjectArrayGetPortalsPlace: every portal of the place, 0 for an unrestricted link */
nmo_status_t eng_qop_get_portals(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                   eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t place = param_object_of_class(engine, src1, NMO_CID_PLACE);
    const eng_portal_list_t *links = place != 0 ? eng_place_portals(engine, place) : NULL;
    if (links == NULL) {
        return write_ids(engine, out, NULL, 0u);
    }
    uint32_t *ids =
        links->count > 0
            ? (uint32_t *)eng_storage_alloc(engine->host_allocator, links->count * sizeof(uint32_t))
            : NULL;
    if (links->count > 0 && ids == NULL) {
        return NMO_ERR_NOMEM;
    }
    for (size_t i = 0; i < links->count; i++) {
        ids[i] = (uint32_t)NMO_ARRAY_DATA(eng_portal_link_t, links)[i].portal;
    }
    nmo_status_t status = write_ids(engine, out, ids, links->count);
    eng_storage_free(engine->host_allocator, ids);
    return status;
}

/* CKObjectArrayGetPortalsPlacePlace: the portals of the first place that lead to the second */
nmo_status_t eng_qop_get_portals_between(nmo_engine_t *engine, eng_param_t *src1,
                                           eng_param_t *src2, eng_param_t *out)
{
    nmo_object_id_t place = param_object_of_class(engine, src1, NMO_CID_PLACE);
    nmo_object_id_t other = (nmo_object_id_t)param_u32(engine, src2);
    const eng_portal_list_t *links = place != 0 ? eng_place_portals(engine, place) : NULL;
    if (links == NULL) {
        return write_ids(engine, out, NULL, 0u);
    }
    uint32_t *ids =
        links->count > 0
            ? (uint32_t *)eng_storage_alloc(engine->host_allocator, links->count * sizeof(uint32_t))
            : NULL;
    if (links->count > 0 && ids == NULL) {
        return NMO_ERR_NOMEM;
    }
    size_t count = 0;
    for (size_t i = 0; i < links->count; i++) {
        if (NMO_ARRAY_DATA(eng_portal_link_t, links)[i].place == other && NMO_ARRAY_DATA(eng_portal_link_t, links)[i].portal != 0) {
            ids[count++] = (uint32_t)NMO_ARRAY_DATA(eng_portal_link_t, links)[i].portal;
        }
    }
    nmo_status_t status = write_ids(engine, out, ids, count);
    eng_storage_free(engine->host_allocator, ids);
    return status;
}

/* ============================================================================
 * Picking and the mouse
 * ============================================================================ */

/* CKObjectWindowPickIntInt, CKObjectWindowPick2dVector: what the host picks at the point */
static nmo_status_t op_pick_at(nmo_engine_t *engine, int32_t x, int32_t y, eng_param_t *out)
{
    nmo_engine_pick_t pick;
    memset(&pick, 0, sizeof(pick));
    const bool hit = nmo_engine_pick(engine, x, y, &pick);
    nmo_object_id_t picked = hit ? (pick.object != 0 ? pick.object : pick.sprite) : 0;
    const int32_t wanted = result_class(out);
    nmo_object_id_t result = 0;
    if (picked != 0 && (wanted == 0 || object_is_of_class(engine, picked, wanted))) {
        result = picked;
    } else if (picked != 0 && wanted == NMO_CID_MESH) {
        const nmo_3dentity_state_t *entity = nmo_world_get(engine->world, picked, NMO_CID_3DENTITY);
        result = entity != NULL ? nmo_world_ref(engine->world, picked, &entity->current_mesh) : 0;
    }
    return write_u32(engine, out, (uint32_t)result);
}

nmo_status_t eng_qop_pick_ints(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                 eng_param_t *out)
{
    return op_pick_at(engine, (int32_t)param_u32(engine, src1), (int32_t)param_u32(engine, src2), out);
}

nmo_status_t eng_qop_pick_2dvector(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                     eng_param_t *out)
{
    (void)src2;
    return op_pick_at(engine, (int32_t)(int64_t)param_component(engine, src1, 0),
                      (int32_t)(int64_t)param_component(engine, src1, 1), out);
}

/* CK2dVectorGetMousePos: the frame's position; "absolute" clamps it to the window */
nmo_status_t eng_qop_get_mouse_position(nmo_engine_t *engine, eng_param_t *src1,
                                          eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    float pos[2];
    nmo_engine_mouse_position(engine, &pos[0], &pos[1]);
    if (src1 != NULL && param_u32(engine, src1) != 0) {
        const eng_screen_mode_t *mode = screen_mode(engine);
        pos[0] = pos[0] < 0.0f ? 0.0f : pos[0] >= (float)mode->width ? (float)(mode->width - 1) : pos[0];
        pos[1] = pos[1] < 0.0f ? 0.0f : pos[1] >= (float)mode->height ? (float)(mode->height - 1) : pos[1];
    }
    return write_floats(engine, out, pos, 2u);
}

/* CKIntGetMouseX, CKIntGetMouseY: truncated */
nmo_status_t eng_qop_get_mouse_x(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                   eng_param_t *out)
{
    (void)src1;
    (void)src2;
    float x = 0.0f;
    nmo_engine_mouse_position(engine, &x, NULL);
    return write_u32(engine, out, (uint32_t)(int32_t)(int64_t)x);
}

nmo_status_t eng_qop_get_mouse_y(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                   eng_param_t *out)
{
    (void)src1;
    (void)src2;
    float y = 0.0f;
    nmo_engine_mouse_position(engine, NULL, &y);
    return write_u32(engine, out, (uint32_t)(int32_t)(int64_t)y);
}

/* ============================================================================
 * Wave sounds
 * ============================================================================ */

/* The wave sound the operand names, as the engine plays it; NULL for none */
static eng_sound_t *param_sound(nmo_engine_t *engine, const eng_param_t *param)
{
    nmo_object_id_t id = (nmo_object_id_t)param_u32(engine, param);
    return id != 0 ? eng_sound(engine, id) : NULL;
}

/* CKFloatGetVolumeWaveSound, CKFloatGetPitchWaveSound, CKFloatGetPanWaveSound */
nmo_status_t eng_qop_get_gain(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                eng_param_t *out)
{
    (void)src2;
    const eng_sound_t *sound = param_sound(engine, src1);
    const nmo_wavesound_state_t *state = sound != NULL ? eng_sound_state(engine, sound->id) : NULL;
    return state != NULL ? write_float(engine, out, state->gain) : NMO_OK;
}

nmo_status_t eng_qop_get_pitch(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                 eng_param_t *out)
{
    (void)src2;
    const eng_sound_t *sound = param_sound(engine, src1);
    const nmo_wavesound_state_t *state = sound != NULL ? eng_sound_state(engine, sound->id) : NULL;
    return state != NULL ? write_float(engine, out, eng_sound_pitch(state)) : NMO_OK;
}

nmo_status_t eng_qop_get_pan(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                               eng_param_t *out)
{
    (void)src2;
    const eng_sound_t *sound = param_sound(engine, src1);
    const nmo_wavesound_state_t *state = sound != NULL ? eng_sound_state(engine, sound->id) : NULL;
    return state != NULL ? write_float(engine, out, state->pan) : NMO_OK;
}

/* CKTimeGetPlayedMS */
nmo_status_t eng_qop_get_played_time(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                       eng_param_t *out)
{
    (void)src2;
    const eng_sound_t *sound = param_sound(engine, src1);
    return sound != NULL ? write_float(engine, out, sound->playing ? sound->position : 0.0f) : NMO_OK;
}

/* CKBoolIsPlayingWaveSound, CKBoolIsPausedWaveSound, CKBoolGetLoopModeWaveSound */
nmo_status_t eng_qop_is_playing(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                  eng_param_t *out)
{
    (void)src2;
    const eng_sound_t *sound = param_sound(engine, src1);
    return sound != NULL ? write_u32(engine, out, sound->playing && !sound->paused ? 1u : 0u) : NMO_OK;
}

nmo_status_t eng_qop_is_paused(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                 eng_param_t *out)
{
    (void)src2;
    const eng_sound_t *sound = param_sound(engine, src1);
    return sound != NULL ? write_u32(engine, out, sound->paused ? 1u : 0u) : NMO_OK;
}

nmo_status_t eng_qop_is_looping(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                  eng_param_t *out)
{
    (void)src2;
    const eng_sound_t *sound = param_sound(engine, src1);
    const nmo_wavesound_state_t *state = sound != NULL ? eng_sound_state(engine, sound->id) : NULL;
    return state != NULL ? write_u32(engine, out, (state->state_flags & CK_WAVESOUND_LOOPED) != 0 ? 1u : 0u) : NMO_OK;
}

/* CKStringGetSoundFileNameWaveSound: the file it plays */
nmo_status_t eng_qop_get_sound_file_name(nmo_engine_t *engine, eng_param_t *src1,
                                           eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    const eng_sound_t *sound = param_sound(engine, src1);
    const char *file = sound != NULL ? eng_sound_file(engine, sound->id) : NULL;
    if (file == NULL) {
        return NMO_OK;
    }
    return eng_param_write(engine, out, file, strlen(file) + 1u);
}

/* CKIntGetFrequencyWaveSound: the samples a second of the file it plays */
nmo_status_t eng_qop_get_sampling_rate(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    const eng_sound_t *sound = param_sound(engine, src1);
    return sound != NULL ? write_u32(engine, out, eng_wave_sample_rate(engine, eng_sound_file(engine, sound->id))) : NMO_OK;
}

static const nmo_wavesound_state_t *param_wavesound(nmo_engine_t *engine, const eng_param_t *param)
{
    return (const nmo_wavesound_state_t *)param_state(engine, param, NMO_CID_WAVESOUND);
}

/* CKBoolGetFileStreamingWaveSound: the saved state's flag */
nmo_status_t eng_qop_is_streaming(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    (void)src2;
    const nmo_wavesound_state_t *sound = param_wavesound(engine, src1);
    return sound != NULL ? write_u32(engine, out, (sound->state_flags & CK_WAVESOUND_FILESTREAMED) != 0 ? 1u : 0u)
                         : NMO_OK;
}

/* CKVectorGetRelPositionWaveSound, CKVectorGetRelDirectionWaveSound: the saved 3D settings */
nmo_status_t eng_qop_get_relative_position(nmo_engine_t *engine, eng_param_t *src1,
                                             eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    const nmo_wavesound_state_t *sound = param_wavesound(engine, src1);
    return sound != NULL ? write_floats(engine, out, &sound->position.x, 3u) : NMO_OK;
}

nmo_status_t eng_qop_get_relative_direction(nmo_engine_t *engine, eng_param_t *src1,
                                              eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    const nmo_wavesound_state_t *sound = param_wavesound(engine, src1);
    return sound != NULL ? write_floats(engine, out, &sound->direction.x, 3u) : NMO_OK;
}

/* CKVectorGetConeWaveSound: the angles in radians, then the outside gain */
nmo_status_t eng_qop_get_cone(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                eng_param_t *out)
{
    (void)src2;
    const nmo_wavesound_state_t *sound = param_wavesound(engine, src1);
    if (sound == NULL) {
        return NMO_OK;
    }
    const float cone[3] = {sound->cone_in_angle * 0.017453292f, sound->cone_out_angle * 0.017453292f,
                           sound->cone_out_gain};
    return write_floats(engine, out, cone, 3u);
}

/* CK2dVectorGetMinMaxDistanceWaveSound */
nmo_status_t eng_qop_get_min_max(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                   eng_param_t *out)
{
    (void)src2;
    const nmo_wavesound_state_t *sound = param_wavesound(engine, src1);
    if (sound == NULL) {
        return NMO_OK;
    }
    const float distances[2] = {sound->min_distance, sound->max_distance};
    return write_floats(engine, out, distances, 2u);
}

/* CKVectorGetVelocityWaveSound: the velocity the sound manager last gave it */
nmo_status_t eng_qop_get_velocity(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    (void)src2;
    if (param_wavesound(engine, src1) == NULL) {
        return NMO_OK;
    }
    const eng_sound_t *sound = param_sound(engine, src1);
    const eng_vector_t velocity = sound != NULL ? (eng_vector_t){sound->velocity[0], sound->velocity[1],
                                                                 sound->velocity[2]}
                                                : (eng_vector_t){0.0f, 0.0f, 0.0f};
    return write_vector(engine, out, &velocity);
}

/* ============================================================================
 * Objects the registry has nothing for: 2D entities, curves, animations,
 * sounds, sprites, places, the level, and the render context's transforms
 * ============================================================================ */

static nmo_object_id_t param_id(const nmo_engine_t *engine, const eng_param_t *param)
{
    return (nmo_object_id_t)param_u32(engine, param);
}

/* CK2dEntityGetParent2dEntity: 0 for none */
nmo_status_t eng_qop_get_parent_2d(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                     eng_param_t *out)
{
    (void)src2;
    return write_u32(engine, out, eng_2d_parent(engine, param_id(engine, src1)));
}

/* CKFloatGetDistance2dEntity: between the top left corners, in render context pixels */
nmo_status_t eng_qop_get_distance_2d(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                       eng_param_t *out)
{
    const nmo_2dentity_state_t *a = eng_2d(engine, param_id(engine, src1));
    const nmo_2dentity_state_t *b = eng_2d(engine, param_id(engine, src2));
    if (a == NULL || b == NULL) {
        return NMO_OK;
    }
    const float dx = a->rect.left - b->rect.left, dy = a->rect.top - b->rect.top;
    return write_float(engine, out, (float)sqrt(dy * dy + dx * dx));
}

/* CKFloatGetLengthCurve, CKIntGetCountCurve */
nmo_status_t eng_qop_get_curve_length(nmo_engine_t *engine, eng_param_t *src1,
                                        eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    float length;
    nmo_object_id_t curve = param_object_of_class(engine, src1, NMO_CID_CURVE);
    return curve != 0 && eng_curve_length(engine, curve, &length) ? write_float(engine, out, length)
                                                                  : NMO_OK;
}

nmo_status_t eng_qop_get_curve_count(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                       eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t curve = param_object_of_class(engine, src1, NMO_CID_CURVE);
    if (curve == 0) {
        return NMO_OK;
    }
    const eng_curve_points_t *points = eng_curve_points(engine, curve);
    return write_u32(engine, out, points != NULL ? (uint32_t)points->count : 0u);
}

/* CKFloatGetLengthCurveCurvePoint: the point's length along its curve, when the curve is there */
nmo_status_t eng_qop_get_curve_point_length(nmo_engine_t *engine, eng_param_t *src1,
                                              eng_param_t *src2, eng_param_t *out)
{
    float length;
    if (param_id(engine, src1) == 0 || !nmo_world_has(engine->world, param_id(engine, src1))) {
        return NMO_OK;
    }
    nmo_object_id_t point = param_object_of_class(engine, src2, NMO_CID_CURVEPOINT);
    return point != 0 && eng_curve_point_length(engine, point, &length)
               ? write_float(engine, out, length)
               : NMO_OK;
}

/* CKFloatGetLengthAnimation: its length in frames */
nmo_status_t eng_qop_get_animation_length(nmo_engine_t *engine, eng_param_t *src1,
                                            eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    const nmo_animation_state_t *state =
        param_id(engine, src1) != 0 ? eng_animation_playback_state(engine, param_id(engine, src1)) : NULL;
    return state != NULL ? write_float(engine, out, eng_animation_length(state)) : NMO_OK;
}

/* CKFloatGetLengthWaveSound: CKWaveSound::GetSoundLength, whole milliseconds */
nmo_status_t eng_qop_get_sound_length(nmo_engine_t *engine, eng_param_t *src1,
                                        eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    const eng_sound_t *sound = param_sound(engine, src1);
    const nmo_wavesound_state_t *state = sound != NULL ? eng_sound_state(engine, sound->id) : NULL;
    return state != NULL ? write_float(engine, out, state->has_duration ? (float)state->duration : 0.0f) : NMO_OK;
}

/* CKWaveSound::GetSound3DInformation uses its own manager's listener and
 * returns the squared length after Transform (with the attachment as reference). */
nmo_status_t eng_qop_get_sound_distance(nmo_engine_t *engine, eng_param_t *src1,
                                          eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    const eng_sound_t *sound = param_sound(engine, src1);
    if (sound == NULL) return NMO_OK;
    nmo_object_id_t listener = eng_wave_listener(engine, sound);
    int32_t index = listener != 0 ? eng_entity_index(engine, listener) : -1;
    if (index < 0) {
        return NMO_OK;
    }
    const nmo_wavesound_state_t *state = eng_sound_state(engine, sound->id);
    if (state == NULL) return NMO_OK;
    const nmo_object_id_t attached = eng_sound_attached(engine, sound->id);
    int32_t ref = attached != 0 ? eng_entity_index(engine, attached) : -1;
    const eng_vector_t place = {state->position.x, state->position.y, state->position.z};
    eng_vector_t v;
    eng_entity_transform(engine, index, &v, &place, ref);
    const double x = v.x, y = v.y, z = v.z;
    return write_float(engine, out, (float)((x * x + y * y) + z * z));
}

/* CKIntGetCurrentTexture, CKIntGetCurrentSprite: the slot shown now */
nmo_status_t eng_qop_get_current_texture(nmo_engine_t *engine, eng_param_t *src1,
                                           eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t id = param_object_of_class(engine, src1, NMO_CID_TEXTURE);
    return id != 0 ? write_u32(engine, out, (uint32_t)nmo_engine_texture_current_slot(engine, id))
                   : NMO_OK;
}

nmo_status_t eng_qop_get_current_sprite(nmo_engine_t *engine, eng_param_t *src1,
                                          eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t id = param_object_of_class(engine, src1, NMO_CID_SPRITE);
    return id != 0 && eng_texture(engine, id) != NULL
        ? write_u32(engine, out, (uint32_t)eng_texture_current_slot(engine, id)) : NMO_OK;
}

/* CKIdGetObjectTypeObject: the class, 0 for no object */
nmo_status_t eng_qop_get_type_beobject(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    return write_u32(engine, out, nmo_world_class(engine->world, param_id(engine, src1)));
}

/* CKMaterialGetMaterialSprite3D: 0 for none */
nmo_status_t eng_qop_get_material_sprite3d(nmo_engine_t *engine, eng_param_t *src1,
                                             eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    return write_u32(engine, out, param_id(engine, src1) != 0 ? eng_sprite3d_material(engine, param_id(engine, src1)) : 0u);
}

/* CKPlaceGetPlace3DEntityPlace: the portal of the place leading to the entity's place, 0 for none */
nmo_status_t eng_qop_get_place_portal(nmo_engine_t *engine, eng_param_t *src1,
                                        eng_param_t *src2, eng_param_t *out)
{
    nmo_object_id_t other = param_id(engine, src1), place = param_id(engine, src2);
    const eng_portal_list_t *links =
        other != 0 && nmo_world_has(engine->world, other) && place != 0 ? eng_place_portals(engine, place) : NULL;
    for (size_t i = 0; links != NULL && i < links->count; i++) {
        if (NMO_ARRAY_DATA(eng_portal_link_t, links)[i].place == other) {
            return write_u32(engine, out, NMO_ARRAY_DATA(eng_portal_link_t, links)[i].portal);
        }
    }
    return write_u32(engine, out, 0u);
}

/* CKSceneGetCurrentSceneNoneNone: 0 while the level scene is the current one (it always is) */
nmo_status_t eng_qop_get_current_scene(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    (void)src1;
    (void)src2;
    return write_u32(engine, out, 0u);
}

/* CKLevelGetCurrentLevelNoneNone */
nmo_status_t eng_qop_get_current_level(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    (void)src1;
    (void)src2;
    nmo_object_id_t *ids = NULL;
    nmo_world_query_desc_t of_class = {.class_id = NMO_CID_LEVEL};
    size_t count = nmo_world_collect(engine->world, &of_class, &ids);
    nmo_object_id_t level = count > 0 ? ids[0] : 0;
    nmo_free(engine->host_allocator, ids);
    return level != 0 ? write_u32(engine, out, level) : NMO_OK;
}

/* CKRectGetBox3dEntity: CK3dEntity::GetRenderExtents */
nmo_status_t eng_qop_get_render_extents(nmo_engine_t *engine, eng_param_t *src1,
                                          eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    int32_t index = param_entity(engine, src1);
    if (index < 0) {
        return NMO_OK;
    }
    const nmo_rect_t *r = &eng_entity_render_const_at(engine, index)->render_extents;
    const float rect[4] = {r->left, r->top, r->right, r->bottom};
    return write_floats(engine, out, rect, 4u);
}

/* CK2dVectorTransformVector3dEntity: CKRenderContext::Transform of a point in the entity's space */
nmo_status_t eng_qop_transform_to_screen(nmo_engine_t *engine, eng_param_t *src1,
                                           eng_param_t *src2, eng_param_t *out)
{
    const eng_vector_t point = {param_component(engine, src1, 0), param_component(engine, src1, 1),
                                param_component(engine, src1, 2)};
    int32_t ref = param_entity(engine, src2);
    eng_vector_t world = point, screen;
    if (ref >= 0) {
        eng_entity_transform(engine, ref, &world, &point, -1);
    }
    eng_render_project(engine, &world, &screen);
    const float xy[2] = {screen.x, screen.y};
    return write_floats(engine, out, xy, 2u);
}

/*
 * CKVectorTransform2dVectorFloat: the screen point at that depth in front of
 * the attached camera, in the world. Both offsets are scaled by the
 * viewport's width; a perspective camera spreads them by tan(fov / 2) times
 * the depth, another by one over its zoom. Nothing without a camera.
 */
nmo_status_t eng_qop_transform_from_screen(nmo_engine_t *engine, eng_param_t *src1,
                                             eng_param_t *src2, eng_param_t *out)
{
    const float x = param_component(engine, src1, 0), y = param_component(engine, src1, 1);
    const float depth = param_float(engine, src2);
    nmo_object_id_t camera = eng_render_camera(engine);
    int32_t index = camera != 0 ? eng_entity_index(engine, camera) : -1;
    if (index < 0) {
        return NMO_OK;
    }
    int32_t viewport[4];
    eng_render_viewport(engine, viewport);
    const float left = (float)viewport[0], top = (float)viewport[1];
    const float right = left + (float)viewport[2], bottom = top + (float)viewport[3];
    const float width = right - left, inverse = 1.0f / width;
    const float sx = (float)((x - left - width * 0.5f) * inverse) * 2.0f;
    const float sy = (float)(((bottom - top) * 0.5f + top - y) * inverse) * 2.0f;
    uint32_t projection = 1;
    float fov = 0.5f, zoom = 1.0f;
    eng_camera_projection_type(engine, camera, &projection);
    eng_vector_t local;
    if (projection == 1u) {
        eng_camera_fov(engine, camera, &fov);
        const float t = (float)tan(fov * 0.5);
        local = (eng_vector_t){t * sx * depth, t * sy * depth, depth};
    } else {
        eng_camera_orthographic_zoom(engine, camera, &zoom);
        const float scale = 1.0f / zoom;
        local = (eng_vector_t){scale * sx, scale * sy, depth};
    }
    eng_vector_t world;
    eng_entity_transform(engine, index, &world, &local, -1);
    return write_floats(engine, out, &world.x, 3u);
}

/* VxRect::Transform(destScreenSize, srcScreenSize) */
nmo_status_t eng_qop_transform_rect_size(nmo_engine_t *engine, eng_param_t *src1,
                                           eng_param_t *src2, eng_param_t *out)
{
    const eng_screen_mode_t *mode = screen_mode(engine);
    const float dest[2] = {(float)mode->width, (float)mode->height};
    const float source[2] = {param_component(engine, src2, 0), param_component(engine, src2, 1)};
    float r[4];
    for (int i = 0; i < 4; i++) {
        r[i] = param_component(engine, src1, (size_t)i);
    }
    const float inverse_w = 1.0f / source[0], inverse_h = 1.0f / source[1];
    r[0] *= inverse_w * dest[0];
    r[1] *= inverse_h * dest[1];
    r[2] *= inverse_w * dest[0];
    r[3] *= inverse_h * dest[1];
    return write_floats(engine, out, r, 4u);
}

/* VxRect::Transform(destScreen, srcScreen), the destination the render context's (0, 0, w, h) */
nmo_status_t eng_qop_transform_rect_rect(nmo_engine_t *engine, eng_param_t *src1,
                                           eng_param_t *src2, eng_param_t *out)
{
    const eng_screen_mode_t *mode = screen_mode(engine);
    const float dest[4] = {0.0f, 0.0f, (float)mode->width, (float)mode->height};
    float r[4], s[4];
    for (int i = 0; i < 4; i++) {
        r[i] = param_component(engine, src1, (size_t)i);
        s[i] = param_component(engine, src2, (size_t)i);
    }
    const float inverse_w = 1.0f / (s[2] - s[0]), inverse_h = 1.0f / (s[3] - s[1]);
    const float n[4] = {(r[0] - s[0]) * inverse_w, (r[1] - s[1]) * inverse_h,
                        (r[2] - s[2]) * inverse_w, (r[3] - s[3]) * inverse_h};
    const float dw = dest[2] - dest[0], dh = dest[3] - dest[1];
    const float result[4] = {n[0] * dw + dest[0], n[1] * dh + dest[1], n[2] * dw + dest[2],
                             n[3] * dh + dest[3]};
    return write_floats(engine, out, result, 4u);
}

/* LayerTypeGetLayerByNameString (Grids.dll): CKGridManager::GetTypeFromName, 0 for none */
nmo_status_t eng_qop_get_layer_by_name(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    const char *name = param_string(engine, src1);
    return write_u32(engine, out, (uint32_t)eng_grid_type_from_name(engine, name != NULL ? name : ""));
}

/* BoolIsNoteActiveIntInt (MidiManager.dll): the note held on the channel */
nmo_status_t eng_qop_is_note_active(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                      eng_param_t *out)
{
    return write_u32(engine, out,
                     eng_midi_note_active(engine, (int32_t)param_u32(engine, src1), (int32_t)param_u32(engine, src2)) ? 1u : 0u);
}


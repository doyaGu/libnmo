/* CKCharacter playback, generated primary transitions and secondary gates. */
#include "animation_internal.h"
#include "object/builtin/nmo_character_schemas.h"
#include "object/nmo_class_ids.h"
#include "format/nmo_object.h"

#include <math.h>
#include <stdlib.h>

static const nmo_character_state_t *character_state(const nmo_engine_t *engine, nmo_object_id_t id)
{
    if (eng_destroyed(engine, id)) return NULL;
    nmo_world_row_t row;
    return nmo_world_resolve(engine->world, id, &row) && row.class_id == NMO_CID_CHARACTER ? nmo_world_row_get(&row, NMO_CID_CHARACTER) : NULL;
}

static void character_add(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)user;
    (void)world;
    eng_character_t *runtime = (eng_character_t *)data;
    runtime->id = id;
}

static void character_remove(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)user;
    (void)world;
    (void)id;
    eng_character_t *runtime = (eng_character_t *)data;
    for (size_t j = 0; j < runtime->secondary.count; j++) {
        nmo_array_dispose(&NMO_ARRAY_DATA(eng_secondary_animation_t, &runtime->secondary)[j].gate.bodies);
        nmo_array_dispose(&NMO_ARRAY_DATA(eng_secondary_animation_t, &runtime->secondary)[j].warp_gate.bodies);
    }
    nmo_array_dispose(&runtime->secondary);
    nmo_array_dispose(&runtime->secondary_warpers);
    *runtime = (eng_character_t){0};
}

static eng_character_t *character_runtime(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_characters_t *characters = eng_characters_state(engine);
    if (characters == NULL || characters->character_cid == 0 || character_state(engine, id) == NULL) {
        return NULL;
    }
    eng_character_t *runtime = (eng_character_t *)nmo_world_get_mut(
        engine->world, id, characters->character_cid);
    if (runtime != NULL) runtime->id = id;
    return runtime;
}

/* The character's references as the world keeps them: its root body part, floor reference,
   active animation and next one (m_RootBodyPart, m_FloorRef, m_ActiveAnimation, m_AnimDest) */
typedef enum character_ref { CH_ROOT, CH_FLOOR, CH_ACTIVE, CH_NEXT } character_ref_t;

static const nmo_ref_t *character_ref_field(const nmo_character_state_t *state, character_ref_t which)
{
    switch (which) {
    case CH_ROOT: return &state->root_body_part;
    case CH_FLOOR: return &state->floor_ref;
    case CH_ACTIVE: return &state->active_animation;
    default: return &state->anim_dest;
    }
}

static nmo_object_id_t ch_get(const nmo_engine_t *engine, const eng_character_t *runtime, character_ref_t which)
{
    const nmo_character_state_t *state = character_state(engine, runtime->id);
    return state != NULL ? nmo_world_ref(engine->world, runtime->id, character_ref_field(state, which)) : 0;
}

static void ch_set(nmo_engine_t *engine, const eng_character_t *runtime, character_ref_t which, nmo_object_id_t target)
{
    nmo_object_id_t id = runtime->id;
    nmo_character_state_t *state = character_state(engine, id) != NULL
        ? eng_world_layer_mut(engine->world, id, NMO_CID_CHARACTER) : NULL;
    if (state == NULL) return;
    nmo_ref_t ref = nmo_ref_from_id(0);
    if (target != 0 && !nmo_world_ref_to(engine->world, id, target, &ref)) ref = nmo_ref_from_id(0);
    *(nmo_ref_t *)character_ref_field(state, which) = ref;
}

#define ch_root(e, r) ch_get((e), (r), CH_ROOT)
#define ch_floor(e, r) ch_get((e), (r), CH_FLOOR)
#define ch_active(e, r) ch_get((e), (r), CH_ACTIVE)
#define ch_next(e, r) ch_get((e), (r), CH_NEXT)

/* CK_3DENTITY_CHARACTERDOPROCESS: the character processes itself each frame (its entity's flag) */
static bool ch_automatic(const nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t entity = eng_entity_index(engine, id);
    return entity >= 0 && (eng_entity_at(engine, entity)->entity_flags & CK_3DENTITY_CHARACTERDOPROCESS) != 0;
}

static void ch_set_automatic(nmo_engine_t *engine, nmo_object_id_t id, bool automatic)
{
    int32_t entity = eng_entity_index(engine, id);
    if (entity < 0) return;
    uint32_t *flags = &eng_entity_at(engine, entity)->entity_flags;
    *flags = automatic ? (*flags | CK_3DENTITY_CHARACTERDOPROCESS) : (*flags & ~(uint32_t)CK_3DENTITY_CHARACTERDOPROCESS);
}

nmo_object_id_t nmo_engine_character_root(nmo_engine_t *engine, nmo_object_id_t character)
{
    eng_character_t *runtime = character_runtime(engine,character);
    return runtime != NULL && eng_entity_index(engine,ch_root(engine, runtime)) >= 0 ? ch_root(engine, runtime) : 0;
}

/* Entry `i` of the world's animation list of a character as the character lists it, into *out: the
   animation, or 0 for an empty entry; false for an entry whose animation is gone (destroyed, or no
   animation), which the list skips */
static bool character_list_entry(const nmo_engine_t *engine, nmo_object_id_t character,
                                 const nmo_character_state_t *state, size_t i, nmo_object_id_t *out)
{
    const nmo_ref_t *ref = &((const nmo_ref_t *)state->animations.data)[i];
    nmo_object_id_t id = nmo_world_ref(engine->world, character, ref);
    if (id == 0 && ref->state != NMO_REF_RESOLVED) {
        *out = 0;
        return true;
    }
    *out = id;
    return id != 0 && eng_animation_state((nmo_engine_t *)engine, id) != NULL;
}

size_t eng_character_animation_count(nmo_engine_t *engine, nmo_object_id_t character)
{
    const nmo_character_state_t *state = character_runtime(engine, character) != NULL
        ? character_state(engine, character) : NULL;
    size_t kept = 0;
    nmo_object_id_t id = 0;
    for (size_t i = 0; state != NULL && i < state->animations.count; i++) {
        if (character_list_entry(engine, character, state, i, &id)) kept++;
    }
    return kept;
}

nmo_object_id_t eng_character_animation(nmo_engine_t *engine, nmo_object_id_t character, size_t index)
{
    const nmo_character_state_t *state = character_runtime(engine, character) != NULL
        ? character_state(engine, character) : NULL;
    nmo_object_id_t id = 0;
    for (size_t i = 0, listed = 0; state != NULL && i < state->animations.count; i++) {
        if (character_list_entry(engine, character, state, i, &id) && listed++ == index) return id;
    }
    return 0;
}

/* Whether the character lists `animation` */
static bool character_lists(const nmo_engine_t *engine, nmo_object_id_t character, nmo_object_id_t animation)
{
    const nmo_character_state_t *state = character_state(engine, character);
    nmo_object_id_t id = 0;
    for (size_t i = 0; state != NULL && i < state->animations.count; i++) {
        if (character_list_entry(engine, character, state, i, &id) && id == animation) return true;
    }
    return false;
}

size_t eng_character_bodypart_count(const nmo_engine_t *engine, nmo_object_id_t character)
{
    const nmo_character_state_t *state = character_state(engine,character);
    return state != NULL ? state->body_parts.count : 0;
}

nmo_object_id_t eng_character_bodypart(const nmo_engine_t *engine, nmo_object_id_t character, size_t index)
{
    const nmo_character_state_t *state = character_state(engine,character);
    if (state == NULL || index >= state->body_parts.count) return 0;
    nmo_object_id_t id = nmo_world_ref(engine->world,character,&((const nmo_character_part_t *)state->body_parts.data)[index].ref);
    return eng_entity_index(engine,id) >= 0 && nmo_type_registry_is_class_derived_from(engine->types,
        nmo_world_class(engine->world, id),NMO_CID_BODYPART) ? id : 0;
}

nmo_status_t eng_character_add_animation(nmo_engine_t *engine, nmo_object_id_t character, nmo_object_id_t animation)
{
    eng_character_t *runtime = character_runtime(engine,character);
    if (runtime == NULL || eng_animation_state(engine,animation) == NULL) return NMO_ERR_INVALID_ARGUMENT;
    bool keyed = nmo_world_class(engine->world, animation) == NMO_CID_KEYEDANIMATION;
    nmo_object_id_t root = 0;
    if (keyed && !eng_keyed_animation_update_root(engine,animation,ch_root(engine, runtime),&root)) return NMO_ERR_NOMEM;
    if (!character_lists(engine, character, animation)) {
        nmo_object_id_t old = eng_animation_character(engine,animation);
        if (!eng_animation_set_character(engine,animation,character)) return NMO_ERR_NOMEM;
        if (old != 0 && old != character && character_runtime(engine, old) != NULL) {
            /* CKCharacter::RemoveAnimation from the previous owner's list */
            nmo_character_state_t *previous = eng_world_layer_mut(engine->world, old, NMO_CID_CHARACTER);
            for (size_t i = previous != NULL ? previous->animations.count : 0; i-- > 0;) {
                if (nmo_world_ref(engine->world, old, &((const nmo_ref_t *)previous->animations.data)[i]) == animation) {
                    (void)nmo_array_remove(&previous->animations, i, NULL);
                }
            }
        }
        /* Initializing the previous owner can move the character table and the world's rows. */
        runtime = character_runtime(engine,character);
        nmo_character_state_t *state = runtime != NULL ? eng_world_layer_mut(engine->world, character, NMO_CID_CHARACTER) : NULL;
        nmo_ref_t ref = nmo_ref_from_id(0);
        if (state == NULL || !nmo_world_ref_to(engine->world, character, animation, &ref) ||
            nmo_array_append(&state->animations, &ref) != NMO_OK) {
            return NMO_ERR_NOMEM;
        }
    }
    if (keyed) {
        if (eng_entity_index(engine,ch_root(engine, runtime)) < 0) ch_set(engine, runtime, CH_ROOT, root);
        float frame = 0;
        if (eng_animation_frame(engine,animation,&frame)) eng_keyed_animation_center(engine,animation,frame);
    }
    return NMO_OK;
}

bool eng_character_automatic(nmo_engine_t *engine, nmo_object_id_t character)
{
    eng_character_t *runtime = character_runtime(engine, character);
    return runtime != NULL && ch_automatic(engine, character);
}

void eng_character_stop_automatic(nmo_engine_t *engine, nmo_object_id_t character)
{
    eng_character_t *runtime = character_runtime(engine,character);
    if (runtime != NULL) ch_set_automatic(engine, character, false);
}

bool eng_character_set_automatic(nmo_engine_t *engine, nmo_object_id_t character, bool automatic)
{
    eng_character_t *runtime = character_runtime(engine,character);
    if (runtime == NULL) return false;
    eng_object_t *entry = eng_beobject_find(engine, character);
    if (automatic && entry == NULL) {
        const nmo_character_state_t *st = character_state(engine, character);
        int32_t priority = st != NULL ? ((const nmo_beobject_state_t *)st)->priority : 0;
        entry = eng_beobject_ensure(engine, character);
        if (entry == NULL) return false;
        entry->priority = priority;
        entry->active = engine->started && eng_in_scene(engine, character);
    }
    ch_set_automatic(engine, character, automatic);
    if (automatic && engine->started && entry != NULL && entry->active &&
        !entry->listed && !entry->next_frame_asked)
        eng_object_next_frame(engine, character, 1);
    return true;
}

nmo_object_id_t eng_character_floor_reference(nmo_engine_t *engine, nmo_object_id_t character)
{
    eng_character_t *runtime = character_runtime(engine,character);
    return runtime != NULL && eng_entity_index(engine,ch_floor(engine, runtime)) >= 0 ? ch_floor(engine, runtime) : 0;
}

bool eng_character_set_floor_reference(nmo_engine_t *engine, nmo_object_id_t character, nmo_object_id_t floor)
{
    eng_character_t *runtime = character_runtime(engine,character);
    if (runtime == NULL || (floor != 0 && eng_entity_index(engine,floor) < 0)) return false;
    ch_set(engine, runtime, CH_FLOOR, floor);
    return true;
}

static nmo_status_t load_characters(nmo_engine_t *engine, void *manager_state, const eng_range_t *range)
{
    (void)manager_state;
    nmo_world_query_desc_t desc = eng_range_query(engine, range, NMO_CID_CHARACTER, false);
    nmo_object_id_t *ids = NULL; /* collected: a root written below may move the world's rows */
    size_t count = nmo_world_collect(engine->world, &desc, &ids);
    nmo_status_t status = NMO_OK;
    for (size_t i = 0; i < count && status == NMO_OK; i++) {
        nmo_object_id_t runtime_id = ids[i];
        eng_character_t *runtime = character_runtime(engine, runtime_id);
        if (runtime == NULL) {
            status = NMO_ERR_NOMEM;
            break;
        }
        /* RCKCharacter::Load: a character that stores no root body part takes its first child */
        int32_t entity = eng_entity_index(engine, runtime_id);
        if (ch_root(engine, runtime) == 0 && entity >= 0 && eng_entity_at(engine, entity)->first_child >= 0) {
            ch_set(engine, runtime, CH_ROOT, eng_entity_at(engine, eng_entity_at(engine, entity)->first_child)->id);
        }
        /* Automatic characters remain behavior-manager objects even without
         * scripts. Existing script owners retain their place and priority. */
        if (ch_automatic(engine, runtime_id) && eng_beobject_find(engine, runtime_id) == NULL) {
            const nmo_beobject_state_t *state = nmo_world_get(engine->world, runtime_id, NMO_CID_BEOBJECT);
            eng_object_t *entry = state != NULL ? eng_beobject_ensure(engine, runtime_id) : NULL;
            if (entry == NULL) {
                status = NMO_ERR_NOMEM;
                break;
            }
            entry->priority = state->priority;
        }
    }
    nmo_free(engine->host_allocator, ids);
    return status;
}

static void free_characters(nmo_engine_t *engine, void *manager_state)
{
    (void)engine;
    (void)manager_state;
}

void eng_copy_character(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target, bool copy_next)
{
    eng_character_t *from = character_runtime(engine, source);
    eng_character_t *copy = character_runtime(engine, target);
    if (from == NULL || copy == NULL) return;
    /* the world's copy of the row brings its references, mapped to the copies; a copy that does
       not take the next animation has none */
    if (!copy_next) ch_set(engine, copy, CH_NEXT, 0);
    copy->frame_dest = from->frame_dest;
}

nmo_object_id_t eng_character_active_animation(nmo_engine_t *engine, nmo_object_id_t character)
{
    eng_character_t *runtime = character_runtime(engine, character);
    return runtime != NULL && eng_animation_playback_state(engine, ch_active(engine, runtime)) != NULL ? ch_active(engine, runtime) : 0;
}

nmo_object_id_t eng_character_next_animation(nmo_engine_t *engine, nmo_object_id_t character)
{
    eng_character_t *runtime = character_runtime(engine, character);
    return runtime != NULL && eng_animation_playback_state(engine, ch_next(engine, runtime)) != NULL ? ch_next(engine, runtime) : 0;
}

static bool character_keyed(const nmo_engine_t *engine, nmo_object_id_t animation)
{
    return nmo_world_class(engine->world, animation) == NMO_CID_KEYEDANIMATION;
}

static void character_root_position(nmo_engine_t *engine, const eng_character_t *runtime)
{
    int32_t root = eng_entity_index(engine, ch_root(engine, runtime)), actor = eng_entity_index(engine, runtime->id);
    if (root < 0 || actor < 0) return;
    const eng_matrix_t *world = &eng_entity_at(engine, root)->world;
    eng_vector_t position = {world->m[3][0],world->m[3][1],world->m[3][2]};
    eng_entity_set_position(engine, actor, &position, -1, true);
}

static void character_align(nmo_engine_t *engine, eng_character_t *runtime)
{
    if (ch_active(engine, runtime) == 0) { character_root_position(engine, runtime); return; }
    if (!character_keyed(engine, ch_active(engine, runtime))) return;
    float frame = 0;
    eng_animation_frame(engine, ch_active(engine, runtime), &frame);
    int32_t actor = eng_entity_index(engine, runtime->id), root = eng_entity_index(engine, ch_root(engine, runtime));
    const nmo_animation_state_t *state = eng_animation_playback_state(engine, ch_active(engine, runtime));
    if (actor >= 0 && root >= 0 && state != NULL && (state->flags & CKANIMATION_ALIGNORIENTATION)) {
        eng_matrix_t turn, world;
        eng_animation_yaw(engine, eng_keyed_animation_root(engine, ch_active(engine, runtime)), frame, &turn);
        eng_matrix_multiply(&world, &turn, &eng_entity_at(engine, actor)->world);
        for (int c = 0; c < 3; c++) world.m[3][c] = eng_entity_at(engine, root)->world.m[3][c];
        eng_entity_set_world_matrix(engine, actor, &world, true);
    } else character_root_position(engine, runtime);
    eng_keyed_animation_center(engine, ch_active(engine, runtime), frame);
}

bool eng_character_align_root(nmo_engine_t *engine, nmo_object_id_t character)
{
    eng_character_t *runtime = character_runtime(engine,character);
    if (runtime == NULL) return false;
    character_align(engine,runtime);
    return true;
}

nmo_status_t eng_character_set_active_animation(nmo_engine_t *engine, nmo_object_id_t character, nmo_object_id_t animation)
{
    eng_character_t *runtime = character_runtime(engine, character);
    if (runtime == NULL || (animation != 0 && eng_animation_playback_state(engine, animation) == NULL)) return NMO_ERR_INVALID_ARGUMENT;
    ch_set(engine, runtime, CH_ACTIVE, animation);
    return NMO_OK;
}

nmo_object_id_t eng_character_warper(nmo_engine_t *engine, nmo_object_id_t character)
{
    eng_character_t *runtime = character_runtime(engine,character);
    if (runtime == NULL) return 0;
    if (runtime->warper != 0) return eng_animation_playback_state(engine,runtime->warper) != NULL ? runtime->warper : 0;
    nmo_object_id_t id = eng_create_related_object(engine,character,NMO_CID_KEYEDANIMATION);
    if (id == 0) return 0;
    nmo_keyedanimation_state_t *state = nmo_world_get_mut(engine->world, id, NMO_CID_KEYEDANIMATION);
    state->base.has_character = state->base.has_root_entity = state->base.has_data = 1;
    state->base.flags |= CKANIMATION_ALLOWTURN;
    if (!nmo_world_ref_to(engine->world,id,character,&state->base.character)) {
        nmo_engine_destroy_object(engine,id);
        return 0;
    }
    if (!nmo_world_ref_to(engine->world,id,ch_root(engine, runtime),&state->base.root_entity)) state->base.root_entity = nmo_ref_from_id(0);
    nmo_world_set_flags(engine->world, id, nmo_world_flags(engine->world, id) | CK_OBJECT_NOTTOBELISTEDANDSAVED);
    eng_keyed_animation_refresh(engine,id);
    eng_keyed_animation_set_root_entity(engine,id,ch_root(engine, runtime));
    runtime->warper = id;
    return id;
}

bool eng_character_warper_parameters(nmo_engine_t *engine, nmo_object_id_t character,
    uint32_t *mode, nmo_object_id_t *source, float *from, nmo_object_id_t *target, float *to)
{
    eng_character_t *runtime = character_runtime(engine,character);
    if (runtime == NULL) return false;
    if (mode != NULL) *mode = runtime->transition_mode;
    if (source != NULL) *source = eng_animation_playback_state(engine,runtime->source) != NULL ? runtime->source : 0;
    if (from != NULL) *from = runtime->frame_src;
    if (target != NULL) *target = eng_character_next_animation(engine,character);
    if (to != NULL) *to = runtime->frame_dest;
    return true;
}

static nmo_status_t character_start_warp(nmo_engine_t *engine, eng_character_t *runtime,
    nmo_object_id_t animation, uint32_t mode, float length)
{
    if (ch_next(engine, runtime) == animation) return NMO_OK;
    bool keyed = character_keyed(engine,animation);
    if (keyed && ch_active(engine, runtime) == animation) return NMO_ERR_INVALID_ARGUMENT;
    const nmo_animation_state_t *pending = eng_animation_playback_state(engine,ch_next(engine, runtime));
    if (ch_active(engine, runtime) == runtime->warper && pending != NULL && !(pending->flags & CKANIMATION_CANBEBREAK)) return NMO_OK;
    const nmo_animation_state_t *source = eng_animation_playback_state(engine,ch_active(engine, runtime));
    float frame, duration = eng_animation_length(source);
    if (!eng_animation_frame(engine,ch_active(engine, runtime),&frame) || !isfinite(frame) || !isfinite(duration) || duration < 0 || !isfinite(source->frame_rate)) return NMO_ERR_VALIDATION_FAILED;
    bool ready = (source->flags & CKANIMATION_CANBEBREAK) != 0;
    if (!ready) {
        if (source->flags & CKANIMATION_LINKTOFRAMERATE) ready = source->frame_rate < 0 ? frame == 0 : frame >= duration-.3f;
        else ready = frame == duration;
    }
    if (!ready) return NMO_OK;
    if (!keyed || !character_keyed(engine,ch_active(engine, runtime))) {
        ch_set(engine, runtime, CH_ACTIVE, animation);
        if (keyed) {
            eng_keyed_animation_center(engine,animation,0);
            eng_animation_set_step(engine,animation,0);
        }
        ch_set(engine, runtime, CH_NEXT, 0); runtime->frame_dest = 0;
        return NMO_OK;
    }
    if (eng_animation_character(engine,ch_active(engine, runtime)) != runtime->id) return NMO_ERR_INVALID_ARGUMENT;
    nmo_object_id_t warper = eng_character_warper(engine,runtime->id);
    if (warper == 0) return runtime->warper != 0 ? NMO_ERR_INVALID_ARGUMENT : NMO_ERR_NOMEM;
    /* Capture the old alignment so a failed builder leaves playback intact. */
    nmo_object_id_t active_anim = ch_active(engine, runtime);
    eng_keyed_animation_root(engine, active_anim);
    eng_animations_t *animations = eng_animations_state(engine);
    const eng_keyed_animation_t *active_keyed = animations != NULL && animations->keyed_cid != 0
        ? nmo_world_get(engine->world, active_anim, animations->keyed_cid)
        : NULL;
    nmo_vector_t offset = active_keyed != NULL ? active_keyed->offset : (nmo_vector_t){0};
    int32_t actor = eng_entity_index(engine,runtime->id);
    eng_matrix_t world;
    if (actor >= 0) world = eng_entity_at(engine, actor)->world;
    character_align(engine,runtime);
    float entry = 0;
    nmo_status_t status = eng_keyed_animation_transition(engine,warper,active_anim,animation,mode,length,0,&entry);
    if (status != NMO_OK) {
        if (actor >= 0) eng_entity_set_world_matrix(engine,actor,&world,true);
        eng_keyed_animation_t *active_keyed_mut = animations != NULL && animations->keyed_cid != 0
            ? nmo_world_get_mut(engine->world, active_anim, animations->keyed_cid)
            : NULL;
        if (active_keyed_mut != NULL) active_keyed_mut->offset = offset;
        return status;
    }
    eng_keyed_animation_center(engine,warper,0);
    eng_animation_set_step(engine,warper,0);
    runtime->source = ch_active(engine, runtime); runtime->frame_src = frame; runtime->transition_mode = mode;
    ch_set(engine, runtime, CH_ACTIVE, warper); ch_set(engine, runtime, CH_NEXT, animation); runtime->frame_dest = entry;
    return NMO_OK;
}

nmo_status_t eng_character_set_next_animation(nmo_engine_t *engine, nmo_object_id_t character, nmo_object_id_t animation, uint32_t mode)
{
    return eng_character_set_next_animation_warp(engine,character,animation,mode,0);
}

nmo_status_t eng_character_set_next_animation_warp(nmo_engine_t *engine, nmo_object_id_t character, nmo_object_id_t animation, uint32_t mode, float length)
{
    eng_character_t *runtime = character_runtime(engine, character);
    if (runtime == NULL || !isfinite(length)) return NMO_ERR_INVALID_ARGUMENT;
    const nmo_animation_state_t *source = eng_animation_playback_state(engine, ch_active(engine, runtime));
    if (source == NULL) ch_set(engine, runtime, CH_ACTIVE, 0);
    if (animation == 0) {
        ch_set(engine, runtime, CH_NEXT, 0);
        if (source != NULL && (source->flags & CKANIMATION_CANBEBREAK)) ch_set(engine, runtime, CH_ACTIVE, 0);
        return NMO_ERR_INVALID_ARGUMENT;
    }
    const nmo_animation_state_t *target = eng_animation_playback_state(engine, animation);
    if (target == NULL || eng_animation_character(engine,animation) != character) return NMO_ERR_INVALID_ARGUMENT;
    if (mode & CK_TRANSITION_FROMANIMATION) {
        uint32_t preset = (target->flags & CKANIMATION_TRANSITION_ALL) >> 8;
        if (preset != 0) mode = preset;
    }
    if (ch_active(engine, runtime) == 0) {
        eng_animation_set_step(engine, animation, 0);
        if (character_keyed(engine, animation)) eng_keyed_animation_center(engine, animation, 0);
        eng_animation_set_step(engine, animation, 0);
        ch_set(engine, runtime, CH_NEXT, animation);
    } else {
        float step = 0;
        eng_animation_current_step(engine, ch_active(engine, runtime), &step);
        if ((mode & CK_TRANSITION_LOOPIFEQUAL) && animation == ch_active(engine, runtime)) {
            if (step > 0.3f) { ch_set(engine, runtime, CH_NEXT, animation); runtime->frame_dest = 0; }
            return NMO_OK;
        }
        if (((mode & CK_TRANSITION_FROMNOW) && (source->flags & CKANIMATION_CANBEBREAK)) || step == 0) {
            if (animation == ch_active(engine, runtime)) ch_set(engine, runtime, CH_NEXT, animation);
            else {
                character_align(engine, runtime);
                ch_set(engine, runtime, CH_ACTIVE, animation);
                if (character_keyed(engine, animation)) eng_keyed_animation_center(engine, animation, 0);
                eng_animation_set_step(engine, animation, 0);
                ch_set(engine, runtime, CH_NEXT, 0);
            }
        } else if (mode & CK_TRANSITION_TOSTART) ch_set(engine, runtime, CH_NEXT, animation);
        else if (mode & CK_TRANSITION_WARPMASK) return character_start_warp(engine,runtime,animation,mode,length);
        else ch_set(engine, runtime, CH_NEXT, animation);
    }
    runtime->frame_dest = 0;
    return NMO_OK;
}

/* Finish root translation in the source's old world basis, then transfer yaw.
 * The source cursor remains logical state even after displaying its endpoint. */
static void character_terminal(nmo_engine_t *engine, eng_character_t *runtime, float current, float endpoint)
{
    if (!character_keyed(engine, ch_active(engine, runtime))) { character_align(engine, runtime); return; }
    float step = 0;
    eng_animation_current_step(engine, ch_active(engine, runtime), &step);
    nmo_object_id_t channel = eng_keyed_animation_root(engine, ch_active(engine, runtime));
    int32_t root = eng_entity_index(engine, ch_root(engine, runtime)), actor = eng_entity_index(engine, runtime->id);
    if (channel != 0 && root >= 0 && actor >= 0) {
        eng_vector_t position = {eng_entity_at(engine, root)->world.m[3][0],eng_entity_at(engine, root)->world.m[3][1],eng_entity_at(engine, root)->world.m[3][2]};
        nmo_vector_t from = {0}, to = {0};
        eng_animation_position(engine, channel, current, &from);
        eng_animation_position(engine, channel, endpoint, &to);
        float length = eng_animation_length(eng_animation_playback_state(engine, ch_active(engine, runtime)));
        eng_object_animation_apply_step(engine, channel, endpoint == 0 || length <= 0 ? 0.0f : 1.0f, ch_active(engine, runtime));
        eng_entity_set_position(engine, root, &position, -1, false);
        eng_vector_t delta = {to.x-from.x,to.y-from.y,to.z-from.z};
        eng_entity_translate(engine, root, &delta, actor, false);
        character_root_position(engine, runtime);
    }
    eng_animation_set_current_step(engine, ch_active(engine, runtime), endpoint == 0 ? 0.0f : 1.0f);
    character_align(engine, runtime);
    eng_animation_set_current_step(engine, ch_active(engine, runtime), step);
}

static float character_remainder(const nmo_animation_state_t *source, const nmo_animation_state_t *target,
                                  float remaining, float advance, float delta)
{
    bool a = (source->flags & CKANIMATION_LINKTOFRAMERATE) != 0, b = (target->flags & CKANIMATION_LINKTOFRAMERATE) != 0;
    if (a && b && source->frame_rate != 0) remaining *= target->frame_rate/source->frame_rate;
    else if (a != b && remaining != 0 && advance != 0) {
        remaining /= advance;
        if (b) remaining *= delta*target->frame_rate*0.001f;
    }
    return remaining;
}

static bool character_secondary_bodies(nmo_engine_t *engine, eng_secondary_gate_t *gate)
{
    if (!character_keyed(engine, gate->animation)) return true;
    const nmo_keyedanimation_state_t *state = nmo_world_get(engine->world, gate->animation, NMO_CID_KEYEDANIMATION);
    for (uint32_t i = 0; state->animation_ids != NULL && i < state->animation_count; i++) {
        nmo_object_id_t channel = nmo_world_ref(engine->world, gate->animation, &state->animation_ids[i]);
        nmo_world_row_t object_row;
        nmo_world_resolve(engine->world, channel, &object_row);
        if (object_row.class_id != NMO_CID_OBJECTANIMATION) continue;
        nmo_object_id_t body = eng_object_animation_entity(engine,channel);
        if (!nmo_type_registry_is_class_derived_from(engine->types, nmo_world_class(engine->world, body), NMO_CID_BODYPART)) continue;
        nmo_object_id_t *slot = NULL;
        if (!NMO_ARRAY_PUSH(&gate->bodies, engine->world_allocator, slot)) return false;
        *slot = body;
    }
    return true;
}

/* Retain the claimed targets so deleting a channel cannot leave a stale gate.
 * Releasing an older secondary must preserve a later secondary's ownership. */
static void character_secondary_gate(nmo_engine_t *engine, const eng_secondary_gate_t *gate, bool claim)
{
    for (size_t i = 0; i < gate->bodies.count; i++) {
        int32_t body = eng_entity_index(engine, NMO_ARRAY_DATA(nmo_object_id_t, &gate->bodies)[i]);
        if (body < 0) continue;
        if (claim || eng_entity_at(engine, body)->exclusive_animation == gate->animation) {
            eng_entity_at(engine, body)->exclusive_animation = claim ? gate->animation : 0;
        }
    }
}

static void character_remove_secondary(nmo_engine_t *engine, eng_character_t *runtime, size_t index)
{
    character_secondary_gate(engine, &NMO_ARRAY_DATA(eng_secondary_animation_t, &runtime->secondary)[index].gate, false);
    character_secondary_gate(engine, &NMO_ARRAY_DATA(eng_secondary_animation_t, &runtime->secondary)[index].warp_gate, false);
    nmo_array_dispose(&NMO_ARRAY_DATA(eng_secondary_animation_t, &runtime->secondary)[index].gate.bodies);
    nmo_array_dispose(&NMO_ARRAY_DATA(eng_secondary_animation_t, &runtime->secondary)[index].warp_gate.bodies);
    runtime->secondary.count--;
    memmove(&NMO_ARRAY_DATA(eng_secondary_animation_t, &runtime->secondary)[index],
            &NMO_ARRAY_DATA(eng_secondary_animation_t, &runtime->secondary)[index+1],
            (runtime->secondary.count - index) * sizeof(eng_secondary_animation_t));
}

nmo_status_t eng_character_play_secondary(nmo_engine_t *engine, nmo_object_id_t character,
                                          nmo_object_id_t animation, float frame, uint32_t flags, uint32_t loops)
{
    return eng_character_play_secondary_warp(engine,character,animation,frame,flags,0,loops);
}

static bool character_owned_keyed(nmo_engine_t *engine, eng_character_t *runtime, nmo_object_id_t animation)
{
    const nmo_animation_state_t *state = eng_animation_playback_state(engine,animation);
    return state != NULL && character_keyed(engine,animation) && eng_animation_character(engine,animation) == runtime->id;
}

static nmo_object_id_t character_secondary_warper(nmo_engine_t *engine, eng_character_t *runtime)
{
    for (size_t i = 0; i < runtime->secondary_warpers.count; i++) {
        nmo_object_id_t id = NMO_ARRAY_DATA(nmo_object_id_t, &runtime->secondary_warpers)[i];
        if (eng_animation_playback_state(engine,id) == NULL) continue;
        bool used = false;
        for (size_t j = 0; j < runtime->secondary.count; j++) if (NMO_ARRAY_DATA(eng_secondary_animation_t, &runtime->secondary)[j].warper == id) used = true;
        if (!used) return id;
    }
    if (!NMO_ARRAY_RESERVE(nmo_object_id_t, &runtime->secondary_warpers, runtime->secondary_warpers.count+1, engine->world_allocator)) return 0;
    nmo_object_id_t id = eng_create_related_object(engine,runtime->id,NMO_CID_KEYEDANIMATION);
    if (id == 0) return 0;
    nmo_keyedanimation_state_t *state = nmo_world_get_mut(engine->world, id, NMO_CID_KEYEDANIMATION);
    state->base.flags |= CKANIMATION_SECONDARYWARPER;
    NMO_ARRAY_DATA(nmo_object_id_t, &runtime->secondary_warpers)[runtime->secondary_warpers.count++] = id;
    return id;
}

nmo_status_t eng_character_play_secondary_warp(nmo_engine_t *engine, nmo_object_id_t character,
    nmo_object_id_t animation, float frame, uint32_t flags, float warp_length, uint32_t loops)
{
    eng_character_t *runtime = character_runtime(engine, character);
    const nmo_animation_state_t *state = eng_animation_playback_state(engine, animation);
    if (runtime == NULL || state == NULL || eng_animation_character(engine,animation) != character ||
        !isfinite(frame) || !isfinite(warp_length)) return NMO_ERR_INVALID_ARGUMENT;
    if (flags & CKSECONDARYANIMATION_FROMANIMATION) {
        uint32_t preset = (state->flags & CKANIMATION_SECONDARY_ALL) >> 16;
        if (preset != 0) flags = preset;
    }
    for (size_t i = 0; i < runtime->secondary.count; i++) if (NMO_ARRAY_DATA(eng_secondary_animation_t, &runtime->secondary)[i].id == animation) return NMO_OK;
    float length = eng_animation_length(state);
    if (!isfinite(length) || length < 0) return NMO_ERR_VALIDATION_FAILED;
    eng_secondary_animation_t entry = {.id=animation,.flags=flags,.loops=loops,.starting_frame=frame,.gate={.animation=animation}};
    if (!character_secondary_bodies(engine, &entry.gate) ||
        !NMO_ARRAY_RESERVE(eng_secondary_animation_t, &runtime->secondary, runtime->secondary.count+1, engine->world_allocator)) {
        nmo_array_dispose(&entry.gate.bodies);
        return NMO_ERR_NOMEM;
    }
    nmo_status_t status = NMO_OK;
    bool warp = (flags & CKSECONDARYANIMATION_DOWARP) && character_keyed(engine,animation) &&
        ch_active(engine, runtime) != animation && character_owned_keyed(engine,runtime,ch_active(engine, runtime));
    if (warp) {
        entry.warper = character_secondary_warper(engine,runtime);
        float target_frame = 0.0f;
        status = entry.warper != 0 ? eng_keyed_animation_transition(engine,entry.warper,ch_active(engine, runtime),animation,0,warp_length,frame,&target_frame) : NMO_ERR_NOMEM;
        entry.warp_gate.animation = entry.warper;
        if (status == NMO_OK && !character_secondary_bodies(engine,&entry.warp_gate)) status = NMO_ERR_NOMEM;
        if (status == NMO_OK && !eng_animation_set_frame(engine,entry.warper,0)) status = NMO_ERR_VALIDATION_FAILED;
        if (status == NMO_OK) {
            entry.phase = ENG_SECONDARY_ENTERING;
            entry.warp_length = warp_length;
            character_secondary_gate(engine,&entry.warp_gate,true);
        }
    } else {
        /* The entry pose is sampled before claiming exclusive bone ownership. */
        if (!eng_animation_set_frame(engine,animation,frame)) status = NMO_ERR_VALIDATION_FAILED;
        else character_secondary_gate(engine,&entry.gate,true);
    }
    if (status != NMO_OK) {
        nmo_array_dispose(&entry.gate.bodies);
        nmo_array_dispose(&entry.warp_gate.bodies);
        return status;
    }
    NMO_ARRAY_DATA(eng_secondary_animation_t, &runtime->secondary)[runtime->secondary.count++] = entry;
    return NMO_OK;
}

static nmo_status_t character_secondary_refresh_gate(nmo_engine_t *engine, eng_secondary_animation_t *entry, bool claim)
{
    eng_secondary_gate_t gate = {.animation=entry->warper};
    if (!character_secondary_bodies(engine,&gate)) { nmo_array_dispose(&gate.bodies); return NMO_ERR_NOMEM; }
    character_secondary_gate(engine,&entry->warp_gate,false);
    nmo_array_dispose(&entry->warp_gate.bodies);
    entry->warp_gate = gate;
    if (claim) character_secondary_gate(engine,&entry->warp_gate,true);
    return NMO_OK;
}

static void character_secondary_clock(nmo_engine_t *engine, nmo_object_id_t warper, bool linked, float rate)
{
    /* Its state may be what is written below */
    if (nmo_world_get_mut(engine->world, warper, NMO_CID_ANIMATION) == NULL) return;
    nmo_animation_state_t *state = (nmo_animation_state_t *)eng_animation_playback_state(engine,warper);
    state->flags = (state->flags & ~CKANIMATION_LINKTOFRAMERATE) | (linked ? CKANIMATION_LINKTOFRAMERATE : 0);
    state->frame_rate = rate;
}

typedef struct character_return_target {
    nmo_object_id_t id, track;
    float frame, rate;
    bool linked;
} character_return_target_t;

static nmo_status_t character_secondary_target(nmo_engine_t *engine, eng_character_t *runtime,
    float warp_length, character_return_target_t *target)
{
    const nmo_animation_state_t *active = eng_animation_playback_state(engine,ch_active(engine, runtime));
    float frame, length = eng_animation_length(active), duration = fmaxf(warp_length,1);
    if (!eng_animation_frame(engine,ch_active(engine, runtime),&frame) || !isfinite(frame) ||
        !isfinite(length) || length < 0 || !isfinite(active->frame_rate)) return NMO_ERR_VALIDATION_FAILED;
    *target = (character_return_target_t){.id=ch_active(engine, runtime),.frame=frame+warp_length,
        .linked=(active->flags & CKANIMATION_LINKTOFRAMERATE) != 0,.rate=active->frame_rate};
    if (!isfinite(target->frame)) return NMO_ERR_VALIDATION_FAILED;
    if (length > 0) {
        if (target->linked && target->rate == 0) target->frame = frame;
        else if (target->linked && target->rate < 0) {
            target->frame = frame-duration;
            if (target->frame < 0) {
                if (ch_next(engine, runtime) == ch_active(engine, runtime)) target->frame += length;
                if (target->frame < 0) target->frame = 0;
            }
        } else if (target->frame > length) {
            target->frame = fmodf(target->frame,length);
            if (target->frame == 0) target->frame = length;
        }
    } else target->frame = 0;
    const nmo_animation_state_t *queued = eng_animation_playback_state(engine,ch_next(engine, runtime));
    bool distinct = ch_next(engine, runtime) != ch_active(engine, runtime) && character_owned_keyed(engine,runtime,ch_next(engine, runtime));
    bool queued_linked = distinct && (queued->flags & CKANIMATION_LINKTOFRAMERATE);
    if (length > 0 && target->linked && target->rate != 0 && queued_linked) {
        float future = frame+(target->rate < 0 ? -duration : duration);
        bool crossing = target->rate < 0 ? future < 0 : future >= length &&
            (frame != length || (active->flags & CKANIMATION_CANBEBREAK));
        if (crossing) {
            float queued_length = eng_animation_length(queued);
            if (!isfinite(queued_length) || queued_length < 0 || !isfinite(queued->frame_rate)) return NMO_ERR_VALIDATION_FAILED;
            float remaining = target->rate < 0 ? future : future-length;
            float entry = runtime->frame_dest+remaining*(queued->frame_rate/target->rate);
            if (!isfinite(entry)) return NMO_ERR_VALIDATION_FAILED;
            target->id = ch_next(engine, runtime);
            target->frame = fminf(fmaxf(entry,0),queued_length);
        }
    }
    bool held = frame == length && !(active->flags & CKANIMATION_CANBEBREAK) && !(target->linked && target->rate < 0);
    if (held || (distinct && target->linked != queued_linked)) {
        target->track = ch_active(engine, runtime);
        target->frame = frame;
    }
    return NMO_OK;
}

static nmo_status_t character_secondary_return(nmo_engine_t *engine, eng_character_t *runtime,
    eng_secondary_animation_t *entry, float length, bool *warped)
{
    *warped = entry->phase == ENG_SECONDARY_LEAVING;
    if (*warped || !character_owned_keyed(engine,runtime,ch_active(engine, runtime))) return NMO_OK;
    nmo_object_id_t from = entry->phase == ENG_SECONDARY_PLAYING ? entry->id : entry->warper;
    if (from == ch_active(engine, runtime) || !character_owned_keyed(engine,runtime,from)) return NMO_OK;
    character_return_target_t target;
    nmo_status_t status = character_secondary_target(engine,runtime,length,&target);
    if (status != NMO_OK) return status;
    if (eng_animation_playback_state(engine,entry->warper) == NULL) entry->warper = character_secondary_warper(engine,runtime);
    if (entry->warper == 0) return NMO_ERR_NOMEM;
    float ignored;
    if (from == target.id) {
        float frame = 0;
        eng_animation_frame(engine,ch_active(engine, runtime),&frame);
        status = eng_keyed_animation_transition(engine,entry->warper,from,ch_active(engine, runtime),0,length,frame,&ignored);
        if (status == NMO_OK) {
            eng_animation_set_current_step(engine,entry->warper,0);
            from = entry->warper;
        }
    }
    if (status == NMO_OK) status = eng_keyed_animation_transition(engine,entry->warper,from,target.id,0,length,target.frame,&ignored);
    if (status == NMO_OK) status = character_secondary_refresh_gate(engine,entry,false);
    if (status != NMO_OK) return status;
    if (target.id != ch_active(engine, runtime)) character_secondary_clock(engine,entry->warper,target.linked,fabsf(target.rate));
    if (!eng_animation_set_frame(engine,entry->warper,0)) return NMO_ERR_VALIDATION_FAILED;
    character_secondary_gate(engine,&entry->warp_gate,true);
    entry->flags |= CKSECONDARYANIMATION_DOWARP;
    entry->warp_length = length;
    entry->track = target.track;
    entry->phase = ENG_SECONDARY_LEAVING;
    *warped = true;
    return NMO_OK;
}

nmo_status_t eng_character_stop_secondary(nmo_engine_t *engine, nmo_object_id_t character, nmo_object_id_t animation)
{
    return eng_character_stop_secondary_warp(engine,character,animation,false,0);
}

nmo_status_t eng_character_stop_secondary_from_animation(nmo_engine_t *engine, nmo_object_id_t character,
    nmo_object_id_t animation, float length)
{
    const nmo_animation_state_t *state = eng_animation_playback_state(engine,animation);
    uint32_t flags = state != NULL ? (state->flags & CKANIMATION_SECONDARY_ALL)>>16 : 0;
    return eng_character_stop_secondary_warp(engine,character,animation,(flags & CKSECONDARYANIMATION_DOWARP) != 0,length);
}

nmo_status_t eng_character_stop_secondary_warp(nmo_engine_t *engine, nmo_object_id_t character,
    nmo_object_id_t animation, bool warp, float length)
{
    eng_character_t *runtime = character_runtime(engine, character);
    if (runtime == NULL || animation == 0 || !isfinite(length)) return NMO_ERR_INVALID_ARGUMENT;
    const nmo_animation_state_t *state = eng_animation_playback_state(engine, animation);
    if (state != NULL && eng_animation_character(engine,animation) != character) return NMO_ERR_INVALID_ARGUMENT;
    for (size_t i = 0; i < runtime->secondary.count; i++) {
        if (NMO_ARRAY_DATA(eng_secondary_animation_t, &runtime->secondary)[i].id == animation) {
            bool warped = false;
            if (warp && state != NULL) {
                nmo_status_t status = character_secondary_return(engine,runtime,&NMO_ARRAY_DATA(eng_secondary_animation_t, &runtime->secondary)[i],length,&warped);
                if (status != NMO_OK) return status;
            }
            if (!warped) character_remove_secondary(engine,runtime,i);
            return NMO_OK;
        }
    }
    return state != NULL ? NMO_OK : NMO_ERR_INVALID_ARGUMENT;
}

void eng_character_flush_secondary(nmo_engine_t *engine, nmo_object_id_t character)
{
    eng_character_t *runtime = character_runtime(engine, character);
    if (runtime != NULL) while (runtime->secondary.count != 0) character_remove_secondary(engine, runtime, runtime->secondary.count-1);
}

size_t eng_character_secondary_count(nmo_engine_t *engine, nmo_object_id_t character)
{
    eng_character_t *runtime = character_runtime(engine, character);
    return runtime != NULL ? runtime->secondary.count : 0;
}

nmo_object_id_t eng_character_secondary_animation(nmo_engine_t *engine, nmo_object_id_t character, size_t index)
{
    eng_character_t *runtime = character_runtime(engine, character);
    nmo_object_id_t id = runtime != NULL && index < runtime->secondary.count ? NMO_ARRAY_DATA(eng_secondary_animation_t, &runtime->secondary)[index].id : 0;
    return eng_animation_playback_state(engine,id) != NULL ? id : 0;
}

nmo_object_id_t eng_character_secondary_warper(nmo_engine_t *engine, nmo_object_id_t character, size_t index)
{
    eng_character_t *runtime = character_runtime(engine, character);
    nmo_object_id_t id = runtime != NULL && index < runtime->secondary.count ? NMO_ARRAY_DATA(eng_secondary_animation_t, &runtime->secondary)[index].warper : 0;
    return eng_animation_playback_state(engine,id) != NULL ? id : 0;
}

static nmo_status_t character_process_secondary(nmo_engine_t *engine, eng_character_t *runtime, float delta)
{
    for (size_t i = 0; i < runtime->secondary.count;) {
        eng_secondary_animation_t *entry = &NMO_ARRAY_DATA(eng_secondary_animation_t, &runtime->secondary)[i];
        if (entry->phase == ENG_SECONDARY_LEAVING) {
            const nmo_animation_state_t *warp = eng_animation_playback_state(engine,entry->warper);
            float next;
            if (warp == NULL) { character_remove_secondary(engine,runtime,i); continue; }
            float duration = eng_animation_length(warp);
            if (!eng_animation_next_frame(engine,entry->warper,delta,&next)) return NMO_ERR_VALIDATION_FAILED;
            bool live = false;
            if (entry->track != 0) {
                bool stopped = eng_animation_playback_state(engine,ch_active(engine, runtime)) == NULL;
                nmo_object_id_t target = stopped ? entry->track : ch_active(engine, runtime);
                if (character_owned_keyed(engine,runtime,target) && target != entry->warper) {
                    const nmo_animation_state_t *state = eng_animation_playback_state(engine,target);
                    bool linked = (warp->flags & CKANIMATION_LINKTOFRAMERATE) != 0;
                    float rate = warp->frame_rate, frame = 0, step = 0;
                    eng_animation_frame(engine,target,&frame);
                    if (stopped) frame = (state->flags & CKANIMATION_LINKTOFRAMERATE) && state->frame_rate < 0 ? 0 : eng_animation_length(state);
                    eng_animation_current_step(engine,entry->warper,&step);
                    eng_animation_set_current_step(engine,entry->warper,0);
                    float ignored;
                    nmo_status_t status = eng_keyed_animation_transition(engine,entry->warper,entry->warper,target,0,duration,frame,&ignored);
                    if (status != NMO_OK) { eng_animation_set_current_step(engine,entry->warper,step); return status; }
                    character_secondary_clock(engine,entry->warper,linked,rate);
                    status = character_secondary_refresh_gate(engine,entry,true);
                    if (status != NMO_OK) return status;
                    if (!eng_animation_set_frame(engine,entry->warper,fminf(next,duration))) return NMO_ERR_VALIDATION_FAILED;
                    entry->track = target;
                    live = true;
                }
            }
            if (next <= duration) {
                if (!live && !eng_animation_set_frame(engine,entry->warper,next)) return NMO_ERR_VALIDATION_FAILED;
                i++;
            } else character_remove_secondary(engine,runtime,i);
            continue;
        }
        if (entry->phase == ENG_SECONDARY_ENTERING) {
            const nmo_animation_state_t *warp = eng_animation_playback_state(engine,entry->warper);
            float current, next;
            if (warp == NULL) { character_remove_secondary(engine,runtime,i); continue; }
            if (!eng_animation_frame(engine,entry->warper,&current) || !eng_animation_next_frame(engine,entry->warper,delta,&next)) return NMO_ERR_VALIDATION_FAILED;
            float remaining = next-eng_animation_length(warp);
            if (remaining <= 0) {
                if (!eng_animation_set_frame(engine,entry->warper,next)) return NMO_ERR_VALIDATION_FAILED;
            } else {
                const nmo_animation_state_t *source = eng_animation_playback_state(engine,entry->id);
                if (source == NULL) { character_remove_secondary(engine,runtime,i); continue; }
                remaining = character_remainder(warp,source,remaining,next-current,delta);
                character_secondary_gate(engine,&entry->gate,true);
                if (!eng_animation_set_frame(engine,entry->id,entry->starting_frame+remaining)) return NMO_ERR_VALIDATION_FAILED;
                entry->phase = ENG_SECONDARY_PLAYING;
            }
            i++;
            continue;
        }
        const nmo_animation_state_t *state = eng_animation_playback_state(engine, entry->id);
        if (state == NULL) { character_remove_secondary(engine, runtime, i); continue; }
        float length = eng_animation_length(state), next;
        if (!isfinite(length) || length < 0 || !eng_animation_next_frame(engine, entry->id, delta, &next)) return NMO_ERR_VALIDATION_FAILED;
        bool reverse_end = next < 0;
        if (!reverse_end && next <= length) {
            if (!eng_animation_set_frame(engine, entry->id, next)) return NMO_ERR_VALIDATION_FAILED;
            i++;
            continue;
        }
        float terminal = reverse_end ? 0 : length;
        float loop_frame = reverse_end ? next : next-length;
        double completed = 1;
        if (length > 0 && (entry->flags & (CKSECONDARYANIMATION_LOOP | CKSECONDARYANIMATION_LOOPNTIMES))) {
            loop_frame = fmodf(next, length);
            if (reverse_end) {
                completed = ceil(-(double)next/length);
                if (loop_frame < 0) loop_frame += length;
            } else {
                completed = floor((double)next/length);
                if (loop_frame == 0) { loop_frame = length; completed -= 1; }
            }
        }
        bool remove = false;
        float pose = terminal;
        if (entry->flags & CKSECONDARYANIMATION_LOOP) pose = loop_frame;
        else if (entry->flags & CKSECONDARYANIMATION_LOOPNTIMES) {
            if (completed < entry->loops) { entry->loops -= (uint32_t)completed; pose = loop_frame; }
            else {
                entry->loops = 0;
                if (entry->flags & CKSECONDARYANIMATION_LASTFRAME) entry->flags &= ~CKSECONDARYANIMATION_LOOPNTIMES;
                else remove = true;
            }
        } else if (!(entry->flags & CKSECONDARYANIMATION_LASTFRAME)) remove = true;
        /* Forward one-shots keep the last applied pose on expiry; reverse
         * playback samples its first pose before releasing its bones. */
        if ((!remove || reverse_end) && !eng_animation_set_frame(engine, entry->id, remove ? 0 : pose)) return NMO_ERR_VALIDATION_FAILED;
        if (remove && (entry->flags & CKSECONDARYANIMATION_DOWARP)) {
            bool warped;
            nmo_status_t status = character_secondary_return(engine,runtime,entry,entry->warp_length,&warped);
            if (status != NMO_OK) return status;
            if (warped) { i++; continue; }
        }
        if (remove) character_remove_secondary(engine, runtime, i);
        else i++;
    }
    return NMO_OK;
}

nmo_status_t eng_character_process(nmo_engine_t *engine, nmo_object_id_t character, float delta)
{
    if (!isfinite(delta) || delta < 0) return NMO_ERR_INVALID_ARGUMENT;
    eng_character_t *runtime = character_runtime(engine, character);
    if (runtime == NULL) return NMO_ERR_INVALID_ARGUMENT;
    ch_set(engine, runtime, CH_ACTIVE, eng_character_active_animation(engine, character));
    ch_set(engine, runtime, CH_NEXT, eng_character_next_animation(engine, character));
    const nmo_animation_state_t *source = eng_animation_playback_state(engine, ch_active(engine, runtime));
    if (source == NULL) {
        ch_set(engine, runtime, CH_ACTIVE, ch_next(engine, runtime));
        character_align(engine, runtime);
        ch_set(engine, runtime, CH_NEXT, 0);
    } else {
        float current, next;
        float length = eng_animation_length(source);
        bool reverse = (source->flags & CKANIMATION_LINKTOFRAMERATE) && source->frame_rate < 0;
        bool interruptible = (source->flags & CKANIMATION_CANBEBREAK) != 0;
        if (!isfinite(length) || length < 0 || !eng_animation_frame(engine, ch_active(engine, runtime), &current) || !isfinite(current)) return NMO_ERR_VALIDATION_FAILED;
        if (current == length && !interruptible && !reverse) {
            character_align(engine, runtime);
            ch_set(engine, runtime, CH_ACTIVE, ch_next(engine, runtime));
            ch_set(engine, runtime, CH_NEXT, 0);
            if (ch_active(engine, runtime) != 0) {
                if (character_keyed(engine, ch_active(engine, runtime))) eng_keyed_animation_center(engine, ch_active(engine, runtime), runtime->frame_dest);
                eng_animation_set_frame(engine, ch_active(engine, runtime), (length != 0 ? fmodf(current,length) : current)+runtime->frame_dest);
            }
        } else {
            if (!eng_animation_next_frame(engine, ch_active(engine, runtime), delta, &next)) return NMO_ERR_VALIDATION_FAILED;
            bool ended = reverse ? next < 0 : next >= length;
            if (ended && (reverse || interruptible || ch_next(engine, runtime) != 0)) {
                nmo_object_id_t previous = ch_active(engine, runtime);
                character_terminal(engine, runtime, current, reverse ? 0 : length);
                ch_set(engine, runtime, CH_ACTIVE, ch_next(engine, runtime));
                ch_set(engine, runtime, CH_NEXT, 0);
                const nmo_animation_state_t *target = eng_animation_playback_state(engine, ch_active(engine, runtime));
                if (target != NULL) {
                    float remaining = !reverse && length > 0 ? next-length : next;
                    remaining = character_remainder(source, target, remaining, next-current, delta);
                    float entry = runtime->frame_dest;
                    if (reverse && ch_active(engine, runtime) == previous && entry == 0 &&
                        (target->flags & CKANIMATION_LINKTOFRAMERATE) && target->frame_rate < 0) entry = eng_animation_length(target);
                    if (reverse) {
                        float target_length = eng_animation_length(target);
                        eng_animation_set_current_step(engine, ch_active(engine, runtime), target_length != 0 ? entry/target_length : 0);
                    }
                    if (character_keyed(engine, ch_active(engine, runtime))) eng_keyed_animation_center(engine, ch_active(engine, runtime), entry);
                    eng_animation_set_frame(engine, ch_active(engine, runtime), entry+remaining);
                    if (character_keyed(engine, ch_active(engine, runtime))) {
                        character_root_position(engine, runtime);
                        float center = reverse ? 0 : entry+remaining;
                        if (reverse) eng_animation_frame(engine, ch_active(engine, runtime), &center);
                        eng_keyed_animation_center(engine, ch_active(engine, runtime), center);
                    }
                }
            } else {
                if (ended) next = length;
                eng_animation_set_frame(engine, ch_active(engine, runtime), next);
                if (character_keyed(engine, ch_active(engine, runtime))) {
                    character_root_position(engine, runtime);
                    eng_keyed_animation_center(engine, ch_active(engine, runtime), next);
                }
            }
        }
    }
    nmo_status_t status = character_process_secondary(engine, runtime, delta);
    if (status != NMO_OK) return status;
    int32_t actor = eng_entity_index(engine, character);
    if (actor >= 0) eng_entity_at(engine, actor)->moveable_flags &= ~VX_MOVEABLE_CHARACTERRENDERED;
    return NMO_OK;
}

/* The copy state of a character (its kind's copy) */
static nmo_status_t characters_copy_state(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy,
                                         const eng_copy_t *set)
{
    eng_copy_character(engine, original, copy,
                       (eng_copy_class_dependencies(set, NMO_CID_3DENTITY) & 4u) != 0 ||
                       (eng_copy_class_dependencies(set, NMO_CID_CHARACTER) & 1u) != 0);
    return NMO_OK;
}

/* A reset flushes every character's secondary animations */
static void characters_reset_level(nmo_engine_t *engine, void *manager_state)
{
    (void)manager_state;
    nmo_object_id_t *ids = NULL;
    size_t count = nmo_world_collect(engine->world,
        &(nmo_world_query_desc_t){.class_id = NMO_CID_CHARACTER, .derived = false}, &ids);
    for (size_t i = 0; i < count; ++i) {
        eng_character_flush_secondary(engine, ids[i]);
    }
    nmo_free(engine->host_allocator, ids);
}

/* The character a body part is of, 0 for none */
nmo_object_id_t eng_character_of_bodypart(nmo_engine_t *engine, nmo_object_id_t bodypart)
{
    const eng_characters_t *characters = eng_characters_state(engine);
    if (characters == NULL || characters->character_cid == 0) return 0;
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world,
        &(nmo_world_query_desc_t){.class_id = NMO_CID_CHARACTER, .derived = false}, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            nmo_object_id_t character = it.ids[i];
            size_t count = eng_character_bodypart_count(engine, character);
            for (size_t j = 0; j < count; j++) {
                if (eng_character_bodypart(engine, character, j) == bodypart) {
                    return character;
                }
            }
        }
    }
    return 0;
}

static void characters_init(nmo_engine_t *engine, void *manager_state)
{
    eng_characters_t *characters = (eng_characters_t *)manager_state;
    const nmo_class_id_t cls = NMO_CID_CHARACTER;
    const nmo_component_desc_t desc = {
        .kind = NMO_COMPONENT_COLUMN,
        .size = sizeof(eng_character_t),
        .align = _Alignof(eng_character_t),
        .classes = &cls,
        .class_count = 1u,
        .hooks = {.user = engine, .add = character_add, .remove = character_remove},
    };
    (void)nmo_world_register_component(engine->world, &desc, &characters->character_cid);
}

static const eng_engine_hooks_t characters_engine_hooks = {
    .order = ENG_STAGE_CHARACTER,
    .objects_loaded = load_characters,
    .reset_level = characters_reset_level,
};

const eng_manager_desc_t eng_characters_desc = {
    .name = "characters",
    .state_size = sizeof(eng_characters_t),
    .slot = ENG_MANAGER_SLOT_CHARACTERS,
    .destroy = free_characters,
    .engine_hooks = &characters_engine_hooks,
    .init = characters_init,
};

/* A character brings the floor it stands on */
static void character_prepare_dependencies(nmo_engine_t *engine, eng_copy_prepare_t *prepare,
                                           nmo_object_id_t id, nmo_class_id_t class_id)
{
    if (class_id == NMO_CID_CHARACTER) {
        eng_copy_prepare_object(prepare, eng_character_floor_reference(engine, id));
    }
}

static void character_export_dependencies(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const eng_export_dep_collector_t *deps)
{
    if (class_id != NMO_CID_CHARACTER) {
        return;
    }
    const nmo_character_state_t *state = character_state(engine, id);
    if (state == NULL) {
        return;
    }
    const uint32_t mask = deps->class_mask(deps->user, NMO_CID_CHARACTER);
    if ((mask & 1u) != 0u) {
        const nmo_ref_t *anims = NMO_ARRAY_DATA(nmo_ref_t, &state->animations);
        for (size_t i = 0u; i < state->animations.count; ++i) {
            deps->add_ref(deps->user, &anims[i]);
        }
        deps->add_ref(deps->user, &state->active_animation);
        deps->add_ref(deps->user, &state->anim_dest);
    }
    if ((mask & 2u) != 0u) {
        const nmo_character_part_t *parts =
            NMO_ARRAY_DATA(nmo_character_part_t, &state->body_parts);
        for (size_t i = 0u; i < state->body_parts.count; ++i) {
            deps->add_ref(deps->user, &parts[i].ref);
        }
        deps->add_ref(deps->user, &state->root_body_part);
    }
    if ((mask & 4u) != 0u) {
        deps->add_ref(deps->user, &state->floor_ref);
    }
}

const eng_object_kind_t eng_character_kind = {
    .name = "character",
    .class_id = NMO_CID_CHARACTER,
    .prepare_dependencies = character_prepare_dependencies,
    .automatic = eng_character_automatic,
    .process = eng_character_process,
    .copy = characters_copy_state,
    .export_dependencies = character_export_dependencies,
};

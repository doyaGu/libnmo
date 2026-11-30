/** @file animation_recording.c Capture local transforms as linear animation keys. */

#include "../../kernel/graph/block_util.h"
#include "engine/nmo_engine_animation.h"

#include "core/nmo_arena.h"
#include "object/builtin/nmo_animation_schemas.h"
#include "object/nmo_class_ids.h"

#include <stdlib.h>
#include <string.h>

#define REC_LINEAR_POSITION 0x637c4301u
#define REC_LINEAR_ROTATION 0x49ed4002u
#define REC_LINEAR_SCALE 0x654a3a04u

/* Animation Recorder's inner struct (its local buffer): the recording, then an entry each
   object animation */
typedef struct rec_header {
    int32_t count;
    float frame;       /* the last recorded frame, starting at -1 */
    int32_t step;      /* frames since the last key */
    nmo_object_id_t keyed;
} rec_header_t;

typedef struct rec_entry {
    nmo_object_id_t animation;
    int32_t capacity;  /* the keys its controllers have room for */
} rec_entry_t;

static rec_header_t *rec_state(blk_t *b, int32_t count, bool resize)
{
    eng_param_t *param = block_local(b, 0);
    size_t size = sizeof(rec_header_t) + (size_t)(count > 0 ? count : 0) * sizeof(rec_entry_t);
    if (param == NULL || (resize && !eng_param_resize(param, size))) {
        return NULL;
    }
    if (param->data == NULL || param->size < sizeof(rec_header_t)) {
        return NULL;
    }
    return (rec_header_t *)param->data;
}

static rec_entry_t *rec_entries(rec_header_t *h)
{
    return (rec_entry_t *)(h + 1);
}

/* An object animation of that name made in the level, or the one there emptied of its keys */
static nmo_object_id_t rec_animation(nmo_engine_t *engine, const char *name, nmo_object_id_t entity)
{
    nmo_object_id_t id = eng_object_named(engine, name, NMO_CID_OBJECTANIMATION);
    if (id == 0) {
        id = eng_create_object(engine, NMO_CID_OBJECTANIMATION, name);
    }
    nmo_world_row_t object_row;
    bool object_found = nmo_world_resolve((id != 0 && eng_own_object_module(engine, id)) ? engine->world : NULL, id, &object_row);
    nmo_objectanimation_state_t *state = object_found ? (nmo_objectanimation_state_t *)nmo_world_row_get(&object_row, NMO_CID_OBJECTANIMATION) : NULL;
    if (state == NULL) {
        return 0;
    }
    state->format = CKOBJANIM_FORMAT_CONTROLLERS;
    state->controller_count = 0;
    state->controllers = NULL;
    state->has_length = 1;
    state->length = 0.0f;
    eng_animation_keys_changed(engine, id, state);
    eng_object_animation_set_entity(engine, id, entity);
    return id;
}

/* AddPositionKey, AddRotationKey and AddScaleKey at `time` (linear controllers), the arrays
   doubled when full */
static void rec_add_keys(nmo_engine_t *engine, rec_entry_t *entry, float time, const nmo_vector_t *position,
                         const nmo_quaternion_t *rotation, const nmo_vector_t *scale)
{
    nmo_world_row_t object_row;
    bool object_found = nmo_world_resolve(engine->world, entry->animation, &object_row);
    nmo_objectanimation_state_t *state = object_found ? (nmo_objectanimation_state_t *)nmo_world_row_get(&object_row, NMO_CID_OBJECTANIMATION) : NULL;
    nmo_arena_t *arena = state != NULL ? eng_animation_edit_arena(engine, entry->animation) : NULL;
    if (arena == NULL) {
        return;
    }
    static const uint32_t types[3] = {REC_LINEAR_POSITION, REC_LINEAR_ROTATION, REC_LINEAR_SCALE};
    static const uint32_t strides[3] = {4, 5, 4};
    uint32_t count = state->controller_count == 3 ? state->controllers[0].key_count : 0;
    if (state->controller_count != 3 || (int32_t)count >= entry->capacity) {
        int32_t capacity = entry->capacity > 0 ? entry->capacity * 2 : 16;
        nmo_objanim_controller_t *controllers = (nmo_objanim_controller_t *)nmo_arena_alloc(
            arena, 3 * sizeof(nmo_objanim_controller_t), _Alignof(nmo_objanim_controller_t));
        if (controllers == NULL) {
            return;
        }
        for (int c = 0; c < 3; c++) {
            float *keys = (float *)nmo_arena_alloc(arena, (size_t)capacity * strides[c] * sizeof(float), _Alignof(float));
            if (keys == NULL) {
                return;
            }
            if (count > 0) {
                memcpy(keys, state->controllers[c].data, (size_t)count * strides[c] * sizeof(float));
            }
            controllers[c] = (nmo_objanim_controller_t){types[c], count, count * strides[c] * (uint32_t)sizeof(float), keys};
        }
        state->controllers = controllers;
        state->controller_count = 3;
        entry->capacity = capacity;
    }
    const float values[3][5] = {{time, position->x, position->y, position->z, 0.0f},
                                {time, rotation->x, rotation->y, rotation->z, rotation->w},
                                {time, scale->x, scale->y, scale->z, 0.0f}};
    for (int c = 0; c < 3; c++) {
        nmo_objanim_controller_t *controller = &state->controllers[c];
        memcpy((float *)controller->data + (size_t)count * strides[c], values[c], strides[c] * sizeof(float));
        controller->key_count = count + 1;
        controller->data_size = (count + 1) * strides[c] * (uint32_t)sizeof(float);
    }
    eng_animation_keys_changed(engine, entry->animation, state);
}

static void rec_set_length(nmo_engine_t *engine, nmo_object_id_t animation, float length)
{
    nmo_world_row_t object_row;
    bool object_found = nmo_world_resolve((animation != 0 && eng_own_object_module(engine, animation)) ? engine->world : NULL, animation, &object_row);
    if (!object_found) {
        return;
    }
    if (object_row.class_id == NMO_CID_KEYEDANIMATION) {
        nmo_keyedanimation_state_t *keyed = (nmo_keyedanimation_state_t *)nmo_world_row_get(&object_row, NMO_CID_KEYEDANIMATION);
        keyed->base.has_length = 1;
        keyed->base.length = length;
        eng_keyed_animation_refresh(engine, animation);
    } else {
        nmo_objectanimation_state_t *state = (nmo_objectanimation_state_t *)nmo_world_row_get(&object_row, NMO_CID_OBJECTANIMATION);
        state->has_length = 1;
        state->length = length;
        eng_animation_keys_changed(engine, animation, state);
    }
}

bool nmo_engine_block_begin_animation_recording(nmo_engine_block_t *b, nmo_object_id_t input,
    bool grouped, int name_input)
{
    nmo_engine_t *engine = b->engine;
    int32_t count = grouped ? nmo_engine_group_count(engine, input) : 1;
    rec_header_t *h = rec_state(b, count, true);
    if (h == NULL) {
        return false;
    }
    *h = (rec_header_t){count, -1.0f, 0, 0};
    const char *name = input_string(b, name_input);
    name = name != NULL ? name : "";
    rec_entry_t *entries = rec_entries(h);
    memset(entries, 0, (size_t)count * sizeof(rec_entry_t));
    if (!grouped) {
        entries[0].animation = rec_animation(engine, name, input);
    } else {
        h->keyed = eng_object_named(engine, name, NMO_CID_KEYEDANIMATION);
        if (h->keyed == 0) {
            h->keyed = eng_create_object(engine, NMO_CID_KEYEDANIMATION, name);
        }
        nmo_world_row_t keyed_object_row;
        bool keyed_object_found = nmo_world_resolve((h->keyed != 0) ? engine->world : NULL, h->keyed, &keyed_object_row);
        nmo_keyedanimation_state_t *keyed = keyed_object_found ? (nmo_keyedanimation_state_t *)nmo_world_row_get(&keyed_object_row, NMO_CID_KEYEDANIMATION) : NULL;
        nmo_arena_t *arena = keyed != NULL ? eng_animation_edit_arena(engine, h->keyed) : NULL;
        nmo_ref_t *refs = arena != NULL && count > 0
            ? (nmo_ref_t *)nmo_arena_alloc(arena, (size_t)count * sizeof(nmo_ref_t), _Alignof(nmo_ref_t)) : NULL;
        uint32_t held = 0;
        for (int32_t j = 0; j < count; j++) {
            nmo_object_id_t object = nmo_engine_group_object(engine, input, j);
            const char *object_name = object != 0 ? nmo_engine_object_name(engine, object) : NULL;
            if (object == 0) {
                continue;
            }
            object_name = object_name != NULL ? object_name : "(null)";
            size_t a = strlen(object_name), c = strlen(name);
            char *full = (char *)malloc(a + c + 2u);
            if (full == NULL) {
                continue;
            }
            memcpy(full, object_name, a);
            full[a] = '_';
            memcpy(full + a + 1, name, c + 1u);
            entries[j].animation = rec_animation(engine, full, object);
            free(full);
            if (refs != NULL && entries[j].animation != 0 &&
                eng_animation_local_ref(engine, h->keyed, entries[j].animation, &refs[held])) {
                held++;
            }
        }
        if (keyed != NULL) {
            keyed->animation_ids = refs;
            keyed->animation_count = refs != NULL ? held : 0;
            eng_keyed_animation_refresh(engine, h->keyed);
        }
    }
    return true;
}

bool nmo_engine_block_has_animation_recording(nmo_engine_block_t *b)
{
    return rec_state(b, 0, false) != NULL;
}

bool nmo_engine_block_finish_animation_recording(nmo_engine_block_t *b, bool grouped, int result_output)
{
    nmo_engine_t *engine = b->engine;
    rec_header_t *h = rec_state(b, 0, false);
    if (h == NULL) return false;
    rec_entry_t *entries = rec_entries(h);
    nmo_object_id_t result = 0;
    if (grouped) {
        for (int32_t k = 0; k < h->count; k++) {
            rec_set_length(engine, entries[k].animation, h->frame);
        }
        rec_set_length(engine, h->keyed, h->frame);
        result = h->keyed;
    } else if (h->count > 0 && entries[0].animation != 0) {
        rec_set_length(engine, entries[0].animation, h->frame);
        result = entries[0].animation;
    } else {
        return false;
    }
    set_out(b, result_output, &result, sizeof(result));
    h->count = 0;
    return true;
}

void nmo_engine_block_sample_animation_recording(nmo_engine_block_t *b, nmo_object_id_t input,
    bool grouped, int step_input)
{
    nmo_engine_t *engine = b->engine;
    rec_header_t *h = rec_state(b, 0, false);
    if (h == NULL) return;
    rec_entry_t *entries = rec_entries(h);
    if (++h->step >= get_in_int(b, step_input, 1)) {
        h->step = 0;
        h->frame += 1.0f;
        for (int32_t i = 0; i < h->count; i++) {
            nmo_object_id_t object = grouped ? nmo_engine_group_object(engine, input, i) : input;
            int32_t index = eng_entity_index(engine, object);
            if (index < 0 || entries[i].animation == 0) {
                continue;
            }
            const eng_matrix_t *local = &engine->entities.data[index].local;
            eng_matrix_t turn;
            eng_vector_t size = {1.0f, 1.0f, 1.0f};
            eng_matrix_identity(&turn);
            eng_matrix_decompose(local, false, &turn, &size);
            nmo_quaternion_t q = {0.0f, 0.0f, 0.0f, 1.0f};
            eng_quaternion_from_matrix(&turn, &q);
            nmo_vector_t position = {local->m[3][0], local->m[3][1], local->m[3][2]};
            nmo_vector_t scale = {size.x, size.y, size.z};
            rec_add_keys(engine, &entries[i], h->frame, &position, &q, &scale);
        }
    }
}

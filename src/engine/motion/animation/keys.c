/* CKKeyframeData, shared between object animations, as the world keeps it: the animation that owns
   the keys holds them in its row, and every animation that shares them is SHARED, pointing at
   it (shared_anim), as files store it. */
#include "../../engine_internal.h"
#include "animation.h"
#include "animation_character.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_type_query.h"

#include <math.h>
#include <stdlib.h>

static const nmo_objectanimation_state_t *key_state(const nmo_engine_t *engine, nmo_object_id_t id)
{
    if (eng_destroyed(engine, id)) return NULL;
    nmo_world_row_t row;
    return nmo_world_resolve(engine->world, id, &row) && row.class_id == NMO_CID_OBJECTANIMATION
        ? nmo_world_row_get(&row, NMO_CID_OBJECTANIMATION) : NULL;
}

static nmo_objectanimation_state_t *key_state_mut(nmo_engine_t *engine, nmo_object_id_t id)
{
    return key_state(engine, id) != NULL ? nmo_world_get_mut(engine->world, id, NMO_CID_OBJECTANIMATION) : NULL;
}

/* The animation whose row holds `id`'s keys: `id` itself unless it is SHARED, else the end of its
   chain of shared_anim references; 0 for a broken or cyclic chain */
static nmo_object_id_t keys_owner(const nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_object_id_t current = id, fast = id;
    for (size_t steps = 0; current != 0; steps++) {
        const nmo_objectanimation_state_t *state = key_state(engine, current);
        if (state == NULL) return 0;
        if (state->format != CKOBJANIM_FORMAT_SHARED) return current;
        current = nmo_world_ref(engine->world, current, &state->shared_anim);
        for (int k = 0; k < 2 && fast != 0; k++) {
            const nmo_objectanimation_state_t *ahead = key_state(engine, fast);
            fast = ahead != NULL && ahead->format == CKOBJANIM_FORMAT_SHARED
                ? nmo_world_ref(engine->world, fast, &ahead->shared_anim) : 0;
        }
        if (fast != 0 && fast == current && steps > 0) return 0;
    }
    return 0;
}

const nmo_objectanimation_state_t *eng_animation_shared_keys(const nmo_engine_t *engine, nmo_object_id_t animation)
{
    nmo_object_id_t owner = keys_owner(engine, animation);
    return owner != 0 ? key_state(engine, owner) : NULL;
}

/* The keyframe data's fields (CKKeyframeData: its controllers, morph keys and length) moved from
   `from` to `to`; `from` keeps none */
static void move_keys(nmo_objectanimation_state_t *to, nmo_objectanimation_state_t *from)
{
    to->format = from->format;
    to->has_length = from->has_length; to->length = from->length;
    to->has_morph_counts = from->has_morph_counts;
    to->morph_vertex_count = from->morph_vertex_count; to->morph_key_count = from->morph_key_count;
    to->controller_count = from->controller_count; to->controllers = from->controllers;
    to->has_legacy_position_section = from->has_legacy_position_section;
    to->has_legacy_rotation_section = from->has_legacy_rotation_section;
    to->has_legacy_scale_section = from->has_legacy_scale_section;
    to->morph_key_parsed_count = from->morph_key_parsed_count; to->morph_keys = from->morph_keys;
    to->morph_comp_count = from->morph_comp_count;
    to->morph_comp_sizes = from->morph_comp_sizes; to->morph_comp_data = from->morph_comp_data;
    to->morph_normals_count = from->morph_normals_count;
    to->morph_normals_sizes = from->morph_normals_sizes; to->morph_normals_data = from->morph_normals_data;
    to->has_shared_anim = 0;
    to->shared_anim = nmo_ref_from_id(0);
    from->has_morph_counts = 0; from->morph_vertex_count = from->morph_key_count = 0;
    from->controller_count = 0; from->controllers = NULL;
    from->has_legacy_position_section = from->has_legacy_rotation_section = from->has_legacy_scale_section = 0;
    from->morph_key_parsed_count = 0; from->morph_keys = NULL;
    from->morph_comp_count = 0; from->morph_comp_sizes = NULL; from->morph_comp_data = NULL;
    from->morph_normals_count = 0; from->morph_normals_sizes = NULL; from->morph_normals_data = NULL;
}

/* `holder` shares `owner`'s keys, letting go of any it held */
static void point_at(nmo_engine_t *engine, nmo_object_id_t holder, nmo_object_id_t owner)
{
    nmo_objectanimation_state_t *state = key_state_mut(engine, holder);
    if (state == NULL) return;
    nmo_objectanimation_state_t dropped = {0};
    float length = state->length;
    uint8_t has_length = state->has_length;
    move_keys(&dropped, state);
    state->has_length = has_length; /* a shared animation's length is its keys' */
    state->length = length;
    nmo_ref_t ref = nmo_ref_from_id(0);
    state->format = CKOBJANIM_FORMAT_SHARED;
    state->shared_anim = owner != 0 && nmo_world_ref_to(engine->world, holder, owner, &ref) ? ref : nmo_ref_from_id(0);
    state->has_shared_anim = 1;
}

/* Every animation but `except` whose keys `owner` holds (engine order) */
static size_t key_sharers(nmo_engine_t *engine, nmo_object_id_t owner, nmo_object_id_t except,
                          nmo_object_id_t **out)
{
    *out = NULL;
    size_t count = 0, capacity = 0;
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world, &(nmo_world_query_desc_t){.class_id = NMO_CID_OBJECTANIMATION}, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            nmo_object_id_t id = it.ids[i];
            if (id == owner || id == except || keys_owner(engine, id) != owner) continue;
            if (count == capacity) {
                if (!eng_storage_reserve(engine->host_allocator, (void **)out, &capacity, count + 1u,
                                         sizeof(**out))) {
                    eng_storage_free(engine->host_allocator, *out);
                    *out = NULL;
                    return SIZE_MAX;
                }
            }
            (*out)[count++] = id;
        }
    }
    return count;
}

/* `owner`'s keys go to `heir`, and the animations sharing them (`owner` too) point at `heir` */
static bool hand_keys(nmo_engine_t *engine, nmo_object_id_t owner, nmo_object_id_t heir)
{
    nmo_object_id_t *sharers = NULL;
    size_t count = key_sharers(engine, owner, heir, &sharers);
    if (count == SIZE_MAX) return false;
    nmo_objectanimation_state_t *from = key_state_mut(engine, owner);
    nmo_objectanimation_state_t *to = key_state_mut(engine, heir);
    if (from != NULL && to != NULL) {
        from = key_state_mut(engine, owner); /* making the heir writable may move rows */
        move_keys(to, from);
    }
    for (size_t i = 0; i < count; i++) point_at(engine, sharers[i], heir);
    point_at(engine, owner, heir);
    eng_storage_free(engine->host_allocator, sharers);
    return true;
}

bool eng_animation_take_keys(nmo_engine_t *engine, nmo_object_id_t animation)
{
    const nmo_objectanimation_state_t *state = key_state(engine, animation);
    if (state == NULL) return false;
    if (state->format != CKOBJANIM_FORMAT_SHARED) return true;
    nmo_object_id_t owner = keys_owner(engine, animation);
    if (owner == 0) {
        /* a broken chain: keys of its own, none yet */
        nmo_objectanimation_state_t *own = key_state_mut(engine, animation);
        if (own == NULL) return false;
        own->format = CKOBJANIM_FORMAT_CONTROLLERS;
        own->has_shared_anim = 0;
        own->shared_anim = nmo_ref_from_id(0);
        return true;
    }
    return hand_keys(engine, owner, animation);
}

void eng_animation_keys_pre_delete(nmo_engine_t *engine, nmo_object_id_t animation)
{
    /* CKKeyframeData outlives its owner while an animation shares it */
    if (keys_owner(engine, animation) != animation) return;
    nmo_object_id_t *sharers = NULL;
    size_t count = key_sharers(engine, animation, 0, &sharers);
    if (count != SIZE_MAX && count > 0) hand_keys(engine, animation, sharers[0]);
    eng_storage_free(engine->host_allocator, sharers);
}

bool eng_object_animation_share(nmo_engine_t *engine, nmo_object_id_t target, nmo_object_id_t source)
{
    eng_animation_source_t a, b;
    if (target == source || !eng_animation_source(engine,target,&a) || (source != 0 && !eng_animation_source(engine,source,&b))) return false;
    nmo_object_id_t owner = source != 0 ? keys_owner(engine, source) : 0;
    if (source != 0 && owner == 0) return false;
    if (owner == target) return true; /* the source already shares the target's keys */
    /* RCKObjectAnimation::ShareDataFrom: the target lets go of its keys, which stay with the
       animations still sharing them */
    if (keys_owner(engine, target) == target) {
        nmo_object_id_t *sharers = NULL;
        size_t count = key_sharers(engine, target, 0, &sharers);
        if (count == SIZE_MAX) return false;
        bool handed = count == 0 || hand_keys(engine, target, sharers[0]);
        eng_storage_free(engine->host_allocator, sharers);
        if (!handed) return false;
    }
    if (source != 0) {
        point_at(engine, target, owner);
        return true;
    }
    /* ShareDataFrom(NULL): empty keyframe data of length 100 of its own */
    nmo_objectanimation_state_t *state = key_state_mut(engine, target);
    if (state == NULL) return false;
    nmo_objectanimation_state_t empty = {.format = CKOBJANIM_FORMAT_CONTROLLERS};
    move_keys(state, &empty);
    state->has_length = 1;
    state->length = 100;
    return true;
}

void eng_copy_animation_keys(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target, bool share)
{
    nmo_object_id_t owner = keys_owner(engine, source);
    if (owner == 0 || key_state(engine, target) == NULL) return;
    if (share) {
        point_at(engine, target, owner);
        return;
    }
    /* keys of its own: the world's copy of the row when the source owns them, else a copy of its
       owner's */
    if (owner == source) return;
    nmo_arena_t *arena = nmo_world_arena(engine->world, target);
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_class_id(engine->types, NMO_CID_OBJECTANIMATION);
    nmo_objectanimation_state_t copy = {0};
    if (arena == NULL || nmo_objectanimation_vtable.copy(key_state(engine, owner), &copy, type, arena) != NMO_OK) return;
    nmo_objectanimation_state_t *state = key_state_mut(engine, target);
    if (state != NULL) move_keys(state, &copy);
}

static const nmo_objanim_controller_t *controller(const nmo_objectanimation_state_t *state, unsigned channel)
{
    const nmo_objanim_controller_t *result = NULL;
    for (uint32_t i = 0; state->controllers != NULL && i < state->controller_count; i++) {
        const nmo_objanim_controller_t *c = &state->controllers[i];
        if ((c->type & 255u) == channel && (nmo_objanim_controller_key_size(c->type) != 0 || nmo_objanim_controller_is_bezier(c->type))) result = c;
    }
    return result;
}

static float scalar(const void *data, size_t offset)
{
    float result; memcpy(&result,(const uint8_t *)data+offset,sizeof(result)); return result;
}

static bool equal_controller(const nmo_objanim_controller_t *a, nmo_objectanimation_format_t af,
    const nmo_objanim_controller_t *b, nmo_objectanimation_format_t bf)
{
    if (b == NULL || a->type != b->type || a->key_count != b->key_count) return false;
    size_t as = 0, bs = 0;
    if (!nmo_objanim_controller_keys_size(a->type,af,a->data,a->data_size,a->key_count,&as) || !nmo_objanim_controller_keys_size(b->type,bf,b->data,b->data_size,b->key_count,&bs)) return false;
    size_t ao = 0, bo = 0;
    for (uint32_t i = 0; i < a->key_count; i++) {
        if (nmo_objanim_controller_is_bezier(a->type)) {
            nmo_objanim_bezier_key_t x, y;
            size_t ax = nmo_objanim_bezier_key_decode((const uint8_t *)a->data+ao,as-ao,&x), by = nmo_objanim_bezier_key_decode((const uint8_t *)b->data+bo,bs-bo,&y);
            if (ax == 0 || by == 0 || x.flags != y.flags || !(fabs((double)x.time-y.time) <= 0)) return false;
            for (int c = 0; c < 3; c++) {
                if (!(fabs((double)x.position[c]-y.position[c]) <= 0)) return false;
                for (int t = 0; t < 2; t++) if (((x.flags >> (16*t)) & 0xffffu) == 0x20u && x.tangent[t][c] != y.tangent[t][c]) return false;
            }
            ao += ax; bo += by;
        } else {
            uint32_t az = nmo_objanim_controller_format_key_size(a->type,af), bz = nmo_objanim_controller_format_key_size(b->type,bf), bytes = nmo_objanim_controller_key_size(a->type);
            bool axis = a->type == 0x2f200b08u;
            for (uint32_t c = 0; c < bytes/4; c++) {
                size_t ax = ao+4*c+(axis && az == 24 && c != 0 ? 4 : 0), by = bo+4*c+(axis && bz == 24 && c != 0 ? 4 : 0);
                float x = scalar(a->data,ax), y = scalar(b->data,by);
                bool metadata = bytes >= 36 && c >= (bytes == 36 ? 4u : 5u);
                if (metadata ? x != y : !(fabs((double)x-y) <= 0)) return false;
            }
            ao += az; bo += bz;
        }
    }
    return true;
}

bool eng_object_animation_compare(const nmo_engine_t *engine, nmo_object_id_t target, nmo_object_id_t source)
{
    eng_animation_source_t a, b;
    if (!eng_animation_source(engine,target,&a) || !eng_animation_source(engine,source,&b)) return false;
    if (target == source) return true;
    float length_a = a.keys != NULL && !a.keys->has_length ? 100 : a.length, length_b = b.keys != NULL && !b.keys->has_length ? 100 : b.length;
    if (length_a != length_b) return false;
    const unsigned channels[] = {1,2,4,8};
    for (size_t i = 0; a.keys != NULL && i < sizeof(channels)/sizeof(channels[0]); i++) {
        const nmo_objanim_controller_t *c = controller(a.keys,channels[i]);
        if (c != NULL && (b.keys == NULL || !equal_controller(c,a.keys->format,controller(b.keys,channels[i]),b.keys->format))) return false;
    }
    return a.keys == NULL || (b.keys != NULL && eng_animation_morph_compare(a.keys,b.keys));
}

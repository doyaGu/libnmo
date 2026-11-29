/* Object animations keep their flags and target while sharing keyframe data. */
#ifndef ENG_MOTION_ANIMATION_ANIMATION_H
#define ENG_MOTION_ANIMATION_ANIMATION_H

#include "../../kernel/base/base.h"
#include "core/nmo_arena.h"
#include "object/builtin/nmo_animation_schemas.h"

typedef struct eng_animation_channel { nmo_object_id_t id; float contribution; } eng_animation_channel_t;

enum { ENG_ANIM_POSITION=1, ENG_ANIM_ROTATION=2, ENG_ANIM_SCALE=4, ENG_ANIM_AXIS=8 };
typedef struct eng_animation_pose {
    uint32_t present;
    nmo_vector_t position, scale;
    nmo_vector4_t rotation, axis;
} eng_animation_pose_t;

/* Bound sampled velocity keys and best-frame search work. */
#define ENG_TRANSITION_MAX_SAMPLES 65536u
eng_animation_pose_t eng_animation_sample_pose(nmo_engine_t *engine, nmo_object_id_t animation, float frame);
nmo_status_t eng_object_animation_transition(nmo_engine_t *engine, nmo_object_id_t result,
    nmo_object_id_t from, float from_step, nmo_object_id_t to, float to_step, float length,
    bool velocity, bool dont_turn, const eng_animation_pose_t *starting);
nmo_status_t eng_object_animation_capture_transition(nmo_engine_t *engine, nmo_object_id_t result,
    nmo_object_id_t from, float from_step, nmo_object_id_t to, float to_step, float length,
    bool velocity, bool dont_turn, const eng_animation_pose_t *starting, nmo_objectanimation_state_t *out);
nmo_status_t eng_keyed_animation_transition(nmo_engine_t *engine, nmo_object_id_t result,
    nmo_object_id_t from, nmo_object_id_t to, uint32_t mode, float length, float frame_to, float *entry);
bool eng_keyed_animation_channels(nmo_engine_t *engine, nmo_object_id_t animation,
    const eng_animation_channel_t **out, size_t *count);
void eng_keyed_animation_refresh(nmo_engine_t *engine, nmo_object_id_t animation);
nmo_arena_t *eng_animation_edit_arena(nmo_engine_t *engine, nmo_object_id_t animation);
bool eng_animation_local_ref(const nmo_engine_t *engine, nmo_object_id_t owner, nmo_object_id_t target, nmo_ref_t *out);
nmo_status_t eng_animation_transition_morph(nmo_engine_t *engine, nmo_object_id_t from, float from_frame,
    nmo_object_id_t to, float to_frame, nmo_arena_t *arena,
    const nmo_objectanimation_state_t *previous, nmo_objectanimation_state_t *result);

typedef struct eng_animation_member { nmo_object_id_t id, entity; } eng_animation_member_t;
typedef struct eng_animation_binding {
    nmo_object_id_t id, character, entity;
    bool has_character, has_entity;
} eng_animation_binding_t;
typedef struct eng_animation_clock {
    nmo_object_id_t id;
    float step;
    nmo_animation_state_t *playback;
} eng_animation_clock_t;
typedef struct eng_animation_blend {
    nmo_object_id_t id;
    float factor;
    nmo_object_id_t first, second;
    bool has_sources;
} eng_animation_blend_t;
typedef struct eng_animation_key_data {
    const nmo_objectanimation_state_t *origin;
    nmo_objectanimation_state_t state;
} eng_animation_key_data_t;
typedef struct eng_animation_key_binding {
    nmo_object_id_t id;
    eng_animation_key_data_t *data;
} eng_animation_key_binding_t;

typedef struct eng_keyed_animation {
    nmo_object_id_t id, root_entity, root_animation;
    nmo_vector_t offset;
    bool ready;
    bool sorted;
    nmo_object_id_t sort_character, sort_root, sort_floor;
    ENG_VEC(eng_animation_member_t) members;
    ENG_VEC(eng_animation_channel_t) order;
} eng_keyed_animation_t;

typedef struct eng_animations {
    ENG_VEC(eng_keyed_animation_t) keyed;
    eng_map_t keyed_map;
    eng_map_t parents;   /* ObjectAnimation ID -> parent keyed index */
    eng_map_t consumed;  /* Saved root vectors transferred from these objects */
    ENG_VEC(eng_animation_clock_t) clocks;
    eng_map_t clock_map;
    ENG_VEC(eng_animation_binding_t) bindings;
    eng_map_t binding_map;
    ENG_VEC(eng_animation_blend_t) blends;
    eng_map_t blend_map;
    ENG_VEC(eng_animation_key_binding_t) keys;
    eng_map_t key_map;
    ENG_VEC(eng_animation_key_data_t *) key_data;
} eng_animations_t;

const nmo_objectanimation_state_t *eng_animation_shared_keys(const nmo_engine_t *engine, nmo_object_id_t animation);
bool eng_object_animation_compare(const nmo_engine_t *engine, nmo_object_id_t target, nmo_object_id_t source);
bool eng_object_animation_share(nmo_engine_t *engine, nmo_object_id_t target, nmo_object_id_t source);
void eng_animation_keys_changed(nmo_engine_t *engine, nmo_object_id_t animation, const nmo_objectanimation_state_t *state);
void eng_copy_animation_keys(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target, bool share);
void eng_free_animation_keys(nmo_engine_t *engine);
bool eng_animation_morph_compare(const nmo_objectanimation_state_t *target, const nmo_objectanimation_state_t *source);

float eng_animation_merge_factor(const nmo_engine_t *engine, nmo_object_id_t animation);
bool eng_animation_set_merge_factor(nmo_engine_t *engine, nmo_object_id_t animation, float factor);
nmo_object_id_t eng_animation_merge_source(const nmo_engine_t *engine, nmo_object_id_t animation, bool second);
bool eng_animation_set_merge_sources(nmo_engine_t *engine, nmo_object_id_t animation,
    nmo_object_id_t first, nmo_object_id_t second);
void eng_copy_animation_blend(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target,
    const nmo_object_id_t *originals, const nmo_object_id_t *copies, size_t count);
nmo_object_id_t eng_keyed_animation_merge(nmo_engine_t *engine, nmo_object_id_t first,
    nmo_object_id_t second, bool intersection);

const nmo_animation_state_t *eng_animation_state(const nmo_engine_t *engine, nmo_object_id_t animation);
nmo_object_id_t eng_animation_character(const nmo_engine_t *engine, nmo_object_id_t animation);
bool eng_animation_set_character(nmo_engine_t *engine, nmo_object_id_t animation, nmo_object_id_t character);
nmo_object_id_t eng_object_animation_entity(const nmo_engine_t *engine, nmo_object_id_t animation);
bool eng_object_animation_set_entity(nmo_engine_t *engine, nmo_object_id_t animation, nmo_object_id_t entity);
void eng_copy_animation_bindings(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target,
    const nmo_object_id_t *originals, const nmo_object_id_t *copies, size_t count);
/* Mutable playback settings stay separate from the loaded object state. */
const nmo_animation_state_t *eng_animation_playback_state(const nmo_engine_t *engine, nmo_object_id_t animation);
bool eng_animation_set_playback(nmo_engine_t *engine, nmo_object_id_t animation,
    uint32_t mask, uint32_t flags, float frame_rate);
bool eng_animation_current_step(nmo_engine_t *engine, nmo_object_id_t animation, float *out);
bool eng_animation_set_current_step(nmo_engine_t *engine, nmo_object_id_t animation, float step);
bool eng_animation_frame(nmo_engine_t *engine, nmo_object_id_t animation, float *out);
bool eng_animation_set_frame(nmo_engine_t *engine, nmo_object_id_t animation, float frame);
bool eng_animation_next_frame(nmo_engine_t *engine, nmo_object_id_t animation, float delta, float *out);
float eng_animation_length(const nmo_animation_state_t *state);

void eng_copy_animation(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target,
                          const nmo_object_id_t *originals, const nmo_object_id_t *copies, size_t count);
bool eng_keyed_animation_set_step(nmo_engine_t *engine, nmo_object_id_t animation, float step);
/* Sample raw position keys at an absolute frame, without parent centering. */
bool eng_animation_position(nmo_engine_t *engine, nmo_object_id_t animation, float frame, nmo_vector_t *out);
bool eng_keyed_animation_center(nmo_engine_t *engine, nmo_object_id_t animation, float frame);
bool eng_animation_root_offset(const nmo_engine_t *engine, nmo_object_id_t animation, nmo_vector_t *out);
nmo_object_id_t eng_keyed_animation_root(nmo_engine_t *engine, nmo_object_id_t animation);
nmo_object_id_t eng_keyed_animation_root_entity(nmo_engine_t *engine, nmo_object_id_t animation);
bool eng_keyed_animation_set_root_entity(nmo_engine_t *engine, nmo_object_id_t animation, nmo_object_id_t root);
bool eng_keyed_animation_update_root(nmo_engine_t *engine, nmo_object_id_t animation,
    nmo_object_id_t fallback, nmo_object_id_t *root);
nmo_object_id_t eng_keyed_animation_part(nmo_engine_t *engine, nmo_object_id_t animation, nmo_object_id_t entity);
void eng_animation_yaw(nmo_engine_t *engine, nmo_object_id_t animation, float frame, nmo_matrix_t *out);
float eng_animation_contribution(nmo_engine_t *engine, nmo_object_id_t animation);
float eng_character_animation_lod(const nmo_engine_t *engine, nmo_object_id_t character);
bool eng_character_set_animation_lod(nmo_engine_t *engine, nmo_object_id_t character, float lod);
/* Consume the previous render traversal's character visibility after processing. */
void eng_animations_end_frame(nmo_engine_t *engine);

typedef struct eng_animation_source {
    nmo_object_id_t id;
    const nmo_objectanimation_state_t *state;
    const nmo_objectanimation_state_t *keys; /* NULL for absent/cyclic shared data */
    float length;
} eng_animation_source_t;

/* Bound cyclic/deep input graphs and repeated work in a merge DAG. */
#define ENG_ANIMATION_WORK_LIMIT 4096u
typedef struct eng_animation_path {
    nmo_object_id_t id;
    uint32_t depth;
    const struct eng_animation_path *parent;
} eng_animation_path_t;

bool eng_animation_visit(const eng_animation_path_t *path, nmo_object_id_t id, uint32_t *work);
bool eng_animation_map_time(const eng_animation_source_t *parent,
                              const eng_animation_source_t *child, float frame, float *out);

bool eng_animation_source(const nmo_engine_t *engine, nmo_object_id_t animation,
                            eng_animation_source_t *out);
void eng_animation_morph(nmo_engine_t *engine, nmo_object_id_t animation,
                          nmo_object_id_t entity, float frame);

/* What CKObjectAnimation and CKAnimation set on their entities */
/* CKObjectAnimation::SetStep: its entity's local pose at `step` (0..1);
 * false when no target or a missing transform channel cannot be recovered. */
bool eng_object_animation_set_step(nmo_engine_t *engine, nmo_object_id_t animation, float step);
bool eng_object_animation_apply_step(nmo_engine_t *engine, nmo_object_id_t animation, float step, nmo_object_id_t keyed);
bool eng_object_animation_set_frame(nmo_engine_t *engine, nmo_object_id_t animation, float frame, bool force);
/* CKAnimation::SetStep: an object animation's, or each of a keyed animation's */
bool eng_animation_set_step(nmo_engine_t *engine, nmo_object_id_t animation, float step);

/* The module's manager, which src/engine/modules.c adds to every engine */
extern const eng_manager_desc_t eng_animations_desc;

/* CKAnimation::Copy: the copy takes the animation's clock, bindings, blend and keys (its kind's copy) */
nmo_status_t eng_animations_copy(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy,
                                 const eng_copy_t *set);

/* The module's object kind, which src/engine/modules.c adds to every engine */
extern const eng_object_kind_t eng_animation_kind;

extern const eng_object_kind_t eng_object_animation_kind;

#endif /* ENG_MOTION_ANIMATION_ANIMATION_H */

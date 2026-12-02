#ifndef ENG_MOTION_ANIMATION_ANIMATION_CHARACTER_H
#define ENG_MOTION_ANIMATION_ANIMATION_CHARACTER_H

#include "../../kernel/base/base.h"

typedef enum eng_secondary_phase {
    ENG_SECONDARY_PLAYING, ENG_SECONDARY_ENTERING, ENG_SECONDARY_LEAVING
} eng_secondary_phase_t;
typedef struct eng_secondary_gate {
    nmo_object_id_t animation;
    nmo_array_t /* nmo_object_id_t */ bodies;
} eng_secondary_gate_t;
typedef struct eng_secondary_animation {
    nmo_object_id_t id, warper, track;
    uint32_t flags, loops;
    float starting_frame, warp_length;
    eng_secondary_phase_t phase;
    eng_secondary_gate_t gate, warp_gate;
} eng_secondary_animation_t;

/* A CKCharacter's playback as the module keeps it: the transition it is in and its secondary
   animations. Its root body part, floor reference, active and next animation and its animation
   list are the world's CKCharacter and its automatic processing its entity's
   CK_3DENTITY_CHARACTERDOPROCESS flag. */
typedef struct eng_character {
    nmo_object_id_t id;
    nmo_object_id_t warper, source;
    float frame_dest;
    float frame_src;
    uint32_t transition_mode;
    nmo_array_t /* eng_secondary_animation_t */ secondary;
    nmo_array_t /* nmo_object_id_t */ secondary_warpers;
} eng_character_t;

/* The character module's state is managed via ENG_MANAGER_SLOT_CHARACTERS in animation_internal.h. */

bool eng_character_align_root(nmo_engine_t *engine, nmo_object_id_t character);
size_t eng_character_animation_count(nmo_engine_t *engine, nmo_object_id_t character);
nmo_object_id_t eng_character_animation(nmo_engine_t *engine, nmo_object_id_t character, size_t index);
size_t eng_character_bodypart_count(const nmo_engine_t *engine, nmo_object_id_t character);
nmo_object_id_t eng_character_bodypart(const nmo_engine_t *engine, nmo_object_id_t character, size_t index);
nmo_status_t eng_character_add_animation(nmo_engine_t *engine, nmo_object_id_t character, nmo_object_id_t animation);
nmo_object_id_t eng_character_active_animation(nmo_engine_t *engine, nmo_object_id_t character);
nmo_object_id_t eng_character_next_animation(nmo_engine_t *engine, nmo_object_id_t character);
nmo_status_t eng_character_set_active_animation(nmo_engine_t *engine, nmo_object_id_t character, nmo_object_id_t animation);
nmo_status_t eng_character_set_next_animation(nmo_engine_t *engine, nmo_object_id_t character, nmo_object_id_t animation, uint32_t mode);
nmo_status_t eng_character_set_next_animation_warp(nmo_engine_t *engine, nmo_object_id_t character, nmo_object_id_t animation, uint32_t mode, float length);
nmo_object_id_t eng_character_warper(nmo_engine_t *engine, nmo_object_id_t character);
bool eng_character_warper_parameters(nmo_engine_t *engine, nmo_object_id_t character,
    uint32_t *mode, nmo_object_id_t *source, float *from, nmo_object_id_t *target, float *to);
nmo_status_t eng_character_process(nmo_engine_t *engine, nmo_object_id_t character, float delta);
bool eng_character_automatic(nmo_engine_t *engine, nmo_object_id_t character);
bool eng_character_set_automatic(nmo_engine_t *engine, nmo_object_id_t character, bool automatic);
void eng_character_stop_automatic(nmo_engine_t *engine, nmo_object_id_t character);
nmo_object_id_t eng_character_floor_reference(nmo_engine_t *engine, nmo_object_id_t character);
bool eng_character_set_floor_reference(nmo_engine_t *engine, nmo_object_id_t character, nmo_object_id_t floor);
nmo_status_t eng_character_play_secondary(nmo_engine_t *engine, nmo_object_id_t character,
                                          nmo_object_id_t animation, float frame, uint32_t flags, uint32_t loops);
nmo_status_t eng_character_play_secondary_warp(nmo_engine_t *engine, nmo_object_id_t character,
    nmo_object_id_t animation, float frame, uint32_t flags, float length, uint32_t loops);
nmo_status_t eng_character_stop_secondary(nmo_engine_t *engine, nmo_object_id_t character, nmo_object_id_t animation);
nmo_status_t eng_character_stop_secondary_warp(nmo_engine_t *engine, nmo_object_id_t character,
    nmo_object_id_t animation, bool warp, float length);
nmo_status_t eng_character_stop_secondary_from_animation(nmo_engine_t *engine, nmo_object_id_t character,
    nmo_object_id_t animation, float length);
void eng_character_flush_secondary(nmo_engine_t *engine, nmo_object_id_t character);
size_t eng_character_secondary_count(nmo_engine_t *engine, nmo_object_id_t character);
nmo_object_id_t eng_character_secondary_animation(nmo_engine_t *engine, nmo_object_id_t character, size_t index);
nmo_object_id_t eng_character_secondary_warper(nmo_engine_t *engine, nmo_object_id_t character, size_t index);
/* A copy's playback: the original's frame destination, and no next animation unless it takes it
   (the world's copy of the row brought the references and the animation list) */
void eng_copy_character(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target, bool copy_next);

/* The module's manager, which src/engine/modules.c adds to every engine */
extern const eng_manager_desc_t eng_characters_desc;

/* The character a body part is of, 0 for none */
nmo_object_id_t eng_character_of_bodypart(nmo_engine_t *engine, nmo_object_id_t bodypart);

/* The module's object kind, which src/engine/modules.c adds to every engine */
extern const eng_object_kind_t eng_character_kind;

#endif /* ENG_MOTION_ANIMATION_ANIMATION_CHARACTER_H */

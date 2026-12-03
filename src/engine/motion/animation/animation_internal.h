/** @file animation_internal.h Internal state shared within motion/animation/. */
#ifndef ENG_MOTION_ANIMATION_ANIMATION_INTERNAL_H
#define ENG_MOTION_ANIMATION_ANIMATION_INTERNAL_H

#include "../../engine_internal.h"
#include "animation.h"
#include "animation_character.h"

typedef struct eng_animation_member {
    nmo_object_id_t id, entity;
} eng_animation_member_t;

typedef struct eng_keyed_animation {
    nmo_object_id_t id, root_animation; /* the root entity is the world's */
    nmo_vector_t offset;
    bool ready;
    bool sorted;
    nmo_object_id_t sort_character, sort_root, sort_floor;
    nmo_array_t /* eng_animation_member_t */ members;
    nmo_array_t /* eng_animation_channel_t */ order;
} eng_keyed_animation_t;

typedef struct eng_animations {
    nmo_component_id_t keyed_cid;  /* NMO_COMPONENT_SPARSE of eng_keyed_animation_t */
    nmo_component_id_t parent_cid; /* NMO_COMPONENT_SPARSE of nmo_object_id_t */
    eng_map_t consumed;            /* Saved root vectors transferred from these objects */
} eng_animations_t;

typedef struct eng_characters {
    nmo_component_id_t character_cid; /* NMO_COMPONENT_COLUMN on NMO_CID_CHARACTER */
} eng_characters_t;

static inline eng_animations_t *eng_animations_state(const nmo_engine_t *engine)
{
    return (eng_animations_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_ANIMATIONS);
}

static inline eng_characters_t *eng_characters_state(const nmo_engine_t *engine)
{
    return (eng_characters_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_CHARACTERS);
}

nmo_status_t eng_object_animation_export_state(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    void *exported_state,
    const eng_export_context_t *ctx);

#endif /* ENG_MOTION_ANIMATION_ANIMATION_INTERNAL_H */

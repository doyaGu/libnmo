/** @file texture_internal.h Internal state shared within objects/texture/. */
#ifndef ENG_OBJECTS_TEXTURE_TEXTURE_INTERNAL_H
#define ENG_OBJECTS_TEXTURE_TEXTURE_INTERNAL_H

#include "../../engine_internal.h"
#include "texture.h"

typedef struct eng_textures {
    nmo_component_id_t texture_cid;
    nmo_array_t /* eng_image_t */ images;
    nmo_array_t /* eng_image_t */ user_mipmaps; /* a texture's saved mipmap levels, `slot` their level */
    nmo_array_t /* eng_image_t */ cube_faces;   /* a cube map's faces, `slot` the face */
    uint32_t image_version;
    uint32_t flush_generation;         /* bumped when the host has to upload every texture again */
} eng_textures_t;

static inline eng_textures_t *eng_textures_state(const nmo_engine_t *engine)
{
    return (eng_textures_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_TEXTURES);
}

/* Decode an embedded slot payload (reader / raw / bitmap2) strictly read-only. */
uint8_t *eng_decode_embedded_slot(const nmo_bitmap_slots_t *state, uint32_t index,
                                  nmo_arena_t *arena, int *w, int *h, int *ch);

#endif /* ENG_OBJECTS_TEXTURE_TEXTURE_INTERNAL_H */

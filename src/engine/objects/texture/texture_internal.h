/** @file texture_internal.h Internal state shared within objects/texture/. */
#ifndef ENG_OBJECTS_TEXTURE_TEXTURE_INTERNAL_H
#define ENG_OBJECTS_TEXTURE_TEXTURE_INTERNAL_H

#include "../../engine_internal.h"
#include "texture.h"

typedef struct eng_textures {
    ENG_VEC(eng_texture_t) textures;
    ENG_VEC(eng_image_t) images;
    ENG_VEC(eng_image_t) user_mipmaps; /* a texture's saved mipmap levels, `slot` their level */
    ENG_VEC(eng_image_t) cube_faces;   /* a cube map's faces, `slot` the face */
    uint32_t image_version;
    uint32_t flush_generation;         /* bumped when the host has to upload every texture again */
} eng_textures_t;

static inline eng_textures_t *eng_textures_state(const nmo_engine_t *engine)
{
    return (eng_textures_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_TEXTURES);
}

#endif /* ENG_OBJECTS_TEXTURE_TEXTURE_INTERNAL_H */

/**
 * @file objects/texture/texture.h
 * @brief Textures in time (bitmap slots, movie frames), as the render module
 *        keeps them. Sounds are in io/audio/audio.h.
 */

#ifndef ENG_OBJECTS_TEXTURE_TEXTURE_H
#define ENG_OBJECTS_TEXTURE_TEXTURE_H

#include "../../kernel/base/base.h"
#include "../../kernel/entity3d/transform.h"
#include "engine/nmo_engine_render.h"

#include "object/builtin/nmo_bitmap_slots.h"

/* An image of a texture's slot, decoded the first time the host asks for it */
typedef struct eng_image {
    nmo_object_id_t texture;
    int32_t slot;
    int32_t width, height;
    uint8_t *rgba;
    uint32_t version;
} eng_image_t;

/* An AVI movie's frames, decoded as they are asked for */
typedef struct eng_movie eng_movie_t;

/* A texture's bitmap slots as CKBitmapData has them: a loaded movie's frames, or its own. */
/* An image as CKBitmapData keeps it in system memory: RGBA, unkeyed */
typedef struct eng_surface {
    int32_t width, height;
    uint8_t *rgba;
} eng_surface_t;

/* A texture's or sprite's bitmap as the module keeps it: its slots' run time images and files and
   its movie. Its settings (current slot, transparency, mipmap level) are the world's. */
typedef struct eng_texture {
    nmo_object_id_t id;
    int32_t slot_count;
    bool movie;
    eng_movie_t *movie_reader; /* Movie Load's movie; NULL when it cannot be decoded */
    ENG_VEC(char *) files; /* the file each slot was loaded from at run time (LoadImage); NULL: the file's */
    /* Each slot's image once a block wrote or sized it (rgba NULL: the file's) */
    ENG_VEC(eng_surface_t) surfaces;
    /* The user mipmap levels blocks set (CKTexture::SetUserMipMapMode); the file's otherwise */
    bool user_levels;
    ENG_VEC(eng_surface_t) levels;
    bool sprite; /* a CKSprite's bitmap, not a CKTexture's */
} eng_texture_t;

/* The texture module's state (the engine's textures): the textures' and sprites' bitmaps, the images
   decoded from them, saved mipmap levels and cube faces */
typedef struct eng_textures {
    ENG_VEC(eng_texture_t) textures;
    ENG_VEC(eng_image_t) images;
    ENG_VEC(eng_image_t) user_mipmaps; /* a texture's saved mipmap levels, `slot` their level */
    ENG_VEC(eng_image_t) cube_faces;   /* a cube map's faces, `slot` the face */
    uint32_t image_version;
    uint32_t flush_generation;         /* bumped when the host has to upload every texture again */
} eng_textures_t;
/* The bitmap settings of texture or sprite `id` as the world keeps them (0 or false for neither):
   CKBitmapData::GetCurrentSlot, IsTransparent (drawn keyed), GetTransparentColor (ARGB) and
   CKTexture's mipmap level (0 none, -1 as many as the size gives, else that many) */
int32_t eng_texture_current_slot(const nmo_engine_t *engine, nmo_object_id_t id);
bool eng_texture_transparent(const nmo_engine_t *engine, nmo_object_id_t id);
uint32_t eng_texture_transparent_color(const nmo_engine_t *engine, nmo_object_id_t id);
int32_t eng_texture_mipmap_level(const nmo_engine_t *engine, nmo_object_id_t id);
/* CKBitmapData::SetTransparent and SetTransparentColor; false for neither a texture nor a sprite */
bool eng_texture_set_transparent(nmo_engine_t *engine, nmo_object_id_t id, bool transparent);
bool eng_texture_set_transparent_color(nmo_engine_t *engine, nmo_object_id_t id, uint32_t argb);
/* nmo_engine_flush_textures(): every texture goes to the host again */
void eng_textures_flushed(nmo_engine_t *engine);
/* The engine's state of the bitmap of texture or sprite `id`, made the first time; NULL
   when `id` is neither a CKTexture nor a CKSprite. */
eng_texture_t *eng_texture(nmo_engine_t *engine, nmo_object_id_t id);
/* The bitmap slots the file gives texture or sprite `id` (a sprite sharing another's: that
   one's), empty for a sprite without; false when `id` is neither. */
bool eng_bitmap_view(const nmo_engine_t *engine, nmo_object_id_t id, nmo_bitmap_slots_t *out);
/* CKBitmapData::SetCurrentSlot: false (nothing done) for a slot it does not have */
bool eng_texture_set_slot(nmo_engine_t *engine, eng_texture_t *texture, int32_t slot);
/* CKTexture::UseMipmap: 1 or less than 0 for all the levels, more than 1 that many, 0 none */
void eng_texture_use_mipmap(nmo_engine_t *engine, nmo_object_id_t id, int32_t use);
/*
 * The frame count of the AVI movie `name` names (the AVI movie reader's
 * GetMovieFrameCount, from the main header); -1 when it is none.
 */
int32_t eng_movie_frame_count(nmo_engine_t *engine, const char *name);
/* media/movie.c */
/* The movie file `name` names, read whole; NULL when it is no AVI of MS Video 1 at 16 bits. */
eng_movie_t *eng_movie_open(nmo_engine_t *engine, const char *name);
void eng_movie_close(eng_movie_t *movie);
/* Frame `frame` as RGBA, top row first, owned by the movie until the next call */
bool eng_movie_frame(eng_movie_t *movie, int32_t frame, const uint8_t **out_rgba,
                     int32_t *out_width, int32_t *out_height);
/* CKTexture::LoadImage: slot `slot` shows file `name` from now on; false when it cannot be read. */
bool eng_texture_load(nmo_engine_t *engine, eng_texture_t *texture, const char *name, int32_t slot);
bool eng_copy_texture(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy);
/* CKBitmapData::LockSurfacePtr: slot `slot`'s image (-1 the current one) to write, read
   from the file the first time; NULL when there is none (no image, a movie). Blocks call
   eng_texture_changed once they wrote it. */
eng_surface_t *eng_texture_surface(nmo_engine_t *engine, eng_texture_t *texture, int32_t slot);
/* CKBitmapData::GetWidth/GetHeight: the size of the first slot with an image; false for none */
bool eng_bitmap_size(nmo_engine_t *engine, eng_texture_t *texture, int32_t *w, int32_t *h);
/* CKTexture::Create(width, height, 32, slot): an opaque black image; false (nothing done)
   for a size of 0, or another size than the texture's when it has other slots. */
bool eng_texture_create(nmo_engine_t *engine, eng_texture_t *texture, int32_t width, int32_t height,
                        int32_t slot);
/* CKBitmapData::ResizeImages: every slot's image to that size (VxResizeImage32); false for
   a movie, a texture without an image, or a size of 0. */
bool eng_texture_resize(nmo_engine_t *engine, eng_texture_t *texture, int32_t width, int32_t height);
/* VxResizeImage32: `src` (w1 x h1 pixels of 32 bits) scaled to `dst` (w2 x h2), averaging
   the pixels a smaller image covers and mixing neighbours for a larger one. */
void eng_resize_image32(const uint32_t *src, int32_t w1, int32_t h1, uint32_t *dst, int32_t w2, int32_t h2);
/* CKTexture::SetUserMipMapMode(TRUE): levels down to 1x1, clear, for a single slot texture of
   power of two sides; the file's levels when it has some. False when it cannot. */
bool eng_texture_use_user_levels(nmo_engine_t *engine, eng_texture_t *texture);

/* Whether the file `name` names is there to read. */
bool eng_media_file_exists(nmo_engine_t *engine, const char *name);

/* A texture's image changed (Texture Load, a slot change): decode it again */
void eng_texture_changed(nmo_engine_t *engine, nmo_object_id_t texture);

/* The module's manager, which src/engine/modules.c adds to every engine */
extern const eng_manager_desc_t eng_textures_desc;

/* The module's object kind, which src/engine/modules.c adds to every engine */
extern const eng_object_kind_t eng_texture_kind;

#endif /* ENG_OBJECTS_TEXTURE_TEXTURE_H */

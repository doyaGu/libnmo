/** @file nmo_engine_bitmap.h Loading images into runtime bitmap slots. */

#ifndef NMO_ENGINE_BITMAP_H
#define NMO_ENGINE_BITMAP_H

#include "core/nmo_color.h"
#include "core/nmo_math.h"
#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_BITMAP_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_BITMAP_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Check whether a texture or sprite has runtime bitmap slots. */
NMO_API bool nmo_engine_bitmap_exists(nmo_engine_t *engine, nmo_object_id_t bitmap);
/** Load a file into a bitmap slot. Return false for a movie or unreadable file. */
NMO_API bool nmo_engine_bitmap_load(nmo_engine_t *engine, nmo_object_id_t bitmap, const char *name,
                                    int32_t slot);
/** Load and decode a sprite image, updating the sprite size and the source rectangle for slot 0. */
NMO_API bool nmo_engine_sprite_load_image(nmo_engine_t *engine, nmo_object_id_t sprite, const char *name,
                                          int32_t slot);

/** Return the number of live slots. */
NMO_API int32_t nmo_engine_bitmap_slot_count(nmo_engine_t *engine, nmo_object_id_t bitmap);
NMO_API bool nmo_engine_bitmap_set_slot(nmo_engine_t *engine, nmo_object_id_t bitmap, int32_t slot);
NMO_API void nmo_engine_bitmap_use_mipmaps(nmo_engine_t *engine, nmo_object_id_t bitmap, bool enabled);
/** Set the key color. A subsequent keying change notifies render consumers. */
NMO_API void nmo_engine_bitmap_set_key_color(nmo_engine_t *engine, nmo_object_id_t bitmap, uint32_t argb);
NMO_API void nmo_engine_bitmap_set_keying(nmo_engine_t *engine, nmo_object_id_t bitmap, bool enabled);
/** Paint with a solid brush or a texture pen using the bitmap's pixel blend mode. */
NMO_API bool nmo_engine_bitmap_paint(nmo_engine_t *engine, nmo_object_id_t bitmap, const nmo_vector2_t *uv,
                                     const nmo_color_t *color, int32_t size, nmo_object_id_t pen,
                                     int32_t mode);
/** Resize all slots or create a fresh slot 0. Round the positive dimensions up to powers of two. */
NMO_API void nmo_engine_bitmap_resize_power_of_two(nmo_engine_t *engine, nmo_object_id_t bitmap,
                                                   int32_t width, int32_t height, bool clear);
/** Prepare user mipmap levels and report the current base slot size (zero without a surface). */
NMO_API void nmo_engine_bitmap_prepare_user_mipmaps(nmo_engine_t *engine, nmo_object_id_t bitmap,
                                                    int32_t *width, int32_t *height);
/** Copy a source bitmap into a user mipmap level with the expected dimensions. */
NMO_API bool nmo_engine_bitmap_copy_mipmap(nmo_engine_t *engine, nmo_object_id_t bitmap, size_t level,
                                           nmo_object_id_t source, int32_t width, int32_t height);
/** Notify render consumers after editing mipmap levels. */
NMO_API void nmo_engine_bitmap_mipmaps_changed(nmo_engine_t *engine, nmo_object_id_t bitmap);

/** Change the keying flag during a bitmap edit. Invalidate after the last change. */
NMO_API void nmo_engine_bitmap_set_transparency(nmo_engine_t *engine, nmo_object_id_t id, bool transparent);
/** Discard cached pixels so the next draw uses the current bitmap settings. */
NMO_API void nmo_engine_bitmap_invalidate(nmo_engine_t *engine, nmo_object_id_t id);

/** Evict video textures, preserving their system-memory images. */
NMO_API void nmo_engine_flush_textures(nmo_engine_t *engine);
NMO_API void nmo_engine_list_texture_files(nmo_engine_t *engine, nmo_object_id_t array);
NMO_API bool nmo_engine_texture_extract_alpha(nmo_engine_t *engine, nmo_object_id_t texture);
NMO_API bool nmo_engine_texture_write_first_slot(nmo_engine_t *engine, nmo_object_id_t texture, const char *name);

/** Convolve the current slot with a 3 by 3 kernel using CK's fixed-point weights. */
NMO_API void nmo_engine_bitmap_filter(nmo_engine_t *engine, nmo_object_id_t target,
    const int32_t matrix[9], int32_t scale);
/** Blend current slots of equally sized bitmaps using CK's fixed-point weights. */
NMO_API void nmo_engine_bitmap_blend(nmo_engine_t *engine, nmo_object_id_t target,
    nmo_object_id_t first, nmo_object_id_t second, float factor);
/** Combine `color` into the target's current slot using per-channel filter weights. */
NMO_API void nmo_engine_bitmap_combine_color(nmo_engine_t *engine, nmo_object_id_t target,
    nmo_object_id_t color, const float filter[4]);
/** Copy the blue channel of `alpha`'s current slot into the target's alpha channel. */
NMO_API void nmo_engine_bitmap_apply_alpha(nmo_engine_t *engine, nmo_object_id_t target,
    nmo_object_id_t alpha);
/** Advance the ripple simulation in the bitmap's two slots and swap them. */
NMO_API void nmo_engine_bitmap_ripple(nmo_engine_t *engine, nmo_object_id_t target,
    int32_t damping, const float border_color[4]);
/** Sample a slot using the requested address mode. Return true for coordinates outside the range. */
NMO_API bool nmo_engine_bitmap_sample(nmo_engine_t *engine, nmo_object_id_t target, int32_t slot,
    const float uv[2], bool homogeneous, int32_t mode, float color[4]);
/** Return the file basename, borrowed until the bitmap changes, or an empty string. */
NMO_API const char *nmo_engine_bitmap_file_name(nmo_engine_t *engine, nmo_object_id_t target);
/** Return the first available slot's dimensions. */
NMO_API bool nmo_engine_bitmap_dimensions(nmo_engine_t *engine, nmo_object_id_t target, int32_t *width, int32_t *height);
NMO_API bool nmo_engine_bitmap_open_movie(nmo_engine_t *engine, nmo_object_id_t target, const char *path);
/** Schedule a face-zero framebuffer copy when the rectangles have identical dimensions. */
NMO_API bool nmo_engine_queue_bitmap_buffer_copy(nmo_engine_t *engine, nmo_object_id_t target,
    const float source[4], const float destination[4]);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_BITMAP_H */

/**
 * @file texture_export.c
 * @brief Read-only projection of runtime texture and sprite slot mutations on export.
 */

#include "texture_internal.h"

#include "core/nmo_arena.h"
#include "core/nmo_utils.h"
#include "object/builtin/nmo_bitmap_slots.h"
#include "object/builtin/nmo_sprite_schemas.h"
#include "object/builtin/nmo_texture_schemas.h"
#include "object/nmo_class_ids.h"

#include <string.h>

static const char *effective_slot_filename(
    const eng_texture_t *runtime,
    const nmo_bitmap_slots_t *src_slots,
    uint32_t slot)
{
    const char *rt_file = (size_t)slot < runtime->files.count
        ? NMO_ARRAY_DATA(char *, &runtime->files)[slot]
        : NULL;
    if (rt_file != NULL) {
        return rt_file;
    }
    const eng_surface_t *surf = (size_t)slot < runtime->surfaces.count
        ? &NMO_ARRAY_DATA(eng_surface_t, &runtime->surfaces)[slot]
        : NULL;
    if (surf != NULL && surf->dirty && surf->rgba != NULL) {
        return "";
    }
    if (src_slots->has_slot_filenames && src_slots->slot_filenames != NULL &&
        slot < src_slots->slot_count && src_slots->slot_filenames[slot] != NULL) {
        return src_slots->slot_filenames[slot];
    }
    return "";
}

static bool texture_has_slot_divergence(
    const eng_texture_t *runtime,
    const nmo_bitmap_slots_t *src_slots,
    bool *out_any_surface,
    bool *out_any_file,
    bool *out_slot_count_changed)
{
    bool any_surface = false;
    for (size_t i = 0u; i < runtime->surfaces.count; ++i) {
        const eng_surface_t *s = &NMO_ARRAY_DATA(eng_surface_t, &runtime->surfaces)[i];
        if (s->dirty && s->rgba != NULL && s->width > 0 && s->height > 0) {
            any_surface = true;
            break;
        }
    }
    bool any_file = false;
    for (size_t i = 0u; i < runtime->files.count; ++i) {
        if (NMO_ARRAY_DATA(char *, &runtime->files)[i] != NULL) {
            any_file = true;
            break;
        }
    }
    bool slot_count_changed =
        runtime->slot_count > 0 && (uint32_t)runtime->slot_count != src_slots->slot_count;
    *out_any_surface = any_surface;
    *out_any_file = any_file;
    *out_slot_count_changed = slot_count_changed;
    return any_surface || any_file || slot_count_changed;
}

static nmo_status_t export_bitmap_slots(
    const nmo_engine_t *engine,
    const eng_texture_t *runtime,
    const nmo_bitmap_slots_t *src_slots,
    const nmo_texture_state_t *src_texture,
    bool any_surface,
    nmo_arena_t *arena,
    nmo_bitmap_slots_t *out)
{
    memset(out, 0, sizeof(*out));
    const uint32_t target_slots =
        runtime->slot_count > 0 ? (uint32_t)runtime->slot_count : src_slots->slot_count;
    out->slot_count = target_slots;

    if (src_slots->has_movie_filename && src_slots->movie_filename != NULL) {
        out->has_movie_filename = 1u;
        out->movie_filename = (char *)nmo_arena_strdup(arena, src_slots->movie_filename);
        if (out->movie_filename == NULL) {
            return NMO_ERR_NOMEM;
        }
    }

    bool has_retained_embedded = false;
    if (src_slots->kind != CKTEXTURE_BITMAP_NONE) {
        for (uint32_t s = 0u; s < src_slots->slot_count && s < target_slots; ++s) {
            const char *rt_file = (size_t)s < runtime->files.count
                ? NMO_ARRAY_DATA(char *, &runtime->files)[s]
                : NULL;
            const eng_surface_t *surf = (size_t)s < runtime->surfaces.count
                ? &NMO_ARRAY_DATA(eng_surface_t, &runtime->surfaces)[s]
                : NULL;
            if (rt_file == NULL && (surf == NULL || !surf->dirty || surf->rgba == NULL)) {
                has_retained_embedded = true;
                break;
            }
        }
    }

    const bool need_raw = any_surface || has_retained_embedded;
    nmo_arena_t *scratch = NULL;
    if (need_raw && target_slots > 0u) {
        size_t raw_bytes = 0u;
        if (!nmo_safe_mul_size(target_slots, sizeof(*out->raw_slots), &raw_bytes)) {
            return NMO_ERR_LIMIT_EXCEEDED;
        }
        out->raw_slots = (nmo_texture_raw_slot_t *)nmo_arena_alloc(
            arena, raw_bytes, _Alignof(nmo_texture_raw_slot_t));
        if (out->raw_slots == NULL) {
            return NMO_ERR_NOMEM;
        }
        memset(out->raw_slots, 0, raw_bytes);
        out->kind = CKTEXTURE_BITMAP_RAW;

        for (uint32_t s = 0u; s < target_slots; ++s) {
            const eng_surface_t *surf = (size_t)s < runtime->surfaces.count
                ? &NMO_ARRAY_DATA(eng_surface_t, &runtime->surfaces)[s]
                : NULL;
            const char *rt_file = (size_t)s < runtime->files.count
                ? NMO_ARRAY_DATA(char *, &runtime->files)[s]
                : NULL;
            if (surf != NULL && surf->dirty && surf->rgba != NULL &&
                surf->width > 0 && surf->height > 0) {
                nmo_status_t st = nmo_texture_raw_slot_from_rgba32(
                    arena, surf->rgba, surf->width, surf->height, &out->raw_slots[s]);
                if (st != NMO_OK) {
                    nmo_arena_destroy(scratch);
                    return st;
                }
            } else if (rt_file != NULL) {
                /* Loaded via LoadImage: cleared raw slot lets slot_filenames reload from disk. */
            } else if (s < src_slots->slot_count && src_slots->kind != CKTEXTURE_BITMAP_NONE) {
                if (src_slots->kind == CKTEXTURE_BITMAP_RAW && src_slots->raw_slots != NULL) {
                    nmo_status_t st = nmo_texture_raw_slot_copy(
                        arena, &src_slots->raw_slots[s], &out->raw_slots[s]);
                    if (st != NMO_OK) {
                        nmo_arena_destroy(scratch);
                        return st;
                    }
                } else if (surf != NULL && surf->rgba != NULL &&
                           surf->width > 0 && surf->height > 0) {
                    nmo_status_t st = nmo_texture_raw_slot_from_rgba32(
                        arena, surf->rgba, surf->width, surf->height, &out->raw_slots[s]);
                    if (st != NMO_OK) {
                        nmo_arena_destroy(scratch);
                        return st;
                    }
                } else {
                    if (scratch == NULL) {
                        scratch = nmo_arena_create(engine->host_allocator, 1u << 16);
                        if (scratch == NULL) {
                            return NMO_ERR_NOMEM;
                        }
                    } else {
                        nmo_arena_reset(scratch);
                    }
                    int w = 0, h = 0, ch = 0;
                    uint8_t *rgba = eng_decode_embedded_slot(src_slots, s, scratch, &w, &h, &ch);
                    nmo_status_t decode_status = NMO_ERR_NOT_SUPPORTED;
                    if (rgba == NULL && src_texture != NULL) {
                        nmo_texture_image_t decoded;
                        decode_status = nmo_texture_decode_slot(
                            src_texture, s, scratch, &decoded, NULL);
                        if (decode_status == NMO_OK &&
                            decoded.rgba != NULL && decoded.width > 0 && decoded.height > 0) {
                            rgba = decoded.rgba;
                            w = decoded.width;
                            h = decoded.height;
                        }
                    }
                    const bool has_payload =
                        (src_slots->kind == CKTEXTURE_BITMAP_READER && src_slots->reader_slots != NULL &&
                         (src_slots->reader_slots[s].format_type != 0u ||
                          src_slots->reader_slots[s].data_size != 0u ||
                          src_slots->reader_slots[s].alpha_plane_size != 0u)) ||
                        (src_slots->kind == CKTEXTURE_BITMAP_BITMAP2 && src_slots->bitmap2_slots != NULL &&
                         src_slots->bitmap2_slots[s].buffer_size != 0u);
                    if (has_payload && (rgba == NULL || w <= 0 || h <= 0)) {
                        nmo_arena_destroy(scratch);
                        return decode_status != NMO_OK ? decode_status : NMO_ERR_INVALID_FORMAT;
                    }
                    if (rgba != NULL && w > 0 && h > 0) {
                        nmo_status_t st = nmo_texture_raw_slot_from_rgba32(
                            arena, rgba, w, h, &out->raw_slots[s]);
                        if (st != NMO_OK) {
                            nmo_arena_destroy(scratch);
                            return st;
                        }
                    }
                }
            }
        }
    } else {
        out->kind = CKTEXTURE_BITMAP_NONE;
    }
    nmo_arena_destroy(scratch);

    if (target_slots > 0u) {
        bool any_nonempty_name = false;
        for (uint32_t s = 0u; s < target_slots; ++s) {
            if (effective_slot_filename(runtime, src_slots, s)[0] != '\0') {
                any_nonempty_name = true;
                break;
            }
        }
        if (any_nonempty_name || src_slots->has_slot_filenames) {
            size_t names_bytes = 0u;
            if (!nmo_safe_mul_size(target_slots, sizeof(char *), &names_bytes)) {
                return NMO_ERR_LIMIT_EXCEEDED;
            }
            out->slot_filenames = (char **)nmo_arena_alloc(
                arena, names_bytes, _Alignof(char *));
            if (out->slot_filenames == NULL) {
                return NMO_ERR_NOMEM;
            }
            out->has_slot_filenames = 1u;
            for (uint32_t s = 0u; s < target_slots; ++s) {
                const char *name = effective_slot_filename(runtime, src_slots, s);
                out->slot_filenames[s] = (char *)nmo_arena_strdup(arena, name);
                if (out->slot_filenames[s] == NULL) {
                    return NMO_ERR_NOMEM;
                }
            }
        }
    }
    return NMO_OK;
}

static const eng_texture_t *texture_lookup_export_runtime(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_bitmap_slots_t *out_src_slots)
{
    const eng_textures_t *textures = eng_textures_state(engine);
    if (textures == NULL || textures->texture_cid == 0u) {
        return NULL;
    }
    const eng_texture_t *runtime = nmo_world_get(engine->world, id, textures->texture_cid);
    if (runtime == NULL || runtime->id != id || runtime->movie) {
        return NULL;
    }
    memset(out_src_slots, 0, sizeof(*out_src_slots));
    (void)eng_bitmap_view(engine, id, out_src_slots);
    return runtime;
}

nmo_status_t eng_texture_export_state(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    void *exported_state,
    const eng_export_context_t *ctx)
{
    if (engine == NULL || exported_state == NULL || ctx == NULL || ctx->arena == NULL ||
        class_id != NMO_CID_TEXTURE) {
        return NMO_OK;
    }
    nmo_texture_state_t *dst = (nmo_texture_state_t *)exported_state;
    nmo_texture_promote_for_modern_save(dst);

    nmo_bitmap_slots_t src_slots;
    const eng_texture_t *runtime = texture_lookup_export_runtime(engine, id, &src_slots);
    if (runtime == NULL) {
        return NMO_OK;
    }

    bool any_surface = false, any_file = false, slot_count_changed = false;
    bool slot_div = texture_has_slot_divergence(
        runtime, &src_slots, &any_surface, &any_file, &slot_count_changed);
    if (!slot_div && !runtime->user_levels && !runtime->levels_cleared) {
        return NMO_OK;
    }

    if (slot_div) {
        const nmo_texture_state_t *src_texture =
            (const nmo_texture_state_t *)nmo_world_get(engine->world, id, NMO_CID_TEXTURE);
        nmo_bitmap_slots_t exported_slots;
        nmo_status_t st = export_bitmap_slots(
            engine, runtime, &src_slots, src_texture, any_surface, ctx->arena, &exported_slots);
        if (st != NMO_OK) {
            return st;
        }
        nmo_texture_apply_bitmap_slots(dst, &exported_slots);
    }

    if (runtime->user_levels) {
        const uint32_t level_count = (uint32_t)runtime->levels.count;
        nmo_texture_raw_slot_t *mipmaps = NULL;
        if (level_count > 0u) {
            size_t lvl_bytes = 0u;
            if (!nmo_safe_mul_size(level_count, sizeof(*mipmaps), &lvl_bytes)) {
                return NMO_ERR_LIMIT_EXCEEDED;
            }
            mipmaps = (nmo_texture_raw_slot_t *)nmo_arena_alloc(
                ctx->arena, lvl_bytes, _Alignof(nmo_texture_raw_slot_t));
            if (mipmaps == NULL) {
                return NMO_ERR_NOMEM;
            }
            memset(mipmaps, 0, lvl_bytes);
            const eng_surface_t *levels = NMO_ARRAY_DATA(eng_surface_t, &runtime->levels);
            for (uint32_t l = 0u; l < level_count; ++l) {
                if (levels[l].rgba != NULL && levels[l].width > 0 && levels[l].height > 0) {
                    nmo_status_t st = nmo_texture_raw_slot_from_rgba32(
                        ctx->arena, levels[l].rgba, levels[l].width, levels[l].height,
                        &mipmaps[l]);
                    if (st != NMO_OK) {
                        return st;
                    }
                }
            }
        }
        nmo_status_t st = nmo_texture_set_user_mipmaps(dst, mipmaps, level_count);
        if (st != NMO_OK) {
            return st;
        }
    } else if (runtime->levels_cleared) {
        nmo_status_t st = nmo_texture_set_user_mipmaps(dst, NULL, 0u);
        if (st != NMO_OK) {
            return st;
        }
    }
    return NMO_OK;
}

nmo_status_t eng_sprite_export_state(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    void *exported_state,
    const eng_export_context_t *ctx)
{
    if (engine == NULL || exported_state == NULL || ctx == NULL || ctx->arena == NULL ||
        class_id != NMO_CID_SPRITE) {
        return NMO_OK;
    }
    nmo_bitmap_slots_t src_slots;
    const eng_texture_t *runtime = texture_lookup_export_runtime(engine, id, &src_slots);
    if (runtime == NULL) {
        return NMO_OK;
    }

    bool any_surface = false, any_file = false, slot_count_changed = false;
    if (!texture_has_slot_divergence(
            runtime, &src_slots, &any_surface, &any_file, &slot_count_changed)) {
        return NMO_OK;
    }

    nmo_sprite_state_t *dst = (nmo_sprite_state_t *)exported_state;
    nmo_bitmap_slots_t exported_slots;
    nmo_status_t st = export_bitmap_slots(
        engine, runtime, &src_slots, NULL, any_surface, ctx->arena, &exported_slots);
    if (st != NMO_OK) {
        return st;
    }
    dst->has_sprite_ref = false;
    dst->sprite_ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    dst->has_bitmap_data = true;
    dst->bitmap = exported_slots;
    return NMO_OK;
}

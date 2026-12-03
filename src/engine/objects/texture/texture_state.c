/**
 * @file texture_state.c
 * @brief Runtime texture slots and movie frames.
 */

#include "texture_internal.h"
#include "../../kernel/object/object_kind.h"
#include "engine/sdk/nmo_engine_bitmap.h"

#include "core/nmo_arena.h"
#include "core/nmo_utils.h"
#include "object/builtin/nmo_bitmap_slots.h"
#include "object/builtin/nmo_sprite_schemas.h"
#include "object/builtin/nmo_texture_schemas.h"
#include "object/nmo_class_ids.h"

#include "platform/nmo_platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const eng_screen_mode_t eng_screen_modes[ENG_SCREEN_MODE_COUNT] = {
    {640, 480, 16}, {640, 480, 32}, {800, 600, 16}, {800, 600, 32}, {1024, 768, 16}, {1024, 768, 32}};

/* The engine's state of texture `id`, made the first time; NULL when `id` is no CKTexture. */
/* A sprite's own state, or that of the sprite it shares its bitmap with (CKSprite::Load:
   CopySpriteData); NULL for none */
static const nmo_sprite_state_t *eng_sprite_bitmap_state(const nmo_engine_t *engine, nmo_object_id_t id)
{
    for (int depth = 0; id != 0 && depth < 8; depth++) {
        nmo_world_row_t object_row;
        nmo_world_resolve(engine->world, id, &object_row);
        if (object_row.class_id != NMO_CID_SPRITE) {
            return NULL;
        }
        const nmo_sprite_state_t *state = nmo_world_row_get(&object_row, NMO_CID_SPRITE);
        if (state == NULL || !state->has_sprite_ref) {
            return state;
        }
        id = nmo_world_ref(engine->world, id, &state->sprite_ref);
    }
    return NULL;
}

bool eng_bitmap_view(const nmo_engine_t *engine, nmo_object_id_t id, nmo_bitmap_slots_t *out)
{
    memset(out, 0, sizeof(*out));
    nmo_world_row_t object_row;
    nmo_world_resolve(engine->world, id, &object_row);
    uint32_t class_id = object_row.class_id;
    if (class_id == NMO_CID_TEXTURE) {
        const nmo_texture_state_t *state = nmo_world_row_get(&object_row, NMO_CID_TEXTURE);
        if (state == NULL) {
            return false;
        }
        out->kind = state->bitmap_kind;
        out->slot_count = state->slot_count;
        out->reader_slots = state->reader_slots;
        out->raw_slots = state->raw_slots;
        out->bitmap2_slots = state->bitmap2_slots;
        out->has_slot_filenames = state->has_slot_filenames;
        out->slot_filenames = state->slot_filenames;
        out->has_movie_filename = state->has_movie_filename;
        out->movie_filename = state->movie_filename;
        return true;
    }
    const nmo_sprite_state_t *sprite = class_id == NMO_CID_SPRITE ? eng_sprite_bitmap_state(engine, id) : NULL;
    if (sprite == NULL) {
        return false;
    }
    if (sprite->has_bitmap_data) {
        *out = sprite->bitmap;
    }
    return true;
}

eng_texture_t *eng_texture(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_textures_t *textures = eng_textures_state(engine);
    if (textures == NULL || textures->texture_cid == 0 || id == 0) return NULL;
    eng_texture_t *existing = nmo_world_get_mut(engine->world, id, textures->texture_cid);
    if (existing != NULL && existing->id == id) {
        return existing;
    }
    nmo_world_row_t object_row;
    if (!nmo_world_resolve(engine->world, id, &object_row)) {
        return NULL;
    }
    uint32_t class_id = object_row.class_id;
    if (class_id == NMO_CID_SPRITE) {
        /* A sprite's bitmap, as its file or the sprite it shares it with left it */
        const nmo_sprite_state_t *sprite = eng_sprite_bitmap_state(engine, id);
        if (sprite == NULL) {
            return NULL;
        }
        eng_texture_t *texture = nmo_world_sparse_ensure(engine->world, id, textures->texture_cid);
        if (texture == NULL) {
            return NULL;
        }
        texture->id = id;
        texture->sprite = true;
        texture->slot_count = sprite->has_bitmap_data ? (int32_t)sprite->bitmap.slot_count : 0;
        return texture;
    }
    if (class_id != NMO_CID_TEXTURE) {
        return NULL;
    }
    const nmo_texture_state_t *state = nmo_world_row_get(&object_row, NMO_CID_TEXTURE);
    eng_texture_t *texture = nmo_world_sparse_ensure(engine->world, id, textures->texture_cid);
    if (texture == NULL) {
        return NULL;
    }
    texture->id = id;
    texture->slot_count = state != NULL ? (int32_t)state->slot_count : 0;
    return texture;
}

/* The world's CKTexture of `id` (not a class derived from it); NULL for none */
static const nmo_texture_state_t *texture_row(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return id != 0 && !eng_destroyed(engine, id) && nmo_world_class(engine->world, id) == NMO_CID_TEXTURE
        ? nmo_world_get(engine->world, id, NMO_CID_TEXTURE) : NULL;
}

/* The world's CKSprite of `id`, whose own settings a load copied from the sprite it shares; NULL for
   none */
static const nmo_sprite_state_t *sprite_row(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return id != 0 && !eng_destroyed(engine, id) && nmo_world_class(engine->world, id) == NMO_CID_SPRITE
        ? nmo_world_get(engine->world, id, NMO_CID_SPRITE) : NULL;
}

int32_t eng_texture_current_slot(const nmo_engine_t *engine, nmo_object_id_t id)
{
    const nmo_texture_state_t *texture = texture_row(engine, id);
    if (texture != NULL) return texture->has_current_slot ? texture->current_slot : 0;
    const nmo_sprite_state_t *sprite = sprite_row(engine, id);
    return sprite != NULL && sprite->has_slot ? (int32_t)sprite->current_slot : 0;
}

bool eng_texture_transparent(const nmo_engine_t *engine, nmo_object_id_t id)
{
    const nmo_texture_state_t *texture = texture_row(engine, id);
    if (texture != NULL) return texture->is_transparent != 0;
    const nmo_sprite_state_t *sprite = sprite_row(engine, id);
    return sprite != NULL && sprite->has_transparency && sprite->is_transparent;
}

uint32_t eng_texture_transparent_color(const nmo_engine_t *engine, nmo_object_id_t id)
{
    const nmo_texture_state_t *texture = texture_row(engine, id);
    if (texture != NULL) return texture->has_transparent_color ? texture->transparent_color : 0u;
    const nmo_sprite_state_t *sprite = sprite_row(engine, id);
    return sprite != NULL && sprite->has_transparency ? sprite->transparent_color : 0u;
}

int32_t eng_texture_mipmap_level(const nmo_engine_t *engine, nmo_object_id_t id)
{
    /* the file's level count, 0xFF standing for every level (an old file's mipmap flag and saved
       levels made it so as the file loaded) */
    const nmo_texture_state_t *texture = texture_row(engine, id);
    return texture == NULL ? 0 : texture->mipmap_level == 0xFF ? -1 : texture->mipmap_level;
}

/* A bitmap setting written: the world's state marks what a save then writes */
typedef enum bitmap_setting { SETTING_SLOT, SETTING_TRANSPARENT, SETTING_COLOR, SETTING_MIPMAP } bitmap_setting_t;

static bool set_setting(nmo_engine_t *engine, nmo_object_id_t id, bitmap_setting_t setting, int32_t value)
{
    if (texture_row(engine, id) != NULL) {
        nmo_texture_state_t *texture = nmo_world_get_mut(engine->world, id, NMO_CID_TEXTURE);
        if (texture == NULL) return false;
        switch (setting) {
        case SETTING_SLOT: texture->current_slot = value; break;
        case SETTING_TRANSPARENT: texture->is_transparent = value != 0; break;
        case SETTING_COLOR: texture->transparent_color = (uint32_t)value; break;
        case SETTING_MIPMAP: texture->mipmap_level = value < 0 ? 0xFF : (uint8_t)(value > 0xFE ? 0xFE : value); break;
        }
        nmo_texture_state_settings_changed(texture);
        return true;
    }
    if (sprite_row(engine, id) == NULL || setting == SETTING_MIPMAP) return false;
    nmo_sprite_state_t *sprite = nmo_world_get_mut(engine->world, id, NMO_CID_SPRITE);
    if (sprite == NULL) return false;
    switch (setting) {
    case SETTING_SLOT:
        sprite->current_slot = (uint32_t)value;
        sprite->has_slot = true;
        break;
    case SETTING_TRANSPARENT:
    case SETTING_COLOR:
        if (!sprite->has_transparency) {
            sprite->is_transparent = false;
            sprite->transparent_color = 0u;
        }
        if (setting == SETTING_TRANSPARENT) sprite->is_transparent = value != 0;
        else sprite->transparent_color = (uint32_t)value;
        sprite->has_transparency = true;
        break;
    default:
        break;
    }
    return true;
}

bool eng_texture_set_slot(nmo_engine_t *engine, eng_texture_t *texture, int32_t slot)
{
    if (slot < 0 || slot >= texture->slot_count) {
        return false;
    }
    return set_setting(engine, texture->id, SETTING_SLOT, slot);
}

bool eng_texture_set_transparent(nmo_engine_t *engine, nmo_object_id_t id, bool transparent)
{
    return set_setting(engine, id, SETTING_TRANSPARENT, transparent ? 1 : 0);
}

bool eng_texture_set_transparent_color(nmo_engine_t *engine, nmo_object_id_t id, uint32_t argb)
{
    return set_setting(engine, id, SETTING_COLOR, (int32_t)argb);
}

void eng_texture_use_mipmap(nmo_engine_t *engine, nmo_object_id_t id, int32_t use)
{
    if (eng_texture(engine, id) != NULL) {
        set_setting(engine, id, SETTING_MIPMAP, use == 1 || use < 0 ? -1 : use > 1 ? use : 0);
    }
}

int32_t nmo_engine_texture_current_slot(const nmo_engine_t *engine, nmo_object_id_t texture_id)
{
    return engine != NULL ? eng_texture_current_slot(engine, texture_id) : 0;
}

/* A module's bitmaps loaded, as CK's loads leave them: a sprite sharing another's bitmap takes its
   transparency and current slot (CKSprite::Load: CopySpriteData, its own sections unread), and a
   texture with saved mipmap levels uses every level (CKTexture::Load: SetUserMipMapMode) */
static nmo_status_t textures_loaded(nmo_engine_t *engine, void *manager_state, const eng_range_t *range)
{
    (void)manager_state;
    nmo_world_query_desc_t sprites = eng_range_query(engine, range, NMO_CID_SPRITE, false);
    nmo_object_id_t *ids = NULL;
    size_t count = nmo_world_collect(engine->world, &sprites, &ids);
    for (size_t i = 0; i < count; i++) {
        const nmo_sprite_state_t *own = sprite_row(engine, ids[i]);
        const nmo_sprite_state_t *source = own != NULL && own->has_sprite_ref ? eng_sprite_bitmap_state(engine, ids[i]) : NULL;
        if (source == NULL || source == own) continue;
        const bool has_transparency = source->has_transparency, is_transparent = source->is_transparent;
        const uint32_t color = source->transparent_color, slot = source->current_slot;
        const bool has_slot = source->has_slot;
        if (own->has_transparency == has_transparency && own->is_transparent == is_transparent &&
            own->transparent_color == color && own->has_slot == has_slot && own->current_slot == slot) {
            continue;
        }
        nmo_sprite_state_t *written = nmo_world_get_mut(engine->world, ids[i], NMO_CID_SPRITE);
        if (written == NULL) {
            eng_storage_free(engine->host_allocator, ids);
            return NMO_ERR_NOMEM;
        }
        written->has_transparency = has_transparency;
        written->is_transparent = is_transparent;
        written->transparent_color = color;
        written->has_slot = has_slot;
        written->current_slot = slot;
    }
    eng_storage_free(engine->host_allocator, ids);
    nmo_world_query_desc_t textures = eng_range_query(engine, range, NMO_CID_TEXTURE, false);
    count = nmo_world_collect(engine->world, &textures, &ids);
    for (size_t i = 0; i < count; i++) {
        const nmo_texture_state_t *state = texture_row(engine, ids[i]);
        if (state == NULL || state->mipmap_level != 0 || !state->has_user_mipmaps || state->user_mipmap_count == 0) {
            continue;
        }
        nmo_texture_state_t *written = nmo_world_get_mut(engine->world, ids[i], NMO_CID_TEXTURE);
        if (written == NULL) {
            eng_storage_free(engine->host_allocator, ids);
            return NMO_ERR_NOMEM;
        }
        written->mipmap_level = 0xFF;
        nmo_texture_state_settings_changed(written);
    }
    eng_storage_free(engine->host_allocator, ids);
    return NMO_OK;
}

/*
 * The frame count of the AVI movie `name` names (the AVI movie reader's
 * GetMovieFrameCount, from the main header); -1 when it is none.
 */
int32_t eng_movie_frame_count(nmo_engine_t *engine, const char *name)
{
    const char *path = eng_resolve_file(engine, name);
    FILE *file = path != NULL ? nmo_platform_fopen(path, "rb") : NULL;
    if (file == NULL) {
        return -1;
    }
    /* RIFF <size> AVI  LIST <size> hdrl avih <size> MainAVIHeader */
    unsigned char header[52];
    size_t read = fread(header, 1, sizeof(header), file);
    fclose(file);
    if (read != sizeof(header) || memcmp(header, "RIFF", 4) != 0 ||
        memcmp(header + 8, "AVI ", 4) != 0 || memcmp(header + 12, "LIST", 4) != 0 ||
        memcmp(header + 20, "hdrl", 4) != 0 || memcmp(header + 24, "avih", 4) != 0) {
        return -1;
    }
    int32_t frames = 0;
    memcpy(&frames, header + 32 + 16, sizeof(frames)); /* dwTotalFrames */
    return frames > 0 ? frames : -1;
}

/* Whether the file `name` names is there to read. */
bool eng_texture_load(nmo_engine_t *engine, eng_texture_t *texture, const char *name, int32_t slot)
{
    size_t size = 0;
    unsigned char *data = slot >= 0 ? eng_read_path_file(engine, engine->host_allocator, name, 0, &size) : NULL;
    if (data == NULL) {
        return false;
    }
    eng_storage_free(engine->host_allocator, data);
    char *copy = eng_storage_strdup(engine->world_allocator, name);
    while (copy != NULL && texture->files.count <= (size_t)slot) {
        char **item = NULL;
        if (!NMO_ARRAY_PUSH(&texture->files, engine->world_allocator, item)) {
            eng_storage_free(engine->world_allocator, copy);
            return false;
        }
    }
    if (copy == NULL) {
        return false;
    }
    eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(char *, &texture->files)[slot]);
    NMO_ARRAY_DATA(char *, &texture->files)[slot] = copy;
    if ((size_t)slot < texture->surfaces.count) {
        eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_surface_t, &texture->surfaces)[slot].rgba); /* the slot is the file's again */
        NMO_ARRAY_DATA(eng_surface_t, &texture->surfaces)[slot] = (eng_surface_t){0, 0, NULL};
    }
    if (slot >= texture->slot_count) {
        texture->slot_count = slot + 1;
    }
    eng_texture_changed(engine, texture->id);
    return true;
}

bool nmo_engine_bitmap_exists(nmo_engine_t *engine, nmo_object_id_t id)
{
    return engine != NULL && eng_texture(engine, id) != NULL;
}

bool nmo_engine_bitmap_load(nmo_engine_t *engine, nmo_object_id_t id, const char *name, int32_t slot)
{
    eng_texture_t *bitmap = engine != NULL ? eng_texture(engine, id) : NULL;
    return bitmap != NULL && name != NULL && name[0] != '\0' && slot >= 0 && !bitmap->movie &&
           eng_texture_load(engine, bitmap, name, slot);
}

static void release_texture_data(nmo_engine_t *engine, eng_texture_t *texture)
{
    for (size_t f = 0; f < texture->files.count; f++) eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(char *, &texture->files)[f]);
    for (size_t s = 0; s < texture->surfaces.count; s++) eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_surface_t, &texture->surfaces)[s].rgba);
    for (size_t l = 0; l < texture->levels.count; l++) eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_surface_t, &texture->levels)[l].rgba);
    nmo_array_dispose(&texture->files);
    nmo_array_dispose(&texture->surfaces);
    nmo_array_dispose(&texture->levels);
    eng_movie_close(texture->movie_reader);
}

static bool copy_texture_surface(nmo_engine_t *engine, eng_surface_t *dest, const eng_surface_t *source)
{
    *dest = (eng_surface_t){.width = source->width, .height = source->height};
    if (source->rgba == NULL) return true;
    if (source->width <= 0 || source->height <= 0 ||
        (size_t)source->width > SIZE_MAX / 4u / (size_t)source->height) return false;
    size_t bytes = (size_t)source->width * (size_t)source->height * 4u;
    dest->rgba = eng_storage_calloc(engine->world_allocator, 1, bytes);
    if (dest->rgba == NULL) return false;
    memcpy(dest->rgba, source->rgba, bytes);
    return true;
}

bool eng_copy_texture(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy)
{
    const eng_textures_t *textures = eng_textures_state(engine);
    const eng_texture_t *source =
        textures != NULL && textures->texture_cid != 0 && original != 0
            ? (const eng_texture_t *)nmo_world_get(engine->world, original, textures->texture_cid)
            : NULL;
    if (source == NULL || source->id != original || source->movie) return true;
    eng_texture_t staged = {
        .id = copy, .slot_count = source->slot_count, .user_levels = source->user_levels,
        .sprite = source->sprite,
    };
    for (size_t i = 0; i < source->files.count; i++) {
        char **slot = NULL;
        if (!NMO_ARRAY_PUSH(&staged.files, engine->world_allocator, slot)) goto fail;
        const char *file = NMO_ARRAY_DATA(char *, &source->files)[i];
        if (file != NULL && (*slot = eng_storage_strdup(engine->world_allocator, file)) == NULL) goto fail;
    }
    for (size_t i = 0; i < source->surfaces.count; i++) {
        eng_surface_t *slot = NULL;
        if (!NMO_ARRAY_PUSH(&staged.surfaces, engine->world_allocator, slot) || !copy_texture_surface(engine, slot, &NMO_ARRAY_DATA(eng_surface_t, &source->surfaces)[i])) {
            goto fail;
        }
    }
    for (size_t i = 0; i < source->levels.count; i++) {
        eng_surface_t *slot = NULL;
        if (!NMO_ARRAY_PUSH(&staged.levels, engine->world_allocator, slot) || !copy_texture_surface(engine, slot, &NMO_ARRAY_DATA(eng_surface_t, &source->levels)[i])) {
            goto fail;
        }
    }
    eng_texture_t *dest = eng_texture(engine, copy);
    if (dest == NULL) goto fail;
    release_texture_data(engine, dest);
    *dest = staged;
    eng_texture_changed(engine, copy);
    return true;
fail:
    release_texture_data(engine, &staged);
    return false;
}

static void texture_remove(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)world;
    (void)id;
    nmo_engine_t *engine = (nmo_engine_t *)user;
    release_texture_data(engine, (eng_texture_t *)data);
    memset(data, 0, sizeof(eng_texture_t));
}

static void textures_init(nmo_engine_t *engine, void *manager_state)
{
    eng_textures_t *textures = (eng_textures_t *)manager_state;
    const nmo_component_desc_t desc = {
        .kind = NMO_COMPONENT_SPARSE,
        .size = sizeof(eng_texture_t),
        .align = _Alignof(eng_texture_t),
        .hooks = {.user = engine, .remove = texture_remove},
    };
    (void)nmo_world_register_component(engine->world, &desc, &textures->texture_cid);
}

static void free_textures(nmo_engine_t *engine, void *manager_state)
{
    eng_textures_t *textures = (eng_textures_t *)manager_state;
    if (textures == NULL) return;
    for (size_t i = 0; i < textures->images.count; i++) eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_image_t, &textures->images)[i].rgba);
    nmo_array_dispose(&textures->images);
    for (size_t i = 0; i < textures->user_mipmaps.count; i++) eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_image_t, &textures->user_mipmaps)[i].rgba);
    nmo_array_dispose(&textures->user_mipmaps);
    for (size_t i = 0; i < textures->cube_faces.count; i++) eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_image_t, &textures->cube_faces)[i].rgba);
    nmo_array_dispose(&textures->cube_faces);
}

bool eng_media_file_exists(nmo_engine_t *engine, const char *name)
{
    const char *path = eng_resolve_file(engine, name);
    FILE *file = path != NULL ? nmo_platform_fopen(path, "rb") : NULL;
    if (file != NULL) {
        fclose(file);
    }
    return file != NULL;
}

/* The copy values of a texture (its kind's copy) */
static nmo_status_t textures_copy_values(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy,
                                        const eng_copy_t *set)
{
    (void)set;
    const uint32_t class_id = nmo_world_class(engine->world, original);
    return (!nmo_type_registry_is_class_derived_from(engine->types, class_id, NMO_CID_TEXTURE) ||
           eng_copy_texture(engine, original, copy)) ? NMO_OK : NMO_ERR_NOMEM;
}

static const eng_engine_hooks_t textures_engine_hooks = {
    .order = ENG_STAGE_TEXTURE,
    .objects_loaded = textures_loaded,
};

const eng_manager_desc_t eng_textures_desc = {
    .name = "textures",
    .state_size = sizeof(eng_textures_t),
    .slot = ENG_MANAGER_SLOT_TEXTURES,
    .engine_hooks = &textures_engine_hooks,
    .init = textures_init,
    .destroy = free_textures,
};

void eng_textures_flushed(nmo_engine_t *engine)
{
    eng_textures_t *textures = eng_textures_state(engine);
    if (textures != NULL) ++textures->flush_generation;
}

uint32_t nmo_engine_texture_flush_generation(const nmo_engine_t *engine)
{
    const eng_textures_t *textures = eng_textures_state(engine);
    return textures != NULL ? textures->flush_generation : 0;
}

static const char *effective_slot_filename(const eng_texture_t *runtime,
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
    if (surf != NULL && surf->rgba != NULL) {
        return "";
    }
    if (src_slots->has_slot_filenames && src_slots->slot_filenames != NULL &&
        slot < src_slots->slot_count && src_slots->slot_filenames[slot] != NULL) {
        return src_slots->slot_filenames[slot];
    }
    return "";
}

static bool texture_has_slot_divergence(const eng_texture_t *runtime,
                                        const nmo_bitmap_slots_t *src_slots,
                                        bool *out_any_surface, bool *out_any_file,
                                        bool *out_slot_count_changed)
{
    bool any_surface = false;
    for (size_t i = 0u; i < runtime->surfaces.count; ++i) {
        const eng_surface_t *s = &NMO_ARRAY_DATA(eng_surface_t, &runtime->surfaces)[i];
        if (s->rgba != NULL && s->width > 0 && s->height > 0) {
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

static nmo_status_t export_bitmap_slots(const nmo_engine_t *engine,
                                        const eng_texture_t *runtime,
                                        const nmo_bitmap_slots_t *src_slots,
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
            if (rt_file == NULL && (surf == NULL || surf->rgba == NULL)) {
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
            if (surf != NULL && surf->rgba != NULL && surf->width > 0 && surf->height > 0) {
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

static const eng_texture_t *texture_lookup_export_runtime(const nmo_engine_t *engine,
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

static nmo_status_t texture_export_state(const nmo_engine_t *engine, nmo_object_id_t id,
                                         nmo_class_id_t class_id, void *exported_state,
                                         const eng_export_context_t *ctx)
{
    if (engine == NULL || exported_state == NULL || ctx == NULL || ctx->arena == NULL ||
        class_id != NMO_CID_TEXTURE) {
        return NMO_OK;
    }
    nmo_bitmap_slots_t src_slots;
    const eng_texture_t *runtime = texture_lookup_export_runtime(engine, id, &src_slots);
    if (runtime == NULL) {
        return NMO_OK;
    }

    bool any_surface = false, any_file = false, slot_count_changed = false;
    bool slot_div = texture_has_slot_divergence(
        runtime, &src_slots, &any_surface, &any_file, &slot_count_changed);
    if (!slot_div && !runtime->user_levels) {
        return NMO_OK;
    }

    nmo_texture_state_t *dst = (nmo_texture_state_t *)exported_state;
    if (slot_div) {
        nmo_bitmap_slots_t exported_slots;
        nmo_status_t st = export_bitmap_slots(
            engine, runtime, &src_slots, any_surface, ctx->arena, &exported_slots);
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
        nmo_texture_set_user_mipmaps(dst, mipmaps, level_count);
    }
    return NMO_OK;
}

static nmo_status_t sprite_export_state(const nmo_engine_t *engine, nmo_object_id_t id,
                                        nmo_class_id_t class_id, void *exported_state,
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
        engine, runtime, &src_slots, any_surface, ctx->arena, &exported_slots);
    if (st != NMO_OK) {
        return st;
    }
    dst->has_sprite_ref = false;
    dst->sprite_ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    dst->has_bitmap_data = true;
    dst->bitmap = exported_slots;
    return NMO_OK;
}

const eng_object_kind_t eng_texture_kind = {
    .name = "texture",
    .class_id = NMO_CID_TEXTURE,
    .copy = textures_copy_values,
    .export_state = texture_export_state,
};

const eng_object_kind_t eng_sprite_kind = {
    .name = "sprite",
    .class_id = NMO_CID_SPRITE,
    .export_state = sprite_export_state,
};

/** @file texture_files.c Texture residency, file listing and alpha export. */

#include "../../kernel/graph/block_util.h"
#include "../../kernel/graph/toolbox.h"
#include "engine/nmo_engine_bitmap.h"
#include "engine/nmo_engine_material.h"
#include "object/builtin/nmo_bitmap_slots.h"
#include "format/nmo_image_codec.h"
#include "object/nmo_class_ids.h"
#include <stdlib.h>

void nmo_engine_texture_residency(nmo_engine_t *engine, int32_t *total, int32_t *resident)
{
    if (eng_toolbox_state(engine) == NULL) {
        *total = *resident = 0;
        return;
    }
    nmo_object_id_t *ids = NULL;
    nmo_world_query_desc_t of_class = {.class_id = NMO_CID_TEXTURE};
    size_t count = nmo_world_collect(engine->world, &of_class, &ids);
    int32_t in_video = 0;
    for (size_t i = 0; i < count; i++) {
        if (eng_map_get(&eng_toolbox_state(engine)->video_textures, ids[i]) >= 0) {
            in_video++;
        }
    }
    free(ids);
    *total = (int32_t)count;
    *resident = in_video;
}

int32_t nmo_engine_preload_textures(nmo_engine_t *engine)
{
    if (eng_toolbox_state(engine) == NULL) return 0;
    nmo_object_id_t *ids = NULL;
    nmo_world_query_desc_t of_class = {.class_id = NMO_CID_TEXTURE};
    size_t count = nmo_world_collect(engine->world, &of_class, &ids);
    int32_t moved = 0;
    for (size_t i = 0; i < count; i++) {
        if (eng_map_get(&eng_toolbox_state(engine)->video_textures, ids[i]) < 0 &&
            eng_map_put(&eng_toolbox_state(engine)->video_textures, ids[i], 1)) {
            moved++;
        }
    }
    free(ids);
    return moved;
}

void nmo_engine_flush_textures(nmo_engine_t *engine)
{
    if (engine == NULL) return;
    toolbox_state_t *state = eng_toolbox_state(engine);
    if (state != NULL) eng_map_release(&state->video_textures);
    eng_textures_flushed(engine);
}

void nmo_engine_list_texture_files(nmo_engine_t *engine, nmo_object_id_t array)
{
    nmo_object_id_t *ids = NULL;
    nmo_world_query_desc_t of_class = {.class_id = NMO_CID_TEXTURE};
    size_t count = nmo_world_collect(engine->world, &of_class, &ids);
    for (size_t i = 0; i < count; i++) {
        eng_texture_t *texture = eng_texture(engine, ids[i]);
        nmo_bitmap_slots_t view;
        bool has_view = eng_bitmap_view(engine, ids[i], &view);
        int32_t slots = texture != NULL ? texture->slot_count : 0;
        for (int32_t s = 0; s < slots; s++) {
            const char *name = (size_t)s < texture->files.count && texture->files.data[s] != NULL
                                   ? texture->files.data[s]
                               : has_view && view.slot_filenames != NULL && (uint32_t)s < view.slot_count
                                   ? view.slot_filenames[s]
                                   : NULL;
            if (name == NULL || name[0] == '\0') continue;
            int32_t row = -1;
            nmo_engine_array_insert_row(engine, array, -1, &row);
            if (row >= 0 && !nmo_engine_array_set_cell_text(engine, array, row, 0, name))
                nmo_engine_array_remove_row(engine, array, row);
        }
    }
    free(ids);
}

bool nmo_engine_texture_extract_alpha(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_texture_t *texture = id != 0 ? eng_texture(engine, id) : NULL;
    if (texture == NULL) {
        return false;
    }
    eng_surface_t *surface = eng_texture_surface(engine, texture, -1);
    if (surface != NULL && surface->rgba != NULL) {
        for (size_t i = 0; i < (size_t)surface->width * (size_t)surface->height; i++) {
            uint8_t *p = &surface->rgba[4 * i];
            p[0] = p[1] = p[2] = p[3];
            p[3] = 0;
        }
        eng_texture_changed(engine, id);
    }
    return true;
}

bool nmo_engine_texture_write_first_slot(nmo_engine_t *engine, nmo_object_id_t id, const char *name)
{
    eng_texture_t *texture = eng_texture(engine, id);
    if (texture == NULL) return false;
    bool written = false;
    eng_surface_t *first = eng_texture_surface(engine, texture, 0);
    const char *dot = name != NULL ? strrchr(name, '.') : NULL;
    const nmo_image_codec_t *codec = dot != NULL ? nmo_image_codec_find_by_extension(dot + 1) : NULL;
    if (first != NULL && first->rgba != NULL && codec != NULL && codec->encode != NULL &&
        engine->host.write_file != NULL) {
        nmo_arena_t *arena = nmo_arena_create(NULL, 0);
        nmo_bitmap_properties_t props = {codec->format, 100, 0, true, dot + 1};
        uint8_t *data = NULL;
        size_t size = 0;
        if (arena != NULL && codec->encode(first->rgba, first->width, first->height, 4, &props, arena, &data,
                                           &size) == NMO_OK) {
            eng_enter_callback_scope(engine);
            engine->host.write_file(engine->host.write_file_user_data, name, data, size);
            eng_leave_callback_scope(engine);
            written = true;
        }
        if (arena != NULL) {
            nmo_arena_destroy(arena);
        }
    }
    return written;
}

bool nmo_engine_material_copy_values(nmo_engine_t *engine, nmo_object_id_t target, nmo_object_id_t source)
{
    eng_material_t *from = target != 0 && source != 0 ? eng_material(engine, source) : NULL;
    nmo_engine_material_t copied;
    if (from == NULL) {
        return false;
    }
    copied = from->desc;
    eng_material_t *to = eng_material(engine, target);
    if (to == NULL) {
        return false;
    }
    int32_t texgen = to->desc.texgen;
    nmo_object_id_t texgen_referential = to->desc.texgen_referential;
    to->desc = copied;
    to->desc.texgen = texgen;
    to->desc.texgen_referential = texgen_referential;
    return true;
}

void nmo_engine_block_set_mip_filters(nmo_engine_block_t *b, nmo_object_id_t id,
    int levels, int min_filter, int mag_filter)
{
    eng_material_t *material = eng_material(b->engine, id);
    if (material != NULL && material->desc.texture != 0) {
        eng_texture_use_mipmap(b->engine, material->desc.texture, get_in_int(b, levels, 1));
        material->desc.min_filter = get_in_int(b, min_filter, 7); /* VXTEXTUREFILTER_ANISOTROPIC */
        material->desc.mag_filter = get_in_int(b, mag_filter, 7);
    }
 }

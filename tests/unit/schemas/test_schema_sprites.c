#include "schema_test_helpers.h"

TEST(chunk_id_remap, sprite_shared_ref_round_trips_raw_id) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_NOT_NULL(runtime_to_file);

    nmo_sprite_state_t source;
    ASSERT_EQ(NMO_OK, nmo_sprite_vtable.create(&source, NULL, NULL));
    source.has_sprite_ref = true;
    source.sprite_ref = nmo_ref_from_raw(555);
    source.has_bitmap_data = false;

    nmo_chunk_file_context_t write_context = {
        .runtime_to_file = runtime_to_file,
    };
    nmo_chunk_file_context_t read_context = {
        .file_to_runtime = file_to_runtime,
    };
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_SPRITE;
    chunk->chunk_version = NMO_CHUNK_VERSION4;
    chunk->data_version = 7;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(chunk, &write_context);
    ASSERT_EQ(NMO_OK, nmo_sprite_serialize(
        &source, chunk, NULL, &serialize_context));
    nmo_chunk_close(chunk);
    nmo_chunk_set_file_context(chunk, &read_context);

    nmo_sprite_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_sprite_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_sprite_deserialize(
        &loaded, chunk, NULL, &deserialize_context));
    ASSERT_TRUE(loaded.has_sprite_ref);
    ASSERT_FALSE(loaded.has_bitmap_data);
    ASSERT_EQ(555u, loaded.sprite_ref.raw_id);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, loaded.sprite_ref.id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.sprite_ref.state);
    ASSERT_FALSE(loaded.has_transparency);
    ASSERT_FALSE(loaded.has_slot);
    ASSERT_FALSE(loaded.has_save_options);

    nmo_sprite_vtable.destroy(&source, NULL, NULL);
    nmo_sprite_vtable.destroy(&loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, sprite_raw_bitmap_payload_round_trips) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    /* One raw slot of one pixel: the planes B, G, R, A of a 32-bit image. */
    uint8_t planes[4] = {0x11u, 0x22u, 0x33u, 0x44u};
    nmo_texture_raw_slot_t raw_slot = {
        .bits_per_pixel = 32, .width = 1, .height = 1,
        .alpha_mask = 0xFF000000u, .red_mask = 0x00FF0000u,
        .green_mask = 0x0000FF00u, .blue_mask = 0x000000FFu,
        .blue_size = 1, .blue_data = &planes[0],
        .green_size = 1, .green_data = &planes[1],
        .red_size = 1, .red_data = &planes[2],
        .alpha_size = 1, .alpha_data = &planes[3],
    };
    nmo_sprite_state_t source;
    ASSERT_EQ(NMO_OK, nmo_sprite_vtable.create(&source, NULL, NULL));
    source.has_bitmap_data = true;
    source.bitmap.kind = CKTEXTURE_BITMAP_RAW;
    source.bitmap.slot_count = 1;
    source.bitmap.raw_slots = &raw_slot;

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_SPRITE;
    chunk->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_sprite_serialize(
        &source, chunk, NULL, &serialize_context));
    nmo_chunk_close(chunk);
    /* RCKSprite hands CKBitmapData 0x800000 for the raw slots. */
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(chunk, 0x800000u));
    int32_t serialized_slots = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(chunk, &serialized_slots));
    ASSERT_EQ(1, serialized_slots);

    nmo_sprite_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_sprite_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_sprite_deserialize(
        &loaded, chunk, NULL, &deserialize_context));
    ASSERT_TRUE(loaded.has_bitmap_data);
    ASSERT_EQ(CKTEXTURE_BITMAP_RAW, loaded.bitmap.kind);
    ASSERT_EQ(1u, loaded.bitmap.slot_count);
    ASSERT_EQ(32, loaded.bitmap.raw_slots[0].bits_per_pixel);
    ASSERT_EQ(0x11u, loaded.bitmap.raw_slots[0].blue_data[0]);
    ASSERT_EQ(0x44u, loaded.bitmap.raw_slots[0].alpha_data[0]);
    ASSERT_FALSE(loaded.has_transparency);
    ASSERT_FALSE(loaded.has_slot);
    ASSERT_FALSE(loaded.has_save_options);

    uint32_t ignored = 0u;
    source.has_sprite_ref = true;
    source.sprite_ref = nmo_ref_from_raw(123u);
    nmo_chunk_t *preserved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(preserved);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(preserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        preserved, 0xabcdef01u));
    nmo_chunk_close(preserved);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_sprite_serialize(
        &source, preserved, NULL, &serialize_context));
    source.has_sprite_ref = false;
    source.sprite_ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    source.bitmap.kind = CKTEXTURE_BITMAP_READER;   /* a reader slot without its array */
    ASSERT_NE(NMO_OK, nmo_sprite_serialize(
        &source, preserved, NULL, &serialize_context));
    source.bitmap.kind = CKTEXTURE_BITMAP_RAW;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(preserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(preserved, &ignored));
    ASSERT_EQ(0xabcdef01u, ignored);

    nmo_sprite_vtable.destroy(&source, NULL, NULL);
    nmo_sprite_vtable.destroy(&loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, sprite_failures_keep_state_and_target_chunk_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_SPRITE;
    truncated->data_version = 7;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_2DENTITYONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated, 0));
    for (size_t i = 0; i < 4; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(truncated, 0.0f));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_SPRITETRANSPARENT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated, 0xAABBCCDDu));
    nmo_chunk_close(truncated);

    nmo_sprite_state_t state;
    ASSERT_EQ(NMO_OK, nmo_sprite_vtable.create(&state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &state.entity.base.base, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &state.entity.base.base.scripts, 901));
    state.has_sprite_ref = true;
    state.sprite_ref = nmo_ref_from_raw(902);
    state.has_bitmap_data = false;
    state.has_transparency = true;
    state.transparent_color = 0x11223344u;
    state.is_transparent = true;
    state.has_slot = true;
    state.current_slot = 7;

    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_sprite_deserialize(
        &state, truncated, NULL, &deserialize_context));
    ASSERT_TRUE(state.has_sprite_ref);
    ASSERT_EQ(902u, state.sprite_ref.raw_id);
    ASSERT_FALSE(state.has_bitmap_data);
    ASSERT_TRUE(state.has_transparency);
    ASSERT_EQ(0x11223344u, state.transparent_color);
    ASSERT_TRUE(state.is_transparent);
    ASSERT_TRUE(state.has_slot);
    ASSERT_EQ(7u, state.current_slot);
    ASSERT_EQ(901u, nmo_beobject_script_array_get_id(
        &state.entity.base.base.scripts, 0));

    nmo_chunk_t *format_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(format_cross_section);
    format_cross_section->class_id = NMO_CID_SPRITE;
    format_cross_section->data_version = 7;
    format_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(format_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        format_cross_section, CK_STATESAVE_2DENTITYONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(format_cross_section, 0));
    for (size_t i = 0; i < 4; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(
            format_cross_section, 0.0f));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        format_cross_section, CK_STATESAVE_SPRITEFORMAT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(format_cross_section, 1u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(format_cross_section, 4u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        format_cross_section, 0x44332211u));
    nmo_chunk_close(format_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_sprite_deserialize(
        &state, format_cross_section, NULL, &deserialize_context));
    ASSERT_TRUE(state.has_sprite_ref);
    ASSERT_EQ(902u, state.sprite_ref.raw_id);
    ASSERT_TRUE(state.has_transparency);
    ASSERT_EQ(0x11223344u, state.transparent_color);
    ASSERT_TRUE(state.has_slot);
    ASSERT_EQ(7u, state.current_slot);

    nmo_chunk_t *shared_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(shared_cross_section);
    shared_cross_section->class_id = NMO_CID_SPRITE;
    shared_cross_section->data_version = 4;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(shared_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        shared_cross_section, CK_STATESAVE_SPRITESHARED));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        shared_cross_section, 904u));
    nmo_chunk_close(shared_cross_section);
    nmo_deserialize_context_t chunk_context =
        nmo_deserialize_context_create(arena, NULL, NULL, 0);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_sprite_deserialize(
        &state, shared_cross_section, NULL, &chunk_context));
    ASSERT_TRUE(state.has_sprite_ref);
    ASSERT_EQ(902u, state.sprite_ref.raw_id);

    static const struct {
        uint32_t identifier;
        size_t payload_dwords;
    } fixed_sections[] = {
        {CK_STATESAVE_SPRITESHARED, 1u},
        {CK_STATESAVE_SPRITETRANSPARENT, 2u},
        {CK_STATESAVE_SPRITECURRENTIMAGE, 1u},
    };
    for (size_t i = 0; i < sizeof(fixed_sections) / sizeof(fixed_sections[0]);
         ++i) {
        nmo_chunk_t *file_trailing = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(file_trailing);
        file_trailing->class_id = NMO_CID_SPRITE;
        file_trailing->data_version = 7;
        file_trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(file_trailing));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            file_trailing, CK_STATESAVE_2DENTITYONLY));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(file_trailing, 0u));
        for (size_t j = 0; j < 4u; ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_float(file_trailing, 0.0f));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            file_trailing, fixed_sections[i].identifier));
        for (size_t j = 0; j < fixed_sections[i].payload_dwords; ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(file_trailing, 0u));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
            file_trailing, 0x12345678u));
        nmo_chunk_close(file_trailing);

        {
            /* Load reads the fields of the section and ignores the rest. */
            nmo_sprite_state_t extra_5;
            ASSERT_EQ(NMO_OK, nmo_sprite_vtable.create(&extra_5, NULL, NULL));
            ASSERT_EQ(NMO_OK, nmo_sprite_deserialize(&extra_5, file_trailing, NULL, &deserialize_context));
            nmo_sprite_vtable.destroy(&extra_5, NULL, NULL);
        }
        ASSERT_TRUE(state.has_sprite_ref);
        ASSERT_EQ(902u, state.sprite_ref.raw_id);
        ASSERT_TRUE(state.has_transparency);
        ASSERT_EQ(0x11223344u, state.transparent_color);
        ASSERT_TRUE(state.has_slot);
        ASSERT_EQ(7u, state.current_slot);

        nmo_chunk_t *chunk_trailing = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk_trailing);
        chunk_trailing->class_id = NMO_CID_SPRITE;
        chunk_trailing->data_version = 4;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk_trailing));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            chunk_trailing, fixed_sections[i].identifier));
        for (size_t j = 0; j < fixed_sections[i].payload_dwords; ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk_trailing, 0u));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
            chunk_trailing, 0x12345678u));
        nmo_chunk_close(chunk_trailing);

        {
            /* Load reads the fields of the section and ignores the rest. */
            nmo_sprite_state_t extra_6;
            ASSERT_EQ(NMO_OK, nmo_sprite_vtable.create(&extra_6, NULL, NULL));
            ASSERT_EQ(NMO_OK, nmo_sprite_deserialize(&extra_6, chunk_trailing, NULL, &chunk_context));
            nmo_sprite_vtable.destroy(&extra_6, NULL, NULL);
        }
        ASSERT_TRUE(state.has_sprite_ref);
        ASSERT_EQ(902u, state.sprite_ref.raw_id);
        ASSERT_TRUE(state.has_transparency);
        ASSERT_EQ(0x11223344u, state.transparent_color);
        ASSERT_TRUE(state.has_slot);
        ASSERT_EQ(7u, state.current_slot);
    }

    nmo_chunk_t *format_trailing = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(format_trailing);
    format_trailing->class_id = NMO_CID_SPRITE;
    format_trailing->data_version = 7;
    format_trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(format_trailing));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        format_trailing, CK_STATESAVE_2DENTITYONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(format_trailing, 0u));
    for (size_t i = 0; i < 4u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(format_trailing, 0.0f));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        format_trailing, CK_STATESAVE_SPRITEFORMAT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(format_trailing, 1u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_buffer(format_trailing, NULL, 0u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(format_trailing, 0x12345678u));
    nmo_chunk_close(format_trailing);
    {
        /* Load reads the fields of the section and ignores the rest. */
        nmo_sprite_state_t extra_7;
        ASSERT_EQ(NMO_OK, nmo_sprite_vtable.create(&extra_7, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_sprite_deserialize(&extra_7, format_trailing, NULL, &deserialize_context));
        nmo_sprite_vtable.destroy(&extra_7, NULL, NULL);
    }
    ASSERT_TRUE(state.has_sprite_ref);
    ASSERT_EQ(902u, state.sprite_ref.raw_id);
    ASSERT_TRUE(state.has_transparency);
    ASSERT_EQ(0x11223344u, state.transparent_color);
    ASSERT_TRUE(state.has_slot);
    ASSERT_EQ(7u, state.current_slot);

    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(runtime_to_file);
    nmo_chunk_file_context_t file_context = {
        .runtime_to_file = runtime_to_file,
    };
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_sprite_state_t source;
    ASSERT_EQ(NMO_OK, nmo_sprite_vtable.create(&source, NULL, NULL));
    source.has_sprite_ref = true;
    source.sprite_ref = nmo_ref_from_id(123);

    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_SPRITE;
    target->data_version = 7;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &file_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_sprite_serialize(
        &source, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_array_dispose(&state.entity.base.base.scripts);
    nmo_array_dispose(&state.entity.base.base.attributes);
    nmo_array_dispose(&state.entity.base.base.legacy_attributes);
    nmo_sprite_vtable.destroy(&state, NULL, NULL);
    nmo_sprite_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, spritetext_failures_keep_state_and_target_chunk_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, 0);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_SPRITETEXT;
    truncated->data_version = 4;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_SPRITEFONT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(truncated, "Arial"));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 12));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 400));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 0));
    nmo_chunk_close(truncated);

    nmo_spritetext_state_t state;
    ASSERT_EQ(NMO_OK, nmo_spritetext_vtable.create(&state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &state.base.entity.base.base, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &state.base.entity.base.base.scripts, 901));
    state.text_content = "Old text";
    state.font.font_name = "Old font";
    state.font.size = 21;
    state.font.weight = 700;
    state.font.italic = 1;
    state.font.underline = 1;
    state.font_color = 0x11223344u;
    state.background_color = 0x55667788u;
    state.needs_redraw = true;

    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_spritetext_deserialize(
        &state, truncated, NULL, &deserialize_context));
    ASSERT_STR_EQ("Old text", state.text_content);
    ASSERT_STR_EQ("Old font", state.font.font_name);
    ASSERT_EQ(21, state.font.size);
    ASSERT_EQ(700, state.font.weight);
    ASSERT_EQ(1, state.font.italic);
    ASSERT_EQ(1, state.font.underline);
    ASSERT_EQ(0x11223344u, state.font_color);
    ASSERT_EQ(0x55667788u, state.background_color);
    ASSERT_TRUE(state.needs_redraw);
    ASSERT_EQ(901u, nmo_beobject_script_array_get_id(
        &state.base.entity.base.base.scripts, 0));

    nmo_chunk_t *text_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(text_cross_section);
    text_cross_section->class_id = NMO_CID_SPRITETEXT;
    text_cross_section->data_version = 4;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(text_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        text_cross_section, CK_STATESAVE_SPRITETEXT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(text_cross_section, 8u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        text_cross_section, 0x44434241u));
    nmo_chunk_close(text_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_spritetext_deserialize(
        &state, text_cross_section, NULL, &deserialize_context));
    ASSERT_STR_EQ("Old text", state.text_content);
    ASSERT_STR_EQ("Old font", state.font.font_name);

    nmo_chunk_t *font_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(font_cross_section);
    font_cross_section->class_id = NMO_CID_SPRITETEXT;
    font_cross_section->data_version = 4;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(font_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        font_cross_section, CK_STATESAVE_SPRITEFONT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(font_cross_section, "Arial"));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(font_cross_section, 12));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(font_cross_section, 400));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(font_cross_section, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(font_cross_section, 1u));
    nmo_chunk_close(font_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_spritetext_deserialize(
        &state, font_cross_section, NULL, &deserialize_context));
    ASSERT_STR_EQ("Old font", state.font.font_name);
    ASSERT_EQ(21, state.font.size);
    ASSERT_EQ(1, state.font.underline);

    nmo_chunk_t *colors_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(colors_cross_section);
    colors_cross_section->class_id = NMO_CID_SPRITETEXT;
    colors_cross_section->data_version = 4;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(colors_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        colors_cross_section, CK_STATESAVE_SPRITETEXTCOLOR));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        colors_cross_section, 0xAABBCCDDu));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        colors_cross_section, 0x01020304u));
    nmo_chunk_close(colors_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_spritetext_deserialize(
        &state, colors_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(0x11223344u, state.font_color);
    ASSERT_EQ(0x55667788u, state.background_color);

    nmo_chunk_t *text_trailing = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(text_trailing);
    text_trailing->class_id = NMO_CID_SPRITETEXT;
    text_trailing->data_version = 4;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(text_trailing));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        text_trailing, CK_STATESAVE_SPRITETEXT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(text_trailing, "New text"));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(text_trailing, 0x12345678u));
    nmo_chunk_close(text_trailing);
    {
        /* Load reads the fields of the section and ignores the rest. */
        nmo_spritetext_state_t extra_8;
        ASSERT_EQ(NMO_OK, nmo_spritetext_vtable.create(&extra_8, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_spritetext_deserialize(&extra_8, text_trailing, NULL, &deserialize_context));
        nmo_spritetext_vtable.destroy(&extra_8, NULL, NULL);
    }
    ASSERT_STR_EQ("Old text", state.text_content);
    ASSERT_STR_EQ("Old font", state.font.font_name);

    nmo_chunk_t *font_trailing = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(font_trailing);
    font_trailing->class_id = NMO_CID_SPRITETEXT;
    font_trailing->data_version = 4;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(font_trailing));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        font_trailing, CK_STATESAVE_SPRITEFONT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(font_trailing, "Arial"));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(font_trailing, 12));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(font_trailing, 400));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(font_trailing, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(font_trailing, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(font_trailing, 0x12345678u));
    nmo_chunk_close(font_trailing);
    {
        /* Load reads the fields of the section and ignores the rest. */
        nmo_spritetext_state_t extra_9;
        ASSERT_EQ(NMO_OK, nmo_spritetext_vtable.create(&extra_9, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_spritetext_deserialize(&extra_9, font_trailing, NULL, &deserialize_context));
        nmo_spritetext_vtable.destroy(&extra_9, NULL, NULL);
    }
    ASSERT_STR_EQ("Old font", state.font.font_name);
    ASSERT_EQ(21, state.font.size);
    ASSERT_EQ(1, state.font.underline);

    nmo_chunk_t *colors_trailing = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(colors_trailing);
    colors_trailing->class_id = NMO_CID_SPRITETEXT;
    colors_trailing->data_version = 4;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(colors_trailing));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        colors_trailing, CK_STATESAVE_SPRITETEXTCOLOR));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(colors_trailing, 0xAABBCCDDu));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(colors_trailing, 0x01020304u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(colors_trailing, 0x12345678u));
    nmo_chunk_close(colors_trailing);
    {
        /* Load reads the fields of the section and ignores the rest. */
        nmo_spritetext_state_t extra_10;
        ASSERT_EQ(NMO_OK, nmo_spritetext_vtable.create(&extra_10, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_spritetext_deserialize(&extra_10, colors_trailing, NULL, &deserialize_context));
        nmo_spritetext_vtable.destroy(&extra_10, NULL, NULL);
    }
    ASSERT_EQ(0x11223344u, state.font_color);
    ASSERT_EQ(0x55667788u, state.background_color);

    fail_after_allocator_state_t allocator_state = {
        .allocation_count = 0,
        .allowed_allocations = 2,
    };
    nmo_allocator_t failing_allocator = nmo_allocator_custom(
        fail_after_alloc, fail_after_free, &allocator_state);
    nmo_arena_t *failing_arena = nmo_arena_create(
        &failing_allocator, 4096);
    ASSERT_NOT_NULL(failing_arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        failing_arena, NULL, 0, 0);

    char large_text[16385];
    memset(large_text, 'A', sizeof(large_text) - 1);
    large_text[sizeof(large_text) - 1] = '\0';
    nmo_spritetext_state_t source;
    ASSERT_EQ(NMO_OK, nmo_spritetext_vtable.create(&source, NULL, NULL));
    source.text_content = large_text;
    source.font.font_name = "Arial";
    source.font.size = 12;
    source.font.weight = 400;
    source.font_color = 0xFFFFFFFFu;

    nmo_chunk_t *target = nmo_chunk_create(failing_arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_SPRITETEXT;
    target->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_spritetext_serialize(
        &source, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_array_dispose(&state.base.entity.base.base.scripts);
    nmo_array_dispose(&state.base.entity.base.base.attributes);
    nmo_array_dispose(&state.base.entity.base.base.legacy_attributes);
    nmo_spritetext_vtable.destroy(&state, NULL, NULL);
    nmo_spritetext_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(failing_arena);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, spritetext_font_integers_are_in_engine_order) {
    /* RCKSpriteText::Save writes size, weight, italic, underline. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_SPRITETEXT;
    chunk->data_version = 4;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, CK_STATESAVE_SPRITEFONT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(chunk, "Arial"));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 24));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 700));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    nmo_chunk_close(chunk);

    nmo_spritetext_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_spritetext_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_spritetext_deserialize(
        &loaded, chunk, NULL, &deserialize_context));
    ASSERT_EQ(1, loaded.font.underline);
    ASSERT_EQ(0, loaded.font.italic);
    ASSERT_EQ(700, loaded.font.weight);
    ASSERT_EQ(24, loaded.font.size);

    nmo_chunk_t *saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(saved);
    saved->class_id = NMO_CID_SPRITETEXT;
    saved->data_version = 4;
    saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_spritetext_serialize(
        &loaded, saved, NULL, &serialize_context));
    nmo_chunk_close(saved);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(saved, CK_STATESAVE_SPRITEFONT));
    char *name = NULL;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_string_checked(saved, &name, NULL));
    int32_t ints[4] = {0};
    for (int i = 0; i < 4; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_read_int(saved, &ints[i]));
    }
    ASSERT_EQ(24, ints[0]);
    ASSERT_EQ(700, ints[1]);
    ASSERT_EQ(0, ints[2]);
    ASSERT_EQ(1, ints[3]);

    nmo_spritetext_vtable.destroy(&loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, new_2d_objects_start_with_the_engine_constructor_state) {
    /* RCK2dEntity: RESERVED3 | RATIOOFFSET | CLIPTOCAMERAVIEW | STICKLEFT |
     * STICKTOP and the whole texture as source; RCKSprite clears the source
     * rectangle and RCKSpriteText the ratio offset. */
    const uint32_t entity_flags = CK_2DENTITY_RESERVED3 | CK_2DENTITY_RATIOOFFSET |
        CK_2DENTITY_CLIPTOCAMERAVIEW | CK_2DENTITY_STICKLEFT | CK_2DENTITY_STICKTOP;

    nmo_2dentity_state_t entity;
    ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(&entity, NULL, NULL));
    ASSERT_EQ(entity_flags, entity.flags);
    ASSERT_EQ(1.0f, entity.source_rect.right);
    ASSERT_EQ(1.0f, entity.source_rect.bottom);
    nmo_2dentity_vtable.destroy(&entity, NULL, NULL);

    nmo_sprite_state_t sprite;
    ASSERT_EQ(NMO_OK, nmo_sprite_vtable.create(&sprite, NULL, NULL));
    ASSERT_EQ(entity_flags, sprite.entity.flags);
    ASSERT_EQ(0.0f, sprite.entity.source_rect.right);
    nmo_sprite_vtable.destroy(&sprite, NULL, NULL);

    nmo_spritetext_state_t text;
    ASSERT_EQ(NMO_OK, nmo_spritetext_vtable.create(&text, NULL, NULL));
    ASSERT_EQ(entity_flags & ~(uint32_t)CK_2DENTITY_RATIOOFFSET, text.base.entity.flags);
    nmo_spritetext_vtable.destroy(&text, NULL, NULL);
}

TEST(chunk_id_remap, sprite3d_unresolved_material_round_trips_raw_id) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_NOT_NULL(runtime_to_file);
    nmo_chunk_file_context_t write_context = {
        .runtime_to_file = runtime_to_file,
    };
    nmo_chunk_file_context_t read_context = {
        .file_to_runtime = file_to_runtime,
    };
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_sprite3d_state_t source;
    ASSERT_EQ(NMO_OK, nmo_sprite3d_vtable.create(&source, NULL, NULL));
    source.material = nmo_ref_from_raw(622);

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_SPRITE3D;
    first->chunk_version = NMO_CHUNK_VERSION4;
    first->data_version = 7;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first, &write_context);
    ASSERT_EQ(NMO_OK, nmo_sprite3d_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    nmo_chunk_set_file_context(first, &read_context);

    nmo_sprite3d_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_sprite3d_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_sprite3d_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_EQ(622u, loaded.material.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.material.state);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_SPRITE3D;
    second->chunk_version = NMO_CHUNK_VERSION4;
    second->data_version = 7;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_sprite3d_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_sprite3d_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_sprite3d_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_sprite3d_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    ASSERT_EQ(622u, reloaded.material.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded.material.state);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_SPRITE3D;
    truncated->chunk_version = NMO_CHUNK_VERSION4;
    truncated->data_version = 7;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_SPRITE3DDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        truncated, VXSPRITE3D_BILLBOARD));
    for (int i = 0; i < 8; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(
            truncated, (float)(i + 1)));
    }
    nmo_chunk_close(truncated);
    nmo_chunk_set_file_context(truncated, &read_context);

    nmo_sprite3d_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_sprite3d_vtable.create(&failed, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &failed.base.base.base, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &failed.base.base.base.scripts, 899));
    failed.box_max.x = 9.0f;
    failed.material = nmo_ref_from_raw(623);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_sprite3d_deserialize(
        &failed, truncated, NULL, &deserialize_context));
    ASSERT_EQ(9.0f, failed.box_max.x);
    ASSERT_EQ(623u, failed.material.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, failed.material.state);
    ASSERT_EQ(899u, nmo_beobject_script_array_get_id(
        &failed.base.base.base.scripts, 0));

    nmo_chunk_t *cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section);
    cross_section->class_id = NMO_CID_SPRITE3D;
    cross_section->chunk_version = NMO_CHUNK_VERSION4;
    cross_section->data_version = 7;
    cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section, CK_STATESAVE_SPRITE3DDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        cross_section, VXSPRITE3D_BILLBOARD));
    for (int i = 0; i < 8; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(
            cross_section, (float)(i + 1)));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section, 0x11223344u));
    nmo_chunk_close(cross_section);
    nmo_chunk_set_file_context(cross_section, &read_context);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_sprite3d_deserialize(
        &failed, cross_section, NULL, &deserialize_context));
    ASSERT_EQ(9.0f, failed.box_max.x);
    ASSERT_EQ(623u, failed.material.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, failed.material.state);
    ASSERT_EQ(899u, nmo_beobject_script_array_get_id(
        &failed.base.base.base.scripts, 0));

    nmo_chunk_t *trailing = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing);
    trailing->class_id = NMO_CID_SPRITE3D;
    trailing->chunk_version = NMO_CHUNK_VERSION4;
    trailing->data_version = 7;
    trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing, CK_STATESAVE_SPRITE3DDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        trailing, VXSPRITE3D_BILLBOARD));
    for (int i = 0; i < 8; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(
            trailing, (float)(i + 1)));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(trailing, 622));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0x12345678u));
    nmo_chunk_close(trailing);
    nmo_chunk_set_file_context(trailing, &read_context);
    {
        /* Load reads the fields of the section and ignores the rest. */
        nmo_sprite3d_state_t extra_12;
        ASSERT_EQ(NMO_OK, nmo_sprite3d_vtable.create(&extra_12, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_sprite3d_deserialize(&extra_12, trailing, NULL, &deserialize_context));
        nmo_sprite3d_vtable.destroy(&extra_12, NULL, NULL);
    }
    ASSERT_EQ(9.0f, failed.box_max.x);
    ASSERT_EQ(623u, failed.material.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, failed.material.state);
    ASSERT_EQ(899u, nmo_beobject_script_array_get_id(
        &failed.base.base.base.scripts, 0));

    nmo_sprite3d_state_t invalid;
    ASSERT_EQ(NMO_OK, nmo_sprite3d_vtable.create(&invalid, NULL, NULL));
    invalid.material = nmo_ref_from_id(999);
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_SPRITE3D;
    target->chunk_version = NMO_CHUNK_VERSION4;
    target->data_version = 7;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_sprite3d_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_sprite3d_vtable.destroy(&source, NULL, NULL);
    nmo_sprite3d_vtable.destroy(&loaded, NULL, NULL);
    nmo_sprite3d_vtable.destroy(&reloaded, NULL, NULL);
    nmo_array_dispose(&failed.base.base.base.scripts);
    nmo_array_dispose(&failed.base.base.base.attributes);
    nmo_array_dispose(&failed.base.base.base.legacy_attributes);
    nmo_sprite3d_vtable.destroy(&failed, NULL, NULL);
    nmo_sprite3d_vtable.destroy(&invalid, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, sprite3d_copy_preserves_inherited_and_own_state) {
    nmo_arena_t *source_arena = nmo_arena_create(NULL, 8192);
    nmo_arena_t *copy_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(source_arena);
    ASSERT_NOT_NULL(copy_arena);

    nmo_sprite3d_state_t source;
    nmo_sprite3d_state_t copy;
    ASSERT_EQ(NMO_OK, nmo_sprite3d_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_sprite3d_vtable.create(&copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &source.base.base.base.scripts, 101));
    source.base.mesh_count = 1;
    source.base.mesh_ids = nmo_arena_alloc(
        source_arena, sizeof(*source.base.mesh_ids),
        _Alignof(nmo_ref_t));
    ASSERT_NOT_NULL(source.base.mesh_ids);
    source.base.mesh_ids[0] = nmo_ref_from_raw(201);
    nmo_sprite3d_state_set_size(&source, (nmo_vector2_t){4.0f, 6.0f});
    source.material = nmo_ref_from_raw(301);

    nmo_type_descriptor_t sprite_type = {
        .size = sizeof(nmo_sprite3d_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_sprite3d_vtable.copy(
        &source, &copy, &sprite_type, copy_arena));
    ASSERT_NE(source.base.base.base.scripts.data,
              copy.base.base.base.scripts.data);
    ASSERT_NE(source.base.mesh_ids, copy.base.mesh_ids);
    ASSERT_TRUE(nmo_sprite3d_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_sprite3d_vtable.hash(&source),
              nmo_sprite3d_vtable.hash(&copy));

    copy.material = nmo_ref_from_raw(302);
    ASSERT_EQ(301u, source.material.raw_id);
    ASSERT_FALSE(nmo_sprite3d_vtable.equals(&source, &copy));

    nmo_sprite3d_vtable.destroy(&copy, NULL, NULL);
    nmo_sprite3d_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(copy_arena);
    nmo_arena_destroy(source_arena);
}

TEST(chunk_id_remap, sprite_copy_preserves_bitmap_content) {
    nmo_arena_t *source_arena = nmo_arena_create(NULL, 8192);
    nmo_arena_t *copy_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(source_arena);
    ASSERT_NOT_NULL(copy_arena);

    nmo_sprite_state_t source;
    nmo_sprite_state_t copy;
    ASSERT_EQ(NMO_OK, nmo_sprite_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_sprite_vtable.create(&copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &source.entity.base.base.scripts, 101));
    source.has_bitmap_data = true;
    uint8_t encoded[2] = {0x11, 0x22};
    nmo_texture_reader_slot_t slot = {
        .format_type = 1, .extension = 0x00676E70u,
        .data_size = sizeof(encoded), .data = encoded,
    };
    source.bitmap.kind = CKTEXTURE_BITMAP_READER;
    source.bitmap.slot_count = 1;
    source.bitmap.reader_width = 2;
    source.bitmap.reader_height = 1;
    source.bitmap.reader_bpp = 32;
    source.bitmap.reader_slots = &slot;
    source.has_save_options = true;
    source.bitmap_properties_size = 2;
    source.bitmap_properties = nmo_arena_alloc(source_arena, 2, 1);
    ASSERT_NOT_NULL(source.bitmap_properties);
    source.bitmap_properties[0] = 0x55;
    source.bitmap_properties[1] = 0x66;

    nmo_type_descriptor_t sprite_type = {
        .size = sizeof(nmo_sprite_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_sprite_vtable.copy(
        &source, &copy, &sprite_type, copy_arena));
    ASSERT_NE(source.entity.base.base.scripts.data,
              copy.entity.base.base.scripts.data);
    ASSERT_NE(source.bitmap.reader_slots, copy.bitmap.reader_slots);
    ASSERT_NE(source.bitmap.reader_slots[0].data, copy.bitmap.reader_slots[0].data);
    ASSERT_NE(source.bitmap_properties, copy.bitmap_properties);
    ASSERT_TRUE(nmo_sprite_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_sprite_vtable.hash(&source),
              nmo_sprite_vtable.hash(&copy));

    copy.bitmap.reader_slots[0].data[0] = 0x77;
    ASSERT_EQ(0x11, source.bitmap.reader_slots[0].data[0]);
    ASSERT_FALSE(nmo_sprite_vtable.equals(&source, &copy));

    nmo_sprite_vtable.destroy(&copy, NULL, NULL);
    nmo_sprite_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(copy_arena);
    nmo_arena_destroy(source_arena);
}

TEST(chunk_id_remap, spritetext_copy_preserves_base_and_strings) {
    nmo_arena_t *source_arena = nmo_arena_create(NULL, 8192);
    nmo_arena_t *copy_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(source_arena);
    ASSERT_NOT_NULL(copy_arena);

    nmo_spritetext_state_t source;
    nmo_spritetext_state_t copy;
    ASSERT_EQ(NMO_OK, nmo_spritetext_vtable.create(
        &source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_spritetext_vtable.create(
        &copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &source.base.entity.base.base.scripts, 101));
    source.base.has_bitmap_data = true;
    uint8_t text_encoded[1] = {0x11};
    nmo_texture_reader_slot_t text_slot = {
        .format_type = 1, .data_size = 1, .data = text_encoded,
    };
    source.base.bitmap.kind = CKTEXTURE_BITMAP_READER;
    source.base.bitmap.reader_width = 1;
    source.base.bitmap.reader_height = 1;
    source.base.bitmap.slot_count = 1;
    source.base.bitmap.reader_slots = &text_slot;
    source.text_content = "Hello";
    source.font.font_name = "Arial";
    source.font.size = 16;
    source.font.weight = 700;
    source.font_color = 0xAABBCCDDu;
    source.background_color = 0x11223344u;
    source.needs_redraw = true;
    ASSERT_EQ(NMO_OK, nmo_spritetext_remap_dependencies(
        &source, NULL, NULL));
    ASSERT_TRUE(source.needs_redraw);

    nmo_type_descriptor_t text_type = {
        .size = sizeof(nmo_spritetext_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_spritetext_vtable.copy(
        &source, &copy, &text_type, copy_arena));
    ASSERT_NE(source.base.entity.base.base.scripts.data,
              copy.base.entity.base.base.scripts.data);
    ASSERT_NE(source.base.bitmap.reader_slots[0].data,
              copy.base.bitmap.reader_slots[0].data);
    ASSERT_NE(source.text_content, copy.text_content);
    ASSERT_NE(source.font.font_name, copy.font.font_name);
    ASSERT_TRUE(nmo_spritetext_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_spritetext_vtable.hash(&source),
              nmo_spritetext_vtable.hash(&copy));

    copy.font.size = 18;
    ASSERT_EQ(16, source.font.size);
    ASSERT_FALSE(nmo_spritetext_vtable.equals(&source, &copy));

    nmo_spritetext_vtable.destroy(&copy, NULL, NULL);
    nmo_spritetext_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(copy_arena);
    nmo_arena_destroy(source_arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, sprite_shared_ref_round_trips_raw_id);
    REGISTER_TEST(chunk_id_remap, sprite_raw_bitmap_payload_round_trips);
    REGISTER_TEST(chunk_id_remap, sprite_failures_keep_state_and_target_chunk_atomic);
    REGISTER_TEST(chunk_id_remap, spritetext_failures_keep_state_and_target_chunk_atomic);
    REGISTER_TEST(chunk_id_remap, spritetext_font_integers_are_in_engine_order);
    REGISTER_TEST(chunk_id_remap, new_2d_objects_start_with_the_engine_constructor_state);
    REGISTER_TEST(chunk_id_remap, sprite3d_unresolved_material_round_trips_raw_id);
    REGISTER_TEST(chunk_id_remap, sprite3d_copy_preserves_inherited_and_own_state);
    REGISTER_TEST(chunk_id_remap, sprite_copy_preserves_bitmap_content);
    REGISTER_TEST(chunk_id_remap, spritetext_copy_preserves_base_and_strings);
TEST_MAIN_END()

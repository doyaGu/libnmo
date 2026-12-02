#include "schema_test_helpers.h"

TEST(chunk_id_remap, texture_failures_keep_state_and_target_chunk_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_TEXTURE;
    truncated->data_version = 7;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_TEXREADER));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 64));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 32));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 24));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated, 0x504E47u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(truncated, NMO_GUID_NULL));
    nmo_chunk_close(truncated);

    uint8_t old_data[] = {1, 2, 3, 4};
    nmo_texture_reader_slot_t old_slot = {
        .format_type = 1,
        .extension = 0x4F4C44u,
        .reader_guid = NMO_GUID_NULL,
        .data_size = sizeof(old_data),
        .data = old_data,
    };
    nmo_texture_state_t state;
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(&state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &state.base, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &state.base.scripts, 901));
    state.has_movie_filename = 1;
    state.movie_filename = "old.avi";
    state.slot_count = 1;
    state.reader_width = 8;
    state.reader_height = 4;
    state.reader_bpp = 16;
    state.bitmap_kind = CKTEXTURE_BITMAP_READER;
    state.reader_slots = &old_slot;
    state.has_pick_threshold = 1;
    state.pick_threshold = 33;

    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_texture_deserialize(
        &state, truncated, NULL, &deserialize_context));
    ASSERT_TRUE(state.has_movie_filename);
    ASSERT_STR_EQ("old.avi", state.movie_filename);
    ASSERT_EQ(1u, state.slot_count);
    ASSERT_EQ(8, state.reader_width);
    ASSERT_EQ(4, state.reader_height);
    ASSERT_EQ(16, state.reader_bpp);
    ASSERT_EQ(CKTEXTURE_BITMAP_READER, state.bitmap_kind);
    ASSERT_EQ(&old_slot, state.reader_slots);
    ASSERT_TRUE(state.has_pick_threshold);
    ASSERT_EQ(33, state.pick_threshold);
    ASSERT_EQ(901u, nmo_beobject_script_array_get_id(
        &state.base.scripts, 0));

    nmo_chunk_t *cross_section_reader = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_reader);
    cross_section_reader->class_id = NMO_CID_TEXTURE;
    cross_section_reader->data_version = 7;
    cross_section_reader->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_reader));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_reader, CK_STATESAVE_TEXREADER));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_reader, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_reader, 0x7F123456u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_reader, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_reader, 0));
    nmo_chunk_close(cross_section_reader);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_texture_deserialize(
        &state, cross_section_reader, NULL, &deserialize_context));
    nmo_chunk_parser_state_t *parser =
        (nmo_chunk_parser_state_t *)cross_section_reader->parser_state;
    ASSERT_NOT_NULL(parser);
    ASSERT_EQ(parser->prev_identifier_pos + 3u, parser->current_pos);
    ASSERT_TRUE(state.has_movie_filename);
    ASSERT_STR_EQ("old.avi", state.movie_filename);
    ASSERT_EQ(&old_slot, state.reader_slots);
    ASSERT_EQ(901u, nmo_beobject_script_array_get_id(
        &state.base.scripts, 0));

    const uint32_t empty_section_ids[] = {
        CK_STATESAVE_TEXCOMPRESSED,
        CK_STATESAVE_TEXBITMAPS,
        CK_STATESAVE_TEXFILENAMES,
        CK_STATESAVE_TEXAVIFILENAME,
        CK_STATESAVE_USERMIPMAP,
    };
    for (size_t i = 0;
         i < sizeof(empty_section_ids) / sizeof(empty_section_ids[0]); ++i) {
        nmo_chunk_t *empty_section = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(empty_section);
        empty_section->class_id = NMO_CID_TEXTURE;
        empty_section->data_version = 7;
        empty_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(empty_section));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            empty_section, empty_section_ids[i]));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(empty_section, 0));
        nmo_chunk_close(empty_section);

        ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_texture_deserialize(
            &state, empty_section, NULL, &deserialize_context));
        ASSERT_TRUE(state.has_movie_filename);
        ASSERT_STR_EQ("old.avi", state.movie_filename);
        ASSERT_EQ(&old_slot, state.reader_slots);
        ASSERT_EQ(901u, nmo_beobject_script_array_get_id(
            &state.base.scripts, 0));
    }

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

    uint8_t large_data[16384];
    memset(large_data, 0x5A, sizeof(large_data));
    nmo_texture_reader_slot_t source_slot = {
        .format_type = 1,
        .extension = 0x504E47u,
        .reader_guid = NMO_GUID_NULL,
        .data_size = sizeof(large_data),
        .data = large_data,
    };
    nmo_texture_state_t source;
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(&source, NULL, NULL));
    source.slot_count = 1;
    source.reader_width = 64;
    source.reader_height = 32;
    source.reader_bpp = 24;
    source.bitmap_kind = CKTEXTURE_BITMAP_READER;
    source.reader_slots = &source_slot;

    nmo_chunk_t *target = nmo_chunk_create(failing_arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_TEXTURE;
    target->data_version = 7;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_texture_serialize(
        &source, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_array_dispose(&state.base.scripts);
    nmo_array_dispose(&state.base.attributes);
    nmo_array_dispose(&state.base.legacy_attributes);
    nmo_texture_vtable.destroy(&state, NULL, NULL);
    nmo_texture_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(failing_arena);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, texture_copy_preserves_nested_content) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);

    uint8_t reader_data[] = {1, 2, 3, 4};
    uint8_t reader_alpha[] = {5, 6};
    nmo_texture_reader_slot_t reader_slot = {
        .format_type = 1,
        .extension = 0x504E47u,
        .reader_guid = {11, 12},
        .data_size = sizeof(reader_data),
        .data = reader_data,
        .alpha_count = 2,
        .alpha_value = 7,
        .alpha_plane_size = sizeof(reader_alpha),
        .alpha_plane = reader_alpha,
    };
    uint8_t blue[] = {8};
    uint8_t green[] = {9};
    uint8_t red[] = {10};
    uint8_t alpha[] = {11};
    nmo_texture_raw_slot_t raw_slot = {
        .bits_per_pixel = 32,
        .width = 2,
        .height = 2,
        .alpha_mask = 0xFF000000u,
        .red_mask = 0x00FF0000u,
        .green_mask = 0x0000FF00u,
        .blue_mask = 0x000000FFu,
        .compression = 3,
        .blue_size = sizeof(blue),
        .blue_data = blue,
        .green_size = sizeof(green),
        .green_data = green,
        .red_size = sizeof(red),
        .red_data = red,
        .alpha_size = sizeof(alpha),
        .alpha_data = alpha,
    };
    uint8_t bitmap2_data[] = {12, 13, 14};
    nmo_texture_bitmap2_slot_t bitmap2_slot = {
        .unused_int = 40,
        .buffer_size = sizeof(bitmap2_data),
        .buffer = bitmap2_data,
    };
    uint8_t mip_blue[] = {15, 16};
    nmo_texture_raw_slot_t mipmap = {
        .bits_per_pixel = 8,
        .width = 1,
        .height = 1,
        .blue_size = sizeof(mip_blue),
        .blue_data = mip_blue,
    };
    char *slot_names[] = {"slot.png"};
    uint8_t save_format[] = {17, 18, 19, 20};

    nmo_texture_state_t source;
    nmo_texture_state_t copy;
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(&copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &source.base.scripts, 701));
    source.has_movie_filename = 1;
    source.movie_filename = "movie.avi";
    source.has_slot_filenames = 1;
    source.slot_count = 1;
    source.slot_filenames = slot_names;
    source.reader_width = 2;
    source.reader_height = 2;
    source.reader_bpp = 32;
    source.bitmap_kind = CKTEXTURE_BITMAP_READER;
    source.reader_slots = &reader_slot;
    source.raw_slots = &raw_slot;
    source.bitmap2_slots = &bitmap2_slot;
    source.has_pick_threshold = 1;
    source.pick_threshold = 31;
    source.has_oldtexonly = 1;
    source.mipmap_level = 2;
    source.save_options = 3;
    source.is_transparent = 1;
    source.is_cubemap = 1;
    source.has_desired_video_format = 1;
    source.desired_video_format = 4;
    source.has_transparent_color = 1;
    source.transparent_color = 0x11223344u;
    source.has_current_slot = 1;
    source.current_slot = 0;
    source.has_save_format = 1;
    source.save_format_data = save_format;
    source.save_format_size = sizeof(save_format);
    source.has_user_mipmaps = 1;
    source.user_mipmap_count = 1;
    source.user_mipmaps = &mipmap;

    nmo_type_descriptor_t type = {
        .size = sizeof(nmo_texture_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.copy(
        &source, &copy, &type, arena));
    ASSERT_NE(source.base.scripts.data, copy.base.scripts.data);
    ASSERT_NE(source.movie_filename, copy.movie_filename);
    ASSERT_NE(source.slot_filenames, copy.slot_filenames);
    ASSERT_NE(source.slot_filenames[0], copy.slot_filenames[0]);
    ASSERT_NE(source.reader_slots, copy.reader_slots);
    ASSERT_NE(source.reader_slots[0].data, copy.reader_slots[0].data);
    ASSERT_NE(source.reader_slots[0].alpha_plane,
              copy.reader_slots[0].alpha_plane);
    ASSERT_NE(source.raw_slots, copy.raw_slots);
    ASSERT_NE(source.raw_slots[0].red_data, copy.raw_slots[0].red_data);
    ASSERT_NE(source.bitmap2_slots, copy.bitmap2_slots);
    ASSERT_NE(source.bitmap2_slots[0].buffer,
              copy.bitmap2_slots[0].buffer);
    ASSERT_NE(source.save_format_data, copy.save_format_data);
    ASSERT_NE(source.user_mipmaps, copy.user_mipmaps);
    ASSERT_NE(source.user_mipmaps[0].blue_data,
              copy.user_mipmaps[0].blue_data);
    ASSERT_TRUE(nmo_texture_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_texture_vtable.hash(&source),
              nmo_texture_vtable.hash(&copy));
    copy.raw_slots[0].red_data[0] ^= 0xFFu;
    ASSERT_FALSE(nmo_texture_vtable.equals(&source, &copy));
    copy.raw_slots[0].red_data[0] ^= 0xFFu;

    nmo_texture_state_t unnamed;
    nmo_texture_state_t unnamed_copy;
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(&unnamed, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(
        &unnamed_copy, NULL, NULL));
    unnamed.slot_count = 1;
    unnamed.bitmap_kind = CKTEXTURE_BITMAP_READER;
    unnamed.reader_width = 1;
    unnamed.reader_height = 1;
    unnamed.reader_slots = &reader_slot;
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.copy(
        &unnamed, &unnamed_copy, &type, arena));
    ASSERT_NULL(unnamed_copy.slot_filenames);
    ASSERT_TRUE(nmo_texture_vtable.equals(&unnamed, &unnamed_copy));

    fail_after_allocator_state_t allocator_state = {
        .allowed_allocations = 1,
    };
    nmo_allocator_t failing_allocator = {
        .alloc = fail_after_alloc,
        .free = fail_after_free,
        .user_data = &allocator_state,
    };
    nmo_texture_state_t failing_source;
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(
        &failing_source, NULL, NULL));
    nmo_array_dispose(&failing_source.base.scripts);
    ASSERT_EQ(NMO_OK, nmo_array_init(
        &failing_source.base.scripts, sizeof(nmo_ref_t), 1,
        &failing_allocator));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &failing_source.base.scripts, 801));
    ASSERT_EQ(NMO_OK, nmo_beobject_attribute_array_append(
        &failing_source.base.attributes, 802, 9, NULL));
    allocator_state.allowed_allocations = allocator_state.allocation_count;
    nmo_texture_reader_slot_t *published_reader_slots = copy.reader_slots;
    void *published_save_format = copy.save_format_data;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_texture_vtable.copy(
        &failing_source, &copy, &type, arena));
    ASSERT_EQ(published_reader_slots, copy.reader_slots);
    ASSERT_EQ(published_save_format, copy.save_format_data);
    ASSERT_EQ(1u, failing_source.base.attributes.count);
    ASSERT_NOT_NULL(failing_source.base.attributes.data);

    nmo_texture_vtable.destroy(&failing_source, NULL, NULL);
    nmo_texture_vtable.destroy(&unnamed, NULL, NULL);
    nmo_texture_vtable.destroy(&unnamed_copy, NULL, NULL);
    nmo_texture_vtable.destroy(&source, NULL, NULL);
    nmo_texture_vtable.destroy(&copy, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, legacy_2dentity_ignores_the_material_section) {
    /* RCK2dEntity::Load reads the material in its data_version >= 5 branch only. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_2DENTITY;
    chunk->data_version = 4;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, CK_STATESAVE_2DENTITYMATERIAL));
    const nmo_ref_t material = nmo_ref_from_raw(801);
    ASSERT_EQ(NMO_OK, nmo_ref_write(chunk, &material));
    nmo_chunk_close(chunk);

    nmo_2dentity_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_2dentity_deserialize(
        &loaded, chunk, NULL, &deserialize_context));
    ASSERT_FALSE(loaded.has_material);
    nmo_2dentity_vtable.destroy(&loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, texture_packed_state_follows_the_engine_leniency) {
    /* RCKTexture::Load reads the packed block positionally: flag bits it does
     * not know are ignored, the 12-byte layout reads the video format without
     * looking at flag 0x200, and a block without the flags dword is skipped. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    nmo_chunk_t *chunk = make_texture_chunk(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, CK_STATESAVE_OLDTEXONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0x01000003u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0x11223344u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, _32_ARGB8888));
    nmo_chunk_close(chunk);

    nmo_texture_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_texture_deserialize(
        &loaded, chunk, NULL, &deserialize_context));
    ASSERT_TRUE(loaded.has_oldtexonly);
    ASSERT_EQ(3, loaded.mipmap_level);
    ASSERT_EQ(0x01000000u, loaded.packed_unknown_bits);
    ASSERT_TRUE(loaded.has_transparent_color);
    ASSERT_EQ(0x11223344u, loaded.transparent_color);
    ASSERT_TRUE(loaded.has_current_slot);
    ASSERT_EQ(2, loaded.current_slot);
    ASSERT_TRUE(loaded.has_desired_video_format);
    ASSERT_EQ(_32_ARGB8888, loaded.desired_video_format);

    /* The writer states the video format in flag 0x200 and keeps the rest. */
    nmo_chunk_t *saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(saved);
    saved->class_id = NMO_CID_TEXTURE;
    saved->data_version = 7;
    saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_texture_serialize(
        &loaded, saved, NULL, &serialize_context));
    nmo_chunk_close(saved);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(saved, CK_STATESAVE_OLDTEXONLY));
    uint32_t saved_flags = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(saved, &saved_flags));
    ASSERT_EQ(0x01000203u, saved_flags);

    /* A block with no dword at all carries nothing. */
    nmo_chunk_t *empty = make_texture_chunk(arena);
    ASSERT_NOT_NULL(empty);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(empty, CK_STATESAVE_OLDTEXONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(empty, CK_STATESAVE_PICKTHRESHOLD));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(empty, 5));
    nmo_chunk_close(empty);
    nmo_texture_state_t empty_loaded;
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(&empty_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_texture_deserialize(
        &empty_loaded, empty, NULL, &deserialize_context));
    ASSERT_FALSE(empty_loaded.has_oldtexonly);
    ASSERT_TRUE(empty_loaded.has_pick_threshold);
    ASSERT_EQ(5, empty_loaded.pick_threshold);

    /* A block longer than any layout the engine knows is read as its flags. */
    nmo_chunk_t *long_block = make_texture_chunk(arena);
    ASSERT_NOT_NULL(long_block);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(long_block, CK_STATESAVE_TEXONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(long_block, 0x00000102u));
    for (uint32_t i = 0; i < 5u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(long_block, 0xABCD0000u + i));
    }
    nmo_chunk_close(long_block);
    nmo_texture_state_t long_loaded;
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(&long_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_texture_deserialize(
        &long_loaded, long_block, NULL, &deserialize_context));
    ASSERT_TRUE(long_loaded.uses_texonly_identifier);
    ASSERT_EQ(2, long_loaded.mipmap_level);
    ASSERT_TRUE(long_loaded.is_transparent);
    ASSERT_FALSE(long_loaded.has_transparent_color);
    ASSERT_FALSE(long_loaded.has_desired_video_format);

    nmo_texture_vtable.destroy(&loaded, NULL, NULL);
    nmo_texture_vtable.destroy(&empty_loaded, NULL, NULL);
    nmo_texture_vtable.destroy(&long_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, texture_filename_count_resizes_the_slots) {
    /* RCKTexture::Load calls SetSlotCount(count) for the file name list, so it
     * adds empty slots or drops the surplus ones. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    const uint32_t slot_counts[] = {1u, 3u};
    for (size_t i = 0; i < 2; ++i) {
        nmo_chunk_t *chunk = make_texture_chunk(arena);
        ASSERT_NOT_NULL(chunk);
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, CK_STATESAVE_TEXREADER));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, (int32_t)slot_counts[i]));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 8));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 8));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 24));
        for (uint32_t slot = 0; slot < slot_counts[i]; ++slot) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, CK_STATESAVE_TEXFILENAMES));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 2));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_string(chunk, "a.png"));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_string(chunk, "b.png"));
        nmo_chunk_close(chunk);

        nmo_texture_state_t loaded;
        ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(&loaded, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_texture_deserialize(
            &loaded, chunk, NULL, &deserialize_context));
        ASSERT_EQ(2u, loaded.slot_count);
        ASSERT_NOT_NULL(loaded.reader_slots);
        ASSERT_EQ(0u, loaded.reader_slots[1].format_type);
        ASSERT_STR_EQ("a.png", loaded.slot_filenames[0]);
        ASSERT_STR_EQ("b.png", loaded.slot_filenames[1]);
        nmo_texture_vtable.destroy(&loaded, NULL, NULL);
    }
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, modern_2dentity_without_its_block_keeps_the_constructor_state) {
    /* RCK2dEntity::Load does nothing for a missing 0x10F000; the object stays
     * as the constructor made it. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_2DENTITY;
    chunk->data_version = 5;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    nmo_chunk_close(chunk);

    nmo_2dentity_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_2dentity_deserialize(
        &loaded, chunk, NULL, &deserialize_context));
    ASSERT_EQ((uint32_t)(CK_2DENTITY_RESERVED3 | CK_2DENTITY_RATIOOFFSET |
                         CK_2DENTITY_CLIPTOCAMERAVIEW | CK_2DENTITY_STICKLEFT |
                         CK_2DENTITY_STICKTOP),
              loaded.flags);
    ASSERT_EQ(1.0f, loaded.source_rect.right);
    ASSERT_EQ(1.0f, loaded.source_rect.bottom);
    ASSERT_FALSE(loaded.has_parent);
    nmo_2dentity_vtable.destroy(&loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, bitmap2_slot_image_follows_the_format_tag) {
    /* ReadBitmap2 strips a five-byte format tag and selects the reader by it;
     * a buffer without a known tag is a whole TGA. */
    uint8_t jpg[] = {'c', 'k', 'J', 'P', 'G', 0xFF, 0xD8, 0x01};
    uint8_t bare[] = {0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00};
    uint8_t dib[] = {'C', 'K', 'D', 'I', 'B'};
    nmo_texture_bitmap2_slot_t slot = {
        .buffer = jpg, .buffer_size = sizeof(jpg),
    };
    const uint8_t *data = NULL;
    size_t size = 0;
    const char *ext = NULL;

    nmo_texture_bitmap2_image(&slot, &data, &size, &ext);
    ASSERT_EQ(jpg + 5, data);
    ASSERT_EQ(3u, size);
    ASSERT_STR_EQ("jpg", ext);

    slot.buffer = bare;
    slot.buffer_size = sizeof(bare);
    nmo_texture_bitmap2_image(&slot, &data, &size, &ext);
    ASSERT_EQ(bare, data);
    ASSERT_EQ(sizeof(bare), size);
    ASSERT_STR_EQ("tga", ext);

    slot.buffer = dib;
    slot.buffer_size = sizeof(dib);
    nmo_texture_bitmap2_image(&slot, &data, &size, &ext);
    ASSERT_EQ(0u, size);
    ASSERT_STR_EQ("bmp", ext);
}

TEST(chunk_id_remap, new_texture_writes_the_engine_default_packed_state) {
    /* A new RCKTexture saves with CKTEXTURE_USEGLOBAL and always writes the
     * packed state block; RAWDATA must therefore be written, not left out. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    const uint32_t options[] = {NMO_CKTEXTURE_USEGLOBAL, NMO_CKTEXTURE_RAWDATA};
    for (size_t i = 0; i < 2; ++i) {
        nmo_texture_state_t fresh;
        ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(&fresh, NULL, NULL));
        ASSERT_EQ(NMO_CKTEXTURE_USEGLOBAL, fresh.save_options);
        fresh.save_options = options[i];

        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        chunk->class_id = NMO_CID_TEXTURE;
        chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_texture_serialize(
            &fresh, chunk, NULL, &serialize_context));
        nmo_chunk_close(chunk);
        ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(chunk, CK_STATESAVE_OLDTEXONLY));
        uint32_t flags = 0;
        ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(chunk, &flags));
        ASSERT_EQ(options[i] << 16, flags);
        nmo_texture_vtable.destroy(&fresh, NULL, NULL);
    }
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, texture_pick_threshold_needs_data_version_5) {
    /* RCKTexture::Load reads the pick threshold in its data_version >= 5
     * branch only. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    for (uint32_t data_version = 4u; data_version <= 5u; ++data_version) {
        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        chunk->class_id = NMO_CID_TEXTURE;
        chunk->data_version = data_version;
        chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, CK_STATESAVE_PICKTHRESHOLD));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 37));
        nmo_chunk_close(chunk);

        nmo_texture_state_t loaded;
        ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(&loaded, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_texture_deserialize(
            &loaded, chunk, NULL, &deserialize_context));
        if (data_version >= 5u) {
            ASSERT_TRUE(loaded.has_pick_threshold);
            ASSERT_EQ(37, loaded.pick_threshold);
        } else {
            ASSERT_FALSE(loaded.has_pick_threshold);
        }
        nmo_texture_vtable.destroy(&loaded, NULL, NULL);
    }

    /* A legacy file has no place for it. */
    nmo_texture_state_t state;
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(&state, NULL, NULL));
    state.has_pick_threshold = 1;
    state.pick_threshold = 12;
    state.has_transparent_color = 1;   /* makes the layout legacy */
    nmo_chunk_t *legacy = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy);
    legacy->class_id = NMO_CID_TEXTURE;
    legacy->data_version = 4;
    legacy->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_texture_serialize(
        &state, legacy, NULL, &serialize_context));
    nmo_texture_vtable.destroy(&state, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, texture_preserves_legacy_file_layout) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    /* data_version < 5 layout from RCKTexture::Load: 0x40000 is the mipmap
     * flag plus a size-prefixed image descriptor, 0x80000 the save options
     * plus the properties buffer. */
    const uint32_t legacy_desc[] = {
        64u, 32u, 256u, 32u,
        0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0xFF000000u,
        0u,
    };
    const uint8_t save_format[] = {0x11u, 0x22u, 0x33u};
    nmo_chunk_t *legacy = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy);
    legacy->class_id = NMO_CID_TEXTURE;
    legacy->data_version = 4;
    legacy->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy, CK_STATESAVE_TEXTRANSPARENT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy, 0x10203040u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy, 1u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy, CK_STATESAVE_TEXCURRENTIMAGE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(legacy, -3));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy, CK_STATESAVE_TEXVIDEOFORMAT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(legacy, -7));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_buffer(
        legacy, legacy_desc, sizeof(legacy_desc)));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy, CK_STATESAVE_TEXSAVEFORMAT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy, 0x12345678u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_buffer(
        legacy, save_format, sizeof(save_format)));
    nmo_chunk_close(legacy);

    nmo_texture_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_texture_deserialize(
        &loaded, legacy, NULL, &deserialize_context));
    ASSERT_TRUE(loaded.has_transparent_color);
    ASSERT_EQ(0x10203040u, loaded.transparent_color);
    ASSERT_TRUE(loaded.is_transparent);
    ASSERT_TRUE(loaded.has_current_slot);
    ASSERT_EQ(-3, loaded.current_slot);
    ASSERT_TRUE(loaded.has_legacy_video_format);
    ASSERT_EQ(-7, loaded.legacy_use_mipmap);
    ASSERT_EQ(UINT8_MAX, loaded.mipmap_level);
    ASSERT_EQ(sizeof(legacy_desc) + sizeof(uint32_t),
              loaded.legacy_video_format_size);
    ASSERT_TRUE(loaded.has_desired_video_format);
    ASSERT_EQ(_32_ARGB8888, loaded.desired_video_format);
    ASSERT_TRUE(loaded.has_legacy_save_format);
    ASSERT_FALSE(loaded.has_save_format);
    ASSERT_EQ(0x12345678u, loaded.save_options);
    ASSERT_EQ(sizeof(save_format), loaded.save_format_size);
    ASSERT_MEM_EQ(save_format, loaded.save_format_data,
                  sizeof(save_format));

    nmo_texture_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(&copied, NULL, NULL));
    nmo_type_descriptor_t type = {.size = sizeof(nmo_texture_state_t)};
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.copy(
        &loaded, &copied, &type, arena));
    ASSERT_NE(loaded.legacy_video_format_data,
              copied.legacy_video_format_data);
    ASSERT_TRUE(nmo_texture_vtable.equals(&loaded, &copied));
    ASSERT_EQ(nmo_texture_vtable.hash(&loaded),
              nmo_texture_vtable.hash(&copied));

    nmo_chunk_t *saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(saved);
    saved->class_id = NMO_CID_TEXTURE;
    saved->data_version = 0;
    saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_texture_serialize(
        &loaded, saved, NULL, &serialize_context));
    nmo_chunk_close(saved);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        saved, CK_STATESAVE_OLDTEXONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        saved, CK_STATESAVE_TEXVIDEOFORMAT));
    int32_t use_mipmap = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(saved, &use_mipmap));
    ASSERT_EQ(-7, use_mipmap);
    void *saved_desc = NULL;
    size_t saved_desc_size = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_buffer(
        saved, &saved_desc, &saved_desc_size));
    ASSERT_EQ(sizeof(legacy_desc), saved_desc_size);
    ASSERT_MEM_EQ(legacy_desc, saved_desc, sizeof(legacy_desc));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        saved, CK_STATESAVE_TEXSAVEFORMAT));
    uint32_t saved_options = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(saved, &saved_options));
    ASSERT_EQ(0x12345678u, saved_options);
    void *saved_format = NULL;
    size_t saved_format_size = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_buffer(
        saved, &saved_format, &saved_format_size));
    ASSERT_EQ(sizeof(save_format), saved_format_size);
    ASSERT_MEM_EQ(save_format, saved_format, sizeof(save_format));

    nmo_texture_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_texture_deserialize(
        &reloaded, saved, NULL, &deserialize_context));
    ASSERT_TRUE(nmo_texture_vtable.equals(&loaded, &reloaded));

    loaded.has_user_mipmaps = 1;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_texture_serialize(
        &loaded, saved, NULL, &serialize_context));
    loaded.has_user_mipmaps = 0;

    nmo_chunk_t *malformed = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(malformed);
    malformed->class_id = NMO_CID_TEXTURE;
    malformed->data_version = 0;
    malformed->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(malformed));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        malformed, CK_STATESAVE_TEXVIDEOFORMAT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(malformed, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(malformed, 64u));
    nmo_chunk_close(malformed);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_texture_deserialize(
        &loaded, malformed, NULL, &deserialize_context));
    ASSERT_TRUE(loaded.has_legacy_video_format);
    ASSERT_EQ(-7, loaded.legacy_use_mipmap);
    ASSERT_EQ(0x12345678u, loaded.save_options);

    nmo_texture_state_t modern_default;
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(
        &modern_default, NULL, NULL));
    modern_default.has_oldtexonly = 1;
    modern_default.save_options = NMO_CKTEXTURE_IMAGEFORMAT;
    nmo_chunk_t *modern = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(modern);
    modern->class_id = NMO_CID_TEXTURE;
    modern->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_texture_serialize(
        &modern_default, modern, NULL, &serialize_context));
    nmo_chunk_close(modern);
    ASSERT_EQ(NMO_CHUNK_DATA_VERSION_CURRENT, modern->data_version);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        modern, CK_STATESAVE_OLDTEXONLY));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        modern, CK_STATESAVE_TEXSAVEFORMAT));
    nmo_texture_state_t modern_loaded;
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(
        &modern_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_texture_deserialize(
        &modern_loaded, modern, NULL, &deserialize_context));
    ASSERT_TRUE(modern_loaded.has_oldtexonly);
    ASSERT_EQ(NMO_CKTEXTURE_IMAGEFORMAT, modern_loaded.save_options);

    nmo_texture_vtable.destroy(&loaded, NULL, NULL);
    nmo_texture_vtable.destroy(&copied, NULL, NULL);
    nmo_texture_vtable.destroy(&reloaded, NULL, NULL);
    nmo_texture_vtable.destroy(&modern_default, NULL, NULL);
    nmo_texture_vtable.destroy(&modern_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, texture_empty_sections_round_trip_presence) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_texture_state_t source;
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(&source, NULL, NULL));
    source.bitmap_kind = CKTEXTURE_BITMAP_READER;
    source.reader_width = 64;
    source.reader_height = 32;
    source.reader_bpp = 24;
    source.has_movie_filename = 1;
    source.has_slot_filenames = 1;
    source.has_pick_threshold = 1;
    source.pick_threshold = 0;
    source.has_oldtexonly = 1;
    source.has_save_format = 1;
    source.has_user_mipmaps = 1;

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_TEXTURE;
    chunk->data_version = 7;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_texture_serialize(
        &source, chunk, NULL, &serialize_context));
    nmo_chunk_close(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        chunk, CK_STATESAVE_TEXREADER));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        chunk, CK_STATESAVE_TEXFILENAMES));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        chunk, CK_STATESAVE_TEXAVIFILENAME));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        chunk, CK_STATESAVE_PICKTHRESHOLD));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        chunk, CK_STATESAVE_TEXSAVEFORMAT));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        chunk, CK_STATESAVE_USERMIPMAP));

    nmo_texture_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_texture_deserialize(
        &loaded, chunk, NULL, &deserialize_context));
    ASSERT_EQ(CKTEXTURE_BITMAP_READER, loaded.bitmap_kind);
    ASSERT_EQ(0u, loaded.slot_count);
    ASSERT_EQ(64, loaded.reader_width);
    ASSERT_EQ(32, loaded.reader_height);
    ASSERT_EQ(24, loaded.reader_bpp);
    ASSERT_TRUE(loaded.has_movie_filename);
    ASSERT_NULL(loaded.movie_filename);
    ASSERT_TRUE(loaded.has_slot_filenames);
    ASSERT_TRUE(loaded.has_pick_threshold);
    ASSERT_EQ(0, loaded.pick_threshold);
    ASSERT_TRUE(loaded.has_save_format);
    ASSERT_EQ(0u, loaded.save_format_size);
    ASSERT_TRUE(loaded.has_user_mipmaps);
    ASSERT_EQ(0u, loaded.user_mipmap_count);
    ASSERT_TRUE(loaded.has_oldtexonly);
    ASSERT_FALSE(loaded.has_transparent_color);
    ASSERT_FALSE(loaded.has_current_slot);
    ASSERT_FALSE(loaded.has_desired_video_format);

    source.has_oldtexonly = 0;
    source.save_options = 0;
    nmo_chunk_t *without_oldtex = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(without_oldtex);
    without_oldtex->class_id = NMO_CID_TEXTURE;
    without_oldtex->data_version = 7;
    without_oldtex->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_texture_serialize(
        &source, without_oldtex, NULL, &serialize_context));
    nmo_chunk_close(without_oldtex);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        without_oldtex, CK_STATESAVE_OLDTEXONLY));

    source.has_oldtexonly = 1;
    source.has_current_slot = 1;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_texture_serialize(
        &source, without_oldtex, NULL, &serialize_context));
    source.has_transparent_color = 1;
    source.transparent_color = 0x11223344u;
    source.has_desired_video_format = 1;
    source.desired_video_format = 1u;
    nmo_chunk_t *packed = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(packed);
    packed->class_id = NMO_CID_TEXTURE;
    packed->data_version = 7;
    packed->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_texture_serialize(
        &source, packed, NULL, &serialize_context));
    nmo_chunk_close(packed);
    nmo_texture_state_t packed_loaded;
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(
        &packed_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_texture_deserialize(
        &packed_loaded, packed, NULL, &deserialize_context));
    ASSERT_TRUE(packed_loaded.has_transparent_color);
    ASSERT_EQ(0x11223344u, packed_loaded.transparent_color);
    ASSERT_TRUE(packed_loaded.has_current_slot);
    ASSERT_EQ(0, packed_loaded.current_slot);
    ASSERT_TRUE(packed_loaded.has_desired_video_format);
    ASSERT_EQ(1u, packed_loaded.desired_video_format);

    nmo_texture_vtable.destroy(&source, NULL, NULL);
    nmo_texture_vtable.destroy(&loaded, NULL, NULL);
    nmo_texture_vtable.destroy(&packed_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, texture_failures_keep_state_and_target_chunk_atomic);
    REGISTER_TEST(chunk_id_remap, texture_copy_preserves_nested_content);
    REGISTER_TEST(chunk_id_remap, legacy_2dentity_ignores_the_material_section);
    REGISTER_TEST(chunk_id_remap, texture_packed_state_follows_the_engine_leniency);
    REGISTER_TEST(chunk_id_remap, texture_filename_count_resizes_the_slots);
    REGISTER_TEST(chunk_id_remap, modern_2dentity_without_its_block_keeps_the_constructor_state);
    REGISTER_TEST(chunk_id_remap, bitmap2_slot_image_follows_the_format_tag);
    REGISTER_TEST(chunk_id_remap, new_texture_writes_the_engine_default_packed_state);
    REGISTER_TEST(chunk_id_remap, texture_pick_threshold_needs_data_version_5);
    REGISTER_TEST(chunk_id_remap, texture_preserves_legacy_file_layout);
    REGISTER_TEST(chunk_id_remap, texture_empty_sections_round_trip_presence);
TEST_MAIN_END()

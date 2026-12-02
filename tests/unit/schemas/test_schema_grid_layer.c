#include "schema_test_helpers.h"

TEST(chunk_id_remap, kinematicchain_effectors_round_trip_atomically) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_NOT_NULL(runtime_to_file);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 101, 1001));
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(runtime_to_file, 101, 1002));

    nmo_kinematicchain_state_t source;
    ASSERT_EQ(NMO_OK, nmo_kinematicchain_vtable.create(&source, NULL, NULL));
    source.has_chain_data = 1;
    source.reserved_ref = nmo_ref_from_raw(131);
    source.start_effector = nmo_ref_from_raw(111);
    source.end_effector = nmo_ref_from_raw(222);
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE, source.base.visibility_flags);

    nmo_kinematicchain_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_kinematicchain_vtable.create(
        &copied, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_kinematicchain_vtable.copy(
        &source, &copied, NULL, NULL));
    ASSERT_TRUE(nmo_kinematicchain_vtable.equals(&source, &copied));
    ASSERT_EQ(nmo_kinematicchain_vtable.hash(&source),
              nmo_kinematicchain_vtable.hash(&copied));
    copied.reserved_ref.raw_id++;
    ASSERT_FALSE(nmo_kinematicchain_vtable.equals(&source, &copied));
    copied.reserved_ref.raw_id--;
    copied.end_effector.raw_id++;
    ASSERT_FALSE(nmo_kinematicchain_vtable.equals(&source, &copied));

    nmo_chunk_file_context_t write_context = {
        .runtime_to_file = runtime_to_file,
    };
    nmo_chunk_file_context_t read_context = {
        .file_to_runtime = file_to_runtime,
    };
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_KINEMATICCHAIN;
    chunk->chunk_version = NMO_CHUNK_VERSION4;
    chunk->data_version = 7;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(chunk, &write_context);
    ASSERT_EQ(NMO_OK, nmo_kinematicchain_serialize(
        &source, chunk, NULL, &serialize_context));
    nmo_chunk_close(chunk);
    nmo_chunk_set_file_context(chunk, &read_context);

    nmo_kinematicchain_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_kinematicchain_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_kinematicchain_deserialize(
        &loaded, chunk, NULL, NULL));
    ASSERT_EQ(131u, loaded.reserved_ref.raw_id);
    ASSERT_EQ(111u, loaded.start_effector.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.start_effector.state);
    ASSERT_EQ(222u, loaded.end_effector.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.end_effector.state);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_KINEMATICCHAIN;
    second->chunk_version = NMO_CHUNK_VERSION4;
    second->data_version = 7;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_kinematicchain_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);
    nmo_kinematicchain_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_kinematicchain_vtable.create(
        &reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_kinematicchain_deserialize(
        &reloaded, second, NULL, NULL));
    ASSERT_EQ(131u, reloaded.reserved_ref.raw_id);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_KINEMATICCHAIN;
    truncated->chunk_version = NMO_CHUNK_VERSION4;
    truncated->data_version = 7;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_KINEMATICCHAINALL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(truncated, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(truncated, 333));
    nmo_chunk_close(truncated);
    ASSERT_NE(NMO_OK, nmo_kinematicchain_deserialize(
        &loaded, truncated, NULL, NULL));
    ASSERT_TRUE(loaded.has_chain_data);
    ASSERT_EQ(131u, loaded.reserved_ref.raw_id);
    ASSERT_EQ(111u, loaded.start_effector.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.start_effector.state);
    ASSERT_EQ(222u, loaded.end_effector.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.end_effector.state);

    nmo_chunk_t *cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section);
    cross_section->class_id = NMO_CID_KINEMATICCHAIN;
    cross_section->chunk_version = NMO_CHUNK_VERSION4;
    cross_section->data_version = 7;
    cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section, CK_STATESAVE_KINEMATICCHAINALL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(cross_section, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(cross_section, 333));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section, 0x11223344u));
    nmo_chunk_close(cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_kinematicchain_deserialize(
        &loaded, cross_section, NULL, NULL));
    ASSERT_TRUE(loaded.has_chain_data);
    ASSERT_EQ(131u, loaded.reserved_ref.raw_id);
    ASSERT_EQ(111u, loaded.start_effector.raw_id);
    ASSERT_EQ(222u, loaded.end_effector.raw_id);

    nmo_chunk_t *trailing = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing);
    trailing->class_id = NMO_CID_KINEMATICCHAIN;
    trailing->chunk_version = NMO_CHUNK_VERSION4;
    trailing->data_version = 7;
    trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing, CK_STATESAVE_KINEMATICCHAINALL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(trailing, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(trailing, 333));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(trailing, 444));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0x12345678u));
    nmo_chunk_close(trailing);
    {
        /* Load reads the fields of the section and ignores the rest. */
        nmo_kinematicchain_state_t extra_1;
        ASSERT_EQ(NMO_OK, nmo_kinematicchain_vtable.create(&extra_1, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_kinematicchain_deserialize(&extra_1, trailing, NULL, NULL));
        nmo_kinematicchain_vtable.destroy(&extra_1, NULL, NULL);
    }
    ASSERT_TRUE(loaded.has_chain_data);
    ASSERT_EQ(131u, loaded.reserved_ref.raw_id);
    ASSERT_EQ(111u, loaded.start_effector.raw_id);
    ASSERT_EQ(222u, loaded.end_effector.raw_id);

    nmo_kinematicchain_state_t absent;
    ASSERT_EQ(NMO_OK, nmo_kinematicchain_vtable.create(
        &absent, NULL, NULL));
    nmo_chunk_t *absent_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(absent_chunk);
    absent_chunk->class_id = NMO_CID_KINEMATICCHAIN;
    absent_chunk->chunk_version = NMO_CHUNK_VERSION4;
    absent_chunk->data_version = 7;
    absent_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(absent_chunk, &write_context);
    ASSERT_EQ(NMO_OK, nmo_kinematicchain_serialize(
        &absent, absent_chunk, NULL, &serialize_context));
    nmo_chunk_close(absent_chunk);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        absent_chunk, CK_STATESAVE_KINEMATICCHAINALL));

    nmo_kinematicchain_state_t invalid = source;
    invalid.end_effector = nmo_ref_from_id(999);
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_KINEMATICCHAIN;
    target->chunk_version = NMO_CHUNK_VERSION4;
    target->data_version = 7;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_kinematicchain_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_kinematicchain_vtable.destroy(&source, NULL, NULL);
    nmo_kinematicchain_vtable.destroy(&copied, NULL, NULL);
    nmo_kinematicchain_vtable.destroy(&loaded, NULL, NULL);
    nmo_kinematicchain_vtable.destroy(&reloaded, NULL, NULL);
    nmo_kinematicchain_vtable.destroy(&absent, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, layer_unresolved_grid_round_trips_raw_id) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_NOT_NULL(runtime_to_file);

    nmo_layer_state_t source;
    ASSERT_EQ(NMO_OK, nmo_layer_vtable.create(&source, NULL, NULL));
    source.grid = nmo_ref_from_raw(444);
    source.format = 1;
    source.has_version = 1;
    source.version = 3;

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
    chunk->class_id = NMO_CID_LAYER;
    chunk->chunk_version = NMO_CHUNK_VERSION4;
    chunk->data_version = 7;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(chunk, &write_context);
    ASSERT_EQ(NMO_OK, nmo_layer_serialize(
        &source, chunk, NULL, &serialize_context));
    nmo_chunk_close(chunk);
    chunk->chunk_options &= ~NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(chunk, &read_context);

    nmo_layer_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_layer_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_layer_deserialize(
        &loaded, chunk, NULL, &deserialize_context));
    ASSERT_EQ(444u, loaded.grid.raw_id);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, loaded.grid.id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.grid.state);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_LAYER;
    truncated->data_version = 7;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_LAYERDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(truncated, 999));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 3));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated, 0xAABBCCDDu));
    nmo_chunk_close(truncated);
    loaded.format = 77;
    loaded.version = 88;
    ASSERT_NE(NMO_OK, nmo_layer_deserialize(
        &loaded, truncated, NULL, &deserialize_context));
    ASSERT_EQ(444u, loaded.grid.raw_id);
    ASSERT_EQ(77, loaded.format);
    ASSERT_EQ(88, loaded.version);

    nmo_chunk_t *fixed_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(fixed_cross_section);
    fixed_cross_section->class_id = NMO_CID_LAYER;
    fixed_cross_section->data_version = 7;
    fixed_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(fixed_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        fixed_cross_section, CK_STATESAVE_LAYERDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        fixed_cross_section, 999));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(fixed_cross_section, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(fixed_cross_section, 3));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        fixed_cross_section, 0xAABBCCDDu));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        fixed_cross_section, 0x11223344u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        fixed_cross_section, 0x55667788u));
    nmo_chunk_close(fixed_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_layer_deserialize(
        &loaded, fixed_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(444u, loaded.grid.raw_id);
    ASSERT_EQ(77, loaded.format);
    ASSERT_EQ(88, loaded.version);

    nmo_chunk_t *buffer_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(buffer_cross_section);
    buffer_cross_section->class_id = NMO_CID_LAYER;
    buffer_cross_section->data_version = 7;
    buffer_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(buffer_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        buffer_cross_section, CK_STATESAVE_LAYERDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        buffer_cross_section, 999));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(buffer_cross_section, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(buffer_cross_section, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(buffer_cross_section, 4));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        buffer_cross_section, 0xA1B2C3D4u));
    nmo_chunk_close(buffer_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_layer_deserialize(
        &loaded, buffer_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(444u, loaded.grid.raw_id);
    ASSERT_EQ(77, loaded.format);
    ASSERT_EQ(88, loaded.version);

    /* RCKLayer::Save writes the square buffer of a format 0 layer only when
     * it has a grid, so a section that ends after the header has no buffer. */
    nmo_chunk_t *no_buffer = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(no_buffer);
    no_buffer->class_id = NMO_CID_LAYER;
    no_buffer->data_version = 7;
    no_buffer->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(no_buffer));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        no_buffer, CK_STATESAVE_LAYERDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(no_buffer, 999));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(no_buffer, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(no_buffer, 0));
    nmo_chunk_close(no_buffer);
    nmo_layer_state_t no_buffer_loaded;
    ASSERT_EQ(NMO_OK, nmo_layer_vtable.create(&no_buffer_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_layer_deserialize(
        &no_buffer_loaded, no_buffer, NULL, &deserialize_context));
    ASSERT_FALSE(no_buffer_loaded.has_square_data);
    ASSERT_EQ(0, no_buffer_loaded.format);
    nmo_layer_vtable.destroy(&no_buffer_loaded, NULL, NULL);

    nmo_chunk_t *fixed_trailing = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(fixed_trailing);
    fixed_trailing->class_id = NMO_CID_LAYER;
    fixed_trailing->data_version = 7;
    fixed_trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(fixed_trailing));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        fixed_trailing, CK_STATESAVE_LAYERDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(fixed_trailing, 999));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(fixed_trailing, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(fixed_trailing, 3));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        fixed_trailing, 0xAABBCCDDu));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        fixed_trailing, (nmo_guid_t){0x11223344u, 0x55667788u}));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(fixed_trailing, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        fixed_trailing, 0x12345678u));
    nmo_chunk_close(fixed_trailing);
    {
        /* Load reads the fields of the section and ignores the rest. */
        nmo_layer_state_t extra_2;
        ASSERT_EQ(NMO_OK, nmo_layer_vtable.create(&extra_2, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_layer_deserialize(&extra_2, fixed_trailing, NULL, &deserialize_context));
        nmo_layer_vtable.destroy(&extra_2, NULL, NULL);
    }
    ASSERT_EQ(444u, loaded.grid.raw_id);
    ASSERT_EQ(77, loaded.format);
    ASSERT_EQ(88, loaded.version);

    nmo_chunk_t *buffer_trailing = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(buffer_trailing);
    buffer_trailing->class_id = NMO_CID_LAYER;
    buffer_trailing->data_version = 7;
    buffer_trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(buffer_trailing));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        buffer_trailing, CK_STATESAVE_LAYERDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(buffer_trailing, 999));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(buffer_trailing, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(buffer_trailing, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_buffer(buffer_trailing, NULL, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        buffer_trailing, 0x12345678u));
    nmo_chunk_close(buffer_trailing);
    {
        /* Load reads the fields of the section and ignores the rest. */
        nmo_layer_state_t extra_3;
        ASSERT_EQ(NMO_OK, nmo_layer_vtable.create(&extra_3, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_layer_deserialize(&extra_3, buffer_trailing, NULL, &deserialize_context));
        nmo_layer_vtable.destroy(&extra_3, NULL, NULL);
    }
    ASSERT_EQ(444u, loaded.grid.raw_id);
    ASSERT_EQ(77, loaded.format);
    ASSERT_EQ(88, loaded.version);

    source.grid = nmo_ref_from_id(123);
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_LAYER;
    target->data_version = 7;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_layer_serialize(
        &source, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t preserved = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &preserved));
    ASSERT_EQ(0x12345678u, preserved);

    nmo_layer_vtable.destroy(&source, NULL, NULL);
    nmo_layer_vtable.destroy(&loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, layer_writes_the_square_buffer_only_with_a_grid) {
    /* RCKLayer::Save writes the buffer of a format 0 layer only when it has a
     * grid. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    for (int with_grid = 0; with_grid < 2; ++with_grid) {
        nmo_layer_state_t source;
        nmo_layer_state_t loaded;
        ASSERT_EQ(NMO_OK, nmo_layer_vtable.create(&source, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_layer_vtable.create(&loaded, NULL, NULL));
        ASSERT_EQ(NMO_CKOBJECT_VISIBLE, source.base.visibility_flags);
        ASSERT_EQ(0, source.format);
        ASSERT_FALSE(source.has_square_data);
        if (with_grid) {
            source.grid = nmo_ref_from_raw(99);
        }

        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        chunk->class_id = NMO_CID_LAYER;
        chunk->chunk_version = NMO_CHUNK_VERSION4;
        chunk->data_version = 7;
        chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_layer_serialize(
            &source, chunk, NULL, &serialize_context));
        nmo_chunk_close(chunk);

        ASSERT_EQ(NMO_OK, nmo_chunk_start_read(chunk));
        ASSERT_EQ(NMO_OK, nmo_layer_deserialize(
            &loaded, chunk, NULL, &deserialize_context));
        ASSERT_EQ(0, loaded.format);
        ASSERT_EQ(with_grid != 0, loaded.has_square_data != 0);
        ASSERT_EQ(0u, loaded.square_data_size);
        ASSERT_NULL(loaded.square_data);

        nmo_layer_vtable.destroy(&source, NULL, NULL);
        nmo_layer_vtable.destroy(&loaded, NULL, NULL);
    }
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, layer_copy_preserves_content_equality) {
    nmo_arena_t *source_arena = nmo_arena_create(NULL, 8192);
    nmo_arena_t *copy_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(source_arena);
    ASSERT_NOT_NULL(copy_arena);

    nmo_layer_state_t source;
    nmo_layer_state_t copy;
    ASSERT_EQ(NMO_OK, nmo_layer_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_layer_vtable.create(&copy, NULL, NULL));
    source.grid = nmo_ref_from_raw(501);
    source.type = 2;
    source.version = 3;
    source.color_rgba = 0x11223344u;
    source.param_guid = (nmo_guid_t){0x55667788u, 0x99AABBCCu};
    source.flags = 7;
    source.has_version = 1;
    source.has_color = 1;
    source.has_param_guid = 1;
    source.has_square_data = 1;
    source.square_data_size = 4;
    source.square_data = nmo_arena_alloc(source_arena, 4, _Alignof(uint32_t));
    ASSERT_NOT_NULL(source.square_data);
    memcpy(source.square_data, "\x11\x22\x33\x44", 4);

    nmo_type_descriptor_t layer_type = {
        .size = sizeof(nmo_layer_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_layer_vtable.copy(
        &source, &copy, &layer_type, copy_arena));
    ASSERT_NE(source.square_data, copy.square_data);
    ASSERT_TRUE(nmo_layer_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_layer_vtable.hash(&source),
              nmo_layer_vtable.hash(&copy));

    fail_after_allocator_state_t allocator_state = {
        .allowed_allocations = 2,
    };
    nmo_allocator_t failing_allocator = nmo_allocator_custom(
        fail_after_alloc, fail_after_free, &allocator_state);
    nmo_arena_t *failing_arena = nmo_arena_create(
        &failing_allocator, 1);
    ASSERT_NOT_NULL(failing_arena);
    allocator_state.allowed_allocations = allocator_state.allocation_count;
    nmo_layer_state_t copy_failed;
    ASSERT_EQ(NMO_OK, nmo_layer_vtable.create(
        &copy_failed, NULL, NULL));
    copy_failed.type = 77;
    copy_failed.grid = nmo_ref_from_raw(502);
    uint32_t previous_square = 0xAABBCCDDu;
    copy_failed.square_data = &previous_square;
    copy_failed.square_data_size = sizeof(previous_square);
    copy_failed.has_square_data = 1;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_layer_vtable.copy(
        &source, &copy_failed, &layer_type, failing_arena));
    ASSERT_EQ(77, copy_failed.type);
    ASSERT_EQ(502u, copy_failed.grid.raw_id);
    ASSERT_EQ(&previous_square, copy_failed.square_data);
    ASSERT_EQ(sizeof(previous_square), copy_failed.square_data_size);

    copy.type++;
    ASSERT_FALSE(nmo_layer_vtable.equals(&source, &copy));
    copy.type = source.type;
    copy.color_rgba ^= 0xFFFFFFFFu;
    ASSERT_FALSE(nmo_layer_vtable.equals(&source, &copy));
    copy.color_rgba = source.color_rgba;
    ((uint8_t *)copy.square_data)[0] ^= 0xFFu;
    ASSERT_FALSE(nmo_layer_vtable.equals(&source, &copy));

    nmo_layer_vtable.destroy(&copy_failed, NULL, NULL);
    nmo_layer_vtable.destroy(&copy, NULL, NULL);
    nmo_layer_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(failing_arena);
    nmo_arena_destroy(copy_arena);
    nmo_arena_destroy(source_arena);
}

TEST(chunk_id_remap, grid_failures_keep_state_and_target_chunk_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_deserialize_context_t nonfile_deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, 0);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_GRID;
    truncated->data_version = 7;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_GRIDDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 10));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 20));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 30));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated, 40));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(truncated, 1));
    nmo_chunk_close(truncated);

    nmo_grid_state_t state;
    ASSERT_EQ(NMO_OK, nmo_grid_vtable.create(&state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &state.base.base.base.scripts, 901));
    state.width = 77;
    state.length = 88;
    nmo_grid_layer_t old_layer = {
        .ref = nmo_ref_from_raw(902),
        .chunk = NULL,
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(&state.layers, &old_layer));
    void *old_layers = state.layers.data;
    ASSERT_NE(NMO_OK, nmo_grid_deserialize(
        &state, truncated, NULL, &deserialize_context));
    ASSERT_EQ(77, state.width);
    ASSERT_EQ(88, state.length);
    ASSERT_EQ(old_layers, state.layers.data);
    ASSERT_EQ(1u, state.layers.count);
    ASSERT_EQ(902u, NMO_ARRAY_DATA(
        nmo_grid_layer_t, &state.layers)[0].ref.raw_id);
    ASSERT_EQ(901u, nmo_beobject_script_array_get_id(
        &state.base.base.base.scripts, 0));

    nmo_chunk_t *cross_section_layers = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_layers);
    cross_section_layers->class_id = NMO_CID_GRID;
    cross_section_layers->data_version = 7;
    cross_section_layers->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_layers));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_layers, CK_STATESAVE_GRIDDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_layers, 10));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_layers, 20));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_layers, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_layers, 30));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_layers, 40));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_layers, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        cross_section_layers, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_layers, 0x7F123456u));
    nmo_chunk_close(cross_section_layers);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_grid_deserialize(
        &state, cross_section_layers, NULL, &deserialize_context));
    nmo_chunk_parser_state_t *parser =
        (nmo_chunk_parser_state_t *)cross_section_layers->parser_state;
    ASSERT_NOT_NULL(parser);
    ASSERT_EQ(parser->prev_identifier_pos + 9u, parser->current_pos);
    ASSERT_EQ(77, state.width);
    ASSERT_EQ(88, state.length);
    ASSERT_EQ(old_layers, state.layers.data);
    ASSERT_EQ(1u, state.layers.count);
    ASSERT_EQ(902u, NMO_ARRAY_DATA(
        nmo_grid_layer_t, &state.layers)[0].ref.raw_id);

    nmo_chunk_t *missing_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_count);
    missing_count->class_id = NMO_CID_GRID;
    missing_count->data_version = 7;
    missing_count->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_count, CK_STATESAVE_GRIDDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(missing_count, 10));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(missing_count, 20));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(missing_count, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(missing_count, 30));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(missing_count, 40));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(missing_count, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(missing_count, 0));
    nmo_chunk_close(missing_count);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_grid_deserialize(
        &state, missing_count, NULL, &deserialize_context));
    ASSERT_EQ(77, state.width);
    ASSERT_EQ(88, state.length);
    ASSERT_EQ(old_layers, state.layers.data);
    ASSERT_EQ(1u, state.layers.count);

    nmo_chunk_t *trailing_data = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing_data);
    trailing_data->class_id = NMO_CID_GRID;
    trailing_data->data_version = 7;
    trailing_data->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing_data));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing_data, CK_STATESAVE_GRIDDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(trailing_data, 10));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(trailing_data, 20));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(trailing_data, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(trailing_data, 30));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing_data, 40));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(trailing_data, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        trailing_data, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        trailing_data, 0x12345678u));
    nmo_chunk_close(trailing_data);
    {
        /* Load reads the fields of the section and ignores the rest. */
        nmo_grid_state_t extra_4;
        ASSERT_EQ(NMO_OK, nmo_grid_vtable.create(&extra_4, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_grid_deserialize(&extra_4, trailing_data, NULL, &deserialize_context));
        nmo_grid_vtable.destroy(&extra_4, NULL, NULL);
    }
    ASSERT_EQ(77, state.width);
    ASSERT_EQ(88, state.length);
    ASSERT_EQ(old_layers, state.layers.data);
    ASSERT_EQ(1u, state.layers.count);

    nmo_chunk_t *cross_section_subchunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_subchunk);
    cross_section_subchunk->class_id = NMO_CID_GRID;
    cross_section_subchunk->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_subchunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_subchunk, CK_STATESAVE_GRIDDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_subchunk, 10));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_subchunk, 20));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_subchunk, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_subchunk, 30));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_subchunk, 40));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        cross_section_subchunk, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(
        cross_section_subchunk, 903));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_subchunk, 7));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_subchunk, 0x11223344u));
    for (size_t i = 0; i < 5; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_subchunk, 0));
    }
    nmo_chunk_close(cross_section_subchunk);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_grid_deserialize(
        &state, cross_section_subchunk, NULL,
        &nonfile_deserialize_context));
    ASSERT_EQ(77, state.width);
    ASSERT_EQ(88, state.length);
    ASSERT_EQ(old_layers, state.layers.data);
    ASSERT_EQ(1u, state.layers.count);

    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(runtime_to_file);
    nmo_chunk_file_context_t file_context = {
        .runtime_to_file = runtime_to_file,
    };
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_grid_state_t source;
    ASSERT_EQ(NMO_OK, nmo_grid_vtable.create(&source, NULL, NULL));
    nmo_grid_layer_t missing_layer = {
        .ref = nmo_ref_from_id(123),
        .chunk = NULL,
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.layers, &missing_layer));

    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_GRID;
    target->data_version = 7;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &file_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_grid_serialize(
        &source, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t preserved = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &preserved));
    ASSERT_EQ(0x12345678u, preserved);

    size_t valid_element_size = source.layers.element_size;
    source.layers.element_size = sizeof(nmo_ref_t);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_grid_serialize(
        &source, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    source.layers.element_size = valid_element_size;

    size_t valid_count = source.layers.count;
    source.layers.count = (size_t)INT32_MAX + 1u;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_grid_serialize(
        &source, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    source.layers.count = valid_count;

    nmo_grid_vtable.destroy(&state, NULL, NULL);
    nmo_grid_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, grid_reserved_value_round_trips) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_GRID;
    chunk->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        chunk, CK_STATESAVE_GRIDDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 12));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 34));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0x12345678));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 5));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 6));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(chunk, 0));
    nmo_chunk_close(chunk);

    nmo_grid_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_grid_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_grid_deserialize(
        &loaded, chunk, NULL, &deserialize_context));
    ASSERT_EQ(0x12345678, loaded.reserved_value);
    ASSERT_TRUE(loaded.has_file_flag);
    ASSERT_EQ(1, loaded.file_flag);

    nmo_chunk_t *saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(saved);
    saved->class_id = NMO_CID_GRID;
    saved->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_grid_serialize(
        &loaded, saved, NULL, &serialize_context));
    nmo_chunk_close(saved);
    size_t section_dwords = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        saved, CK_STATESAVE_GRIDDATA, &section_dwords));
    ASSERT_EQ(7u, section_dwords);
    int32_t value = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(saved, &value));
    ASSERT_EQ(12, value);
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(saved, &value));
    ASSERT_EQ(34, value);
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(saved, &value));
    ASSERT_EQ(0x12345678, value);

    nmo_grid_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_grid_vtable.create(&copied, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_grid_vtable.copy(
        &loaded, &copied, NULL, arena));
    ASSERT_EQ(0x12345678, copied.reserved_value);
    ASSERT_TRUE(nmo_grid_vtable.equals(&loaded, &copied));
    ASSERT_EQ(nmo_grid_vtable.hash(&loaded), nmo_grid_vtable.hash(&copied));
    copied.reserved_value ^= 1;
    ASSERT_FALSE(nmo_grid_vtable.equals(&loaded, &copied));

    nmo_grid_vtable.destroy(&loaded, NULL, NULL);
    nmo_grid_vtable.destroy(&copied, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, grid_copy_preserves_content_equality) {
    nmo_arena_t *source_arena = nmo_arena_create(NULL, 8192);
    nmo_arena_t *copy_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(source_arena);
    ASSERT_NOT_NULL(copy_arena);

    nmo_grid_state_t source;
    nmo_grid_state_t copy;
    ASSERT_EQ(NMO_OK, nmo_grid_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_grid_vtable.create(&copy, NULL, NULL));
    source.width = 12;
    source.length = 34;
    source.priority = 5;
    source.orientation_mode = 6;

    nmo_chunk_t *layer_chunk = nmo_chunk_create(source_arena);
    ASSERT_NOT_NULL(layer_chunk);
    layer_chunk->class_id = NMO_CID_LAYER;
    layer_chunk->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(layer_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(layer_chunk, 0x11223344u));
    nmo_chunk_close(layer_chunk);
    nmo_grid_layer_t layer = {
        .ref = nmo_ref_from_raw(501),
        .chunk = layer_chunk,
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.layers, &layer));

    const nmo_type_field_t grid_copy_fields[] = {
        NMO_FIELD_ARRAY(nmo_grid_state_t, layers, CKPGUID_NONE),
    };
    nmo_type_descriptor_t grid_type = {
        .size = sizeof(nmo_grid_state_t),
        .fields = grid_copy_fields,
        .field_count = sizeof(grid_copy_fields) /
            sizeof(grid_copy_fields[0]),
    };
    ASSERT_EQ(NMO_OK, nmo_grid_vtable.copy(
        &source, &copy, &grid_type, copy_arena));
    const nmo_grid_layer_t *source_layers = NMO_ARRAY_DATA(
        nmo_grid_layer_t, &source.layers);
    nmo_grid_layer_t *copy_layers = NMO_ARRAY_DATA(
        nmo_grid_layer_t, &copy.layers);
    ASSERT_TRUE(source_layers[0].chunk != copy_layers[0].chunk);
    ASSERT_TRUE(nmo_grid_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_grid_vtable.hash(&source), nmo_grid_vtable.hash(&copy));

    nmo_grid_state_t copy_failed;
    ASSERT_EQ(NMO_OK, nmo_grid_vtable.create(
        &copy_failed, NULL, NULL));
    copy_failed.width = 77;
    copy_failed.base.entity_flags = 0x12345678u;
    nmo_grid_layer_t previous_layer = {
        .ref = nmo_ref_from_raw(502),
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &copy_failed.layers, &previous_layer));
    void *previous_layers = copy_failed.layers.data;
    nmo_allocator_t source_allocator = source.layers.allocator;
    source.layers.allocator = nmo_allocator_custom(
        beobject_fail_alloc, beobject_fail_free, NULL);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_grid_vtable.copy(
        &source, &copy_failed, &grid_type, copy_arena));
    source.layers.allocator = source_allocator;
    ASSERT_EQ(77, copy_failed.width);
    ASSERT_EQ(0x12345678u, copy_failed.base.entity_flags);
    ASSERT_EQ(previous_layers, copy_failed.layers.data);
    ASSERT_EQ(1u, copy_failed.layers.count);
    ASSERT_EQ(502u, NMO_ARRAY_DATA(
        nmo_grid_layer_t, &copy_failed.layers)[0].ref.raw_id);

    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(copy_layers[0].chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        copy_layers[0].chunk, 0x55667788u));
    nmo_chunk_close(copy_layers[0].chunk);
    ASSERT_FALSE(nmo_grid_vtable.equals(&source, &copy));

    nmo_grid_vtable.destroy(&copy_failed, NULL, NULL);
    nmo_grid_vtable.destroy(&copy, NULL, NULL);
    nmo_grid_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(copy_arena);
    nmo_arena_destroy(source_arena);
}

TEST(chunk_id_remap, layer_version_2_associates_the_int_parameter) {
    /* RCKLayer::Load calls SetAssociatedParam(type, CKPGUID_INT) for version 2
     * and reads the GUID only from version 3. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_LAYER;
    chunk->data_version = 7;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, CK_STATESAVE_LAYERDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(chunk, 999));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0xFF00FF00u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    nmo_chunk_close(chunk);

    nmo_layer_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_layer_vtable.create(&loaded, NULL, NULL));
    loaded.param_guid = (nmo_guid_t){1, 2};
    ASSERT_EQ(NMO_OK, nmo_layer_deserialize(
        &loaded, chunk, NULL, &deserialize_context));
    ASSERT_EQ(2, loaded.version);
    ASSERT_FALSE(loaded.has_param_guid);
    ASSERT_TRUE(nmo_guid_equals(loaded.param_guid, CKPGUID_INT));
    nmo_layer_vtable.destroy(&loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, new_place_and_grid_start_with_the_engine_constructor_state) {
    /* RCKPlace sets the priority 20000; RCKGrid scales itself to (1, 10, 1). */
    nmo_place_state_t place;
    ASSERT_EQ(NMO_OK, nmo_place_vtable.create(&place, NULL, NULL));
    ASSERT_EQ(20000, place.base.base.base.priority);
    nmo_place_vtable.destroy(&place, NULL, NULL);

    nmo_grid_state_t grid;
    ASSERT_EQ(NMO_OK, nmo_grid_vtable.create(&grid, NULL, NULL));
    ASSERT_EQ(1.0f, grid.base.world_matrix[0]);
    ASSERT_EQ(10.0f, grid.base.world_matrix[5]);
    ASSERT_EQ(1.0f, grid.base.world_matrix[10]);
    nmo_grid_vtable.destroy(&grid, NULL, NULL);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, kinematicchain_effectors_round_trip_atomically);
    REGISTER_TEST(chunk_id_remap, layer_unresolved_grid_round_trips_raw_id);
    REGISTER_TEST(chunk_id_remap, layer_writes_the_square_buffer_only_with_a_grid);
    REGISTER_TEST(chunk_id_remap, layer_copy_preserves_content_equality);
    REGISTER_TEST(chunk_id_remap, grid_failures_keep_state_and_target_chunk_atomic);
    REGISTER_TEST(chunk_id_remap, grid_reserved_value_round_trips);
    REGISTER_TEST(chunk_id_remap, grid_copy_preserves_content_equality);
    REGISTER_TEST(chunk_id_remap, layer_version_2_associates_the_int_parameter);
    REGISTER_TEST(chunk_id_remap, new_place_and_grid_start_with_the_engine_constructor_state);
TEST_MAIN_END()

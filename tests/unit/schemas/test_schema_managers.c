#include "schema_test_helpers.h"

TEST(chunk_id_remap, dataarray_cell_refs_round_trip_raw_ids) {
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
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_dataarray_state_t source;
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(&source, NULL, NULL));
    source.column_count = 2;
    source.column_formats = (nmo_dataarray_column_format_t *)nmo_arena_alloc(
        arena, 2 * sizeof(*source.column_formats),
        _Alignof(nmo_dataarray_column_format_t));
    ASSERT_NOT_NULL(source.column_formats);
    memset(source.column_formats, 0, 2 * sizeof(*source.column_formats));
    source.column_formats[0].name = "Object";
    source.column_formats[0].type = CKARRAYTYPE_OBJECT;
    source.column_formats[1].name = "Parameter";
    source.column_formats[1].type = CKARRAYTYPE_PARAMETER;
    source.row_count = 1;
    source.rows = (nmo_dataarray_row_t *)nmo_arena_alloc(
        arena, sizeof(*source.rows), _Alignof(nmo_dataarray_row_t));
    ASSERT_NOT_NULL(source.rows);
    memset(source.rows, 0, sizeof(*source.rows));
    source.rows[0].column_count = 2;
    source.rows[0].cells = (nmo_dataarray_cell_t *)nmo_arena_alloc(
        arena, 2 * sizeof(*source.rows[0].cells),
        _Alignof(nmo_dataarray_cell_t));
    ASSERT_NOT_NULL(source.rows[0].cells);
    memset(source.rows[0].cells, 0, 2 * sizeof(*source.rows[0].cells));
    source.rows[0].cells[0].object_ref = nmo_ref_from_raw(777);
    source.rows[0].cells[1].parameter.ref = nmo_ref_from_raw(778);

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_DATAARRAY;
    first->data_version = 7;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first, &write_context);
    ASSERT_EQ(NMO_OK, nmo_dataarray_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    nmo_chunk_set_file_context(first, &read_context);

    nmo_dataarray_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_dataarray_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_EQ(777u, loaded.rows[0].cells[0].object_ref.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED,
              loaded.rows[0].cells[0].object_ref.state);
    ASSERT_EQ(778u, loaded.rows[0].cells[1].parameter.ref.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED,
              loaded.rows[0].cells[1].parameter.ref.state);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_DATAARRAY;
    second->data_version = 7;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_dataarray_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_dataarray_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_dataarray_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    ASSERT_EQ(777u, reloaded.rows[0].cells[0].object_ref.raw_id);
    ASSERT_EQ(778u, reloaded.rows[0].cells[1].parameter.ref.raw_id);

    nmo_array_dispose(&loaded.base.scripts);
    nmo_array_dispose(&loaded.base.attributes);
    nmo_array_dispose(&loaded.base.legacy_attributes);
    nmo_array_dispose(&reloaded.base.scripts);
    nmo_array_dispose(&reloaded.base.attributes);
    nmo_array_dispose(&reloaded.base.legacy_attributes);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, dataarray_parameter_cells_require_parameter_class) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_type_registry_t *types = nmo_type_registry_create(arena);
    ASSERT_NOT_NULL(types);
    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(types));
    ASSERT_EQ(NMO_OK, nmo_register_object_types(types));
    nmo_object_repository_t *repository =
        nmo_object_repository_create(NULL);
    ASSERT_NOT_NULL(repository);

    nmo_object_t *wrong = nmo_object_create(
        NULL, 1760u, NMO_CID_PARAMETERIN);
    nmo_object_t *valid = nmo_object_create(
        NULL, 1761u, NMO_CID_PARAMETERLOCAL);
    ASSERT_NOT_NULL(wrong);
    ASSERT_NOT_NULL(valid);
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(
        wrong, CKPGUID_PARAMETERIN));
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(
        valid, CKPGUID_PARAMETERLOCAL));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repository, &wrong));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repository, &valid));

    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 751u, 1760u));
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 752u, 1761u));
    nmo_chunk_file_context_t file_context = {
        .file_to_runtime = file_to_runtime,
        .ref_tokens = nmo_object_repository_ref_tokens(repository),
    };
    nmo_type_runtime_t type_runtime = {.types = types, .ops = NULL};
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, repository, &type_runtime, NMO_DESER_FLAG_FILE_MODE);
    nmo_serialize_context_t serialize_context =
        nmo_serialize_context_create(
            arena, repository, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    nmo_dataarray_state_t source;
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(&source, NULL, NULL));
    source.column_count = 1;
    source.column_formats = (nmo_dataarray_column_format_t *)nmo_arena_alloc(
        arena, sizeof(*source.column_formats),
        _Alignof(nmo_dataarray_column_format_t));
    ASSERT_NOT_NULL(source.column_formats);
    memset(source.column_formats, 0, sizeof(*source.column_formats));
    source.column_formats[0].name = "Parameter";
    source.column_formats[0].type = CKARRAYTYPE_PARAMETER;
    source.row_count = 2;
    source.rows = (nmo_dataarray_row_t *)nmo_arena_alloc(
        arena, 2 * sizeof(*source.rows), _Alignof(nmo_dataarray_row_t));
    ASSERT_NOT_NULL(source.rows);
    memset(source.rows, 0, 2 * sizeof(*source.rows));
    for (size_t i = 0; i < 2; ++i) {
        source.rows[i].column_count = 1;
        source.rows[i].cells = (nmo_dataarray_cell_t *)nmo_arena_alloc(
            arena, sizeof(*source.rows[i].cells),
            _Alignof(nmo_dataarray_cell_t));
        ASSERT_NOT_NULL(source.rows[i].cells);
        memset(source.rows[i].cells, 0, sizeof(*source.rows[i].cells));
    }
    source.rows[0].cells[0].parameter.ref = nmo_ref_from_raw(751u);
    source.rows[1].cells[0].parameter.ref = nmo_ref_from_raw(752u);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_DATAARRAY;
    chunk->data_version = 7;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_dataarray_serialize(
        &source, chunk, NULL, &serialize_context));
    nmo_chunk_close(chunk);
    nmo_chunk_set_file_context(chunk, &file_context);

    nmo_dataarray_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_dataarray_deserialize(
        &loaded, chunk, NULL, &deserialize_context));
    ASSERT_EQ(NMO_REF_CLASS_MISMATCH,
              loaded.rows[0].cells[0].parameter.ref.state);
    ASSERT_EQ(751u, loaded.rows[0].cells[0].parameter.ref.raw_id);
    ASSERT_EQ(1760u, loaded.rows[0].cells[0].parameter.ref.id);
    ASSERT_EQ(NMO_REF_RESOLVED,
              loaded.rows[1].cells[0].parameter.ref.state);
    ASSERT_EQ(752u, loaded.rows[1].cells[0].parameter.ref.raw_id);
    ASSERT_EQ(1761u, loaded.rows[1].cells[0].parameter.ref.id);

    nmo_dataarray_vtable.destroy(&source, NULL, NULL);
    nmo_dataarray_vtable.destroy(&loaded, NULL, NULL);
    nmo_object_repository_destroy(repository);
    nmo_type_registry_destroy(types);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, dataarray_legacy_members_match_storage_mode) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t memory_serialize =
        nmo_serialize_context_create(arena, NULL, 0, 0);
    nmo_deserialize_context_t memory_deserialize =
        nmo_deserialize_context_create(arena, NULL, NULL, 0);
    nmo_serialize_context_t file_serialize =
        nmo_serialize_context_create(
            arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t file_deserialize =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_dataarray_state_t source;
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(&source, NULL, NULL));
    source.order = 11;
    source.column_index = 12;
    source.key_column = 13;

    nmo_chunk_t *memory_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(memory_chunk);
    memory_chunk->class_id = NMO_CID_DATAARRAY;
    memory_chunk->data_version = 4;
    ASSERT_EQ(NMO_OK, nmo_dataarray_serialize(
        &source, memory_chunk, NULL, &memory_serialize));
    nmo_chunk_close(memory_chunk);
    size_t section_dwords = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        memory_chunk, CK_STATESAVE_DATAARRAYMEMBERS, &section_dwords));
    ASSERT_EQ(2u, section_dwords);

    nmo_dataarray_state_t memory_loaded;
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(
        &memory_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_dataarray_deserialize(
        &memory_loaded, memory_chunk, NULL, &memory_deserialize));
    ASSERT_EQ(source.order, memory_loaded.order);
    ASSERT_EQ(source.column_index, memory_loaded.column_index);
    ASSERT_EQ(-1, memory_loaded.key_column);

    nmo_chunk_t *file_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(file_chunk);
    file_chunk->class_id = NMO_CID_DATAARRAY;
    file_chunk->data_version = 4;
    file_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_dataarray_serialize(
        &source, file_chunk, NULL, &file_serialize));
    nmo_chunk_close(file_chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        file_chunk, CK_STATESAVE_DATAARRAYMEMBERS, &section_dwords));
    ASSERT_EQ(3u, section_dwords);

    nmo_dataarray_state_t file_loaded;
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(
        &file_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_dataarray_deserialize(
        &file_loaded, file_chunk, NULL, &file_deserialize));
    ASSERT_EQ(source.key_column, file_loaded.key_column);

    nmo_dataarray_vtable.destroy(&source, NULL, NULL);
    nmo_dataarray_vtable.destroy(&memory_loaded, NULL, NULL);
    nmo_dataarray_vtable.destroy(&file_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, dataarray_preserves_large_dimensions) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    const uint32_t wide_count = 10001u;
    nmo_dataarray_state_t wide;
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(&wide, NULL, NULL));
    wide.column_count = wide_count;
    wide.column_formats = nmo_arena_alloc(
        arena, sizeof(*wide.column_formats) * wide_count,
        _Alignof(nmo_dataarray_column_format_t));
    ASSERT_NOT_NULL(wide.column_formats);
    memset(wide.column_formats, 0,
           sizeof(*wide.column_formats) * wide_count);
    for (uint32_t i = 0; i < wide_count; ++i) {
        wide.column_formats[i].name = "Value";
        wide.column_formats[i].type = CKARRAYTYPE_INT;
    }
    nmo_chunk_t *wide_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(wide_chunk);
    wide_chunk->class_id = NMO_CID_DATAARRAY;
    wide_chunk->data_version = 7;
    wide_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_dataarray_serialize(
        &wide, wide_chunk, NULL, &serialize_context));
    nmo_chunk_close(wide_chunk);
    nmo_dataarray_state_t wide_loaded;
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(
        &wide_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_dataarray_deserialize(
        &wide_loaded, wide_chunk, NULL, &deserialize_context));
    ASSERT_EQ(wide_count, wide_loaded.column_count);
    ASSERT_EQ(CKARRAYTYPE_INT,
              wide_loaded.column_formats[wide_count - 1u].type);

    const uint32_t tall_count = 1000001u;
    nmo_dataarray_state_t tall;
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(&tall, NULL, NULL));
    tall.row_count = tall_count;
    tall.rows = nmo_arena_alloc(
        arena, sizeof(*tall.rows) * tall_count,
        _Alignof(nmo_dataarray_row_t));
    ASSERT_NOT_NULL(tall.rows);
    memset(tall.rows, 0, sizeof(*tall.rows) * tall_count);
    nmo_chunk_t *tall_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(tall_chunk);
    tall_chunk->class_id = NMO_CID_DATAARRAY;
    tall_chunk->data_version = 7;
    tall_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_dataarray_serialize(
        &tall, tall_chunk, NULL, &serialize_context));
    nmo_chunk_close(tall_chunk);
    nmo_dataarray_state_t tall_loaded;
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(
        &tall_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_dataarray_deserialize(
        &tall_loaded, tall_chunk, NULL, &deserialize_context));
    ASSERT_EQ(tall_count, tall_loaded.row_count);
    ASSERT_EQ(0u, tall_loaded.rows[tall_count - 1u].column_count);
    ASSERT_NULL(tall_loaded.rows[tall_count - 1u].cells);

    nmo_dataarray_vtable.destroy(&wide, NULL, NULL);
    nmo_dataarray_vtable.destroy(&wide_loaded, NULL, NULL);
    nmo_dataarray_vtable.destroy(&tall, NULL, NULL);
    nmo_dataarray_vtable.destroy(&tall_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, dataarray_refuses_unbounded_rows_without_columns) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    /* Rows without columns take no bytes, so only the count bounds them. */
    const int32_t claims[] = {(1 << 20) + 1, INT32_MAX};
    for (size_t i = 0; i < sizeof(claims) / sizeof(claims[0]); ++i) {
        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        chunk->class_id = NMO_CID_DATAARRAY;
        chunk->data_version = 7;
        chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            chunk, CK_STATESAVE_DATAARRAYDATA));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, claims[i]));
        nmo_chunk_close(chunk);

        nmo_dataarray_state_t state;
        ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(&state, NULL, NULL));
        ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_dataarray_deserialize(
            &state, chunk, NULL, &deserialize_context));
        ASSERT_EQ(0u, state.row_count);
        ASSERT_NULL(state.rows);
        nmo_dataarray_vtable.destroy(&state, NULL, NULL);
    }

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, dataarray_failures_keep_state_and_target_chunk_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_DATAARRAY;
    truncated->data_version = 7;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_DATAARRAYFORMAT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(truncated, "Value"));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, CKARRAYTYPE_INT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_DATAARRAYDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 1));
    nmo_chunk_close(truncated);

    nmo_dataarray_state_t state;
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(&state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&state.base, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &state.base.scripts, 901));
    nmo_dataarray_column_format_t old_format = {
        .name = "Old",
        .type = CKARRAYTYPE_INT,
    };
    nmo_dataarray_cell_t old_cell = {.int_value = 77};
    nmo_dataarray_row_t old_row = {
        .cells = &old_cell,
        .column_count = 1,
    };
    state.column_count = 1;
    state.column_formats = &old_format;
    state.row_count = 1;
    state.rows = &old_row;
    state.order = 71;
    state.column_index = 72;
    state.key_column = 0;

    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_dataarray_deserialize(
        &state, truncated, NULL, &deserialize_context));
    ASSERT_EQ(&old_format, state.column_formats);
    ASSERT_EQ(&old_row, state.rows);
    ASSERT_EQ(1u, state.column_count);
    ASSERT_EQ(1u, state.row_count);
    ASSERT_EQ(71, state.order);
    ASSERT_EQ(72u, state.column_index);
    ASSERT_EQ(0, state.key_column);
    ASSERT_EQ(901u, nmo_beobject_script_array_get_id(
        &state.base.scripts, 0));

    nmo_chunk_t *impossible_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(impossible_count);
    impossible_count->class_id = NMO_CID_DATAARRAY;
    impossible_count->data_version = 7;
    impossible_count->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(impossible_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        impossible_count, CK_STATESAVE_DATAARRAYFORMAT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(impossible_count, 10000));
    nmo_chunk_close(impossible_count);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_dataarray_deserialize(
        &state, impossible_count, NULL, &deserialize_context));
    ASSERT_EQ(&old_format, state.column_formats);
    ASSERT_EQ(&old_row, state.rows);
    ASSERT_EQ(901u, nmo_beobject_script_array_get_id(
        &state.base.scripts, 0));

    nmo_chunk_t *format_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(format_cross_section);
    format_cross_section->class_id = NMO_CID_DATAARRAY;
    format_cross_section->data_version = 7;
    format_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(format_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        format_cross_section, CK_STATESAVE_DATAARRAYFORMAT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(format_cross_section, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(format_cross_section, 8));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        format_cross_section, 0x41414141u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        format_cross_section, 0x00000042u));
    nmo_chunk_close(format_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_dataarray_deserialize(
        &state, format_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(&old_format, state.column_formats);
    ASSERT_EQ(&old_row, state.rows);

    nmo_chunk_t *data_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(data_cross_section);
    data_cross_section->class_id = NMO_CID_DATAARRAY;
    data_cross_section->data_version = 7;
    data_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(data_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        data_cross_section, CK_STATESAVE_DATAARRAYFORMAT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(data_cross_section, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(data_cross_section, "Text"));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(
        data_cross_section, CKARRAYTYPE_STRING));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        data_cross_section, CK_STATESAVE_DATAARRAYDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(data_cross_section, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(data_cross_section, 8));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        data_cross_section, 0x42424242u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        data_cross_section, 0x00000043u));
    nmo_chunk_close(data_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_dataarray_deserialize(
        &state, data_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(&old_format, state.column_formats);
    ASSERT_EQ(&old_row, state.rows);

    nmo_chunk_t *members_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(members_cross_section);
    members_cross_section->class_id = NMO_CID_DATAARRAY;
    members_cross_section->data_version = 7;
    members_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(members_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        members_cross_section, CK_STATESAVE_DATAARRAYMEMBERS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(members_cross_section, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        members_cross_section, 0xC1D2E3F4u));
    nmo_chunk_close(members_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_dataarray_deserialize(
        &state, members_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(&old_format, state.column_formats);
    ASSERT_EQ(&old_row, state.rows);
    ASSERT_EQ(71, state.order);
    ASSERT_EQ(72u, state.column_index);
    ASSERT_EQ(0, state.key_column);

    const struct {
        uint32_t identifier;
        size_t payload_dwords;
    } trailing_sections[] = {
        {CK_STATESAVE_DATAARRAYFORMAT, 1u},
        {CK_STATESAVE_DATAARRAYDATA, 1u},
        {CK_STATESAVE_DATAARRAYMEMBERS, 3u},
    };
    for (size_t i = 0;
         i < sizeof(trailing_sections) / sizeof(trailing_sections[0]);
         ++i) {
        nmo_chunk_t *trailing = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(trailing);
        trailing->class_id = NMO_CID_DATAARRAY;
        trailing->data_version = 7;
        trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            trailing, trailing_sections[i].identifier));
        for (size_t j = 0; j < trailing_sections[i].payload_dwords; ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0x12345678u));
        nmo_chunk_close(trailing);
        ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_dataarray_deserialize(
            &state, trailing, NULL, &deserialize_context));
        ASSERT_EQ(&old_format, state.column_formats);
        ASSERT_EQ(&old_row, state.rows);
        ASSERT_EQ(71, state.order);
        ASSERT_EQ(72u, state.column_index);
        ASSERT_EQ(0, state.key_column);
    }

    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(runtime_to_file);
    nmo_chunk_file_context_t file_context = {
        .runtime_to_file = runtime_to_file,
    };
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_dataarray_state_t source;
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(&source, NULL, NULL));
    nmo_dataarray_column_format_t format = {
        .name = "Object",
        .type = CKARRAYTYPE_OBJECT,
    };
    nmo_dataarray_cell_t cell = {
        .object_ref = nmo_ref_from_id(123),
    };
    nmo_dataarray_row_t row = {
        .cells = &cell,
        .column_count = 1,
    };
    source.column_count = 1;
    source.column_formats = &format;
    source.row_count = 1;
    source.rows = &row;

    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_DATAARRAY;
    target->data_version = 7;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &file_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_dataarray_serialize(
        &source, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_array_dispose(&state.base.scripts);
    nmo_array_dispose(&state.base.attributes);
    nmo_array_dispose(&state.base.legacy_attributes);
    nmo_dataarray_vtable.destroy(&state, NULL, NULL);
    nmo_dataarray_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, dataarray_copy_preserves_typed_cell_content) {
    nmo_arena_t *source_arena = nmo_arena_create(NULL, 8192);
    nmo_arena_t *copy_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(source_arena);
    ASSERT_NOT_NULL(copy_arena);

    nmo_dataarray_column_format_t formats[] = {
        {.name = "Integer", .type = CKARRAYTYPE_INT},
        {.name = "Float", .type = CKARRAYTYPE_FLOAT},
        {.name = "String", .type = CKARRAYTYPE_STRING},
        {.name = "Object", .type = CKARRAYTYPE_OBJECT},
        {
            .name = "Parameter",
            .type = CKARRAYTYPE_PARAMETER,
            .parameter_type_guid = CKPGUID_INT,
        },
    };
    nmo_dataarray_cell_t cells[5] = {0};
    cells[0].int_value = 17;
    cells[1].float_value = 2.5f;
    cells[2].string_value = "Value";
    cells[3].object_ref = nmo_ref_from_raw(301);
    cells[4].parameter.ref = nmo_ref_from_raw(302);
    cells[4].parameter.chunk = nmo_chunk_create(source_arena);
    ASSERT_NOT_NULL(cells[4].parameter.chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cells[4].parameter.chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        cells[4].parameter.chunk, 0xaabbccddu));
    nmo_chunk_close(cells[4].parameter.chunk);
    nmo_dataarray_row_t row = {
        .column_count = 5,
        .cells = cells,
    };

    nmo_dataarray_state_t source;
    nmo_dataarray_state_t copy;
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(&copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &source.base.scripts, 101));
    ASSERT_EQ(NMO_OK, nmo_beobject_attribute_array_append(
        &source.base.attributes, 201, 7, NULL));
    source.column_count = 5;
    source.column_formats = formats;
    source.row_count = 1;
    source.rows = &row;
    source.order = 1;
    source.column_index = 2;
    source.key_column = 0;

    nmo_type_descriptor_t type = {
        .size = sizeof(nmo_dataarray_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.copy(
        &source, &copy, &type, copy_arena));
    ASSERT_NE(source.base.scripts.data, copy.base.scripts.data);
    ASSERT_NE(source.base.attributes.data, copy.base.attributes.data);
    ASSERT_NE(source.column_formats, copy.column_formats);
    ASSERT_NE(source.rows, copy.rows);
    ASSERT_NE(source.rows[0].cells, copy.rows[0].cells);
    ASSERT_NE(source.column_formats[2].name,
              copy.column_formats[2].name);
    ASSERT_NE(source.rows[0].cells[2].string_value,
              copy.rows[0].cells[2].string_value);
    ASSERT_NE(source.rows[0].cells[4].parameter.chunk,
              copy.rows[0].cells[4].parameter.chunk);
    ASSERT_TRUE(nmo_dataarray_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_dataarray_vtable.hash(&source),
              nmo_dataarray_vtable.hash(&copy));

    fail_after_allocator_state_t allocator_state = {
        .allowed_allocations = 1,
    };
    nmo_allocator_t failing_allocator = {
        .alloc = fail_after_alloc,
        .free = fail_after_free,
        .user_data = &allocator_state,
    };
    nmo_dataarray_state_t failing_source;
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(
        &failing_source, NULL, NULL));
    nmo_array_dispose(&failing_source.base.scripts);
    ASSERT_EQ(NMO_OK, nmo_array_init(
        &failing_source.base.scripts, sizeof(nmo_ref_t), 1,
        &failing_allocator));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &failing_source.base.scripts, 401));
    ASSERT_EQ(NMO_OK, nmo_beobject_attribute_array_append(
        &failing_source.base.attributes, 402, 9, NULL));
    failing_source.column_count = 5;
    failing_source.column_formats = formats;
    failing_source.row_count = 1;
    failing_source.rows = &row;
    allocator_state.allowed_allocations = allocator_state.allocation_count;
    nmo_dataarray_column_format_t *published_formats = copy.column_formats;
    nmo_dataarray_row_t *published_rows = copy.rows;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_dataarray_vtable.copy(
        &failing_source, &copy, &type, copy_arena));
    ASSERT_EQ(published_formats, copy.column_formats);
    ASSERT_EQ(published_rows, copy.rows);
    ASSERT_EQ(1u, failing_source.base.attributes.count);
    ASSERT_NOT_NULL(failing_source.base.attributes.data);

    ((char *)copy.rows[0].cells[2].string_value)[0] = 'X';
    ASSERT_STR_EQ("Value", source.rows[0].cells[2].string_value);
    ASSERT_FALSE(nmo_dataarray_vtable.equals(&source, &copy));

    nmo_dataarray_row_t invalid_row = row;
    invalid_row.column_count = 4;
    nmo_dataarray_state_t invalid = source;
    invalid.rows = &invalid_row;
    published_formats = copy.column_formats;
    published_rows = copy.rows;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_dataarray_vtable.copy(
        &invalid, &copy, &type, copy_arena));
    ASSERT_EQ(published_formats, copy.column_formats);
    ASSERT_EQ(published_rows, copy.rows);

    nmo_dataarray_vtable.destroy(&failing_source, NULL, NULL);
    nmo_dataarray_vtable.destroy(&source, NULL, NULL);
    nmo_dataarray_vtable.destroy(&copy, NULL, NULL);
    nmo_arena_destroy(copy_arena);
    nmo_arena_destroy(source_arena);
}

TEST(chunk_id_remap, attributemanager_failures_keep_state_and_target_chunk_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, 0);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(truncated, 0x52u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(truncated, "Category"));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated, 17));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(truncated, "Attribute"));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated, 0x11111111u));
    nmo_chunk_close(truncated);

    nmo_attributemanager_state_t state = {0};
    nmo_attribute_category_t old_category = {
        .present = true,
        .name = "Old category",
        .flags = 71,
    };
    nmo_attribute_descriptor_t old_attribute = {
        .present = true,
        .name = "Old attribute",
        .category_index = 0,
        .compatible_class_id = NMO_CID_BEOBJECT,
        .flags = 72,
    };
    state.category_count = 1;
    state.categories = &old_category;
    state.attribute_count = 1;
    state.attributes = &old_attribute;

    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_attributemanager_deserialize(
        &state, truncated, NULL, &deserialize_context));
    ASSERT_EQ(&old_category, state.categories);
    ASSERT_EQ(&old_attribute, state.attributes);
    ASSERT_EQ(1u, state.category_count);
    ASSERT_EQ(1u, state.attribute_count);
    ASSERT_EQ(71u, state.categories[0].flags);
    ASSERT_EQ(72u, state.attributes[0].flags);

    nmo_chunk_t *impossible_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(impossible_count);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(impossible_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        impossible_count, 0x52u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(impossible_count, 10000));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(impossible_count, 100000));
    nmo_chunk_close(impossible_count);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_attributemanager_deserialize(
        &state, impossible_count, NULL, &deserialize_context));
    ASSERT_EQ(&old_category, state.categories);
    ASSERT_EQ(&old_attribute, state.attributes);

    nmo_chunk_t *trailing_payload = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing_payload);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing_payload));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing_payload, 0x52u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(trailing_payload, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(trailing_payload, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        trailing_payload, 0x12345678u));
    nmo_chunk_close(trailing_payload);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_attributemanager_deserialize(
        &state, trailing_payload, NULL, &deserialize_context));
    ASSERT_EQ(&old_category, state.categories);
    ASSERT_EQ(&old_attribute, state.attributes);

    nmo_chunk_t *cross_section_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_count);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_count, 0x52u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_count, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_count, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_count, 0x7F123456u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_count, 0));
    nmo_chunk_close(cross_section_count);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_attributemanager_deserialize(
        &state, cross_section_count, NULL, &deserialize_context));
    nmo_chunk_parser_state_t *parser =
        (nmo_chunk_parser_state_t *)cross_section_count->parser_state;
    ASSERT_NOT_NULL(parser);
    ASSERT_EQ(parser->prev_identifier_pos + 4u, parser->current_pos);
    ASSERT_EQ(&old_category, state.categories);
    ASSERT_EQ(&old_attribute, state.attributes);

    nmo_chunk_t *cross_section_string = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_string);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_string));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_string, 0x52u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_string, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_string, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_string, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_string, 8u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_string, 0x44434241u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_string, 17u));
    nmo_chunk_close(cross_section_string);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_attributemanager_deserialize(
        &state, cross_section_string, NULL, &deserialize_context));
    ASSERT_EQ(&old_category, state.categories);
    ASSERT_EQ(&old_attribute, state.attributes);

    nmo_chunk_t *missing_name = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_name);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_name));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(missing_name, 0x52u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(missing_name, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(missing_name, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(missing_name, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(missing_name, NULL));
    nmo_chunk_close(missing_name);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED,
              nmo_attributemanager_deserialize(
                  &state, missing_name, NULL, &deserialize_context));
    ASSERT_EQ(&old_category, state.categories);
    ASSERT_EQ(&old_attribute, state.attributes);

    nmo_attributemanager_state_t invalid = {
        .category_count = 1,
        .categories = &old_category,
        .attribute_count = 1,
        .attributes = NULL,
    };
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_NE(NMO_OK, nmo_attributemanager_serialize(
        &invalid, target, NULL, NULL));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    const uint32_t large_category_count = 10001u;
    const uint32_t large_attribute_count = 100001u;
    nmo_attribute_category_t *large_categories = nmo_arena_alloc(
        arena, (size_t)large_category_count * sizeof(*large_categories),
        _Alignof(nmo_attribute_category_t));
    nmo_attribute_descriptor_t *large_attributes = nmo_arena_alloc(
        arena, (size_t)large_attribute_count * sizeof(*large_attributes),
        _Alignof(nmo_attribute_descriptor_t));
    ASSERT_NOT_NULL(large_categories);
    ASSERT_NOT_NULL(large_attributes);
    memset(large_categories, 0,
           (size_t)large_category_count * sizeof(*large_categories));
    memset(large_attributes, 0,
           (size_t)large_attribute_count * sizeof(*large_attributes));
    nmo_attributemanager_state_t large = {
        .category_count = large_category_count,
        .categories = large_categories,
        .attribute_count = large_attribute_count,
        .attributes = large_attributes,
    };
    ASSERT_EQ(NMO_OK, nmo_attributemanager_vtable.validate(
        &large, NULL, NULL));
    nmo_chunk_t *large_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(large_chunk);
    ASSERT_EQ(NMO_OK, nmo_attributemanager_serialize(
        &large, large_chunk, NULL, NULL));
    nmo_chunk_close(large_chunk);
    nmo_attributemanager_state_t large_loaded = {0};
    ASSERT_EQ(NMO_OK, nmo_attributemanager_deserialize(
        &large_loaded, large_chunk, NULL, &deserialize_context));
    ASSERT_EQ(large_category_count, large_loaded.category_count);
    ASSERT_EQ(large_attribute_count, large_loaded.attribute_count);

    nmo_attributemanager_state_t oversized = {
        .category_count = (uint32_t)INT32_MAX + 1u,
        .categories = &old_category,
    };
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED,
              nmo_attributemanager_vtable.validate(
                  &oversized, NULL, NULL));
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED,
              nmo_attributemanager_serialize(
                  &oversized, target, NULL, NULL));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, attributemanager_copy_preserves_record_content) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);

    nmo_attribute_category_t categories[] = {
        {.name = "Gameplay", .flags = 17, .present = true},
        {.name = NULL, .flags = 0, .present = false},
    };
    nmo_attribute_descriptor_t attributes[] = {
        {
            .name = "Active",
            .parameter_type_guid = CKPGUID_BOOL,
            .category_index = 0,
            .compatible_class_id = NMO_CID_BEOBJECT,
            .flags = 23,
            .present = true,
        },
    };
    nmo_attributemanager_state_t source = {
        .category_count = 2,
        .categories = categories,
        .attribute_count = 1,
        .attributes = attributes,
    };
    nmo_attribute_category_t old_category = {
        .name = "Old",
        .present = true,
    };
    nmo_attributemanager_state_t copy = {
        .category_count = 1,
        .categories = &old_category,
    };
    nmo_type_descriptor_t type = {
        .size = sizeof(nmo_attributemanager_state_t),
    };

    ASSERT_EQ(NMO_OK, nmo_attributemanager_vtable.copy(
        &source, &copy, &type, arena));
    ASSERT_NE(source.categories, copy.categories);
    ASSERT_NE(source.attributes, copy.attributes);
    ASSERT_NE(source.categories[0].name, copy.categories[0].name);
    ASSERT_NE(source.attributes[0].name, copy.attributes[0].name);
    ASSERT_TRUE(nmo_attributemanager_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_attributemanager_vtable.hash(&source),
              nmo_attributemanager_vtable.hash(&copy));
    ASSERT_EQ(NMO_OK, nmo_attributemanager_vtable.validate(
        &copy, &type, NULL));

    ((char *)copy.attributes[0].name)[0] = 'X';
    ASSERT_STR_EQ("Active", source.attributes[0].name);
    ASSERT_FALSE(nmo_attributemanager_vtable.equals(&source, &copy));

    nmo_attribute_descriptor_t invalid_attribute = {
        .name = NULL,
        .present = true,
    };
    nmo_attributemanager_state_t invalid = {
        .attribute_count = 1,
        .attributes = &invalid_attribute,
    };
    nmo_attribute_category_t *published_categories = copy.categories;
    nmo_attribute_descriptor_t *published_attributes = copy.attributes;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED,
              nmo_attributemanager_vtable.copy(
                  &invalid, &copy, &type, arena));
    ASSERT_EQ(published_categories, copy.categories);
    ASSERT_EQ(published_attributes, copy.attributes);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED,
              nmo_attributemanager_vtable.validate(
                  &invalid, &type, NULL));

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, messagemanager_failures_keep_state_and_target_chunk_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, 0);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(truncated, 0x53u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(truncated, "First"));
    nmo_chunk_close(truncated);

    const char *old_names[] = {"Old"};
    nmo_messagemanager_state_t state = {
        .message_type_count = 1,
        .message_type_names = old_names,
    };
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_messagemanager_deserialize(
        &state, truncated, NULL, &deserialize_context));
    ASSERT_EQ(old_names, state.message_type_names);
    ASSERT_EQ(1u, state.message_type_count);
    ASSERT_STR_EQ("Old", state.message_type_names[0]);

    nmo_chunk_t *impossible_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(impossible_count);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(impossible_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        impossible_count, 0x53u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(impossible_count, 10000));
    nmo_chunk_close(impossible_count);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_messagemanager_deserialize(
        &state, impossible_count, NULL, &deserialize_context));
    ASSERT_EQ(old_names, state.message_type_names);
    ASSERT_EQ(1u, state.message_type_count);

    nmo_chunk_t *trailing_payload = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing_payload);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing_payload));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing_payload, 0x53u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(trailing_payload, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        trailing_payload, 0x12345678u));
    nmo_chunk_close(trailing_payload);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_messagemanager_deserialize(
        &state, trailing_payload, NULL, &deserialize_context));
    ASSERT_EQ(old_names, state.message_type_names);
    ASSERT_EQ(1u, state.message_type_count);

    nmo_chunk_t *cross_section_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_count);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_count, 0x53u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_count, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_count, 0x7F123456u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_count, 0));
    nmo_chunk_close(cross_section_count);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_messagemanager_deserialize(
        &state, cross_section_count, NULL, &deserialize_context));
    nmo_chunk_parser_state_t *parser =
        (nmo_chunk_parser_state_t *)cross_section_count->parser_state;
    ASSERT_NOT_NULL(parser);
    ASSERT_EQ(parser->prev_identifier_pos + 3u, parser->current_pos);
    ASSERT_EQ(old_names, state.message_type_names);
    ASSERT_EQ(1u, state.message_type_count);

    nmo_chunk_t *cross_section_string = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_string);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_string));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_string, 0x53u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_string, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_string, 8u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_string, 0x44434241u));
    nmo_chunk_close(cross_section_string);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_messagemanager_deserialize(
        &state, cross_section_string, NULL, &deserialize_context));
    ASSERT_EQ(old_names, state.message_type_names);
    ASSERT_EQ(1u, state.message_type_count);

    nmo_messagemanager_state_t invalid = {
        .message_type_count = 1,
        .message_type_names = NULL,
    };
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_NE(NMO_OK, nmo_messagemanager_serialize(
        &invalid, target, NULL, NULL));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    const uint32_t large_count = 10001u;
    const char **large_names = nmo_arena_alloc(
        arena, (size_t)large_count * sizeof(*large_names),
        _Alignof(char *));
    ASSERT_NOT_NULL(large_names);
    for (uint32_t i = 0; i < large_count; ++i) {
        large_names[i] = "";
    }
    nmo_messagemanager_state_t large = {
        .message_type_count = large_count,
        .message_type_names = large_names,
    };
    ASSERT_EQ(NMO_OK, nmo_messagemanager_vtable.validate(
        &large, NULL, NULL));
    nmo_chunk_t *large_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(large_chunk);
    ASSERT_EQ(NMO_OK, nmo_messagemanager_serialize(
        &large, large_chunk, NULL, NULL));
    nmo_chunk_close(large_chunk);
    nmo_messagemanager_state_t large_loaded = {0};
    ASSERT_EQ(NMO_OK, nmo_messagemanager_deserialize(
        &large_loaded, large_chunk, NULL, &deserialize_context));
    ASSERT_EQ(large_count, large_loaded.message_type_count);

    nmo_messagemanager_state_t oversized = {
        .message_type_count = (uint32_t)INT32_MAX + 1u,
        .message_type_names = old_names,
    };
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED,
              nmo_messagemanager_vtable.validate(
                  &oversized, NULL, NULL));
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED,
              nmo_messagemanager_serialize(
                  &oversized, target, NULL, NULL));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, messagemanager_copy_preserves_string_content) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);

    const char *names[] = {"OnClick", "", "CustomMessage"};
    nmo_messagemanager_state_t source = {
        .message_type_count = 3,
        .message_type_names = names,
    };
    const char *old_copy_names[] = {"Old"};
    nmo_messagemanager_state_t copy = {
        .message_type_count = 1,
        .message_type_names = old_copy_names,
    };
    nmo_type_descriptor_t type = {
        .size = sizeof(nmo_messagemanager_state_t),
    };

    ASSERT_EQ(NMO_OK, nmo_messagemanager_vtable.copy(
        &source, &copy, &type, arena));
    ASSERT_NE(source.message_type_names, copy.message_type_names);
    ASSERT_NE(source.message_type_names[0], copy.message_type_names[0]);
    ASSERT_NE(source.message_type_names[2], copy.message_type_names[2]);
    ASSERT_TRUE(nmo_messagemanager_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_messagemanager_vtable.hash(&source),
              nmo_messagemanager_vtable.hash(&copy));
    ASSERT_EQ(NMO_OK, nmo_messagemanager_vtable.validate(
        &copy, &type, NULL));

    ((char *)copy.message_type_names[0])[0] = 'X';
    ASSERT_STR_EQ("OnClick", source.message_type_names[0]);
    ASSERT_FALSE(nmo_messagemanager_vtable.equals(&source, &copy));

    const char *invalid_names[] = {NULL};
    nmo_messagemanager_state_t invalid = {
        .message_type_count = 1,
        .message_type_names = invalid_names,
    };
    /* The engine writes a message type that is not in use as a null name. */
    ASSERT_EQ(NMO_OK, nmo_messagemanager_vtable.copy(
        &invalid, &copy, &type, arena));
    ASSERT_EQ(1u, copy.message_type_count);
    ASSERT_NULL(copy.message_type_names[0]);
    ASSERT_EQ(NMO_OK, nmo_messagemanager_vtable.validate(
        &invalid, &type, NULL));

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, interfaceobjectmanager_chunk_count_stays_in_section) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, 0);

    nmo_chunk_t *cross_section_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_count);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_count, 0x01234567u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_count, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_count, 0x87654321u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        cross_section_count, NMO_GUID_NULL));
    nmo_chunk_close(cross_section_count);

    nmo_interfaceobjectmanager_state_t state;
    ASSERT_EQ(NMO_OK, nmo_interfaceobjectmanager_vtable.create(
        &state, NULL, NULL));
    nmo_chunk_t *old_chunk = cross_section_count;
    const nmo_guid_t old_guid = {0x12345678u, 0x90ABCDEFu};
    state.chunk_count = 1;
    state.chunks = &old_chunk;
    state.has_chunks_chunk = 1;
    state.guid = old_guid;
    state.has_guid_chunk = 1;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK,
        nmo_interfaceobjectmanager_deserialize(
            &state, cross_section_count, NULL, &deserialize_context));
    nmo_chunk_parser_state_t *parser =
        (nmo_chunk_parser_state_t *)cross_section_count->parser_state;
    ASSERT_NOT_NULL(parser);
    ASSERT_EQ(parser->prev_identifier_pos + 3u, parser->current_pos);
    ASSERT_EQ(1, state.chunk_count);
    ASSERT_EQ(&old_chunk, state.chunks);
    ASSERT_EQ(1u, state.has_chunks_chunk);
    ASSERT_TRUE(nmo_guid_equals(state.guid, old_guid));
    ASSERT_EQ(1u, state.has_guid_chunk);

    nmo_chunk_t *missing_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_count);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_count, 0x01234567u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(missing_count, 0));
    nmo_chunk_close(missing_count);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK,
        nmo_interfaceobjectmanager_deserialize(
            &state, missing_count, NULL, &deserialize_context));
    ASSERT_EQ(1, state.chunk_count);
    ASSERT_EQ(&old_chunk, state.chunks);
    ASSERT_EQ(1u, state.has_chunks_chunk);
    ASSERT_TRUE(nmo_guid_equals(state.guid, old_guid));
    ASSERT_EQ(1u, state.has_guid_chunk);

    nmo_chunk_t *missing_guid = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_guid);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_guid));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_guid, 0x87654321u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_guid, 0x55667788u));
    nmo_chunk_close(missing_guid);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK,
        nmo_interfaceobjectmanager_deserialize(
            &state, missing_guid, NULL, &deserialize_context));
    ASSERT_EQ(1, state.chunk_count);
    ASSERT_EQ(&old_chunk, state.chunks);
    ASSERT_EQ(1u, state.has_chunks_chunk);
    ASSERT_TRUE(nmo_guid_equals(state.guid, old_guid));
    ASSERT_EQ(1u, state.has_guid_chunk);

    nmo_chunk_t *trailing_chunks = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing_chunks);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing_chunks));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing_chunks, 0x01234567u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(trailing_chunks, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing_chunks, 0x12345678u));
    nmo_chunk_close(trailing_chunks);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT,
        nmo_interfaceobjectmanager_deserialize(
            &state, trailing_chunks, NULL, &deserialize_context));
    ASSERT_EQ(1, state.chunk_count);
    ASSERT_EQ(&old_chunk, state.chunks);
    ASSERT_EQ(1u, state.has_chunks_chunk);
    ASSERT_TRUE(nmo_guid_equals(state.guid, old_guid));
    ASSERT_EQ(1u, state.has_guid_chunk);

    nmo_chunk_t *trailing_guid = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing_guid);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing_guid));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing_guid, 0x87654321u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(trailing_guid, NMO_GUID_NULL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing_guid, 0x12345678u));
    nmo_chunk_close(trailing_guid);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT,
        nmo_interfaceobjectmanager_deserialize(
            &state, trailing_guid, NULL, &deserialize_context));
    ASSERT_EQ(1, state.chunk_count);
    ASSERT_EQ(&old_chunk, state.chunks);
    ASSERT_EQ(1u, state.has_chunks_chunk);
    ASSERT_TRUE(nmo_guid_equals(state.guid, old_guid));
    ASSERT_EQ(1u, state.has_guid_chunk);

    fail_after_allocator_state_t allocator_state = {
        .allocation_count = 0,
        .allowed_allocations = 2,
    };
    nmo_allocator_t failing_allocator = nmo_allocator_custom(
        fail_after_alloc, fail_after_free, &allocator_state);
    nmo_arena_t *copy_arena = nmo_arena_create(&failing_allocator, 1);
    ASSERT_NOT_NULL(copy_arena);
    nmo_chunk_t *preserved_chunk = cross_section_count;
    nmo_interfaceobjectmanager_state_t copy_target;
    ASSERT_EQ(NMO_OK, nmo_interfaceobjectmanager_vtable.create(
        &copy_target, NULL, NULL));
    copy_target.base.visibility_flags = 0x12345678u;
    copy_target.chunk_count = 1;
    copy_target.chunks = &preserved_chunk;
    copy_target.has_chunks_chunk = 1;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_interfaceobjectmanager_vtable.copy(
        &state, &copy_target, NULL, copy_arena));
    ASSERT_EQ(0x12345678u, copy_target.base.visibility_flags);
    ASSERT_EQ(1, copy_target.chunk_count);
    ASSERT_EQ(&preserved_chunk, copy_target.chunks);
    ASSERT_EQ(cross_section_count, copy_target.chunks[0]);

    nmo_interfaceobjectmanager_vtable.destroy(&copy_target, NULL, NULL);
    nmo_arena_destroy(copy_arena);
    nmo_interfaceobjectmanager_vtable.destroy(&state, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, dataarray_cell_refs_round_trip_raw_ids);
    REGISTER_TEST(chunk_id_remap, dataarray_parameter_cells_require_parameter_class);
    REGISTER_TEST(chunk_id_remap, dataarray_legacy_members_match_storage_mode);
    REGISTER_TEST(chunk_id_remap, dataarray_preserves_large_dimensions);
    REGISTER_TEST(chunk_id_remap, dataarray_refuses_unbounded_rows_without_columns);
    REGISTER_TEST(chunk_id_remap, dataarray_failures_keep_state_and_target_chunk_atomic);
    REGISTER_TEST(chunk_id_remap, dataarray_copy_preserves_typed_cell_content);
    REGISTER_TEST(chunk_id_remap, attributemanager_failures_keep_state_and_target_chunk_atomic);
    REGISTER_TEST(chunk_id_remap, attributemanager_copy_preserves_record_content);
    REGISTER_TEST(chunk_id_remap, messagemanager_failures_keep_state_and_target_chunk_atomic);
    REGISTER_TEST(chunk_id_remap, messagemanager_copy_preserves_string_content);
    REGISTER_TEST(chunk_id_remap, interfaceobjectmanager_chunk_count_stays_in_section);
TEST_MAIN_END()

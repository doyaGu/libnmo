#include "schema_test_helpers.h"

TEST(chunk_id_remap, curvepoint_unresolved_curve_round_trips_raw_id) {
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

    nmo_curvepoint_state_t source;
    ASSERT_EQ(NMO_OK, nmo_curvepoint_vtable.create(&source, NULL, NULL));
    source.curve = nmo_ref_from_raw(611);

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_CURVEPOINT;
    first->chunk_version = NMO_CHUNK_VERSION4;
    first->data_version = 7;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first, &write_context);
    ASSERT_EQ(NMO_OK, nmo_curvepoint_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    nmo_chunk_set_file_context(first, &read_context);

    nmo_curvepoint_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_curvepoint_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_curvepoint_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_EQ(611u, loaded.curve.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.curve.state);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_CURVEPOINT;
    second->chunk_version = NMO_CHUNK_VERSION4;
    second->data_version = 7;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_curvepoint_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_curvepoint_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_curvepoint_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_curvepoint_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    ASSERT_EQ(611u, reloaded.curve.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded.curve.state);

    nmo_ref_t inherited_script = nmo_ref_from_raw(612);
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &reloaded.base.base.base.scripts, &inherited_script));
    nmo_curvepoint_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_curvepoint_vtable.create(
        &copied, NULL, NULL));
    nmo_type_descriptor_t curvepoint_type = {
        .size = sizeof(nmo_curvepoint_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_curvepoint_vtable.copy(
        &reloaded, &copied, &curvepoint_type, arena));
    ASSERT_EQ(611u, copied.curve.raw_id);
    ASSERT_NE(reloaded.base.base.base.scripts.data,
              copied.base.base.base.scripts.data);
    ASSERT_EQ(612u, NMO_ARRAY_DATA(
        nmo_ref_t, &copied.base.base.base.scripts)[0].raw_id);

    nmo_curvepoint_state_t copy_failed;
    ASSERT_EQ(NMO_OK, nmo_curvepoint_vtable.create(
        &copy_failed, NULL, NULL));
    copy_failed.curve = nmo_ref_from_raw(613);
    copy_failed.tangent_mode = 77;
    nmo_allocator_t script_allocator =
        reloaded.base.base.base.scripts.allocator;
    reloaded.base.base.base.scripts.allocator = nmo_allocator_custom(
        beobject_fail_alloc, beobject_fail_free, NULL);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_curvepoint_vtable.copy(
        &reloaded, &copy_failed, &curvepoint_type, arena));
    reloaded.base.base.base.scripts.allocator = script_allocator;
    ASSERT_EQ(613u, copy_failed.curve.raw_id);
    ASSERT_EQ(77, copy_failed.tangent_mode);

    nmo_curvepoint_vtable.destroy(&source, NULL, NULL);
    nmo_curvepoint_vtable.destroy(&loaded, NULL, NULL);
    nmo_curvepoint_vtable.destroy(&reloaded, NULL, NULL);
    nmo_curvepoint_vtable.destroy(&copied, NULL, NULL);
    nmo_curvepoint_vtable.destroy(&copy_failed, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, curvepoint_layout_follows_data_version) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_curvepoint_state_t source;
    ASSERT_EQ(NMO_OK, nmo_curvepoint_vtable.create(&source, NULL, NULL));
    source.curve = nmo_ref_from_raw(721);
    source.tangent_mode = 1;
    source.tension = 0.1f;
    source.continuity = 0.2f;
    source.bias = 0.3f;
    source.tangent_in = (nmo_vector_t){1.0f, 2.0f, 3.0f};
    source.tangent_out = (nmo_vector_t){4.0f, 5.0f, 6.0f};
    source.base.world_matrix[12] = 7.0f;
    source.base.world_matrix[13] = 8.0f;
    source.base.world_matrix[14] = 9.0f;

    nmo_chunk_t *legacy = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy);
    legacy->class_id = NMO_CID_CURVEPOINT;
    legacy->data_version = 4;
    legacy->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_curvepoint_serialize(
        &source, legacy, NULL, &serialize_context));
    nmo_chunk_close(legacy);

    size_t section_dwords = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        legacy, CK_STATESAVE_CURVEPOINTDEFAULTDATA, &section_dwords));
    ASSERT_EQ(6u, section_dwords);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        legacy, CK_STATESAVE_CURVEPOINTTCB, &section_dwords));
    ASSERT_EQ(3u, section_dwords);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        legacy, CK_STATESAVE_CURVEPOINTTANGENTS, &section_dwords));
    ASSERT_EQ(6u, section_dwords);

    nmo_curvepoint_state_t legacy_loaded;
    ASSERT_EQ(NMO_OK, nmo_curvepoint_vtable.create(
        &legacy_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_curvepoint_deserialize(
        &legacy_loaded, legacy, NULL, &deserialize_context));
    ASSERT_FALSE(legacy_loaded.defaultdata_is_modern);
    ASSERT_TRUE(legacy_loaded.has_legacy_position);
    /* The legacy position is the position the point is written with; Load
     * applies it on top of the entity matrix, which is kept as read. */
    ASSERT_FLOAT_EQ(7.0f, legacy_loaded.legacy_position.x, 0.0001f);
    ASSERT_FLOAT_EQ(9.0f, legacy_loaded.legacy_position.z, 0.0001f);
    nmo_vector_t effective;
    nmo_curvepoint_get_position(&legacy_loaded, &effective);
    ASSERT_FLOAT_EQ(8.0f, effective.y, 0.0001f);
    ASSERT_TRUE(legacy_loaded.has_tcb_chunk);
    ASSERT_TRUE(legacy_loaded.has_tangents_chunk);
    ASSERT_FLOAT_EQ(source.tension, legacy_loaded.tension, 0.0001f);
    ASSERT_FLOAT_EQ(source.continuity, legacy_loaded.continuity, 0.0001f);
    ASSERT_FLOAT_EQ(source.bias, legacy_loaded.bias, 0.0001f);
    ASSERT_FLOAT_EQ(source.tangent_in.y,
                    legacy_loaded.tangent_in.y, 0.0001f);
    ASSERT_FLOAT_EQ(source.tangent_out.z,
                    legacy_loaded.tangent_out.z, 0.0001f);

    nmo_chunk_t *modern = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(modern);
    modern->class_id = NMO_CID_CURVEPOINT;
    modern->data_version = 7;
    modern->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(modern));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(modern, 0xABCD1234u));
    nmo_chunk_close(modern);

    ASSERT_EQ(NMO_OK, nmo_curvepoint_serialize(
        &legacy_loaded, modern, NULL, &serialize_context));
    nmo_chunk_close(modern);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        modern, CK_STATESAVE_CURVEPOINTDEFAULTDATA, &section_dwords));
    ASSERT_EQ(12u, section_dwords);

    nmo_curvepoint_state_t modern_loaded;
    ASSERT_EQ(NMO_OK, nmo_curvepoint_vtable.create(
        &modern_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_curvepoint_deserialize(
        &modern_loaded, modern, NULL, &deserialize_context));
    ASSERT_TRUE(modern_loaded.defaultdata_is_modern);
    ASSERT_FALSE(modern_loaded.has_legacy_position);
    ASSERT_EQ(721u, modern_loaded.curve.raw_id);
    ASSERT_FLOAT_EQ(source.tension, modern_loaded.tension, 0.0001f);
    ASSERT_FLOAT_EQ(source.tangent_in.x,
                    modern_loaded.tangent_in.x, 0.0001f);
    ASSERT_FLOAT_EQ(source.tangent_out.y,
                    modern_loaded.tangent_out.y, 0.0001f);

    nmo_curvepoint_vtable.destroy(&source, NULL, NULL);
    nmo_curvepoint_vtable.destroy(&legacy_loaded, NULL, NULL);
    nmo_curvepoint_vtable.destroy(&modern_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, curve_without_its_sections_keeps_the_constructor_values) {
    /* RCKCurve::Load assigns the step count and the open flag only from a
     * section that is there; the constructor makes the curve open, 100 steps. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_CURVE;
    chunk->data_version = 7;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    nmo_chunk_close(chunk);

    nmo_curve_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_curve_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_curve_deserialize(&loaded, chunk, NULL, &deserialize_context));
    ASSERT_EQ(100, loaded.step_count);
    ASSERT_TRUE(loaded.opened != 0);
    nmo_curve_vtable.destroy(&loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, curvepoint_fields_stay_in_identifier_sections) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_curvepoint_state_t state;
    ASSERT_EQ(NMO_OK, nmo_curvepoint_vtable.create(&state, NULL, NULL));
    state.curve = nmo_ref_from_raw(613);
    state.tension = 12.5f;

    const struct {
        uint32_t identifier;
        uint32_t data_version;
        size_t required_dwords;
    } cases[] = {
        {CK_STATESAVE_CURVEPOINTDEFAULTDATA, 7, 12},
        {CK_STATESAVE_CURVEPOINTDEFAULTDATA, 4, 6},
        {CK_STATESAVE_CURVEPOINTTCB, 4, 3},
        {CK_STATESAVE_CURVEPOINTCURVEPOS, 4, 3},
        {CK_STATESAVE_CURVEPOINTTANGENTS, 4, 6},
        {CK_STATESAVE_CURVEPOINTTCB, 7, 3},
        {CK_STATESAVE_CURVEPOINTCURVEPOS, 7, 3},
        {CK_STATESAVE_CURVEPOINTTANGENTS, 7, 6},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        chunk->data_version = cases[i].data_version;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            chunk, cases[i].identifier));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0));
        for (size_t j = 2; j < cases[i].required_dwords; ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0));
        }
        nmo_chunk_close(chunk);
        ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_curvepoint_deserialize(
            &state, chunk, NULL, &deserialize_context));
        ASSERT_EQ(613u, state.curve.raw_id);
        ASSERT_EQ(12.5f, state.tension);

        nmo_chunk_t *trailing = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(trailing);
        trailing->data_version = cases[i].data_version;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            trailing, cases[i].identifier));
        for (size_t j = 0; j < cases[i].required_dwords; ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0u));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0x12345678u));
        nmo_chunk_close(trailing);
        {
            /* Load reads the fields of the section and ignores the rest. */
            nmo_curvepoint_state_t extra_11;
            ASSERT_EQ(NMO_OK, nmo_curvepoint_vtable.create(&extra_11, NULL, NULL));
            ASSERT_EQ(NMO_OK, nmo_curvepoint_deserialize(&extra_11, trailing, NULL, &deserialize_context));
            nmo_curvepoint_vtable.destroy(&extra_11, NULL, NULL);
        }
        ASSERT_EQ(613u, state.curve.raw_id);
        ASSERT_EQ(12.5f, state.tension);
    }

    nmo_curvepoint_vtable.destroy(&state, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, curve_staging_initializes_inherited_arrays) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *curve_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(curve_chunk);
    curve_chunk->class_id = NMO_CID_CURVE;
    curve_chunk->chunk_version = NMO_CHUNK_VERSION4;
    curve_chunk->data_version = 7;
    curve_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(curve_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        curve_chunk, CK_STATESAVE_SCRIPTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(curve_chunk, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_item(curve_chunk, 951));
    nmo_chunk_close(curve_chunk);

    nmo_curve_state_t curve;
    ASSERT_EQ(NMO_OK, nmo_curve_vtable.create(&curve, NULL, NULL));
    nmo_ref_t old_curve_script = nmo_ref_from_raw(952);
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &curve.base.base.base.scripts, &old_curve_script));
    ASSERT_EQ(NMO_OK, nmo_curve_deserialize(
        &curve, curve_chunk, NULL, &deserialize_context));
    ASSERT_EQ(1u, curve.base.base.base.scripts.count);
    ASSERT_EQ(sizeof(nmo_ref_t), curve.base.base.base.scripts.element_size);
    const nmo_ref_t *curve_scripts = NMO_ARRAY_DATA(
        nmo_ref_t, &curve.base.base.base.scripts);
    ASSERT_NOT_NULL(curve_scripts);
    ASSERT_EQ(951u, curve_scripts[0].raw_id);

    nmo_chunk_t *point_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(point_chunk);
    point_chunk->class_id = NMO_CID_CURVEPOINT;
    point_chunk->chunk_version = NMO_CHUNK_VERSION4;
    point_chunk->data_version = 7;
    point_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(point_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        point_chunk, CK_STATESAVE_SCRIPTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(point_chunk, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_item(point_chunk, 953));
    nmo_chunk_close(point_chunk);

    nmo_curvepoint_state_t point;
    ASSERT_EQ(NMO_OK, nmo_curvepoint_vtable.create(&point, NULL, NULL));
    nmo_ref_t old_point_script = nmo_ref_from_raw(954);
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &point.base.base.base.scripts, &old_point_script));
    ASSERT_EQ(NMO_OK, nmo_curvepoint_deserialize(
        &point, point_chunk, NULL, &deserialize_context));
    ASSERT_EQ(1u, point.base.base.base.scripts.count);
    ASSERT_EQ(sizeof(nmo_ref_t), point.base.base.base.scripts.element_size);
    const nmo_ref_t *point_scripts = NMO_ARRAY_DATA(
        nmo_ref_t, &point.base.base.base.scripts);
    ASSERT_NOT_NULL(point_scripts);
    ASSERT_EQ(953u, point_scripts[0].raw_id);

    nmo_curve_vtable.destroy(&curve, NULL, NULL);
    nmo_curvepoint_vtable.destroy(&point, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, curve_layout_follows_data_version) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, UINT32_MAX);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_curve_state_t source;
    ASSERT_EQ(NMO_OK, nmo_curve_vtable.create(&source, NULL, NULL));
    nmo_ref_t point = nmo_ref_from_raw(751);
    source.control_point_count = 1;
    source.control_point_ids = &point;
    source.fitting_coeff = 1.5f;
    source.step_count = 42;
    source.opened = 0;

    nmo_chunk_t *legacy = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy);
    legacy->class_id = NMO_CID_CURVE;
    legacy->data_version = 4;
    legacy->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_curve_serialize(
        &source, legacy, NULL, &serialize_context));
    nmo_chunk_close(legacy);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        legacy, CK_STATESAVE_CURVEONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        legacy, CK_STATESAVE_CURVECONTROLPOINT));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        legacy, CK_STATESAVE_CURVEFITCOEFF));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        legacy, CK_STATESAVE_CURVESTEPS));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        legacy, CK_STATESAVE_CURVEOPEN));

    nmo_curve_state_t legacy_loaded;
    ASSERT_EQ(NMO_OK, nmo_curve_vtable.create(
        &legacy_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_curve_deserialize(
        &legacy_loaded, legacy, NULL, &deserialize_context));
    ASSERT_EQ(1u, legacy_loaded.control_point_count);
    ASSERT_EQ(751u, legacy_loaded.control_point_ids[0].raw_id);
    ASSERT_EQ(1.5f, legacy_loaded.fitting_coeff);
    ASSERT_EQ(42u, legacy_loaded.step_count);
    ASSERT_EQ(0u, legacy_loaded.opened);

    nmo_chunk_t *modern = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(modern);
    modern->class_id = NMO_CID_CURVE;
    modern->data_version = 7;
    modern->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_curve_serialize(
        &legacy_loaded, modern, NULL, &serialize_context));
    nmo_chunk_close(modern);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        modern, CK_STATESAVE_CURVEONLY));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        modern, CK_STATESAVE_CURVECONTROLPOINT));

    nmo_curve_state_t modern_loaded;
    ASSERT_EQ(NMO_OK, nmo_curve_vtable.create(
        &modern_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_curve_deserialize(
        &modern_loaded, modern, NULL, &deserialize_context));
    ASSERT_EQ(751u, modern_loaded.control_point_ids[0].raw_id);
    ASSERT_EQ(1.5f, modern_loaded.fitting_coeff);
    ASSERT_EQ(42u, modern_loaded.step_count);
    ASSERT_EQ(0u, modern_loaded.opened);

    nmo_curve_vtable.destroy(&source, NULL, NULL);
    nmo_curve_vtable.destroy(&legacy_loaded, NULL, NULL);
    nmo_curve_vtable.destroy(&modern_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, curve_refs_round_trip_and_failure_is_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    nmo_chunk_file_context_t read_context = {
        .file_to_runtime = file_to_runtime,
    };
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, UINT32_MAX);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *subchunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(subchunk);
    subchunk->chunk_version = NMO_CHUNK_VERSION4;
    subchunk->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(subchunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(subchunk, 0x13572468u));
    nmo_chunk_close(subchunk);

    nmo_ref_t control_points[] = {
        nmo_ref_from_raw(961), nmo_ref_from_raw(962),
    };
    nmo_curve_point_subchunk_t saved_point = {
        .ref = nmo_ref_from_raw(971),
        .chunk = subchunk,
    };
    nmo_curve_state_t source;
    ASSERT_EQ(NMO_OK, nmo_curve_vtable.create(&source, NULL, NULL));
    source.control_point_count = 2;
    source.control_point_ids = control_points;
    source.has_savepoints_chunk = 1;
    source.savepoints_in_file = 1;
    source.sub_point_count = 1;
    source.sub_points = &saved_point;

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_CURVE;
    first->chunk_version = NMO_CHUNK_VERSION4;
    first->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_curve_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    nmo_chunk_set_file_context(first, &read_context);

    nmo_curve_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_curve_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_curve_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_EQ(2u, loaded.control_point_count);
    ASSERT_EQ(961u, loaded.control_point_ids[0].raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.control_point_ids[0].state);
    ASSERT_EQ(962u, loaded.control_point_ids[1].raw_id);
    ASSERT_TRUE(loaded.savepoints_in_file);
    ASSERT_EQ(1u, loaded.sub_point_count);
    ASSERT_EQ(971u, loaded.sub_points[0].ref.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.sub_points[0].ref.state);
    ASSERT_NOT_NULL(loaded.sub_points[0].chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(loaded.sub_points[0].chunk));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(
        loaded.sub_points[0].chunk, &marker));
    ASSERT_EQ(0x13572468u, marker);
    nmo_ref_t inherited_script = nmo_ref_from_raw(972);
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &loaded.base.base.base.scripts, &inherited_script));

    nmo_curve_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_curve_vtable.create(&copied, NULL, NULL));
    const nmo_type_descriptor_t curve_type = {
        .size = sizeof(nmo_curve_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_curve_vtable.copy(
        &loaded, &copied, &curve_type, arena));
    ASSERT_TRUE(copied.control_point_ids != loaded.control_point_ids);
    ASSERT_TRUE(copied.sub_points != loaded.sub_points);
    ASSERT_TRUE(copied.sub_points[0].chunk != loaded.sub_points[0].chunk);
    ASSERT_TRUE(copied.base.base.base.scripts.data !=
                loaded.base.base.base.scripts.data);
    ASSERT_EQ(1u, copied.base.base.base.scripts.count);
    const nmo_ref_t *copied_scripts = NMO_ARRAY_DATA(
        nmo_ref_t, &copied.base.base.base.scripts);
    ASSERT_EQ(972u, copied_scripts[0].raw_id);
    ASSERT_TRUE(nmo_curve_vtable.equals(&loaded, &copied));
    ASSERT_EQ(nmo_curve_vtable.hash(&loaded),
              nmo_curve_vtable.hash(&copied));

    fail_after_allocator_state_t allocator_state = {
        .allowed_allocations = 2,
    };
    nmo_allocator_t failing_allocator = nmo_allocator_custom(
        fail_after_alloc, fail_after_free, &allocator_state);
    nmo_arena_t *failing_arena = nmo_arena_create(
        &failing_allocator, 1);
    ASSERT_NOT_NULL(failing_arena);
    allocator_state.allowed_allocations = allocator_state.allocation_count;
    nmo_ref_t previous_control = nmo_ref_from_raw(991);
    nmo_curve_point_subchunk_t previous_saved = {
        .ref = nmo_ref_from_raw(992),
        .chunk = subchunk,
    };
    nmo_curve_state_t copy_failed;
    ASSERT_EQ(NMO_OK, nmo_curve_vtable.create(
        &copy_failed, NULL, NULL));
    copy_failed.base.entity_flags = 0x12345678u;
    copy_failed.control_point_count = 1;
    copy_failed.control_point_ids = &previous_control;
    copy_failed.sub_point_count = 1;
    copy_failed.sub_points = &previous_saved;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_curve_vtable.copy(
        &loaded, &copy_failed, &curve_type, failing_arena));
    ASSERT_EQ(0x12345678u, copy_failed.base.entity_flags);
    ASSERT_EQ(&previous_control, copy_failed.control_point_ids);
    ASSERT_EQ(991u, copy_failed.control_point_ids[0].raw_id);
    ASSERT_EQ(&previous_saved, copy_failed.sub_points);
    ASSERT_EQ(subchunk, copy_failed.sub_points[0].chunk);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_CURVE;
    second->chunk_version = NMO_CHUNK_VERSION4;
    second->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_curve_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_curve_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_curve_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_curve_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    ASSERT_EQ(2u, reloaded.control_point_count);
    ASSERT_EQ(961u, reloaded.control_point_ids[0].raw_id);
    ASSERT_EQ(962u, reloaded.control_point_ids[1].raw_id);
    ASSERT_TRUE(reloaded.savepoints_in_file);
    ASSERT_EQ(1u, reloaded.sub_point_count);
    ASSERT_EQ(971u, reloaded.sub_points[0].ref.raw_id);
    ASSERT_EQ(1u, reloaded.base.base.base.scripts.count);
    const nmo_ref_t *reloaded_scripts = NMO_ARRAY_DATA(
        nmo_ref_t, &reloaded.base.base.base.scripts);
    ASSERT_EQ(972u, reloaded_scripts[0].raw_id);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_CURVE;
    truncated->chunk_version = NMO_CHUNK_VERSION4;
    truncated->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_CURVEONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(truncated, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_item(truncated, 981));
    nmo_chunk_close(truncated);

    nmo_curve_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_curve_vtable.create(&failed, NULL, NULL));
    failed.control_point_count = 1;
    failed.control_point_ids = &previous_control;
    failed.has_savepoints_chunk = 1;
    failed.sub_point_count = 1;
    failed.sub_points = &previous_saved;
    ASSERT_NE(NMO_OK, nmo_curve_deserialize(
        &failed, truncated, NULL, &deserialize_context));
    ASSERT_EQ(1u, failed.control_point_count);
    ASSERT_EQ(&previous_control, failed.control_point_ids);
    ASSERT_EQ(991u, failed.control_point_ids[0].raw_id);
    ASSERT_EQ(1u, failed.sub_point_count);
    ASSERT_EQ(&previous_saved, failed.sub_points);
    ASSERT_EQ(992u, failed.sub_points[0].ref.raw_id);
    ASSERT_EQ(subchunk, failed.sub_points[0].chunk);

    nmo_curve_state_t bounded;
    ASSERT_EQ(NMO_OK, nmo_curve_vtable.create(&bounded, NULL, NULL));
    bounded.fitting_coeff = 12.5f;

    nmo_chunk_t *missing_curve_tail = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_curve_tail);
    missing_curve_tail->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_curve_tail));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_curve_tail, CK_STATESAVE_CURVEONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        missing_curve_tail, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(missing_curve_tail, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(missing_curve_tail, 0));
    nmo_chunk_close(missing_curve_tail);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_curve_deserialize(
        &bounded, missing_curve_tail, NULL, &deserialize_context));
    ASSERT_EQ(12.5f, bounded.fitting_coeff);

    nmo_chunk_t *missing_saved_point_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_saved_point_count);
    missing_saved_point_count->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_saved_point_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_saved_point_count, CK_STATESAVE_CURVESAVEPOINTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_saved_point_count, 0));
    nmo_chunk_close(missing_saved_point_count);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_curve_deserialize(
        &bounded, missing_saved_point_count, NULL, &deserialize_context));
    ASSERT_EQ(12.5f, bounded.fitting_coeff);

    const uint32_t legacy_scalar_sections[] = {
        CK_STATESAVE_CURVEFITCOEFF,
        CK_STATESAVE_CURVESTEPS,
        CK_STATESAVE_CURVEOPEN,
    };
    for (size_t i = 0;
         i < sizeof(legacy_scalar_sections) /
                 sizeof(legacy_scalar_sections[0]);
         ++i) {
        nmo_chunk_t *missing_scalar = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(missing_scalar);
        missing_scalar->data_version = 4;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_scalar));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            missing_scalar, legacy_scalar_sections[i]));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(missing_scalar, 0));
        nmo_chunk_close(missing_scalar);
        ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_curve_deserialize(
            &bounded, missing_scalar, NULL, &deserialize_context));
        ASSERT_EQ(12.5f, bounded.fitting_coeff);
    }

    nmo_chunk_t *missing_legacy_point_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_legacy_point_count);
    missing_legacy_point_count->data_version = 4;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_legacy_point_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_legacy_point_count, CK_STATESAVE_CURVECONTROLPOINT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_legacy_point_count, 0));
    nmo_chunk_close(missing_legacy_point_count);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_curve_deserialize(
        &bounded, missing_legacy_point_count, NULL, &deserialize_context));
    ASSERT_EQ(12.5f, bounded.fitting_coeff);

    static const struct {
        uint32_t identifier;
        uint32_t data_version;
        size_t payload_dwords;
    } trailing_sections[] = {
        {CK_STATESAVE_CURVECONTROLPOINT, 4u, 1u},
        {CK_STATESAVE_CURVEFITCOEFF, 4u, 1u},
        {CK_STATESAVE_CURVESTEPS, 4u, 1u},
        {CK_STATESAVE_CURVEOPEN, 4u, 1u},
        {CK_STATESAVE_CURVEONLY, 7u, 4u},
        {CK_STATESAVE_CURVESAVEPOINTS, 7u, 1u},
    };
    for (size_t i = 0;
         i < sizeof(trailing_sections) / sizeof(trailing_sections[0]);
         ++i) {
        nmo_chunk_t *trailing = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(trailing);
        trailing->data_version = trailing_sections[i].data_version;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            trailing, trailing_sections[i].identifier));
        for (size_t j = 0; j < trailing_sections[i].payload_dwords; ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0u));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0x12345678u));
        nmo_chunk_close(trailing);
        {
            /* Load reads the fields of the section and ignores the rest. */
            nmo_curve_state_t extra_24;
            ASSERT_EQ(NMO_OK, nmo_curve_vtable.create(&extra_24, NULL, NULL));
            ASSERT_EQ(NMO_OK, nmo_curve_deserialize(&extra_24, trailing, NULL, &deserialize_context));
            nmo_curve_vtable.destroy(&extra_24, NULL, NULL);
        }
        ASSERT_EQ(12.5f, bounded.fitting_coeff);
    }

    nmo_curve_state_t invalid;
    ASSERT_EQ(NMO_OK, nmo_curve_vtable.create(&invalid, NULL, NULL));
    invalid.control_point_count = 1;
    nmo_chunk_t *preserved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(preserved);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(preserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(preserved, 0xCAFEBABEu));
    nmo_chunk_close(preserved);
    ASSERT_NE(NMO_OK, nmo_curve_serialize(
        &invalid, preserved, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(preserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(preserved));
    marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(preserved, &marker));
    ASSERT_EQ(0xCAFEBABEu, marker);

    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_curve_vtable.validate(
        NULL, NULL, NULL));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_curvepoint_vtable.validate(
        NULL, NULL, NULL));
    invalid.control_point_ids = &previous_control;
    invalid.control_point_count = (uint32_t)INT32_MAX + 1u;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_curve_serialize(
        &invalid, preserved, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(preserved));

    nmo_curve_vtable.destroy(&source, NULL, NULL);
    nmo_curve_vtable.destroy(&loaded, NULL, NULL);
    nmo_curve_vtable.destroy(&copied, NULL, NULL);
    nmo_curve_vtable.destroy(&copy_failed, NULL, NULL);
    nmo_curve_vtable.destroy(&reloaded, NULL, NULL);
    nmo_curve_vtable.destroy(&failed, NULL, NULL);
    nmo_curve_vtable.destroy(&bounded, NULL, NULL);
    nmo_curve_vtable.destroy(&invalid, NULL, NULL);
    nmo_arena_destroy(failing_arena);
    nmo_arena_destroy(arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, curvepoint_unresolved_curve_round_trips_raw_id);
    REGISTER_TEST(chunk_id_remap, curvepoint_layout_follows_data_version);
    REGISTER_TEST(chunk_id_remap, curve_without_its_sections_keeps_the_constructor_values);
    REGISTER_TEST(chunk_id_remap, curvepoint_fields_stay_in_identifier_sections);
    REGISTER_TEST(chunk_id_remap, curve_staging_initializes_inherited_arrays);
    REGISTER_TEST(chunk_id_remap, curve_layout_follows_data_version);
    REGISTER_TEST(chunk_id_remap, curve_refs_round_trip_and_failure_is_atomic);
TEST_MAIN_END()

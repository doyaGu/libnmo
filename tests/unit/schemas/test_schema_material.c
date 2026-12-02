#include "schema_test_helpers.h"

TEST(chunk_id_remap, material_refs_round_trip_and_failure_is_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_NOT_NULL(runtime_to_file);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_chunk_file_context_t write_context = {
        .runtime_to_file = runtime_to_file,
    };
    nmo_chunk_file_context_t read_context = {
        .file_to_runtime = file_to_runtime,
    };

    nmo_material_state_t source;
    ASSERT_EQ(NMO_OK, nmo_material_vtable.create(&source, NULL, NULL));
    nmo_color_from_argb32(0x11223344u, &source.diffuse);
    nmo_color_from_argb32(0x55667788u, &source.ambient);
    nmo_color_from_argb32(0x99AABBCCu, &source.specular);
    nmo_color_from_argb32(0xDDEEFF00u, &source.emissive);
    source.power = 3.5f;
    source.border_color = 0x01020304u;
    nmo_material_set_packed_modes(&source, 0x12245678u);
    nmo_material_set_packed_flags(&source, 0x11020344u);
    for (size_t i = 0; i < 4; ++i) {
        source.textures[i] = nmo_ref_from_raw((nmo_object_id_t)(700 + i));
    }
    source.has_additional_textures = 1;
    source.effect = 42;
    source.effect_parameter = nmo_ref_from_raw(704);
    source.has_effect = 1;
    source.has_effect_param = 1;

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_MATERIAL;
    first->data_version = 8;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first, &write_context);
    ASSERT_EQ(NMO_OK, nmo_material_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    nmo_chunk_set_file_context(first, &read_context);

    nmo_material_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_material_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_material_deserialize(
        &loaded, first, NULL, &deserialize_context));
    for (size_t i = 0; i < 4; ++i) {
        ASSERT_EQ((nmo_object_id_t)(700 + i), loaded.textures[i].raw_id);
        ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.textures[i].state);
    }
    ASSERT_EQ(704u, loaded.effect_parameter.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.effect_parameter.state);
    ASSERT_EQ(42u, loaded.effect);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_MATERIAL;
    second->data_version = 8;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_material_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_material_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_material_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_material_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    for (size_t i = 0; i < 4; ++i) {
        ASSERT_EQ((nmo_object_id_t)(700 + i), reloaded.textures[i].raw_id);
        ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded.textures[i].state);
    }
    ASSERT_EQ(704u, reloaded.effect_parameter.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded.effect_parameter.state);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_MATERIAL;
    truncated->data_version = 8;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_MATDATA2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(truncated, 800));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(truncated, 801));
    nmo_chunk_close(truncated);
    nmo_chunk_set_file_context(truncated, &read_context);

    nmo_material_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_material_vtable.create(&failed, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &failed.base, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &failed.base.scripts, 899));
    nmo_color_from_argb32(0xCAFEBABEu, &failed.diffuse);
    for (size_t i = 0; i < 4; ++i) {
        failed.textures[i] = nmo_ref_from_raw((nmo_object_id_t)(900 + i));
    }
    ASSERT_NE(NMO_OK, nmo_material_deserialize(
        &failed, truncated, NULL, &deserialize_context));
    ASSERT_EQ(0xCAFEBABEu, nmo_material_color_argb(&failed.diffuse));
    for (size_t i = 0; i < 4; ++i) {
        ASSERT_EQ((nmo_object_id_t)(900 + i), failed.textures[i].raw_id);
        ASSERT_EQ(NMO_REF_UNRESOLVED, failed.textures[i].state);
    }
    ASSERT_EQ(899u, nmo_beobject_script_array_get_id(
        &failed.base.scripts, 0));

    nmo_chunk_t *modern_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(modern_cross_section);
    modern_cross_section->class_id = NMO_CID_MATERIAL;
    modern_cross_section->data_version = 8;
    modern_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(modern_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        modern_cross_section, CK_STATESAVE_MATDATA));
    for (size_t i = 0; i < 8; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(modern_cross_section, 0));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        modern_cross_section, 0x01020304u));
    nmo_chunk_close(modern_cross_section);
    nmo_chunk_set_file_context(modern_cross_section, &read_context);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_material_deserialize(
        &failed, modern_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(0xCAFEBABEu, nmo_material_color_argb(&failed.diffuse));
    ASSERT_EQ(900u, failed.textures[0].raw_id);

    nmo_chunk_t *legacy_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_cross_section);
    legacy_cross_section->class_id = NMO_CID_MATERIAL;
    legacy_cross_section->data_version = 4;
    legacy_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_cross_section, CK_STATESAVE_MATDATA));
    /* One dword short of the 33 a legacy section holds: four size-prefixed
     * colors (5 dwords each), power, texture, eleven settings. */
    for (size_t i = 0; i < 32; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
            legacy_cross_section, i < 20u && i % 5u == 0u ? 16u : 0u));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_cross_section, 0x01020304u));
    nmo_chunk_close(legacy_cross_section);
    nmo_chunk_set_file_context(legacy_cross_section, &read_context);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_material_deserialize(
        &failed, legacy_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(0xCAFEBABEu, nmo_material_color_argb(&failed.diffuse));
    ASSERT_EQ(900u, failed.textures[0].raw_id);

    nmo_chunk_t *textures_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(textures_cross_section);
    textures_cross_section->class_id = NMO_CID_MATERIAL;
    textures_cross_section->data_version = 8;
    textures_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(textures_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        textures_cross_section, CK_STATESAVE_MATDATA2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        textures_cross_section, 800));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        textures_cross_section, 801));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        textures_cross_section, 0x01020304u));
    nmo_chunk_close(textures_cross_section);
    nmo_chunk_set_file_context(textures_cross_section, &read_context);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_material_deserialize(
        &failed, textures_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(900u, failed.textures[0].raw_id);
    ASSERT_EQ(903u, failed.textures[3].raw_id);

    nmo_chunk_t *effect_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(effect_cross_section);
    effect_cross_section->class_id = NMO_CID_MATERIAL;
    effect_cross_section->data_version = 8;
    effect_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(effect_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        effect_cross_section, CK_STATESAVE_MATDATA3));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        effect_cross_section, 0x01020304u));
    nmo_chunk_close(effect_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_material_deserialize(
        &failed, effect_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(0xCAFEBABEu, nmo_material_color_argb(&failed.diffuse));
    ASSERT_EQ(900u, failed.textures[0].raw_id);

    nmo_chunk_t *effect_param_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(effect_param_cross_section);
    effect_param_cross_section->class_id = NMO_CID_MATERIAL;
    effect_param_cross_section->data_version = 8;
    effect_param_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(effect_param_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        effect_param_cross_section, CK_STATESAVE_MATDATA5));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        effect_param_cross_section, 800));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        effect_param_cross_section, 0x01020304u));
    nmo_chunk_close(effect_param_cross_section);
    nmo_chunk_set_file_context(effect_param_cross_section, &read_context);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_material_deserialize(
        &failed, effect_param_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(0xCAFEBABEu, nmo_material_color_argb(&failed.diffuse));
    ASSERT_EQ(900u, failed.textures[0].raw_id);
    ASSERT_EQ(899u, nmo_beobject_script_array_get_id(
        &failed.base.scripts, 0));

    static const struct {
        uint32_t identifier;
        uint32_t data_version;
        size_t payload_dwords;
    } trailing_cases[] = {
        {CK_STATESAVE_MATDATA, 8u, 9u},
        {CK_STATESAVE_MATDATA2, 8u, 3u},
        {CK_STATESAVE_MATDATA3, 8u, 1u},
        {CK_STATESAVE_MATDATA5, 8u, 2u},
    };
    for (size_t i = 0;
         i < sizeof(trailing_cases) / sizeof(trailing_cases[0]); ++i) {
        nmo_chunk_t *trailing = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(trailing);
        trailing->class_id = NMO_CID_MATERIAL;
        trailing->data_version = trailing_cases[i].data_version;
        trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            trailing, trailing_cases[i].identifier));
        for (size_t j = 0; j < trailing_cases[i].payload_dwords; ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0u));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
            trailing, 0x12345678u));
        nmo_chunk_close(trailing);
        nmo_chunk_set_file_context(trailing, &read_context);
        /* Load reads the fixed prefix of a section and ignores the rest. */
        nmo_material_state_t extra;
        ASSERT_EQ(NMO_OK, nmo_material_vtable.create(&extra, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_material_deserialize(
            &extra, trailing, NULL, &deserialize_context));
        nmo_material_vtable.destroy(&extra, NULL, NULL);
    }

    nmo_material_state_t invalid;
    ASSERT_EQ(NMO_OK, nmo_material_vtable.create(&invalid, NULL, NULL));
    invalid.textures[0] = nmo_ref_from_id(999);
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_MATERIAL;
    target->data_version = 8;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_material_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_material_vtable.destroy(&source, NULL, NULL);
    nmo_material_vtable.destroy(&loaded, NULL, NULL);
    nmo_material_vtable.destroy(&reloaded, NULL, NULL);
    nmo_array_dispose(&failed.base.scripts);
    nmo_array_dispose(&failed.base.attributes);
    nmo_array_dispose(&failed.base.legacy_attributes);
    nmo_material_vtable.destroy(&failed, NULL, NULL);
    nmo_material_vtable.destroy(&invalid, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, new_material_holds_the_engine_constructor_defaults) {
    /* RCKMaterial::RCKMaterial: the colors are 0.7, 0.3 and (for the stored
     * specular) 0.5, truncated to bytes when saved; corpus materials that
     * were never edited carry exactly these values. */
    nmo_material_state_t material;
    ASSERT_EQ(NMO_OK, nmo_material_vtable.create(&material, NULL, NULL));
    ASSERT_EQ(0xFFB2B2B2u, nmo_material_color_argb(&material.diffuse));
    ASSERT_EQ(0xFF4C4C4Cu, nmo_material_color_argb(&material.ambient));
    ASSERT_EQ(0xFF7F7F7Fu, nmo_material_color_argb(&material.specular));
    ASSERT_EQ(0xFF000000u, nmo_material_color_argb(&material.emissive));
    ASSERT_EQ(0.0f, material.power);
    /* Flag byte 6 (z write, perspective correct), z func lequal, alpha func always. */
    ASSERT_EQ(0x80406u, nmo_material_packed_flags(&material));
    ASSERT_EQ(0x13212224u, nmo_material_packed_modes(&material));
}

TEST(chunk_id_remap, legacy_material_colors_are_size_prefixed_buffers) {
    /* RCKMaterial::Load for data_version < 5 reads each color with
     * ReadAndFillBuffer_LEndian: [16][r][g][b][a]. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_MATERIAL;
    chunk->data_version = 4;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, CK_STATESAVE_MATDATA));
    const float colors[4][4] = {
        {1.0f, 0.5f, 0.25f, 1.0f},    /* diffuse */
        {0.0f, 0.0f, 1.0f, 1.0f},     /* ambient */
        {1.0f, 1.0f, 1.0f, 1.0f},     /* specular */
        {0.0f, 1.0f, 0.0f, 1.0f},     /* emissive */
    };
    for (size_t i = 0; i < 4; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 16u));
        for (size_t k = 0; k < 4; ++k) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, colors[i][k]));
        }
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, 12.0f));        /* power */
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0));            /* no texture */
    const uint32_t settings[] = {
        6u,   /* flag byte */
        4u,   /* texture blend */
        2u, 2u,   /* min, mag filter */
        2u, 1u,   /* source, destination blend */
        2u, 3u,   /* shade, fill */
        1u,   /* address */
        0u,   /* border color */
        4u,   /* z function */
    };
    for (size_t i = 0; i < sizeof(settings) / sizeof(settings[0]); ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, settings[i]));
    }
    nmo_chunk_close(chunk);

    nmo_material_state_t material;
    ASSERT_EQ(NMO_OK, nmo_material_vtable.create(&material, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_material_deserialize(
        &material, chunk, NULL, &deserialize_context));
    ASSERT_EQ(0xFFFF7F3Fu, nmo_material_color_argb(&material.diffuse));
    ASSERT_EQ(0xFF0000FFu, nmo_material_color_argb(&material.ambient));
    ASSERT_EQ(0xFFFFFFFFu, nmo_material_color_argb(&material.specular));
    ASSERT_EQ(0xFF00FF00u, nmo_material_color_argb(&material.emissive));
    ASSERT_EQ(12.0f, material.power);
    ASSERT_EQ(6u, nmo_material_packed_flags(&material) & 0xFFu);
    ASSERT_EQ((uint32_t)VXCMP_LESSEQUAL, (nmo_material_packed_flags(&material) >> 8) & 0xFu);

    /* What libnmo writes for data_version < 5 has the same prefixes. */
    nmo_chunk_t *saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(saved);
    saved->class_id = NMO_CID_MATERIAL;
    saved->data_version = 4;
    saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_material_serialize(
        &material, saved, NULL, &serialize_context));
    nmo_chunk_close(saved);
    size_t payload_dwords = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        saved, CK_STATESAVE_MATDATA, &payload_dwords));
    ASSERT_EQ(33u, payload_dwords);
    for (size_t i = 0; i < 4; ++i) {
        uint32_t size = 0;
        ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(saved, &size));
        ASSERT_EQ(16u, size);
        for (size_t k = 0; k < 4; ++k) {
            float value = 0.0f;
            ASSERT_EQ(NMO_OK, nmo_chunk_read_float(saved, &value));
        }
    }
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, material_preserves_file_layouts) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_material_state_t material;
    ASSERT_EQ(NMO_OK, nmo_material_vtable.create(&material, NULL, NULL));
    ASSERT_TRUE(material.has_material_data);
    material.material_data_is_legacy = 1;

    nmo_chunk_t *legacy = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy);
    legacy->class_id = NMO_CID_MATERIAL;
    legacy->data_version = 0;
    legacy->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_material_serialize(
        &material, legacy, NULL, &serialize_context));
    nmo_chunk_close(legacy);

    nmo_material_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_material_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_material_deserialize(
        &loaded, legacy, NULL, &deserialize_context));
    ASSERT_TRUE(loaded.has_material_data);
    ASSERT_TRUE(loaded.material_data_is_legacy);
    ASSERT_EQ(nmo_material_color_argb(&material.diffuse), nmo_material_color_argb(&loaded.diffuse));
    ASSERT_EQ(nmo_material_color_argb(&material.ambient), nmo_material_color_argb(&loaded.ambient));
    ASSERT_EQ(nmo_material_color_argb(&material.specular), nmo_material_color_argb(&loaded.specular));
    ASSERT_EQ(nmo_material_color_argb(&material.emissive), nmo_material_color_argb(&loaded.emissive));
    ASSERT_EQ(nmo_material_packed_modes(&material), nmo_material_packed_modes(&loaded));
    ASSERT_EQ(nmo_material_packed_flags(&material), nmo_material_packed_flags(&loaded));

    loaded.has_effect = 1;
    loaded.effect = 0;
    loaded.has_additional_textures = 1;
    nmo_chunk_t *modern = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(modern);
    modern->class_id = NMO_CID_MATERIAL;
    modern->data_version = 8;
    modern->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_material_serialize(
        &loaded, modern, NULL, &serialize_context));
    nmo_chunk_close(modern);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        modern, CK_STATESAVE_MATDATA3));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        modern, CK_STATESAVE_MATDATA2));

    nmo_chunk_t *empty = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(empty);
    empty->class_id = NMO_CID_MATERIAL;
    empty->data_version = 8;
    empty->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(empty));
    nmo_chunk_close(empty);
    ASSERT_EQ(NMO_OK, nmo_material_deserialize(
        &loaded, empty, NULL, &deserialize_context));
    ASSERT_FALSE(loaded.has_material_data);
    ASSERT_EQ(NMO_OK, nmo_material_serialize(
        &loaded, empty, NULL, &serialize_context));
    nmo_chunk_close(empty);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        empty, CK_STATESAVE_MATDATA));

    nmo_chunk_t *conflicting = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(conflicting);
    conflicting->class_id = NMO_CID_MATERIAL;
    conflicting->data_version = 8;
    conflicting->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(conflicting));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        conflicting, CK_STATESAVE_MATDATA3));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(conflicting, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        conflicting, CK_STATESAVE_MATDATA5));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(conflicting, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(conflicting, 2));
    nmo_chunk_close(conflicting);
    /* Load applies MATDATA3 and then MATDATA5: the last one wins. */
    loaded.effect = 77;
    loaded.has_effect = 1;
    ASSERT_EQ(NMO_OK, nmo_material_deserialize(
        &loaded, conflicting, NULL, &deserialize_context));
    ASSERT_EQ(2u, loaded.effect);
    ASSERT_TRUE(loaded.has_effect);
    ASSERT_TRUE(loaded.has_effect_param);

    nmo_material_state_t modern_default;
    ASSERT_EQ(NMO_OK, nmo_material_vtable.create(
        &modern_default, NULL, NULL));
    nmo_chunk_t *default_version = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(default_version);
    default_version->class_id = NMO_CID_MATERIAL;
    default_version->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_material_serialize(
        &modern_default, default_version, NULL, &serialize_context));
    nmo_chunk_close(default_version);
    ASSERT_EQ(NMO_CHUNK_DATA_VERSION_CURRENT, default_version->data_version);
    nmo_material_state_t default_loaded;
    ASSERT_EQ(NMO_OK, nmo_material_vtable.create(
        &default_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_material_deserialize(
        &default_loaded, default_version, NULL, &deserialize_context));
    ASSERT_FALSE(default_loaded.material_data_is_legacy);

    nmo_material_vtable.destroy(&loaded, NULL, NULL);
    nmo_material_vtable.destroy(&material, NULL, NULL);
    nmo_material_vtable.destroy(&modern_default, NULL, NULL);
    nmo_material_vtable.destroy(&default_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, material_copy_preserves_base_and_references) {
    nmo_arena_t *copy_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(copy_arena);

    nmo_material_state_t source;
    nmo_material_state_t copy;
    ASSERT_EQ(NMO_OK, nmo_material_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_material_vtable.create(&copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &source.base.scripts, 101));
    nmo_color_from_argb32(0xAABBCCDDu, &source.diffuse);
    source.power = 2.0f;
    source.textures[0] = nmo_ref_from_raw(201);
    source.textures[3] = nmo_ref_from_raw(204);
    source.has_effect = 1;
    source.effect = 7;
    source.has_effect_param = 1;
    source.effect_parameter = nmo_ref_from_raw(301);

    nmo_type_descriptor_t material_type = {
        .size = sizeof(nmo_material_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_material_vtable.copy(
        &source, &copy, &material_type, copy_arena));
    ASSERT_NE(source.base.scripts.data, copy.base.scripts.data);
    ASSERT_TRUE(nmo_material_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_material_vtable.hash(&source),
              nmo_material_vtable.hash(&copy));

    copy.textures[3] = nmo_ref_from_raw(205);
    ASSERT_EQ(204u, source.textures[3].raw_id);
    ASSERT_FALSE(nmo_material_vtable.equals(&source, &copy));

    nmo_material_vtable.destroy(&copy, NULL, NULL);
    nmo_material_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(copy_arena);
}

TEST(chunk_id_remap, legacy_material_colors_preserve_every_authored_byte) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t ser = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t des = nmo_deserialize_context_create(
        arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    for (uint32_t value = 0u; value <= 255u; ++value) {
        nmo_material_state_t source;
        ASSERT_EQ(NMO_OK, nmo_material_vtable.create(&source, NULL, NULL));
        source.material_data_is_legacy = 1;
        nmo_color_from_argb32(value * 0x01010101u, &source.diffuse);
        nmo_color_from_argb32((255u - value) * 0x01010101u, &source.ambient);
        nmo_color_from_argb32(nmo_material_color_argb(&source.diffuse), &source.specular);
        nmo_color_from_argb32(nmo_material_color_argb(&source.ambient), &source.emissive);
        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        chunk->class_id = NMO_CID_MATERIAL;
        chunk->data_version = 4;
        ASSERT_EQ(NMO_OK, nmo_material_serialize(&source, chunk, NULL, &ser));
        nmo_chunk_close(chunk);
        nmo_material_state_t loaded;
        ASSERT_EQ(NMO_OK, nmo_material_vtable.create(&loaded, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_material_deserialize(&loaded, chunk, NULL, &des));
        ASSERT_EQ(nmo_material_color_argb(&source.diffuse), nmo_material_color_argb(&loaded.diffuse));
        ASSERT_EQ(nmo_material_color_argb(&source.ambient), nmo_material_color_argb(&loaded.ambient));
        ASSERT_EQ(nmo_material_color_argb(&source.specular), nmo_material_color_argb(&loaded.specular));
        ASSERT_EQ(nmo_material_color_argb(&source.emissive), nmo_material_color_argb(&loaded.emissive));
        nmo_material_vtable.destroy(&loaded, NULL, NULL);
        nmo_material_vtable.destroy(&source, NULL, NULL);
    }
    nmo_arena_destroy(arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, material_refs_round_trip_and_failure_is_atomic);
    REGISTER_TEST(chunk_id_remap, new_material_holds_the_engine_constructor_defaults);
    REGISTER_TEST(chunk_id_remap, legacy_material_colors_are_size_prefixed_buffers);
    REGISTER_TEST(chunk_id_remap, material_preserves_file_layouts);
    REGISTER_TEST(chunk_id_remap, material_copy_preserves_base_and_references);
    REGISTER_TEST(chunk_id_remap, legacy_material_colors_preserve_every_authored_byte);
TEST_MAIN_END()

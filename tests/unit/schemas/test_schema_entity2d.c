#include "schema_test_helpers.h"

TEST(chunk_id_remap, entity2d_copy_preserves_inherited_and_own_state) {
    nmo_arena_t *copy_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(copy_arena);

    nmo_2dentity_state_t source;
    nmo_2dentity_state_t copy;
    ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(&copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &source.base.base.scripts, 101));
    source.data_is_legacy = 1;
    source.rect.left = 1.0f;
    source.rect.top = 2.0f;
    source.rect.right = 3.0f;
    source.rect.bottom = 4.0f;
    source.has_parent = true;
    source.parent = nmo_ref_from_raw(201);
    source.has_material = true;
    source.material = nmo_ref_from_raw(301);
    source.flags = 0x1234u;

    nmo_type_descriptor_t entity_type = {
        .size = sizeof(nmo_2dentity_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.copy(
        &source, &copy, &entity_type, copy_arena));
    ASSERT_NE(source.base.base.scripts.data,
              copy.base.base.scripts.data);
    ASSERT_TRUE(nmo_2dentity_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_2dentity_vtable.hash(&source),
              nmo_2dentity_vtable.hash(&copy));

    copy.parent = nmo_ref_from_raw(202);
    ASSERT_EQ(201u, source.parent.raw_id);
    ASSERT_FALSE(nmo_2dentity_vtable.equals(&source, &copy));

    nmo_2dentity_vtable.destroy(&copy, NULL, NULL);
    nmo_2dentity_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(copy_arena);
}

TEST(chunk_id_remap, entity2d_legacy_layout_round_trips) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    const uint32_t legacy_flags =
        CK_2DENTITY_RESERVED3 |
        CK_2DENTITY_STICKTOP |
        CK_2DENTITY_STICKLEFT;

    nmo_2dentity_state_t source;
    ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(&source, NULL, NULL));
    source.flags = legacy_flags;
    source.rect = (nmo_rect_t){10.0f, 20.0f, 30.0f, 50.0f};
    source.has_source_rect = true;
    source.source_rect = (nmo_rect_t){2.0f, 3.0f, 1.0f, 4.0f};
    source.has_z_order = true;
    source.z_order = 9;

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_2DENTITY;
    first->data_version = 4;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_2dentity_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    size_t section_dwords = 0u;
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier_with_size(
        first, CK_STATESAVE_2DENTITYONLY, &section_dwords));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        first, CK_STATESAVE_2DENTITYFLAGS, &section_dwords));
    ASSERT_EQ(1u, section_dwords);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        first, CK_STATESAVE_2DENTITYPOS, &section_dwords));
    ASSERT_EQ(2u, section_dwords);

    nmo_2dentity_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_2dentity_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_TRUE(loaded.data_is_legacy);
    ASSERT_EQ(source.flags, loaded.flags);
    ASSERT_EQ(source.rect.left, loaded.rect.left);
    ASSERT_EQ(source.rect.top, loaded.rect.top);
    ASSERT_EQ(source.rect.right, loaded.rect.right);
    ASSERT_EQ(source.rect.bottom, loaded.rect.bottom);
    ASSERT_TRUE(loaded.has_source_rect);
    ASSERT_EQ(source.source_rect.left, loaded.source_rect.left);
    ASSERT_EQ(source.source_rect.top, loaded.source_rect.top);
    ASSERT_EQ(source.source_rect.right, loaded.source_rect.right);
    ASSERT_EQ(source.source_rect.bottom, loaded.source_rect.bottom);
    ASSERT_TRUE(loaded.has_z_order);
    ASSERT_EQ(source.z_order, loaded.z_order);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_2DENTITY;
    second->data_version = 4;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_2dentity_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_2dentity_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_2dentity_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    ASSERT_EQ(loaded.flags, reloaded.flags);
    ASSERT_EQ(loaded.rect.right, reloaded.rect.right);
    ASSERT_EQ(loaded.source_rect.bottom, reloaded.source_rect.bottom);
    ASSERT_EQ(loaded.z_order, reloaded.z_order);

    nmo_2dentity_state_t homogeneous;
    ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(
        &homogeneous, NULL, NULL));
    homogeneous.flags = legacy_flags | CK_2DENTITY_USEHOMOGENEOUSCOORD;
    homogeneous.has_homogeneous_rect = true;
    homogeneous.homogeneous_rect =
        (nmo_rect_t){0.25f, 0.5f, 0.75f, 1.0f};
    nmo_chunk_t *homogeneous_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(homogeneous_chunk);
    homogeneous_chunk->class_id = NMO_CID_2DENTITY;
    homogeneous_chunk->data_version = 4;
    homogeneous_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_2dentity_serialize(
        &homogeneous, homogeneous_chunk, NULL, &serialize_context));
    nmo_chunk_close(homogeneous_chunk);
    nmo_2dentity_state_t homogeneous_loaded;
    ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(
        &homogeneous_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_2dentity_deserialize(
        &homogeneous_loaded, homogeneous_chunk, NULL,
        &deserialize_context));
    ASSERT_TRUE(homogeneous_loaded.has_homogeneous_rect);
    ASSERT_EQ(homogeneous.homogeneous_rect.left,
              homogeneous_loaded.homogeneous_rect.left);
    ASSERT_EQ(homogeneous.homogeneous_rect.bottom,
              homogeneous_loaded.homogeneous_rect.bottom);

    nmo_2dentity_state_t default_state;
    ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(
        &default_state, NULL, NULL));
    nmo_chunk_t *default_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(default_chunk);
    default_chunk->class_id = NMO_CID_2DENTITY;
    default_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_2dentity_serialize(
        &default_state, default_chunk, NULL, &serialize_context));
    ASSERT_EQ(NMO_CHUNK_DATA_VERSION_CURRENT,
              nmo_chunk_get_data_version(default_chunk));
    nmo_chunk_close(default_chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        default_chunk, CK_STATESAVE_2DENTITYONLY, &section_dwords));

    nmo_chunk_t *preserved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(preserved);
    preserved->class_id = NMO_CID_2DENTITY;
    preserved->data_version = 4;
    preserved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(preserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(preserved, 0xABCD1234u));
    nmo_chunk_close(preserved);

    loaded.has_parent = true;
    loaded.parent = nmo_ref_from_raw(901);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_2dentity_serialize(
        &loaded, preserved, NULL, &serialize_context));
    loaded.has_parent = false;
    loaded.parent = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    loaded.has_material = true;
    loaded.material = nmo_ref_from_raw(902);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_2dentity_serialize(
        &loaded, preserved, NULL, &serialize_context));
    loaded.has_material = false;
    loaded.material = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    loaded.rect.left = 10.5f;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_2dentity_serialize(
        &loaded, preserved, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(preserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(preserved));
    uint32_t marker = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(preserved, &marker));
    ASSERT_EQ(0xABCD1234u, marker);

    nmo_2dentity_vtable.destroy(&source, NULL, NULL);
    nmo_2dentity_vtable.destroy(&loaded, NULL, NULL);
    nmo_2dentity_vtable.destroy(&reloaded, NULL, NULL);
    nmo_2dentity_vtable.destroy(&homogeneous, NULL, NULL);
    nmo_2dentity_vtable.destroy(&homogeneous_loaded, NULL, NULL);
    nmo_2dentity_vtable.destroy(&default_state, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, entity2d_fields_stay_in_identifier_sections) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_2dentity_state_t state;
    ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(&state, NULL, NULL));
    state.flags = 0xCAFEBABEu;
    state.rect.left = 12.5f;
    state.has_material = true;
    state.material = nmo_ref_from_raw(912);

    nmo_chunk_t *modern_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(modern_cross_section);
    modern_cross_section->class_id = NMO_CID_2DENTITY;
    modern_cross_section->data_version = 7;
    modern_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(modern_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        modern_cross_section, CK_STATESAVE_2DENTITYONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(modern_cross_section, 0));
    for (size_t i = 0; i < 3; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(
            modern_cross_section, 0.0f));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        modern_cross_section, 0x3F800000u));
    nmo_chunk_close(modern_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_2dentity_deserialize(
        &state, modern_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(0xCAFEBABEu, state.flags);
    ASSERT_EQ(12.5f, state.rect.left);
    ASSERT_EQ(912u, state.material.raw_id);

    nmo_chunk_t *legacy_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_cross_section);
    legacy_cross_section->class_id = NMO_CID_2DENTITY;
    legacy_cross_section->data_version = 4;
    legacy_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_cross_section, CK_STATESAVE_2DENTITYFLAGS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_cross_section, 0x01020304u));
    nmo_chunk_close(legacy_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_2dentity_deserialize(
        &state, legacy_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(0xCAFEBABEu, state.flags);
    ASSERT_EQ(12.5f, state.rect.left);
    ASSERT_EQ(912u, state.material.raw_id);

    nmo_chunk_t *material_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(material_cross_section);
    material_cross_section->class_id = NMO_CID_2DENTITY;
    material_cross_section->data_version = 7;
    material_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(material_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        material_cross_section, CK_STATESAVE_2DENTITYONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(material_cross_section, 0));
    for (size_t i = 0; i < 4; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(
            material_cross_section, 0.0f));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        material_cross_section, CK_STATESAVE_2DENTITYMATERIAL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        material_cross_section, 0x01020304u));
    nmo_chunk_close(material_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_2dentity_deserialize(
        &state, material_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(0xCAFEBABEu, state.flags);
    ASSERT_EQ(12.5f, state.rect.left);
    ASSERT_EQ(912u, state.material.raw_id);

    nmo_chunk_t *modern_trailing = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(modern_trailing);
    modern_trailing->class_id = NMO_CID_2DENTITY;
    modern_trailing->data_version = 7;
    modern_trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(modern_trailing));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        modern_trailing, CK_STATESAVE_2DENTITYONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(modern_trailing, 0));
    for (size_t i = 0; i < 4; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(modern_trailing, 0.0f));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(modern_trailing, 0x12345678u));
    nmo_chunk_close(modern_trailing);
    {
        /* Load reads the fields of the section and ignores the rest. */
        nmo_2dentity_state_t extra_13;
        ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(&extra_13, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_2dentity_deserialize(&extra_13, modern_trailing, NULL, &deserialize_context));
        nmo_2dentity_vtable.destroy(&extra_13, NULL, NULL);
    }
    ASSERT_EQ(0xCAFEBABEu, state.flags);
    ASSERT_EQ(12.5f, state.rect.left);
    ASSERT_EQ(912u, state.material.raw_id);

    const struct {
        uint32_t identifier;
        size_t payload_dwords;
    } legacy_trailing_cases[] = {
        {CK_STATESAVE_2DENTITYFLAGS, 1u},
        {CK_STATESAVE_2DENTITYPOS, 2u},
        {CK_STATESAVE_2DENTITYSIZE, 2u},
        {CK_STATESAVE_2DENTITYSRCSIZE, 4u},
        {CK_STATESAVE_2DENTITYZORDER, 1u},
    };
    for (size_t i = 0;
         i < sizeof(legacy_trailing_cases) / sizeof(legacy_trailing_cases[0]);
         ++i) {
        nmo_chunk_t *legacy_trailing = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(legacy_trailing);
        legacy_trailing->class_id = NMO_CID_2DENTITY;
        legacy_trailing->data_version = 4;
        legacy_trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy_trailing));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            legacy_trailing, legacy_trailing_cases[i].identifier));
        for (size_t j = 0; j < legacy_trailing_cases[i].payload_dwords; ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy_trailing, 0));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
            legacy_trailing, 0x12345678u));
        nmo_chunk_close(legacy_trailing);
        {
            /* Load reads the fields of the section and ignores the rest. */
            nmo_2dentity_state_t extra_14;
            ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(&extra_14, NULL, NULL));
            ASSERT_EQ(NMO_OK, nmo_2dentity_deserialize(&extra_14, legacy_trailing, NULL, &deserialize_context));
            nmo_2dentity_vtable.destroy(&extra_14, NULL, NULL);
        }
        ASSERT_EQ(0xCAFEBABEu, state.flags);
        ASSERT_EQ(12.5f, state.rect.left);
        ASSERT_EQ(912u, state.material.raw_id);
    }

    nmo_chunk_t *material_trailing = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(material_trailing);
    material_trailing->class_id = NMO_CID_2DENTITY;
    material_trailing->data_version = 7;
    material_trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(material_trailing));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        material_trailing, CK_STATESAVE_2DENTITYONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(material_trailing, 0));
    for (size_t i = 0; i < 4; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(material_trailing, 0.0f));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        material_trailing, CK_STATESAVE_2DENTITYMATERIAL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(material_trailing, 913));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(material_trailing, 0x12345678u));
    nmo_chunk_close(material_trailing);
    {
        /* Load reads the fields of the section and ignores the rest. */
        nmo_2dentity_state_t extra_15;
        ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(&extra_15, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_2dentity_deserialize(&extra_15, material_trailing, NULL, &deserialize_context));
        nmo_2dentity_vtable.destroy(&extra_15, NULL, NULL);
    }
    ASSERT_EQ(0xCAFEBABEu, state.flags);
    ASSERT_EQ(12.5f, state.rect.left);
    ASSERT_EQ(912u, state.material.raw_id);

    nmo_2dentity_vtable.destroy(&state, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, entity2d_serializer_does_not_publish_partial_chunk) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(runtime_to_file);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_chunk_file_context_t file_context = {
        .runtime_to_file = runtime_to_file,
    };

    nmo_2dentity_state_t state = {0};
    state.has_parent = true;
    state.parent = nmo_ref_from_id(123);

    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_2DENTITY;
    target->data_version = 7;
    nmo_chunk_set_file_context(target, &file_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);

    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_2dentity_serialize(
        &state, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t preserved = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &preserved));
    ASSERT_EQ(0x12345678u, preserved);

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, renderobject_copy_preserves_content_equality) {
    nmo_arena_t *source_arena = nmo_arena_create(NULL, 8192);
    nmo_arena_t *copy_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(source_arena);
    ASSERT_NOT_NULL(copy_arena);

    nmo_renderobject_state_t source;
    nmo_renderobject_state_t copy;
    ASSERT_EQ(NMO_OK, nmo_renderobject_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_renderobject_vtable.create(&copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &source.base.scripts, 101));
    nmo_chunk_t *attribute_chunk = nmo_chunk_create(source_arena);
    ASSERT_NOT_NULL(attribute_chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(attribute_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(attribute_chunk, 0xAABBCCDDu));
    nmo_chunk_close(attribute_chunk);
    ASSERT_EQ(NMO_OK, nmo_beobject_attribute_array_append(
        &source.base.attributes, 202, 303, attribute_chunk));

    nmo_type_descriptor_t type = {0};
    type.size = sizeof(nmo_renderobject_state_t);
    ASSERT_EQ(NMO_OK, nmo_renderobject_vtable.copy(
        &source, &copy, &type, copy_arena));
    ASSERT_TRUE(nmo_renderobject_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_renderobject_vtable.hash(&source),
              nmo_renderobject_vtable.hash(&copy));
    const nmo_beobject_attribute_t *source_attributes = NMO_ARRAY_DATA(
        nmo_beobject_attribute_t, &source.base.attributes);
    nmo_beobject_attribute_t *copy_attributes = NMO_ARRAY_DATA(
        nmo_beobject_attribute_t, &copy.base.attributes);
    ASSERT_TRUE(source_attributes[0].chunk != copy_attributes[0].chunk);

    copy_attributes[0].type_id = 304;
    ASSERT_FALSE(nmo_renderobject_vtable.equals(&source, &copy));

    nmo_renderobject_vtable.destroy(&copy, NULL, NULL);
    nmo_renderobject_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(copy_arena);
    nmo_arena_destroy(source_arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, entity2d_copy_preserves_inherited_and_own_state);
    REGISTER_TEST(chunk_id_remap, entity2d_legacy_layout_round_trips);
    REGISTER_TEST(chunk_id_remap, entity2d_fields_stay_in_identifier_sections);
    REGISTER_TEST(chunk_id_remap, entity2d_serializer_does_not_publish_partial_chunk);
    REGISTER_TEST(chunk_id_remap, renderobject_copy_preserves_content_equality);
TEST_MAIN_END()

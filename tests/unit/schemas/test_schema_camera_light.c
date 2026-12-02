#include "schema_test_helpers.h"

TEST(chunk_id_remap, camera_and_light_failures_keep_previous_state) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *camera_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(camera_chunk);
    camera_chunk->class_id = NMO_CID_CAMERA;
    camera_chunk->data_version = 7;
    camera_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(camera_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        camera_chunk, CK_STATESAVE_CAMERAONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(camera_chunk, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(camera_chunk, 0.75f));
    nmo_chunk_close(camera_chunk);

    nmo_camera_state_t camera;
    ASSERT_EQ(NMO_OK, nmo_camera_vtable.create(&camera, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &camera.entity.base.base, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &camera.entity.base.base.scripts, 901));
    camera.fov = 8.0f;
    camera.aspect_width = 77;
    ASSERT_NE(NMO_OK, nmo_camera_deserialize(
        &camera, camera_chunk, NULL, &deserialize_context));
    ASSERT_EQ(8.0f, camera.fov);
    ASSERT_EQ(77, camera.aspect_width);
    ASSERT_EQ(1u, camera.entity.base.base.scripts.count);
    ASSERT_EQ(901u, nmo_beobject_script_array_get_id(
        &camera.entity.base.base.scripts, 0));

    nmo_chunk_t *camera_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(camera_cross_section);
    camera_cross_section->class_id = NMO_CID_CAMERA;
    camera_cross_section->data_version = 7;
    camera_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(camera_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        camera_cross_section, CK_STATESAVE_CAMERAONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(camera_cross_section, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(camera_cross_section, 0.75f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(camera_cross_section, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(camera_cross_section, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(camera_cross_section, 0.1f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        camera_cross_section, 0x3F800000u));
    nmo_chunk_close(camera_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_camera_deserialize(
        &camera, camera_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(8.0f, camera.fov);
    ASSERT_EQ(77, camera.aspect_width);
    ASSERT_EQ(901u, nmo_beobject_script_array_get_id(
        &camera.entity.base.base.scripts, 0));

    nmo_chunk_t *legacy_camera_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_camera_cross_section);
    legacy_camera_cross_section->class_id = NMO_CID_CAMERA;
    legacy_camera_cross_section->data_version = 4;
    legacy_camera_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy_camera_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_camera_cross_section, CK_STATESAVE_CAMERAFOV));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_camera_cross_section, 0x3F800000u));
    nmo_chunk_close(legacy_camera_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_camera_deserialize(
        &camera, legacy_camera_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(8.0f, camera.fov);
    ASSERT_EQ(77, camera.aspect_width);
    ASSERT_EQ(901u, nmo_beobject_script_array_get_id(
        &camera.entity.base.base.scripts, 0));

    const struct {
        uint32_t identifier;
        uint32_t data_version;
        size_t payload_dwords;
    } trailing_camera_sections[] = {
        {CK_STATESAVE_CAMERAFOV, 4u, 1u},
        {CK_STATESAVE_CAMERAPROJTYPE, 4u, 1u},
        {CK_STATESAVE_CAMERAOTHOZOOM, 4u, 1u},
        {CK_STATESAVE_CAMERAASPECT, 4u, 2u},
        {CK_STATESAVE_CAMERAPLANES, 4u, 2u},
        {CK_STATESAVE_CAMERAONLY, 7u, 6u},
    };
    for (size_t i = 0;
         i < sizeof(trailing_camera_sections) /
             sizeof(trailing_camera_sections[0]);
         ++i) {
        nmo_chunk_t *trailing = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(trailing);
        trailing->class_id = NMO_CID_CAMERA;
        trailing->data_version = trailing_camera_sections[i].data_version;
        trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            trailing, trailing_camera_sections[i].identifier));
        for (size_t j = 0;
             j < trailing_camera_sections[i].payload_dwords;
             ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0x12345678u));
        nmo_chunk_close(trailing);
        /* Load reads a section positionally, so extra dwords are ignored. */
        nmo_camera_state_t extra;
        ASSERT_EQ(NMO_OK, nmo_camera_vtable.create(&extra, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_camera_deserialize(
            &extra, trailing, NULL, &deserialize_context));
        nmo_camera_vtable.destroy(&extra, NULL, NULL);
    }

    nmo_chunk_t *light_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(light_chunk);
    light_chunk->class_id = NMO_CID_LIGHT;
    light_chunk->data_version = 7;
    light_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(light_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        light_chunk, CK_STATESAVE_LIGHTDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(light_chunk, 0x100u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(light_chunk, 0xFFFFFFFFu));
    nmo_chunk_close(light_chunk);

    nmo_light_state_t light;
    ASSERT_EQ(NMO_OK, nmo_light_vtable.create(&light, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &light.entity.base.base, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &light.entity.base.base.scripts, 902));
    light.flags = 0x123400u;
    light.light_power = 9.0f;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_light_deserialize(
        &light, light_chunk, NULL, &deserialize_context));
    ASSERT_EQ(0x123400u, light.flags);
    ASSERT_EQ(9.0f, light.light_power);
    ASSERT_EQ(1u, light.entity.base.base.scripts.count);
    ASSERT_EQ(902u, nmo_beobject_script_array_get_id(
        &light.entity.base.base.scripts, 0));

    nmo_array_dispose(&camera.entity.base.base.scripts);
    nmo_array_dispose(&camera.entity.base.base.attributes);
    nmo_array_dispose(&camera.entity.base.base.legacy_attributes);
    nmo_camera_vtable.destroy(&camera, NULL, NULL);
    nmo_array_dispose(&light.entity.base.base.scripts);
    nmo_array_dispose(&light.entity.base.base.attributes);
    nmo_array_dispose(&light.entity.base.base.legacy_attributes);
    nmo_light_vtable.destroy(&light, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, camera_preserves_file_layouts) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    nmo_chunk_t *legacy = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy);
    legacy->class_id = NMO_CID_CAMERA;
    legacy->data_version = 0;
    legacy->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy, CK_STATESAVE_CAMERAFOV));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(legacy, 0.75f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy, CK_STATESAVE_CAMERAPLANES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(legacy, 0.25f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(legacy, 8000.0f));
    nmo_chunk_close(legacy);

    nmo_camera_state_t camera;
    ASSERT_EQ(NMO_OK, nmo_camera_vtable.create(&camera, NULL, NULL));
    ASSERT_TRUE(camera.has_cameraonly_chunk);
    ASSERT_EQ(NMO_OK, nmo_camera_deserialize(
        &camera, legacy, NULL, &deserialize_context));
    ASSERT_FALSE(camera.has_cameraonly_chunk);
    ASSERT_TRUE(camera.has_fov_chunk);
    ASSERT_FALSE(camera.has_proj_chunk);
    ASSERT_FALSE(camera.has_ortho_chunk);
    ASSERT_FALSE(camera.has_aspect_chunk);
    ASSERT_TRUE(camera.has_planes_chunk);

    nmo_chunk_t *saved_legacy = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(saved_legacy);
    saved_legacy->class_id = NMO_CID_CAMERA;
    saved_legacy->data_version = 0;
    saved_legacy->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_camera_serialize(
        &camera, saved_legacy, NULL, &serialize_context));
    nmo_chunk_close(saved_legacy);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        saved_legacy, CK_STATESAVE_CAMERAFOV));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        saved_legacy, CK_STATESAVE_CAMERAPROJTYPE));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        saved_legacy, CK_STATESAVE_CAMERAOTHOZOOM));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        saved_legacy, CK_STATESAVE_CAMERAASPECT));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        saved_legacy, CK_STATESAVE_CAMERAPLANES));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        saved_legacy, CK_STATESAVE_CAMERAONLY));

    nmo_chunk_t *modern_empty = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(modern_empty);
    modern_empty->class_id = NMO_CID_CAMERA;
    modern_empty->data_version = 7;
    modern_empty->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(modern_empty));
    nmo_chunk_close(modern_empty);
    ASSERT_EQ(NMO_OK, nmo_camera_deserialize(
        &camera, modern_empty, NULL, &deserialize_context));
    ASSERT_FALSE(camera.has_cameraonly_chunk);

    nmo_chunk_t *saved_empty = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(saved_empty);
    saved_empty->class_id = NMO_CID_CAMERA;
    saved_empty->data_version = 7;
    saved_empty->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_camera_serialize(
        &camera, saved_empty, NULL, &serialize_context));
    nmo_chunk_close(saved_empty);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        saved_empty, CK_STATESAVE_CAMERAONLY));

    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(saved_empty));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(saved_empty, 0x12345678u));
    nmo_chunk_close(saved_empty);
    camera.fov = 1.0f;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_camera_serialize(
        &camera, saved_empty, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(saved_empty));
    camera.fov = 0.5f;
    camera.has_cameraonly_chunk = 1;
    /* RCKCamera::Save writes (Height << 16) | (Width & 0xFFFF): a width that
     * does not fit loses its high bits. */
    camera.aspect_width = 65536 + 4;
    nmo_chunk_t *wide = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(wide);
    wide->class_id = NMO_CID_CAMERA;
    wide->data_version = 7;
    wide->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_camera_serialize(
        &camera, wide, NULL, &serialize_context));
    nmo_chunk_close(wide);
    nmo_camera_state_t wide_loaded;
    ASSERT_EQ(NMO_OK, nmo_camera_vtable.create(&wide_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_camera_deserialize(
        &wide_loaded, wide, NULL, &deserialize_context));
    ASSERT_EQ(4, wide_loaded.aspect_width);
    nmo_camera_vtable.destroy(&wide_loaded, NULL, NULL);
    camera.aspect_width = 4;

    nmo_camera_state_t modern_default;
    ASSERT_EQ(NMO_OK, nmo_camera_vtable.create(
        &modern_default, NULL, NULL));
    nmo_chunk_t *default_version = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(default_version);
    default_version->class_id = NMO_CID_CAMERA;
    default_version->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_camera_serialize(
        &modern_default, default_version, NULL, &serialize_context));
    nmo_chunk_close(default_version);
    ASSERT_EQ(NMO_CHUNK_DATA_VERSION_CURRENT, default_version->data_version);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        default_version, CK_STATESAVE_CAMERAONLY));
    nmo_camera_state_t default_loaded;
    ASSERT_EQ(NMO_OK, nmo_camera_vtable.create(
        &default_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_camera_deserialize(
        &default_loaded, default_version, NULL, &deserialize_context));
    ASSERT_TRUE(default_loaded.has_cameraonly_chunk);

    nmo_camera_vtable.destroy(&camera, NULL, NULL);
    nmo_camera_vtable.destroy(&modern_default, NULL, NULL);
    nmo_camera_vtable.destroy(&default_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, light_preserves_file_layouts) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    nmo_chunk_t *legacy = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy);
    legacy->class_id = NMO_CID_LIGHT;
    legacy->data_version = 0;
    legacy->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy, CK_STATESAVE_LIGHTDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy, VX_LIGHTSPOT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(legacy, 0.25f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(legacy, 0.5f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(legacy, 0.75f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(legacy, 0.125f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(legacy, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(legacy, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(legacy, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(legacy, 2.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(legacy, 3.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(legacy, 50.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(legacy, 0.8f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(legacy, 0.4f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(legacy, 2.0f));
    nmo_chunk_close(legacy);
    size_t legacy_payload_dwords = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        legacy, CK_STATESAVE_LIGHTDATA, &legacy_payload_dwords));
    ASSERT_EQ(14u, legacy_payload_dwords);

    nmo_light_state_t light;
    ASSERT_EQ(NMO_OK, nmo_light_vtable.create(&light, NULL, NULL));
    ASSERT_TRUE(light.has_light_data_chunk);
    ASSERT_EQ(NMO_OK, nmo_light_deserialize(
        &light, legacy, NULL, &deserialize_context));
    ASSERT_TRUE(light.has_light_data_chunk);
    ASSERT_FALSE(light.has_light_power_chunk);
    ASSERT_TRUE(light.light_data_is_legacy);
    ASSERT_EQ(0.125f, light.legacy_diffuse_alpha);
    ASSERT_EQ(0x300u, light.flags);

    nmo_chunk_t *saved_legacy = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(saved_legacy);
    saved_legacy->class_id = NMO_CID_LIGHT;
    saved_legacy->data_version = 0;
    saved_legacy->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_light_serialize(
        &light, saved_legacy, NULL, &serialize_context));
    nmo_chunk_close(saved_legacy);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        saved_legacy, CK_STATESAVE_LIGHTDATA));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        saved_legacy, CK_STATESAVE_LIGHTDATA2));

    nmo_light_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_light_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_light_deserialize(
        &reloaded, saved_legacy, NULL, &deserialize_context));
    ASSERT_EQ(VX_LIGHTSPOT, reloaded.light_data.type);
    ASSERT_EQ(0x300u, reloaded.flags);
    ASSERT_EQ(0.25f, reloaded.light_data.diffuse.r);
    ASSERT_EQ(0.5f, reloaded.light_data.diffuse.g);
    ASSERT_EQ(0.75f, reloaded.light_data.diffuse.b);
    ASSERT_EQ(0.125f, reloaded.legacy_diffuse_alpha);
    ASSERT_EQ(50.0f, reloaded.light_data.range);
    ASSERT_EQ(2.0f, reloaded.light_data.falloff);

    nmo_chunk_t *modern = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(modern);
    modern->class_id = NMO_CID_LIGHT;
    modern->data_version = 7;
    modern->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(modern));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        modern, CK_STATESAVE_LIGHTDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        modern, 0x100u | VX_LIGHTPOINT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(modern, 0xFFFFFFFFu));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(modern, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(modern, 0.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(modern, 0.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(modern, 5000.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        modern, CK_STATESAVE_LIGHTDATA2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(modern, 1.0f));
    nmo_chunk_close(modern);
    ASSERT_EQ(NMO_OK, nmo_light_deserialize(
        &light, modern, NULL, &deserialize_context));
    ASSERT_TRUE(light.has_light_data_chunk);
    ASSERT_TRUE(light.has_light_power_chunk);

    nmo_chunk_t *saved_modern = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(saved_modern);
    saved_modern->class_id = NMO_CID_LIGHT;
    saved_modern->data_version = 7;
    saved_modern->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_light_serialize(
        &light, saved_modern, NULL, &serialize_context));
    nmo_chunk_close(saved_modern);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        saved_modern, CK_STATESAVE_LIGHTDATA2));
    float power = 0.0f;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_float(saved_modern, &power));
    ASSERT_EQ(1.0f, power);

    nmo_chunk_t *empty = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(empty);
    empty->class_id = NMO_CID_LIGHT;
    empty->data_version = 7;
    empty->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(empty));
    nmo_chunk_close(empty);
    ASSERT_EQ(NMO_OK, nmo_light_deserialize(
        &light, empty, NULL, &deserialize_context));
    ASSERT_FALSE(light.has_light_data_chunk);
    ASSERT_FALSE(light.has_light_power_chunk);
    ASSERT_EQ(NMO_OK, nmo_light_serialize(
        &light, empty, NULL, &serialize_context));
    nmo_chunk_close(empty);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        empty, CK_STATESAVE_LIGHTDATA));

    nmo_light_state_t modern_default;
    ASSERT_EQ(NMO_OK, nmo_light_vtable.create(
        &modern_default, NULL, NULL));
    nmo_chunk_t *default_version = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(default_version);
    default_version->class_id = NMO_CID_LIGHT;
    default_version->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_light_serialize(
        &modern_default, default_version, NULL, &serialize_context));
    nmo_chunk_close(default_version);
    ASSERT_EQ(NMO_CHUNK_DATA_VERSION_CURRENT, default_version->data_version);
    size_t payload_dwords = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        default_version, CK_STATESAVE_LIGHTDATA, &payload_dwords));
    ASSERT_EQ(6u, payload_dwords);
    nmo_light_state_t default_loaded;
    ASSERT_EQ(NMO_OK, nmo_light_vtable.create(
        &default_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_light_deserialize(
        &default_loaded, default_version, NULL, &deserialize_context));
    ASSERT_FALSE(default_loaded.light_data_is_legacy);

    nmo_light_vtable.destroy(&reloaded, NULL, NULL);
    nmo_light_vtable.destroy(&light, NULL, NULL);
    nmo_light_vtable.destroy(&modern_default, NULL, NULL);
    nmo_light_vtable.destroy(&default_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, light_type_outside_one_to_three_loads_as_point) {
    /* RCKLight::Load turns any type other than point, spot and directional
     * into a point light; the section keeps its six-dword layout. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    const uint32_t raw_types[] = {0u, 4u, 7u, 255u};
    for (size_t i = 0; i < sizeof(raw_types) / sizeof(raw_types[0]); ++i) {
        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        chunk->class_id = NMO_CID_LIGHT;
        chunk->data_version = 10;
        chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, CK_STATESAVE_LIGHTDATA));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, raw_types[i] | 0x300u));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0xFF336699u));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, 0.0f));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, 0.0f));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, 0.0f));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, 12.0f));
        nmo_chunk_close(chunk);

        nmo_light_state_t light;
        ASSERT_EQ(NMO_OK, nmo_light_vtable.create(&light, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_light_deserialize(
            &light, chunk, NULL, &deserialize_context));
        ASSERT_EQ(VX_LIGHTPOINT, light.light_data.type);
        ASSERT_EQ(0x300u, light.flags);
        ASSERT_EQ(12.0f, light.light_data.range);

        nmo_chunk_t *saved = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(saved);
        saved->class_id = NMO_CID_LIGHT;
        saved->data_version = 10;
        saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_light_serialize(
            &light, saved, NULL, &serialize_context));
        nmo_chunk_close(saved);

        nmo_light_state_t reloaded;
        ASSERT_EQ(NMO_OK, nmo_light_vtable.create(&reloaded, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_light_deserialize(
            &reloaded, saved, NULL, &deserialize_context));
        ASSERT_EQ(VX_LIGHTPOINT, reloaded.light_data.type);
    }
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, light_diffuse_alpha_is_saved_opaque) {
    /* CK reads the alpha of the diffuse color but always writes 0xFF. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    nmo_light_state_t light;
    ASSERT_EQ(NMO_OK, nmo_light_vtable.create(&light, NULL, NULL));
    light.light_data.diffuse.a = 0.5f;

    nmo_chunk_t *saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(saved);
    saved->class_id = NMO_CID_LIGHT;
    saved->data_version = 10;
    saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_light_serialize(
        &light, saved, NULL, &serialize_context));
    nmo_chunk_close(saved);

    nmo_light_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_light_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_light_deserialize(
        &reloaded, saved, NULL, &deserialize_context));
    ASSERT_EQ(1.0f, reloaded.light_data.diffuse.a);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, target_camera_and_light_failures_are_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(runtime_to_file);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_chunk_file_context_t write_context = {
        .runtime_to_file = runtime_to_file,
    };

    nmo_chunk_t *truncated_camera = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated_camera);
    truncated_camera->class_id = NMO_CID_TARGETCAMERA;
    truncated_camera->data_version = 7;
    truncated_camera->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated_camera));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated_camera, CK_STATESAVE_TCAMERATARGET));
    nmo_chunk_close(truncated_camera);

    nmo_targetcamera_state_t camera;
    ASSERT_EQ(NMO_OK, nmo_targetcamera_vtable.create(&camera, NULL, NULL));
    camera.base.fov = 8.0f;
    camera.has_target = 1;
    camera.target = nmo_ref_from_raw(901);
    ASSERT_NE(NMO_OK, nmo_targetcamera_deserialize(
        &camera, truncated_camera, NULL, &deserialize_context));
    ASSERT_EQ(8.0f, camera.base.fov);
    ASSERT_EQ(1u, camera.has_target);
    ASSERT_EQ(901u, camera.target.raw_id);

    nmo_chunk_t *cross_camera = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_camera);
    cross_camera->class_id = NMO_CID_TARGETCAMERA;
    cross_camera->data_version = 7;
    cross_camera->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_camera));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_camera, CK_STATESAVE_TCAMERATARGET));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_camera, 0x11223344u));
    nmo_chunk_close(cross_camera);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_targetcamera_deserialize(
        &camera, cross_camera, NULL, &deserialize_context));
    ASSERT_EQ(8.0f, camera.base.fov);
    ASSERT_EQ(1u, camera.has_target);
    ASSERT_EQ(901u, camera.target.raw_id);

    nmo_chunk_t *trailing_camera = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing_camera);
    trailing_camera->class_id = NMO_CID_TARGETCAMERA;
    trailing_camera->data_version = 7;
    trailing_camera->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing_camera));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing_camera, CK_STATESAVE_TCAMERATARGET));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        trailing_camera, 801));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        trailing_camera, 0x12345678u));
    nmo_chunk_close(trailing_camera);
    ASSERT_EQ(NMO_OK, nmo_targetcamera_deserialize(
        &camera, trailing_camera, NULL, &deserialize_context));
    ASSERT_EQ(1u, camera.has_target);
    ASSERT_EQ(801u, camera.target.raw_id);

    nmo_chunk_t *truncated_light = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated_light);
    truncated_light->class_id = NMO_CID_TARGETLIGHT;
    truncated_light->data_version = 7;
    truncated_light->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated_light));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated_light, CK_STATESAVE_TLIGHTTARGET));
    nmo_chunk_close(truncated_light);

    nmo_targetlight_state_t light;
    ASSERT_EQ(NMO_OK, nmo_targetlight_vtable.create(&light, NULL, NULL));
    light.base.flags = 0x123400u;
    light.base.light_power = 9.0f;
    light.has_target = 1;
    light.target = nmo_ref_from_raw(902);
    ASSERT_NE(NMO_OK, nmo_targetlight_deserialize(
        &light, truncated_light, NULL, &deserialize_context));
    ASSERT_EQ(0x123400u, light.base.flags);
    ASSERT_EQ(9.0f, light.base.light_power);
    ASSERT_EQ(1u, light.has_target);
    ASSERT_EQ(902u, light.target.raw_id);

    nmo_chunk_t *cross_light = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_light);
    cross_light->class_id = NMO_CID_TARGETLIGHT;
    cross_light->data_version = 7;
    cross_light->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_light));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_light, CK_STATESAVE_TLIGHTTARGET));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_light, 0x55667788u));
    nmo_chunk_close(cross_light);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_targetlight_deserialize(
        &light, cross_light, NULL, &deserialize_context));
    ASSERT_EQ(0x123400u, light.base.flags);
    ASSERT_EQ(9.0f, light.base.light_power);
    ASSERT_EQ(1u, light.has_target);
    ASSERT_EQ(902u, light.target.raw_id);

    nmo_chunk_t *trailing_light = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing_light);
    trailing_light->class_id = NMO_CID_TARGETLIGHT;
    trailing_light->data_version = 7;
    trailing_light->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing_light));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing_light, CK_STATESAVE_TLIGHTTARGET));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        trailing_light, 802));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        trailing_light, 0x87654321u));
    nmo_chunk_close(trailing_light);
    ASSERT_EQ(NMO_OK, nmo_targetlight_deserialize(
        &light, trailing_light, NULL, &deserialize_context));
    ASSERT_EQ(1u, light.has_target);
    ASSERT_EQ(802u, light.target.raw_id);

    camera.target = nmo_ref_from_id(123);
    nmo_chunk_t *camera_target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(camera_target);
    camera_target->class_id = NMO_CID_TARGETCAMERA;
    camera_target->data_version = 7;
    camera_target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(camera_target, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(camera_target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(camera_target, 0x12345678u));
    nmo_chunk_close(camera_target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_targetcamera_serialize(
        &camera, camera_target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(camera_target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(camera_target));
    uint32_t preserved = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(camera_target, &preserved));
    ASSERT_EQ(0x12345678u, preserved);

    light.target = nmo_ref_from_id(124);
    nmo_chunk_t *light_target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(light_target);
    light_target->class_id = NMO_CID_TARGETLIGHT;
    light_target->data_version = 7;
    light_target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(light_target, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(light_target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(light_target, 0x87654321u));
    nmo_chunk_close(light_target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_targetlight_serialize(
        &light, light_target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(light_target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(light_target));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(light_target, &preserved));
    ASSERT_EQ(0x87654321u, preserved);

    nmo_targetcamera_vtable.destroy(&camera, NULL, NULL);
    nmo_targetlight_vtable.destroy(&light, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, targetcamera_unresolved_ref_round_trips_raw_id) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_NOT_NULL(runtime_to_file);

    nmo_targetcamera_state_t source;
    ASSERT_EQ(NMO_OK, nmo_targetcamera_vtable.create(&source, NULL, NULL));
    source.has_target = 1;
    source.target = nmo_ref_from_raw(777);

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

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_TARGETCAMERA;
    first->chunk_version = NMO_CHUNK_VERSION4;
    first->data_version = 7;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first, &write_context);
    ASSERT_EQ(NMO_OK, nmo_targetcamera_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    nmo_chunk_set_file_context(first, &read_context);

    nmo_targetcamera_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_targetcamera_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_targetcamera_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_EQ(1, loaded.has_target);
    ASSERT_EQ(777u, loaded.target.raw_id);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, loaded.target.id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.target.state);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_TARGETCAMERA;
    second->chunk_version = NMO_CHUNK_VERSION4;
    second->data_version = 7;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_targetcamera_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_targetcamera_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_targetcamera_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_targetcamera_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    ASSERT_EQ(777u, reloaded.target.raw_id);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, reloaded.target.id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded.target.state);

    nmo_targetcamera_vtable.destroy(&source, NULL, NULL);
    nmo_targetcamera_vtable.destroy(&loaded, NULL, NULL);
    nmo_targetcamera_vtable.destroy(&reloaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, targetlight_unresolved_ref_round_trips_raw_id) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_NOT_NULL(runtime_to_file);

    nmo_targetlight_state_t source;
    ASSERT_EQ(NMO_OK, nmo_targetlight_vtable.create(&source, NULL, NULL));
    source.has_target = 1;
    source.target = nmo_ref_from_raw(888);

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

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_TARGETLIGHT;
    first->chunk_version = NMO_CHUNK_VERSION4;
    first->data_version = 7;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first, &write_context);
    ASSERT_EQ(NMO_OK, nmo_targetlight_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    size_t light_payload_dwords = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        first, CK_STATESAVE_LIGHTDATA, &light_payload_dwords));
    ASSERT_EQ(6u, light_payload_dwords);
    nmo_chunk_set_file_context(first, &read_context);

    nmo_targetlight_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_targetlight_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_targetlight_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_EQ(1, loaded.has_target);
    ASSERT_EQ(888u, loaded.target.raw_id);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, loaded.target.id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.target.state);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_TARGETLIGHT;
    second->chunk_version = NMO_CHUNK_VERSION4;
    second->data_version = 7;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_targetlight_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_targetlight_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_targetlight_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_targetlight_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    ASSERT_EQ(888u, reloaded.target.raw_id);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, reloaded.target.id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded.target.state);

    nmo_targetlight_vtable.destroy(&source, NULL, NULL);
    nmo_targetlight_vtable.destroy(&loaded, NULL, NULL);
    nmo_targetlight_vtable.destroy(&reloaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, light_loading_ignores_what_the_engine_ignores) {
    /* RCKLight::Load reads its sections positionally: extra dwords are not
     * looked at and any non-zero active or specular integer means true. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *legacy = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy);
    legacy->class_id = NMO_CID_LIGHT;
    legacy->data_version = 0;
    legacy->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(legacy, CK_STATESAVE_LIGHTDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy, VX_LIGHTPOINT));
    for (int i = 0; i < 4; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(legacy, 0.5f));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(legacy, 5));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(legacy, 0));
    for (int i = 0; i < 7; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(legacy, 1.0f));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy, 0x12345678u));
    nmo_chunk_close(legacy);

    nmo_light_state_t light;
    ASSERT_EQ(NMO_OK, nmo_light_vtable.create(&light, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_light_deserialize(
        &light, legacy, NULL, &deserialize_context));
    ASSERT_EQ(0x100u, light.flags & 0x300u);
    nmo_light_vtable.destroy(&light, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, camera_copy_preserves_inherited_and_own_state) {
    nmo_arena_t *source_arena = nmo_arena_create(NULL, 8192);
    nmo_arena_t *copy_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(source_arena);
    ASSERT_NOT_NULL(copy_arena);

    nmo_camera_state_t source;
    nmo_camera_state_t copy;
    ASSERT_EQ(NMO_OK, nmo_camera_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_camera_vtable.create(&copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &source.entity.base.base.scripts, 101));
    source.entity.mesh_count = 1;
    source.entity.mesh_ids = nmo_arena_alloc(
        source_arena, sizeof(*source.entity.mesh_ids),
        _Alignof(nmo_ref_t));
    ASSERT_NOT_NULL(source.entity.mesh_ids);
    source.entity.mesh_ids[0] = nmo_ref_from_raw(201);
    source.projection_type = 2;
    source.fov = 0.75f;
    source.aspect_width = 16;
    source.aspect_height = 9;
    source.has_cameraonly_chunk = 1;

    nmo_type_descriptor_t camera_type = {
        .size = sizeof(nmo_camera_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_camera_vtable.copy(
        &source, &copy, &camera_type, copy_arena));
    ASSERT_NE(source.entity.base.base.scripts.data,
              copy.entity.base.base.scripts.data);
    ASSERT_NE(source.entity.mesh_ids, copy.entity.mesh_ids);
    ASSERT_TRUE(nmo_camera_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_camera_vtable.hash(&source),
              nmo_camera_vtable.hash(&copy));

    copy.fov = 1.0f;
    ASSERT_EQ(0.75f, source.fov);
    ASSERT_FALSE(nmo_camera_vtable.equals(&source, &copy));

    nmo_camera_vtable.destroy(&copy, NULL, NULL);
    nmo_camera_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(copy_arena);
    nmo_arena_destroy(source_arena);
}

TEST(chunk_id_remap, targetcamera_copy_preserves_base_and_target) {
    nmo_arena_t *copy_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(copy_arena);

    nmo_targetcamera_state_t source;
    nmo_targetcamera_state_t copy;
    ASSERT_EQ(NMO_OK, nmo_targetcamera_vtable.create(
        &source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_targetcamera_vtable.create(
        &copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &source.base.entity.base.base.scripts, 101));
    source.base.fov = 0.75f;
    source.has_target = 1;
    source.target = nmo_ref_from_raw(201);

    nmo_type_descriptor_t camera_type = {
        .size = sizeof(nmo_targetcamera_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_targetcamera_vtable.copy(
        &source, &copy, &camera_type, copy_arena));
    ASSERT_NE(source.base.entity.base.base.scripts.data,
              copy.base.entity.base.base.scripts.data);
    ASSERT_TRUE(nmo_targetcamera_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_targetcamera_vtable.hash(&source),
              nmo_targetcamera_vtable.hash(&copy));

    copy.target = nmo_ref_from_raw(202);
    ASSERT_EQ(201u, source.target.raw_id);
    ASSERT_FALSE(nmo_targetcamera_vtable.equals(&source, &copy));

    nmo_targetcamera_vtable.destroy(&copy, NULL, NULL);
    nmo_targetcamera_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(copy_arena);
}

TEST(chunk_id_remap, light_copy_preserves_inherited_and_own_state) {
    nmo_arena_t *source_arena = nmo_arena_create(NULL, 8192);
    nmo_arena_t *copy_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(source_arena);
    ASSERT_NOT_NULL(copy_arena);

    nmo_light_state_t source;
    nmo_light_state_t copy;
    ASSERT_EQ(NMO_OK, nmo_light_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_light_vtable.create(&copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &source.entity.base.base.scripts, 101));
    source.entity.mesh_count = 1;
    source.entity.mesh_ids = nmo_arena_alloc(
        source_arena, sizeof(*source.entity.mesh_ids),
        _Alignof(nmo_ref_t));
    ASSERT_NOT_NULL(source.entity.mesh_ids);
    source.entity.mesh_ids[0] = nmo_ref_from_raw(201);
    source.light_data.type = VX_LIGHTSPOT;
    source.light_data.diffuse.r = 0.5f;
    source.light_power = 2.0f;
    source.has_light_power_chunk = 1;

    nmo_type_descriptor_t light_type = {
        .size = sizeof(nmo_light_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_light_vtable.copy(
        &source, &copy, &light_type, copy_arena));
    ASSERT_NE(source.entity.base.base.scripts.data,
              copy.entity.base.base.scripts.data);
    ASSERT_NE(source.entity.mesh_ids, copy.entity.mesh_ids);
    ASSERT_TRUE(nmo_light_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_light_vtable.hash(&source),
              nmo_light_vtable.hash(&copy));

    copy.light_data.diffuse.r = 0.75f;
    ASSERT_EQ(0.5f, source.light_data.diffuse.r);
    ASSERT_FALSE(nmo_light_vtable.equals(&source, &copy));

    nmo_light_vtable.destroy(&copy, NULL, NULL);
    nmo_light_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(copy_arena);
    nmo_arena_destroy(source_arena);
}

TEST(chunk_id_remap, targetlight_copy_preserves_base_and_target) {
    nmo_arena_t *copy_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(copy_arena);

    nmo_targetlight_state_t source;
    nmo_targetlight_state_t copy;
    ASSERT_EQ(NMO_OK, nmo_targetlight_vtable.create(
        &source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_targetlight_vtable.create(
        &copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &source.base.entity.base.base.scripts, 101));
    source.base.light_power = 2.0f;
    source.has_target = 1;
    source.target = nmo_ref_from_raw(201);

    nmo_type_descriptor_t light_type = {
        .size = sizeof(nmo_targetlight_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_targetlight_vtable.copy(
        &source, &copy, &light_type, copy_arena));
    ASSERT_NE(source.base.entity.base.base.scripts.data,
              copy.base.entity.base.base.scripts.data);
    ASSERT_TRUE(nmo_targetlight_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_targetlight_vtable.hash(&source),
              nmo_targetlight_vtable.hash(&copy));

    copy.target = nmo_ref_from_raw(202);
    ASSERT_EQ(201u, source.target.raw_id);
    ASSERT_FALSE(nmo_targetlight_vtable.equals(&source, &copy));

    nmo_targetlight_vtable.destroy(&copy, NULL, NULL);
    nmo_targetlight_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(copy_arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, camera_and_light_failures_keep_previous_state);
    REGISTER_TEST(chunk_id_remap, camera_preserves_file_layouts);
    REGISTER_TEST(chunk_id_remap, light_preserves_file_layouts);
    REGISTER_TEST(chunk_id_remap, light_type_outside_one_to_three_loads_as_point);
    REGISTER_TEST(chunk_id_remap, light_diffuse_alpha_is_saved_opaque);
    REGISTER_TEST(chunk_id_remap, target_camera_and_light_failures_are_atomic);
    REGISTER_TEST(chunk_id_remap, targetcamera_unresolved_ref_round_trips_raw_id);
    REGISTER_TEST(chunk_id_remap, targetlight_unresolved_ref_round_trips_raw_id);
    REGISTER_TEST(chunk_id_remap, light_loading_ignores_what_the_engine_ignores);
    REGISTER_TEST(chunk_id_remap, camera_copy_preserves_inherited_and_own_state);
    REGISTER_TEST(chunk_id_remap, targetcamera_copy_preserves_base_and_target);
    REGISTER_TEST(chunk_id_remap, light_copy_preserves_inherited_and_own_state);
    REGISTER_TEST(chunk_id_remap, targetlight_copy_preserves_base_and_target);
TEST_MAIN_END()

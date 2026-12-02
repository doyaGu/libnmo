#include "schema_test_helpers.h"

TEST(chunk_id_remap, parameterlocal_matches_marker_layout) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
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
    nmo_serialize_context_t serialize_context =
        nmo_serialize_context_create_nonfile(
            arena, NULL, CK_STATESAVE_PARAMETEROUT_OWNER);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, 0);
    nmo_serialize_context_t file_serialize_context =
        nmo_serialize_context_create(
            arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    nmo_parameterlocal_state_t source;
    ASSERT_EQ(NMO_OK, nmo_parameterlocal_vtable.create(
        &source, NULL, NULL));
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE, source.base.base.visibility_flags);
    source.base.type_guid = CKPGUID_INT;
    source.base.mode = CKPARAM_MODE_BUFFER;
    source.base.has_state = true;
    uint8_t source_byte = 0x42u;
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &source.base.buffer_data, &source_byte));
    source.base.subchunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(source.base.subchunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(source.base.subchunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        source.base.subchunk, 0xaabbccddu));
    nmo_chunk_close(source.base.subchunk);
    source.owner = nmo_ref_from_raw(691);

    nmo_parameterlocal_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_parameterlocal_vtable.create(
        &copied, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterlocal_vtable.copy(
        &source, &copied, NULL, arena));
    ASSERT_NE(source.base.buffer_data.data, copied.base.buffer_data.data);
    ASSERT_NE(source.base.subchunk, copied.base.subchunk);
    ASSERT_TRUE(nmo_parameterlocal_vtable.equals(&source, &copied));
    ASSERT_EQ(nmo_parameterlocal_vtable.hash(&source),
              nmo_parameterlocal_vtable.hash(&copied));

    nmo_parameterlocal_state_t aliased_copy = source;
    ASSERT_EQ(NMO_OK, nmo_parameterlocal_vtable.copy(
        &source, &aliased_copy, NULL, arena));
    ASSERT_NE(source.base.buffer_data.data,
              aliased_copy.base.buffer_data.data);
    ASSERT_EQ(0x42u, NMO_ARRAY_DATA(
        uint8_t, &source.base.buffer_data)[0]);
    ASSERT_TRUE(nmo_parameterlocal_vtable.equals(
        &source, &aliased_copy));

    nmo_chunk_t *file_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(file_chunk);
    file_chunk->class_id = NMO_CID_PARAMETERLOCAL;
    file_chunk->data_version = 8;
    file_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(file_chunk, &write_context);
    ASSERT_EQ(NMO_OK, nmo_parameterlocal_serialize(
        &source, file_chunk, NULL, &file_serialize_context));
    nmo_chunk_close(file_chunk);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        file_chunk, CK_STATESAVE_PARAMETEROUT_OWNER));
    nmo_chunk_set_file_context(file_chunk, &read_context);
    nmo_parameterlocal_state_t file_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameterlocal_vtable.create(
        &file_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterlocal_deserialize(
        &file_loaded, file_chunk, NULL, &deserialize_context));
    ASSERT_EQ(NMO_OBJECT_ID_NONE, file_loaded.owner.raw_id);
    ASSERT_EQ(NMO_REF_NONE, file_loaded.owner.state);

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_PARAMETERLOCAL;
    first->data_version = 8;
    ASSERT_EQ(NMO_OK, nmo_parameterlocal_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        first, CK_STATESAVE_PARAMETEROUT_OWNER));
    nmo_chunk_set_file_context(first, &read_context);

    nmo_parameterlocal_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_parameterlocal_vtable.create(
        &loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterlocal_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_EQ(NMO_OBJECT_ID_NONE, loaded.owner.raw_id);
    ASSERT_EQ(NMO_REF_NONE, loaded.owner.state);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_parameterlocal_owner_id(&loaded));

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_PARAMETERLOCAL;
    second->data_version = 8;
    ASSERT_EQ(NMO_OK, nmo_parameterlocal_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_parameterlocal_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_parameterlocal_vtable.create(
        &reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterlocal_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    ASSERT_EQ(NMO_OBJECT_ID_NONE, reloaded.owner.raw_id);
    ASSERT_EQ(NMO_REF_NONE, reloaded.owner.state);

    nmo_chunk_t *null_owner = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(null_owner);
    null_owner->class_id = NMO_CID_PARAMETERLOCAL;
    null_owner->data_version = 8;
    null_owner->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(null_owner));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        null_owner, CK_STATESAVE_PARAMETEROUT_OWNER));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(null_owner, 691));
    nmo_chunk_close(null_owner);
    nmo_parameterlocal_state_t null_owner_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameterlocal_vtable.create(
        &null_owner_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterlocal_deserialize(
        &null_owner_loaded, null_owner, NULL, &deserialize_context));
    ASSERT_EQ(NMO_OBJECT_ID_NONE, null_owner_loaded.owner.raw_id);
    nmo_chunk_t *null_owner_saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(null_owner_saved);
    null_owner_saved->class_id = NMO_CID_PARAMETERLOCAL;
    null_owner_saved->data_version = 8;
    null_owner_saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_parameterlocal_serialize(
        &null_owner_loaded, null_owner_saved, NULL,
        &file_serialize_context));
    nmo_chunk_close(null_owner_saved);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        null_owner_saved, CK_STATESAVE_PARAMETEROUT_OWNER));

    nmo_parameterlocal_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_parameterlocal_vtable.create(
        &failed, NULL, NULL));
    failed.base.type_guid = CKPGUID_INT;
    failed.base.mode = CKPARAM_MODE_BUFFER;
    failed.base.has_state = true;
    uint8_t old_byte = 0xabu;
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &failed.base.buffer_data, &old_byte));
    failed.owner = nmo_ref_from_raw(692);
    failed.is_myself = 1;
    failed.is_setting = 1;
    const uint32_t marker_cases[] = {
        CK_STATESAVE_PARAMETEROUT_MYSELF,
        CK_STATESAVE_PARAMETEROUT_ISSETTING,
    };
    for (size_t i = 0;
         i < sizeof(marker_cases) / sizeof(marker_cases[0]); ++i) {
        nmo_chunk_t *trailing = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(trailing);
        trailing->class_id = NMO_CID_PARAMETERLOCAL;
        trailing->data_version = 8;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            trailing, marker_cases[i]));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0x12345678u));
        nmo_chunk_close(trailing);
        nmo_chunk_set_file_context(trailing, &read_context);
        ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_parameterlocal_deserialize(
            &failed, trailing, NULL, &deserialize_context));
        ASSERT_TRUE(nmo_guid_equals(CKPGUID_INT, failed.base.type_guid));
        ASSERT_EQ(CKPARAM_MODE_BUFFER, failed.base.mode);
        ASSERT_EQ(1u, failed.base.buffer_data.count);
        ASSERT_EQ(0xabu, NMO_ARRAY_DATA(
            uint8_t, &failed.base.buffer_data)[0]);
        ASSERT_EQ(692u, failed.owner.raw_id);
        ASSERT_TRUE(failed.is_myself);
        ASSERT_TRUE(failed.is_setting);
    }

    nmo_parameterlocal_state_t invalid;
    ASSERT_EQ(NMO_OK, nmo_parameterlocal_vtable.create(
        &invalid, NULL, NULL));
    invalid.base.type_guid = CKPGUID_OBJECT;
    invalid.base.mode = CKPARAM_MODE_OBJECT;
    invalid.base.has_state = true;
    invalid.base.object_ref = nmo_ref_from_id(999);
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_PARAMETERLOCAL;
    target->data_version = 8;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_parameterlocal_serialize(
        &invalid, target, NULL, &file_serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_parameterlocal_vtable.destroy(&source, NULL, NULL);
    nmo_parameterlocal_vtable.destroy(&copied, NULL, NULL);
    nmo_parameterlocal_vtable.destroy(&aliased_copy, NULL, NULL);
    nmo_parameterlocal_vtable.destroy(&file_loaded, NULL, NULL);
    nmo_parameterlocal_vtable.destroy(&loaded, NULL, NULL);
    nmo_parameterlocal_vtable.destroy(&reloaded, NULL, NULL);
    nmo_parameterlocal_vtable.destroy(&null_owner_loaded, NULL, NULL);
    nmo_parameterlocal_vtable.destroy(&failed, NULL, NULL);
    nmo_parameterlocal_vtable.destroy(&invalid, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, parameterin_refs_round_trip_and_failure_is_atomic) {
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
    nmo_serialize_context_t file_serialize_context =
        nmo_serialize_context_create(
            arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_serialize_context_t legacy_serialize_context =
        nmo_serialize_context_create_nonfile(
            arena, NULL, CK_STATESAVE_PARAMETERIN_ALL);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_parameterin_state_t source;
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.create(&source, NULL, NULL));
    source.type_guid = (nmo_guid_t){0x12345678u, 0x9ABCDEF0u};
    source.source = nmo_ref_from_raw(693);
    source.owner = nmo_ref_from_raw(694);
    source.is_shared = 1;
    source.is_disabled = 1;
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE, source.base.visibility_flags);

    nmo_parameterin_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.create(
        &copied, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.copy(
        &source, &copied, NULL, NULL));
    ASSERT_TRUE(nmo_parameterin_vtable.equals(&source, &copied));
    ASSERT_EQ(nmo_parameterin_vtable.hash(&source),
              nmo_parameterin_vtable.hash(&copied));
    copied.source.raw_id++;
    ASSERT_FALSE(nmo_parameterin_vtable.equals(&source, &copied));

    nmo_parameterin_state_t remapped = source;
    remapped.type_guid = CKPGUID_OLDMESSAGE;
    ASSERT_EQ(NMO_OK, nmo_parameterin_remap_dependencies(
        &remapped, NULL, NULL));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_OLDMESSAGE, remapped.type_guid));

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_PARAMETERIN;
    first->data_version = 8;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first, &write_context);
    ASSERT_EQ(NMO_OK, nmo_parameterin_serialize(
        &source, first, NULL, &file_serialize_context));
    nmo_chunk_close(first);
    nmo_chunk_set_file_context(first, &read_context);

    nmo_parameterin_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterin_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_EQ(693u, loaded.source.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.source.state);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, loaded.owner.raw_id);
    ASSERT_EQ(NMO_REF_NONE, loaded.owner.state);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_parameterin_source_id(&loaded));
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_parameterin_owner_id(&loaded));
    ASSERT_EQ(1u, loaded.is_shared);
    ASSERT_EQ(1u, loaded.is_disabled);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_PARAMETERIN;
    second->data_version = 8;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_parameterin_serialize(
        &loaded, second, NULL, &file_serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_parameterin_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterin_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    ASSERT_EQ(693u, reloaded.source.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded.source.state);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, reloaded.owner.raw_id);
    ASSERT_EQ(NMO_REF_NONE, reloaded.owner.state);

    nmo_parameterin_state_t legacy_prefix_source;
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.create(
        &legacy_prefix_source, NULL, NULL));
    legacy_prefix_source.type_guid = (nmo_guid_t){11u, 12u};
    legacy_prefix_source.legacy_prefix_ref = nmo_ref_from_raw(697);
    legacy_prefix_source.source = nmo_ref_from_raw(698);
    nmo_chunk_t *legacy_prefix = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_prefix);
    legacy_prefix->class_id = NMO_CID_PARAMETERIN;
    legacy_prefix->data_version = 4;
    legacy_prefix->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(legacy_prefix, &write_context);
    ASSERT_EQ(NMO_OK, nmo_parameterin_serialize(
        &legacy_prefix_source, legacy_prefix, NULL,
        &file_serialize_context));
    nmo_chunk_close(legacy_prefix);
    size_t legacy_prefix_dwords = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        legacy_prefix, CK_STATESAVE_PARAMETERIN_DATASOURCE,
        &legacy_prefix_dwords));
    ASSERT_EQ(4u, legacy_prefix_dwords);
    nmo_chunk_set_file_context(legacy_prefix, &read_context);
    nmo_parameterin_state_t legacy_prefix_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.create(
        &legacy_prefix_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterin_deserialize(
        &legacy_prefix_loaded, legacy_prefix, NULL,
        &deserialize_context));
    ASSERT_EQ(697u, legacy_prefix_loaded.legacy_prefix_ref.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED,
              legacy_prefix_loaded.legacy_prefix_ref.state);
    ASSERT_EQ(698u, legacy_prefix_loaded.source.raw_id);

    nmo_chunk_t *legacy_prefix_saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_prefix_saved);
    legacy_prefix_saved->class_id = NMO_CID_PARAMETERIN;
    legacy_prefix_saved->data_version = 4;
    legacy_prefix_saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(legacy_prefix_saved, &write_context);
    ASSERT_EQ(NMO_OK, nmo_parameterin_serialize(
        &legacy_prefix_loaded, legacy_prefix_saved, NULL,
        &file_serialize_context));
    nmo_chunk_close(legacy_prefix_saved);
    nmo_chunk_set_file_context(legacy_prefix_saved, &read_context);
    nmo_parameterin_state_t legacy_prefix_reloaded;
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.create(
        &legacy_prefix_reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterin_deserialize(
        &legacy_prefix_reloaded, legacy_prefix_saved, NULL,
        &deserialize_context));
    ASSERT_EQ(697u, legacy_prefix_reloaded.legacy_prefix_ref.raw_id);
    ASSERT_EQ(698u, legacy_prefix_reloaded.source.raw_id);

    nmo_chunk_t *lossy_prefix_target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(lossy_prefix_target);
    lossy_prefix_target->class_id = NMO_CID_PARAMETERIN;
    lossy_prefix_target->data_version = 8;
    lossy_prefix_target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(lossy_prefix_target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        lossy_prefix_target, 0x12345678u));
    nmo_chunk_close(lossy_prefix_target);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_parameterin_serialize(
        &legacy_prefix_loaded, lossy_prefix_target, NULL,
        &file_serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(lossy_prefix_target));
    lossy_prefix_target->data_version = 4;
    legacy_prefix_loaded.owner = nmo_ref_from_raw(699);
    ASSERT_EQ(NMO_OK, nmo_parameterin_serialize(
        &legacy_prefix_loaded, lossy_prefix_target, NULL,
        &file_serialize_context));
    nmo_chunk_close(lossy_prefix_target);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        lossy_prefix_target, CK_STATESAVE_PARAMETERIN_DATASOURCE));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        lossy_prefix_target, CK_STATESAVE_PARAMETERIN_DEFAULTDATA));
    legacy_prefix_loaded.owner = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);

    nmo_parameterin_state_t legacy_source;
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.create(
        &legacy_source, NULL, NULL));
    legacy_source.has_legacy_layout = 1;
    legacy_source.type_guid = (nmo_guid_t){3u, 4u};
    legacy_source.source = nmo_ref_from_raw(695);
    legacy_source.owner = nmo_ref_from_raw(696);

    nmo_chunk_t *legacy = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy);
    legacy->class_id = NMO_CID_PARAMETERIN;
    legacy->data_version = 0;
    ASSERT_EQ(NMO_OK, nmo_parameterin_serialize(
        &legacy_source, legacy, NULL, &legacy_serialize_context));
    nmo_chunk_close(legacy);
    nmo_chunk_set_file_context(legacy, &read_context);

    nmo_parameterin_state_t legacy_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.create(
        &legacy_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterin_deserialize(
        &legacy_loaded, legacy, NULL, &deserialize_context));
    ASSERT_EQ(695u, legacy_loaded.source.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, legacy_loaded.source.state);
    ASSERT_EQ(696u, legacy_loaded.owner.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, legacy_loaded.owner.state);
    ASSERT_TRUE(legacy_loaded.has_legacy_layout);

    nmo_parameterin_state_t default_source;
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.create(
        &default_source, NULL, NULL));
    nmo_chunk_t *default_version = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(default_version);
    default_version->class_id = NMO_CID_PARAMETERIN;
    default_version->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_parameterin_serialize(
        &default_source, default_version, NULL,
        &file_serialize_context));
    ASSERT_EQ(NMO_CHUNK_DATA_VERSION_CURRENT,
              nmo_chunk_get_data_version(default_version));
    nmo_chunk_close(default_version);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        default_version, CK_STATESAVE_PARAMETERIN_DATASOURCE));
    nmo_parameterin_state_t default_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.create(
        &default_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterin_deserialize(
        &default_loaded, default_version, NULL,
        &deserialize_context));
    ASSERT_FALSE(default_loaded.has_legacy_layout);

    nmo_chunk_t *legacy_saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_saved);
    legacy_saved->class_id = NMO_CID_PARAMETERIN;
    legacy_saved->data_version = 0;
    ASSERT_EQ(NMO_OK, nmo_parameterin_serialize(
        &legacy_loaded, legacy_saved, NULL,
        &legacy_serialize_context));
    ASSERT_EQ(0u, nmo_chunk_get_data_version(legacy_saved));
    nmo_chunk_close(legacy_saved);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        legacy_saved, CK_STATESAVE_PARAMETERIN_OWNER));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        legacy_saved, CK_STATESAVE_PARAMETERIN_OUTSOURCE));

    nmo_chunk_t *empty = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(empty);
    empty->class_id = NMO_CID_PARAMETERIN;
    empty->data_version = 8;
    empty->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(empty));
    nmo_chunk_close(empty);
    nmo_parameterin_state_t empty_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.create(
        &empty_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterin_deserialize(
        &empty_loaded, empty, NULL, &deserialize_context));
    ASSERT_FALSE(empty_loaded.has_data);
    ASSERT_FALSE(empty_loaded.has_owner);
    ASSERT_FALSE(empty_loaded.has_source);
    nmo_chunk_t *empty_saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(empty_saved);
    empty_saved->class_id = NMO_CID_PARAMETERIN;
    empty_saved->data_version = 8;
    empty_saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_parameterin_serialize(
        &empty_loaded, empty_saved, NULL, &file_serialize_context));
    nmo_chunk_close(empty_saved);
    size_t empty_data_dwords = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        empty_saved, CK_STATESAVE_PARAMETERIN_DATASOURCE,
        &empty_data_dwords));
    ASSERT_EQ(3u, empty_data_dwords);

    nmo_chunk_t *null_owner = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(null_owner);
    null_owner->class_id = NMO_CID_PARAMETERIN;
    null_owner->data_version = 8;
    null_owner->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(null_owner));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        null_owner, CK_STATESAVE_PARAMETERIN_DEFAULTDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        null_owner, (nmo_guid_t){31u, 32u}));
    for (size_t i = 0; i < 3u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
            null_owner, NMO_OBJECT_ID_NONE));
    }
    nmo_chunk_close(null_owner);
    nmo_parameterin_state_t null_owner_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.create(
        &null_owner_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterin_deserialize(
        &null_owner_loaded, null_owner, NULL, &deserialize_context));
    ASSERT_TRUE(null_owner_loaded.has_data);
    ASSERT_TRUE(null_owner_loaded.has_owner);
    ASSERT_TRUE(null_owner_loaded.has_source);
    nmo_chunk_t *null_owner_saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(null_owner_saved);
    null_owner_saved->class_id = NMO_CID_PARAMETERIN;
    null_owner_saved->data_version = 8;
    null_owner_saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_parameterin_serialize(
        &null_owner_loaded, null_owner_saved, NULL,
        &file_serialize_context));
    nmo_chunk_close(null_owner_saved);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        null_owner_saved, CK_STATESAVE_PARAMETERIN_DEFAULTDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        null_owner_saved, CK_STATESAVE_PARAMETERIN_DATASOURCE));

    nmo_chunk_t *legacy_data_only = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_data_only);
    legacy_data_only->class_id = NMO_CID_PARAMETERIN;
    legacy_data_only->data_version = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy_data_only));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_data_only, CK_STATESAVE_PARAMETERIN_DEFAULTDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        legacy_data_only, (nmo_guid_t){41u, 42u}));
    nmo_chunk_close(legacy_data_only);
    nmo_parameterin_state_t legacy_data_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.create(
        &legacy_data_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterin_deserialize(
        &legacy_data_loaded, legacy_data_only, NULL,
        &deserialize_context));
    ASSERT_TRUE(legacy_data_loaded.has_legacy_layout);
    ASSERT_TRUE(legacy_data_loaded.has_data);
    ASSERT_FALSE(legacy_data_loaded.has_owner);
    ASSERT_FALSE(legacy_data_loaded.has_source);
    nmo_chunk_t *legacy_data_saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_data_saved);
    legacy_data_saved->class_id = NMO_CID_PARAMETERIN;
    legacy_data_saved->data_version = 0;
    ASSERT_EQ(NMO_OK, nmo_parameterin_serialize(
        &legacy_data_loaded, legacy_data_saved, NULL,
        &legacy_serialize_context));
    nmo_chunk_close(legacy_data_saved);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        legacy_data_saved, CK_STATESAVE_PARAMETERIN_DEFAULTDATA));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        legacy_data_saved, CK_STATESAVE_PARAMETERIN_OWNER));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        legacy_data_saved, CK_STATESAVE_PARAMETERIN_OUTSOURCE));

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_PARAMETERIN;
    truncated->data_version = 8;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_PARAMETERIN_DEFAULTDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        truncated, (nmo_guid_t){5u, 6u}));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(truncated, 801));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(truncated, 802));
    nmo_chunk_close(truncated);
    nmo_chunk_set_file_context(truncated, &read_context);

    nmo_parameterin_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.create(&failed, NULL, NULL));
    failed.base.visibility_flags = NMO_CKOBJECT_HIERARCHICAL;
    failed.type_guid = (nmo_guid_t){7u, 8u};
    failed.source = nmo_ref_from_raw(901);
    failed.owner = nmo_ref_from_raw(902);
    failed.is_shared = 1;
    failed.is_disabled = 1;
    ASSERT_NE(NMO_OK, nmo_parameterin_deserialize(
        &failed, truncated, NULL, &deserialize_context));
    ASSERT_EQ(NMO_CKOBJECT_HIERARCHICAL, failed.base.visibility_flags);
    ASSERT_EQ(7u, failed.type_guid.d1);
    ASSERT_EQ(8u, failed.type_guid.d2);
    ASSERT_EQ(901u, failed.source.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, failed.source.state);
    ASSERT_EQ(902u, failed.owner.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, failed.owner.state);
    ASSERT_EQ(1u, failed.is_shared);
    ASSERT_EQ(1u, failed.is_disabled);

    nmo_chunk_t *default_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(default_cross_section);
    default_cross_section->class_id = NMO_CID_PARAMETERIN;
    default_cross_section->data_version = 8;
    default_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(default_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        default_cross_section, CK_STATESAVE_PARAMETERIN_DEFAULTDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        default_cross_section, (nmo_guid_t){5u, 6u}));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        default_cross_section, 801));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        default_cross_section, 802));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        default_cross_section, 0x01020304u));
    nmo_chunk_close(default_cross_section);
    nmo_chunk_set_file_context(default_cross_section, &read_context);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_parameterin_deserialize(
        &failed, default_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(7u, failed.type_guid.d1);
    ASSERT_EQ(901u, failed.source.raw_id);
    ASSERT_EQ(902u, failed.owner.raw_id);

    nmo_chunk_t *source_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(source_cross_section);
    source_cross_section->class_id = NMO_CID_PARAMETERIN;
    source_cross_section->data_version = 8;
    source_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(source_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        source_cross_section, CK_STATESAVE_PARAMETERIN_DATASOURCE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        source_cross_section, (nmo_guid_t){5u, 6u}));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        source_cross_section, 0x01020304u));
    nmo_chunk_close(source_cross_section);
    nmo_chunk_set_file_context(source_cross_section, &read_context);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_parameterin_deserialize(
        &failed, source_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(7u, failed.type_guid.d1);
    ASSERT_EQ(901u, failed.source.raw_id);
    ASSERT_EQ(902u, failed.owner.raw_id);

    nmo_chunk_t *prefix_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(prefix_cross_section);
    prefix_cross_section->class_id = NMO_CID_PARAMETERIN;
    prefix_cross_section->data_version = 4;
    prefix_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(prefix_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        prefix_cross_section, CK_STATESAVE_PARAMETERIN_DATASOURCE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        prefix_cross_section, (nmo_guid_t){5u, 6u}));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        prefix_cross_section, 801));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        prefix_cross_section, 0x01020304u));
    nmo_chunk_close(prefix_cross_section);
    nmo_chunk_set_file_context(prefix_cross_section, &read_context);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_parameterin_deserialize(
        &failed, prefix_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(7u, failed.type_guid.d1);
    ASSERT_EQ(901u, failed.source.raw_id);
    ASSERT_EQ(902u, failed.owner.raw_id);

    nmo_chunk_t *legacy_owner_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_owner_cross_section);
    legacy_owner_cross_section->class_id = NMO_CID_PARAMETERIN;
    legacy_owner_cross_section->data_version = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy_owner_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_owner_cross_section, CK_STATESAVE_PARAMETERIN_OWNER));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_owner_cross_section, 0x01020304u));
    nmo_chunk_close(legacy_owner_cross_section);
    nmo_chunk_set_file_context(legacy_owner_cross_section, &read_context);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_parameterin_deserialize(
        &failed, legacy_owner_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(7u, failed.type_guid.d1);
    ASSERT_EQ(901u, failed.source.raw_id);
    ASSERT_EQ(902u, failed.owner.raw_id);
    ASSERT_EQ(1u, failed.is_shared);
    ASSERT_EQ(1u, failed.is_disabled);

    const struct {
        uint32_t identifier;
        uint32_t data_version;
        size_t payload_dwords;
    } trailing_cases[] = {
        {CK_STATESAVE_PARAMETERIN_DATASHARED, 8u, 3u},
        {CK_STATESAVE_PARAMETERIN_DATASOURCE, 8u, 3u},
        {CK_STATESAVE_PARAMETERIN_DATASHARED, 4u, 4u},
        {CK_STATESAVE_PARAMETERIN_DATASOURCE, 4u, 4u},
        {CK_STATESAVE_PARAMETERIN_DEFAULTDATA, 8u, 5u},
        {CK_STATESAVE_PARAMETERIN_DEFAULTDATA, 0u, 2u},
        {CK_STATESAVE_PARAMETERIN_OWNER, 0u, 1u},
        {CK_STATESAVE_PARAMETERIN_INSHARED, 0u, 1u},
        {CK_STATESAVE_PARAMETERIN_OUTSOURCE, 0u, 1u},
        {CK_STATESAVE_PARAMETERIN_DISABLED, 8u, 0u},
    };
    for (size_t i = 0;
         i < sizeof(trailing_cases) / sizeof(trailing_cases[0]); ++i) {
        nmo_chunk_t *trailing = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(trailing);
        trailing->class_id = NMO_CID_PARAMETERIN;
        trailing->data_version = trailing_cases[i].data_version;
        trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            trailing, trailing_cases[i].identifier));
        for (size_t j = 0; j < trailing_cases[i].payload_dwords; ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0x12345678u));
        nmo_chunk_close(trailing);
        nmo_chunk_set_file_context(trailing, &read_context);
        ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_parameterin_deserialize(
            &failed, trailing, NULL, &deserialize_context));
        ASSERT_EQ(NMO_CKOBJECT_HIERARCHICAL, failed.base.visibility_flags);
        ASSERT_EQ(7u, failed.type_guid.d1);
        ASSERT_EQ(8u, failed.type_guid.d2);
        ASSERT_EQ(901u, failed.source.raw_id);
        ASSERT_EQ(902u, failed.owner.raw_id);
        ASSERT_EQ(1u, failed.is_shared);
        ASSERT_EQ(1u, failed.is_disabled);
    }

    nmo_parameterin_state_t invalid;
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.create(&invalid, NULL, NULL));
    invalid.type_guid = (nmo_guid_t){9u, 10u};
    invalid.owner = nmo_ref_from_raw(903);
    invalid.source = nmo_ref_from_id(999);
    invalid.is_shared = 1;
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_PARAMETERIN;
    target->data_version = 8;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_parameterin_serialize(
        &invalid, target, NULL, &file_serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_parameterin_vtable.destroy(&source, NULL, NULL);
    nmo_parameterin_vtable.destroy(&copied, NULL, NULL);
    nmo_parameterin_vtable.destroy(&remapped, NULL, NULL);
    nmo_parameterin_vtable.destroy(&loaded, NULL, NULL);
    nmo_parameterin_vtable.destroy(&reloaded, NULL, NULL);
    nmo_parameterin_vtable.destroy(&legacy_prefix_source, NULL, NULL);
    nmo_parameterin_vtable.destroy(&legacy_prefix_loaded, NULL, NULL);
    nmo_parameterin_vtable.destroy(&legacy_prefix_reloaded, NULL, NULL);
    nmo_parameterin_vtable.destroy(&legacy_source, NULL, NULL);
    nmo_parameterin_vtable.destroy(&legacy_loaded, NULL, NULL);
    nmo_parameterin_vtable.destroy(&default_source, NULL, NULL);
    nmo_parameterin_vtable.destroy(&default_loaded, NULL, NULL);
    nmo_parameterin_vtable.destroy(&empty_loaded, NULL, NULL);
    nmo_parameterin_vtable.destroy(&null_owner_loaded, NULL, NULL);
    nmo_parameterin_vtable.destroy(&legacy_data_loaded, NULL, NULL);
    nmo_parameterin_vtable.destroy(&failed, NULL, NULL);
    nmo_parameterin_vtable.destroy(&invalid, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, parameter_object_ref_round_trips_raw_id) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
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

    nmo_parameter_state_t source;
    ASSERT_EQ(NMO_OK, nmo_parameter_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE, source.base.visibility_flags);
    source.type_guid = CKPGUID_OBJECT;
    source.mode = CKPARAM_MODE_OBJECT;
    source.has_state = true;
    source.object_ref = nmo_ref_from_raw(701);

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_PARAMETER;
    first->data_version = 8;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first, &write_context);
    ASSERT_EQ(NMO_OK, nmo_parameter_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    nmo_chunk_set_file_context(first, &read_context);

    nmo_parameter_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_parameter_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameter_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_EQ(701u, loaded.object_ref.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.object_ref.state);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_parameter_object_id(&loaded));

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_PARAMETER;
    second->data_version = 8;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_parameter_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_parameter_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_parameter_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameter_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    ASSERT_EQ(701u, reloaded.object_ref.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded.object_ref.state);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_PARAMETER;
    truncated->data_version = 8;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(truncated, 0x40));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(truncated, CKPGUID_OBJECT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated, 2));
    nmo_chunk_close(truncated);
    nmo_chunk_set_file_context(truncated, &read_context);

    nmo_parameter_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_parameter_vtable.create(&failed, NULL, NULL));
    failed.type_guid = CKPGUID_INT;
    failed.mode = CKPARAM_MODE_BUFFER;
    failed.has_state = true;
    failed.object_ref = nmo_ref_from_raw(702);
    failed.manager_guid.d1 = 0x11223344u;
    failed.manager_value = 55;
    uint8_t old_byte = 0xabu;
    ASSERT_EQ(NMO_OK, nmo_array_append(&failed.buffer_data, &old_byte));
    ASSERT_NE(NMO_OK, nmo_parameter_deserialize(
        &failed, truncated, NULL, &deserialize_context));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_INT, failed.type_guid));
    ASSERT_EQ(CKPARAM_MODE_BUFFER, failed.mode);
    ASSERT_TRUE(failed.has_state);
    ASSERT_EQ(702u, failed.object_ref.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, failed.object_ref.state);
    ASSERT_EQ(0x11223344u, failed.manager_guid.d1);
    ASSERT_EQ(55u, failed.manager_value);
    ASSERT_EQ(1u, failed.buffer_data.count);
    ASSERT_EQ(0xabu, NMO_ARRAY_DATA(uint8_t, &failed.buffer_data)[0]);

    nmo_chunk_t *header_only = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(header_only);
    header_only->class_id = NMO_CID_PARAMETER;
    header_only->data_version = 8;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(header_only));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(header_only, 0x40));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(header_only, CKPGUID_INT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(header_only, 3u));
    nmo_chunk_close(header_only);
    nmo_parameter_state_t header_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameter_vtable.create(
        &header_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameter_deserialize(
        &header_loaded, header_only, NULL, &deserialize_context));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_INT, header_loaded.type_guid));
    ASSERT_FALSE(header_loaded.has_state);
    ASSERT_EQ(CKPARAM_MODE_NONE, header_loaded.mode);

    nmo_chunk_t *cross_section_object = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_object);
    cross_section_object->class_id = NMO_CID_PARAMETER;
    cross_section_object->data_version = 8;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_object));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(cross_section_object, 0x40));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        cross_section_object, CKPGUID_OBJECT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_object, 2u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_object, 704u));
    nmo_chunk_close(cross_section_object);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_parameter_deserialize(
        &failed, cross_section_object, NULL, &deserialize_context));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_INT, failed.type_guid));
    ASSERT_EQ(CKPARAM_MODE_BUFFER, failed.mode);
    ASSERT_EQ(702u, failed.object_ref.raw_id);
    ASSERT_EQ(1u, failed.buffer_data.count);

    nmo_chunk_t *cross_section_buffer = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_buffer);
    cross_section_buffer->class_id = NMO_CID_PARAMETER;
    cross_section_buffer->data_version = 8;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_buffer));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(cross_section_buffer, 0x40));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        cross_section_buffer, CKPGUID_INT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_buffer, 1u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_buffer, 4u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_buffer, 0x44332211u));
    nmo_chunk_close(cross_section_buffer);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_parameter_deserialize(
        &failed, cross_section_buffer, NULL, &deserialize_context));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_INT, failed.type_guid));
    ASSERT_EQ(CKPARAM_MODE_BUFFER, failed.mode);
    ASSERT_EQ(1u, failed.buffer_data.count);
    ASSERT_EQ(0xabu, NMO_ARRAY_DATA(uint8_t, &failed.buffer_data)[0]);

    const struct {
        nmo_guid_t type_guid;
        uint32_t param_state;
        size_t payload_dwords;
    } trailing_cases[] = {
        {CKPGUID_INT, 3u, 0u},
        {CKPGUID_OBJECT, 2u, 1u},
        {CKPGUID_INT, 0u, 1u},
        {CKPGUID_INT, 1u, 1u},
        {CKPGUID_PARAMETERTYPE, 1u, 2u},
        {CKPGUID_INT, 4u, 2u},
    };
    for (size_t i = 0;
         i < sizeof(trailing_cases) / sizeof(trailing_cases[0]); ++i) {
        nmo_chunk_t *trailing = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(trailing);
        trailing->class_id = NMO_CID_PARAMETER;
        trailing->data_version = 8;
        trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            trailing, 0x40u));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
            trailing, trailing_cases[i].type_guid));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
            trailing, trailing_cases[i].param_state));
        for (size_t j = 0; j < trailing_cases[i].payload_dwords; ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0x12345678u));
        nmo_chunk_close(trailing);
        nmo_chunk_set_file_context(trailing, &read_context);
        ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_parameter_deserialize(
            &failed, trailing, NULL, &deserialize_context));
        ASSERT_TRUE(nmo_guid_equals(CKPGUID_INT, failed.type_guid));
        ASSERT_EQ(CKPARAM_MODE_BUFFER, failed.mode);
        ASSERT_TRUE(failed.has_state);
        ASSERT_EQ(702u, failed.object_ref.raw_id);
        ASSERT_EQ(0x11223344u, failed.manager_guid.d1);
        ASSERT_EQ(55u, failed.manager_value);
        ASSERT_EQ(1u, failed.buffer_data.count);
        ASSERT_EQ(0xabu, NMO_ARRAY_DATA(uint8_t, &failed.buffer_data)[0]);
    }

    nmo_parameter_state_t invalid = source;
    invalid.object_ref = nmo_ref_from_id(999);
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_PARAMETER;
    target->data_version = 8;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_parameter_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    invalid = source;
    invalid.mode = (nmo_parameter_mode_t)99;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_parameter_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));

    invalid = source;
    invalid.mode = CKPARAM_MODE_MANAGER;
    invalid.manager_guid = (nmo_guid_t){2u, 0x11223344u};
    invalid.manager_value = 7u;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_parameter_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_parameter_vtable.destroy(&source, NULL, NULL);
    nmo_parameter_vtable.destroy(&loaded, NULL, NULL);
    nmo_parameter_vtable.destroy(&reloaded, NULL, NULL);
    nmo_parameter_vtable.destroy(&failed, NULL, NULL);
    nmo_parameter_vtable.destroy(&header_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, parameter_legacy_guid_payloads_stay_paired) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    const uint8_t old_message[] = "LegacyMessage";
    const uint8_t old_attribute[] = "LegacyAttribute";
    const uint8_t old_time[] = {0x00u, 0x00u, 0x48u, 0x42u};
    const uint8_t old_id[] = {0x78u, 0x56u, 0x34u, 0x12u};
    const struct {
        nmo_guid_t guid;
        const uint8_t *payload;
        size_t payload_size;
    } cases[] = {
        {CKPGUID_OLDMESSAGE, old_message, sizeof(old_message)},
        {CKPGUID_OLDATTRIBUTE, old_attribute, sizeof(old_attribute)},
        {CKPGUID_OLDTIME, old_time, sizeof(old_time)},
        {CKPGUID_ID, old_id, sizeof(old_id)},
    };
    nmo_serialize_context_t serialize_context =
        nmo_serialize_context_create(
            arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        chunk->class_id = NMO_CID_PARAMETER;
        chunk->data_version = 8;
        chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0x40u));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(chunk, cases[i].guid));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 1u));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_buffer(
            chunk, cases[i].payload, cases[i].payload_size));
        nmo_chunk_close(chunk);

        nmo_parameter_state_t loaded;
        ASSERT_EQ(NMO_OK, nmo_parameter_vtable.create(
            &loaded, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_parameter_deserialize(
            &loaded, chunk, NULL, NULL));
        ASSERT_TRUE(nmo_guid_equals(cases[i].guid, loaded.type_guid));
        ASSERT_EQ(CKPARAM_MODE_BUFFER, loaded.mode);
        ASSERT_EQ(cases[i].payload_size, loaded.buffer_data.count);
        ASSERT_EQ(0, memcmp(
            cases[i].payload, loaded.buffer_data.data,
            cases[i].payload_size));

        nmo_chunk_t *saved = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(saved);
        saved->class_id = NMO_CID_PARAMETER;
        saved->data_version = 8;
        saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_parameter_serialize(
            &loaded, saved, NULL, &serialize_context));
        nmo_chunk_close(saved);
        size_t section_dwords = 0;
        ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
            saved, 0x40u, &section_dwords));
        nmo_guid_t saved_guid = NMO_GUID_NULL;
        ASSERT_EQ(NMO_OK, nmo_chunk_read_guid(saved, &saved_guid));
        ASSERT_TRUE(nmo_guid_equals(cases[i].guid, saved_guid));

        nmo_parameter_state_t reloaded;
        ASSERT_EQ(NMO_OK, nmo_parameter_vtable.create(
            &reloaded, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_parameter_deserialize(
            &reloaded, saved, NULL, NULL));
        ASSERT_TRUE(nmo_guid_equals(cases[i].guid, reloaded.type_guid));
        ASSERT_EQ(cases[i].payload_size, reloaded.buffer_data.count);
        ASSERT_EQ(0, memcmp(
            cases[i].payload, reloaded.buffer_data.data,
            cases[i].payload_size));
        nmo_parameter_vtable.destroy(&loaded, NULL, NULL);
        nmo_parameter_vtable.destroy(&reloaded, NULL, NULL);
    }

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, parameter_copy_is_deep_and_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_parameter_vtable.validate(NULL, NULL, NULL));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_parameterlocal_vtable.validate(NULL, NULL, NULL));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_parameterout_vtable.validate(NULL, NULL, NULL));

    nmo_parameter_state_t source;
    ASSERT_EQ(NMO_OK, nmo_parameter_vtable.create(&source, NULL, NULL));
    source.buffer_data.element_size = sizeof(uint16_t);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED,
              nmo_parameter_vtable.validate(&source, NULL, NULL));
    source.buffer_data.element_size = sizeof(uint8_t);
    source.type_guid = CKPGUID_INT;
    source.mode = CKPARAM_MODE_BUFFER;
    source.has_state = true;
    uint8_t source_bytes[] = {0x11u, 0x22u};
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &source.buffer_data, &source_bytes[0]));
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &source.buffer_data, &source_bytes[1]));
    source.subchunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(source.subchunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(source.subchunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(source.subchunk, 0xaabbccddu));
    nmo_chunk_close(source.subchunk);

    nmo_parameter_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_parameter_vtable.create(&copied, NULL, NULL));
    uint8_t old_byte = 0xccu;
    ASSERT_EQ(NMO_OK, nmo_array_append(&copied.buffer_data, &old_byte));
    ASSERT_EQ(NMO_OK, nmo_parameter_vtable.copy(
        &source, &copied, NULL, arena));
    ASSERT_NE(source.buffer_data.data, copied.buffer_data.data);
    ASSERT_EQ(2u, copied.buffer_data.count);
    ASSERT_EQ(0x11u, NMO_ARRAY_DATA(uint8_t, &copied.buffer_data)[0]);
    ASSERT_NE(source.subchunk, copied.subchunk);
    ASSERT_TRUE(nmo_parameter_vtable.equals(&source, &copied));
    ASSERT_EQ(nmo_parameter_vtable.hash(&source),
              nmo_parameter_vtable.hash(&copied));

    nmo_parameter_state_t aliased_copy = source;
    ASSERT_EQ(NMO_OK, nmo_parameter_vtable.copy(
        &source, &aliased_copy, NULL, arena));
    ASSERT_NE(source.buffer_data.data, aliased_copy.buffer_data.data);
    ASSERT_EQ(0x11u, NMO_ARRAY_DATA(uint8_t, &source.buffer_data)[0]);
    ASSERT_TRUE(nmo_parameter_vtable.equals(&source, &aliased_copy));

    NMO_ARRAY_DATA(uint8_t, &source.buffer_data)[0] = 0x33u;
    ASSERT_FALSE(nmo_parameter_vtable.equals(&source, &copied));
    ASSERT_EQ(0x11u, NMO_ARRAY_DATA(uint8_t, &copied.buffer_data)[0]);
    ASSERT_EQ(0x11u, NMO_ARRAY_DATA(
        uint8_t, &aliased_copy.buffer_data)[0]);

    fail_after_allocator_state_t allocator_state = {
        .allowed_allocations = 1,
    };
    nmo_allocator_t failing_allocator = {
        .alloc = fail_after_alloc,
        .free = fail_after_free,
        .user_data = &allocator_state,
    };
    nmo_parameter_state_t failing_source;
    ASSERT_EQ(NMO_OK, nmo_parameter_vtable.create(
        &failing_source, NULL, NULL));
    nmo_array_dispose(&failing_source.buffer_data);
    ASSERT_EQ(NMO_OK, nmo_array_init(
        &failing_source.buffer_data, sizeof(uint8_t), 2,
        &failing_allocator));
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &failing_source.buffer_data, &source_bytes[0]));
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &failing_source.buffer_data, &source_bytes[1]));
    allocator_state.allowed_allocations = allocator_state.allocation_count;

    nmo_parameter_state_t preserved;
    ASSERT_EQ(NMO_OK, nmo_parameter_vtable.create(&preserved, NULL, NULL));
    uint8_t preserved_byte = 0xddu;
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &preserved.buffer_data, &preserved_byte));
    preserved.object_ref = nmo_ref_from_raw(901);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_parameter_vtable.copy(
        &failing_source, &preserved, NULL, arena));
    ASSERT_EQ(1u, preserved.buffer_data.count);
    ASSERT_EQ(0xddu, NMO_ARRAY_DATA(uint8_t, &preserved.buffer_data)[0]);
    ASSERT_EQ(901u, preserved.object_ref.raw_id);

    nmo_parameter_vtable.destroy(&source, NULL, NULL);
    nmo_parameter_vtable.destroy(&copied, NULL, NULL);
    nmo_parameter_vtable.destroy(&aliased_copy, NULL, NULL);
    nmo_parameter_vtable.destroy(&failing_source, NULL, NULL);
    nmo_parameter_vtable.destroy(&preserved, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, parameterlocal_matches_marker_layout);
    REGISTER_TEST(chunk_id_remap, parameterin_refs_round_trip_and_failure_is_atomic);
    REGISTER_TEST(chunk_id_remap, parameter_object_ref_round_trips_raw_id);
    REGISTER_TEST(chunk_id_remap, parameter_legacy_guid_payloads_stay_paired);
    REGISTER_TEST(chunk_id_remap, parameter_copy_is_deep_and_atomic);
TEST_MAIN_END()

#include "schema_test_helpers.h"

TEST(chunk_id_remap, animation_refs_round_trip_and_failure_is_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    nmo_chunk_file_context_t read_context = {
        .file_to_runtime = file_to_runtime,
    };
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_animation_state_t source;
    ASSERT_EQ(NMO_OK, nmo_animation_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE, source.base.base.visibility_flags);
    source.has_data = 1;
    source.data_is_legacy = 1;
    nmo_ref_t legacy_body_parts[] = {
        nmo_ref_from_raw(897), nmo_ref_from_raw(898),
    };
    source.has_root_entity = 1;
    source.legacy_body_part_count = 2;
    source.legacy_body_parts = legacy_body_parts;
    source.root_entity = nmo_ref_from_raw(901);
    source.has_character = 1;
    source.character = nmo_ref_from_raw(902);

    nmo_animation_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_animation_vtable.create(&copied, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_animation_vtable.copy(
        &source, &copied, NULL, arena));
    ASSERT_NE(source.legacy_body_parts, copied.legacy_body_parts);
    ASSERT_TRUE(nmo_animation_vtable.equals(&source, &copied));
    ASSERT_EQ(nmo_animation_vtable.hash(&source),
              nmo_animation_vtable.hash(&copied));
    copied.data_is_legacy = 0;
    ASSERT_FALSE(nmo_animation_vtable.equals(&source, &copied));
    copied.data_is_legacy = 1;
    copied.legacy_body_parts[0].raw_id++;
    ASSERT_FALSE(nmo_animation_vtable.equals(&source, &copied));
    copied.legacy_body_parts[0].raw_id--;
    copied.character.raw_id++;
    ASSERT_FALSE(nmo_animation_vtable.equals(&source, &copied));

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_ANIMATION;
    first->chunk_version = NMO_CHUNK_VERSION4;
    first->data_version = 7;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_animation_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    nmo_chunk_set_file_context(first, &read_context);

    nmo_animation_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_animation_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_animation_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_TRUE(loaded.has_root_entity);
    ASSERT_EQ(2u, loaded.legacy_body_part_count);
    ASSERT_EQ(897u, loaded.legacy_body_parts[0].raw_id);
    ASSERT_EQ(898u, loaded.legacy_body_parts[1].raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED,
              loaded.legacy_body_parts[0].state);
    ASSERT_EQ(901u, loaded.root_entity.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.root_entity.state);
    ASSERT_TRUE(loaded.has_character);
    ASSERT_EQ(902u, loaded.character.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.character.state);
    ASSERT_TRUE(loaded.data_is_legacy);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_ANIMATION;
    second->chunk_version = NMO_CHUNK_VERSION4;
    second->data_version = 7;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_animation_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_animation_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_animation_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_animation_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    ASSERT_EQ(2u, reloaded.legacy_body_part_count);
    ASSERT_EQ(897u, reloaded.legacy_body_parts[0].raw_id);
    ASSERT_EQ(898u, reloaded.legacy_body_parts[1].raw_id);
    ASSERT_EQ(901u, reloaded.root_entity.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded.root_entity.state);
    ASSERT_EQ(902u, reloaded.character.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded.character.state);
    ASSERT_TRUE(reloaded.data_is_legacy);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_ANIMATION;
    truncated->chunk_version = NMO_CHUNK_VERSION4;
    truncated->data_version = 7;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_ANIMATIONBODYPARTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 0));
    nmo_chunk_close(truncated);

    nmo_animation_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_animation_vtable.create(&failed, NULL, NULL));
    nmo_ref_t previous_body_part = nmo_ref_from_raw(998);
    failed.has_root_entity = 1;
    failed.legacy_body_part_count = 1;
    failed.legacy_body_parts = &previous_body_part;
    failed.root_entity = nmo_ref_from_raw(999);
    ASSERT_NE(NMO_OK, nmo_animation_deserialize(
        &failed, truncated, NULL, &deserialize_context));
    ASSERT_TRUE(failed.has_root_entity);
    ASSERT_EQ(1u, failed.legacy_body_part_count);
    ASSERT_EQ(&previous_body_part, failed.legacy_body_parts);
    ASSERT_EQ(998u, failed.legacy_body_parts[0].raw_id);
    ASSERT_EQ(999u, failed.root_entity.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, failed.root_entity.state);

    fail_after_allocator_state_t allocator_state = {
        .allocation_count = 0,
        /* The arena itself: its first block, the deserializer's first
         * allocation, fails. */
        .allowed_allocations = 1,
    };
    nmo_allocator_t failing_allocator = nmo_allocator_custom(
        fail_after_alloc, fail_after_free, &allocator_state);
    nmo_arena_t *failing_arena = nmo_arena_create(
        &failing_allocator, 1);
    ASSERT_NOT_NULL(failing_arena);
    nmo_deserialize_context_t failing_context =
        nmo_deserialize_context_create(
            failing_arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_animation_state_t failed_alloc;
    ASSERT_EQ(NMO_OK, nmo_animation_vtable.create(
        &failed_alloc, NULL, NULL));
    failed_alloc.flags = 0x12345678u;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_animation_deserialize(
        &failed_alloc, first, NULL, &failing_context));
    ASSERT_EQ(0x12345678u, failed_alloc.flags);
    ASSERT_EQ(0u, failed_alloc.legacy_body_part_count);
    ASSERT_NULL(failed_alloc.legacy_body_parts);
    ASSERT_EQ(1u, allocator_state.allocation_count);

    nmo_animation_state_t invalid;
    ASSERT_EQ(NMO_OK, nmo_animation_vtable.create(
        &invalid, NULL, NULL));
    invalid.legacy_body_part_count = UINT32_MAX;
    invalid.legacy_body_parts = legacy_body_parts;
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_ANIMATION;
    target->data_version = 7;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_animation_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));

    nmo_animation_vtable.destroy(&source, NULL, NULL);
    nmo_animation_vtable.destroy(&copied, NULL, NULL);
    nmo_animation_vtable.destroy(&loaded, NULL, NULL);
    nmo_animation_vtable.destroy(&reloaded, NULL, NULL);
    nmo_animation_vtable.destroy(&failed, NULL, NULL);
    nmo_animation_vtable.destroy(&failed_alloc, NULL, NULL);
    nmo_animation_vtable.destroy(&invalid, NULL, NULL);
    nmo_arena_destroy(failing_arena);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, keyedanimation_sections_round_trip_independently) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, 0, UINT32_MAX);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, 0);

    nmo_chunk_t *subchunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(subchunk);
    subchunk->class_id = NMO_CID_OBJECTANIMATION;
    subchunk->chunk_version = NMO_CHUNK_VERSION4;
    subchunk->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(subchunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(subchunk, 0x12345678u));
    nmo_chunk_close(subchunk);

    nmo_ref_t animation_ids[] = {
        nmo_ref_from_raw(911), nmo_ref_from_raw(912),
    };
    nmo_keyedanimation_subanim_t subanim = {
        .ref = nmo_ref_from_raw(921),
        .chunk = subchunk,
    };
    nmo_keyedanimation_state_t source;
    ASSERT_EQ(NMO_OK, nmo_keyedanimation_vtable.create(
        &source, NULL, NULL));
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE,
              source.base.base.base.visibility_flags);
    source.animation_count = 2;
    source.animation_ids = animation_ids;
    source.subanim_count = 1;
    source.subanims = &subanim;

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_KEYEDANIMATION;
    first->chunk_version = NMO_CHUNK_VERSION4;
    first->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_keyedanimation_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);

    nmo_keyedanimation_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_keyedanimation_vtable.create(
        &loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_keyedanimation_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_EQ(2u, loaded.animation_count);
    ASSERT_EQ(911u, loaded.animation_ids[0].raw_id);
    ASSERT_EQ(912u, loaded.animation_ids[1].raw_id);
    ASSERT_EQ(1u, loaded.subanim_count);
    ASSERT_EQ(921u, loaded.subanims[0].ref.raw_id);
    ASSERT_NOT_NULL(loaded.subanims[0].chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(loaded.subanims[0].chunk));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(
        loaded.subanims[0].chunk, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_KEYEDANIMATION;
    second->chunk_version = NMO_CHUNK_VERSION4;
    second->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_keyedanimation_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);

    nmo_keyedanimation_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_keyedanimation_vtable.create(
        &reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_keyedanimation_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    ASSERT_EQ(2u, reloaded.animation_count);
    ASSERT_EQ(911u, reloaded.animation_ids[0].raw_id);
    ASSERT_EQ(912u, reloaded.animation_ids[1].raw_id);
    ASSERT_EQ(1u, reloaded.subanim_count);
    ASSERT_EQ(921u, reloaded.subanims[0].ref.raw_id);

    const uint32_t large_count = 10001u;
    nmo_keyedanimation_subanim_t *large_subanims = nmo_arena_alloc(
        arena, sizeof(*large_subanims) * large_count,
        _Alignof(nmo_keyedanimation_subanim_t));
    ASSERT_NOT_NULL(large_subanims);
    memset(large_subanims, 0, sizeof(*large_subanims) * large_count);
    for (uint32_t i = 0; i < large_count; ++i) {
        large_subanims[i].ref = nmo_ref_from_raw(
            (nmo_object_id_t)(i + 1u));
    }
    nmo_keyedanimation_state_t large;
    ASSERT_EQ(NMO_OK, nmo_keyedanimation_vtable.create(
        &large, NULL, NULL));
    large.subanim_count = large_count;
    large.subanims = large_subanims;
    nmo_chunk_t *large_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(large_chunk);
    large_chunk->class_id = NMO_CID_KEYEDANIMATION;
    large_chunk->chunk_version = NMO_CHUNK_VERSION4;
    large_chunk->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_keyedanimation_serialize(
        &large, large_chunk, NULL, &serialize_context));
    nmo_chunk_close(large_chunk);
    nmo_keyedanimation_state_t large_loaded;
    ASSERT_EQ(NMO_OK, nmo_keyedanimation_vtable.create(
        &large_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_keyedanimation_deserialize(
        &large_loaded, large_chunk, NULL, &deserialize_context));
    ASSERT_EQ(large_count, large_loaded.subanim_count);
    ASSERT_EQ(1u, large_loaded.subanims[0].ref.raw_id);
    ASSERT_EQ(large_count,
              large_loaded.subanims[large_count - 1u].ref.raw_id);
    ASSERT_NULL(large_loaded.subanims[large_count - 1u].chunk);

    nmo_keyedanimation_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_keyedanimation_vtable.create(
        &copied, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_keyedanimation_vtable.copy(
        &reloaded, &copied, NULL, arena));
    ASSERT_TRUE(copied.animation_ids != reloaded.animation_ids);
    ASSERT_TRUE(copied.subanims != reloaded.subanims);
    ASSERT_TRUE(copied.subanims[0].chunk != reloaded.subanims[0].chunk);
    ASSERT_TRUE(nmo_keyedanimation_vtable.equals(&reloaded, &copied));
    ASSERT_EQ(nmo_keyedanimation_vtable.hash(&reloaded),
              nmo_keyedanimation_vtable.hash(&copied));
    copied.subanims[0].ref.raw_id++;
    ASSERT_FALSE(nmo_keyedanimation_vtable.equals(&reloaded, &copied));
    copied.subanims[0].ref.raw_id--;

    fail_after_allocator_state_t copy_allocator_state = {
        .allocation_count = 0,
        .allowed_allocations = 2,
    };
    nmo_allocator_t copy_allocator = nmo_allocator_custom(
        fail_after_alloc, fail_after_free, &copy_allocator_state);
    nmo_arena_t *copy_arena = nmo_arena_create(&copy_allocator, 1);
    ASSERT_NOT_NULL(copy_arena);
    nmo_ref_t previous_copy_ref = nmo_ref_from_raw(943);
    nmo_keyedanimation_state_t failed_copy;
    ASSERT_EQ(NMO_OK, nmo_keyedanimation_vtable.create(
        &failed_copy, NULL, NULL));
    failed_copy.base.flags = 0x12345678u;
    failed_copy.animation_count = 1;
    failed_copy.animation_ids = &previous_copy_ref;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_keyedanimation_vtable.copy(
        &reloaded, &failed_copy, NULL, copy_arena));
    ASSERT_EQ(0x12345678u, failed_copy.base.flags);
    ASSERT_EQ(1u, failed_copy.animation_count);
    ASSERT_EQ(&previous_copy_ref, failed_copy.animation_ids);
    ASSERT_EQ(943u, failed_copy.animation_ids[0].raw_id);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_KEYEDANIMATION;
    truncated->chunk_version = NMO_CHUNK_VERSION4;
    truncated->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_KEYEDANIMANIMLIST));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(truncated, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_item(truncated, 931));
    nmo_chunk_close(truncated);

    nmo_ref_t previous_animation = nmo_ref_from_raw(941);
    nmo_keyedanimation_subanim_t previous_subanim = {
        .ref = nmo_ref_from_raw(942),
        .chunk = subchunk,
    };
    nmo_keyedanimation_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_keyedanimation_vtable.create(&failed, NULL, NULL));
    failed.animation_count = 1;
    failed.animation_ids = &previous_animation;
    failed.subanim_count = 1;
    failed.subanims = &previous_subanim;
    ASSERT_NE(NMO_OK, nmo_keyedanimation_deserialize(
        &failed, truncated, NULL, &deserialize_context));
    ASSERT_EQ(1u, failed.animation_count);
    ASSERT_EQ(&previous_animation, failed.animation_ids);
    ASSERT_EQ(941u, failed.animation_ids[0].raw_id);
    ASSERT_EQ(1u, failed.subanim_count);
    ASSERT_EQ(&previous_subanim, failed.subanims);
    ASSERT_EQ(942u, failed.subanims[0].ref.raw_id);
    ASSERT_EQ(subchunk, failed.subanims[0].chunk);

    nmo_keyedanimation_state_t invalid;
    ASSERT_EQ(NMO_OK, nmo_keyedanimation_vtable.create(&invalid, NULL, NULL));
    invalid.animation_count = 1;
    nmo_chunk_t *preserved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(preserved);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(preserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(preserved, 0xCAFEBABEu));
    nmo_chunk_close(preserved);
    ASSERT_NE(NMO_OK, nmo_keyedanimation_serialize(
        &invalid, preserved, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(preserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(preserved));
    marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(preserved, &marker));
    ASSERT_EQ(0xCAFEBABEu, marker);

    nmo_keyedanimation_vtable.destroy(&source, NULL, NULL);
    nmo_keyedanimation_vtable.destroy(&loaded, NULL, NULL);
    nmo_keyedanimation_vtable.destroy(&reloaded, NULL, NULL);
    nmo_keyedanimation_vtable.destroy(&large, NULL, NULL);
    nmo_keyedanimation_vtable.destroy(&large_loaded, NULL, NULL);
    nmo_keyedanimation_vtable.destroy(&copied, NULL, NULL);
    nmo_keyedanimation_vtable.destroy(&failed_copy, NULL, NULL);
    nmo_keyedanimation_vtable.destroy(&failed, NULL, NULL);
    nmo_keyedanimation_vtable.destroy(&invalid, NULL, NULL);
    nmo_arena_destroy(copy_arena);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, animation_sections_do_not_borrow_following_identifiers) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t file_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_deserialize_context_t runtime_context =
        nmo_deserialize_context_create(arena, NULL, NULL, 0);
    nmo_serialize_context_t serialize_context =
        nmo_serialize_context_create(
            arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    nmo_animation_state_t animation;
    ASSERT_EQ(NMO_OK, nmo_animation_vtable.create(
        &animation, NULL, NULL));
    animation.flags = 0x12345678u;

    const uint32_t scalar_ids[] = {
        CK_STATESAVE_ANIMATIONLENGTH,
        CK_STATESAVE_ANIMATIONCHARACTER,
        CK_STATESAVE_ANIMATIONCURRENTSTEP,
    };
    for (size_t i = 0;
         i < sizeof(scalar_ids) / sizeof(scalar_ids[0]); ++i) {
        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        chunk->class_id = NMO_CID_ANIMATION;
        chunk->data_version = 7;
        chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            chunk, scalar_ids[i]));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0));
        nmo_chunk_close(chunk);
        ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_animation_deserialize(
            &animation, chunk, NULL, &file_context));
        ASSERT_EQ(0x12345678u, animation.flags);
    }

    const size_t unsupported_data_sizes[] = {1u, 4u};
    for (size_t i = 0;
         i < sizeof(unsupported_data_sizes) /
             sizeof(unsupported_data_sizes[0]);
         ++i) {
        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        chunk->class_id = NMO_CID_ANIMATION;
        chunk->data_version = 7;
        chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            chunk, CK_STATESAVE_ANIMATIONDATA));
        for (size_t j = 0; j < unsupported_data_sizes[i]; ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0));
        }
        nmo_chunk_close(chunk);
        /* RCKAnimation::Load ignores a data block that is not 8 or 12 bytes. */
        ASSERT_EQ(NMO_OK, nmo_animation_deserialize(
            &animation, chunk, NULL, &file_context));
        ASSERT_FALSE(animation.has_data);
        animation.flags = 0x12345678u;
    }

    nmo_chunk_t *old_data = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(old_data);
    old_data->class_id = NMO_CID_ANIMATION;
    old_data->data_version = 7;
    old_data->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(old_data));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        old_data, CK_STATESAVE_ANIMATIONDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(old_data, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(old_data, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(old_data, 24.0f));
    nmo_chunk_close(old_data);
    nmo_animation_state_t old_animation;
    ASSERT_EQ(NMO_OK, nmo_animation_vtable.create(
        &old_animation, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_animation_deserialize(
        &old_animation, old_data, NULL, &file_context));
    ASSERT_EQ(CKANIMATION_CANBEBREAK, old_animation.flags);
    ASSERT_FLOAT_EQ(24.0f, old_animation.frame_rate, 0.0001f);
    ASSERT_TRUE(old_animation.data_is_legacy);

    nmo_chunk_t *old_data_saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(old_data_saved);
    old_data_saved->class_id = NMO_CID_ANIMATION;
    old_data_saved->data_version = 7;
    old_data_saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_animation_serialize(
        &old_animation, old_data_saved, NULL, &serialize_context));
    nmo_chunk_close(old_data_saved);
    size_t old_data_dwords = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        old_data_saved, CK_STATESAVE_ANIMATIONDATA,
        &old_data_dwords));
    ASSERT_EQ(3u, old_data_dwords);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(old_data_saved));

    nmo_animation_state_t old_reloaded;
    ASSERT_EQ(NMO_OK, nmo_animation_vtable.create(
        &old_reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_animation_deserialize(
        &old_reloaded, old_data_saved, NULL, &file_context));
    ASSERT_TRUE(old_reloaded.data_is_legacy);
    ASSERT_EQ(CKANIMATION_CANBEBREAK, old_reloaded.flags);
    ASSERT_FLOAT_EQ(24.0f, old_reloaded.frame_rate, 0.0001f);

    old_animation.flags |= CKANIMATION_ALIGNORIENTATION;
    nmo_chunk_t *invalid_legacy_target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(invalid_legacy_target);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(invalid_legacy_target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        invalid_legacy_target, 0xA11A11A1u));
    nmo_chunk_close(invalid_legacy_target);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_animation_serialize(
        &old_animation, invalid_legacy_target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(invalid_legacy_target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(invalid_legacy_target));
    uint32_t invalid_legacy_marker = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(
        invalid_legacy_target, &invalid_legacy_marker));
    ASSERT_EQ(0xA11A11A1u, invalid_legacy_marker);

    nmo_animation_vtable.destroy(&old_reloaded, NULL, NULL);
    nmo_animation_vtable.destroy(&old_animation, NULL, NULL);

    nmo_chunk_t *missing_root = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_root);
    missing_root->class_id = NMO_CID_ANIMATION;
    missing_root->data_version = 7;
    missing_root->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_root));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_root, CK_STATESAVE_ANIMATIONBODYPARTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        missing_root, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(missing_root, 0));
    nmo_chunk_close(missing_root);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_animation_deserialize(
        &animation, missing_root, NULL, &file_context));
    ASSERT_EQ(0x12345678u, animation.flags);

    nmo_keyedanimation_state_t keyed;
    ASSERT_EQ(NMO_OK, nmo_keyedanimation_vtable.create(
        &keyed, NULL, NULL));
    keyed.base.flags = 0x87654321u;

    const uint32_t keyed_file_ids[] = {
        CK_STATESAVE_KEYEDANIMANIMLIST,
        CK_STATESAVE_KEYEDANIMMERGE,
    };
    for (size_t i = 0;
         i < sizeof(keyed_file_ids) / sizeof(keyed_file_ids[0]); ++i) {
        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        chunk->class_id = NMO_CID_KEYEDANIMATION;
        chunk->data_version = 7;
        chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            chunk, keyed_file_ids[i]));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0));
        nmo_chunk_close(chunk);
        ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK,
                  nmo_keyedanimation_deserialize(
                      &keyed, chunk, NULL, &file_context));
        ASSERT_EQ(0x87654321u, keyed.base.flags);
    }

    nmo_chunk_t *missing_subanim_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_subanim_count);
    missing_subanim_count->class_id = NMO_CID_KEYEDANIMATION;
    missing_subanim_count->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_subanim_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_subanim_count, CK_STATESAVE_KEYEDANIMSUBANIMS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_subanim_count, 0));
    nmo_chunk_close(missing_subanim_count);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_keyedanimation_deserialize(
        &keyed, missing_subanim_count, NULL, &runtime_context));
    ASSERT_EQ(0x87654321u, keyed.base.flags);

    nmo_keyedanimation_vtable.destroy(&keyed, NULL, NULL);
    nmo_animation_vtable.destroy(&animation, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, objectanimation_refs_round_trip_and_failure_is_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    nmo_chunk_file_context_t read_context = {
        .file_to_runtime = file_to_runtime,
    };
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_objectanimation_state_t source;
    ASSERT_EQ(NMO_OK, nmo_objectanimation_vtable.create(
        &source, NULL, NULL));
    source.format = CKOBJANIM_FORMAT_SHARED;
    source.has_shared_anim = 1;
    source.shared_anim = nmo_ref_from_raw(951);
    source.has_root_pos = 1;
    source.flags = CK_OBJECTANIMATION_MERGED;
    source.entity = nmo_ref_from_raw(952);
    source.has_merge = 1;
    source.anim1 = nmo_ref_from_raw(953);
    source.anim2 = nmo_ref_from_raw(954);

    uint8_t controller_data[] = {1, 2, 3, 4};
    nmo_objanim_controller_t controller = {
        .type = 0x637c4301u,
        .key_count = 1,
        .data_size = sizeof(controller_data),
        .data = controller_data,
    };
    uint8_t morph_data[12] = {5, 6, 7, 8};
    nmo_objanim_morph_key_t morph_key = {
        .time_step = 2.5f,
        .data_size = sizeof(morph_data),
        .data = morph_data,
    };
    uint8_t normal_data[] = {9, 10, 11, 12};
    uint32_t normal_size = sizeof(normal_data);
    void *normal_data_ptr = normal_data;
    uint8_t raw_tail[] = {13, 14, 15, 16};
    source.controller_count = 1;
    source.controllers = &controller;
    source.morph_key_parsed_count = 1;
    source.morph_keys = &morph_key;
    source.morph_normals_count = 1;
    source.morph_normals_sizes = &normal_size;
    source.morph_normals_data = &normal_data_ptr;
    source.raw_tail = raw_tail;
    source.raw_tail_size = sizeof(raw_tail);
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE, source.base.base.visibility_flags);

    nmo_objectanimation_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_objectanimation_vtable.create(
        &copied, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_objectanimation_vtable.copy(
        &source, &copied, NULL, arena));
    ASSERT_NE(source.controllers, copied.controllers);
    ASSERT_NE(source.controllers[0].data, copied.controllers[0].data);
    ASSERT_NE(source.morph_keys, copied.morph_keys);
    ASSERT_NE(source.morph_keys[0].data, copied.morph_keys[0].data);
    ASSERT_NE(source.morph_normals_sizes, copied.morph_normals_sizes);
    ASSERT_NE(source.morph_normals_data, copied.morph_normals_data);
    ASSERT_NE(source.morph_normals_data[0], copied.morph_normals_data[0]);
    ASSERT_NE(source.raw_tail, copied.raw_tail);
    ASSERT_TRUE(nmo_objectanimation_vtable.equals(&source, &copied));
    ASSERT_EQ(nmo_objectanimation_vtable.hash(&source),
              nmo_objectanimation_vtable.hash(&copied));
    ((uint8_t *)copied.controllers[0].data)[0]++;
    ASSERT_FALSE(nmo_objectanimation_vtable.equals(&source, &copied));
    ((uint8_t *)copied.controllers[0].data)[0]--;

    fail_after_allocator_state_t copy_allocator_state = {
        .allocation_count = 0,
        .allowed_allocations = 2,
    };
    nmo_allocator_t copy_allocator = nmo_allocator_custom(
        fail_after_alloc, fail_after_free, &copy_allocator_state);
    nmo_arena_t *copy_arena = nmo_arena_create(&copy_allocator, 1);
    ASSERT_NOT_NULL(copy_arena);
    uint8_t previous_controller_data[] = {21, 22, 23, 24};
    nmo_objanim_controller_t previous_controller = {
        .type = 77,
        .key_count = 1,
        .data_size = sizeof(previous_controller_data),
        .data = previous_controller_data,
    };
    nmo_objectanimation_state_t failed_copy;
    ASSERT_EQ(NMO_OK, nmo_objectanimation_vtable.create(
        &failed_copy, NULL, NULL));
    failed_copy.flags = 0x12345678u;
    failed_copy.controller_count = 1;
    failed_copy.controllers = &previous_controller;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_objectanimation_vtable.copy(
        &source, &failed_copy, NULL, copy_arena));
    ASSERT_EQ(0x12345678u, failed_copy.flags);
    ASSERT_EQ(1u, failed_copy.controller_count);
    ASSERT_EQ(&previous_controller, failed_copy.controllers);
    ASSERT_EQ(previous_controller_data, failed_copy.controllers[0].data);

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_OBJECTANIMATION;
    first->chunk_version = NMO_CHUNK_VERSION4;
    first->data_version = 7;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_objectanimation_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    nmo_chunk_set_file_context(first, &read_context);

    nmo_objectanimation_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_objectanimation_vtable.create(
        &loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_objectanimation_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_EQ(951u, loaded.shared_anim.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.shared_anim.state);
    ASSERT_EQ(952u, loaded.entity.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.entity.state);
    ASSERT_EQ(953u, loaded.anim1.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.anim1.state);
    ASSERT_EQ(954u, loaded.anim2.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.anim2.state);
    ASSERT_EQ(sizeof(raw_tail), loaded.raw_tail_size);
    ASSERT_EQ(0, memcmp(raw_tail, loaded.raw_tail, sizeof(raw_tail)));

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_OBJECTANIMATION;
    second->chunk_version = NMO_CHUNK_VERSION4;
    second->data_version = 7;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_objectanimation_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_objectanimation_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_objectanimation_vtable.create(
        &reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_objectanimation_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    ASSERT_EQ(951u, reloaded.shared_anim.raw_id);
    ASSERT_EQ(952u, reloaded.entity.raw_id);
    ASSERT_EQ(953u, reloaded.anim1.raw_id);
    ASSERT_EQ(954u, reloaded.anim2.raw_id);
    ASSERT_EQ(sizeof(raw_tail), reloaded.raw_tail_size);
    ASSERT_EQ(0, memcmp(raw_tail, reloaded.raw_tail, sizeof(raw_tail)));

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_OBJECTANIMATION;
    truncated->chunk_version = NMO_CHUNK_VERSION4;
    truncated->data_version = 7;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_OBJANIMSHARED));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(truncated, 961));
    nmo_chunk_close(truncated);

    nmo_objectanimation_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_objectanimation_vtable.create(
        &failed, NULL, NULL));
    failed.entity = nmo_ref_from_raw(999);
    ASSERT_NE(NMO_OK, nmo_objectanimation_deserialize(
        &failed, truncated, NULL, &deserialize_context));
    ASSERT_EQ(999u, failed.entity.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, failed.entity.state);

    nmo_objectanimation_state_t invalid;
    ASSERT_EQ(NMO_OK, nmo_objectanimation_vtable.create(
        &invalid, NULL, NULL));
    invalid.controller_count = 1;
    nmo_chunk_t *preserved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(preserved);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(preserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(preserved, 0xABCDEF01u));
    nmo_chunk_close(preserved);
    ASSERT_NE(NMO_OK, nmo_objectanimation_serialize(
        &invalid, preserved, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(preserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(preserved));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(preserved, &marker));
    ASSERT_EQ(0xABCDEF01u, marker);

    nmo_objectanimation_vtable.destroy(&source, NULL, NULL);
    nmo_objectanimation_vtable.destroy(&copied, NULL, NULL);
    nmo_objectanimation_vtable.destroy(&failed_copy, NULL, NULL);
    nmo_objectanimation_vtable.destroy(&loaded, NULL, NULL);
    nmo_objectanimation_vtable.destroy(&reloaded, NULL, NULL);
    nmo_objectanimation_vtable.destroy(&failed, NULL, NULL);
    nmo_objectanimation_vtable.destroy(&invalid, NULL, NULL);
    nmo_arena_destroy(copy_arena);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, objectanimation_sections_do_not_borrow_following_identifiers) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_vector_t zero = {0};

    nmo_chunk_t *shared = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(shared);
    shared->class_id = NMO_CID_OBJECTANIMATION;
    shared->chunk_version = NMO_CHUNK_VERSION4;
    shared->data_version = 7;
    shared->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(shared));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        shared, CK_STATESAVE_OBJANIMSHARED));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        shared, NMO_OBJECT_ID_NONE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_vector3(shared, &zero));
    for (size_t i = 0; i < 4u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(shared, 0.0f));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(shared, 0u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        shared, NMO_OBJECT_ID_NONE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(shared, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(shared, 0xA5A5A5A5u));
    nmo_chunk_close(shared);

    nmo_objectanimation_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_objectanimation_vtable.create(
        &loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_objectanimation_deserialize(
        &loaded, shared, NULL, &deserialize_context));
    ASSERT_EQ(CKOBJANIM_FORMAT_SHARED, loaded.format);
    ASSERT_EQ(0u, loaded.raw_tail_size);
    nmo_objectanimation_vtable.destroy(&loaded, NULL, NULL);

    const uint32_t packed_ids[] = {
        CK_STATESAVE_OBJANIMSHARED,
        CK_STATESAVE_OBJANIMCONTROLLERS,
        CK_STATESAVE_OBJANIMNEWDATA,
    };
    for (size_t case_index = 0;
         case_index < sizeof(packed_ids) / sizeof(packed_ids[0]);
         ++case_index) {
        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        chunk->class_id = NMO_CID_OBJECTANIMATION;
        chunk->chunk_version = NMO_CHUNK_VERSION4;
        chunk->data_version = 7;
        chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            chunk, packed_ids[case_index]));

        ASSERT_EQ(NMO_OK, nmo_chunk_write_vector3(chunk, &zero));
        for (size_t i = 0; i < 4u; ++i) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, 0.0f));
        }
        if (packed_ids[case_index] == CK_STATESAVE_OBJANIMSHARED) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0u));
            ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
                chunk, NMO_OBJECT_ID_NONE));
        } else if (packed_ids[case_index] ==
                   CK_STATESAVE_OBJANIMCONTROLLERS) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0u));
            ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
                chunk, NMO_OBJECT_ID_NONE));
            ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, 0.0f));
        } else {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
            ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0u));
            ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
                chunk, NMO_OBJECT_ID_NONE));
            ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, 0.0f));
            for (size_t i = 0; i < 7u; ++i) {
                ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0u));
            }
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0));
        nmo_chunk_close(chunk);

        nmo_objectanimation_state_t state;
        ASSERT_EQ(NMO_OK, nmo_objectanimation_vtable.create(
            &state, NULL, NULL));
        state.flags = 0x12345678u;
        ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK,
                  nmo_objectanimation_deserialize(
                      &state, chunk, NULL, &deserialize_context));
        ASSERT_EQ(0x12345678u, state.flags);
        nmo_objectanimation_vtable.destroy(&state, NULL, NULL);
    }

    struct legacy_case {
        uint32_t identifier;
        size_t payload_dwords;
        size_t following_payload_dwords;
    };
    const struct legacy_case legacy_cases[] = {
        {CK_STATESAVE_OBJANIMMORPHKEYS2, 0u, 0u},
        {CK_STATESAVE_OBJANIMPOSKEYS, 1u, 0u},
        {CK_STATESAVE_OBJANIMROTKEYS, 3u, 0u},
        {CK_STATESAVE_OBJANIMSCLKEYS, 1u, 0u},
        {CK_STATESAVE_OBJANIMFLAGS, 0u, 0u},
        {CK_STATESAVE_OBJANIMENTITY, 0u, 0u},
        {CK_STATESAVE_OBJANIMLENGTH, 0u, 0u},
        {CK_STATESAVE_OBJANIMMERGE, 0u, 3u},
        {CK_STATESAVE_OBJANIMNEWDATA, 0u, 2u},
    };
    for (size_t case_index = 0;
         case_index < sizeof(legacy_cases) / sizeof(legacy_cases[0]);
         ++case_index) {
        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        chunk->class_id = NMO_CID_OBJECTANIMATION;
        chunk->chunk_version = NMO_CHUNK_VERSION4;
        chunk->data_version = 0;
        chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            chunk, legacy_cases[case_index].identifier));
        for (size_t i = 0; i < legacy_cases[case_index].payload_dwords; ++i) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0u));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0));
        for (size_t i = 0;
             i < legacy_cases[case_index].following_payload_dwords;
             ++i) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0u));
        }
        nmo_chunk_close(chunk);

        nmo_objectanimation_state_t state;
        ASSERT_EQ(NMO_OK, nmo_objectanimation_vtable.create(
            &state, NULL, NULL));
        state.flags = 0x87654321u;
        ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK,
                  nmo_objectanimation_deserialize(
                      &state, chunk, NULL, &deserialize_context));
        ASSERT_EQ(0x87654321u, state.flags);
        nmo_objectanimation_vtable.destroy(&state, NULL, NULL);
    }

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, objectanimation_newdata_morph_normals_are_bounded) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_objectanimation_state_t source;
    ASSERT_EQ(NMO_OK, nmo_objectanimation_vtable.create(
        &source, NULL, NULL));
    source.format = CKOBJANIM_FORMAT_NEWDATA;
    source.has_root_pos = 1;
    source.has_length = 1;
    source.has_morph_counts = 1;
    source.morph_vertex_count = 3;
    source.morph_key_count = 2;
    nmo_objanim_morph_key_t morph_keys[2] = {0};
    source.morph_key_parsed_count = 2u;
    source.morph_keys = morph_keys;

    uint8_t controller_data[16] = {0};
    controller_data[15] = 0x7fu;
    nmo_objanim_controller_t controller = {
        .type = 0x637c4301u,
        .key_count = 1u,
        .data_size = sizeof(controller_data),
        .data = controller_data,
    };
    source.controller_count = 1u;
    source.controllers = &controller;

    uint8_t normal_data[12] = {1u, 2u, 3u, 4u};
    uint32_t normal_sizes[2] = {sizeof(normal_data), 0u};
    void *normal_data_ptrs[2] = {normal_data, NULL};
    /* Each per-key section alone, then both together. */
    for (size_t i = 0; i < 3u; ++i) {
        const bool with_comp = i != 1u;
        const bool with_normals = i != 0u;
        source.morph_comp_count = with_comp ? 2u : 0u;
        source.morph_comp_sizes = with_comp ? normal_sizes : NULL;
        source.morph_comp_data = with_comp ? normal_data_ptrs : NULL;
        source.morph_normals_count = with_normals ? 2u : 0u;
        source.morph_normals_sizes = with_normals ? normal_sizes : NULL;
        source.morph_normals_data = with_normals ? normal_data_ptrs : NULL;
        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        chunk->class_id = NMO_CID_OBJECTANIMATION;
        chunk->chunk_version = NMO_CHUNK_VERSION4;
        chunk->data_version = 7;
        chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_objectanimation_serialize(
            &source, chunk, NULL, &serialize_context));
        nmo_chunk_close(chunk);

        nmo_objectanimation_state_t loaded;
        ASSERT_EQ(NMO_OK, nmo_objectanimation_vtable.create(
            &loaded, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_objectanimation_deserialize(
            &loaded, chunk, NULL, &deserialize_context));
        ASSERT_EQ(CKOBJANIM_FORMAT_NEWDATA, loaded.format);
        ASSERT_EQ(2u, loaded.morph_key_parsed_count);
        ASSERT_EQ(1u, loaded.controller_count);
        ASSERT_EQ(sizeof(controller_data), loaded.controllers[0].data_size);
        ASSERT_EQ(0x7fu,
                  ((uint8_t *)loaded.controllers[0].data)[15]);
        ASSERT_EQ(with_comp ? 2u : 0u, loaded.morph_comp_count);
        ASSERT_EQ(with_normals ? 2u : 0u, loaded.morph_normals_count);
        if (with_comp) {
            ASSERT_EQ(sizeof(normal_data), loaded.morph_comp_sizes[0]);
            ASSERT_EQ(4u, ((uint8_t *)loaded.morph_comp_data[0])[3]);
            ASSERT_EQ(0u, loaded.morph_comp_sizes[1]);
            ASSERT_NULL(loaded.morph_comp_data[1]);
        }
        if (with_normals) {
            ASSERT_EQ(sizeof(normal_data), loaded.morph_normals_sizes[0]);
            ASSERT_EQ(4u, ((uint8_t *)loaded.morph_normals_data[0])[3]);
            ASSERT_EQ(0u, loaded.morph_normals_sizes[1]);
            ASSERT_NULL(loaded.morph_normals_data[1]);
        }
        nmo_objectanimation_vtable.destroy(&loaded, NULL, NULL);
    }

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_OBJECTANIMATION;
    truncated->chunk_version = NMO_CHUNK_VERSION4;
    truncated->data_version = 7;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_OBJANIMNEWDATA));
    nmo_vector_t zero = {0};
    ASSERT_EQ(NMO_OK, nmo_chunk_write_vector3(truncated, &zero));
    for (size_t i = 0; i < 4u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(truncated, 0.0f));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated, 0u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        truncated, NMO_OBJECT_ID_NONE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(truncated, 0.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(truncated, 0.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated, 0u));
    for (size_t i = 0; i < 4u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated, 0u));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated, 0u));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_OBJANIMMORPHCOMP));
    nmo_chunk_close(truncated);

    /* The arena and the block of the one allocation the deserializer makes
     * before it finds the chunk truncated. */
    fail_after_allocator_state_t allocator_state = {
        .allocation_count = 0,
        .allowed_allocations = 2,
    };
    nmo_allocator_t failing_allocator = nmo_allocator_custom(
        fail_after_alloc, fail_after_free, &allocator_state);
    nmo_arena_t *failing_arena = nmo_arena_create(&failing_allocator, 1);
    ASSERT_NOT_NULL(failing_arena);
    nmo_deserialize_context_t failing_context =
        nmo_deserialize_context_create(
            failing_arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_objectanimation_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_objectanimation_vtable.create(
        &failed, NULL, NULL));
    failed.flags = 0x12345678u;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_objectanimation_deserialize(
        &failed, truncated, NULL, &failing_context));
    ASSERT_EQ(0x12345678u, failed.flags);
    ASSERT_NULL(failed.morph_normals_sizes);
    ASSERT_NULL(failed.morph_normals_data);
    ASSERT_EQ(2u, allocator_state.allocation_count);

    nmo_objectanimation_vtable.destroy(&source, NULL, NULL);
    nmo_objectanimation_vtable.destroy(&failed, NULL, NULL);
    nmo_arena_destroy(failing_arena);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, objectanimation_per_key_morph_sections_without_keys_are_ignored) {
    /* RCKObjectAnimation::Load reads MORPHCOMP and MORPHNORMALS only when it
     * has a morph controller; without morph keys it loads the object and
     * ignores them. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_OBJECTANIMATION;
    chunk->chunk_version = NMO_CHUNK_VERSION4;
    chunk->data_version = 7;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, CK_STATESAVE_OBJANIMNEWDATA));
    nmo_vector_t zero = {0};
    ASSERT_EQ(NMO_OK, nmo_chunk_write_vector3(chunk, &zero));
    for (size_t i = 0; i < 4u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, 0.0f));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(chunk, NMO_OBJECT_ID_NONE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, 0.0f));
    for (size_t i = 0; i < 4u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0u));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0u));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, CK_STATESAVE_OBJANIMMORPHCOMP));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 4u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0x11223344u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, CK_STATESAVE_OBJANIMMORPHNORMALS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 4u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0x55667788u));
    nmo_chunk_close(chunk);

    nmo_objectanimation_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_objectanimation_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_objectanimation_deserialize(
        &loaded, chunk, NULL, &deserialize_context));
    ASSERT_EQ(CKOBJANIM_FORMAT_NEWDATA, loaded.format);
    ASSERT_EQ(0u, loaded.morph_comp_count);
    ASSERT_EQ(0u, loaded.morph_normals_count);
    nmo_objectanimation_vtable.destroy(&loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, animation_refs_round_trip_and_failure_is_atomic);
    REGISTER_TEST(chunk_id_remap, keyedanimation_sections_round_trip_independently);
    REGISTER_TEST(chunk_id_remap, animation_sections_do_not_borrow_following_identifiers);
    REGISTER_TEST(chunk_id_remap, objectanimation_refs_round_trip_and_failure_is_atomic);
    REGISTER_TEST(chunk_id_remap, objectanimation_sections_do_not_borrow_following_identifiers);
    REGISTER_TEST(chunk_id_remap, objectanimation_newdata_morph_normals_are_bounded);
    REGISTER_TEST(chunk_id_remap, objectanimation_per_key_morph_sections_without_keys_are_ignored);
TEST_MAIN_END()

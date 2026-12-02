#ifndef NMO_SCHEMA_TEST_HELPERS_H
#define NMO_SCHEMA_TEST_HELPERS_H

#include "../../test_framework.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_id_remap.h"
#include "format/nmo_chunk_context.h"
#include "object/nmo_ref.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_behaviorio_schemas.h"
#include "object/builtin/nmo_behaviorlink_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_character_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_attributemanager_schemas.h"
#include "object/builtin/nmo_messagemanager_schemas.h"
#include "object/builtin/nmo_interfaceobjectmanager_schemas.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_light_schemas.h"
#include "object/builtin/nmo_targetcamera_schemas.h"
#include "object/builtin/nmo_targetlight_schemas.h"
#include "object/builtin/nmo_kinematicchain_schemas.h"
#include "object/builtin/nmo_grid_schemas.h"
#include "object/builtin/nmo_layer_schemas.h"
#include "object/builtin/nmo_sprite_schemas.h"
#include "object/builtin/nmo_spritetext_schemas.h"
#include "object/builtin/nmo_texture_schemas.h"
#include "object/builtin/nmo_curve_schemas.h"
#include "object/builtin/nmo_sprite3d_schemas.h"
#include "object/builtin/nmo_sound_schemas.h"
#include "object/builtin/nmo_2dentity_schemas.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_place_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "object/builtin/nmo_synchro_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_patchmesh_schemas.h"
#include "object/builtin/nmo_animation_schemas.h"
#include "object/builtin/nmo_sceneobject_schemas.h"
#include "object/builtin/nmo_rendercontext_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "object/nmo_manager_guids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_statesave_ids.h"
#include "object/nmo_serialize_context.h"
#include "object/nmo_deserialize_context.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_object_types.h"
#include "format/nmo_object.h"
#include "core/nmo_arena.h"
#include "core/nmo_allocator.h"
#include "type/nmo_type_system.h"
#include "type/nmo_type_runtime.h"
#include "type/nmo_operations.h"
#include "type/nmo_reflection.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static inline void *beobject_fail_alloc(void *user_data, size_t size,
                                        size_t alignment) {
    (void)user_data;
    (void)size;
    (void)alignment;
    return NULL;
}

static inline void beobject_fail_free(void *user_data, void *ptr) {
    (void)user_data;
    (void)ptr;
}

typedef struct fail_after_allocator_state {
    size_t allocation_count;
    size_t allowed_allocations;
} fail_after_allocator_state_t;

static inline void *fail_after_alloc(void *user_data, size_t size,
                                     size_t alignment) {
    fail_after_allocator_state_t *state =
        (fail_after_allocator_state_t *)user_data;
    if (state->allocation_count >= state->allowed_allocations) return NULL;
    state->allocation_count++;
    nmo_allocator_t allocator = nmo_allocator_default();
    return nmo_alloc(&allocator, size, alignment);
}

static inline void fail_after_free(void *user_data, void *ptr) {
    (void)user_data;
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_free(&allocator, ptr);
}

static inline nmo_chunk_t *make_texture_chunk(nmo_arena_t *arena) {
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    if (chunk == NULL) return NULL;
    chunk->class_id = NMO_CID_TEXTURE;
    chunk->data_version = 7;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    return nmo_chunk_start_write(chunk) == NMO_OK ? chunk : NULL;
}

static inline nmo_chunk_t *begin_legacy_mesh_chunk(
    nmo_arena_t *arena, uint32_t data_version, uint32_t mesh_flags) {
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    if (chunk == NULL) return NULL;
    chunk->class_id = NMO_CID_MESH;
    chunk->data_version = data_version;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    if (nmo_chunk_start_write(chunk) != NMO_OK ||
        nmo_chunk_write_identifier(chunk, CK_STATESAVE_MESHFLAGS) != NMO_OK ||
        nmo_chunk_write_dword(chunk, mesh_flags) != NMO_OK) {
        return NULL;
    }
    return chunk;
}

static inline void write_floats(nmo_chunk_t *chunk, const float *values,
                                size_t count) {
    for (size_t i = 0; i < count; ++i) {
        nmo_chunk_write_float(chunk, values[i]);
    }
}

#endif /* NMO_SCHEMA_TEST_HELPERS_H */

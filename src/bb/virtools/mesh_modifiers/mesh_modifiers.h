/** @file mesh_modifiers.h Shared Mesh Modifiers block helpers. */

#ifndef NMO_BB_VIRTOOLS_MESH_MODIFIERS_H
#define NMO_BB_VIRTOOLS_MESH_MODIFIERS_H

#include "../../block_util.h"
#include "core/nmo_allocator_util.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "engine/sdk/nmo_engine_mesh_edit.h"
#include "object/nmo_class_ids.h"

static inline bool is_3d_entity(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return nmo_engine_object_is_derived_from(engine, id, NMO_CID_3DENTITY);
}

static inline bool mesh_exists(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return nmo_engine_mesh_vertex_count(engine, id) >= 0;
}

static inline nmo_object_id_t entity_target_mesh(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, nmo_engine_block_target(b));
    return nmo_engine_mesh_prepare(engine, mesh) ? mesh : 0;
}

static inline nmo_object_id_t mesh_local_object(const nmo_engine_block_t *b, int pos)
{
    nmo_object_id_t id = 0;
    nmo_engine_block_get_local_value(b, pos, &id, sizeof(id));
    return id;
}

static inline nmo_vector_t input_vector(nmo_engine_block_t *b, int pos, float x, float y, float z)
{
    nmo_vector_t value = {x, y, z};
    nmo_engine_block_get_input_value(b, pos, &value, sizeof(value));
    return value;
}

static inline bool bb_duplicate_mesh_with_suffix(nmo_engine_t *engine, nmo_object_id_t owner,
                                                 nmo_object_id_t mesh, const char *suffix,
                                                 nmo_object_id_t *duplicate)
{
    nmo_allocator_t *alloc = nmo_engine_host_allocator(engine);
    const char *name = nmo_engine_object_name(engine, mesh);
    size_t length = name != NULL ? strlen(name) : 0;
    size_t tail = strlen(suffix) + 1;
    char *combined = (char *)nmo_alloc(alloc, length + tail, 0u);
    if (combined == NULL) {
        return false;
    }
    memcpy(combined, name != NULL ? name : "", length);
    memcpy(combined + length, suffix, tail);
    *duplicate = nmo_engine_mesh_duplicate(engine, owner, mesh, combined);
    nmo_free(alloc, combined);
    return true;
}

nmo_status_t bb_virtools_register_mesh_modifiers(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_mesh_deformers(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_mesh_morphers(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_mesh_geometry(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_mesh_lod(nmo_engine_t *engine);

#endif /* NMO_BB_VIRTOOLS_MESH_MODIFIERS_H */

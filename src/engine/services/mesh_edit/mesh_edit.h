/**
 * @file services/mesh_edit/mesh_edit.h
 * @brief The mesh module (src/engine/mesh/) as the rest of the engine reaches it:
 *        mesh handles for geometry edits and the mesh states runtime editors read.
 */
#ifndef ENG_SERVICES_MESH_EDIT_MESH_EDIT_H
#define ENG_SERVICES_MESH_EDIT_MESH_EDIT_H
#include "../../engine_internal.h"
#include "../../objects/material/material.h"
#include "../../objects/mesh/mesh.h"
#include "../../objects/texture/texture.h"
#include "object/builtin/nmo_mesh_schemas.h"

/* services/mesh_edit/waves.c */
eng_mesh_handle_t *eng_deformation_mesh(nmo_engine_t *engine, nmo_object_id_t entity, uint32_t *count);
/* services/mesh_edit/shading.c */
int32_t eng_add_mesh_uv_channel(nmo_engine_t *engine, eng_mesh_handle_t *copy, nmo_object_id_t material);

/* services/mesh_edit/edit.c */
nmo_mesh_state_t *eng_mesh_edit_state(const nmo_engine_t *engine, nmo_object_id_t mesh);
const nmo_vertex_t *eng_mesh_edit_vertices(const nmo_engine_t *engine, nmo_object_id_t mesh, uint32_t *count);
uint32_t eng_mesh_edit_vertex_count(const nmo_engine_t *engine, nmo_object_id_t mesh);

#endif /* ENG_SERVICES_MESH_EDIT_MESH_EDIT_H */

/** @file mesh_edit_internal.h Shared access used by runtime mesh editors. */

#ifndef NMO_MESH_EDIT_INTERNAL_H
#define NMO_MESH_EDIT_INTERNAL_H

#include "../engine_internal.h"
#include "object/builtin/nmo_mesh_schemas.h"

nmo_mesh_state_t *eng_mesh_edit_state(const nmo_engine_t *engine, nmo_object_id_t mesh);
const nmo_vertex_t *eng_mesh_edit_vertices(const nmo_engine_t *engine, nmo_object_id_t mesh, uint32_t *count);
uint32_t eng_mesh_edit_vertex_count(const nmo_engine_t *engine, nmo_object_id_t mesh);

#endif /* NMO_MESH_EDIT_INTERNAL_H */

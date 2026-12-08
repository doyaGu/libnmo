#ifndef NMO_MESH_OPTIMIZE_INTERNAL_H
#define NMO_MESH_OPTIMIZE_INTERNAL_H

#include "object/builtin/nmo_mesh_schemas.h"

uint32_t nmo_mesh_optimize_count_material_switches(const nmo_face_t *faces, uint32_t face_count);
size_t nmo_mesh_optimize_table_capacity(size_t n);
bool nmo_mesh_optimize_states_equal(const nmo_mesh_state_t *a, const nmo_mesh_state_t *b);

#endif

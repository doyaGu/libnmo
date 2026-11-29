/** @file deformation_mesh.h Live mesh access for geometry edits. */
#ifndef NMO_ENGINE_DEFORMATION_MESH_H
#define NMO_ENGINE_DEFORMATION_MESH_H
#include "../engine_internal.h"
eng_mesh_copy_t *eng_deformation_mesh(nmo_engine_t *engine, nmo_object_id_t entity, uint32_t *count);
int32_t eng_add_mesh_uv_channel(nmo_engine_t *engine, eng_mesh_copy_t *copy, nmo_object_id_t material);
#endif

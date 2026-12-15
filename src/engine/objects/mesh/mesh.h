/**
 * @file objects/mesh/mesh.h
 * @brief Meshes as blocks change them, the world's: the handles blocks change
 *        them through, their channels, material groups and normals, and the
 *        meshes of a 3D entity (objects/mesh/meshes.c).
 */

#ifndef ENG_OBJECTS_MESH_MESH_H
#define ENG_OBJECTS_MESH_MESH_H

#include "../../kernel/base/base.h"
#include "../../kernel/entity3d/transform.h"
#include "engine/nmo_engine_render.h"
#include "object/builtin/nmo_mesh_schemas.h"

/*
 * A mesh's handle for the blocks that change it, made the first time one does or the normals
 * had to be built: the world's vertices (with the normals CK rebuilds on load when the file
 * stored none), its version and its channels. Its vertices, colors, faces, groups, flags and
 * sphere are the world's.
 */
typedef struct eng_mesh_handle {
    nmo_allocator_t *storage;
    nmo_object_id_t mesh;
    /* the world's vertices, writable, as eng_mesh_handle() last gave them */
    nmo_vertex_t *vertices;
    uint32_t version;   /* bumped by each change */
    /* The world's channels as the frame reads them (eng_mesh_channels_changed()), each one's uvs
       NULL when it uses the mesh's own; change them through the eng_mesh_channel_* calls */
    nmo_array_t /* nmo_engine_channel_t */ channels;
} eng_mesh_handle_t;

/* The mesh module's state is managed via ENG_MANAGER_SLOT_MESHES in meshes.c. */
/* The version a mesh a block just changed takes, so the frame redraws it from its data */
uint32_t eng_mesh_next_version(nmo_engine_t *engine);
/* Material group `group` takes `material` (0 for none), as a mesh made at run time sets it (the
   sky's); false for no mesh or no such group */
bool eng_mesh_set_group_material(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t group,
                                 nmo_object_id_t material);
/* Assign the leading groups in order with one writable world lookup. */
bool eng_mesh_set_group_materials(nmo_engine_t *engine, nmo_object_id_t mesh,
                                  const nmo_object_id_t *materials, int32_t count);
/* Every vertex takes color `argb`, and specular color `*specular` when given; a new version when
   that changed something. False for no mesh or out of memory */
bool eng_mesh_fill_colors(nmo_engine_t *engine, nmo_object_id_t mesh, uint32_t argb, const uint32_t *specular);


/* The mesh's handle, made the first time a block changes the mesh or the frame needs its normals or
   channels; its vertices are the world's, writable, from then on. NULL for no CKMesh */
eng_mesh_handle_t *eng_mesh_handle(nmo_engine_t *engine, nmo_object_id_t mesh);
/* The mesh's handle when it has one, made by nothing */
eng_mesh_handle_t *eng_mesh_handle_find(const nmo_engine_t *engine, nmo_object_id_t mesh);
bool eng_copy_mesh_values(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy);
/* CKMesh::GetChannelByMaterial; -1 for none */
int32_t eng_mesh_channel(const eng_mesh_handle_t *handle, nmo_object_id_t material);
/* The handle's channels made the world's again (each change of them below calls it) */
void eng_mesh_channels_changed(nmo_engine_t *engine, eng_mesh_handle_t *handle);
/* CKMesh::AddChannel(material, FALSE) in the world: the mesh's UVs, every face (its bit set on
   each face's channel mask); -1 out of memory */
int32_t eng_mesh_add_channel(nmo_engine_t *engine, eng_mesh_handle_t *handle, nmo_object_id_t material);
/* CKMesh::RemoveChannel: the faces' channel bits past it move down one */
void eng_mesh_remove_channel(nmo_engine_t *engine, eng_mesh_handle_t *handle, int32_t channel);
/* A channel's blends, activity (VXCHANNEL_ACTIVE) and lighting (not VXCHANNEL_NOTLIT), the world's */
void eng_mesh_channel_set_blend(nmo_engine_t *engine, eng_mesh_handle_t *handle, int32_t channel,
                                int32_t source_blend, int32_t dest_blend);
void eng_mesh_channel_set_material(nmo_engine_t *engine, eng_mesh_handle_t *handle, int32_t channel,
                                   nmo_object_id_t material);
void eng_mesh_channel_set_active(nmo_engine_t *engine, eng_mesh_handle_t *handle, int32_t channel, bool active);
void eng_mesh_channel_set_lit(nmo_engine_t *engine, eng_mesh_handle_t *handle, int32_t channel, bool lit);
/* A channel's UVs of its own, the world's, to change, two floats per vertex: a file's copied into
   the world, else zero ones made, the first time; NULL for no such channel or no vertices */
float *eng_mesh_channel_uvs_mut(nmo_engine_t *engine, eng_mesh_handle_t *handle, int32_t channel);
/* CKMesh::ApplyGlobalMaterial: every face in the group of `material`, made when missing.
   False when `mesh` is none. */
bool eng_mesh_apply_material(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_object_id_t material);
/* CKMesh::SetFaceMaterial: face `face` in the group of `material`, made when missing. False when
   `mesh` is none or has no such face. */
bool eng_mesh_set_face_material(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t face,
                                nmo_object_id_t material);
/* CKMesh::ReplaceMaterial: the group of `old_material` takes `new_material` (its faces move
   to that group when it is the first, and to the first when there is no new material). */
bool eng_mesh_replace_material(nmo_engine_t *engine, nmo_object_id_t mesh,
                               nmo_object_id_t old_material, nmo_object_id_t new_material);
/* The mesh's state to change, and the arena for its arrays when `out_arena`; NULL for no mesh.
   The arena first: making the state writable may move it */
nmo_mesh_state_t *eng_mesh_state_mut(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_arena_t **out_arena);
/* The mesh's faces, the world's, to change (a file's copied into the world the first time); NULL
   for a mesh without faces */
nmo_face_t *eng_mesh_faces_mut(nmo_engine_t *engine, nmo_object_id_t mesh);
/* Whether the mesh is prelit (VXMESH_PRELITMODE); false for no mesh */
bool eng_mesh_prelit(const nmo_engine_t *engine, nmo_object_id_t mesh);
/* The mesh's VXMESH_FLAGS with `set` set and `clear` cleared; false for no mesh */
bool eng_mesh_set_flags(nmo_engine_t *engine, nmo_object_id_t mesh, uint32_t set, uint32_t clear);
/* CKMesh::ModifierVertexMove(rebuild_normals, TRUE) once a block moved the mesh's vertices: the
   vertex and face normals from the faces when `rebuild_normals`, the bounding sphere, a new version */
void eng_mesh_vertices_moved(nmo_engine_t *engine, eng_mesh_handle_t *handle, bool rebuild_normals);
/* CKMesh::BuildFaceNormals of the mesh's vertices */
void eng_mesh_build_face_normals(nmo_engine_t *engine, eng_mesh_handle_t *handle);
/* CKMesh::LoadVertices of the mesh's initial value: its document's vertices and colors back in
   the world's (the vertex normals built when the file has none; a mesh made at run time keeps
   its own); the caller then calls eng_mesh_vertices_moved() */
void eng_mesh_reset_vertices(nmo_engine_t *engine, eng_mesh_handle_t *handle);
/* The mesh's vertex colors, the world's, to change (a file's copied, or white ones made, the
   first time); NULL for no vertices */
uint32_t *eng_mesh_colors_mut(nmo_engine_t *engine, eng_mesh_handle_t *handle);
/* The mesh's vertex specular colors (CKMesh::GetSpecularColorsPtr), the world's, to change (black
   ones made for a file without them); NULL for no vertices */
uint32_t *eng_mesh_speculars_mut(nmo_engine_t *engine, eng_mesh_handle_t *handle);
/* The mesh's vertices become `count` taken from `sources` (vertex i from sources[i], a new zeroed
   white one for -1; sources NULL: vertex i from vertex i): positions, normals, UVs (the
   channels' too), colors and weights, the world's. Faces are left alone. False on
   failure (nothing changed). */
bool eng_mesh_remap_vertices(nmo_engine_t *engine, nmo_object_id_t mesh, const int32_t *sources, int32_t count);
/* CKMesh::SetVertexCount: the vertices kept, new ones zeroed and white; fewer drop the faces and
   lines that lose a vertex */
bool eng_mesh_set_vertex_count(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t count);
/* CKMesh::SetFaceCount: the faces kept, new ones of vertex 0 in material group 0 on every
   channel, with no normal */
bool eng_mesh_set_face_count(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t count);
/* CKMesh::DissociateAllFaces: each face corner a vertex of its own (lines keep their ends);
   nothing past 65536 corners */
bool eng_mesh_dissociate_faces(nmo_engine_t *engine, nmo_object_id_t mesh);
/* CKContext::CopyObject of a mesh, made in `model`'s document so `model` can take it: the
   source's vertices, colors, faces and material groups as they are now (a material of another
   document left out; no channels). 0 on failure */
nmo_object_id_t eng_mesh_duplicate(nmo_engine_t *engine, nmo_object_id_t model, nmo_object_id_t source,
                                   const char *name);
/* CKMesh::GetTextureCoordinatesPtr: the UVs of `channel` (-1 the mesh's own, which a channel
   without UVs of its own shares), two floats every `*stride` bytes for `*count` vertices;
   NULL for no such channel or no vertices. */
float *eng_mesh_uvs(nmo_engine_t *engine, eng_mesh_handle_t *handle, int32_t channel, size_t *stride,
                    int32_t *count);
/* CKMesh::SetLitMode (VX_PRELITMESH 0, VX_LITMESH 1). False when `mesh` is none. */
bool eng_mesh_set_lit_mode(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t mode);
/* CKContext::CreateObject(CKCID_MESH) then SetVertexCount and SetFaceCount: zeroed vertices,
   white vertex colors, no specular, faces of vertex 0 in no material group; the state is the
   caller's to fill before the mesh renders. 0 out of memory */
nmo_object_id_t eng_create_mesh(nmo_engine_t *engine, const char *name, int32_t vertex_count,
                                int32_t face_count, nmo_mesh_state_t **out_state);
/* CK3dEntity::SetCurrentMesh, for a mesh of the entity's own document or of objects made in it
   at run time (a created entity takes a created mesh); 0 for none. False when it cannot refer
   to it. */
/* CK3dEntity::GetMeshCount and GetMesh: the entity's meshes (its file's, then blocks') */
int32_t eng_entity_mesh_count(nmo_engine_t *engine, nmo_object_id_t entity);
nmo_object_id_t eng_entity_mesh_at(nmo_engine_t *engine, nmo_object_id_t entity, int32_t index);
/* CK3dEntity::AddMesh (once; a mesh it can refer to) and RemoveMesh (when it was the current
   one, the first left is, none without one); false when nothing was done */
bool eng_entity_add_mesh(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t mesh);
bool eng_entity_remove_mesh(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t mesh);
/* CKMesh::GetBaryCenter and GetRadius, in the mesh's space; false for no mesh */
void eng_mesh_set_sphere(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_vector_t center, float radius);
void eng_mesh_set_bounds(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_vector_t center, float radius,
                         nmo_vector_t box_min, nmo_vector_t box_max);
void eng_mesh_mark_box_dirty(nmo_engine_t *engine, nmo_object_id_t mesh);
bool eng_mesh_sphere(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_vector_t *center, float *radius);

/* The module's manager, which src/engine/modules.c adds to every engine */
extern const eng_manager_desc_t eng_meshes_desc;

/* Free what a mesh's handle owns (its channel view) */
void eng_release_mesh_handle(eng_mesh_handle_t *handle);

const nmo_mesh_state_t *eng_mesh_state(const nmo_engine_t *engine, nmo_object_id_t mesh);
bool eng_mesh_transparent(nmo_engine_t *engine, nmo_object_id_t mesh,
                          const nmo_mesh_state_t *state);


/* The module's object kind, which src/engine/modules.c adds to every engine */
extern const eng_object_kind_t eng_mesh_kind;

#endif /* ENG_OBJECTS_MESH_MESH_H */

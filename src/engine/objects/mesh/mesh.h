/**
 * @file objects/mesh/mesh.h
 * @brief Meshes as blocks change them: the run time copies of file meshes,
 *        their channels, material groups and normals, meshes made at run
 *        time, and the meshes of a 3D entity (objects/mesh/meshes.c).
 */

#ifndef ENG_OBJECTS_MESH_MESH_H
#define ENG_OBJECTS_MESH_MESH_H

#include "../../kernel/base/base.h"
#include "../../kernel/entity3d/transform.h"
#include "engine/nmo_engine_render.h"
#include "object/builtin/nmo_mesh_schemas.h"

/* A mesh made at run time (TT Sky's), with what CKMesh would hold */
typedef struct eng_mesh {
    nmo_object_id_t id;
    int32_t vertex_count;
    nmo_vertex_t *vertices;
    uint32_t *colors;
    uint32_t *speculars; /* the prelit vertices' specular colors; NULL for black */
    uint32_t version;    /* eng_mesh_next_version() when a block changes its colors */
    int32_t face_count;
    uint16_t *indices;
    nmo_face_t *faces;
    int32_t material_count;
    nmo_object_id_t *materials;
    bool prelit;
} eng_mesh_t;
/*
 * A file mesh as it is at run time: its vertices (with the normals CK
 * rebuilds on load when the file stored none) and colors, once a block
 * changed them or the normals had to be built.
 */
typedef struct eng_mesh_copy {
    nmo_allocator_t *storage;
    nmo_object_id_t mesh;
    nmo_vertex_t *vertices;
    uint32_t *colors;   /* NULL: the file's */
    uint32_t *speculars; /* the vertices' specular colors; NULL: the file's */
    bool prelit;
    uint32_t version;   /* bumped by each change */
    bool geometry_changed;
    nmo_vector_t bary_center;
    float radius;
    /* Its material channels: the file's, then the ones blocks added; each channel's
       uvs (owned) are NULL when it uses the mesh's own */
    ENG_VEC(nmo_engine_channel_t) channels;
    /* Its faces and material groups once a block changed them (ApplyGlobalMaterial,
       ReplaceMaterial); NULL: the file's. Each group is its material, 0 for none. */
    nmo_face_t *faces;
    nmo_object_id_t *groups;
    int32_t group_count;
    uint32_t flags; /* VXMESH_FLAGS as blocks set them (wrap, forced transparency) */
} eng_mesh_copy_t;

/* The mesh module's state (the engine's meshes): the meshes the engine made, and the file meshes
   blocks changed */
typedef struct eng_meshes {
    ENG_VEC(eng_mesh_t) meshes;
    ENG_VEC(eng_mesh_copy_t) mesh_copies;
    uint32_t version; /* the last version a changed mesh took */
} eng_meshes_t;
/* The version a mesh a block just changed takes, so the frame redraws it from its data */
uint32_t eng_mesh_next_version(nmo_engine_t *engine);
/* A new mesh the engine makes, zeroed, for object `id`; NULL out of memory */
eng_mesh_t *eng_engine_mesh_add(nmo_engine_t *engine, nmo_object_id_t id);


/* A file mesh's run time copy, made the first time a block changes it; NULL for no CKMesh */
eng_mesh_copy_t *eng_mesh_copy(nmo_engine_t *engine, nmo_object_id_t mesh);
/* Look up a mesh copy without allocating one. */
eng_mesh_copy_t *eng_mesh_copy_find(const nmo_engine_t *engine, nmo_object_id_t mesh);
bool eng_copy_mesh_values(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy);
/* CKMesh::GetChannelByMaterial; -1 for none */
int32_t eng_mesh_channel(const eng_mesh_copy_t *copy, nmo_object_id_t material);
/* CKMesh::AddChannel(material, FALSE): UVs of its own, every face; -1 out of memory */
int32_t eng_mesh_add_channel(eng_mesh_copy_t *copy, nmo_object_id_t material);
/* UV storage owned by a mutable mesh channel, two floats per vertex. */
float *eng_mesh_alloc_uvs(const eng_mesh_copy_t *copy, size_t vertices);
void eng_mesh_remove_channel(eng_mesh_copy_t *copy, int32_t channel);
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
/* The copy's faces, copied from the file the first time; NULL for a mesh without faces. */
nmo_face_t *eng_mesh_copy_faces(nmo_engine_t *engine, eng_mesh_copy_t *copy);
/* CKMesh::ModifierVertexMove(rebuild_normals, TRUE) once a block moved the copy's vertices: the
   vertex and face normals from the faces when `rebuild_normals`, the bounding sphere, a new version */
void eng_mesh_vertices_moved(nmo_engine_t *engine, eng_mesh_copy_t *copy, bool rebuild_normals);
/* CKMesh::BuildFaceNormals of the copy's vertices */
void eng_mesh_build_face_normals(nmo_engine_t *engine, eng_mesh_copy_t *copy);
/* CKMesh::LoadVertices of the mesh's initial value: the file's vertices and colors back in the
   copy (the vertex normals built when the file has none); the caller then calls
   eng_mesh_vertices_moved() */
void eng_mesh_reset_vertices(nmo_engine_t *engine, eng_mesh_copy_t *copy);
/* The copy's vertex colors, copied from the file the first time; NULL for no vertices */
uint32_t *eng_mesh_copy_colors(nmo_engine_t *engine, eng_mesh_copy_t *copy);
/* The copy's vertex specular colors (CKMesh::GetSpecularColorsPtr), copied from the file the
   first time; NULL for no vertices */
uint32_t *eng_mesh_copy_speculars(nmo_engine_t *engine, eng_mesh_copy_t *copy);
/* The mesh's vertices become `count` taken from `sources` (vertex i from sources[i], a new zeroed
   white one for -1; sources NULL: vertex i from vertex i): positions, normals, UVs (the
   channels' too), colors and weights, in the state and its copy. Faces are left alone. False on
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
float *eng_mesh_uvs(nmo_engine_t *engine, eng_mesh_copy_t *copy, int32_t channel, size_t *stride,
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
bool eng_mesh_sphere(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_vector_t *center, float *radius);

/* The module's manager, which src/engine/modules.c adds to every engine */
extern const eng_manager_desc_t eng_meshes_desc;

/* Free what a mesh's run time copy owns */
void eng_release_mesh_copy(eng_mesh_copy_t *copy);

const nmo_mesh_state_t *eng_mesh_state(const nmo_engine_t *engine, nmo_object_id_t mesh);
bool eng_mesh_transparent(nmo_engine_t *engine, nmo_object_id_t mesh,
                          const nmo_mesh_state_t *state);

/* A mesh the engine made (a sky's), as it renders it; NULL for none */
eng_mesh_t *eng_render_mesh(nmo_engine_t *engine, nmo_object_id_t id);

/* The module's object kind, which src/engine/modules.c adds to every engine */
extern const eng_object_kind_t eng_mesh_kind;

#endif /* ENG_OBJECTS_MESH_MESH_H */

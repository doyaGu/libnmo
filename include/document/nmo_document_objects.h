#ifndef NMO_DOCUMENT_OBJECTS_H
#define NMO_DOCUMENT_OBJECTS_H

#include "document/nmo_document.h"
#include "core/nmo_error.h"

#include <stdbool.h>
#include <stddef.h>

#define NMO_DOCUMENT_OBJECTS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_DOCUMENT_OBJECTS_API_TIER NMO_API_TIER_STABLE_CONSUMER

#ifdef __cplusplus
extern "C" {
#endif

/*
 * The objects of a document by id, for callers that do not hold object
 * pointers (a binding to another language). An id that names no object gives
 * NULL, 0 or NMO_ERR_NOT_FOUND.
 */

/** @brief Number of objects in the document. */
NMO_API size_t nmo_document_object_count(const nmo_document_t *document);

/** @brief Id of the object at index (file order); 0 past the end. */
NMO_API nmo_object_id_t nmo_document_object_at(const nmo_document_t *document, size_t index);

/** @brief Name of an object; NULL for none. Valid until the object is renamed or removed. */
NMO_API const char *nmo_document_object_name(const nmo_document_t *document, nmo_object_id_t id);

/** @brief Class id of an object; 0 for none. */
NMO_API nmo_class_id_t nmo_document_object_class(const nmo_document_t *document, nmo_object_id_t id);

/** Borrow a read-only schema layer of an object, NULL for a missing object,
 * unloaded state or unrelated layer. The state and any nested buffers belong
 * to the document. Do not retain them across edits or document release. */
NMO_API const void *nmo_document_object_state(const nmo_document_t *document, nmo_object_id_t id,
                                              nmo_class_id_t layer);

/** @brief Name of a class ("CK3dObject"); NULL when the document's types do not know it. */
NMO_API const char *nmo_document_class_name(const nmo_document_t *document, nmo_class_id_t class_id);

/** @brief Id of a class by name; 0 when the document's types do not know it. */
NMO_API nmo_class_id_t nmo_document_class_id(const nmo_document_t *document, const char *name);

/** @brief Whether class_id is base_id or derives from it. */
NMO_API bool nmo_document_class_is_derived(
    const nmo_document_t *document,
    nmo_class_id_t class_id,
    nmo_class_id_t base_id);

/**
 * @brief An object and its fields as JSON, as `nmo object export` writes one.
 *
 * {"id", "class_id", "class_name", "name", "fields": [...]}; each field has
 * its name, the GUID of the class that declares it, and its value. An object
 * without a state (a document loaded with NMO_LOAD_PROFILE_OBJECTS, before
 * nmo_document_load_object_state()) has no fields.
 *
 * @param out_json Receives the text; free it with nmo_document_free_json()
 * @param out_size Optional: its length
 */
NMO_API nmo_status_t nmo_document_object_json(
    nmo_document_t *document,
    nmo_object_id_t id,
    char **out_json,
    size_t *out_size);

/**
 * @brief Write object fields given as JSON, as `nmo object import` reads it.
 *
 * {"objects": [{"id", "fields": [{"name", "owner_type_guid", "value"}]}]},
 * the form nmo_document_object_json() gives an object in. The objects must
 * exist; the edit is one document edit, undone as a whole on failure. A
 * document loaded with a partial profile gives NMO_ERR_INVALID_STATE.
 *
 * @param out_fields_written Optional
 */
NMO_API nmo_status_t nmo_document_import_json(
    nmo_document_t *document,
    const char *json,
    size_t size,
    size_t *out_fields_written);

/** @brief Free text from nmo_document_object_json(). */
NMO_API void nmo_document_free_json(char *json);

/**
 * @brief Borrowed read-only binary geometry view of a CKMesh object.
 *
 * Pointers remain valid while the document is alive and the mesh is unmodified.
 * Each vertex packs 8 contiguous floats: position (x,y,z), normal (x,y,z), uv (u,v).
 */
typedef struct nmo_document_mesh_view {
    uint32_t flags;
    uint32_t vertex_count;
    uint32_t face_count;
    uint32_t material_group_count;
    const float *vertices;          /**< vertex_count * 8 floats, or NULL when vertex_count == 0 */
    const uint16_t *face_indices;   /**< face_count * 3 uint16_t indices, or NULL when face_count == 0 */
} nmo_document_mesh_view_t;

/**
 * @brief Inspect a CKMesh object's vertex/index arrays without JSON serialization.
 *
 * Returns NMO_ERR_NOT_FOUND when id is absent, and NMO_ERR_INVALID_STATE when
 * the object is not a CKMesh or has no loaded state.
 */
NMO_API nmo_status_t nmo_document_mesh_view(
    const nmo_document_t *document,
    nmo_object_id_t id,
    nmo_document_mesh_view_t *out_view);

/**
 * @brief Copy each face's material-group index (0 when faces have no group array).
 *
 * Requires `count >= face_count` (returns NMO_ERR_BUFFER_OVERRUN if too small).
 */
NMO_API nmo_status_t nmo_document_mesh_face_materials(
    const nmo_document_t *document,
    nmo_object_id_t id,
    uint32_t *out_material_groups,
    size_t count);

/**
 * @brief Copy each material group's runtime CKMaterial object ID (0 for none).
 *
 * Requires `count >= material_group_count` (returns NMO_ERR_BUFFER_OVERRUN if too small).
 */
NMO_API nmo_status_t nmo_document_mesh_materials(
    const nmo_document_t *document,
    nmo_object_id_t id,
    nmo_object_id_t *out_material_ids,
    size_t count);

/**
 * @brief Read-only binary view of a CK3dEntity (or derived class such as CK3dObject).
 */
typedef struct nmo_document_entity3d_view {
    float world_matrix[16];     /**< 4x4 row-major world transformation matrix */
    uint32_t visibility_flags;  /**< CKObject visibility flags (NMO_CKOBJECT_VISIBLE, etc.) */
    uint32_t entity_flags;      /**< CK_3DENTITY flags */
    uint32_t moveable_flags;    /**< VX_MOVEABLE flags */
    nmo_object_id_t current_mesh_id; /**< Runtime ID of current CKMesh (0 if none) */
    nmo_object_id_t parent_id;       /**< Runtime ID of parent CK3dEntity (0 if none) */
} nmo_document_entity3d_view_t;

/**
 * @brief Inspect a CK3dEntity (or derived class) transform, visibility, and mesh reference.
 *
 * Returns NMO_ERR_NOT_FOUND when id is absent, and NMO_ERR_INVALID_STATE when
 * the object does not derive from CK3dEntity or has no loaded state.
 */
NMO_API nmo_status_t nmo_document_entity3d_view(
    const nmo_document_t *document,
    nmo_object_id_t id,
    nmo_document_entity3d_view_t *out_view);

/**
 * @brief Copy a CKGroup's member runtime object IDs without JSON serialization.
 *
 * When `out_member_ids` is NULL, writes the member count to `out_total_count`
 * (if non-NULL) and returns NMO_OK. Otherwise requires `count >= total`
 * (returning NMO_ERR_BUFFER_OVERRUN if too small).
 */
NMO_API nmo_status_t nmo_document_group_members(
    const nmo_document_t *document,
    nmo_object_id_t id,
    nmo_object_id_t *out_member_ids,
    size_t count,
    size_t *out_total_count);

#ifdef __cplusplus
}
#endif

#endif /* NMO_DOCUMENT_OBJECTS_H */

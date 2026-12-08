/**
 * @file serializer_layout.c
 * @brief Validation and mesh ordering for the save layout.
 */

#include "serializer_layout_internal.h"
#include "core/nmo_path.h"
#include "document/nmo_document_file_state.h"
#include "document/nmo_save_options.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_mesh_optimize.h"

#include <stdalign.h>
#include <stdlib.h>
#include <string.h>

nmo_status_t nmo_save_validate_included_files(
    const nmo_document_t *document, uint32_t flags)
{
    if ((flags & NMO_SAVE_STRIP_INCLUDED_FILES) != 0u) return NMO_OK;
    uint32_t count = 0u;
    const nmo_included_file_t *files = nmo_document_get_included_files(document, &count);
    for (uint32_t i = 0u; i < count; ++i) {
        const nmo_included_file_t *entry = &files[i];
        const char *name = nmo_path_basename(entry->name != NULL ? entry->name : "");
        const bool metadata_only = (entry->attributes & NMO_INCLUDED_FILE_ATTR_METADATA_ONLY) != 0u;
        if (strlen(name) > INT32_MAX ||
            (!metadata_only && entry->data != NULL && entry->size > INT32_MAX)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "Included file lengths exceed the signed wire range");
        }
    }
    return NMO_OK;
}

typedef struct save_mesh_cluster_entry {
    nmo_object_t *obj;
    uint32_t vertex_count;
    uint32_t face_count;
    uint32_t material_group_count;
    uint64_t content_hash;
    size_t original_slot;
} save_mesh_cluster_entry_t;

static int save_mesh_cluster_cmp(const void *a, const void *b)
{
    const save_mesh_cluster_entry_t *ea = (const save_mesh_cluster_entry_t *)a;
    const save_mesh_cluster_entry_t *eb = (const save_mesh_cluster_entry_t *)b;
    if (ea->vertex_count != eb->vertex_count) {
        return ea->vertex_count < eb->vertex_count ? -1 : 1;
    }
    if (ea->face_count != eb->face_count) {
        return ea->face_count < eb->face_count ? -1 : 1;
    }
    if (ea->material_group_count != eb->material_group_count) {
        return ea->material_group_count < eb->material_group_count ? -1 : 1;
    }
    if (ea->content_hash != eb->content_hash) {
        return ea->content_hash < eb->content_hash ? -1 : 1;
    }
    return ea->original_slot < eb->original_slot ? -1 :
           (ea->original_slot > eb->original_slot ? 1 : 0);
}

/* Permute only CKMesh slots so identical (e.g. unshareable Shadow) and
 * similar-sized meshes sit adjacent inside zlib's 32 KiB sliding window. */
nmo_status_t nmo_save_cluster_mesh_objects(
    nmo_arena_t *arena, nmo_object_t **objects, size_t object_count,
    nmo_object_t ***out_ordered)
{
    size_t mesh_count = 0u;
    for (size_t i = 0u; i < object_count; ++i) {
        nmo_object_t *obj = objects[i];
        if (obj != NULL && obj->class_id == NMO_CID_MESH &&
            nmo_object_get_state(obj) != NULL) {
            mesh_count++;
        }
    }
    if (mesh_count <= 1u) {
        *out_ordered = objects;
        return NMO_OK;
    }

    nmo_object_t **ordered = (nmo_object_t **)nmo_arena_alloc(
        arena, object_count * sizeof(*ordered), alignof(nmo_object_t *));
    size_t *slots = (size_t *)nmo_arena_alloc(
        arena, mesh_count * sizeof(*slots), alignof(size_t));
    save_mesh_cluster_entry_t *entries = (save_mesh_cluster_entry_t *)nmo_arena_alloc(
        arena, mesh_count * sizeof(*entries), alignof(save_mesh_cluster_entry_t));
    if (!ordered || !slots || !entries) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "Mesh cluster layout allocation failed");
    }

    memcpy(ordered, objects, object_count * sizeof(*ordered));
    size_t k = 0u;
    for (size_t i = 0u; i < object_count; ++i) {
        nmo_object_t *obj = ordered[i];
        if (obj != NULL && obj->class_id == NMO_CID_MESH) {
            const nmo_mesh_state_t *ms = (const nmo_mesh_state_t *)nmo_object_get_state(obj);
            if (ms != NULL) {
                slots[k] = i;
                entries[k].obj = obj;
                entries[k].vertex_count = ms->vertex_count;
                entries[k].face_count = ms->face_count;
                entries[k].material_group_count = ms->material_group_count;
                entries[k].content_hash = nmo_mesh_content_hash(ms);
                entries[k].original_slot = i;
                k++;
            }
        }
    }

    qsort(entries, mesh_count, sizeof(*entries), save_mesh_cluster_cmp);
    for (size_t i = 0u; i < mesh_count; ++i) {
        ordered[slots[i]] = entries[i].obj;
    }
    *out_ordered = ordered;
    return NMO_OK;
}

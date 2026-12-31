/**
 * @file document_objects.c
 * @brief The objects of a document by id
 */

#include "document/nmo_document_objects.h"
#include "document_internal.h"
#include "../export/export_json_util_internal.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_context.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_object_summary.h"
#include "object/nmo_ref.h"
#include "document/nmo_document_edit.h"
#include "type/nmo_type_query.h"
#include "yyjson.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(sizeof(nmo_vertex_t) == 8u * sizeof(float),
               "nmo_vertex_t must pack 8 contiguous floats (pos3, normal3, uv2)");
_Static_assert(offsetof(nmo_vertex_t, position) == 0u,
               "nmo_vertex_t.position must start at offset 0");
_Static_assert(offsetof(nmo_vertex_t, normal) == 3u * sizeof(float),
               "nmo_vertex_t.normal must follow position");
_Static_assert(offsetof(nmo_vertex_t, uv) == 6u * sizeof(float),
               "nmo_vertex_t.uv must follow normal");

static const nmo_object_t *document_object(const nmo_document_t *document, nmo_object_id_t id)
{
    const nmo_object_repository_t *repo = document != NULL ? nmo_document_get_repository(document) : NULL;
    return repo && id != NMO_OBJECT_ID_NONE ? nmo_object_repository_read_by_id(repo, id) : NULL;
}

static const nmo_type_registry_t *document_types(const nmo_document_t *document)
{
    nmo_context_t *ctx = document != NULL ? nmo_document_get_context(document) : NULL;
    return ctx != NULL ? nmo_context_get_type_registry(ctx) : NULL;
}

const void *nmo_document_object_state(const nmo_document_t *document, nmo_object_id_t id,
                                      nmo_class_id_t layer)
{
    const nmo_object_t *object = document_object(document, id);
    if (!object || !layer) return NULL;
    nmo_class_id_t own = nmo_object_get_class_id(object);
    if (own == layer) return nmo_object_read_state(object);
    const nmo_type_registry_t *types = document_types(document);
    if (!types || !nmo_document_class_is_derived(document, own, layer)) return NULL;
    return nmo_object_get_ancestor_state(object, nmo_type_query_find_by_class_id(types, layer),
                                         nmo_type_query_find_by_class_id(types, own));
}

size_t nmo_document_object_count(const nmo_document_t *document)
{
    const nmo_object_repository_t *repo = document != NULL ? nmo_document_get_repository(document) : NULL;
    return repo != NULL ? nmo_object_repository_get_count(repo) : 0u;
}

nmo_object_id_t nmo_document_object_at(const nmo_document_t *document, size_t index)
{
    const nmo_object_repository_t *repo = document != NULL ? nmo_document_get_repository(document) : NULL;
    const nmo_object_t *object = repo != NULL && index < nmo_object_repository_get_count(repo)
        ? nmo_object_repository_read_at(repo, index) : NULL;
    return object != NULL ? nmo_object_get_id(object) : NMO_OBJECT_ID_NONE;
}

const char *nmo_document_object_name(const nmo_document_t *document, nmo_object_id_t id)
{
    const nmo_object_t *object = document_object(document, id);
    return object != NULL ? nmo_object_get_name(object) : NULL;
}

nmo_class_id_t nmo_document_object_class(const nmo_document_t *document, nmo_object_id_t id)
{
    const nmo_object_t *object = document_object(document, id);
    return object != NULL ? nmo_object_get_class_id(object) : 0;
}

const char *nmo_document_class_name(const nmo_document_t *document, nmo_class_id_t class_id)
{
    const nmo_type_registry_t *types = document_types(document);
    return types != NULL ? nmo_type_query_class_name_from_id(types, class_id) : NULL;
}

nmo_class_id_t nmo_document_class_id(const nmo_document_t *document, const char *name)
{
    const nmo_type_registry_t *types = document_types(document);
    return types != NULL && name != NULL ? nmo_type_query_class_id_from_name(types, name) : 0;
}

bool nmo_document_class_is_derived(
    const nmo_document_t *document,
    nmo_class_id_t class_id,
    nmo_class_id_t base_id)
{
    const nmo_type_registry_t *types = document_types(document);
    return types != NULL && nmo_type_query_class_is_derived_from(types, class_id, base_id);
}

nmo_status_t nmo_document_object_json(
    nmo_document_t *document,
    nmo_object_id_t id,
    char **out_json,
    size_t *out_size)
{
    if (out_json != NULL) *out_json = NULL;
    if (out_size != NULL) *out_size = 0;
    if (document == NULL || out_json == NULL) return NMO_ERR_INVALID_ARGUMENT;
    nmo_object_t *object = nmo_object_repository_find_by_id(nmo_document_internal_repository(document), id);
    if (object == NULL) return NMO_ERR_NOT_FOUND;

    yyjson_mut_doc *doc = yyjson_mut_doc_new(NULL);
    yyjson_mut_val *root = doc != NULL ? yyjson_mut_obj(doc) : NULL;
    yyjson_mut_val *holder = doc != NULL ? yyjson_mut_obj(doc) : NULL;
    if (root == NULL || holder == NULL) {
        yyjson_mut_doc_free(doc);
        return NMO_ERR_NOMEM;
    }
    yyjson_mut_doc_set_root(doc, root);
    const nmo_class_id_t class_id = nmo_object_get_class_id(object);
    const char *class_name = nmo_document_class_name(document, class_id);
    const char *name = nmo_object_get_name(object);
    yyjson_mut_obj_add_uint(doc, root, "id", id);
    yyjson_mut_obj_add_uint(doc, root, "class_id", class_id);
    if (class_name != NULL && !nmo_json_add_str_safe(doc, root, "class_name", class_name)) {
        yyjson_mut_doc_free(doc);
        return NMO_ERR_NOMEM;
    }
    if (name != NULL && !nmo_json_add_str_safe(doc, root, "name", name)) {
        yyjson_mut_doc_free(doc);
        return NMO_ERR_NOMEM;
    }

    /* The fields as the object export writes them */
    nmo_summary_config_t config = nmo_summary_config_default();
    config.resolve_object_refs = true;
    config.format_enum_names = true;
    config.format_flags_names = true;
    nmo_summary_output_t output = {
        .stream = NULL,
        .json_doc = doc,
        .json_data = holder,
        .is_json = true,
        .colorize = false,
        .ctx = nmo_document_get_context(document),
        .document = document,
    };
    yyjson_mut_val *fields = NULL;
    if (nmo_object_summary_with_config(object, &output, &config)) {
        fields = yyjson_mut_obj_get(holder, "fields");
    }
    yyjson_mut_obj_add_val(doc, root, "fields", fields != NULL ? fields : yyjson_mut_arr(doc));

    size_t size = 0;
    char *json = yyjson_mut_write(doc, YYJSON_WRITE_ALLOW_INVALID_UNICODE, &size);
    yyjson_mut_doc_free(doc);
    if (json == NULL) return NMO_ERR_NOMEM;
    *out_json = json;
    if (out_size != NULL) *out_size = size;
    return NMO_OK;
}

static nmo_status_t document_mesh_state(
    const nmo_document_t *document,
    nmo_object_id_t id,
    const nmo_mesh_state_t **out_state)
{
    *out_state = NULL;
    if (document == NULL) return NMO_ERR_INVALID_ARGUMENT;
    const nmo_object_t *object = document_object(document, id);
    if (object == NULL) return NMO_ERR_NOT_FOUND;
    const nmo_class_id_t class_id = nmo_object_get_class_id(object);
    if (class_id != NMO_CID_MESH &&
        !nmo_document_class_is_derived(document, class_id, NMO_CID_MESH)) {
        return NMO_ERR_INVALID_STATE;
    }
    const nmo_mesh_state_t *state = (const nmo_mesh_state_t *)nmo_object_read_state(object);
    if (state == NULL) return NMO_ERR_INVALID_STATE;
    *out_state = state;
    return NMO_OK;
}

nmo_status_t nmo_document_mesh_view(
    const nmo_document_t *document,
    nmo_object_id_t id,
    nmo_document_mesh_view_t *out_view)
{
    if (out_view != NULL) memset(out_view, 0, sizeof(*out_view));
    if (document == NULL || out_view == NULL) return NMO_ERR_INVALID_ARGUMENT;
    const nmo_mesh_state_t *state = NULL;
    nmo_status_t status = document_mesh_state(document, id, &state);
    if (status != NMO_OK) return status;

    out_view->flags = state->flags;
    out_view->vertex_count = state->vertices != NULL ? state->vertex_count : 0u;
    out_view->face_count = state->face_vertex_indices != NULL ? state->face_count : 0u;
    out_view->material_group_count =
        state->material_groups != NULL ? state->material_group_count : 0u;
    out_view->vertices =
        out_view->vertex_count > 0u ? (const float *)(const void *)state->vertices : NULL;
    out_view->face_indices =
        out_view->face_count > 0u ? state->face_vertex_indices : NULL;
    return NMO_OK;
}

nmo_status_t nmo_document_mesh_face_materials(
    const nmo_document_t *document,
    nmo_object_id_t id,
    uint32_t *out_material_groups,
    size_t count)
{
    if (document == NULL) return NMO_ERR_INVALID_ARGUMENT;
    const nmo_mesh_state_t *state = NULL;
    nmo_status_t status = document_mesh_state(document, id, &state);
    if (status != NMO_OK) return status;

    const size_t face_count = state->face_vertex_indices != NULL ? state->face_count : 0u;
    if (face_count == 0u) return NMO_OK;
    if (out_material_groups == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (count < face_count) return NMO_ERR_BUFFER_OVERRUN;
    for (size_t i = 0; i < face_count; ++i) {
        out_material_groups[i] = state->faces != NULL ? state->faces[i].material_group_idx : 0u;
    }
    return NMO_OK;
}

nmo_status_t nmo_document_mesh_materials(
    const nmo_document_t *document,
    nmo_object_id_t id,
    nmo_object_id_t *out_material_ids,
    size_t count)
{
    if (document == NULL) return NMO_ERR_INVALID_ARGUMENT;
    const nmo_mesh_state_t *state = NULL;
    nmo_status_t status = document_mesh_state(document, id, &state);
    if (status != NMO_OK) return status;

    const size_t mat_count = state->material_groups != NULL ? state->material_group_count : 0u;
    if (mat_count == 0u) return NMO_OK;
    if (out_material_ids == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (count < mat_count) return NMO_ERR_BUFFER_OVERRUN;
    for (size_t i = 0; i < mat_count; ++i) {
        out_material_ids[i] = nmo_ref_runtime_id(&state->material_groups[i].material);
    }
    return NMO_OK;
}

nmo_status_t nmo_document_entity3d_view(
    const nmo_document_t *document,
    nmo_object_id_t id,
    nmo_document_entity3d_view_t *out_view)
{
    if (out_view != NULL) memset(out_view, 0, sizeof(*out_view));
    if (document == NULL || out_view == NULL) return NMO_ERR_INVALID_ARGUMENT;
    const nmo_object_t *object = document_object(document, id);
    if (object == NULL) return NMO_ERR_NOT_FOUND;
    const nmo_class_id_t class_id = nmo_object_get_class_id(object);
    if (class_id != NMO_CID_3DENTITY &&
        !nmo_document_class_is_derived(document, class_id, NMO_CID_3DENTITY)) {
        return NMO_ERR_INVALID_STATE;
    }
    const nmo_3dentity_state_t *state = (const nmo_3dentity_state_t *)nmo_object_read_state(object);
    if (state == NULL) return NMO_ERR_INVALID_STATE;

    memcpy(out_view->world_matrix, state->world_matrix, sizeof(out_view->world_matrix));
    out_view->visibility_flags = state->base.base.base.base.visibility_flags;
    out_view->entity_flags = state->entity_flags;
    out_view->moveable_flags = state->moveable_flags;
    out_view->current_mesh_id = nmo_ref_runtime_id(&state->current_mesh);
    out_view->parent_id = nmo_ref_runtime_id(&state->parent);
    return NMO_OK;
}

nmo_status_t nmo_document_group_members(
    const nmo_document_t *document,
    nmo_object_id_t id,
    nmo_object_id_t *out_member_ids,
    size_t count,
    size_t *out_total_count)
{
    if (out_total_count != NULL) *out_total_count = 0u;
    if (document == NULL) return NMO_ERR_INVALID_ARGUMENT;
    const nmo_object_t *object = document_object(document, id);
    if (object == NULL) return NMO_ERR_NOT_FOUND;
    const nmo_class_id_t class_id = nmo_object_get_class_id(object);
    if (class_id != NMO_CID_GROUP &&
        !nmo_document_class_is_derived(document, class_id, NMO_CID_GROUP)) {
        return NMO_ERR_INVALID_STATE;
    }
    const nmo_group_state_t *state = (const nmo_group_state_t *)nmo_object_read_state(object);
    if (state == NULL) return NMO_ERR_INVALID_STATE;

    const size_t total = state->object_ids.count;
    if (out_total_count != NULL) *out_total_count = total;
    if (out_member_ids == NULL || total == 0u) return NMO_OK;
    if (count < total) return NMO_ERR_BUFFER_OVERRUN;
    const nmo_ref_t *refs = (const nmo_ref_t *)state->object_ids.data;
    for (size_t i = 0; i < total; ++i) {
        out_member_ids[i] = refs != NULL ? nmo_ref_runtime_id(&refs[i]) : NMO_OBJECT_ID_NONE;
    }
    return NMO_OK;
}

nmo_status_t nmo_document_import_json(
    nmo_document_t *document,
    const char *json,
    size_t size,
    size_t *out_fields_written)
{
    if (out_fields_written != NULL) *out_fields_written = 0;
    if (document == NULL || json == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (nmo_document_is_partial_load(document)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "A document loaded with a partial profile cannot be edited");
    }
    nmo_import_result_t result;
    memset(&result, 0, sizeof(result));
    nmo_status_t status = nmo_object_edit_import_json(document, json, size, 0u, &result);
    if (status == NMO_OK && result.errors > 0) status = NMO_ERR_VALIDATION_FAILED;
    if (out_fields_written != NULL) *out_fields_written = result.fields_written;
    return status;
}

void nmo_document_free_json(char *json)
{
    free(json);
}

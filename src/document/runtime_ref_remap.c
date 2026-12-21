#include "nmo_runtime_kernel.h"

#include "format/nmo_chunk_api.h"
#include "format/nmo_id_remap.h"
#include "format/nmo_interface_chunk.h"
#include "format/nmo_object.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_class_ids.h"
#include "../object/mutable_refs_internal.h"
#include "object/builtin/nmo_animation_schemas.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_character_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_grid_schemas.h"
#include "object/builtin/nmo_interfaceobjectmanager_schemas.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/builtin/nmo_place_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_reflection.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_runtime.h"
#include "type/nmo_type_system.h"
#include "core/nmo_array.h"
#include "document_internal.h"

#include <string.h>

/* ---- ID remap lookup ------------------------------------------------------------------------------------------ */

/* Where a remapped ID comes from: a copy's ID table, or a caller's function that maps every
   ID (its 0 included) */
typedef struct runtime_id_map {
    const nmo_id_remap_t *table;
    nmo_object_id_map_fn map;
    void *user;
    /* Parameter sub-chunks are left to the caller. */
    bool skip_parameter_subchunks;
    /* Told of each reference to an object its slot does not expect, which
       keeps the index it was read with and so cannot be mapped */
    void (*mismatched)(void *user, nmo_object_id_t id);
} runtime_id_map_t;

/* Whether `remap` maps the object `ref` refers to */
static bool runtime_ref_follows(const runtime_id_map_t *remap, const nmo_ref_t *ref)
{
    if (ref->state == NMO_REF_CLASS_MISMATCH && remap != NULL && remap->mismatched != NULL) {
        remap->mismatched(remap->user, ref->id);
    }
    return ref->state == NMO_REF_RESOLVED;
}

static bool runtime_lookup_mapping(
    const runtime_id_map_t *remap,
    nmo_object_id_t old_id,
    nmo_object_id_t *out_new_id)
{
    if (remap == NULL || out_new_id == NULL || old_id == NMO_OBJECT_ID_NONE) {
        return false;
    }
    if (remap->table == NULL) {
        *out_new_id = remap->map(remap->user, old_id);
        return true;
    }
    return nmo_id_remap_lookup_id(remap->table, old_id, out_new_id) == NMO_OK;
}

static nmo_object_id_t runtime_remap_layout_id(nmo_object_id_t id, void *user)
{
    const runtime_id_map_t *remap = user;
    nmo_object_id_t mapped;
    return runtime_lookup_mapping(remap, id, &mapped) ? mapped : id;
}

static bool runtime_resolve_remapped_ref(
    const void *context,
    const nmo_ref_t *ref,
    nmo_class_id_t expected_class_id,
    nmo_object_id_t *out_replacement_id)
{
    (void)expected_class_id;
    if (ref == NULL || !runtime_ref_follows(context, ref)) return false;
    return runtime_lookup_mapping(
        (const runtime_id_map_t *)context, ref->id, out_replacement_id);
}

/* ---- Ref-field remap callback ------------------------------------------------------------------------ */

typedef struct runtime_ref_remap_ctx {
    const runtime_id_map_t *remap;
    const nmo_type_descriptor_t *type;
    void *instance;
    nmo_status_t status;
} runtime_ref_remap_ctx_t;

static bool runtime_remap_ref_field(
    void *user_data,
    const nmo_type_field_t *field,
    const void *field_ptr)
{
    (void)field_ptr;

    runtime_ref_remap_ctx_t *ctx = (runtime_ref_remap_ctx_t *)user_data;
    if (ctx == NULL || field == NULL || ctx->instance == NULL) {
        if (ctx != NULL) ctx->status = NMO_ERR_INVALID_ARGUMENT;
        return false;
    }

    if (!nmo_field_is_ref(field)) {
        return true;
    }

    if (!nmo_field_is_array(field)) {
        if (field->size == sizeof(nmo_ref_t)) {
            nmo_ref_t *ref = (nmo_ref_t *)nmo_field_get_ptr(
                ctx->instance, field);
            if (ref != NULL && runtime_ref_follows(ctx->remap, ref)) {
                nmo_object_id_t mapped = NMO_OBJECT_ID_NONE;
                if (runtime_lookup_mapping(ctx->remap, ref->id, &mapped)) {
                    ref->id = mapped;
                }
            }
            return true;
        }
        if (field->size == sizeof(nmo_object_id_t)) {
            nmo_object_id_t *id_ptr = (nmo_object_id_t *)nmo_field_get_ptr(ctx->instance, field);
            if (id_ptr != NULL && *id_ptr != NMO_OBJECT_ID_NONE) {
                nmo_object_id_t mapped = NMO_OBJECT_ID_NONE;
                if (runtime_lookup_mapping(ctx->remap, *id_ptr, &mapped)) {
                    *id_ptr = mapped;
                }
            }
        }
        return true;
    }

    if (field->size == sizeof(nmo_array_t)) {
        nmo_array_t *arr = (nmo_array_t *)nmo_field_get_ptr(ctx->instance, field);
        if (arr == NULL) {
            ctx->status = NMO_ERR_INVALID_ARGUMENT;
            return false;
        }
        if (nmo_field_uses_ref_records(field)) {
            if (((arr->element_size != 0 || arr->count > 0) &&
                 arr->element_size != sizeof(nmo_ref_t)) ||
                (arr->count > 0 && arr->data == NULL)) {
                ctx->status = NMO_ERR_VALIDATION_FAILED;
                return false;
            }
            if (arr->count == 0) return true;
            nmo_ref_t *refs = (nmo_ref_t *)arr->data;
            for (size_t i = 0; i < arr->count; ++i) {
                nmo_object_id_t mapped = NMO_OBJECT_ID_NONE;
                if (runtime_ref_follows(ctx->remap, &refs[i]) &&
                    runtime_lookup_mapping(ctx->remap, refs[i].id, &mapped)) {
                    refs[i].id = mapped;
                }
            }
            return true;
        }
        if (((arr->element_size != 0 || arr->count > 0) &&
             arr->element_size != sizeof(nmo_object_id_t)) ||
            (arr->count > 0 && arr->data == NULL)) {
            ctx->status = NMO_ERR_VALIDATION_FAILED;
            return false;
        }
        if (arr->count == 0) return true;

        nmo_object_id_t *ids = (nmo_object_id_t *)arr->data;
        for (size_t i = 0; i < arr->count; i++) {
            nmo_object_id_t mapped = NMO_OBJECT_ID_NONE;
            if (runtime_lookup_mapping(ctx->remap, ids[i], &mapped)) {
                ids[i] = mapped;
            }
        }
        return true;
    }

    if (field->size == sizeof(void *)) {
        if (nmo_field_uses_ref_records(field)) {
            nmo_ref_t **refs_ptr = (nmo_ref_t **)nmo_field_get_ptr(
                ctx->instance, field);
            if (refs_ptr == NULL) {
                ctx->status = NMO_ERR_INVALID_ARGUMENT;
                return false;
            }
            uint32_t count = 0;
            if (nmo_field_resolve_count(
                    ctx->type, field, ctx->instance, &count) != NMO_OK) {
                ctx->status = NMO_ERR_VALIDATION_FAILED;
                return false;
            }
            if (count > 0 && *refs_ptr == NULL) {
                ctx->status = NMO_ERR_VALIDATION_FAILED;
                return false;
            }
            if (count == 0) return true;
            for (uint32_t i = 0; i < count; ++i) {
                nmo_object_id_t mapped = NMO_OBJECT_ID_NONE;
                if (runtime_ref_follows(ctx->remap, &(*refs_ptr)[i]) &&
                    runtime_lookup_mapping(
                        ctx->remap, (*refs_ptr)[i].id, &mapped)) {
                    (*refs_ptr)[i].id = mapped;
                }
            }
            return true;
        }
        nmo_object_id_t **ids_ptr = (nmo_object_id_t **)nmo_field_get_ptr(ctx->instance, field);
        if (ids_ptr == NULL) {
            ctx->status = NMO_ERR_INVALID_ARGUMENT;
            return false;
        }

        uint32_t count = 0;
        if (nmo_field_resolve_count(ctx->type, field, ctx->instance, &count) != NMO_OK) {
            ctx->status = NMO_ERR_VALIDATION_FAILED;
            return false;
        }
        if (count > 0 && *ids_ptr == NULL) {
            ctx->status = NMO_ERR_VALIDATION_FAILED;
            return false;
        }
        if (count == 0) return true;

        nmo_object_id_t *ids = *ids_ptr;
        for (uint32_t i = 0; i < count; i++) {
            nmo_object_id_t mapped = NMO_OBJECT_ID_NONE;
            if (runtime_lookup_mapping(ctx->remap, ids[i], &mapped)) {
                ids[i] = mapped;
            }
        }
    }

    return true;
}

/* ---- Base-instance resolution ------------------------------------------------------------------------ */

static nmo_status_t runtime_remap_behavior_refs(
    nmo_behavior_state_t *state,
    const runtime_id_map_t *remap)
{
    if (state == NULL) return NMO_OK;
    nmo_array_t *arrays[] = {
        &state->sub_behaviors,
        &state->sub_behavior_links,
        &state->operations,
        &state->in_parameters,
        &state->out_parameters,
        &state->local_parameters,
        &state->inputs,
        &state->outputs,
    };
    const size_t array_count = sizeof(arrays) / sizeof(arrays[0]);
    for (size_t i = 0; i < array_count; ++i) {
        if ((arrays[i]->count > 0 && arrays[i]->data == NULL) ||
            ((arrays[i]->element_size != 0 || arrays[i]->count > 0) &&
             arrays[i]->element_size != sizeof(nmo_behavior_ref_t))) {
            return NMO_ERR_VALIDATION_FAILED;
        }
    }
    for (size_t i = 0; i < array_count; ++i) {
        nmo_behavior_ref_t *refs = NMO_ARRAY_DATA(
            nmo_behavior_ref_t, arrays[i]);
        for (size_t j = 0; j < arrays[i]->count; ++j) {
            nmo_object_id_t mapped = NMO_OBJECT_ID_NONE;
            if (runtime_ref_follows(remap, &refs[j].ref) &&
                runtime_lookup_mapping(remap, refs[j].ref.id, &mapped)) {
                refs[j].ref.id = mapped;
            }
        }
    }
    return NMO_OK;
}

static nmo_status_t runtime_remap_beobject_attributes(
    nmo_beobject_state_t *state,
    const runtime_id_map_t *remap)
{
    if (state == NULL) return NMO_OK;
    if ((state->attributes.count > 0 && state->attributes.data == NULL) ||
        (state->attributes.element_size != 0 &&
         state->attributes.element_size != sizeof(nmo_beobject_attribute_t)) ||
        (state->attributes.count > 0 &&
         state->attributes.element_size != sizeof(nmo_beobject_attribute_t)) ||
        (state->legacy_attributes.count > 0 &&
         state->legacy_attributes.data == NULL) ||
        (state->legacy_attributes.element_size != 0 &&
         state->legacy_attributes.element_size !=
             sizeof(nmo_beobject_legacy_attribute_t)) ||
        (state->legacy_attributes.count > 0 &&
         state->legacy_attributes.element_size !=
             sizeof(nmo_beobject_legacy_attribute_t))) {
        return NMO_ERR_VALIDATION_FAILED;
    }

    nmo_beobject_attribute_t *attributes = NMO_ARRAY_DATA(
        nmo_beobject_attribute_t, &state->attributes);
    for (size_t i = 0; i < state->attributes.count; ++i) {
        nmo_object_id_t mapped = NMO_OBJECT_ID_NONE;
        if (runtime_ref_follows(remap, &attributes[i].parameter) &&
            runtime_lookup_mapping(
                remap, attributes[i].parameter.id, &mapped)) {
            attributes[i].parameter.id = mapped;
        }
    }

    nmo_beobject_legacy_attribute_t *legacy_attributes = NMO_ARRAY_DATA(
        nmo_beobject_legacy_attribute_t, &state->legacy_attributes);
    for (size_t i = 0; i < state->legacy_attributes.count; ++i) {
        nmo_object_id_t mapped = NMO_OBJECT_ID_NONE;
        if (runtime_ref_follows(remap, &legacy_attributes[i].parameter) &&
            runtime_lookup_mapping(
                remap, legacy_attributes[i].parameter.id, &mapped)) {
            legacy_attributes[i].parameter.id = mapped;
        }
    }
    return NMO_OK;
}

static nmo_status_t runtime_remap_grid_layers(
    nmo_grid_state_t *state,
    const runtime_id_map_t *remap)
{
    if (state == NULL) return NMO_OK;
    if (state->layers.element_size != sizeof(nmo_grid_layer_t) ||
        (state->layers.count > 0 && state->layers.data == NULL)) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    nmo_grid_layer_t *layers = NMO_ARRAY_DATA(
        nmo_grid_layer_t, &state->layers);
    for (size_t i = 0; i < state->layers.count; ++i) {
        nmo_object_id_t mapped = NMO_OBJECT_ID_NONE;
        if (runtime_ref_follows(remap, &layers[i].ref) &&
            runtime_lookup_mapping(remap, layers[i].ref.id, &mapped)) {
            layers[i].ref.id = mapped;
        }
    }
    return NMO_OK;
}

static nmo_status_t runtime_remap_place_refs(
    nmo_place_state_t *state,
    const runtime_id_map_t *remap)
{
    if (state == NULL) return NMO_OK;
    if (state->portals.element_size != sizeof(nmo_place_portal_entry_t) ||
        (state->portals.count > 0 && state->portals.data == NULL)) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    nmo_place_portal_entry_t *entries = NMO_ARRAY_DATA(
        nmo_place_portal_entry_t, &state->portals);
    for (size_t i = 0; i < state->portals.count; ++i) {
        nmo_ref_t *refs[] = {&entries[i].place, &entries[i].portal};
        for (size_t j = 0; j < 2; ++j) {
            nmo_object_id_t mapped = NMO_OBJECT_ID_NONE;
            if (runtime_ref_follows(remap, refs[j]) &&
                runtime_lookup_mapping(remap, refs[j]->id, &mapped)) {
                refs[j]->id = mapped;
            }
        }
    }
    return NMO_OK;
}

static nmo_status_t runtime_remap_3dentity_skin_refs(
    nmo_3dentity_state_t *state,
    const runtime_id_map_t *remap)
{
    if (state == NULL || state->skin == NULL) return NMO_OK;
    nmo_3dentity_skin_t *skin = state->skin;
    if (skin->bone_count > 0 && skin->bones == NULL) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    for (uint32_t i = 0; i < skin->bone_count; ++i) {
        nmo_ref_t *ref = &skin->bones[i].bone;
        nmo_object_id_t mapped = NMO_OBJECT_ID_NONE;
        if (runtime_ref_follows(remap, ref) &&
            runtime_lookup_mapping(remap, ref->id, &mapped)) {
            ref->id = mapped;
        }
    }
    return NMO_OK;
}

static nmo_status_t runtime_validate_dataarray_ref_storage(
    const nmo_dataarray_state_t *state)
{
    if (state == NULL) return NMO_OK;
    if ((state->column_count > 0 && state->column_formats == NULL) ||
        (state->row_count > 0 && state->rows == NULL)) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    for (uint32_t column = 0; column < state->column_count; ++column) {
        switch (state->column_formats[column].type) {
        case CKARRAYTYPE_INT:
        case CKARRAYTYPE_FLOAT:
        case CKARRAYTYPE_STRING:
        case CKARRAYTYPE_OBJECT:
        case CKARRAYTYPE_PARAMETER:
            break;
        default:
            return NMO_ERR_VALIDATION_FAILED;
        }
    }
    for (uint32_t row = 0; row < state->row_count; ++row) {
        if (state->rows[row].column_count != state->column_count ||
            (state->rows[row].column_count > 0 &&
             state->rows[row].cells == NULL)) {
            return NMO_ERR_VALIDATION_FAILED;
        }
    }
    return NMO_OK;
}

static nmo_status_t runtime_remap_dataarray_refs(
    nmo_dataarray_state_t *state,
    const runtime_id_map_t *remap)
{
    if (state == NULL) return NMO_OK;
    NMO_RETURN_IF_ERROR(runtime_validate_dataarray_ref_storage(state));

    for (uint32_t row_index = 0; row_index < state->row_count; ++row_index) {
        nmo_dataarray_row_t *row = &state->rows[row_index];
        for (uint32_t column_index = 0;
             column_index < state->column_count;
             ++column_index) {
            nmo_ref_t *ref = NULL;
            switch (state->column_formats[column_index].type) {
            case CKARRAYTYPE_OBJECT:
                ref = &row->cells[column_index].object_ref;
                break;
            case CKARRAYTYPE_PARAMETER:
                ref = &row->cells[column_index].parameter.ref;
                break;
            case CKARRAYTYPE_INT:
            case CKARRAYTYPE_FLOAT:
            case CKARRAYTYPE_STRING:
                continue;
            default:
                return NMO_ERR_VALIDATION_FAILED;
            }

            nmo_object_id_t mapped = NMO_OBJECT_ID_NONE;
            if (runtime_ref_follows(remap, ref) &&
                runtime_lookup_mapping(remap, ref->id, &mapped)) {
                ref->id = mapped;
            }
        }
    }
    return NMO_OK;
}

/* ---- Public API ---------------------------------------------------------------------------------------------------- */

/* Map a single ID for nmo_parameter_remap_subchunk via runtime_id_map_t. */
static nmo_object_id_t runtime_remap_subchunk_id(void *user, nmo_object_id_t id)
{
    const runtime_id_map_t *remap = (const runtime_id_map_t *)user;
    if (remap == NULL || id == NMO_OBJECT_ID_NONE) {
        return id;
    }
    if (remap->map != NULL) {
        return remap->map(remap->user, id);
    }
    nmo_object_id_t mapped = NMO_OBJECT_ID_NONE;
    return runtime_lookup_mapping(remap, id, &mapped) ? mapped : id;
}

/* Every reference of the instance, its whole type hierarchy, through `remap` */
static nmo_status_t runtime_remap_refs(
    const nmo_type_descriptor_t *type,
    void *instance,
    const runtime_id_map_t *remap)
{
    const nmo_mutable_ref_request_t validate_request = {
        .operation = NMO_MUTABLE_REF_VALIDATE,
        .resolve = NULL,
        .context = NULL,
    };
    NMO_RETURN_IF_ERROR(nmo_mutable_refs_apply(
        type, instance, &validate_request, NULL));

    const nmo_type_descriptor_ext_t *layout = type->ext;
    const bool has_layout = layout != NULL && layout->hierarchy != NULL &&
                            layout->hierarchy_depth > 0;
    const size_t level_count = has_layout ? layout->hierarchy_depth : 1u;

    for (size_t level = level_count; level > 0; --level) {
        const size_t index = level - 1u;
        const nmo_type_descriptor_t *current =
            has_layout ? layout->hierarchy[index] : type;
        const uint32_t offset = has_layout && layout->state_offsets != NULL
            ? layout->state_offsets[index]
            : 0u;
        void *current_instance = (uint8_t *)instance + offset;
        if (current == NULL) continue;
        runtime_ref_remap_ctx_t remap_ctx = {
            .remap = remap,
            .type = current,
            .instance = current_instance,
            .status = NMO_OK,
        };

        nmo_status_t remap_result = nmo_type_foreach_ref_field(
            current,
            current_instance,
            runtime_remap_ref_field,
            &remap_ctx);
        if (remap_result != NMO_OK) {
            return remap_result;
        }
        if (remap_ctx.status != NMO_OK) {
            return remap_ctx.status;
        }

        if (nmo_guid_equals(current->guid, CKPGUID_BEHAVIOR)) {
            nmo_behavior_state_t *behavior = current_instance;
            NMO_RETURN_IF_ERROR(runtime_remap_behavior_refs(behavior, remap));
            if (behavior->interface_data != NULL && behavior->interface_ids_are_runtime) {
                nmo_interface_data_map_ids(behavior->interface_data, runtime_remap_layout_id, (void *)remap);
            }
        }
        if (nmo_guid_equals(current->guid, CKPGUID_BEOBJECT)) {
            NMO_RETURN_IF_ERROR(runtime_remap_beobject_attributes(
                (nmo_beobject_state_t *)current_instance, remap));
        }
        if (nmo_guid_equals(current->guid, CKPGUID_GRID)) {
            NMO_RETURN_IF_ERROR(runtime_remap_grid_layers(
                (nmo_grid_state_t *)current_instance, remap));
        }
        if (nmo_guid_equals(current->guid, CKPGUID_PLACE)) {
            NMO_RETURN_IF_ERROR(runtime_remap_place_refs(
                (nmo_place_state_t *)current_instance, remap));
        }
        if (nmo_guid_equals(current->guid, CKPGUID_3DENTITY)) {
            NMO_RETURN_IF_ERROR(runtime_remap_3dentity_skin_refs(
                (nmo_3dentity_state_t *)current_instance, remap));
        }
        if (nmo_guid_equals(current->guid, CKPGUID_DATAARRAY)) {
            NMO_RETURN_IF_ERROR(runtime_remap_dataarray_refs(
                (nmo_dataarray_state_t *)current_instance, remap));
        }
        if (nmo_guid_equals(current->guid, CKPGUID_PARAMETER)) {
            nmo_parameter_state_t *param = (nmo_parameter_state_t *)current_instance;
            if (param->mode == CKPARAM_MODE_SUBCHUNK && param->subchunk != NULL &&
                !remap->skip_parameter_subchunks) {
                NMO_RETURN_IF_ERROR(nmo_parameter_remap_subchunk(
                    param, param->subchunk->arena,
                    runtime_remap_subchunk_id, (void *)remap));
            }
        }

    }

    const nmo_mutable_ref_request_t remap_request = {
        .operation = NMO_MUTABLE_REF_REMAP,
        .resolve = runtime_resolve_remapped_ref,
        .context = remap,
    };
    return nmo_mutable_refs_apply(type, instance, &remap_request, NULL);
}

nmo_status_t nmo_runtime_remap_copy_refs(
    const nmo_type_runtime_t *type_rt,
    const nmo_type_descriptor_t *type,
    void *instance,
    const nmo_id_remap_t *remap)
{
    if (type_rt == NULL || type_rt->types == NULL || type == NULL || instance == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (remap == NULL || nmo_id_remap_get_count(remap) == 0) {
        return NMO_OK;
    }
    const runtime_id_map_t table = {.table = remap};
    return runtime_remap_refs(type, instance, &table);
}

nmo_status_t nmo_runtime_map_refs(
    const nmo_type_descriptor_t *type,
    void *instance,
    nmo_object_id_map_fn map,
    void *user)
{
    if (type == NULL || instance == NULL || map == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    const runtime_id_map_t function = {.map = map, .user = user};
    return runtime_remap_refs(type, instance, &function);
}

nmo_status_t nmo_runtime_map_refs_but_subchunks(
    const nmo_type_descriptor_t *type,
    void *instance,
    nmo_object_id_map_fn map,
    void (*mismatched)(void *user, nmo_object_id_t id),
    void *user)
{
    if (type == NULL || instance == NULL || map == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    const runtime_id_map_t function = {
        .map = map,
        .user = user,
        .skip_parameter_subchunks = true,
        .mismatched = mismatched,
    };
    return runtime_remap_refs(type, instance, &function);
}

static void clear_behavior_ref_array_chunks(const nmo_array_t *arr)
{
    if (arr == NULL || arr->data == NULL) return;
    const nmo_behavior_ref_t *items = (const nmo_behavior_ref_t *)arr->data;
    for (size_t i = 0u; i < arr->count; ++i) {
        nmo_chunk_clear_file_context_recursive(items[i].chunk);
    }
}

void nmo_runtime_clear_chunk_file_contexts(
    const nmo_type_descriptor_t *type,
    void *instance)
{
    if (type == NULL || instance == NULL) {
        return;
    }
    const nmo_type_descriptor_ext_t *layout = type->ext;
    const bool has_layout = layout != NULL && layout->hierarchy != NULL &&
                            layout->hierarchy_depth > 0;
    const size_t level_count = has_layout ? layout->hierarchy_depth : 1u;

    for (size_t level = level_count; level > 0; --level) {
        const size_t index = level - 1u;
        const nmo_type_descriptor_t *current =
            has_layout ? layout->hierarchy[index] : type;
        const uint32_t offset = has_layout && layout->state_offsets != NULL
            ? layout->state_offsets[index]
            : 0u;
        void *cur = (uint8_t *)instance + offset;
        if (current == NULL) continue;

        if (nmo_guid_equals(current->guid, CKPGUID_PARAMETER)) {
            nmo_chunk_clear_file_context_recursive(
                ((nmo_parameter_state_t *)cur)->subchunk);
        } else if (nmo_guid_equals(current->guid, CKPGUID_BEOBJECT)) {
            const nmo_beobject_state_t *be = (const nmo_beobject_state_t *)cur;
            if (be->attributes.data != NULL) {
                const nmo_beobject_attribute_t *attrs =
                    (const nmo_beobject_attribute_t *)be->attributes.data;
                for (size_t i = 0u; i < be->attributes.count; ++i) {
                    nmo_chunk_clear_file_context_recursive(attrs[i].chunk);
                }
            }
            if (be->legacy_attributes.data != NULL) {
                const nmo_beobject_legacy_attribute_t *lattrs =
                    (const nmo_beobject_legacy_attribute_t *)be->legacy_attributes.data;
                for (size_t i = 0u; i < be->legacy_attributes.count; ++i) {
                    nmo_chunk_clear_file_context_recursive(lattrs[i].chunk);
                }
            }
        } else if (nmo_guid_equals(current->guid, CKPGUID_BEHAVIOR)) {
            const nmo_behavior_state_t *beh = (const nmo_behavior_state_t *)cur;
            nmo_chunk_clear_file_context_recursive(beh->interface_chunk);
            clear_behavior_ref_array_chunks(&beh->sub_behaviors);
            clear_behavior_ref_array_chunks(&beh->sub_behavior_links);
            clear_behavior_ref_array_chunks(&beh->operations);
            clear_behavior_ref_array_chunks(&beh->in_parameters);
            clear_behavior_ref_array_chunks(&beh->out_parameters);
            clear_behavior_ref_array_chunks(&beh->local_parameters);
            clear_behavior_ref_array_chunks(&beh->inputs);
            clear_behavior_ref_array_chunks(&beh->outputs);
        } else if (nmo_guid_equals(current->guid, CKPGUID_LEVEL)) {
            nmo_chunk_clear_file_context_recursive(
                ((const nmo_level_state_t *)cur)->level_scene_chunk);
        } else if (nmo_guid_equals(current->guid, CKPGUID_SCENE)) {
            const nmo_scene_state_t *sc = (const nmo_scene_state_t *)cur;
            if (sc->object_descs.data != NULL) {
                const nmo_scene_object_desc_t *descs =
                    (const nmo_scene_object_desc_t *)sc->object_descs.data;
                for (size_t i = 0u; i < sc->object_descs.count; ++i) {
                    nmo_chunk_clear_file_context_recursive(descs[i].initial_value);
                    nmo_chunk_clear_file_context_recursive(descs[i].reserved);
                }
            }
        } else if (nmo_guid_equals(current->guid, CKPGUID_DATAARRAY)) {
            const nmo_dataarray_state_t *da = (const nmo_dataarray_state_t *)cur;
            for (uint32_t r = 0u; da->rows != NULL && r < da->row_count; ++r) {
                const nmo_dataarray_row_t *row = &da->rows[r];
                for (uint32_t c = 0u; row->cells != NULL && c < da->column_count; ++c) {
                    if (da->column_formats != NULL &&
                        da->column_formats[c].type == CKARRAYTYPE_PARAMETER) {
                        nmo_chunk_clear_file_context_recursive(
                            row->cells[c].parameter.chunk);
                    }
                }
            }
        } else if (nmo_guid_equals(current->guid, CKPGUID_GRID)) {
            const nmo_grid_state_t *grid = (const nmo_grid_state_t *)cur;
            const nmo_grid_layer_t *layers = NMO_ARRAY_DATA(nmo_grid_layer_t, &grid->layers);
            for (size_t i = 0u; layers != NULL && i < grid->layers.count; ++i) {
                nmo_chunk_clear_file_context_recursive(layers[i].chunk);
            }
        } else if (nmo_guid_equals(current->guid, CKPGUID_KEYEDANIMATION)) {
            const nmo_keyedanimation_state_t *ka = (const nmo_keyedanimation_state_t *)cur;
            for (uint32_t i = 0u; ka->subanims != NULL && i < ka->subanim_count; ++i) {
                nmo_chunk_clear_file_context_recursive(ka->subanims[i].chunk);
            }
        } else if (nmo_guid_equals(current->guid, CKPGUID_PARAMETEROPERATION)) {
            const nmo_parameteroperation_state_t *op = (const nmo_parameteroperation_state_t *)cur;
            nmo_chunk_clear_file_context_recursive(op->in1.chunk);
            nmo_chunk_clear_file_context_recursive(op->in2.chunk);
            nmo_chunk_clear_file_context_recursive(op->out.chunk);
        } else if (nmo_guid_equals(current->guid, CKPGUID_CHARACTER)) {
            const nmo_character_state_t *ch = (const nmo_character_state_t *)cur;
            const nmo_character_part_t *parts =
                NMO_ARRAY_DATA(nmo_character_part_t, &ch->body_parts);
            for (size_t i = 0u; parts != NULL && i < ch->body_parts.count; ++i) {
                nmo_chunk_clear_file_context_recursive(parts[i].chunk);
            }
        } else if (nmo_guid_equals(current->guid, CKPGUID_INTERFACEOBJECTMANAGER)) {
            const nmo_interfaceobjectmanager_state_t *iom =
                (const nmo_interfaceobjectmanager_state_t *)cur;
            for (int32_t i = 0; iom->chunks != NULL && i < iom->chunk_count; ++i) {
                nmo_chunk_clear_file_context_recursive(iom->chunks[i]);
            }
        }
    }
}

nmo_status_t nmo_runtime_remap_all_refs(
    nmo_object_repository_t *repo,
    const nmo_type_runtime_t *type_rt,
    uint32_t request_flags)
{
    if (repo == NULL || type_rt == NULL || type_rt->types == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    size_t object_count = nmo_object_repository_get_count(repo);
    for (size_t i = 0; i < object_count; i++) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(repo, i);
        if (obj == NULL || obj->state == NULL) {
            continue;
        }

        const nmo_type_descriptor_t *type = runtime_find_type_for_object(type_rt, obj);
        if (type == NULL || type->vtable == NULL || type->vtable->remap_dependencies == NULL) {
            continue;
        }

        nmo_status_t hook_result = type->vtable->remap_dependencies(obj->state, type, repo);
        if (hook_result != NMO_OK && (request_flags & NMO_RUNTIME_REQUEST_STRICT)) {
            return hook_result;
        }
    }

    return NMO_OK;
}

static bool normalize_id_is_invalid(
    nmo_object_repository_t *repo,
    nmo_object_id_t id)
{
    return id == NMO_OBJECT_ID_INVALID ||
           (id != NMO_OBJECT_ID_NONE &&
            nmo_object_repository_find_by_id(repo, id) == NULL);
}

static bool normalize_id_has_wrong_class(
    nmo_object_repository_t *repo,
    const nmo_type_registry_t *types,
    nmo_object_id_t id,
    nmo_class_id_t expected_class_id)
{
    if (id == NMO_OBJECT_ID_NONE || expected_class_id == 0 || types == NULL) {
        return false;
    }
    const nmo_object_t *target = nmo_object_repository_find_by_id(repo, id);
    return target != NULL && !nmo_type_query_object_is_derived_from_class(
        types, target, expected_class_id);
}

typedef struct runtime_invalid_ref_context {
    nmo_object_repository_t *repo;
    const nmo_type_registry_t *types;
} runtime_invalid_ref_context_t;

static bool runtime_resolve_invalid_ref(
    const void *context,
    const nmo_ref_t *ref,
    nmo_class_id_t expected_class_id,
    nmo_object_id_t *out_replacement_id)
{
    (void)out_replacement_id;
    if (context == NULL || ref == NULL) return false;
    const runtime_invalid_ref_context_t *invalid =
        (const runtime_invalid_ref_context_t *)context;
    const nmo_object_id_t id = nmo_ref_runtime_id(ref);
    return ref->state != NMO_REF_RESOLVED ||
           normalize_id_is_invalid(invalid->repo, id) ||
           normalize_id_has_wrong_class(
               invalid->repo, invalid->types, id, expected_class_id);
}

static nmo_class_id_t normalize_expected_class_for_typed_field(
    const nmo_type_descriptor_t *type,
    const nmo_type_field_t *field)
{
    if (type == NULL || field == NULL || field->name == NULL) return 0;
    const nmo_guid_t guid = type->guid;
    const char *name = field->name;

    if (nmo_guid_equals(guid, CKPGUID_2DENTITY)) {
        if (strcmp(name, "parent") == 0) return NMO_CID_2DENTITY;
        if (strcmp(name, "material") == 0) return NMO_CID_MATERIAL;
    } else if (nmo_guid_equals(guid, CKPGUID_3DENTITY)) {
        if (strcmp(name, "parent") == 0) return NMO_CID_3DENTITY;
        if (strcmp(name, "place") == 0) return NMO_CID_PLACE;
        if (strcmp(name, "current_mesh") == 0 ||
            strcmp(name, "mesh_ids") == 0) return NMO_CID_MESH;
        if (strcmp(name, "animation_ids") == 0) {
            return NMO_CID_OBJECTANIMATION;
        }
    } else if (nmo_guid_equals(guid, CKPGUID_ANIMATION)) {
        if (strcmp(name, "legacy_body_parts") == 0) return NMO_CID_BODYPART;
        if (strcmp(name, "root_entity") == 0) return NMO_CID_3DENTITY;
        if (strcmp(name, "character") == 0) return NMO_CID_CHARACTER;
    } else if (nmo_guid_equals(guid, CKPGUID_KEYEDANIMATION)) {
        if (strcmp(name, "animation_ids") == 0) {
            return NMO_CID_OBJECTANIMATION;
        }
    } else if (nmo_guid_equals(guid, CKPGUID_OBJECTANIMATION)) {
        if (strcmp(name, "entity") == 0) return NMO_CID_3DENTITY;
        if (strcmp(name, "anim1") == 0 || strcmp(name, "anim2") == 0 ||
            strcmp(name, "shared_anim") == 0) {
            return NMO_CID_OBJECTANIMATION;
        }
    } else if (nmo_guid_equals(guid, CKPGUID_BEHAVIOR)) {
        if (strcmp(name, "owner") == 0) return NMO_CID_BEOBJECT;
        if (strcmp(name, "target_parameter") == 0) {
            return NMO_CID_PARAMETERIN;
        }
    } else if (nmo_guid_equals(guid, CKPGUID_BEHAVIORLINK)) {
        if (strcmp(name, "in_io") == 0 || strcmp(name, "out_io") == 0) {
            return NMO_CID_BEHAVIORIO;
        }
    } else if (nmo_guid_equals(guid, CKPGUID_BEOBJECT)) {
        if (strcmp(name, "scripts") == 0) return NMO_CID_BEHAVIOR;
    } else if (nmo_guid_equals(guid, CKPGUID_BODYPART)) {
        if (strcmp(name, "character") == 0) return NMO_CID_CHARACTER;
    } else if (nmo_guid_equals(guid, CKPGUID_CHARACTER)) {
        if (strcmp(name, "animations") == 0 ||
            strcmp(name, "anim_dest") == 0) return NMO_CID_ANIMATION;
        if (strcmp(name, "active_animation") == 0) {
            return NMO_CID_KEYEDANIMATION;
        }
        if (strcmp(name, "root_body_part") == 0) return NMO_CID_BODYPART;
        if (strcmp(name, "floor_ref") == 0) return NMO_CID_3DENTITY;
    } else if (nmo_guid_equals(guid, CKPGUID_CURVE)) {
        if (strcmp(name, "control_point_ids") == 0) {
            return NMO_CID_CURVEPOINT;
        }
    } else if (nmo_guid_equals(guid, CKPGUID_CURVEPOINT)) {
        if (strcmp(name, "curve") == 0) return NMO_CID_CURVE;
    } else if (nmo_guid_equals(guid, CKPGUID_GROUP)) {
        if (strcmp(name, "object_ids") == 0) return NMO_CID_BEOBJECT;
    } else if (nmo_guid_equals(guid, CKPGUID_KINEMATICCHAIN)) {
        if (strcmp(name, "start_effector") == 0 ||
            strcmp(name, "end_effector") == 0) return NMO_CID_BODYPART;
    } else if (nmo_guid_equals(guid, CKPGUID_LAYER)) {
        if (strcmp(name, "grid") == 0) return NMO_CID_GRID;
    } else if (nmo_guid_equals(guid, CKPGUID_LEVEL)) {
        if (strcmp(name, "scene_ids") == 0 ||
            strcmp(name, "current_scene") == 0 ||
            strcmp(name, "level_scene") == 0) return NMO_CID_SCENE;
    } else if (nmo_guid_equals(guid, CKPGUID_MATERIAL)) {
        if (strcmp(name, "texture_0") == 0 ||
            strcmp(name, "texture_1") == 0 ||
            strcmp(name, "texture_2") == 0 ||
            strcmp(name, "texture_3") == 0) return NMO_CID_TEXTURE;
        if (strcmp(name, "effect_parameter") == 0) return NMO_CID_PARAMETER;
    } else if (nmo_guid_equals(guid, CKPGUID_PARAMETEROPERATION)) {
        if (strcmp(name, "owner") == 0) return NMO_CID_BEHAVIOR;
        if (strcmp(name, "in1") == 0 || strcmp(name, "in2") == 0) {
            return NMO_CID_PARAMETERIN;
        }
        if (strcmp(name, "out") == 0) return NMO_CID_PARAMETEROUT;
    } else if (nmo_guid_equals(guid, CKPGUID_PARAMETEROUT)) {
        if (strcmp(name, "destination_ids") == 0) return NMO_CID_PARAMETER;
    } else if (nmo_guid_equals(guid, CKPGUID_PATCHMESH)) {
        if (strcmp(name, "legacy_default_material") == 0 ||
            strcmp(name, "legacy_materials") == 0) return NMO_CID_MATERIAL;
    } else if (nmo_guid_equals(guid, CKPGUID_PLACE)) {
        if (strcmp(name, "camera") == 0) return NMO_CID_CAMERA;
        if (strcmp(name, "level") == 0) return NMO_CID_LEVEL;
        if (strcmp(name, "references") == 0) return NMO_CID_3DENTITY;
    } else if (nmo_guid_equals(guid, CKPGUID_SCENE)) {
        if (strcmp(name, "level") == 0) return NMO_CID_LEVEL;
        if (strcmp(name, "background_texture") == 0) return NMO_CID_TEXTURE;
        if (strcmp(name, "starting_camera") == 0) return NMO_CID_CAMERA;
    } else if (nmo_guid_equals(guid, CKPGUID_SPRITE)) {
        if (strcmp(name, "sprite_ref") == 0) return NMO_CID_SPRITE;
    } else if (nmo_guid_equals(guid, CKPGUID_SPRITE3D)) {
        if (strcmp(name, "material") == 0) return NMO_CID_MATERIAL;
    } else if (nmo_guid_equals(guid, CKPGUID_SYNCHRO)) {
        if (strcmp(name, "arrived_ids") == 0 ||
            strcmp(name, "passed_ids") == 0) return NMO_CID_BEOBJECT;
    } else if (nmo_guid_equals(guid, CKPGUID_CRITICALSECTION)) {
        if (strcmp(name, "object_in_section") == 0) return NMO_CID_BEOBJECT;
    } else if (nmo_guid_equals(guid, CKPGUID_TARGETCAMERA) ||
               nmo_guid_equals(guid, CKPGUID_TARGETLIGHT)) {
        if (strcmp(name, "target") == 0) return NMO_CID_3DENTITY;
    } else if (nmo_guid_equals(guid, CKPGUID_WAVESOUND)) {
        if (strcmp(name, "attached_object") == 0) return NMO_CID_3DENTITY;
    }
    return 0;
}

static bool normalize_id_is_invalid_attribute_parameter(
    nmo_object_repository_t *repo,
    const nmo_type_registry_t *types,
    nmo_object_id_t id)
{
    return normalize_id_is_invalid(repo, id) ||
        normalize_id_has_wrong_class(
            repo, types, id, NMO_CID_PARAMETEROUT);
}

static bool normalize_id_is_invalid_for_typed_field(
    nmo_object_repository_t *repo,
    const nmo_type_registry_t *types,
    const nmo_type_descriptor_t *type,
    const nmo_type_field_t *field,
    const void *instance,
    nmo_object_id_t id)
{
    if (type != NULL && field != NULL && field->name != NULL &&
        nmo_guid_equals(type->guid, CKPGUID_PARAMETER) &&
        strcmp(field->name, "object_ref") == 0) {
        const nmo_parameter_state_t *state =
            (const nmo_parameter_state_t *)instance;
        const nmo_type_descriptor_t *parameter_type = state != NULL
            ? nmo_type_registry_find_by_guid(types, state->type_guid)
            : NULL;
        const nmo_class_id_t expected = parameter_type != NULL
            ? (nmo_class_id_t)parameter_type->object_class_id
            : 0;
        return normalize_id_is_invalid(repo, id) ||
            normalize_id_has_wrong_class(repo, types, id, expected);
    }
    if (type != NULL && field != NULL && field->name != NULL &&
        nmo_guid_equals(type->guid, CKPGUID_PARAMETERIN)) {
        if (strcmp(field->name, "source") == 0) {
            const nmo_parameterin_state_t *state =
                (const nmo_parameterin_state_t *)instance;
            const nmo_class_id_t expected = state != NULL && state->is_shared
                ? NMO_CID_PARAMETERIN
                : NMO_CID_PARAMETER;
            return normalize_id_is_invalid(repo, id) ||
                normalize_id_has_wrong_class(repo, types, id, expected);
        }
        if (strcmp(field->name, "owner") == 0) {
            if (normalize_id_is_invalid(repo, id)) return true;
            if (id == NMO_OBJECT_ID_NONE) return false;
            const nmo_object_t *target =
                nmo_object_repository_find_by_id(repo, id);
            return target != NULL &&
                !nmo_type_query_object_is_derived_from_class(
                    types, target, NMO_CID_BEHAVIOR) &&
                !nmo_type_query_object_is_derived_from_class(
                    types, target, NMO_CID_PARAMETEROPERATION);
        }
    }
    return normalize_id_is_invalid(repo, id) ||
        normalize_id_has_wrong_class(
            repo, types, id,
            normalize_expected_class_for_typed_field(type, field));
}

static nmo_status_t normalize_beobject_attributes(
    nmo_beobject_state_t *state,
    nmo_object_repository_t *repo,
    const nmo_type_registry_t *types,
    size_t *changes)
{
    if (!state) return NMO_OK;
    const size_t modern_count = state->attributes.count;
    const size_t legacy_count = state->legacy_attributes.count;
    if ((state->attributes.element_size != 0 &&
         state->attributes.element_size != sizeof(nmo_beobject_attribute_t)) ||
        (modern_count > 0 &&
         state->attributes.element_size != sizeof(nmo_beobject_attribute_t)) ||
        (modern_count > 0 && state->attributes.data == NULL) ||
        (state->legacy_attributes.element_size != 0 &&
         state->legacy_attributes.element_size !=
             sizeof(nmo_beobject_legacy_attribute_t)) ||
        (legacy_count > 0 &&
         (state->legacy_attributes.data == NULL ||
          state->legacy_attributes.element_size !=
              sizeof(nmo_beobject_legacy_attribute_t)))) {
        return NMO_ERR_VALIDATION_FAILED;
    }

    size_t count = modern_count;
    for (size_t i = 0; i < count;) {
        nmo_beobject_attribute_t *attributes = NMO_ARRAY_DATA(
            nmo_beobject_attribute_t, &state->attributes);
        const nmo_object_id_t id = nmo_ref_runtime_id(
            &attributes[i].parameter);
        if (id != NMO_OBJECT_ID_NONE &&
            !normalize_id_is_invalid_attribute_parameter(repo, types, id)) {
            ++i;
            continue;
        }
        NMO_RETURN_IF_ERROR(nmo_array_remove(&state->attributes, i, NULL));
        --count;
        (*changes)++;
    }

    count = legacy_count;
    for (size_t i = 0; i < count;) {
        nmo_beobject_legacy_attribute_t *legacy_attributes = NMO_ARRAY_DATA(
            nmo_beobject_legacy_attribute_t, &state->legacy_attributes);
        const nmo_object_id_t id = nmo_ref_runtime_id(
            &legacy_attributes[i].parameter);
        if (id != NMO_OBJECT_ID_NONE &&
            !normalize_id_is_invalid_attribute_parameter(repo, types, id)) {
            ++i;
            continue;
        }
        NMO_RETURN_IF_ERROR(nmo_array_remove(
            &state->legacy_attributes, i, NULL));
        --count;
        (*changes)++;
    }
    return NMO_OK;
}

static nmo_status_t normalize_grid_layers(
    nmo_grid_state_t *state,
    nmo_object_repository_t *repo,
    const nmo_type_registry_t *types,
    size_t *changes)
{
    if (!state) return NMO_OK;
    if (state->layers.element_size != sizeof(nmo_grid_layer_t) ||
        (state->layers.count > 0 && !state->layers.data)) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    for (size_t i = 0; i < state->layers.count;) {
        nmo_grid_layer_t *layers = NMO_ARRAY_DATA(
            nmo_grid_layer_t, &state->layers);
        const nmo_ref_t *ref = &layers[i].ref;
        bool invalid = ref->state != NMO_REF_RESOLVED ||
                       normalize_id_is_invalid(repo, ref->id) ||
                       normalize_id_has_wrong_class(
                           repo, types, ref->id, NMO_CID_LAYER);
        if (!invalid) {
            ++i;
            continue;
        }
        NMO_RETURN_IF_ERROR(nmo_array_remove(&state->layers, i, NULL));
        (*changes)++;
    }
    return NMO_OK;
}

static nmo_status_t normalize_place_portals(
    nmo_place_state_t *state,
    nmo_object_repository_t *repo,
    const nmo_type_registry_t *types,
    size_t *changes)
{
    if (state == NULL) return NMO_OK;
    if (state->portals.element_size != sizeof(nmo_place_portal_entry_t) ||
        (state->portals.count > 0 && state->portals.data == NULL)) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    for (size_t i = 0; i < state->portals.count;) {
        nmo_place_portal_entry_t *entries = NMO_ARRAY_DATA(
            nmo_place_portal_entry_t, &state->portals);
        const nmo_object_id_t place_id = nmo_ref_runtime_id(
            &entries[i].place);
        const nmo_object_id_t portal_id = nmo_ref_runtime_id(
            &entries[i].portal);
        const bool valid =
            entries[i].place.state == NMO_REF_RESOLVED &&
            entries[i].portal.state == NMO_REF_RESOLVED &&
            !normalize_id_is_invalid(repo, place_id) &&
            !normalize_id_is_invalid(repo, portal_id) &&
            !normalize_id_has_wrong_class(
                repo, types, place_id, NMO_CID_PLACE) &&
            !normalize_id_has_wrong_class(
                repo, types, portal_id, NMO_CID_3DENTITY);
        if (valid) {
            ++i;
            continue;
        }
        NMO_RETURN_IF_ERROR(nmo_array_remove(&state->portals, i, NULL));
        (*changes)++;
    }
    return NMO_OK;
}

static nmo_status_t normalize_3dentity_skin_bones(
    nmo_3dentity_state_t *state,
    nmo_object_repository_t *repo,
    const nmo_type_registry_t *types,
    size_t *changes)
{
    if (state == NULL || state->skin == NULL) return NMO_OK;
    nmo_3dentity_skin_t *skin = state->skin;
    if (skin->bone_count > 0 && skin->bones == NULL) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    for (uint32_t i = 0; i < skin->bone_count; ++i) {
        nmo_ref_t *ref = &skin->bones[i].bone;
        const nmo_object_id_t id = nmo_ref_runtime_id(ref);
        if (ref->state == NMO_REF_NONE) continue;
        if (ref->state == NMO_REF_RESOLVED &&
            !normalize_id_is_invalid(repo, id) &&
            !normalize_id_has_wrong_class(
                repo, types, id, NMO_CID_3DENTITY)) {
            continue;
        }
        *ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
        (*changes)++;
    }
    return NMO_OK;
}

static nmo_status_t normalize_dataarray_cells(
    nmo_dataarray_state_t *state,
    nmo_object_repository_t *repo,
    const nmo_type_registry_t *types,
    size_t *changes)
{
    if (state == NULL) return NMO_OK;
    NMO_RETURN_IF_ERROR(runtime_validate_dataarray_ref_storage(state));

    for (uint32_t row_index = 0; row_index < state->row_count; ++row_index) {
        nmo_dataarray_row_t *row = &state->rows[row_index];
        for (uint32_t column_index = 0;
             column_index < state->column_count;
             ++column_index) {
            const CK_ARRAYTYPE column_type =
                state->column_formats[column_index].type;
            nmo_ref_t *ref = NULL;
            bool valid = true;
            if (column_type == CKARRAYTYPE_OBJECT) {
                ref = &row->cells[column_index].object_ref;
                valid = ref->state == NMO_REF_NONE ||
                    (ref->state == NMO_REF_RESOLVED &&
                     !normalize_id_is_invalid(repo, ref->id));
            } else if (column_type == CKARRAYTYPE_PARAMETER) {
                ref = &row->cells[column_index].parameter.ref;
                valid = ref->state == NMO_REF_NONE ||
                    (ref->state == NMO_REF_RESOLVED &&
                     !normalize_id_is_invalid(repo, ref->id) &&
                     !normalize_id_has_wrong_class(
                         repo, types, ref->id, NMO_CID_PARAMETER));
            } else if (column_type != CKARRAYTYPE_INT &&
                       column_type != CKARRAYTYPE_FLOAT &&
                       column_type != CKARRAYTYPE_STRING) {
                return NMO_ERR_VALIDATION_FAILED;
            }
            if (ref != NULL && !valid) {
                *ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
                ++*changes;
            }
        }
    }
    return NMO_OK;
}

typedef struct normalize_ref_ctx {
    nmo_object_repository_t *repo;
    const nmo_type_registry_t *types;
    const nmo_type_descriptor_t *type;
    void *instance;
    size_t *changes;
    bool validate_only;
    nmo_status_t status;
} normalize_ref_ctx_t;

static bool normalize_ref_field(
    void *user_data,
    const nmo_type_field_t *field,
    const void *field_ptr)
{
    (void)field_ptr;
    normalize_ref_ctx_t *ctx = (normalize_ref_ctx_t *)user_data;
    if (ctx == NULL || field == NULL) {
        if (ctx != NULL) ctx->status = NMO_ERR_INVALID_ARGUMENT;
        return false;
    }
    if (!nmo_field_is_ref(field)) return true;
    if (!ctx->validate_only &&
        nmo_mutable_refs_claims_remove_field(ctx->type, field)) {
        return true;
    }
    if (ctx->repo == NULL || ctx->types == NULL || ctx->type == NULL ||
        ctx->instance == NULL || ctx->changes == NULL) {
        ctx->status = NMO_ERR_INVALID_ARGUMENT;
        return false;
    }

    if (!nmo_field_is_array(field) && field->size == sizeof(nmo_ref_t)) {
        nmo_ref_t *ref = (nmo_ref_t *)nmo_field_get_ptr(
            ctx->instance, field);
        if (ref == NULL) {
            ctx->status = NMO_ERR_INVALID_STATE;
            return false;
        }
        if (ctx->validate_only) return true;
        const nmo_object_id_t id = nmo_ref_runtime_id(ref);
        if (ref->state != NMO_REF_NONE &&
            (id == NMO_OBJECT_ID_NONE ||
             normalize_id_is_invalid_for_typed_field(
                ctx->repo, ctx->types, ctx->type, field,
                ctx->instance, id))) {
            *ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
            (*ctx->changes)++;
        }
        return true;
    }

    if (!nmo_field_is_array(field) && field->size == sizeof(nmo_object_id_t)) {
        nmo_object_id_t *id = (nmo_object_id_t *)nmo_field_get_ptr(
            ctx->instance, field);
        if (id == NULL) {
            ctx->status = NMO_ERR_INVALID_STATE;
            return false;
        }
        if (ctx->validate_only) return true;
        if (normalize_id_is_invalid_for_typed_field(
                ctx->repo, ctx->types, ctx->type, field,
                ctx->instance, *id)) {
            *id = NMO_OBJECT_ID_NONE;
            (*ctx->changes)++;
        }
        return true;
    }

    if (field->size == sizeof(nmo_array_t)) {
        nmo_array_t *array = (nmo_array_t *)nmo_field_get_ptr(ctx->instance, field);
        if (array == NULL) {
            ctx->status = NMO_ERR_INVALID_STATE;
            return false;
        }
        const size_t element_size = nmo_field_uses_ref_records(field)
            ? sizeof(nmo_ref_t)
            : sizeof(nmo_object_id_t);
        if (((array->element_size != 0 || array->count > 0) &&
             array->element_size != element_size) ||
            (array->count > 0 && array->data == NULL)) {
            ctx->status = NMO_ERR_VALIDATION_FAILED;
            return false;
        }
        if (ctx->validate_only || array->count == 0) return true;
        if (nmo_field_uses_ref_records(field)) {
            for (size_t i = 0; i < array->count;) {
                nmo_ref_t *refs = NMO_ARRAY_DATA(nmo_ref_t, array);
                const nmo_object_id_t id = nmo_ref_runtime_id(&refs[i]);
                if (refs[i].state == NMO_REF_RESOLVED &&
                    !normalize_id_is_invalid_for_typed_field(
                        ctx->repo, ctx->types, ctx->type, field,
                        ctx->instance, id)) {
                    ++i;
                    continue;
                }
                nmo_status_t remove_status = nmo_array_remove(
                    array, i, NULL);
                if (remove_status != NMO_OK) {
                    ctx->status = remove_status;
                    return false;
                }
                (*ctx->changes)++;
            }
            return true;
        }
        for (size_t i = 0; i < array->count;) {
            nmo_object_id_t *ids = NMO_ARRAY_DATA(nmo_object_id_t, array);
            if (!normalize_id_is_invalid_for_typed_field(
                    ctx->repo, ctx->types, ctx->type, field,
                    ctx->instance, ids[i])) {
                ++i;
                continue;
            }
            nmo_status_t remove_status = nmo_array_remove(array, i, NULL);
            if (remove_status != NMO_OK) {
                ctx->status = remove_status;
                return false;
            }
            (*ctx->changes)++;
        }
        return true;
    }

    if (field->size == sizeof(void *)) {
        uint32_t count = 0;
        nmo_status_t count_status = nmo_field_resolve_count(
            ctx->type, field, ctx->instance, &count);
        if (count_status != NMO_OK) {
            ctx->status = count_status;
            return false;
        }
        const nmo_type_field_t *count_field = nmo_type_get_field_by_name(
            ctx->type, field->count_field_name);
        uint32_t *count_ptr = count_field != NULL &&
                count_field->size == sizeof(uint32_t)
            ? (uint32_t *)nmo_field_get_ptr(ctx->instance, count_field)
            : NULL;
        if (count_ptr == NULL) {
            ctx->status = NMO_ERR_VALIDATION_FAILED;
            return false;
        }
        if (nmo_field_uses_ref_records(field)) {
            nmo_ref_t **values = (nmo_ref_t **)nmo_field_get_ptr(
                ctx->instance, field);
            if (values == NULL || (count > 0 && *values == NULL)) {
                ctx->status = NMO_ERR_VALIDATION_FAILED;
                return false;
            }
            if (ctx->validate_only || count == 0) return true;
            uint32_t kept = 0;
            for (uint32_t i = 0; i < count; ++i) {
                const nmo_object_id_t id = nmo_ref_runtime_id(&(*values)[i]);
                if ((*values)[i].state != NMO_REF_RESOLVED ||
                    normalize_id_is_invalid_for_typed_field(
                        ctx->repo, ctx->types, ctx->type, field,
                        ctx->instance, id)) {
                    (*ctx->changes)++;
                    continue;
                }
                (*values)[kept++] = (*values)[i];
            }
            if (kept != count) *count_ptr = kept;
            return true;
        }
        nmo_object_id_t **values = (nmo_object_id_t **)nmo_field_get_ptr(
            ctx->instance, field);
        if (values == NULL || (count > 0 && *values == NULL)) {
            ctx->status = NMO_ERR_VALIDATION_FAILED;
            return false;
        }
        if (ctx->validate_only || count == 0) return true;
        uint32_t kept = 0;
        for (uint32_t i = 0; i < count; ++i) {
            if (normalize_id_is_invalid_for_typed_field(
                    ctx->repo, ctx->types, ctx->type, field,
                    ctx->instance, (*values)[i])) {
                (*ctx->changes)++;
                continue;
            }
            (*values)[kept++] = (*values)[i];
        }
        if (kept != count) *count_ptr = kept;
        return true;
    }
    ctx->status = NMO_ERR_VALIDATION_FAILED;
    return false;
}

static nmo_status_t normalize_object_ref_fields(
    nmo_object_repository_t *repo,
    const nmo_type_runtime_t *type_rt,
    nmo_object_t *obj,
    const nmo_type_descriptor_t *derived,
    size_t *changes,
    bool validate_only)
{
    const nmo_type_descriptor_ext_t *layout = derived->ext;
    const bool has_layout = layout != NULL && layout->hierarchy != NULL &&
                            layout->hierarchy_depth > 0;
    const size_t level_count = has_layout ? layout->hierarchy_depth : 1u;
    for (size_t level = level_count; level > 0; --level) {
        const size_t index = level - 1u;
        const nmo_type_descriptor_t *current =
            has_layout ? layout->hierarchy[index] : derived;
        const uint32_t offset = has_layout && layout->state_offsets != NULL
            ? layout->state_offsets[index]
            : 0u;
        void *current_instance = (uint8_t *)obj->state + offset;
        if (current == NULL) continue;
        normalize_ref_ctx_t normalize_ctx = {
            .repo = repo,
            .types = type_rt->types,
            .type = current,
            .instance = current_instance,
            .changes = changes,
            .validate_only = validate_only,
            .status = NMO_OK,
        };
        NMO_RETURN_IF_ERROR(nmo_type_foreach_ref_field(
            current, current_instance, normalize_ref_field, &normalize_ctx));
        if (normalize_ctx.status != NMO_OK) return normalize_ctx.status;
    }
    return NMO_OK;
}

nmo_status_t nmo_runtime_normalize_object_invalid_refs(
    nmo_object_repository_t *repo,
    const nmo_type_runtime_t *type_rt,
    nmo_object_t *obj,
    size_t *out_change_count)
{
    if (!repo || !type_rt || !type_rt->types || !obj) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    size_t changed = 0;
    if (!obj->state) {
        if (out_change_count) *out_change_count = 0;
        return NMO_OK;
    }
    const nmo_type_descriptor_t *derived =
        runtime_find_type_for_object(type_rt, obj);
    if (derived != NULL) {
        NMO_RETURN_IF_ERROR(normalize_object_ref_fields(
            repo, type_rt, obj, derived, &changed, true));
    }
    nmo_behavior_state_t *state = (nmo_behavior_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            type_rt->types, obj, CKPGUID_BEHAVIOR);
    if (state) {
        size_t object_changes = 0;
        NMO_RETURN_IF_ERROR(nmo_behavior_normalize_references(
            state, repo, type_rt->types, &object_changes));
        changed += object_changes;
    }

    nmo_beobject_state_t *beobject = (nmo_beobject_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            type_rt->types, obj, CKPGUID_BEOBJECT);
    NMO_RETURN_IF_ERROR(normalize_beobject_attributes(
        beobject, repo, type_rt->types, &changed));
    nmo_grid_state_t *grid = (nmo_grid_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            type_rt->types, obj, CKPGUID_GRID);
    NMO_RETURN_IF_ERROR(normalize_grid_layers(
        grid, repo, type_rt->types, &changed));
    nmo_mesh_state_t *mesh = (nmo_mesh_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            type_rt->types, obj, CKPGUID_MESH);
    if (mesh != NULL && mesh->face_count > 0u && mesh->faces == NULL) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    if (derived != NULL) {
        const runtime_invalid_ref_context_t invalid_context = {
            .repo = repo,
            .types = type_rt->types,
        };
        const nmo_mutable_ref_request_t remove_request = {
            .operation = NMO_MUTABLE_REF_REMOVE,
            .resolve = runtime_resolve_invalid_ref,
            .context = &invalid_context,
        };
        size_t atomic_changes = 0u;
        NMO_RETURN_IF_ERROR(nmo_mutable_refs_apply(
            derived, obj->state, &remove_request, &atomic_changes));
        changed += atomic_changes;
    }
    nmo_place_state_t *place = (nmo_place_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            type_rt->types, obj, CKPGUID_PLACE);
    NMO_RETURN_IF_ERROR(normalize_place_portals(
        place, repo, type_rt->types, &changed));
    nmo_3dentity_state_t *entity3d = (nmo_3dentity_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            type_rt->types, obj, CKPGUID_3DENTITY);
    NMO_RETURN_IF_ERROR(normalize_3dentity_skin_bones(
        entity3d, repo, type_rt->types, &changed));
    nmo_dataarray_state_t *dataarray = (nmo_dataarray_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            type_rt->types, obj, CKPGUID_DATAARRAY);
    NMO_RETURN_IF_ERROR(normalize_dataarray_cells(
        dataarray, repo, type_rt->types, &changed));

    if (derived != NULL) {
        NMO_RETURN_IF_ERROR(normalize_object_ref_fields(
            repo, type_rt, obj, derived, &changed, false));
    }
    if (out_change_count) *out_change_count = changed;
    return NMO_OK;
}

nmo_status_t nmo_runtime_normalize_invalid_refs(
    nmo_object_repository_t *repo,
    const nmo_type_runtime_t *type_rt,
    size_t *out_change_count)
{
    if (!repo || !type_rt || !type_rt->types) return NMO_ERR_INVALID_ARGUMENT;
    size_t changed = 0;
    size_t count = nmo_object_repository_get_count(repo);
    for (size_t i = 0; i < count; ++i) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(repo, i);
        if (!obj) continue;
        size_t object_changes = 0;
        NMO_RETURN_IF_ERROR(nmo_runtime_normalize_object_invalid_refs(
            repo, type_rt, obj, &object_changes));
        changed += object_changes;
    }
    if (out_change_count) *out_change_count = changed;
    return NMO_OK;
}

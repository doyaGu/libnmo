/**
 * @file cksprite3d_schemas.c
 * @brief CKSprite3D schema implementation
 */

#include "object/builtin/nmo_sprite3d_schemas.h"
#include "object/nmo_object_types.h"
#include "object/nmo_object_type_common.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_object_enum_guids.h"
#include "object/nmo_serialize_context.h"
#include "object/nmo_deserialize_context.h"
#include "object/nmo_class_ids.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "core/nmo_error.h"
#include "core/nmo_arena.h"
#include "object/nmo_object_repository.h"
#include "type/nmo_reflection.h"
#include <string.h>

static void nmo_sprite3d_set_defaults(void *instance)
{
    nmo_sprite3d_state_t *state = instance;
    if (state == NULL) {
        return;
    }

    /* Mirrors RCKSprite3D ctor defaults (see CKRenderEngine/src/CKSprite3d.cpp). */
    state->has_data = 1;
    state->mode = VXSPRITE3D_BILLBOARD;
    state->box_min = (nmo_vector2_t){-1.0f, -1.0f};
    state->box_max = (nmo_vector2_t){1.0f, 1.0f};
    state->offset.x = 0.0f;
    state->offset.y = 0.0f;
    state->uv_rect.left = 0.0f;
    state->uv_rect.top = 0.0f;
    state->uv_rect.right = 1.0f;
    state->uv_rect.bottom = 1.0f;
    state->material = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    state->has_raw_half_size = 0;
    state->raw_half_size = (nmo_vector2_t){0.0f, 0.0f};
}

void nmo_sprite3d_state_set_size(nmo_sprite3d_state_t *state, nmo_vector2_t size)
{
    if (state == NULL) return;
    const float half_width = size.x * 0.5f;
    const float half_height = size.y * 0.5f;
    state->box_min = (nmo_vector2_t){(state->offset.x - 1.0f) * half_width,
                                     (state->offset.y - 1.0f) * half_height};
    state->box_max = (nmo_vector2_t){(state->offset.x + 1.0f) * half_width,
                                     (state->offset.y + 1.0f) * half_height};
}

void nmo_sprite3d_state_set_offset(nmo_sprite3d_state_t *state, nmo_vector2_t offset)
{
    if (state == NULL) return;
    const float half_width = (state->box_max.x - state->box_min.x) * 0.5f;
    const float half_height = (state->box_max.y - state->box_min.y) * 0.5f;
    state->offset = offset;
    state->box_min = (nmo_vector2_t){(offset.x - 1.0f) * half_width, (offset.y - 1.0f) * half_height};
    state->box_max = (nmo_vector2_t){(offset.x + 1.0f) * half_width, (offset.y + 1.0f) * half_height};
}

nmo_vector2_t nmo_sprite3d_state_size(const nmo_sprite3d_state_t *state)
{
    if (state == NULL) return (nmo_vector2_t){0.0f, 0.0f};
    return (nmo_vector2_t){state->box_max.x - state->box_min.x, state->box_max.y - state->box_min.y};
}

/* RCKSprite3D::Load: SetSize(half size * 2) on a fresh box (offset 0), then
   SetOffset(offset) */
static void nmo_sprite3d_load_box(nmo_sprite3d_state_t *state, nmo_vector2_t half_size,
                                  nmo_vector2_t offset)
{
    state->offset = (nmo_vector2_t){0.0f, 0.0f};
    nmo_sprite3d_state_set_size(state, (nmo_vector2_t){half_size.x * 2.0f, half_size.y * 2.0f});
    nmo_sprite3d_state_set_offset(state, offset);
}

/* RCKSprite3D::Save writes half the box's extent; the file's half size while
   the box is still the one it gives */
static nmo_vector2_t nmo_sprite3d_saved_half_size(const nmo_sprite3d_state_t *state)
{
    if (state->has_raw_half_size) {
        nmo_sprite3d_state_t loaded = *state;
        nmo_sprite3d_load_box(&loaded, state->raw_half_size, state->offset);
        if (memcmp(&loaded.box_min, &state->box_min, sizeof(state->box_min)) == 0 &&
            memcmp(&loaded.box_max, &state->box_max, sizeof(state->box_max)) == 0) {
            return state->raw_half_size;
        }
    }
    const nmo_vector2_t size = nmo_sprite3d_state_size(state);
    return (nmo_vector2_t){size.x * 0.5f, size.y * 0.5f};
}

static const nmo_object_state_member_t nmo_sprite3d_members[] = {
    NMO_STATE_VALUE(nmo_sprite3d_state_t, has_data),
    NMO_STATE_VALUE(nmo_sprite3d_state_t, mode),
    NMO_STATE_VALUE(nmo_sprite3d_state_t, box_min),
    NMO_STATE_VALUE(nmo_sprite3d_state_t, box_max),
    NMO_STATE_VALUE(nmo_sprite3d_state_t, offset),
    NMO_STATE_VALUE(nmo_sprite3d_state_t, uv_rect),
    NMO_STATE_VALUE(nmo_sprite3d_state_t, material),
    NMO_STATE_VALUE(nmo_sprite3d_state_t, has_raw_half_size),
    NMO_STATE_VALUE(nmo_sprite3d_state_t, raw_half_size)
};

static const nmo_object_state_layout_t nmo_sprite3d_layout = {
    .size = sizeof(nmo_sprite3d_state_t),
    .base_vtable = &nmo_3dentity_vtable,
    .base_size = sizeof(nmo_3dentity_state_t),
    .members = nmo_sprite3d_members,
    .member_count =
        sizeof(nmo_sprite3d_members) / sizeof(nmo_sprite3d_members[0]),
    .set_defaults = nmo_sprite3d_set_defaults,
};

NMO_DEFINE_OBJECT_LAYOUT_OPS(sprite3d, nmo_sprite3d_layout)

static void nmo_sprite3d_dispose_base_arrays(nmo_sprite3d_state_t *state)
{
    if (state == NULL) return;
    nmo_beobject_state_t *base = &state->base.base.base;
    nmo_array_dispose(&base->scripts);
    nmo_array_dispose(&base->attributes);
    nmo_array_dispose(&base->legacy_attributes);
}

/* =============================================================================
 * REFLECTION FIELDS
 * ============================================================================= */

static const nmo_type_field_t nmo_sprite3d_fields[] = {
    NMO_FIELD_NAMED("base", offsetof(nmo_sprite3d_state_t, base),
                    sizeof(nmo_3dentity_state_t), CKPGUID_NONE,
                    NMO_FIELD_REQUIRED, 0),
    NMO_FIELD(nmo_sprite3d_state_t, has_data, CKPGUID_BOOL),
    NMO_FIELD(nmo_sprite3d_state_t, mode, NMO_GUID_ENUM_VXSPRITE3D_TYPE),
    NMO_FIELD(nmo_sprite3d_state_t, box_min, CKPGUID_2DVECTOR),
    NMO_FIELD(nmo_sprite3d_state_t, box_max, CKPGUID_2DVECTOR),
    NMO_FIELD(nmo_sprite3d_state_t, offset, CKPGUID_2DVECTOR),
    NMO_FIELD(nmo_sprite3d_state_t, uv_rect, CKPGUID_RECT),
    NMO_FIELD_REF_VALUE(nmo_sprite3d_state_t, material)
};

static nmo_status_t nmo_sprite3d_deserialize_internal(
    nmo_chunk_t *chunk,
    void *context,
    nmo_sprite3d_state_t *out_state)
{
    if (!chunk || !out_state) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments to nmo_sprite3d_deserialize");
    }

    nmo_status_t result = nmo_3dentity_deserialize(&out_state->base, chunk, NULL, context);
    if (result != NMO_OK) {
        return result;
    }

    nmo_sprite3d_set_defaults(out_state);
    out_state->has_data = 0;

    size_t section_dwords = 0;
    result = nmo_chunk_seek_identifier_with_size(
        chunk, CK_STATESAVE_SPRITE3DDATA, &section_dwords);
    if (result == NMO_OK) {
        if (section_dwords < 10u) return NMO_ERR_TRUNCATED_CHUNK;
        uint32_t mode = 0;
        float half_width = 0.0f;
        float half_height = 0.0f;
        nmo_vector2_t offset = {0.0f, 0.0f};
        nmo_rect_t uv_rect = {0.0f, 0.0f, 0.0f, 0.0f};
        nmo_ref_t material = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
        NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &mode));
        NMO_RETURN_IF_ERROR(nmo_chunk_read_float(chunk, &half_width));
        NMO_RETURN_IF_ERROR(nmo_chunk_read_float(chunk, &half_height));
        NMO_RETURN_IF_ERROR(nmo_chunk_read_float(chunk, &offset.x));
        NMO_RETURN_IF_ERROR(nmo_chunk_read_float(chunk, &offset.y));
        NMO_RETURN_IF_ERROR(nmo_chunk_read_float(chunk, &uv_rect.left));
        NMO_RETURN_IF_ERROR(nmo_chunk_read_float(chunk, &uv_rect.top));
        NMO_RETURN_IF_ERROR(nmo_chunk_read_float(chunk, &uv_rect.right));
        NMO_RETURN_IF_ERROR(nmo_chunk_read_float(chunk, &uv_rect.bottom));
        NMO_RETURN_IF_ERROR(nmo_ref_read(chunk, &material));
        nmo_ref_check_class(
            &material,
            (const nmo_object_repository_t *)
                nmo_deserialize_context_get_repository(context),
            nmo_deserialize_context_get_type_registry(context),
            NMO_CID_MATERIAL);
        out_state->has_data = 1;
        out_state->mode = mode;
        out_state->has_raw_half_size = 1;
        out_state->raw_half_size = (nmo_vector2_t){half_width, half_height};
        nmo_sprite3d_load_box(out_state, out_state->raw_half_size, offset);
        out_state->uv_rect = uv_rect;
        out_state->material = material;
    } else if (result != NMO_ERR_NOT_FOUND) return result;

    NMO_RETURN_OK();
}

static nmo_status_t nmo_sprite3d_serialize_internal(
    const nmo_sprite3d_state_t *in_state,
    nmo_chunk_t *out_chunk,
    void *context)
{
    if (!in_state || !out_chunk) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments to nmo_sprite3d_serialize");
    }

    nmo_status_t result = nmo_3dentity_serialize(&in_state->base, out_chunk, NULL, context);
    if (result != NMO_OK) {
        return result;
    }

    const bool is_file = nmo_object_serialize_is_file(out_chunk, context);
    if (!is_file) {
        uint32_t save_flags = nmo_serialize_context_get_save_flags(context);
        if ((save_flags & CK_STATESAVE_SPRITE3DONLY) == 0) {
            return NMO_OK;
        }
    }

    if (in_state->has_data) {
        result = nmo_chunk_write_identifier(out_chunk, CK_STATESAVE_SPRITE3DDATA);
        if (result != NMO_OK) return result;
        result = nmo_chunk_write_dword(out_chunk, in_state->mode);
        if (result != NMO_OK) return result;
        const nmo_vector2_t half_size = nmo_sprite3d_saved_half_size(in_state);
        result = nmo_chunk_write_float(out_chunk, half_size.x);
        if (result != NMO_OK) return result;
        result = nmo_chunk_write_float(out_chunk, half_size.y);
        if (result != NMO_OK) return result;
        result = nmo_chunk_write_float(out_chunk, in_state->offset.x);
        if (result != NMO_OK) return result;
        result = nmo_chunk_write_float(out_chunk, in_state->offset.y);
        if (result != NMO_OK) return result;
        result = nmo_chunk_write_float(out_chunk, in_state->uv_rect.left);
        if (result != NMO_OK) return result;
        result = nmo_chunk_write_float(out_chunk, in_state->uv_rect.top);
        if (result != NMO_OK) return result;
        result = nmo_chunk_write_float(out_chunk, in_state->uv_rect.right);
        if (result != NMO_OK) return result;
        result = nmo_chunk_write_float(out_chunk, in_state->uv_rect.bottom);
        if (result != NMO_OK) return result;
        result = nmo_ref_write(out_chunk, &in_state->material);
        if (result != NMO_OK) return result;
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_sprite3d_deserialize(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;
    nmo_sprite3d_state_t *out_state = (nmo_sprite3d_state_t *)instance;
    if (out_state == NULL || chunk == NULL) return NMO_ERR_INVALID_ARGUMENT;

    nmo_sprite3d_state_t decoded = {0};
    nmo_beobject_state_t *old_base = &out_state->base.base.base;
    nmo_beobject_state_t *new_base = &decoded.base.base.base;
    if (old_base->scripts.allocator.alloc != NULL) {
        new_base->scripts.allocator = old_base->scripts.allocator;
    }
    if (old_base->attributes.allocator.alloc != NULL) {
        new_base->attributes.allocator = old_base->attributes.allocator;
    }
    if (old_base->legacy_attributes.allocator.alloc != NULL) {
        new_base->legacy_attributes.allocator =
            old_base->legacy_attributes.allocator;
    }

    nmo_status_t result = nmo_sprite3d_deserialize_internal(
        chunk, context, &decoded);
    if (result != NMO_OK) {
        nmo_sprite3d_dispose_base_arrays(&decoded);
        return result;
    }

    nmo_sprite3d_dispose_base_arrays(out_state);
    *out_state = decoded;
    return NMO_OK;
}

NMO_DEFINE_OBJECT_STAGED_SERIALIZE_STATE(nmo_sprite3d, nmo_sprite3d_state_t, NULL)

NMO_DEFINE_OBJECT_PREPARE_DEFAULT(nmo_sprite3d)

nmo_status_t nmo_sprite3d_remap_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;

    if (!instance) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments to nmo_sprite3d_remap_dependencies");
    }

    nmo_sprite3d_state_t *state = (nmo_sprite3d_state_t *)instance;

    NMO_RETURN_IF_ERROR(nmo_3dentity_remap_dependencies(&state->base, NULL, context));

    /* Preserve unresolved material reference. */
    NMO_RETURN_OK();
}

/* ============================================================================
 * Vtable + registration
 * ============================================================================ */

NMO_DEFINE_OBJECT_VALIDATE_BASE(nmo_sprite3d, nmo_sprite3d_state_t, base, nmo_3dentity_vtable)

nmo_type_vtable_t nmo_sprite3d_vtable = {
    .prepare_dependencies = nmo_sprite3d_prepare_dependencies,
    .remap_dependencies = nmo_sprite3d_remap_dependencies,
    .pre_delete = nmo_object_pre_delete_checked,
    .post_delete = nmo_object_post_delete_noop,
    NMO_OBJECT_VTABLE(
        nmo_sprite3d_create,
        nmo_sprite3d_destroy,
        nmo_sprite3d_serialize,
        nmo_sprite3d_deserialize,
        nmo_sprite3d_copy,
        nmo_sprite3d_validate,
        nmo_sprite3d_equals,
        nmo_sprite3d_hash)
};

NMO_DEFINE_OBJECT_REGISTRATION_RUNTIME_FIELDS(
    nmo_register_sprite3d_type,
    CKPGUID_SPRITE3D,
    "CKSprite3D",
    NMO_CID_SPRITE3D,
    CKPGUID_3DENTITY,
    nmo_sprite3d_state_t,
    &nmo_sprite3d_vtable,
    nmo_sprite3d_fields)

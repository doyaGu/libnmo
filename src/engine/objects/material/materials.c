/**
 * @file materials.c
 * @brief Materials as the file has them and as blocks change them
 *        (CKMaterial::SetDiffuse, ...), and the material effect ports.
 */

#include "../../engine_internal.h"
#include "material.h"
#include "../texture/texture.h"
#include "engine/sdk/nmo_engine_material.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "type/nmo_type_query.h"

#include "core/nmo_arena.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_texture_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_statesave_ids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"

#include <string.h>

typedef struct eng_materials {
    nmo_component_id_t texgen_cid;
    nmo_array_t /* eng_effect_port_t */ custom_effect_ports;
} eng_materials_t;

static inline eng_materials_t *materials_state(const nmo_engine_t *engine)
{
    return (eng_materials_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_MATERIALS);
}

/* RCKRenderManager::RegisterDefaultEffects assigns these indices in order. */
static const eng_effect_port_t builtin_effect_ports[] = {
    {NMO_GUID_INIT(0, 0), NULL},
    {CKPGUID_TEXGENEFFECT_INIT, "TexGen Type"},
    {CKPGUID_TEXGENREFEFFECT_INIT, "TexGen Params"},
    {CKPGUID_BUMPMAPPARAM_INIT, "Params"},
    {CKPGUID_LIGHT_INIT, "Light"},
    {CKPGUID_COMBINE2TEX_INIT, "Params"},
    {CKPGUID_COMBINE3TEX_INIT, "Params"},
};

const eng_effect_port_t *eng_material_effect_port(const nmo_engine_t *engine, int32_t index)
{
    const size_t builtin_count = sizeof(builtin_effect_ports) / sizeof(*builtin_effect_ports);
    if (index < 0) return NULL;
    if ((size_t)index < builtin_count) return &builtin_effect_ports[index];
    const eng_materials_t *materials = materials_state(engine);
    if (materials == NULL) return NULL;
    size_t custom = (size_t)index - builtin_count;
    return custom < materials->custom_effect_ports.count ? &NMO_ARRAY_DATA(eng_effect_port_t, &materials->custom_effect_ports)[custom] : NULL;
}

nmo_status_t nmo_engine_register_material_effect_port(nmo_engine_t *engine, nmo_guid_t type,
                                                      const char *name, int32_t *index)
{
    eng_materials_t *materials = materials_state(engine);
    if (engine == NULL || index == NULL || (!nmo_guid_is_null(type) && name == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (materials == NULL || engine->ending) return NMO_ERR_INVALID_STATE;
    size_t next = materials->custom_effect_ports.count + sizeof(builtin_effect_ports) / sizeof(*builtin_effect_ports);
    if (next > INT32_MAX) return NMO_ERR_NOMEM;
    char *copy = !nmo_guid_is_null(type) ? eng_storage_strdup(engine->world_allocator, name) : NULL;
    if (!nmo_guid_is_null(type) && copy == NULL) return NMO_ERR_NOMEM;
    eng_effect_port_t *slot = NULL;
    if (!NMO_ARRAY_PUSH(&materials->custom_effect_ports, engine->world_allocator, slot)) {
        eng_storage_free(engine->world_allocator, copy);
        return NMO_ERR_NOMEM;
    }
    *slot = (eng_effect_port_t){type, copy};
    *index = (int32_t)next;
    return NMO_OK;
}

nmo_object_id_t nmo_engine_material_texture(nmo_engine_t *engine, nmo_object_id_t material)
{
    if (engine == NULL || eng_destroyed(engine, material)) return 0;
    nmo_object_id_t texture = eng_material_texture(engine, material);
    return nmo_world_get(engine->world, texture, NMO_CID_TEXTURE) != NULL ? texture : 0;
}

/* ============================================================================
 * Materials
 * ============================================================================ */

#define VXEFFECT_TEXGEN 1
#define VXEFFECT_TEXGENREF 2

/*
 * The texture coordinates generation a material's effect sets (ReadTexGenParameter,
 * ReadTexGenRefParameter): VXEFFECT_TEXGEN's parameter holds the VX_EFFECTTEXGEN,
 * VXEFFECT_TEXGENREF's is a struct of it and the referential.
 */
static void eng_material_texgen(const nmo_engine_t *engine, nmo_object_id_t id,
                                const nmo_material_state_t *state, nmo_engine_material_t *out)
{
    if ((state->effect != VXEFFECT_TEXGEN && state->effect != VXEFFECT_TEXGENREF) ||
        !state->has_effect_param) {
        return;
    }
    nmo_object_id_t param = nmo_world_ref(engine->world, id, &state->effect_parameter), holder = 0;
    const eng_module_t *param_module = NULL;
    const nmo_parameter_state_t *value = eng_parameter_saved_state(engine, param, &param_module, &holder);
    if (value == NULL) {
        return;
    }
    if (state->effect == VXEFFECT_TEXGEN) {
        if (value->buffer_data.data != NULL &&
            value->buffer_data.count * value->buffer_data.element_size >= sizeof(out->texgen)) {
            memcpy(&out->texgen, value->buffer_data.data, sizeof(out->texgen));
        }
        return;
    }
    nmo_arena_t *arena = nmo_arena_create(engine->host_allocator, 4096u);
    if (arena == NULL) {
        return;
    }
    nmo_parameter_struct_member_t *members = NULL;
    size_t member_count = 0;
    if (nmo_parameter_read_struct(value, arena, &members, &member_count) == NMO_OK) {
        if (member_count >= 1u && members[0].mode == CKPARAM_MODE_BUFFER &&
            members[0].buffer_data != NULL && members[0].buffer_size >= sizeof(uint32_t)) {
            uint32_t texgen = 0;
            memcpy(&texgen, members[0].buffer_data, sizeof(texgen));
            out->texgen = (int32_t)texgen;
        }
        if (member_count >= 2u && members[1].mode == CKPARAM_MODE_OBJECT) {
            const nmo_object_id_t referential = members[1].object_id;
            out->texgen_referential = holder != 0
                ? referential
                : (param_module != NULL && referential != 0 ? eng_module_id(param_module, referential) : 0);
        }
    }
    nmo_arena_destroy(arena);
}

/* RCKMaterial as it loads: colors, the texture, and the packed modes and flags */
void eng_material_from_state(const nmo_engine_t *engine, nmo_object_id_t id,
                                    const nmo_material_state_t *state, nmo_engine_material_t *out)
{
    memset(out, 0, sizeof(*out));
    memcpy(out->diffuse, &state->diffuse, sizeof(out->diffuse));
    memcpy(out->ambient, &state->ambient, sizeof(out->ambient));
    memcpy(out->specular, &state->specular, sizeof(out->specular));
    memcpy(out->emissive, &state->emissive, sizeof(out->emissive));
    out->power = state->power;
    out->texture = nmo_world_ref(engine->world, id, &state->textures[0]);
    out->texture_blend = state->texture_blend;
    out->min_filter = state->min_filter;
    out->mag_filter = state->mag_filter;
    out->source_blend = state->source_blend;
    out->dest_blend = state->dest_blend;
    out->shade_mode = state->shade_mode;
    out->fill_mode = state->fill_mode;
    out->address_mode = state->address_mode;
    out->border_color = state->border_color;
    out->two_sided = state->two_sided != 0;
    out->z_write = state->z_write != 0;
    out->alpha_blend = state->alpha_blend != 0;
    out->alpha_test = state->alpha_test != 0;
    out->z_func = state->z_func;
    out->alpha_func = state->alpha_func;
    out->alpha_ref = state->alpha_ref;
    eng_material_texgen(engine, id, state, out);
}

const nmo_material_state_t *eng_material(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return id != 0 ? nmo_world_get(engine->world, id, NMO_CID_MATERIAL) : NULL;
}

nmo_material_state_t *eng_material_mut(nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_material_state_t *state = id != 0 ? nmo_world_get_mut(engine->world, id, NMO_CID_MATERIAL) : NULL;
    if (state != NULL) state->has_material_data = 1;
    return state;
}

nmo_object_id_t eng_material_texture(const nmo_engine_t *engine, nmo_object_id_t id)
{
    const nmo_material_state_t *state = eng_material(engine, id);
    nmo_object_id_t texture = state != NULL ? nmo_world_ref(engine->world, id, &state->textures[0]) : 0;
    return texture != 0 && !eng_destroyed(engine, texture) ? texture : 0;
}

bool eng_material_set_texture(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t texture)
{
    nmo_material_state_t *state = eng_material_mut(engine, id);
    if (state == NULL) return false;
    nmo_ref_t ref = nmo_ref_from_id(0);
    if (texture != 0 && !nmo_world_ref_to(engine->world, id, texture, &ref)) return false;
    state->textures[0] = ref;
    return true;
}

/* The texture generation a block set for the material; NULL while no block did */
static const eng_material_texgen_t *material_texgen(const nmo_engine_t *engine, nmo_object_id_t id)
{
    const eng_materials_t *materials = materials_state(engine);
    return materials != NULL && materials->texgen_cid != 0 && id != 0
        ? (const eng_material_texgen_t *)nmo_world_get(engine->world, id, materials->texgen_cid)
        : NULL;
}

bool eng_material_set_texgen(nmo_engine_t *engine, nmo_object_id_t id, int32_t texgen,
                             nmo_object_id_t referential)
{
    eng_materials_t *materials = materials_state(engine);
    if (materials == NULL || materials->texgen_cid == 0 || eng_material(engine, id) == NULL) return false;
    eng_material_texgen_t *slot = nmo_world_sparse_ensure(engine->world, id, materials->texgen_cid);
    if (slot == NULL) return false;
    *slot = (eng_material_texgen_t){id, texgen, referential};
    return true;
}

/* The material as the world has it, with the texture generation a block set */
static bool material_desc(const nmo_engine_t *engine, nmo_object_id_t id, nmo_engine_material_t *out)
{
    const nmo_material_state_t *state = eng_material(engine, id);
    if (state == NULL) return false;
    eng_material_from_state(engine, id, state, out);
    out->texture = eng_material_texture(engine, id);
    const eng_material_texgen_t *texgen = material_texgen(engine, id);
    if (texgen != NULL) {
        out->texgen = texgen->texgen;
        out->texgen_referential = texgen->referential;
    }
    return true;
}

/* A material's members back into the world, as nmo_engine_material_t has them */
static void material_store(nmo_engine_t *engine, nmo_object_id_t id, const nmo_engine_material_t *desc,
                           bool texgen)
{
    nmo_material_state_t *state = eng_material_mut(engine, id);
    if (state == NULL) return;
    memcpy(&state->diffuse, desc->diffuse, sizeof(desc->diffuse));
    memcpy(&state->ambient, desc->ambient, sizeof(desc->ambient));
    memcpy(&state->specular, desc->specular, sizeof(desc->specular));
    memcpy(&state->emissive, desc->emissive, sizeof(desc->emissive));
    state->power = desc->power;
    state->texture_blend = desc->texture_blend;
    state->min_filter = desc->min_filter;
    state->mag_filter = desc->mag_filter;
    state->source_blend = desc->source_blend;
    state->dest_blend = desc->dest_blend;
    state->shade_mode = desc->shade_mode;
    state->fill_mode = desc->fill_mode;
    state->address_mode = desc->address_mode;
    state->border_color = desc->border_color;
    state->two_sided = desc->two_sided;
    state->z_write = desc->z_write;
    state->alpha_blend = desc->alpha_blend;
    state->alpha_test = desc->alpha_test;
    state->z_func = desc->z_func;
    state->alpha_func = desc->alpha_func;
    state->alpha_ref = desc->alpha_ref;
    eng_material_set_texture(engine, id, desc->texture);
    if (texgen && (desc->texgen != 0 || desc->texgen_referential != 0 ||
                   material_texgen(engine, id) != NULL ||
                   state->effect == VXEFFECT_TEXGEN || state->effect == VXEFFECT_TEXGENREF)) {
        eng_material_set_texgen(engine, id, desc->texgen, desc->texgen_referential);
    }
}

bool eng_texture_keyed(const nmo_engine_t *engine, nmo_object_id_t texture)
{
    return eng_texture_transparent(engine, texture);
}

/* RCKMaterial::SetAsCurrent leaves its own alpha test unset when the texture tests alpha */
static void eng_texture_alpha_test(const nmo_engine_t *engine, nmo_engine_material_t *desc)
{
    if (eng_texture_keyed(engine, desc->texture)) {
        desc->alpha_test = true;
        desc->alpha_func = VXCMP_GREATER;
        desc->alpha_ref = 0;
    }
}

bool nmo_engine_material(const nmo_engine_t *engine, nmo_object_id_t material,
                         nmo_engine_material_t *out)
{
    if (engine == NULL || out == NULL || !material_desc(engine, material, out)) return false;
    eng_texture_alpha_test(engine, out);
    return true;
}

nmo_object_id_t nmo_engine_material_create(nmo_engine_t *engine, const char *name)
{
    return engine != NULL ? eng_create_object(engine, NMO_CID_MATERIAL, name) : 0;
}

bool nmo_engine_material_set_colors(nmo_engine_t *engine, nmo_object_id_t id,
    const nmo_color_t *diffuse, const nmo_color_t *specular)
{
    nmo_material_state_t *material = engine != NULL ? eng_material_mut(engine, id) : NULL;
    if (material == NULL) return false;
    if (diffuse != NULL) material->diffuse = *diffuse;
    if (specular != NULL) material->specular = *specular;
    return true;
}

bool nmo_engine_material_set_blending(nmo_engine_t *engine, nmo_object_id_t id,
    bool enabled, int32_t source, int32_t destination, bool depth_write)
{
    nmo_material_state_t *material = engine != NULL ? eng_material_mut(engine, id) : NULL;
    if (material == NULL) return false;
    material->alpha_blend = enabled;
    material->source_blend = source;
    material->dest_blend = destination;
    material->z_write = depth_write;
    return true;
}

bool nmo_engine_material_set_texture(nmo_engine_t *engine, nmo_object_id_t material, nmo_object_id_t texture)
{
    if (engine == NULL) return false;
    return eng_material_set_texture(engine, material, texture);
}

void nmo_engine_material_assign_texture(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t texture)
{
    eng_material_set_texture(engine, id, texture);
}

/* CKMaterial::operator=: the source's members, the target keeping its effect */
bool nmo_engine_material_copy_values(nmo_engine_t *engine, nmo_object_id_t target, nmo_object_id_t source)
{
    nmo_engine_material_t copied;
    if (engine == NULL || target == 0 || source == 0 || !material_desc(engine, source, &copied) ||
        eng_material(engine, target) == NULL) {
        return false;
    }
    material_store(engine, target, &copied, false);
    return true;
}

static void materials_init(nmo_engine_t *engine, void *manager_state)
{
    eng_materials_t *materials = (eng_materials_t *)manager_state;
    const nmo_component_desc_t desc = {
        .kind = NMO_COMPONENT_SPARSE,
        .size = sizeof(eng_material_texgen_t),
        .align = _Alignof(eng_material_texgen_t),
    };
    (void)nmo_world_register_component(engine->world, &desc, &materials->texgen_cid);
}

static void free_materials(nmo_engine_t *engine, void *manager_state)
{
    eng_materials_t *materials = (eng_materials_t *)manager_state;
    if (materials == NULL) return;
    for (size_t i = 0; i < materials->custom_effect_ports.count; i++) {
        eng_storage_free(engine->world_allocator, (char *)NMO_ARRAY_DATA(eng_effect_port_t, &materials->custom_effect_ports)[i].name);
    }
    nmo_array_dispose(&materials->custom_effect_ports);
}

#ifdef NMO_COW_ENABLED
static void visit_material_values(const nmo_engine_t *engine, const void *state,
                                  eng_transfer_visitor_t *v)
{
    (void)state;
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world,
                          &(nmo_world_query_desc_t){.class_id = NMO_CID_MATERIAL, .derived = true}, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; ++i) {
            nmo_world_row_t row = nmo_world_iter_row(&it, i);
            const nmo_material_state_t *m = nmo_world_row_get(&row, NMO_CID_MATERIAL);
            if (!m) continue;
            /* CK references contain raw and resolved IDs plus a state tag.
             * Texture storage and effect buffers remain local. */
            ENG_TRANSFER(v, m->textures);
            ENG_TRANSFER(v, m->diffuse);
            ENG_TRANSFER(v, m->ambient);
            ENG_TRANSFER(v, m->specular);
            ENG_TRANSFER(v, m->emissive);
        }
    }
}
#endif

const eng_manager_desc_t eng_materials_desc = {
#ifdef NMO_COW_ENABLED
    .visit_transfer = visit_material_values,
#endif
    .name = "materials",
    .state_size = sizeof(eng_materials_t),
    .slot = ENG_MANAGER_SLOT_MATERIALS,
    .init = materials_init,
    .destroy = free_materials,
};

/* A material's members in a saved object state */
static nmo_status_t material_capture(nmo_engine_t *engine, nmo_object_id_t id, void *saved)
{
    return material_desc(engine, id, saved) ? NMO_OK : NMO_ERR_NOT_FOUND;
}

static nmo_status_t material_read(nmo_engine_t *engine, const eng_state_source_t *source, void *saved)
{
    const nmo_material_state_t *material = source->decoded->state;
    if (source->decoded->class_id != NMO_CID_MATERIAL || !material->has_material_data) return NMO_ERR_NOT_FOUND;
    eng_material_from_state(engine, source->id, material, saved);
    return NMO_OK;
}

static void material_apply(nmo_engine_t *engine, nmo_object_id_t id, const void *saved)
{
    material_store(engine, id, saved, true);
}

/* RCKMaterial::PrepareDependencies: its textures, and its effect parameter always */
static void material_prepare_dependencies(nmo_engine_t *engine, eng_copy_prepare_t *prepare,
                                          nmo_object_id_t id, nmo_class_id_t class_id)
{
    (void)class_id;
    const nmo_material_state_t *state = nmo_world_get(engine->world, id, NMO_CID_MATERIAL);
    if (state == NULL) return;
    if (eng_copy_prepare_dependencies(prepare, NMO_CID_MATERIAL) & 1u) {
        for (int i = 0; i < 4; i++) eng_copy_prepare_ref(prepare, &state->textures[i]);
    }
    eng_copy_prepare_ref(prepare, &state->effect_parameter);
}

/* The world's copy of the row brings the material's members, its textures mapped to their
   copies; the texture generation a block set goes with it, its referential mapped too */
static void material_remap_dependencies(nmo_engine_t *engine, nmo_object_id_t original,
                                        nmo_object_id_t copy, const eng_copy_t *set)
{
    const eng_material_texgen_t *texgen = material_texgen(engine, original);
    if (texgen == NULL) return;
    int32_t generation = texgen->texgen;
    nmo_object_id_t referential = eng_copy_remap(set, texgen->referential, true);
    eng_material_set_texgen(engine, copy, generation, referential);
}

static nmo_status_t match_texgen_parameter(
    const nmo_material_state_t *material, uint32_t texgen, bool with_ref,
    nmo_object_id_t mapped_ref, const eng_export_context_t *ctx, bool *matches)
{
    *matches = false;
    if (!material->has_effect_param || ctx->find_exported_state == NULL) return NMO_OK;
    nmo_class_id_t class_id;
    void *raw = ctx->find_exported_state(
        ctx->user, nmo_ref_runtime_id(&material->effect_parameter), &class_id);
    const nmo_parameter_state_t *param = nmo_parameter_state_from_raw(class_id, raw);
    if (param == NULL || !param->has_state ||
        (class_id == NMO_CID_PARAMETERLOCAL && ((nmo_parameterlocal_state_t *)raw)->is_myself)) {
        return NMO_OK;
    }
    if (!with_ref) {
        *matches = nmo_guid_equals(param->type_guid, CKPGUID_TEXGENEFFECT) &&
            param->mode == CKPARAM_MODE_BUFFER && param->buffer_data.count == sizeof(texgen) &&
            memcmp(param->buffer_data.data, &texgen, sizeof(texgen)) == 0;
        return NMO_OK;
    }
    if (!nmo_guid_equals(param->type_guid, CKPGUID_TEXGENREFEFFECT) ||
        param->mode != CKPARAM_MODE_SUBCHUNK) return NMO_OK;
    nmo_arena_t *scratch = nmo_arena_create(NULL, 4096u);
    if (scratch == NULL) return NMO_ERR_NOMEM;
    nmo_parameter_struct_member_t *members;
    size_t count;
    nmo_status_t st = nmo_parameter_read_struct(param, scratch, &members, &count);
    *matches = st == NMO_OK && count == 2u &&
        nmo_guid_equals(members[0].type_guid, CKPGUID_TEXGENEFFECT) &&
        members[0].mode == CKPARAM_MODE_BUFFER && members[0].buffer_size == sizeof(texgen) &&
        memcmp(members[0].buffer_data, &texgen, sizeof(texgen)) == 0 &&
        nmo_guid_equals(members[1].type_guid, CKPGUID_3DENTITY) &&
        members[1].mode == CKPARAM_MODE_OBJECT && members[1].object_id == mapped_ref;
    nmo_arena_destroy(scratch);
    return st == NMO_ERR_NOMEM ? st : NMO_OK;
}

static nmo_status_t project_material_texgen_effect(
    int32_t texgen,
    nmo_object_id_t referential,
    nmo_material_state_t *dst,
    const eng_export_context_t *ctx)
{
    if (texgen == 0) {
        if (dst->effect == VXEFFECT_TEXGEN || dst->effect == VXEFFECT_TEXGENREF) {
            dst->effect = 0u;
            dst->has_effect = 0u;
            dst->has_effect_param = 0u;
            dst->effect_parameter = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
        }
        return NMO_OK;
    }

    const uint32_t texgen_val = (uint32_t)texgen;
    const bool with_ref = referential != 0u;
    const nmo_object_id_t mapped_ref = with_ref ? ctx->map_id(ctx->user, referential) : 0u;
    bool matches;
    NMO_RETURN_IF_ERROR(match_texgen_parameter(dst, texgen_val, with_ref, mapped_ref, ctx, &matches));
    if (matches) {
        dst->effect = with_ref ? VXEFFECT_TEXGENREF : VXEFFECT_TEXGEN;
        dst->has_effect = 1u;
        return NMO_OK;
    }
    /* The override belongs to the material. Its original parameter is an
       independently addressable object, including when a graph also uses it. */
    nmo_object_id_t param_id = NMO_OBJECT_ID_NONE;
    void *raw_state = NULL;
    NMO_RETURN_IF_ERROR(ctx->add_synthetic_object(
        ctx->user, NMO_CID_PARAMETERLOCAL, with_ref ? "TexGen Params" : "TexGen Type",
        0u, &param_id, &raw_state));
    nmo_parameter_state_t *pstate = &((nmo_parameterlocal_state_t *)raw_state)->base;
    nmo_status_t st = NMO_OK;
    if (!with_ref) {
        pstate->type_guid = CKPGUID_TEXGENEFFECT;
        pstate->mode = CKPARAM_MODE_BUFFER;
        pstate->has_state = true;
        pstate->subchunk = NULL;
        pstate->object_ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
        pstate->manager_guid = NMO_GUID_NULL;
        pstate->manager_value = 0;
        st = nmo_array_resize(&pstate->buffer_data, sizeof(texgen_val));
        if (st != NMO_OK) {
            return st;
        }
        memcpy(pstate->buffer_data.data, &texgen_val, sizeof(texgen_val));
        dst->effect = VXEFFECT_TEXGEN;
    } else {
        const nmo_parameter_struct_member_t members[2] = {
            {
                .type_guid = CKPGUID_TEXGENEFFECT,
                .mode = CKPARAM_MODE_BUFFER,
                .buffer_data = &texgen_val,
                .buffer_size = sizeof(texgen_val),
            },
            {
                .type_guid = CKPGUID_3DENTITY,
                .mode = CKPARAM_MODE_OBJECT,
                .object_id = mapped_ref,
            },
        };
        st = nmo_parameter_set_struct(
            pstate, ctx->arena, CKPGUID_TEXGENREFEFFECT, members, 2u);
        if (st != NMO_OK) {
            return st;
        }
        dst->effect = VXEFFECT_TEXGENREF;
    }
    dst->has_effect = 1u;
    dst->has_effect_param = 1u;
    dst->effect_parameter = nmo_ref_from_id(param_id);
    return NMO_OK;
}

static nmo_status_t material_export_state(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    void *exported_state,
    const eng_export_context_t *ctx)
{
    (void)class_id;
    const eng_material_texgen_t *tg = material_texgen(engine, id);
    if (tg == NULL) {
        return NMO_OK;
    }
    nmo_material_state_t *dst = (nmo_material_state_t *)exported_state;
    if (tg->texgen != 0) {
        const nmo_material_state_t *live = (const nmo_material_state_t *)
            nmo_world_get(engine->world, id, NMO_CID_MATERIAL);
        if (live != NULL && live->has_effect_param &&
            (live->effect == VXEFFECT_TEXGEN || live->effect == VXEFFECT_TEXGENREF)) {
            const nmo_object_id_t live_param = nmo_world_ref(engine->world, id, &live->effect_parameter);
            if (live_param != NMO_OBJECT_ID_NONE &&
                nmo_world_has(engine->world, live_param) &&
                ctx->map_id(ctx->user, live_param) == NMO_OBJECT_ID_NONE) {
                dst->has_effect_param = 0u;
                dst->effect_parameter = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
                return NMO_OK;
            }
        }
    }
    return project_material_texgen_effect(
        tg->texgen, tg->referential, dst, ctx);
}

static nmo_status_t material_export_ic(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const void *saved_data,
    void *dst_state,
    uint32_t *io_save_flags,
    const eng_export_context_t *ctx)
{
    (void)engine;
    (void)id;
    (void)class_id;
    const nmo_engine_material_t *desc = (const nmo_engine_material_t *)saved_data;
    nmo_material_state_t *dst = (nmo_material_state_t *)dst_state;
    memcpy(&dst->diffuse, desc->diffuse, sizeof(desc->diffuse));
    memcpy(&dst->ambient, desc->ambient, sizeof(desc->ambient));
    memcpy(&dst->specular, desc->specular, sizeof(desc->specular));
    memcpy(&dst->emissive, desc->emissive, sizeof(desc->emissive));
    dst->power = desc->power;
    dst->texture_blend = desc->texture_blend;
    dst->min_filter = desc->min_filter;
    dst->mag_filter = desc->mag_filter;
    dst->source_blend = desc->source_blend;
    dst->dest_blend = desc->dest_blend;
    dst->shade_mode = desc->shade_mode;
    dst->fill_mode = desc->fill_mode;
    dst->address_mode = desc->address_mode;
    dst->border_color = desc->border_color;
    dst->two_sided = desc->two_sided ? 1u : 0u;
    dst->z_write = desc->z_write ? 1u : 0u;
    dst->alpha_blend = desc->alpha_blend ? 1u : 0u;
    dst->alpha_test = desc->alpha_test ? 1u : 0u;
    dst->z_func = desc->z_func;
    dst->alpha_func = desc->alpha_func;
    dst->alpha_ref = desc->alpha_ref;
    nmo_object_id_t mapped_tex = desc->texture != 0u
        ? ctx->map_id(ctx->user, desc->texture)
        : NMO_OBJECT_ID_NONE;
    dst->textures[0] = nmo_ref_from_id(mapped_tex);
    dst->has_material_data = 1u;
    *io_save_flags |= CK_STATESAVE_MATERIALONLY;
    return project_material_texgen_effect(
        desc->texgen, desc->texgen_referential, dst, ctx);
}

static void material_export_dependencies(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const eng_export_dep_collector_t *deps)
{
    (void)class_id;
    const nmo_material_state_t *state =
        (const nmo_material_state_t *)nmo_world_get(engine->world, id, NMO_CID_MATERIAL);
    if (state == NULL) {
        return;
    }
    if ((deps->class_mask(deps->user, NMO_CID_MATERIAL) & 1u) != 0u) {
        for (int i = 0; i < 4; ++i) {
            deps->add_ref(deps->user, &state->textures[i]);
        }
    }
    deps->add_ref(deps->user, &state->effect_parameter);
    const eng_material_texgen_t *override = material_texgen(engine, id);
    if (override != NULL && override->texgen != 0) {
        deps->add_id(deps->user, override->referential);
    }
}

const eng_object_kind_t eng_material_kind = {
    .name = "material",
    .class_id = NMO_CID_MATERIAL,
    .saved_size = sizeof(nmo_engine_material_t),
    .capture = material_capture,
    .read = material_read,
    .apply = material_apply,
    .prepare_dependencies = material_prepare_dependencies,
    .remap_dependencies = material_remap_dependencies,
    .export_state = material_export_state,
    .export_ic = material_export_ic,
    .export_dependencies = material_export_dependencies,
};

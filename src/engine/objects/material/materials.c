/**
 * @file materials.c
 * @brief Materials as the file has them and as blocks change them
 *        (CKMaterial::SetDiffuse, ...), and the material effect ports.
 */

#include "../../engine_internal.h"
#include "../../kernel/graph/block_util.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "type/nmo_type_query.h"

#include "core/nmo_arena.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_texture_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"

#include <string.h>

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
    size_t custom = (size_t)index - builtin_count;
    return custom < engine->materials.custom_effect_ports.count ? &engine->materials.custom_effect_ports.data[custom] : NULL;
}

nmo_status_t nmo_engine_register_material_effect_port(nmo_engine_t *engine, nmo_guid_t type,
                                                      const char *name, int32_t *index)
{
    if (engine == NULL || index == NULL || (!nmo_guid_is_null(type) && name == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (engine->ending) return NMO_ERR_INVALID_STATE;
    size_t next = engine->materials.custom_effect_ports.count + sizeof(builtin_effect_ports) / sizeof(*builtin_effect_ports);
    if (next > INT32_MAX) return NMO_ERR_NOMEM;
    char *copy = !nmo_guid_is_null(type) ? eng_storage_strdup(engine->region_storage, name) : NULL;
    if (!nmo_guid_is_null(type) && copy == NULL) return NMO_ERR_NOMEM;
    eng_effect_port_t *slot = NULL;
    if (!ENG_RUNTIME_PUSH(engine, engine->materials.custom_effect_ports, slot)) {
        eng_storage_free(engine->region_storage, copy);
        return NMO_ERR_NOMEM;
    }
    *slot = (eng_effect_port_t){type, copy};
    *index = (int32_t)next;
    return NMO_OK;
}

nmo_object_id_t nmo_engine_material_texture(nmo_engine_t *engine, nmo_object_id_t material)
{
    if (engine == NULL || eng_map_get(&engine->destroyed, material) >= 0) return 0;
    const eng_material_t *state = eng_material(engine, material);
    nmo_object_id_t texture = state != NULL ? state->desc.texture : 0;
    return nmo_world_get(engine->world, texture, NMO_CID_TEXTURE) != NULL ? texture : 0;
}

/* ============================================================================
 * Materials
 * ============================================================================ */

#define VXEFFECT_TEXGEN 1
#define VXEFFECT_TEXGENREF 2
/* CKStructSaver's subchunk: this identifier, the member count, then a CKParameter chunk each */
#define CK_STRUCT_IDENTIFIER 0x12348765u
#define CK_PARAMETER_IDENTIFIER 0x40u

/*
 * A member of a struct parameter's subchunk (CKParameter::Load): a buffer
 * (state 1) into `out_buffer`, or an object (state 2) into `out_object`, as
 * its file ID. False when it holds neither.
 */
static bool eng_struct_member(nmo_chunk_t *member, uint32_t *out_buffer, nmo_object_id_t *out_object)
{
    nmo_guid_t guid;
    uint32_t state = 0;
    if (nmo_chunk_start_read(member) != NMO_OK ||
        nmo_chunk_seek_identifier(member, CK_PARAMETER_IDENTIFIER) != NMO_OK ||
        nmo_chunk_read_guid(member, &guid) != NMO_OK || nmo_chunk_read_dword(member, &state) != NMO_OK) {
        return false;
    }
    if (state == 2) {
        return nmo_chunk_read_object_id(member, out_object) == NMO_OK;
    }
    void *data = NULL;
    size_t size = 0;
    if (state != 1 || nmo_chunk_read_buffer(member, &data, &size) != NMO_OK || data == NULL ||
        size < sizeof(*out_buffer)) {
        return false;
    }
    memcpy(out_buffer, data, sizeof(*out_buffer));
    return true;
}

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
    nmo_object_id_t param = nmo_world_ref(engine->world, id, &state->effect_parameter);
    nmo_world_row_t object_row;
    bool object_found = nmo_world_resolve((param != 0) ? engine->world : NULL, param, &object_row);
    const nmo_parameter_state_t *value =
        object_found ? (const nmo_parameter_state_t *)nmo_world_row_get(&object_row, NMO_CID_PARAMETER) : NULL;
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
    if (value->mode != CKPARAM_MODE_SUBCHUNK || value->subchunk == NULL) {
        return;
    }
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096u);
    nmo_chunk_t *saved = arena != NULL ? nmo_chunk_clone(value->subchunk, arena) : NULL;
    int32_t count = 0;
    if (saved != NULL && nmo_chunk_start_read(saved) == NMO_OK &&
        nmo_chunk_seek_identifier(saved, CK_STRUCT_IDENTIFIER) == NMO_OK &&
        nmo_chunk_read_int(saved, &count) == NMO_OK) {
        for (int32_t i = 0; i < count && i < 2; i++) {
            nmo_chunk_t *member = NULL;
            if (nmo_chunk_read_sub_chunk(saved, &member) != NMO_OK || member == NULL) {
                break;
            }
            uint32_t texgen = 0;
            nmo_object_id_t referential = 0;
            if (eng_struct_member(member, &texgen, &referential)) {
                if (i == 0) {
                    out->texgen = (int32_t)texgen;
                } else {
                    const eng_module_t *module = eng_module_of(engine, id, NULL);
                    out->texgen_referential =
                        module != NULL && referential != 0 ? eng_module_id(module, referential) : 0;
                }
            }
            nmo_chunk_destroy(member);
        }
    }
    nmo_arena_destroy(arena);
}

/* RCKMaterial as it loads: colors, the texture, and the packed modes and flags */
void eng_material_from_state(const nmo_engine_t *engine, nmo_object_id_t id,
                                    const nmo_material_state_t *state, nmo_engine_material_t *out)
{
    memset(out, 0, sizeof(*out));
    eng_color_floats(state->diffuse_color, out->diffuse);
    eng_color_floats(state->ambient_color, out->ambient);
    eng_color_floats(state->specular_color, out->specular);
    eng_color_floats(state->emissive_color, out->emissive);
    out->power = state->specular_power;
    out->texture = nmo_world_ref(engine->world, id, &state->textures[0]);
    uint32_t modes = state->packed_modes;
    out->texture_blend = (int32_t)(modes & 0xFu);
    out->min_filter = (int32_t)((modes >> 4) & 0xFu);
    out->mag_filter = (int32_t)((modes >> 8) & 0xFu);
    out->source_blend = (int32_t)((modes >> 12) & 0xFu);
    out->dest_blend = (int32_t)((modes >> 16) & 0xFu);
    out->shade_mode = (int32_t)((modes >> 20) & 0xFu);
    out->fill_mode = (int32_t)((modes >> 24) & 0xFu);
    out->address_mode = (int32_t)((modes >> 28) & 0xFu);
    out->border_color = state->texture_border_color;
    uint32_t flags = state->packed_flags;
    out->two_sided = (flags & 0x01u) != 0;
    out->z_write = (flags & 0x02u) != 0;
    out->alpha_blend = (flags & 0x08u) != 0;
    out->alpha_test = (flags & 0x10u) != 0;
    out->z_func = (int32_t)((flags >> 8) & 0xFu);
    out->alpha_func = (int32_t)((flags >> 16) & 0xFu);
    out->alpha_ref = (uint8_t)(flags >> 24);
    eng_material_texgen(engine, id, state, out);
}

eng_material_t *eng_material(nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t at = eng_map_get(&engine->materials.material_map, id);
    if (at >= 0) {
        return &engine->materials.materials.data[at];
    }
    nmo_world_row_t object_row;
    bool object_found = nmo_world_resolve((id != 0) ? engine->world : NULL, id, &object_row);
    if (!object_found || object_row.class_id != NMO_CID_MATERIAL) {
        return NULL;
    }
    const nmo_material_state_t *state = (const nmo_material_state_t *)nmo_world_row_get(&object_row, NMO_CID_MATERIAL);
    if (state == NULL) {
        return NULL;
    }
    eng_material_t *material = NULL;
    if (!ENG_RUNTIME_PUSH(engine, engine->materials.materials, material)) {
        return NULL;
    }
    material->id = id;
    eng_material_from_state(engine, id, state, &material->desc);
    if (!eng_map_put(&engine->materials.material_map, id,
                     (int32_t)engine->materials.materials.count - 1)) {
        engine->materials.materials.count--;
        return NULL;
    }
    return material;
}

eng_material_t *eng_material_new(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_material_t *material = NULL;
    if (id == 0 || !ENG_RUNTIME_PUSH(engine, engine->materials.materials, material)) {
        return NULL;
    }
    material->id = id;
    nmo_engine_material_t *d = &material->desc;
    const float diffuse[4] = {0.7f, 0.7f, 0.7f, 1.0f}, ambient[4] = {0.3f, 0.3f, 0.3f, 1.0f};
    const float specular[4] = {0.5f, 0.5f, 0.5f, 1.0f}, emissive[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    memcpy(d->diffuse, diffuse, sizeof(diffuse));
    memcpy(d->ambient, ambient, sizeof(ambient));
    memcpy(d->specular, specular, sizeof(specular));
    memcpy(d->emissive, emissive, sizeof(emissive));
    d->texture_blend = VXTEXTUREBLEND_MODULATEALPHA;
    d->min_filter = d->mag_filter = VXTEXTUREFILTER_LINEAR;
    d->address_mode = VXTEXTURE_ADDRESSWRAP;
    d->source_blend = VXBLEND_ONE;
    d->dest_blend = VXBLEND_ZERO;
    d->shade_mode = VXSHADE_GOURAUD;
    d->fill_mode = VXFILL_SOLID;
    d->z_write = true;
    d->z_func = VXCMP_LESSEQUAL;
    d->alpha_func = VXCMP_ALWAYS;
    if (!eng_map_put(&engine->materials.material_map, id, (int32_t)engine->materials.materials.count - 1)) {
        engine->materials.materials.count--;
        return NULL;
    }
    return material;
}

bool eng_texture_keyed(const nmo_engine_t *engine, nmo_object_id_t texture)
{
    if (texture != 0 && eng_texture_transparent(engine, texture)) return true;
    nmo_world_row_t object_row;
    bool object_found = nmo_world_resolve((texture != 0) ? engine->world : NULL, texture, &object_row);
    const nmo_texture_state_t *state =
        object_found && object_row.class_id == NMO_CID_TEXTURE
            ? (const nmo_texture_state_t *)nmo_world_row_get(&object_row, NMO_CID_TEXTURE)
            : NULL;
    return state != NULL && state->is_transparent;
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
    if (engine == NULL || out == NULL) {
        return false;
    }
    int32_t at = eng_map_get(&engine->materials.material_map, material);
    if (at >= 0) {
        *out = engine->materials.materials.data[at].desc;
        eng_texture_alpha_test(engine, out);
        return true;
    }
    nmo_world_row_t object_row;
    bool object_found = nmo_world_resolve((material != 0) ? engine->world : NULL, material, &object_row);
    const nmo_material_state_t *state =
        object_found && object_row.class_id == NMO_CID_MATERIAL
            ? (const nmo_material_state_t *)nmo_world_row_get(&object_row, NMO_CID_MATERIAL)
            : NULL;
    if (state == NULL) {
        return false;
    }
    eng_material_from_state(engine, material, state, out);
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
    eng_material_t *material = engine != NULL ? eng_material(engine, id) : NULL;
    if (material == NULL) return false;
    if (diffuse != NULL) {
        const float rgba[] = {diffuse->r, diffuse->g, diffuse->b, diffuse->a};
        memcpy(material->desc.diffuse, rgba, sizeof(rgba));
    }
    if (specular != NULL) {
        const float rgba[] = {specular->r, specular->g, specular->b, specular->a};
        memcpy(material->desc.specular, rgba, sizeof(rgba));
    }
    return true;
}

bool nmo_engine_material_set_blending(nmo_engine_t *engine, nmo_object_id_t id,
    bool enabled, int32_t source, int32_t destination, bool depth_write)
{
    eng_material_t *material = engine != NULL ? eng_material(engine, id) : NULL;
    if (material == NULL) return false;
    material->desc.alpha_blend = enabled;
    material->desc.source_blend = source;
    material->desc.dest_blend = destination;
    material->desc.z_write = depth_write;
    return true;
}

bool nmo_engine_block_set_material_texture(nmo_engine_block_t *block, nmo_object_id_t id, int input)
{
    if (block == NULL) return false;
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    if (eng_material(engine, id) == NULL) return false;
    nmo_object_id_t texture = nmo_engine_block_get_input_object(block, input);
    /* Active evaluation may grow the material table. Resolve the destination again. */
    eng_material_t *material = eng_material(engine, id);
    if (material == NULL) return false;
    material->desc.texture = texture;
    return true;
}

void nmo_engine_material_assign_texture(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t texture)
{
    eng_material_t *material = eng_material(engine, id);
    if (material != NULL) {
        material->desc.texture = texture;
    }
}

/* The texture was destroyed: the materials that use it use none */
static void material_forget_texture(nmo_engine_t *engine, void *manager_state, nmo_object_id_t texture)
{
    (void)manager_state;
    for (size_t i = 0; i < engine->materials.materials.count; i++) {
        nmo_engine_material_t *material = &engine->materials.materials.data[i].desc;
        if (material->texture == texture) material->texture = 0;
    }
}

static void materials_init(nmo_engine_t *engine, void *manager_state)
{
    (void)manager_state;
    engine->materials.material_map.allocator = engine->region_storage;
}

static void free_materials(nmo_engine_t *engine, void *manager_state)
{
    (void)manager_state;
    eng_materials_t *materials = &engine->materials;
    for (size_t i = 0; i < materials->custom_effect_ports.count; i++) {
        eng_storage_free(engine->region_storage, (char *)materials->custom_effect_ports.data[i].name);
    }
    eng_storage_free(engine->region_storage, materials->custom_effect_ports.data);
    eng_storage_free(engine->region_storage, materials->materials.data);
    eng_map_release(&materials->material_map);
}

const eng_manager_desc_t eng_materials_desc = {
    .name = "materials",
    .forget_object = material_forget_texture,
    .init = materials_init,
    .destroy = free_materials,
};

/* A material's members in a saved object state */
static nmo_status_t material_capture(nmo_engine_t *engine, nmo_object_id_t id, void *saved)
{
    const eng_material_t *material = eng_material(engine, id);
    if (material == NULL) return NMO_ERR_NOT_FOUND;
    *(nmo_engine_material_t *)saved = material->desc;
    return NMO_OK;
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
    eng_material_t *material = eng_material(engine, id);
    if (material != NULL) material->desc = *(const nmo_engine_material_t *)saved;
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
        nmo_engine_material_t runtime;
        if (nmo_engine_material(engine, id, &runtime)) eng_copy_prepare_object(prepare, runtime.texture);
    }
    eng_copy_prepare_ref(prepare, &state->effect_parameter);
}

static void material_remap_dependencies(nmo_engine_t *engine, nmo_object_id_t original,
                                        nmo_object_id_t copy, const eng_copy_t *set)
{
    nmo_engine_material_t material;
    if (!nmo_engine_material(engine, original, &material)) return;
    eng_material_t *dest = eng_material(engine, copy);
    if (dest == NULL) return;
    material.texture = eng_copy_remap(set, material.texture,
                                      (eng_copy_class_dependencies(set, NMO_CID_MATERIAL) & 1u) != 0);
    material.texgen_referential = eng_copy_remap(set, material.texgen_referential, true);
    dest->desc = material;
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
};

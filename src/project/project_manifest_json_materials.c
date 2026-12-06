#include "project_manifest_json_internal.h"

#include <stdio.h>
#include <string.h>

static const manifest_enum_entry_t MANIFEST_TEXTURE_BLEND_MODES[] = {
    {"decal", VXTEXTUREBLEND_DECAL},
    {"modulate", VXTEXTUREBLEND_MODULATE},
    {"decal_alpha", VXTEXTUREBLEND_DECALALPHA},
    {"modulate_alpha", VXTEXTUREBLEND_MODULATEALPHA},
    {"copy", VXTEXTUREBLEND_COPY},
    {"add", VXTEXTUREBLEND_ADD},
};

static const manifest_enum_entry_t MANIFEST_BLEND_FACTORS[] = {
    {"zero", VXBLEND_ZERO},
    {"one", VXBLEND_ONE},
    {"src_color", VXBLEND_SRCCOLOR},
    {"inv_src_color", VXBLEND_INVSRCCOLOR},
    {"src_alpha", VXBLEND_SRCALPHA},
    {"inv_src_alpha", VXBLEND_INVSRCALPHA},
    {"dest_alpha", VXBLEND_DESTALPHA},
    {"inv_dest_alpha", VXBLEND_INVDESTALPHA},
    {"dest_color", VXBLEND_DESTCOLOR},
    {"inv_dest_color", VXBLEND_INVDESTCOLOR},
};

static const manifest_enum_entry_t MANIFEST_FILTER_MODES[] = {
    {"nearest", VXTEXTUREFILTER_NEAREST},
    {"linear", VXTEXTUREFILTER_LINEAR},
    {"mip_nearest", VXTEXTUREFILTER_MIPNEAREST},
    {"mip_linear", VXTEXTUREFILTER_MIPLINEAR},
    {"linear_mip_nearest", VXTEXTUREFILTER_LINEARMIPNEAREST},
    {"linear_mip_linear", VXTEXTUREFILTER_LINEARMIPLINEAR},
    {"anisotropic", VXTEXTUREFILTER_ANISOTROPIC},
};

static const manifest_enum_entry_t MANIFEST_WRAP_MODES[] = {
    {"wrap", VXTEXTURE_ADDRESSWRAP},
    {"mirror", VXTEXTURE_ADDRESSMIRROR},
    {"clamp", VXTEXTURE_ADDRESSCLAMP},
    {"border", VXTEXTURE_ADDRESSBORDER},
};

static const manifest_enum_entry_t MANIFEST_ALPHA_FUNCS[] = {
    {"never", VXCMP_NEVER},
    {"less", VXCMP_LESS},
    {"equal", VXCMP_EQUAL},
    {"less_equal", VXCMP_LESSEQUAL},
    {"greater", VXCMP_GREATER},
    {"not_equal", VXCMP_NOTEQUAL},
    {"greater_equal", VXCMP_GREATEREQUAL},
    {"always", VXCMP_ALWAYS},
};

static const manifest_enum_entry_t MANIFEST_TEXTURE_FORMATS[] = {
    {"argb8888", _32_ARGB8888},
    {"rgb888", _32_RGB888},
    {"rgb565", _16_RGB565},
    {"argb1555", _16_ARGB1555},
    {"argb4444", _16_ARGB4444},
};

static nmo_status_t manifest_parse_enum_field(
    yyjson_val *obj,
    const char *key,
    const char *context,
    const char *subpath,
    const manifest_enum_entry_t *entries,
    size_t entry_count,
    const char *err_msg,
    bool *out_has,
    int *out_value)
{
    yyjson_val *val = yyjson_obj_get(obj, key);
    if (!val) {
        return NMO_OK;
    }
    if (!yyjson_is_str(val)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest %s.%s must be a string", context, subpath);
    }
    int parsed = 0;
    if (!manifest_lookup_enum(yyjson_get_str(val), entries, entry_count, &parsed)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "%s", err_msg);
    }
    *out_has = true;
    *out_value = parsed;
    return NMO_OK;
}

static nmo_status_t manifest_parse_material_render_flags(
    yyjson_val *material,
    const char *context,
    nmo_project_material_render_flags_t *out_flags,
    bool *out_has_flags)
{
    if (!out_flags || !out_has_flags) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "material render flag outputs are required");
    }
    memset(out_flags, 0, sizeof(*out_flags));
    *out_has_flags = false;

    yyjson_val *blend = yyjson_obj_get(material, "blend");
    if (blend) {
        static const char *const allowed[] = {"texture", "source", "destination", NULL};
        NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(blend, "material.blend", allowed));
        int parsed = 0;
        NMO_RETURN_IF_ERROR(manifest_parse_enum_field(
            blend, "texture", context, "blend.texture",
            MANIFEST_TEXTURE_BLEND_MODES,
            sizeof(MANIFEST_TEXTURE_BLEND_MODES) / sizeof(MANIFEST_TEXTURE_BLEND_MODES[0]),
            "unsupported material texture blend",
            &out_flags->has_texture_blend, &parsed));
        if (out_flags->has_texture_blend) {
            out_flags->texture_blend = (VXTEXTURE_BLENDMODE)parsed;
        }
        NMO_RETURN_IF_ERROR(manifest_parse_enum_field(
            blend, "source", context, "blend.source",
            MANIFEST_BLEND_FACTORS,
            sizeof(MANIFEST_BLEND_FACTORS) / sizeof(MANIFEST_BLEND_FACTORS[0]),
            "unsupported material blend factor",
            &out_flags->has_source_blend, &parsed));
        if (out_flags->has_source_blend) {
            out_flags->source_blend = (VXBLEND_MODE)parsed;
        }
        NMO_RETURN_IF_ERROR(manifest_parse_enum_field(
            blend, "destination", context, "blend.destination",
            MANIFEST_BLEND_FACTORS,
            sizeof(MANIFEST_BLEND_FACTORS) / sizeof(MANIFEST_BLEND_FACTORS[0]),
            "unsupported material blend factor",
            &out_flags->has_destination_blend, &parsed));
        if (out_flags->has_destination_blend) {
            out_flags->destination_blend = (VXBLEND_MODE)parsed;
        }
    }

    yyjson_val *filter = yyjson_obj_get(material, "filter");
    if (filter) {
        static const char *const allowed[] = {"min", "mag", NULL};
        NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(filter, "material.filter", allowed));
        int parsed = 0;
        NMO_RETURN_IF_ERROR(manifest_parse_enum_field(
            filter, "min", context, "filter.min",
            MANIFEST_FILTER_MODES,
            sizeof(MANIFEST_FILTER_MODES) / sizeof(MANIFEST_FILTER_MODES[0]),
            "unsupported material filter mode",
            &out_flags->has_min_filter, &parsed));
        if (out_flags->has_min_filter) {
            out_flags->min_filter = (VXTEXTURE_FILTERMODE)parsed;
        }
        NMO_RETURN_IF_ERROR(manifest_parse_enum_field(
            filter, "mag", context, "filter.mag",
            MANIFEST_FILTER_MODES,
            sizeof(MANIFEST_FILTER_MODES) / sizeof(MANIFEST_FILTER_MODES[0]),
            "unsupported material filter mode",
            &out_flags->has_mag_filter, &parsed));
        if (out_flags->has_mag_filter) {
            out_flags->mag_filter = (VXTEXTURE_FILTERMODE)parsed;
        }
    }

    {
        int parsed = 0;
        NMO_RETURN_IF_ERROR(manifest_parse_enum_field(
            material, "wrap", context, "wrap",
            MANIFEST_WRAP_MODES,
            sizeof(MANIFEST_WRAP_MODES) / sizeof(MANIFEST_WRAP_MODES[0]),
            "unsupported material wrap mode",
            &out_flags->has_wrap, &parsed));
        if (out_flags->has_wrap) {
            out_flags->wrap = (VXTEXTURE_ADDRESSMODE)parsed;
        }
    }

    yyjson_val *alpha = yyjson_obj_get(material, "alpha");
    if (alpha) {
        static const char *const allowed[] = {"func", "ref", NULL};
        NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(alpha, "material.alpha", allowed));
        yyjson_val *func = yyjson_obj_get(alpha, "func");
        yyjson_val *ref = yyjson_obj_get(alpha, "ref");
        if (!func && !ref) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest %s.alpha needs func or ref", context);
        }
        int parsed = 0;
        NMO_RETURN_IF_ERROR(manifest_parse_enum_field(
            alpha, "func", context, "alpha.func",
            MANIFEST_ALPHA_FUNCS,
            sizeof(MANIFEST_ALPHA_FUNCS) / sizeof(MANIFEST_ALPHA_FUNCS[0]),
            "unsupported material alpha func",
            &out_flags->has_alpha_func, &parsed));
        if (out_flags->has_alpha_func) {
            out_flags->alpha_func = (VXCMPFUNC)parsed;
        }
        if (ref) {
            if (!yyjson_is_uint(ref) || yyjson_get_uint(ref) > 255u) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                                 "manifest %s.alpha.ref must be 0..255", context);
            }
            out_flags->has_alpha_ref = true;
            out_flags->alpha_ref = (uint8_t)yyjson_get_uint(ref);
        }
    }

    yyjson_val *two_sided = yyjson_obj_get(material, "two_sided");
    if (two_sided) {
        if (!yyjson_is_bool(two_sided)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest %s.two_sided must be a boolean", context);
        }
        out_flags->has_two_sided = true;
        out_flags->two_sided = yyjson_get_bool(two_sided);
    }
    yyjson_val *z_write = yyjson_obj_get(material, "z_write");
    if (z_write) {
        if (!yyjson_is_bool(z_write)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest %s.z_write must be a boolean", context);
        }
        out_flags->has_z_write = true;
        out_flags->z_write = yyjson_get_bool(z_write);
    }

    *out_has_flags =
        out_flags->has_texture_blend ||
        out_flags->has_source_blend ||
        out_flags->has_destination_blend ||
        out_flags->has_min_filter ||
        out_flags->has_mag_filter ||
        out_flags->has_wrap ||
        out_flags->has_alpha_func ||
        out_flags->has_alpha_ref ||
        out_flags->has_two_sided ||
        out_flags->has_z_write;
    NMO_RETURN_OK();
}

/* material.texture_save: "embedded" (the default) stores the images in the
   file, "external" stores their file names for the engine to load. */
static nmo_status_t manifest_parse_texture_save(
    yyjson_val *material,
    const char *context,
    bool *out_external)
{
    *out_external = false;
    const char *mode = NULL;
    NMO_RETURN_IF_ERROR(manifest_optional_string(material, "texture_save", &mode));
    if (!mode || strcmp(mode, "embedded") == 0) {
        NMO_RETURN_OK();
    }
    if (strcmp(mode, "external") == 0) {
        *out_external = true;
        NMO_RETURN_OK();
    }
    NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                     "manifest %s.texture_save must be \"embedded\" or \"external\"",
                     context);
}

/* material.texture_format: the pixel format the engine keeps the textures in. */
static nmo_status_t manifest_parse_texture_format(
    yyjson_val *material,
    const char *context,
    bool *out_has_format,
    VX_PIXELFORMAT *out_format)
{
    *out_has_format = false;
    const char *name = NULL;
    NMO_RETURN_IF_ERROR(manifest_optional_string(material, "texture_format", &name));
    if (!name) {
        NMO_RETURN_OK();
    }
    int parsed = 0;
    if (manifest_lookup_enum(
            name,
            MANIFEST_TEXTURE_FORMATS,
            sizeof(MANIFEST_TEXTURE_FORMATS) / sizeof(MANIFEST_TEXTURE_FORMATS[0]),
            &parsed)) {
        *out_has_format = true;
        *out_format = (VX_PIXELFORMAT)parsed;
        NMO_RETURN_OK();
    }
    NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                     "manifest %s.texture_format '%s' is not one of argb8888, rgb888, "
                     "rgb565, argb1555, argb4444",
                     context, name);
}

static nmo_status_t manifest_parse_material_textures(
    yyjson_val *material,
    const char *context,
    nmo_project_material_spec_t *out_spec,
    bool *out_used_singular_texture,
    size_t out_texture_indices[4])
{
    char field_buf[64];
    yyjson_val *texture = yyjson_obj_get(material, "texture");
    if (texture) {
        if (!yyjson_is_str(texture) || yyjson_get_str(texture)[0] == '\0') {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest %s.texture must be a non-empty string", context);
        }
        out_spec->has_texture = true;
        out_spec->texture_path = yyjson_get_str(texture);
        out_spec->has_texture_slots[0] = true;
        out_spec->texture_paths[0] = out_spec->texture_path;
        if (out_used_singular_texture) {
            *out_used_singular_texture = true;
        }
    }

    yyjson_val *texture_name = yyjson_obj_get(material, "texture_name");
    if (texture_name) {
        if (!yyjson_is_str(texture_name) || yyjson_get_str(texture_name)[0] == '\0') {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest %s.texture_name must be a non-empty string", context);
        }
        if (!texture) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest %s.texture_name requires %s.texture", context, context);
        }
        out_spec->texture_names[0] = yyjson_get_str(texture_name);
    }

    yyjson_val *textures = yyjson_obj_get(material, "textures");
    if (!textures) {
        return NMO_OK;
    }
    if (!yyjson_is_arr(textures)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest %s.textures must be an array", context);
    }

    snprintf(field_buf, sizeof(field_buf), "%s.textures[]", context);
    size_t idx = 0u;
    size_t max = 0u;
    yyjson_val *item = NULL;
    yyjson_arr_foreach(textures, idx, max, item) {
        static const char *const texture_allowed[] = {"slot", "path", "name", NULL};
        NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(item, field_buf, texture_allowed));
        yyjson_val *slot_value = yyjson_obj_get(item, "slot");
        yyjson_val *path_value = yyjson_obj_get(item, "path");
        yyjson_val *name_value = yyjson_obj_get(item, "name");
        if (!yyjson_is_uint(slot_value) || yyjson_get_uint(slot_value) >= 4u) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest %s.textures[].slot must be 0..3", context);
        }
        if (!yyjson_is_str(path_value) || yyjson_get_str(path_value)[0] == '\0') {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest %s.textures[].path must be a non-empty string",
                             context);
        }
        if (name_value && (!yyjson_is_str(name_value) || yyjson_get_str(name_value)[0] == '\0')) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest %s.textures[].name must be a non-empty string",
                             context);
        }
        uint32_t slot = (uint32_t)yyjson_get_uint(slot_value);
        if (out_spec->has_texture_slots[slot]) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest %s texture slot is duplicated",
                             strcmp(context, "material") == 0 ? "material" : "OBJ material");
        }
        out_spec->has_texture_slots[slot] = true;
        out_spec->texture_paths[slot] = yyjson_get_str(path_value);
        if (name_value) {
            out_spec->texture_names[slot] = yyjson_get_str(name_value);
        }
        if (out_texture_indices) {
            out_texture_indices[slot] = idx;
        }
    }
    if (out_spec->has_texture_slots[0]) {
        out_spec->has_texture = true;
        out_spec->texture_path = out_spec->texture_paths[0];
    }
    return NMO_OK;
}

nmo_status_t manifest_parse_material_spec(
    yyjson_val *material,
    const char *context,
    bool require_name,
    nmo_project_material_spec_t *out_spec,
    bool *out_used_singular_texture,
    size_t out_texture_indices[4])
{
    static const char *const obj_allowed[] = {
        "name",
        "color", "diffuse", "ambient", "specular", "emissive", "specular_power",
        "texture", "texture_name", "textures", "texture_save", "texture_format",
        "blend", "filter", "wrap", "alpha", "two_sided", "z_write", NULL};
    const char *const *allowed = require_name ? obj_allowed : (obj_allowed + 1);
    if (!out_spec) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "material output argument is required");
    }
    memset(out_spec, 0, sizeof(*out_spec));
    if (out_used_singular_texture) {
        *out_used_singular_texture = false;
    }
    if (out_texture_indices) {
        for (size_t slot = 0u; slot < 4u; ++slot) {
            out_texture_indices[slot] = (size_t)-1;
        }
    }

    NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(material, context, allowed));
    if (require_name) {
        NMO_RETURN_IF_ERROR(manifest_required_string(
            material, "name", &out_spec->obj_material_name));
    }

    char field_buf[64];
    yyjson_val *color = yyjson_obj_get(material, "color");
    yyjson_val *diffuse = yyjson_obj_get(material, "diffuse");
    if (color && diffuse) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest %s.color and %s.diffuse are aliases",
                         context, context);
    }
    if (color) {
        snprintf(field_buf, sizeof(field_buf), "%s.color", context);
        NMO_RETURN_IF_ERROR(manifest_parse_vec4(color, field_buf, out_spec->color));
        out_spec->has_color = true;
        out_spec->has_diffuse = true;
        memcpy(out_spec->diffuse, out_spec->color, sizeof(out_spec->diffuse));
    }
    if (diffuse) {
        snprintf(field_buf, sizeof(field_buf), "%s.diffuse", context);
        NMO_RETURN_IF_ERROR(manifest_parse_vec4(diffuse, field_buf, out_spec->diffuse));
        out_spec->has_diffuse = true;
    }

    const struct {
        const char *key;
        bool *has_flag;
        float *dst;
    } color_channels[] = {
        {"ambient", &out_spec->has_ambient, out_spec->ambient},
        {"specular", &out_spec->has_specular, out_spec->specular},
        {"emissive", &out_spec->has_emissive, out_spec->emissive},
    };
    for (size_t i = 0u; i < sizeof(color_channels) / sizeof(color_channels[0]); ++i) {
        yyjson_val *val = yyjson_obj_get(material, color_channels[i].key);
        if (val) {
            snprintf(field_buf, sizeof(field_buf), "%s.%s", context, color_channels[i].key);
            NMO_RETURN_IF_ERROR(manifest_parse_vec4(val, field_buf, color_channels[i].dst));
            *color_channels[i].has_flag = true;
        }
    }

    yyjson_val *specular_power = yyjson_obj_get(material, "specular_power");
    if (specular_power) {
        if (!yyjson_is_num(specular_power)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest %s.specular_power must be a number", context);
        }
        out_spec->has_specular_power = true;
        out_spec->specular_power = (float)manifest_get_number(specular_power);
    }

    NMO_RETURN_IF_ERROR(manifest_parse_material_textures(
        material, context, out_spec, out_used_singular_texture, out_texture_indices));
    NMO_RETURN_IF_ERROR(manifest_parse_material_render_flags(
        material, context, &out_spec->render_flags, &out_spec->has_render_flags));

    bool has_any_texture = out_spec->has_texture;
    for (size_t slot = 0u; slot < 4u; ++slot) {
        has_any_texture = has_any_texture || out_spec->has_texture_slots[slot];
    }
    if (!out_spec->has_color && !out_spec->has_diffuse &&
        !out_spec->has_ambient && !out_spec->has_specular &&
        !out_spec->has_emissive && !out_spec->has_specular_power &&
        !has_any_texture && !out_spec->has_render_flags) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest %s requires color channel or texture", context);
    }

    NMO_RETURN_IF_ERROR(manifest_parse_texture_save(
        material, context, &out_spec->texture_external));
    NMO_RETURN_IF_ERROR(manifest_parse_texture_format(
        material, context, &out_spec->has_texture_format,
        &out_spec->texture_format));
    NMO_RETURN_OK();
}

nmo_status_t manifest_parse_mesh(
    yyjson_val *mesh,
    bool *out_has_primitive,
    nmo_primitive_mesh_t *out_primitive,
    const char **out_obj_path)
{
    static const char *const allowed[] = {"primitive", "obj", "of", NULL};
    NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(mesh, "mesh", allowed));
    if (!out_has_primitive || !out_primitive || !out_obj_path) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "mesh output arguments are required");
    }
    *out_has_primitive = false;
    *out_obj_path = NULL;

    yyjson_val *primitive_value = yyjson_obj_get(mesh, "primitive");
    yyjson_val *obj_value = yyjson_obj_get(mesh, "obj");
    yyjson_val *of_value = yyjson_obj_get(mesh, "of");
    if ((primitive_value != NULL) + (obj_value != NULL) + (of_value != NULL) != 1) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest mesh requires exactly one of primitive, obj, or of "
                         "(the object whose mesh it uses)");
    }
    if (of_value != NULL) {
        NMO_RETURN_OK();
    }

    if (primitive_value) {
        if (!yyjson_is_str(primitive_value) ||
            yyjson_get_str(primitive_value)[0] == '\0') {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest mesh.primitive must be a non-empty string");
        }
        const char *primitive = yyjson_get_str(primitive_value);
        if (strcmp(primitive, "cube") != 0) {
            NMO_RETURN_ERROR(NMO_ERR_NOT_SUPPORTED, NMO_SEVERITY_ERROR,
                             "unsupported manifest mesh primitive '%s'", primitive);
        }
        *out_primitive = NMO_PRIMITIVE_CUBE;
        *out_has_primitive = true;
    } else {
        if (!yyjson_is_str(obj_value) || yyjson_get_str(obj_value)[0] == '\0') {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest mesh.obj must be a non-empty string");
        }
        *out_obj_path = yyjson_get_str(obj_value);
    }

    NMO_RETURN_OK();
}

/* Root materials: shared, one CKMaterial each, in the manifest's order. */
nmo_status_t manifest_parse_shared_materials(
    manifest_parse_ctx_t *ctx,
    yyjson_val *materials)
{
    if (!materials) {
        NMO_RETURN_OK();
    }
    if (!yyjson_is_arr(materials)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest materials must be an array");
    }
    size_t idx = 0u;
    size_t max = 0u;
    yyjson_val *item = NULL;
    yyjson_arr_foreach(materials, idx, max, item) {
        nmo_project_material_spec_t spec = {0};
        size_t texture_indices[4] = {0};
        bool has_texture_shorthand = false;
        NMO_RETURN_IF_ERROR(manifest_parse_material_spec(
            item, "materials[]", true, &spec,
            &has_texture_shorthand, texture_indices));
        char source_path[48];
        char texture_source_paths[4][80];
        snprintf(source_path, sizeof(source_path), "materials[%zu]", idx);
        spec.source_path = source_path;
        for (size_t slot = 0u; slot < 4u; ++slot) {
            if (!spec.has_texture_slots[slot]) {
                continue;
            }
            if (slot == 0u && has_texture_shorthand) {
                snprintf(texture_source_paths[slot], sizeof(texture_source_paths[slot]),
                         "materials[%zu].texture", idx);
                spec.texture_source_path = texture_source_paths[slot];
            } else {
                snprintf(texture_source_paths[slot], sizeof(texture_source_paths[slot]),
                         "materials[%zu].textures[%zu].path", idx, texture_indices[slot]);
            }
            spec.texture_source_paths[slot] = texture_source_paths[slot];
        }
        NMO_RETURN_IF_ERROR(nmo_project_plan_add_shared_material(ctx->plan, &spec));
    }
    NMO_RETURN_OK();
}

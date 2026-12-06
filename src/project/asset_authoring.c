#include "project_internal.h"

#include "core/nmo_utils.h"
#include "object/nmo_asset_edit.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_edit.h"
#include "project/nmo_asset_plan.h"
#include "project/nmo_project_plan.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* An object's OBJ mesh failed to import: the error names the object and the
   file, keeping the import's own message (or the status) as the cause. */
static nmo_status_t asset_authoring_mesh_error(nmo_status_t status,
                                               const char *object_name,
                                               const char *path)
{
    const char *message = nmo_last_error_message();
    char *cause = nmo_text_strdup_or_empty(message != NULL && message[0] != '\0'
                                               ? message
                                               : nmo_error_string(status));
    nmo_last_error_setf((nmo_error_code_t)status, NMO_SEVERITY_ERROR, __FILE__, __LINE__,
                        "object '%s': mesh %s: %s", object_name != NULL ? object_name : "?",
                        path != NULL ? path : "?", cause != NULL ? cause : "");
    free(cause);
    return status;
}

typedef struct project_material_authoring_desc {
    bool has_diffuse;
    float diffuse[4];
    bool has_ambient;
    float ambient[4];
    bool has_specular;
    float specular[4];
    bool has_emissive;
    float emissive[4];
    bool has_specular_power;
    float specular_power;
    bool has_render_flags;
    nmo_project_material_render_flags_t render_flags;
} project_material_authoring_desc_t;

static nmo_object_id_t project_authoring_find_object_id(
    const nmo_project_runtime_object_t *objects,
    size_t object_count,
    uint32_t plan_handle)
{
    for (size_t i = 0; i < object_count; ++i) {
        if (objects[i].plan_handle == plan_handle) {
            return objects[i].object_id;
        }
    }
    return 0;
}

static nmo_status_t project_authoring_get_object_desc(
    const nmo_project_plan_t *plan,
    uint32_t object_handle,
    nmo_project_object_desc_t *out_object)
{
    for (size_t i = 0; i < nmo_project_plan_object_count(plan); ++i) {
        NMO_RETURN_IF_ERROR(nmo_project_plan_get_object(plan, i, out_object));
        if (out_object->handle == object_handle) {
            NMO_RETURN_OK();
        }
    }
    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "asset target object handle not found");
}

static nmo_status_t project_authoring_create_material(
    nmo_document_edit_t *edit,
    const char *material_name,
    const project_material_authoring_desc_t *material,
    nmo_object_id_t *out_material_id)
{
    if (!edit || !material_name || !material || !out_material_id) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "material authoring arguments are required");
    }

    nmo_object_id_t material_id = 0;
    NMO_RETURN_IF_ERROR(nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){
            .class_id = NMO_CID_MATERIAL,
            .name = material_name,
            .type_guid = NMO_GUID_NULL,
        },
        &material_id));
    NMO_RETURN_IF_ERROR(nmo_asset_edit_set_material_color(
        edit,
        material_id,
        material->has_diffuse ? material->diffuse[0] : 1.0f,
        material->has_diffuse ? material->diffuse[1] : 1.0f,
        material->has_diffuse ? material->diffuse[2] : 1.0f,
        material->has_diffuse ? material->diffuse[3] : 1.0f));

    NMO_RETURN_IF_ERROR(nmo_asset_edit_set_material_channels(
        edit,
        material_id,
        &(nmo_asset_material_channels_t){
            .has_diffuse = material->has_diffuse,
            .diffuse = {
                material->diffuse[0],
                material->diffuse[1],
                material->diffuse[2],
                material->diffuse[3],
            },
            .has_ambient = material->has_ambient,
            .ambient = {
                material->ambient[0],
                material->ambient[1],
                material->ambient[2],
                material->ambient[3],
            },
            .has_specular = material->has_specular,
            .specular = {
                material->specular[0],
                material->specular[1],
                material->specular[2],
                material->specular[3],
            },
            .has_emissive = material->has_emissive,
            .emissive = {
                material->emissive[0],
                material->emissive[1],
                material->emissive[2],
                material->emissive[3],
            },
            .has_specular_power = material->has_specular_power,
            .specular_power = material->specular_power,
        }));
    if (material->has_render_flags) {
        const nmo_project_material_render_flags_t *flags =
            &material->render_flags;
        NMO_RETURN_IF_ERROR(nmo_asset_edit_set_material_render_flags(
            edit,
            material_id,
            &(nmo_asset_material_render_flags_t){
                .has_texture_blend = flags->has_texture_blend,
                .texture_blend = flags->texture_blend,
                .has_source_blend = flags->has_source_blend,
                .source_blend = flags->source_blend,
                .has_destination_blend = flags->has_destination_blend,
                .destination_blend = flags->destination_blend,
                .has_min_filter = flags->has_min_filter,
                .min_filter = flags->min_filter,
                .has_mag_filter = flags->has_mag_filter,
                .mag_filter = flags->mag_filter,
                .has_wrap = flags->has_wrap,
                .wrap = flags->wrap,
                .has_alpha_func = flags->has_alpha_func,
                .alpha_func = flags->alpha_func,
                .has_alpha_ref = flags->has_alpha_ref,
                .alpha_ref = flags->alpha_ref,
                .has_two_sided = flags->has_two_sided,
                .two_sided = flags->two_sided,
                .has_z_write = flags->has_z_write,
                .z_write = flags->z_write,
            }));
    }
    *out_material_id = material_id;
    NMO_RETURN_OK();
}

static bool project_authoring_asset_has_material(
    const nmo_project_asset_desc_t *asset)
{
    return asset->has_material_color ||
           asset->has_material_diffuse ||
           asset->has_material_ambient ||
           asset->has_material_specular ||
           asset->has_material_emissive ||
           asset->has_material_specular_power ||
           asset->has_material_render_flags ||
           asset->has_material_texture;
}

static project_material_authoring_desc_t project_authoring_material_from_asset(
    const nmo_project_asset_desc_t *asset)
{
    project_material_authoring_desc_t material = {0};
    if (asset->has_material_diffuse) {
        material.has_diffuse = true;
        memcpy(material.diffuse, asset->material_diffuse, sizeof(material.diffuse));
    } else if (asset->has_material_color) {
        material.has_diffuse = true;
        memcpy(material.diffuse, asset->material_color, sizeof(material.diffuse));
    }
    material.has_ambient = asset->has_material_ambient;
    memcpy(material.ambient, asset->material_ambient, sizeof(material.ambient));
    material.has_specular = asset->has_material_specular;
    memcpy(material.specular, asset->material_specular, sizeof(material.specular));
    material.has_emissive = asset->has_material_emissive;
    memcpy(material.emissive, asset->material_emissive, sizeof(material.emissive));
    material.has_specular_power = asset->has_material_specular_power;
    material.specular_power = asset->material_specular_power;
    material.has_render_flags = asset->has_material_render_flags;
    material.render_flags = asset->material_render_flags;
    return material;
}

static project_material_authoring_desc_t project_authoring_material_from_obj(
    const nmo_project_material_spec_t *spec)
{
    project_material_authoring_desc_t material = {0};
    if (spec->has_diffuse) {
        material.has_diffuse = true;
        memcpy(material.diffuse, spec->diffuse, sizeof(material.diffuse));
    } else if (spec->has_color) {
        material.has_diffuse = true;
        memcpy(material.diffuse, spec->color, sizeof(material.diffuse));
    }
    material.has_ambient = spec->has_ambient;
    memcpy(material.ambient, spec->ambient, sizeof(material.ambient));
    material.has_specular = spec->has_specular;
    memcpy(material.specular, spec->specular, sizeof(material.specular));
    material.has_emissive = spec->has_emissive;
    memcpy(material.emissive, spec->emissive, sizeof(material.emissive));
    material.has_specular_power = spec->has_specular_power;
    material.specular_power = spec->specular_power;
    material.has_render_flags = spec->has_render_flags;
    material.render_flags = spec->render_flags;
    return material;
}

static nmo_status_t project_authoring_texture_name(
    const char *base_name,
    uint32_t slot,
    char *out_name,
    size_t out_size)
{
    int len = slot == 0u
        ? snprintf(out_name, out_size, "%s_Texture", base_name)
        : snprintf(out_name, out_size, "%s_Texture%u", base_name, slot);
    if (len < 0 || (size_t)len >= out_size) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "generated texture asset name is too long");
    }
    NMO_RETURN_OK();
}

void nmo_project_texture_file_stem(
    const char *path,
    const char **out_start,
    size_t *out_length)
{
    const char *start = path;
    for (const char *p = path; *p != '\0'; ++p) {
        if (*p == '/' || *p == '\\') {
            start = p + 1;
        }
    }
    const char *dot = strrchr(start, '.');
    size_t length = dot != NULL && dot != start ? (size_t)(dot - start) : strlen(start);
    if (length == 0u) {
        start = path;
        length = strlen(path);
    }
    *out_start = start;
    *out_length = length;
}

/* Textures authored so far (deduplicated within external or embedded pool). */
typedef struct project_authored_textures {
    const char **paths;
    char **names;
    bool *has_explicit_name;
    nmo_object_id_t *ids;
    VX_PIXELFORMAT *formats;
    size_t count;
    size_t capacity;
} project_authored_textures_t;

static void project_authored_textures_dispose(project_authored_textures_t *textures)
{
    if (!textures) {
        return;
    }
    for (size_t i = 0u; i < textures->count; ++i) {
        free(textures->names[i]);
    }
    free(textures->paths);
    free(textures->names);
    free(textures->has_explicit_name);
    free(textures->ids);
    free(textures->formats);
}

static nmo_status_t project_authored_textures_reserve(
    project_authored_textures_t *textures)
{
    if (textures->count < textures->capacity) {
        NMO_RETURN_OK();
    }
    size_t capacity = textures->capacity ? textures->capacity * 2u : 8u;
    const char **paths =
        (const char **)realloc((void *)textures->paths, capacity * sizeof(*paths));
    if (!paths) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate texture cache");
    }
    textures->paths = paths;
    char **names =
        (char **)realloc(textures->names, capacity * sizeof(*names));
    if (!names) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate texture cache");
    }
    textures->names = names;
    bool *has_explicit =
        (bool *)realloc(textures->has_explicit_name, capacity * sizeof(*has_explicit));
    if (!has_explicit) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate texture cache");
    }
    textures->has_explicit_name = has_explicit;
    nmo_object_id_t *ids =
        (nmo_object_id_t *)realloc(textures->ids, capacity * sizeof(*ids));
    if (!ids) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate texture cache");
    }
    textures->ids = ids;
    VX_PIXELFORMAT *formats =
        (VX_PIXELFORMAT *)realloc(textures->formats, capacity * sizeof(*formats));
    if (!formats) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate texture cache");
    }
    textures->formats = formats;
    textures->capacity = capacity;
    NMO_RETURN_OK();
}

static nmo_status_t project_authoring_cached_texture(
    nmo_document_edit_t *edit,
    project_authored_textures_t *textures,
    bool is_external,
    const char *texture_path,
    const char *explicit_name,
    const char *default_name,
    VX_PIXELFORMAT format,
    nmo_object_id_t *out_texture_id)
{
    char *target_name = NULL;
    if (explicit_name && explicit_name[0] != '\0') {
        size_t len = strlen(explicit_name);
        target_name = (char *)malloc(len + 1u);
        if (!target_name) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate texture name");
        }
        memcpy(target_name, explicit_name, len + 1u);
    } else if (is_external) {
        const char *stem = NULL;
        size_t stem_length = 0u;
        nmo_project_texture_file_stem(texture_path, &stem, &stem_length);
        target_name = (char *)malloc(stem_length + 1u);
        if (!target_name) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate external texture name");
        }
        memcpy(target_name, stem, stem_length);
        target_name[stem_length] = '\0';
    } else {
        size_t len = strlen(default_name);
        target_name = (char *)malloc(len + 1u);
        if (!target_name) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate texture name");
        }
        memcpy(target_name, default_name, len + 1u);
    }

    const bool has_explicit = explicit_name && explicit_name[0] != '\0';
    for (size_t i = 0u; i < textures->count; ++i) {
        if (strcmp(textures->paths[i], texture_path) != 0) {
            continue;
        }
        bool name_matches = is_external || has_explicit
            ? (strcmp(textures->names[i], target_name) == 0)
            : !textures->has_explicit_name[i];
        if (!name_matches) {
            continue;
        }
        /* One texture per shared entry, so its materials have to agree on a format. */
        if (format != UNKNOWN_PF && textures->formats[i] != format) {
            if (textures->formats[i] != UNKNOWN_PF) {
                free(target_name);
                NMO_RETURN_ERROR(
                    NMO_ERR_INVALID_ARGUMENT,
                    NMO_SEVERITY_ERROR,
                    "%s texture '%s' is given two texture formats",
                    is_external ? "external" : "embedded",
                    texture_path);
            }
            nmo_status_t fmt_status = nmo_asset_edit_set_texture_video_format(
                edit,
                textures->ids[i],
                format);
            if (fmt_status != NMO_OK) {
                free(target_name);
                return fmt_status;
            }
            textures->formats[i] = format;
        }
        free(target_name);
        *out_texture_id = textures->ids[i];
        NMO_RETURN_OK();
    }

    nmo_status_t status = project_authored_textures_reserve(textures);
    if (status != NMO_OK) {
        free(target_name);
        return status;
    }

    nmo_object_id_t texture_id = 0;
    status = nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){
            .class_id = NMO_CID_TEXTURE,
            .name = target_name,
            .type_guid = NMO_GUID_NULL,
        },
        &texture_id);
    if (status != NMO_OK) {
        free(target_name);
        return status;
    }
    status = is_external
        ? nmo_asset_edit_set_texture_external(edit, texture_id, texture_path)
        : nmo_asset_edit_set_texture_from_file(edit, texture_id, texture_path);
    if (status == NMO_OK && format != UNKNOWN_PF) {
        status = nmo_asset_edit_set_texture_video_format(edit, texture_id, format);
    }
    if (status != NMO_OK) {
        free(target_name);
        return status;
    }
    textures->paths[textures->count] = texture_path;
    textures->names[textures->count] = target_name;
    textures->has_explicit_name[textures->count] = has_explicit;
    textures->ids[textures->count] = texture_id;
    textures->formats[textures->count] = format;
    textures->count++;
    *out_texture_id = texture_id;
    NMO_RETURN_OK();
}

static nmo_status_t project_authoring_bind_texture_slot(
    nmo_document_edit_t *edit,
    nmo_object_id_t material_id,
    const char *default_texture_name,
    const char *explicit_texture_name,
    const char *texture_path,
    bool is_external,
    project_authored_textures_t *external_textures,
    project_authored_textures_t *embedded_textures,
    VX_PIXELFORMAT format,
    uint32_t slot)
{
    if (!edit || material_id == 0u || !default_texture_name || !texture_path) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "texture slot authoring arguments are required");
    }

    nmo_object_id_t texture_id = 0;
    NMO_RETURN_IF_ERROR(project_authoring_cached_texture(
        edit,
        is_external ? external_textures : embedded_textures,
        is_external,
        texture_path,
        explicit_texture_name,
        default_texture_name,
        format,
        &texture_id));
    NMO_RETURN_IF_ERROR(nmo_asset_edit_bind_material_texture(
        edit,
        material_id,
        texture_id,
        slot));
    NMO_RETURN_OK();
}

/* Shared materials are named after their spec and their embedded textures
   after the material; OBJ meshes find them by their material group names. */
static nmo_status_t project_authoring_shared_materials(
    nmo_document_edit_t *edit,
    const nmo_project_plan_t *plan,
    project_authored_textures_t *external_textures,
    project_authored_textures_t *embedded_textures,
    nmo_asset_mesh_material_binding_t *out_materials)
{
    size_t count = nmo_project_plan_shared_material_count(plan);
    for (size_t i = 0u; i < count; ++i) {
        nmo_project_material_spec_t spec = {0};
        NMO_RETURN_IF_ERROR(nmo_project_plan_get_shared_material(plan, i, &spec));
        project_material_authoring_desc_t desc = project_authoring_material_from_obj(&spec);
        nmo_object_id_t material_id = 0;
        NMO_RETURN_IF_ERROR(project_authoring_create_material(
            edit,
            spec.obj_material_name,
            &desc,
            &material_id));
        for (uint32_t slot = 0u; slot < 4u; ++slot) {
            const char *texture_path = spec.has_texture_slots[slot]
                ? spec.texture_paths[slot]
                : NULL;
            if (!texture_path && slot == 0u && spec.texture_path) {
                texture_path = spec.texture_path;
            }
            if (!texture_path) {
                continue;
            }
            char texture_name[256];
            NMO_RETURN_IF_ERROR(project_authoring_texture_name(
                spec.obj_material_name,
                slot,
                texture_name,
                sizeof(texture_name)));
            NMO_RETURN_IF_ERROR(project_authoring_bind_texture_slot(
                edit,
                material_id,
                texture_name,
                spec.texture_names[slot],
                texture_path,
                spec.texture_external,
                external_textures,
                embedded_textures,
                spec.has_texture_format ? spec.texture_format : UNKNOWN_PF,
                slot));
        }
        out_materials[i].name = spec.obj_material_name;
        out_materials[i].material_id = material_id;
    }
    NMO_RETURN_OK();
}

static nmo_object_id_t project_authoring_find_shared_material(
    const nmo_asset_mesh_material_binding_t *materials,
    size_t count,
    const char *name)
{
    for (size_t i = 0u; i < count; ++i) {
        if (strcmp(materials[i].name, name) == 0) {
            return materials[i].material_id;
        }
    }
    return 0;
}

static nmo_status_t project_authoring_asset(
    nmo_document_edit_t *edit,
    const nmo_project_plan_t *plan,
    const nmo_project_runtime_object_t *objects,
    size_t object_count,
    project_authored_textures_t *external_textures,
    project_authored_textures_t *embedded_textures,
    const nmo_asset_mesh_material_binding_t *shared_materials,
    size_t shared_material_count,
    size_t i,
    nmo_object_id_t *out_mesh_id);

/* An object that uses the mesh of another (`asset->mesh_of_handle`): the mesh
 * that object's asset made, materials and all, since a mesh's materials are
 * its own in CK. The object has no material of its own to put on it. */
static nmo_status_t project_authoring_shared_mesh(
    nmo_document_edit_t *edit,
    const nmo_project_plan_t *plan,
    const nmo_project_runtime_object_t *objects,
    size_t object_count,
    const nmo_project_asset_desc_t *asset,
    const nmo_object_id_t *mesh_ids,
    size_t asset_count)
{
    nmo_project_object_desc_t object = {0};
    nmo_project_object_desc_t owner = {0};
    NMO_RETURN_IF_ERROR(project_authoring_get_object_desc(plan, asset->object_handle, &object));
    NMO_RETURN_IF_ERROR(project_authoring_get_object_desc(plan, asset->mesh_of_handle, &owner));
    if (project_authoring_asset_has_material(asset) || asset->shared_material_name != NULL ||
        asset->has_material_texture ||
        nmo_project_plan_obj_material_count(plan, asset->object_handle) > 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "object '%s' uses the mesh of '%s', whose materials it takes: "
                         "give the material to '%s'", object.name, owner.name, owner.name);
    }
    nmo_object_id_t mesh_id = 0u;
    for (size_t k = 0; k < asset_count && mesh_id == 0u; ++k) {
        nmo_project_asset_desc_t other = {0};
        NMO_RETURN_IF_ERROR(nmo_project_plan_get_asset(plan, k, &other));
        if (other.object_handle == asset->mesh_of_handle && other.mesh_of_handle == 0u) {
            mesh_id = mesh_ids[k];
        }
    }
    if (mesh_id == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "object '%s' uses the mesh of '%s', which has no mesh of its own",
                         object.name, owner.name);
    }
    nmo_object_id_t object_id =
        project_authoring_find_object_id(objects, object_count, asset->object_handle);
    if (object_id == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "asset target object was not generated");
    }
    return nmo_asset_edit_bind_entity_mesh(edit, object_id, mesh_id);
}

static nmo_status_t project_authoring_assets(
    nmo_document_edit_t *edit,
    const nmo_project_plan_t *plan,
    const nmo_project_runtime_object_t *objects,
    size_t object_count,
    project_authored_textures_t *external_textures,
    project_authored_textures_t *embedded_textures,
    const nmo_asset_mesh_material_binding_t *shared_materials,
    size_t shared_material_count)
{
    if (!edit || !plan || (object_count > 0u && !objects)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "document edit, plan, and object map are required");
    }

    size_t asset_count = nmo_project_plan_asset_count(plan);
    nmo_object_id_t *mesh_ids = asset_count > 0u
        ? (nmo_object_id_t *)calloc(asset_count, sizeof(*mesh_ids))
        : NULL;
    if (asset_count > 0u && mesh_ids == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate the asset mesh list");
    }
    /* the objects' own meshes, then the objects that use another's */
    nmo_status_t status = NMO_OK;
    for (size_t i = 0; i < asset_count && status == NMO_OK; ++i) {
        nmo_project_asset_desc_t asset = {0};
        status = nmo_project_plan_get_asset(plan, i, &asset);
        if (status == NMO_OK && asset.mesh_of_handle == 0u) {
            status = project_authoring_asset(
                edit, plan, objects, object_count, external_textures,
                embedded_textures, shared_materials,
                shared_material_count, i, &mesh_ids[i]);
        }
    }
    for (size_t i = 0; i < asset_count && status == NMO_OK; ++i) {
        nmo_project_asset_desc_t asset = {0};
        status = nmo_project_plan_get_asset(plan, i, &asset);
        if (status != NMO_OK || asset.mesh_of_handle == 0u) {
            continue;
        }
        status = project_authoring_shared_mesh(
            edit, plan, objects, object_count, &asset, mesh_ids, asset_count);
    }
    free(mesh_ids);
    return status;
}

/* Asset `i` of the plan: its material, textures and mesh, a mesh of an earlier
 * asset when they can share one */
static nmo_status_t project_authoring_asset(
    nmo_document_edit_t *edit,
    const nmo_project_plan_t *plan,
    const nmo_project_runtime_object_t *objects,
    size_t object_count,
    project_authored_textures_t *external_textures,
    project_authored_textures_t *embedded_textures,
    const nmo_asset_mesh_material_binding_t *shared_materials,
    size_t shared_material_count,
    size_t i,
    nmo_object_id_t *out_mesh_id)
{
    nmo_project_asset_desc_t asset = {0};
    NMO_RETURN_IF_ERROR(nmo_project_plan_get_asset(plan, i, &asset));

    nmo_object_id_t object_id =
        project_authoring_find_object_id(objects, object_count, asset.object_handle);
    if (object_id == 0) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "asset target object was not generated");
    }

    nmo_project_object_desc_t object = {0};
    NMO_RETURN_IF_ERROR(project_authoring_get_object_desc(
        plan, asset.object_handle, &object));

    char material_name[256];
    char mesh_name[256];
    int material_len = snprintf(material_name, sizeof(material_name), "%s_Material", object.name);
    int mesh_len = snprintf(mesh_name, sizeof(mesh_name), "%s_Mesh", object.name);
    if (material_len < 0 || mesh_len < 0 ||
        (size_t)material_len >= sizeof(material_name) ||
        (size_t)mesh_len >= sizeof(mesh_name)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "generated asset name is too long");
    }

    nmo_object_id_t material_id = 0;
    if (asset.shared_material_name) {
        material_id = project_authoring_find_shared_material(
            shared_materials,
            shared_material_count,
            asset.shared_material_name);
        if (material_id == 0) {
            NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                             "shared material '%s' is not defined",
                             asset.shared_material_name);
        }
    } else if (project_authoring_asset_has_material(&asset)) {
        project_material_authoring_desc_t material =
            project_authoring_material_from_asset(&asset);
        NMO_RETURN_IF_ERROR(project_authoring_create_material(
            edit,
            material_name,
            &material,
            &material_id));
    }

    if (asset.has_material_texture) {
        for (uint32_t slot = 0u; slot < 4u; ++slot) {
            const char *texture_path = asset.has_material_texture_slots[slot]
                ? asset.material_texture_paths[slot]
                : NULL;
            if (!texture_path && slot == 0u && asset.material_texture_path) {
                texture_path = asset.material_texture_path;
            }
            if (!texture_path) {
                continue;
            }
            char texture_name[256];
            NMO_RETURN_IF_ERROR(project_authoring_texture_name(
                object.name,
                slot,
                texture_name,
                sizeof(texture_name)));
            NMO_RETURN_IF_ERROR(project_authoring_bind_texture_slot(
                edit,
                material_id,
                texture_name,
                asset.material_texture_names[slot],
                texture_path,
                asset.material_texture_external,
                external_textures,
                embedded_textures,
                asset.has_material_texture_format
                    ? asset.material_texture_format
                    : UNKNOWN_PF,
                slot));
        }
    }

    size_t obj_material_count =
        nmo_project_plan_obj_material_count(plan, asset.object_handle);
    /* The object's own OBJ materials first: the import takes the first
       binding of a name, so they win over shared ones of the same name. */
    size_t binding_count = asset.has_external_mesh
        ? obj_material_count + shared_material_count
        : obj_material_count;
    nmo_asset_mesh_material_binding_t *obj_material_bindings = NULL;
    if (binding_count > 0u) {
        obj_material_bindings =
            (nmo_asset_mesh_material_binding_t *)calloc(
                binding_count,
                sizeof(*obj_material_bindings));
        if (!obj_material_bindings) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate OBJ material bindings");
        }
    }
    for (size_t material_index = 0u;
         material_index < obj_material_count;
         ++material_index) {
        nmo_project_material_spec_t obj_material = {0};
        nmo_status_t status = nmo_project_plan_get_obj_material(
            plan,
            asset.object_handle,
            material_index,
            &obj_material);
        if (status != NMO_OK) {
            free(obj_material_bindings);
            return status;
        }

        char obj_material_name[256];
        int obj_material_len = snprintf(
            obj_material_name,
            sizeof(obj_material_name),
            "%s_%s_Material",
            object.name,
            obj_material.obj_material_name);
        if (obj_material_len < 0 ||
            (size_t)obj_material_len >= sizeof(obj_material_name)) {
            free(obj_material_bindings);
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "generated OBJ material asset name is too long");
        }

        nmo_object_id_t obj_material_id = 0;
        project_material_authoring_desc_t obj_material_desc =
            project_authoring_material_from_obj(&obj_material);
        status = project_authoring_create_material(
            edit,
            obj_material_name,
            &obj_material_desc,
            &obj_material_id);
        if (status != NMO_OK) {
            free(obj_material_bindings);
            return status;
        }

        bool obj_material_has_texture = obj_material.has_texture;
        for (uint32_t slot = 0u; slot < 4u; ++slot) {
            obj_material_has_texture =
                obj_material_has_texture || obj_material.has_texture_slots[slot];
        }
        if (obj_material_has_texture) {
            char obj_texture_base[256];
            int obj_texture_base_len = snprintf(
                obj_texture_base,
                sizeof(obj_texture_base),
                "%s_%s",
                object.name,
                obj_material.obj_material_name);
            if (obj_texture_base_len < 0 ||
                (size_t)obj_texture_base_len >= sizeof(obj_texture_base)) {
                free(obj_material_bindings);
                NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                 "generated OBJ material texture asset name is too long");
            }
            for (uint32_t slot = 0u; slot < 4u; ++slot) {
                const char *texture_path = obj_material.has_texture_slots[slot]
                    ? obj_material.texture_paths[slot]
                    : NULL;
                if (!texture_path && slot == 0u && obj_material.texture_path) {
                    texture_path = obj_material.texture_path;
                }
                if (!texture_path) {
                    continue;
                }
                char obj_texture_name[256];
                status = project_authoring_texture_name(
                    obj_texture_base,
                    slot,
                    obj_texture_name,
                    sizeof(obj_texture_name));
                if (status != NMO_OK) {
                    free(obj_material_bindings);
                    return status;
                }
                status = project_authoring_bind_texture_slot(
                    edit,
                    obj_material_id,
                    obj_texture_name,
                    obj_material.texture_names[slot],
                    texture_path,
                    obj_material.texture_external,
                    external_textures,
                    embedded_textures,
                    obj_material.has_texture_format
                        ? obj_material.texture_format
                        : UNKNOWN_PF,
                    slot);
                if (status != NMO_OK) {
                    free(obj_material_bindings);
                    return status;
                }
            }
        }

        obj_material_bindings[material_index].name =
            obj_material.obj_material_name;
        obj_material_bindings[material_index].material_id =
            obj_material_id;
    }
    for (size_t k = obj_material_count; k < binding_count; ++k) {
        obj_material_bindings[k] = shared_materials[k - obj_material_count];
    }

    if (asset.has_primitive_mesh) {
        nmo_object_id_t mesh_id = 0;
        nmo_status_t status = nmo_object_edit_create(
            edit,
            &(nmo_object_create_desc_t){
                .class_id = NMO_CID_MESH,
                .name = mesh_name,
                .type_guid = NMO_GUID_NULL,
            },
            &mesh_id);
        if (status != NMO_OK) {
            free(obj_material_bindings);
            return status;
        }
        status = nmo_asset_edit_set_primitive_mesh(
            edit,
            mesh_id,
            asset.primitive_mesh,
            material_id);
        if (status != NMO_OK) {
            free(obj_material_bindings);
            return status;
        }
        *out_mesh_id = mesh_id;
        status = nmo_asset_edit_bind_entity_mesh(edit, object_id, mesh_id);
        if (status != NMO_OK) {
            free(obj_material_bindings);
            return status;
        }
    }

    if (asset.has_external_mesh) {
        nmo_object_id_t mesh_id = 0;
        nmo_status_t status = nmo_object_edit_create(
            edit,
            &(nmo_object_create_desc_t){
                .class_id = NMO_CID_MESH,
                .name = mesh_name,
                .type_guid = NMO_GUID_NULL,
            },
            &mesh_id);
        if (status != NMO_OK) {
            free(obj_material_bindings);
            return status;
        }
        status = nmo_asset_edit_set_obj_mesh_from_file(
            edit,
            mesh_id,
            asset.external_mesh_path,
            &(nmo_asset_mesh_import_options_t){
                .default_material_id = material_id,
                .materials = obj_material_bindings,
                .material_count = binding_count,
            });
        if (status != NMO_OK) {
            free(obj_material_bindings);
            return asset_authoring_mesh_error(status, object.name, asset.external_mesh_path);
        }
        *out_mesh_id = mesh_id;
        status = nmo_asset_edit_bind_entity_mesh(edit, object_id, mesh_id);
        if (status != NMO_OK) {
            free(obj_material_bindings);
            return status;
        }
    }
    free(obj_material_bindings);

    NMO_RETURN_OK();
}

nmo_status_t nmo_project_author_assets(
    nmo_document_edit_t *edit,
    const nmo_project_plan_t *plan,
    const nmo_project_runtime_object_t *objects,
    size_t object_count)
{
    project_authored_textures_t external_textures = {0};
    project_authored_textures_t embedded_textures = {0};
    size_t shared_count = nmo_project_plan_shared_material_count(plan);
    nmo_asset_mesh_material_binding_t *shared_materials = NULL;
    if (shared_count > 0u) {
        shared_materials = (nmo_asset_mesh_material_binding_t *)calloc(
            shared_count,
            sizeof(*shared_materials));
        if (!shared_materials) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate shared materials");
        }
    }
    nmo_status_t status = project_authoring_shared_materials(
        edit,
        plan,
        &external_textures,
        &embedded_textures,
        shared_materials);
    if (status == NMO_OK) {
        status = project_authoring_assets(
            edit,
            plan,
            objects,
            object_count,
            &external_textures,
            &embedded_textures,
            shared_materials,
            shared_count);
    }
    free(shared_materials);
    project_authored_textures_dispose(&external_textures);
    project_authored_textures_dispose(&embedded_textures);
    return status;
}

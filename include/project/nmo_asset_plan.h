#ifndef NMO_ASSET_PLAN_H
#define NMO_ASSET_PLAN_H

#include "core/nmo_error.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_primitive_mesh.h"
#include "nmo_types.h"

#include <stdbool.h>
#include <stddef.h>

#define NMO_ASSET_PLAN_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ASSET_PLAN_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_project_plan nmo_project_plan_t;

typedef struct nmo_project_material_render_flags {
    bool has_texture_blend;
    VXTEXTURE_BLENDMODE texture_blend;
    bool has_source_blend;
    VXBLEND_MODE source_blend;
    bool has_destination_blend;
    VXBLEND_MODE destination_blend;
    bool has_min_filter;
    VXTEXTURE_FILTERMODE min_filter;
    bool has_mag_filter;
    VXTEXTURE_FILTERMODE mag_filter;
    bool has_wrap;
    VXTEXTURE_ADDRESSMODE wrap;
    bool has_alpha_func;
    VXCMPFUNC alpha_func;
    bool has_alpha_ref;
    uint8_t alpha_ref;
    bool has_two_sided;
    bool two_sided;
    bool has_z_write;
    bool z_write;
} nmo_project_material_render_flags_t;

typedef struct nmo_project_asset_desc {
    uint32_t object_handle;
    /* The object whose mesh this one uses (and so its materials), or 0 */
    uint32_t mesh_of_handle;
    bool has_primitive_mesh;
    nmo_primitive_mesh_t primitive_mesh;
    bool has_external_mesh;
    const char *external_mesh_path;
    const char *external_mesh_source_path;
    bool has_material_color;
    float material_color[4];
    bool has_material_diffuse;
    float material_diffuse[4];
    bool has_material_ambient;
    float material_ambient[4];
    bool has_material_specular;
    float material_specular[4];
    bool has_material_emissive;
    float material_emissive[4];
    bool has_material_specular_power;
    float material_specular_power;
    bool has_material_texture;
    const char *material_texture_path;
    const char *material_texture_source_path;
    bool has_material_texture_slots[4];
    const char *material_texture_paths[4];
    const char *material_texture_source_paths[4];
    const char *material_texture_names[4];
    /* The textures name their files instead of holding the images. */
    bool material_texture_external;
    bool has_material_texture_format;
    VX_PIXELFORMAT material_texture_format;
    /* A shared material the mesh uses instead of a material of its own. */
    const char *shared_material_name;
    bool has_material_render_flags;
    nmo_project_material_render_flags_t material_render_flags;
} nmo_project_asset_desc_t;

typedef struct nmo_project_material_spec {
    const char *obj_material_name;
    bool has_color;
    float color[4];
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
    bool has_texture;
    const char *texture_path;
    const char *source_path;
    const char *texture_source_path;
    bool has_texture_slots[4];
    const char *texture_paths[4];
    const char *texture_source_paths[4];
    const char *texture_names[4];
    bool texture_external;
    bool has_texture_format;
    VX_PIXELFORMAT texture_format;
    bool has_render_flags;
    nmo_project_material_render_flags_t render_flags;
} nmo_project_material_spec_t;

NMO_API nmo_status_t nmo_project_plan_set_primitive_mesh(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    nmo_primitive_mesh_t primitive);

/* The object uses the mesh of object `of_object_handle`, as Virtools objects
   share a mesh: one CKMesh, with its materials, for both. */
NMO_API nmo_status_t nmo_project_plan_set_object_mesh_of(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    uint32_t of_object_handle);

NMO_API nmo_status_t nmo_project_plan_set_material_color(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float r,
    float g,
    float b,
    float a);

NMO_API nmo_status_t nmo_project_plan_set_material_diffuse(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float r,
    float g,
    float b,
    float a);

NMO_API nmo_status_t nmo_project_plan_set_material_ambient(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float r,
    float g,
    float b,
    float a);

NMO_API nmo_status_t nmo_project_plan_set_material_specular(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float r,
    float g,
    float b,
    float a);

NMO_API nmo_status_t nmo_project_plan_set_material_emissive(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float r,
    float g,
    float b,
    float a);

NMO_API nmo_status_t nmo_project_plan_set_material_specular_power(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float power);

NMO_API nmo_status_t nmo_project_plan_set_material_render_flags(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const nmo_project_material_render_flags_t *flags);

NMO_API nmo_status_t nmo_project_plan_set_external_mesh(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const char *path);

NMO_API nmo_status_t nmo_project_plan_set_external_mesh_source_path(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const char *source_path);

NMO_API nmo_status_t nmo_project_plan_set_material_texture(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const char *path);

NMO_API nmo_status_t nmo_project_plan_set_material_texture_slot(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    uint32_t slot,
    const char *path);

NMO_API nmo_status_t nmo_project_plan_set_material_texture_slot_name(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    uint32_t slot,
    const char *name);

NMO_API nmo_status_t nmo_project_plan_set_material_texture_external(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    bool external);

NMO_API nmo_status_t nmo_project_plan_set_material_texture_format(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    VX_PIXELFORMAT format);

NMO_API nmo_status_t nmo_project_plan_set_material_texture_source_path(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const char *source_path);

NMO_API nmo_status_t nmo_project_plan_set_material_texture_slot_source_path(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    uint32_t slot,
    const char *source_path);

NMO_API nmo_status_t nmo_project_plan_add_obj_material(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const nmo_project_material_spec_t *spec);

NMO_API size_t nmo_project_plan_obj_material_count(
    const nmo_project_plan_t *plan,
    uint32_t object_handle);

NMO_API nmo_status_t nmo_project_plan_get_obj_material(
    const nmo_project_plan_t *plan,
    uint32_t object_handle,
    size_t index,
    nmo_project_material_spec_t *out_spec);

NMO_API nmo_status_t nmo_project_plan_set_obj_material_texture(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    size_t index,
    const char *path);

NMO_API nmo_status_t nmo_project_plan_set_obj_material_texture_slot(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    size_t index,
    uint32_t slot,
    const char *path);

NMO_API nmo_status_t nmo_project_plan_set_obj_material_source_paths(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    size_t index,
    const char *source_path,
    const char *texture_source_path);

/* Shared materials: one CKMaterial each, named spec->obj_material_name, that
   objects use by name (nmo_project_plan_set_object_shared_material) and that
   OBJ meshes use for the material groups of the same name. */
NMO_API nmo_status_t nmo_project_plan_add_shared_material(
    nmo_project_plan_t *plan,
    const nmo_project_material_spec_t *spec);

NMO_API size_t nmo_project_plan_shared_material_count(
    const nmo_project_plan_t *plan);

NMO_API nmo_status_t nmo_project_plan_get_shared_material(
    const nmo_project_plan_t *plan,
    size_t index,
    nmo_project_material_spec_t *out_spec);

NMO_API nmo_status_t nmo_project_plan_set_shared_material_texture(
    nmo_project_plan_t *plan,
    size_t index,
    const char *path);

NMO_API nmo_status_t nmo_project_plan_set_shared_material_texture_slot(
    nmo_project_plan_t *plan,
    size_t index,
    uint32_t slot,
    const char *path);

NMO_API nmo_status_t nmo_project_plan_set_object_shared_material(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const char *material_name);

NMO_API size_t nmo_project_plan_asset_count(
    const nmo_project_plan_t *plan);

NMO_API nmo_status_t nmo_project_plan_get_asset(
    const nmo_project_plan_t *plan,
    size_t index,
    nmo_project_asset_desc_t *out_asset);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ASSET_PLAN_H */

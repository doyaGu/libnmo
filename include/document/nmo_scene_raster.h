#ifndef NMO_SCENE_RASTER_H
#define NMO_SCENE_RASTER_H

#include "core/nmo_error.h"
#include "nmo_types.h"

#include <stddef.h>
#include <stdint.h>

#define NMO_SCENE_RASTER_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_SCENE_RASTER_API_TIER NMO_API_TIER_STABLE_CONSUMER

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Fast zero-dependency C17 software triangle rasterizer for orthographic and
 * perspective Z-buffered rendering of world-space triangle meshes.
 */

enum {
    NMO_RASTER_TRI_SMOOTH_NORMALS = 1u << 0,
    NMO_RASTER_TRI_SPECULAR       = 1u << 1,
    NMO_RASTER_TRI_HAS_TEXTURE    = 1u << 2
};

typedef struct nmo_raster_texture {
    const uint8_t *rgb; /**< Tightly packed width * height * 3 RGB bytes. */
    uint32_t width;
    uint32_t height;
} nmo_raster_texture_t;

typedef struct nmo_raster_ortho_camera {
    float rot[9];             /**< 3x3 row-major [right, up, -forward]. */
    float bounds[6];          /**< Optional world culling bounds (x0,x1,y0,y1,z0,z1); all-zero disables culling. */
    float left;               /**< Projected left coordinate. */
    float top;                /**< Projected top coordinate. */
    float scale;              /**< Pixels per world unit. */
    float light[3];           /**< Unit light direction. */
    float ambient;            /**< Diffuse ambient floor (<= 0 defaults to 0.55). */
    float diffuse;            /**< Diffuse Lambertian gain (<= 0 defaults to 0.45). */
    float specular_ambient;   /**< Specular-material ambient floor (<= 0 defaults to 0.45). */
    float specular_diffuse;   /**< Specular-material diffuse gain (<= 0 defaults to 0.55). */
    float specular_strength;  /**< Blinn-Phong highlight intensity (<= 0 defaults to 220.0). */
    float specular_power;     /**< Blinn-Phong shininess exponent (<= 0 defaults to 24.0). */
    uint8_t background[3];    /**< RGB background fill color. */
    uint8_t clear_buffers;    /**< Non-zero to clear out_rgb & depth before drawing. */
    uint32_t width;
    uint32_t height;
} nmo_raster_ortho_camera_t;

typedef struct nmo_raster_persp_camera {
    float eye[3];             /**< Camera eye position in world space. */
    float basis[9];           /**< 3x3 row-major [right, up, forward]. */
    float focal_scale;        /**< cos(fov/2) / sin(fov/2) horizontal focal scale. */
    float aspect;             /**< width / height aspect ratio. */
    float near_plane;         /**< Near clip plane distance (> 0). */
    float far_plane;          /**< Far clip plane distance (> near_plane). */
    float light[3];           /**< Unit light direction. */
    float ambient;            /**< Ambient floor (<= 0 defaults to 0.50). */
    float diffuse;            /**< Diffuse Lambertian gain (<= 0 defaults to 0.50). */
    uint8_t background[3];    /**< RGB background fill color. */
    uint8_t clear_buffers;    /**< Non-zero to clear out_rgb & inv_depth before drawing. */
    uint32_t width;
    uint32_t height;
} nmo_raster_persp_camera_t;

/**
 * @brief Rasterize triangles orthographically into an RGB framebuffer with Z-buffering.
 *
 * Supports flat Lambertian shading, interpolated vertex normals, Blinn-Phong
 * specular highlights, and tiled RGB texture sampling.
 *
 * @param triangles_xyz  `tri_count * 9` world-space vertex positions (v0, v1, v2).
 * @param normals_xyz    Optional `tri_count * 9` vertex normals (used when NMO_RASTER_TRI_SMOOTH_NORMALS is set).
 * @param uvs_uv         Optional `tri_count * 6` vertex UVs (used when NMO_RASTER_TRI_HAS_TEXTURE is set).
 * @param tri_rgb        `tri_count * 3` flat base RGB colors per triangle.
 * @param tri_flags      Optional `tri_count` bitmasks of NMO_RASTER_TRI_* flags.
 * @param tri_tex_ids    Optional `tri_count` texture indices into `textures` (-1 for untextured).
 * @param tri_count      Number of triangles.
 * @param textures       Optional array of `texture_count` textures.
 * @param texture_count  Number of textures in `textures`.
 * @param camera         Orthographic camera & output dimensions.
 * @param out_rgb        Caller-allocated `width * height * 3` RGB output buffer.
 * @param out_depth      Optional caller-allocated `width * height` Z buffer (allocated internally if NULL).
 */
NMO_API nmo_status_t nmo_scene_raster_ortho(
    const float *triangles_xyz,
    const float *normals_xyz,
    const float *uvs_uv,
    const uint8_t *tri_rgb,
    const uint8_t *tri_flags,
    const int32_t *tri_tex_ids,
    uint32_t tri_count,
    const nmo_raster_texture_t *textures,
    uint32_t texture_count,
    const nmo_raster_ortho_camera_t *camera,
    uint8_t *out_rgb,
    float *out_depth);

/**
 * @brief Rasterize triangles through a Virtools horizontal-FOV perspective camera.
 *
 * Clips triangles crossing `near_plane` and outputs `1/cz` depth in `out_inv_depth`
 * (when non-NULL) for depth-aware diagnostic overlays.
 */
NMO_API nmo_status_t nmo_scene_raster_perspective(
    const float *triangles_xyz,
    const uint8_t *tri_rgb,
    uint32_t tri_count,
    const nmo_raster_persp_camera_t *camera,
    uint8_t *out_rgb,
    float *out_inv_depth);

#ifdef __cplusplus
}
#endif

#endif /* NMO_SCENE_RASTER_H */

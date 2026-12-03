/**
 * @file scene_raster.c
 * @brief Fast zero-dependency C17 orthographic and perspective Z-buffered triangle rasterizer.
 */

#include "document/nmo_scene_raster.h"

#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>

static inline float minf32(float a, float b) {
    return a < b ? a : b;
}

static inline float maxf32(float a, float b) {
    return a > b ? a : b;
}

static inline uint8_t clamp_u8(float v) {
    if (v <= 0.0f) return 0u;
    if (v >= 255.0f) return 255u;
    return (uint8_t)v;
}

static inline float wrap_unit(float v) {
    float r = v - floorf(v);
    if (r < 0.0f) r += 1.0f;
    if (r >= 1.0f) r = 0.0f;
    return r;
}

static inline float pow24f(float x) {
    float x2 = x * x;
    float x4 = x2 * x2;
    float x8 = x4 * x4;
    return x8 * x8 * x8;
}

static inline float spec_powf(float x, float power) {
    if (power == 24.0f) {
        return pow24f(x);
    }
    return powf(x, power);
}

static inline void normalize3(float out[3], float x, float y, float z) {
    float len = sqrtf(x * x + y * y + z * z);
    if (len > 1e-9f) {
        float inv = 1.0f / len;
        out[0] = x * inv;
        out[1] = y * inv;
        out[2] = z * inv;
    } else {
        out[0] = 0.0f;
        out[1] = 1.0f;
        out[2] = 0.0f;
    }
}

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
    float *out_depth) {
    if (!camera || !out_rgb || camera->width == 0u || camera->height == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (tri_count > 0u && (!triangles_xyz || !tri_rgb)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if ((size_t)camera->width > SIZE_MAX / (size_t)camera->height) {
        return NMO_ERR_NOMEM;
    }

    const uint32_t w = camera->width;
    const uint32_t h = camera->height;
    const size_t pix_count = (size_t)w * (size_t)h;

    float *owned_depth = NULL;
    float *depth = out_depth;
    if (!depth) {
        owned_depth = (float *)malloc(pix_count * sizeof(float));
        if (!owned_depth) {
            return NMO_ERR_NOMEM;
        }
        depth = owned_depth;
    }

    if (camera->clear_buffers || owned_depth) {
        for (size_t i = 0; i < pix_count; ++i) {
            depth[i] = -FLT_MAX;
        }
    }
    if (camera->clear_buffers) {
        const uint8_t bg0 = camera->background[0];
        const uint8_t bg1 = camera->background[1];
        const uint8_t bg2 = camera->background[2];
        for (size_t i = 0; i < pix_count; ++i) {
            out_rgb[i * 3u + 0u] = bg0;
            out_rgb[i * 3u + 1u] = bg1;
            out_rgb[i * 3u + 2u] = bg2;
        }
    }

    const float *rot = camera->rot;
    const float bx0 = camera->bounds[0], bx1 = camera->bounds[1];
    const float by0 = camera->bounds[2], by1 = camera->bounds[3];
    const float bz0 = camera->bounds[4], bz1 = camera->bounds[5];
    const bool use_bounds = (bx0 < bx1) || (by0 < by1) || (bz0 < bz1);
    const float left = camera->left;
    const float top = camera->top;
    const float scale = camera->scale;
    const float lx = camera->light[0], ly = camera->light[1], lz = camera->light[2];
    const float ambient = camera->ambient > 0.0f ? camera->ambient : 0.55f;
    const float diffuse = camera->diffuse > 0.0f ? camera->diffuse : 0.45f;
    const float spec_ambient = camera->specular_ambient > 0.0f ? camera->specular_ambient : 0.45f;
    const float spec_diffuse = camera->specular_diffuse > 0.0f ? camera->specular_diffuse : 0.55f;
    const float spec_strength =
        camera->specular_strength > 0.0f ? camera->specular_strength : 220.0f;
    const float spec_power = camera->specular_power > 0.0f ? camera->specular_power : 24.0f;

    float half_vec[3];
    normalize3(half_vec, lx + rot[6], ly + rot[7], lz + rot[8]);

    for (uint32_t ti = 0; ti < tri_count; ++ti) {
        const float *p = &triangles_xyz[(size_t)ti * 9u];
        const float x0 = p[0], y0 = p[1], z0 = p[2];
        const float x1 = p[3], y1 = p[4], z1 = p[5];
        const float x2 = p[6], y2 = p[7], z2 = p[8];

        if (use_bounds &&
            (maxf32(x0, maxf32(x1, x2)) < bx0 || minf32(x0, minf32(x1, x2)) > bx1 ||
             maxf32(z0, maxf32(z1, z2)) < bz0 || minf32(z0, minf32(z1, z2)) > bz1 ||
             maxf32(y0, maxf32(y1, y2)) < by0 || minf32(y0, minf32(y1, y2)) > by1)) {
            continue;
        }

        /* Face normal */
        const float e1x = x1 - x0, e1y = y1 - y0, e1z = z1 - z0;
        const float e2x = x2 - x0, e2y = y2 - y0, e2z = z2 - z0;
        const float fnx = e1y * e2z - e1z * e2y;
        const float fny = e1z * e2x - e1x * e2z;
        const float fnz = e1x * e2y - e1y * e2x;
        const float flen = sqrtf(fnx * fnx + fny * fny + fnz * fnz);
        if (flen < 1e-9f) {
            continue;
        }
        const float inv_flen = 1.0f / flen;
        const float ux = fnx * inv_flen, uy = fny * inv_flen, uz = fnz * inv_flen;
        const float flat_shade = ambient + diffuse * fabsf(ux * lx + uy * ly + uz * lz);

        /* Project vertices: s = p @ rot.T */
        const float sx0 = ((x0 * rot[0] + y0 * rot[1] + z0 * rot[2]) - left) * scale;
        const float sy0 = (top - (x0 * rot[3] + y0 * rot[4] + z0 * rot[5])) * scale;
        const float sz0 = x0 * rot[6] + y0 * rot[7] + z0 * rot[8];

        const float sx1 = ((x1 * rot[0] + y1 * rot[1] + z1 * rot[2]) - left) * scale;
        const float sy1 = (top - (x1 * rot[3] + y1 * rot[4] + z1 * rot[5])) * scale;
        const float sz1 = x1 * rot[6] + y1 * rot[7] + z1 * rot[8];

        const float sx2 = ((x2 * rot[0] + y2 * rot[1] + z2 * rot[2]) - left) * scale;
        const float sy2 = (top - (x2 * rot[3] + y2 * rot[4] + z2 * rot[5])) * scale;
        const float sz2 = x2 * rot[6] + y2 * rot[7] + z2 * rot[8];

        int lo_x = (int)floorf(minf32(sx0, minf32(sx1, sx2)));
        int hi_x = (int)ceilf(maxf32(sx0, maxf32(sx1, sx2)));
        int lo_y = (int)floorf(minf32(sy0, minf32(sy1, sy2)));
        int hi_y = (int)ceilf(maxf32(sy0, maxf32(sy1, sy2)));
        if (lo_x < 0) lo_x = 0;
        if (lo_y < 0) lo_y = 0;
        if (hi_x > (int)w) hi_x = (int)w;
        if (hi_y > (int)h) hi_y = (int)h;
        if (lo_x >= hi_x || lo_y >= hi_y) {
            continue;
        }

        const double denom =
            (double)(sy1 - sy2) * (double)(sx0 - sx2) + (double)(sx2 - sx1) * (double)(sy0 - sy2);
        if (fabs(denom) < 1e-12) {
            continue;
        }
        const double inv_d = 1.0 / denom;
        const double a1 = (double)(sy1 - sy2) * inv_d;
        const double b1 = (double)(sx2 - sx1) * inv_d;
        const double a2 = (double)(sy2 - sy0) * inv_d;
        const double b2 = (double)(sx0 - sx2) * inv_d;

        const uint8_t flags = tri_flags ? tri_flags[ti] : 0u;
        const bool is_specular = (flags & NMO_RASTER_TRI_SPECULAR) != 0u;
        bool smooth = (flags & NMO_RASTER_TRI_SMOOTH_NORMALS) != 0u && normals_xyz != NULL;
        if (smooth) {
            /* Only interpolate vertex normals when at least one vertex normal
             * diverges from the face normal (`dot(n, fn) < 0.999 * |n| * |fn|`). */
            const float *cand_vn = &normals_xyz[(size_t)ti * 9u];
            bool diverges = false;
            for (uint32_t k = 0; k < 3u; ++k) {
                float vnx = cand_vn[k * 3u + 0u];
                float vny = cand_vn[k * 3u + 1u];
                float vnz = cand_vn[k * 3u + 2u];
                float vlen = sqrtf(vnx * vnx + vny * vny + vnz * vnz);
                float d_fn = vnx * fnx + vny * fny + vnz * fnz;
                if (d_fn < 0.999f * vlen * flen) {
                    diverges = true;
                    break;
                }
            }
            smooth = diverges;
        }
        const nmo_raster_texture_t *tex = NULL;
        if (!is_specular && (flags & NMO_RASTER_TRI_HAS_TEXTURE) != 0u &&
            uvs_uv != NULL && tri_tex_ids != NULL && textures != NULL) {
            int32_t tid = tri_tex_ids[ti];
            if (tid >= 0 && (uint32_t)tid < texture_count &&
                textures[tid].rgb != NULL && textures[tid].width > 0u && textures[tid].height > 0u) {
                tex = &textures[tid];
            }
        }

        const float base_r = (float)tri_rgb[(size_t)ti * 3u + 0u];
        const float base_g = (float)tri_rgb[(size_t)ti * 3u + 1u];
        const float base_b = (float)tri_rgb[(size_t)ti * 3u + 2u];
        const float *vn = smooth ? &normals_xyz[(size_t)ti * 9u] : NULL;
        const float *uv = tex ? &uvs_uv[(size_t)ti * 6u] : NULL;

        /* Precompute flat color when neither smooth normals nor textures apply. */
        uint8_t flat_r = 0u, flat_g = 0u, flat_b = 0u;
        if (!smooth && !tex) {
            if (is_specular) {
                float diff = spec_ambient + spec_diffuse * fabsf(ux * lx + uy * ly + uz * lz);
                float spec = spec_strength * spec_powf(
                    fabsf(ux * half_vec[0] + uy * half_vec[1] + uz * half_vec[2]), spec_power);
                flat_r = clamp_u8(base_r * diff + spec);
                flat_g = clamp_u8(base_g * diff + spec);
                flat_b = clamp_u8(base_b * diff + spec);
            } else {
                flat_r = clamp_u8(base_r * flat_shade);
                flat_g = clamp_u8(base_g * flat_shade);
                flat_b = clamp_u8(base_b * flat_shade);
            }
        }

        const double start_x = (double)lo_x + 0.5 - (double)sx2;
        const double start_y = (double)lo_y + 0.5 - (double)sy2;
        double row_l1 = a1 * start_x + b1 * start_y;
        double row_l2 = a2 * start_x + b2 * start_y;

        for (int py = lo_y; py < hi_y; ++py) {
            double l1 = row_l1;
            double l2 = row_l2;
            const size_t row_off = (size_t)py * (size_t)w;

            for (int px = lo_x; px < hi_x; ++px) {
                const double l3 = 1.0 - l1 - l2;
                if (l1 >= -1e-6 && l2 >= -1e-6 && l3 >= -1e-6) {
                    const float z = (float)(l1 * (double)sz0 + l2 * (double)sz1 + l3 * (double)sz2);
                    const size_t idx = row_off + (size_t)px;
                    if (z > depth[idx]) {
                        depth[idx] = z;
                        if (!smooth && !tex) {
                            out_rgb[idx * 3u + 0u] = flat_r;
                            out_rgb[idx * 3u + 1u] = flat_g;
                            out_rgb[idx * 3u + 2u] = flat_b;
                        } else {
                            float fl1 = (float)l1, fl2 = (float)l2, fl3 = (float)l3;
                            float nx = ux, ny = uy, nz = uz;
                            float shade = flat_shade;
                            if (smooth) {
                                float ix = fl1 * vn[0] + fl2 * vn[3] + fl3 * vn[6];
                                float iy = fl1 * vn[1] + fl2 * vn[4] + fl3 * vn[7];
                                float iz = fl1 * vn[2] + fl2 * vn[5] + fl3 * vn[8];
                                float nlen = sqrtf(ix * ix + iy * iy + iz * iz);
                                if (nlen > 1e-9f) {
                                    float inv_n = 1.0f / nlen;
                                    nx = ix * inv_n;
                                    ny = iy * inv_n;
                                    nz = iz * inv_n;
                                } else {
                                    nx = 0.0f;
                                    ny = 0.0f;
                                    nz = 0.0f;
                                }
                                shade = ambient + diffuse * fabsf(nx * lx + ny * ly + nz * lz);
                            }
                            if (is_specular) {
                                float diff =
                                    spec_ambient + spec_diffuse * fabsf(nx * lx + ny * ly + nz * lz);
                                float spec = spec_strength * spec_powf(
                                    fabsf(nx * half_vec[0] + ny * half_vec[1] + nz * half_vec[2]),
                                    spec_power);
                                out_rgb[idx * 3u + 0u] = clamp_u8(base_r * diff + spec);
                                out_rgb[idx * 3u + 1u] = clamp_u8(base_g * diff + spec);
                                out_rgb[idx * 3u + 2u] = clamp_u8(base_b * diff + spec);
                            } else if (tex) {
                                float u = wrap_unit(fl1 * uv[0] + fl2 * uv[2] + fl3 * uv[4]);
                                float v = wrap_unit(fl1 * uv[1] + fl2 * uv[3] + fl3 * uv[5]);
                                uint32_t tx = (uint32_t)(u * (float)tex->width);
                                uint32_t ty = (uint32_t)(v * (float)tex->height);
                                if (tx >= tex->width) tx = tex->width - 1u;
                                if (ty >= tex->height) ty = tex->height - 1u;
                                size_t toff = ((size_t)ty * (size_t)tex->width + (size_t)tx) * 3u;
                                out_rgb[idx * 3u + 0u] = clamp_u8((float)tex->rgb[toff + 0u] * shade);
                                out_rgb[idx * 3u + 1u] = clamp_u8((float)tex->rgb[toff + 1u] * shade);
                                out_rgb[idx * 3u + 2u] = clamp_u8((float)tex->rgb[toff + 2u] * shade);
                            } else {
                                out_rgb[idx * 3u + 0u] = clamp_u8(base_r * shade);
                                out_rgb[idx * 3u + 1u] = clamp_u8(base_g * shade);
                                out_rgb[idx * 3u + 2u] = clamp_u8(base_b * shade);
                            }
                        }
                    }
                }
                l1 += a1;
                l2 += a2;
            }
            row_l1 += b1;
            row_l2 += b2;
        }
    }

    free(owned_depth);
    return NMO_OK;
}

static uint32_t clip_near_triangle(
    const float in_c[3][3],
    float near_z,
    float out_tris[2][3][3]) {
    float poly[4][3];
    uint32_t n_poly = 0;

    for (uint32_t i = 0; i < 3u; ++i) {
        const float *a = in_c[i];
        const float *b = in_c[(i + 1u) % 3u];
        bool a_in = a[2] >= near_z;
        bool b_in = b[2] >= near_z;
        if (a_in && n_poly < 4u) {
            poly[n_poly][0] = a[0];
            poly[n_poly][1] = a[1];
            poly[n_poly][2] = a[2];
            n_poly += 1u;
        }
        if (a_in != b_in && n_poly < 4u) {
            float t = (near_z - a[2]) / (b[2] - a[2]);
            poly[n_poly][0] = a[0] + t * (b[0] - a[0]);
            poly[n_poly][1] = a[1] + t * (b[1] - a[1]);
            poly[n_poly][2] = near_z;
            n_poly += 1u;
        }
    }

    if (n_poly == 3u) {
        for (uint32_t k = 0; k < 3u; ++k) {
            out_tris[0][k][0] = poly[k][0];
            out_tris[0][k][1] = poly[k][1];
            out_tris[0][k][2] = poly[k][2];
        }
        return 1u;
    }
    if (n_poly == 4u) {
        static const uint32_t idx_map[2][3] = {{0u, 1u, 2u}, {0u, 2u, 3u}};
        for (uint32_t t_i = 0; t_i < 2u; ++t_i) {
            for (uint32_t k = 0; k < 3u; ++k) {
                uint32_t pi = idx_map[t_i][k];
                out_tris[t_i][k][0] = poly[pi][0];
                out_tris[t_i][k][1] = poly[pi][1];
                out_tris[t_i][k][2] = poly[pi][2];
            }
        }
        return 2u;
    }
    return 0u;
}

NMO_API nmo_status_t nmo_scene_raster_perspective(
    const float *triangles_xyz,
    const uint8_t *tri_rgb,
    uint32_t tri_count,
    const nmo_raster_persp_camera_t *camera,
    uint8_t *out_rgb,
    float *out_inv_depth) {
    if (!camera || !out_rgb || camera->width == 0u || camera->height == 0u ||
        camera->near_plane <= 0.0f || camera->far_plane <= camera->near_plane) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (tri_count > 0u && (!triangles_xyz || !tri_rgb)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if ((size_t)camera->width > SIZE_MAX / (size_t)camera->height) {
        return NMO_ERR_NOMEM;
    }

    const uint32_t w = camera->width;
    const uint32_t h = camera->height;
    const size_t pix_count = (size_t)w * (size_t)h;

    float *owned_depth = NULL;
    float *inv_depth = out_inv_depth;
    if (!inv_depth) {
        owned_depth = (float *)malloc(pix_count * sizeof(float));
        if (!owned_depth) {
            return NMO_ERR_NOMEM;
        }
        inv_depth = owned_depth;
    }

    if (camera->clear_buffers || owned_depth) {
        for (size_t i = 0; i < pix_count; ++i) {
            inv_depth[i] = 0.0f;
        }
    }
    if (camera->clear_buffers) {
        const uint8_t bg0 = camera->background[0];
        const uint8_t bg1 = camera->background[1];
        const uint8_t bg2 = camera->background[2];
        for (size_t i = 0; i < pix_count; ++i) {
            out_rgb[i * 3u + 0u] = bg0;
            out_rgb[i * 3u + 1u] = bg1;
            out_rgb[i * 3u + 2u] = bg2;
        }
    }

    const float ex = camera->eye[0], ey = camera->eye[1], ez = camera->eye[2];
    const float *B = camera->basis;
    const float near_z = camera->near_plane;
    const float far_z = camera->far_plane;
    const float scale_x = 0.5f * camera->focal_scale * (float)w;
    const float scale_y = 0.5f * camera->focal_scale * camera->aspect * (float)h;
    const float cx0 = 0.5f * (float)w;
    const float cy0 = 0.5f * (float)h;
    const float lx = camera->light[0], ly = camera->light[1], lz = camera->light[2];
    const float p_ambient = camera->ambient > 0.0f ? camera->ambient : 0.50f;
    const float p_diffuse = camera->diffuse > 0.0f ? camera->diffuse : 0.50f;

    for (uint32_t ti = 0; ti < tri_count; ++ti) {
        const float *p = &triangles_xyz[(size_t)ti * 9u];
        float c_pts[3][3];
        for (uint32_t k = 0; k < 3u; ++k) {
            float dx = p[k * 3u + 0u] - ex;
            float dy = p[k * 3u + 1u] - ey;
            float dz = p[k * 3u + 2u] - ez;
            c_pts[k][0] = dx * B[0] + dy * B[1] + dz * B[2];
            c_pts[k][1] = dx * B[3] + dy * B[4] + dz * B[5];
            c_pts[k][2] = dx * B[6] + dy * B[7] + dz * B[8];
        }

        const float cz_max = maxf32(c_pts[0][2], maxf32(c_pts[1][2], c_pts[2][2]));
        const float cz_min = minf32(c_pts[0][2], minf32(c_pts[1][2], c_pts[2][2]));
        if (cz_max < near_z || cz_min > far_z) {
            continue;
        }

        const float e1x = p[3] - p[0], e1y = p[4] - p[1], e1z = p[5] - p[2];
        const float e2x = p[6] - p[0], e2y = p[7] - p[1], e2z = p[8] - p[2];
        const float fnx = e1y * e2z - e1z * e2y;
        const float fny = e1z * e2x - e1x * e2z;
        const float fnz = e1x * e2y - e1y * e2x;
        const float flen = sqrtf(fnx * fnx + fny * fny + fnz * fnz);
        if (flen < 1e-9f) {
            continue;
        }
        const float shade = p_ambient + p_diffuse * fabsf((fnx * lx + fny * ly + fnz * lz) / flen);
        const uint8_t cr = clamp_u8((float)tri_rgb[(size_t)ti * 3u + 0u] * shade);
        const uint8_t cg = clamp_u8((float)tri_rgb[(size_t)ti * 3u + 1u] * shade);
        const uint8_t cb = clamp_u8((float)tri_rgb[(size_t)ti * 3u + 2u] * shade);

        float clipped[2][3][3];
        uint32_t n_out = clip_near_triangle(c_pts, near_z, clipped);
        for (uint32_t ci = 0; ci < n_out; ++ci) {
            const float iz0 = 1.0f / clipped[ci][0][2];
            const float iz1 = 1.0f / clipped[ci][1][2];
            const float iz2 = 1.0f / clipped[ci][2][2];

            const float sx0 = cx0 + (clipped[ci][0][0] * iz0) * scale_x;
            const float sy0 = cy0 - (clipped[ci][0][1] * iz0) * scale_y;
            const float sx1 = cx0 + (clipped[ci][1][0] * iz1) * scale_x;
            const float sy1 = cy0 - (clipped[ci][1][1] * iz1) * scale_y;
            const float sx2 = cx0 + (clipped[ci][2][0] * iz2) * scale_x;
            const float sy2 = cy0 - (clipped[ci][2][1] * iz2) * scale_y;

            int lo_x = (int)floorf(minf32(sx0, minf32(sx1, sx2)));
            int hi_x = (int)ceilf(maxf32(sx0, maxf32(sx1, sx2)));
            int lo_y = (int)floorf(minf32(sy0, minf32(sy1, sy2)));
            int hi_y = (int)ceilf(maxf32(sy0, maxf32(sy1, sy2)));
            if (lo_x < 0) lo_x = 0;
            if (lo_y < 0) lo_y = 0;
            if (hi_x > (int)w) hi_x = (int)w;
            if (hi_y > (int)h) hi_y = (int)h;
            if (lo_x >= hi_x || lo_y >= hi_y) {
                continue;
            }

            const double denom =
                (double)(sy1 - sy2) * (double)(sx0 - sx2) + (double)(sx2 - sx1) * (double)(sy0 - sy2);
            if (fabs(denom) < 1e-9) {
                continue;
            }
            const double inv_d = 1.0 / denom;
            const double a1 = (double)(sy1 - sy2) * inv_d;
            const double b1 = (double)(sx2 - sx1) * inv_d;
            const double a2 = (double)(sy2 - sy0) * inv_d;
            const double b2 = (double)(sx0 - sx2) * inv_d;

            const double start_x = (double)lo_x + 0.5 - (double)sx2;
            const double start_y = (double)lo_y + 0.5 - (double)sy2;
            double row_l1 = a1 * start_x + b1 * start_y;
            double row_l2 = a2 * start_x + b2 * start_y;

            for (int py = lo_y; py < hi_y; ++py) {
                double l1 = row_l1;
                double l2 = row_l2;
                const size_t row_off = (size_t)py * (size_t)w;
                for (int px = lo_x; px < hi_x; ++px) {
                    const double l3 = 1.0 - l1 - l2;
                    if (l1 >= -1e-6 && l2 >= -1e-6 && l3 >= -1e-6) {
                        const float iz = (float)(l1 * (double)iz0 + l2 * (double)iz1 + l3 * (double)iz2);
                        const size_t idx = row_off + (size_t)px;
                        if (iz > inv_depth[idx]) {
                            inv_depth[idx] = iz;
                            out_rgb[idx * 3u + 0u] = cr;
                            out_rgb[idx * 3u + 1u] = cg;
                            out_rgb[idx * 3u + 2u] = cb;
                        }
                    }
                    l1 += a1;
                    l2 += a2;
                }
                row_l1 += b1;
                row_l2 += b2;
            }
        }
    }

    free(owned_depth);
    return NMO_OK;
}

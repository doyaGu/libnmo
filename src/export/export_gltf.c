/**
 * @file export_gltf.c
 * @brief The 3D scene of a file as glTF 2.0 binary (.glb)
 */

#include "export/nmo_export_gltf.h"
#include "export_json_util_internal.h"
#include "core/nmo_arena.h"
#include "format/nmo_object.h"
#include "format/nmo_stb_adapter.h"
#include "io/nmo_txn.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_ref.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_texture_schemas.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"
#include "yyjson.h"

#include "core/nmo_rotation.h"
#include "object/builtin/nmo_animation_schemas.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_light_schemas.h"
#include <stdio.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* glTF constants */
#define GLTF_FLOAT 5126
#define GLTF_UNSIGNED_BYTE 5121
#define GLTF_UNSIGNED_SHORT 5123
#define GLTF_ARRAY_BUFFER 34962
#define GLTF_ELEMENT_ARRAY_BUFFER 34963
#define GLTF_NEAREST 9728
#define GLTF_LINEAR 9729
#define GLTF_NEAREST_MIPMAP_NEAREST 9984
#define GLTF_LINEAR_MIPMAP_NEAREST 9985
#define GLTF_NEAREST_MIPMAP_LINEAR 9986
#define GLTF_LINEAR_MIPMAP_LINEAR 9987
#define GLTF_CLAMP_TO_EDGE 33071
#define GLTF_MIRRORED_REPEAT 33648
#define GLTF_REPEAT 10497

#define GLB_MAGIC 0x46546C67u      /* "glTF" */
#define GLB_CHUNK_JSON 0x4E4F534Au /* "JSON" */
#define GLB_CHUNK_BIN 0x004E4942u  /* "BIN\0" */

/* An object id and the glTF index made for it */
typedef struct id_index {
    nmo_object_id_t id;
    int32_t index;
} id_index_t;

typedef struct id_map {
    id_index_t *items;
    size_t count;
    size_t capacity;
} id_map_t;

/* A sampler and the image of a texture, by value */
typedef struct sampler_key {
    int wrap;
    int min_filter;
    int mag_filter;
} sampler_key_t;

typedef struct texture_key {
    int32_t image;
    int32_t sampler;
} texture_key_t;

typedef struct entity {
    nmo_object_t *object;
    const nmo_3dentity_state_t *state;
    int32_t parent;  /* node index, -1 for a root */
    float local[16]; /* relative to the parent, right-handed */
} entity_t;

typedef struct gltf_ctx {
    nmo_object_repository_t *repo;
    const nmo_type_registry_t *types;
    nmo_gltf_export_options_t options;
    nmo_arena_t *arena;
    yyjson_mut_doc *doc;
    yyjson_mut_val *meshes;
    yyjson_mut_val *materials;
    yyjson_mut_val *textures;
    yyjson_mut_val *samplers;
    yyjson_mut_val *images;
    yyjson_mut_val *accessors;
    yyjson_mut_val *buffer_views;
    uint8_t *bin;
    size_t bin_size;
    size_t bin_capacity;
    id_map_t mesh_map;
    id_map_t material_map;
    id_map_t image_map;
    sampler_key_t *sampler_keys;
    size_t sampler_count;
    size_t sampler_capacity;
    texture_key_t *texture_keys;
    size_t texture_count;
    size_t texture_capacity;
    nmo_gltf_export_stats_t stats;
    nmo_status_t error;
} gltf_ctx_t;

/* ---------------------------------------------------------------------------
 * Small containers
 * --------------------------------------------------------------------------- */

static bool grow(void **items, size_t *capacity, size_t count, size_t item_size)
{
    if (count < *capacity) return true;
    size_t next = *capacity ? *capacity * 2u : 16u;
    if (next > SIZE_MAX / item_size) return false;
    void *grown = realloc(*items, next * item_size);
    if (grown == NULL) return false;
    *items = grown;
    *capacity = next;
    return true;
}

static int32_t id_map_get(const id_map_t *map, nmo_object_id_t id)
{
    for (size_t i = 0; i < map->count; ++i) {
        if (map->items[i].id == id) return map->items[i].index;
    }
    return INT32_MIN;
}

static bool id_map_put(id_map_t *map, nmo_object_id_t id, int32_t index)
{
    if (!grow((void **)&map->items, &map->capacity, map->count, sizeof(id_index_t))) return false;
    map->items[map->count++] = (id_index_t){id, index};
    return true;
}

static void fail(gltf_ctx_t *ctx, nmo_status_t status)
{
    if (ctx->error == NMO_OK) ctx->error = status;
}

/* ---------------------------------------------------------------------------
 * Binary buffer
 * --------------------------------------------------------------------------- */

/* Appends data at a 4-byte boundary as a buffer view; returns its index. */
static int32_t add_buffer_view(gltf_ctx_t *ctx, const void *data, size_t size, int target)
{
    const size_t offset = (ctx->bin_size + 3u) & ~(size_t)3u;
    if (offset < ctx->bin_size || size > SIZE_MAX - offset || offset + size > UINT32_MAX) {
        fail(ctx, NMO_ERR_INVALID_ARGUMENT);
        return -1;
    }
    if (offset + size > ctx->bin_capacity) {
        size_t capacity = ctx->bin_capacity ? ctx->bin_capacity : 65536u;
        while (capacity < offset + size) {
            if (capacity > SIZE_MAX / 2u) {
                fail(ctx, NMO_ERR_NOMEM);
                return -1;
            }
            capacity *= 2u;
        }
        uint8_t *grown = (uint8_t *)realloc(ctx->bin, capacity);
        if (grown == NULL) {
            fail(ctx, NMO_ERR_NOMEM);
            return -1;
        }
        ctx->bin = grown;
        ctx->bin_capacity = capacity;
    }
    memset(ctx->bin + ctx->bin_size, 0, offset - ctx->bin_size);
    memcpy(ctx->bin + offset, data, size);
    ctx->bin_size = offset + size;

    yyjson_mut_val *view = yyjson_mut_obj(ctx->doc);
    if (view == NULL || !yyjson_mut_arr_append(ctx->buffer_views, view)) {
        fail(ctx, NMO_ERR_NOMEM);
        return -1;
    }
    yyjson_mut_obj_add_uint(ctx->doc, view, "buffer", 0);
    yyjson_mut_obj_add_uint(ctx->doc, view, "byteOffset", offset);
    yyjson_mut_obj_add_uint(ctx->doc, view, "byteLength", size);
    if (target != 0) yyjson_mut_obj_add_int(ctx->doc, view, "target", target);
    return (int32_t)yyjson_mut_arr_size(ctx->buffer_views) - 1;
}

static int32_t add_accessor(gltf_ctx_t *ctx, const void *data, size_t size, int target,
                            int component_type, bool normalized, size_t count, const char *type,
                            const float *min, const float *max, size_t components)
{
    const int32_t view = add_buffer_view(ctx, data, size, target);
    if (view < 0) return -1;
    yyjson_mut_val *accessor = yyjson_mut_obj(ctx->doc);
    if (accessor == NULL || !yyjson_mut_arr_append(ctx->accessors, accessor)) {
        fail(ctx, NMO_ERR_NOMEM);
        return -1;
    }
    yyjson_mut_obj_add_int(ctx->doc, accessor, "bufferView", view);
    yyjson_mut_obj_add_int(ctx->doc, accessor, "componentType", component_type);
    if (normalized) yyjson_mut_obj_add_bool(ctx->doc, accessor, "normalized", true);
    yyjson_mut_obj_add_uint(ctx->doc, accessor, "count", count);
    yyjson_mut_obj_add_str(ctx->doc, accessor, "type", type);
    if (min != NULL && max != NULL) {
        yyjson_mut_val *lo = yyjson_mut_obj_add_arr(ctx->doc, accessor, "min");
        yyjson_mut_val *hi = yyjson_mut_obj_add_arr(ctx->doc, accessor, "max");
        for (size_t i = 0; lo != NULL && hi != NULL && i < components; ++i) {
            yyjson_mut_arr_add_real(ctx->doc, lo, min[i]);
            yyjson_mut_arr_add_real(ctx->doc, hi, max[i]);
        }
    }
    return (int32_t)yyjson_mut_arr_size(ctx->accessors) - 1;
}

/* ---------------------------------------------------------------------------
 * Matrices: column-major, column vectors. A VxMatrix (row vectors, rows the
 * axes then the position) has the same 16 floats.
 * --------------------------------------------------------------------------- */

static void mat4_multiply(const float a[16], const float b[16], float out[16])
{
    float r[16];
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) sum += a[k * 4 + row] * b[c * 4 + k];
            r[c * 4 + row] = sum;
        }
    }
    memcpy(out, r, sizeof(r));
}

static bool mat4_inverse(const float m[16], float out[16])
{
    double inv[16];
    inv[0] = (double)m[5] * m[10] * m[15] - (double)m[5] * m[11] * m[14] - (double)m[9] * m[6] * m[15] +
             (double)m[9] * m[7] * m[14] + (double)m[13] * m[6] * m[11] - (double)m[13] * m[7] * m[10];
    inv[4] = -(double)m[4] * m[10] * m[15] + (double)m[4] * m[11] * m[14] + (double)m[8] * m[6] * m[15] -
             (double)m[8] * m[7] * m[14] - (double)m[12] * m[6] * m[11] + (double)m[12] * m[7] * m[10];
    inv[8] = (double)m[4] * m[9] * m[15] - (double)m[4] * m[11] * m[13] - (double)m[8] * m[5] * m[15] +
             (double)m[8] * m[7] * m[13] + (double)m[12] * m[5] * m[11] - (double)m[12] * m[7] * m[9];
    inv[12] = -(double)m[4] * m[9] * m[14] + (double)m[4] * m[10] * m[13] + (double)m[8] * m[5] * m[14] -
              (double)m[8] * m[6] * m[13] - (double)m[12] * m[5] * m[10] + (double)m[12] * m[6] * m[9];
    inv[1] = -(double)m[1] * m[10] * m[15] + (double)m[1] * m[11] * m[14] + (double)m[9] * m[2] * m[15] -
             (double)m[9] * m[3] * m[14] - (double)m[13] * m[2] * m[11] + (double)m[13] * m[3] * m[10];
    inv[5] = (double)m[0] * m[10] * m[15] - (double)m[0] * m[11] * m[14] - (double)m[8] * m[2] * m[15] +
             (double)m[8] * m[3] * m[14] + (double)m[12] * m[2] * m[11] - (double)m[12] * m[3] * m[10];
    inv[9] = -(double)m[0] * m[9] * m[15] + (double)m[0] * m[11] * m[13] + (double)m[8] * m[1] * m[15] -
             (double)m[8] * m[3] * m[13] - (double)m[12] * m[1] * m[11] + (double)m[12] * m[3] * m[9];
    inv[13] = (double)m[0] * m[9] * m[14] - (double)m[0] * m[10] * m[13] - (double)m[8] * m[1] * m[14] +
              (double)m[8] * m[2] * m[13] + (double)m[12] * m[1] * m[10] - (double)m[12] * m[2] * m[9];
    inv[2] = (double)m[1] * m[6] * m[15] - (double)m[1] * m[7] * m[14] - (double)m[5] * m[2] * m[15] +
             (double)m[5] * m[3] * m[14] + (double)m[13] * m[2] * m[7] - (double)m[13] * m[3] * m[6];
    inv[6] = -(double)m[0] * m[6] * m[15] + (double)m[0] * m[7] * m[14] + (double)m[4] * m[2] * m[15] -
             (double)m[4] * m[3] * m[14] - (double)m[12] * m[2] * m[7] + (double)m[12] * m[3] * m[6];
    inv[10] = (double)m[0] * m[5] * m[15] - (double)m[0] * m[7] * m[13] - (double)m[4] * m[1] * m[15] +
              (double)m[4] * m[3] * m[13] + (double)m[12] * m[1] * m[7] - (double)m[12] * m[3] * m[5];
    inv[14] = -(double)m[0] * m[5] * m[14] + (double)m[0] * m[6] * m[13] + (double)m[4] * m[1] * m[14] -
              (double)m[4] * m[2] * m[13] - (double)m[12] * m[1] * m[6] + (double)m[12] * m[2] * m[5];
    inv[3] = -(double)m[1] * m[6] * m[11] + (double)m[1] * m[7] * m[10] + (double)m[5] * m[2] * m[11] -
             (double)m[5] * m[3] * m[10] - (double)m[9] * m[2] * m[7] + (double)m[9] * m[3] * m[6];
    inv[7] = (double)m[0] * m[6] * m[11] - (double)m[0] * m[7] * m[10] - (double)m[4] * m[2] * m[11] +
             (double)m[4] * m[3] * m[10] + (double)m[8] * m[2] * m[7] - (double)m[8] * m[3] * m[6];
    inv[11] = -(double)m[0] * m[5] * m[11] + (double)m[0] * m[7] * m[9] + (double)m[4] * m[1] * m[11] -
              (double)m[4] * m[3] * m[9] - (double)m[8] * m[1] * m[7] + (double)m[8] * m[3] * m[5];
    inv[15] = (double)m[0] * m[5] * m[10] - (double)m[0] * m[6] * m[9] - (double)m[4] * m[1] * m[10] +
              (double)m[4] * m[2] * m[9] + (double)m[8] * m[1] * m[6] - (double)m[8] * m[2] * m[5];
    const double det = (double)m[0] * inv[0] + (double)m[1] * inv[4] +
                       (double)m[2] * inv[8] + (double)m[3] * inv[12];
    if (!isfinite(det) || fabs(det) < 1e-12) return false;
    for (int i = 0; i < 16; ++i) out[i] = (float)(inv[i] / det);
    return true;
}

/* From left-handed to right-handed: S·M·S with S = diag(1, 1, -1, 1) */
static void mat4_flip_z(float m[16])
{
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            if ((row == 2) != (c == 2)) m[c * 4 + row] = -m[c * 4 + row];
        }
    }
}

static bool mat4_is_identity(const float m[16])
{
    for (int i = 0; i < 16; ++i) {
        const float expected = (i % 5 == 0) ? 1.0f : 0.0f;
        if (fabsf(m[i] - expected) > 1e-6f) return false;
    }
    return true;
}

static bool mat4_is_finite(const float m[16])
{
    for (int i = 0; i < 16; ++i) {
        if (!isfinite(m[i])) return false;
    }
    return true;
}

/* ---------------------------------------------------------------------------
 * Names and colours
 * --------------------------------------------------------------------------- */

static void add_name(gltf_ctx_t *ctx, yyjson_mut_val *obj, const nmo_object_t *object)
{
    const char *name = nmo_object_get_name(object);
    if (name != NULL && name[0] != '\0') {
        nmo_json_add_str_safe(ctx->doc, obj, "name", name);
    }
}

/* Packed ARGB to linear-free factors in [0, 1], RGBA order */
/* A file name as a relative URI: its last component, percent-encoded */
static char *file_uri(const char *path)
{
    const char *base = path;
    for (const char *p = path; *p; ++p) {
        if (*p == '/' || *p == '\\' || *p == ':') base = p + 1;
    }
    const size_t length = strlen(base);
    if (length == 0 || length > (SIZE_MAX - 1u) / 3u) return NULL;
    char *uri = (char *)malloc(length * 3u + 1u);
    if (uri == NULL) return NULL;
    static const char hex[] = "0123456789ABCDEF";
    size_t n = 0;
    for (size_t i = 0; i < length; ++i) {
        const unsigned char ch = (unsigned char)base[i];
        const bool plain = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                           (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' || ch == '~';
        if (plain) {
            uri[n++] = (char)ch;
        } else {
            uri[n++] = '%';
            uri[n++] = hex[ch >> 4];
            uri[n++] = hex[ch & 0xFu];
        }
    }
    uri[n] = '\0';
    return uri;
}

/* ---------------------------------------------------------------------------
 * Images, samplers, textures
 * --------------------------------------------------------------------------- */

static void apply_color_key(const nmo_texture_state_t *state, nmo_texture_image_t *image)
{
    const uint32_t key = state->transparent_color;
    const uint8_t r = (uint8_t)(key >> 16), g = (uint8_t)(key >> 8), b = (uint8_t)key;
    const size_t count = (size_t)image->width * (size_t)image->height;
    for (size_t i = 0; i < count; ++i) {
        uint8_t *p = &image->rgba[i * 4u];
        if (p[0] == r && p[1] == g && p[2] == b) p[3] = 0;
    }
}

/* The image of a CKTexture; -1 when it has neither pixels nor a file name */
static int32_t export_image(gltf_ctx_t *ctx, nmo_object_id_t texture_id)
{
    const int32_t known = id_map_get(&ctx->image_map, texture_id);
    if (known != INT32_MIN) return known;

    int32_t index = -1;
    nmo_object_t *object = nmo_object_repository_find_by_id(ctx->repo, texture_id);
    const nmo_texture_state_t *state =
        object != NULL && nmo_object_get_class_id(object) == NMO_CID_TEXTURE
            ? (const nmo_texture_state_t *)nmo_object_get_state(object)
            : NULL;
    if (state != NULL && state->slot_count > 0) {
        const uint32_t slot = state->has_current_slot && state->current_slot >= 0 &&
                                      (uint32_t)state->current_slot < state->slot_count
                                  ? (uint32_t)state->current_slot
                                  : 0u;
        nmo_texture_image_t image = {0};
        size_t png_size = 0;
        uint8_t *png = NULL;
        if (ctx->options.embed_textures &&
            nmo_texture_decode_slot(state, slot, ctx->arena, &image, NULL) == NMO_OK) {
            if (ctx->options.apply_color_key && state->is_transparent) {
                apply_color_key(state, &image);
            }
            png = nmo_stbi_write_to_memory(ctx->arena, NMO_BITMAP_FORMAT_PNG, image.width,
                                           image.height, 4, image.rgba, 0, &png_size);
        }
        const char *file = state->slot_filenames != NULL ? state->slot_filenames[slot] : NULL;
        char *uri = png == NULL && file != NULL && file[0] != '\0' ? file_uri(file) : NULL;
        if (png != NULL || uri != NULL) {
            yyjson_mut_val *json = yyjson_mut_obj(ctx->doc);
            if (json == NULL || !yyjson_mut_arr_append(ctx->images, json)) {
                free(uri);
                fail(ctx, NMO_ERR_NOMEM);
                return -1;
            }
            add_name(ctx, json, object);
            if (png != NULL) {
                const int32_t view = add_buffer_view(ctx, png, png_size, 0);
                yyjson_mut_obj_add_str(ctx->doc, json, "mimeType", "image/png");
                yyjson_mut_obj_add_int(ctx->doc, json, "bufferView", view);
                ctx->stats.images_embedded++;
            } else {
                yyjson_mut_obj_add_strcpy(ctx->doc, json, "uri", uri);
                ctx->stats.images_external++;
            }
            free(uri);
            index = (int32_t)yyjson_mut_arr_size(ctx->images) - 1;
        }
    }
    if (index < 0) ctx->stats.images_missing++;
    if (!id_map_put(&ctx->image_map, texture_id, index)) fail(ctx, NMO_ERR_NOMEM);
    return index;
}

static int gltf_wrap(uint32_t address_mode)
{
    switch (address_mode) {
    case VXTEXTURE_ADDRESSMIRROR: return GLTF_MIRRORED_REPEAT;
    case VXTEXTURE_ADDRESSCLAMP:
    case VXTEXTURE_ADDRESSBORDER: return GLTF_CLAMP_TO_EDGE;
    default: return GLTF_REPEAT;
    }
}

static int gltf_min_filter(uint32_t filter)
{
    switch (filter) {
    case VXTEXTUREFILTER_NEAREST: return GLTF_NEAREST;
    case VXTEXTUREFILTER_LINEAR: return GLTF_LINEAR;
    case VXTEXTUREFILTER_MIPNEAREST: return GLTF_NEAREST_MIPMAP_NEAREST;
    case VXTEXTUREFILTER_MIPLINEAR: return GLTF_NEAREST_MIPMAP_LINEAR;
    case VXTEXTUREFILTER_LINEARMIPNEAREST: return GLTF_LINEAR_MIPMAP_NEAREST;
    default: return GLTF_LINEAR_MIPMAP_LINEAR;
    }
}

static int32_t export_sampler(gltf_ctx_t *ctx, const nmo_material_state_t *material)
{
    const sampler_key_t key = {
        gltf_wrap((uint32_t)material->address_mode & 0xFu),
        gltf_min_filter((uint32_t)material->min_filter & 0xFu),
        ((uint32_t)material->mag_filter & 0xFu) == VXTEXTUREFILTER_NEAREST ? GLTF_NEAREST : GLTF_LINEAR,
    };
    for (size_t i = 0; i < ctx->sampler_count; ++i) {
        if (memcmp(&ctx->sampler_keys[i], &key, sizeof(key)) == 0) return (int32_t)i;
    }
    if (!grow((void **)&ctx->sampler_keys, &ctx->sampler_capacity, ctx->sampler_count, sizeof(key))) {
        fail(ctx, NMO_ERR_NOMEM);
        return -1;
    }
    yyjson_mut_val *json = yyjson_mut_obj(ctx->doc);
    if (json == NULL || !yyjson_mut_arr_append(ctx->samplers, json)) {
        fail(ctx, NMO_ERR_NOMEM);
        return -1;
    }
    yyjson_mut_obj_add_int(ctx->doc, json, "magFilter", key.mag_filter);
    yyjson_mut_obj_add_int(ctx->doc, json, "minFilter", key.min_filter);
    yyjson_mut_obj_add_int(ctx->doc, json, "wrapS", key.wrap);
    yyjson_mut_obj_add_int(ctx->doc, json, "wrapT", key.wrap);
    ctx->sampler_keys[ctx->sampler_count] = key;
    return (int32_t)ctx->sampler_count++;
}

static int32_t export_texture(gltf_ctx_t *ctx, nmo_object_id_t texture_id, const nmo_material_state_t *material)
{
    const int32_t image = export_image(ctx, texture_id);
    if (image < 0) return -1;
    const int32_t sampler = export_sampler(ctx, material);
    if (sampler < 0) return -1;
    const texture_key_t key = {image, sampler};
    for (size_t i = 0; i < ctx->texture_count; ++i) {
        if (ctx->texture_keys[i].image == image && ctx->texture_keys[i].sampler == sampler) {
            return (int32_t)i;
        }
    }
    if (!grow((void **)&ctx->texture_keys, &ctx->texture_capacity, ctx->texture_count, sizeof(key))) {
        fail(ctx, NMO_ERR_NOMEM);
        return -1;
    }
    yyjson_mut_val *json = yyjson_mut_obj(ctx->doc);
    if (json == NULL || !yyjson_mut_arr_append(ctx->textures, json)) {
        fail(ctx, NMO_ERR_NOMEM);
        return -1;
    }
    yyjson_mut_obj_add_int(ctx->doc, json, "sampler", sampler);
    yyjson_mut_obj_add_int(ctx->doc, json, "source", image);
    ctx->texture_keys[ctx->texture_count] = key;
    ctx->stats.textures++;
    return (int32_t)ctx->texture_count++;
}

/* ---------------------------------------------------------------------------
 * Materials
 * --------------------------------------------------------------------------- */

static int32_t export_material(gltf_ctx_t *ctx, nmo_object_id_t material_id)
{
    if (material_id == NMO_OBJECT_ID_NONE) return -1;
    const int32_t known = id_map_get(&ctx->material_map, material_id);
    if (known != INT32_MIN) return known;

    int32_t index = -1;
    nmo_object_t *object = nmo_object_repository_find_by_id(ctx->repo, material_id);
    const nmo_material_state_t *state =
        object != NULL && nmo_object_get_class_id(object) == NMO_CID_MATERIAL
            ? (const nmo_material_state_t *)nmo_object_get_state(object)
            : NULL;
    if (state != NULL) {
        /* The texture first: it may add images and samplers */
        const nmo_object_id_t texture_id = nmo_material_texture_id(state, 0);
        const int32_t texture = texture_id != NMO_OBJECT_ID_NONE
            ? export_texture(ctx, texture_id, state) : -1;
        const nmo_object_t *texture_object = texture_id != NMO_OBJECT_ID_NONE
            ? nmo_object_repository_find_by_id(ctx->repo, texture_id) : NULL;
        const nmo_texture_state_t *texture_state =
            texture_object != NULL && nmo_object_get_class_id(texture_object) == NMO_CID_TEXTURE
                ? (const nmo_texture_state_t *)nmo_object_get_state(texture_object)
                : NULL;

        yyjson_mut_val *json = yyjson_mut_obj(ctx->doc);
        if (json == NULL || !yyjson_mut_arr_append(ctx->materials, json)) {
            fail(ctx, NMO_ERR_NOMEM);
            return -1;
        }
        add_name(ctx, json, object);
        yyjson_mut_val *pbr = yyjson_mut_obj_add_obj(ctx->doc, json, "pbrMetallicRoughness");
        if (pbr != NULL) {
            const float diffuse[4] = {state->diffuse.r, state->diffuse.g, state->diffuse.b, state->diffuse.a};
            yyjson_mut_val *factor = yyjson_mut_obj_add_arr(ctx->doc, pbr, "baseColorFactor");
            for (int i = 0; factor != NULL && i < 4; ++i) {
                yyjson_mut_arr_add_real(ctx->doc, factor, diffuse[i]);
            }
            if (texture >= 0) {
                yyjson_mut_val *info = yyjson_mut_obj_add_obj(ctx->doc, pbr, "baseColorTexture");
                if (info != NULL) yyjson_mut_obj_add_int(ctx->doc, info, "index", texture);
            }
            yyjson_mut_obj_add_real(ctx->doc, pbr, "metallicFactor", 0.0);
            /* Blinn-Phong exponent to roughness: sqrt(2 / (power + 2)) */
            const double power = state->power > 0.0f && isfinite(state->power)
                ? (double)state->power : 0.0;
            yyjson_mut_obj_add_real(ctx->doc, pbr, "roughnessFactor", sqrt(2.0 / (power + 2.0)));
        }
        const float emissive[4] = {state->emissive.r, state->emissive.g, state->emissive.b, state->emissive.a};
        if (emissive[0] > 0.0f || emissive[1] > 0.0f || emissive[2] > 0.0f) {
            yyjson_mut_val *factor = yyjson_mut_obj_add_arr(ctx->doc, json, "emissiveFactor");
            for (int i = 0; factor != NULL && i < 3; ++i) {
                yyjson_mut_arr_add_real(ctx->doc, factor, emissive[i]);
            }
        }
        if (state->alpha_blend) {
            yyjson_mut_obj_add_str(ctx->doc, json, "alphaMode", "BLEND");
        } else if (state->alpha_test ||
                   (texture >= 0 && texture_state != NULL && texture_state->is_transparent)) {
            /* An alpha test, or a colour-keyed texture, which the engine tests */
            const uint8_t ref = state->alpha_test ? state->alpha_ref : 0u;
            yyjson_mut_obj_add_str(ctx->doc, json, "alphaMode", "MASK");
            yyjson_mut_obj_add_real(ctx->doc, json, "alphaCutoff", ref > 0 ? ref / 255.0 : 0.5);
        }
        if (state->two_sided) yyjson_mut_obj_add_bool(ctx->doc, json, "doubleSided", true);
        index = (int32_t)yyjson_mut_arr_size(ctx->materials) - 1;
        ctx->stats.materials++;
    }
    if (!id_map_put(&ctx->material_map, material_id, index)) fail(ctx, NMO_ERR_NOMEM);
    return index;
}

/* ---------------------------------------------------------------------------
 * Meshes
 * --------------------------------------------------------------------------- */

/* Optional glTF collections must be absent when empty. */
static yyjson_mut_val *collection(gltf_ctx_t *ctx, yyjson_mut_val *parent, const char *key)
{
    yyjson_mut_val *a = yyjson_mut_obj_get(parent, key);
    if (!a) a = yyjson_mut_obj_add_arr(ctx->doc, parent, key);
    if (!a) fail(ctx, NMO_ERR_NOMEM);
    return a;
}

static yyjson_mut_val *append_object(gltf_ctx_t *ctx, yyjson_mut_val *array)
{
    yyjson_mut_val *obj = yyjson_mut_obj(ctx->doc);
    if (!yyjson_mut_arr_append(array, obj)) fail(ctx, NMO_ERR_NOMEM);
    return obj;
}

static void write_camera_light(gltf_ctx_t *ctx, yyjson_mut_val *root,
                               yyjson_mut_val *node, nmo_object_t *object)
{
    yyjson_mut_doc *doc = ctx->doc;
    if (nmo_type_query_object_is_derived_from_class(ctx->types, object, NMO_CID_CAMERA)) {
        const nmo_camera_state_t *c = nmo_type_query_object_get_ancestor_state_by_guid(
            ctx->types, object, CKPGUID_CAMERA);
        if (!c) return;
        yyjson_mut_val *cameras = collection(ctx, root, "cameras");
        yyjson_mut_obj_add_uint(doc, node, "camera", yyjson_mut_arr_size(cameras));
        yyjson_mut_val *camera = append_object(ctx, cameras);
        add_name(ctx, camera, object);
        const double aspect = c->aspect_width > 0 && c->aspect_height > 0
            ? (double)c->aspect_width / c->aspect_height : 4.0 / 3.0;
        const double near = isfinite(c->near_plane) && c->near_plane > 0 ? c->near_plane : 0.1;
        const bool perspective = (c->projection_type & 1u) != 0;
        const char *kind = perspective ? "perspective" : "orthographic";
        yyjson_mut_obj_add_str(doc, camera, "type", kind);
        yyjson_mut_val *params = yyjson_mut_obj_add_obj(doc, camera, kind);
        yyjson_mut_obj_add_real(doc, params, "znear", near);
        yyjson_mut_obj_add_real(doc, params, "zfar", isfinite(c->far_plane) && c->far_plane > near
                                ? c->far_plane : fmax(1000, 2 * near));
        if (perspective) {
            const double fov = c->fov > 0 && c->fov < 3.14159265 ? c->fov : 1.0;
            yyjson_mut_obj_add_real(doc, params, "aspectRatio", aspect);
            yyjson_mut_obj_add_real(doc, params, "yfov", 2 * atan(tan(fov / 2) / aspect));
        } else {
            const double half = isfinite(c->orthographic_zoom) && c->orthographic_zoom > 0
                ? 1.0 / c->orthographic_zoom : 1;
            yyjson_mut_obj_add_real(doc, params, "xmag", half);
            yyjson_mut_obj_add_real(doc, params, "ymag", half / aspect);
        }
    } else if (nmo_type_query_object_is_derived_from_class(ctx->types, object, NMO_CID_LIGHT)) {
        const nmo_light_state_t *s = nmo_type_query_object_get_ancestor_state_by_guid(
            ctx->types, object, CKPGUID_LIGHT);
        if (!s) return;
        const nmo_light_data_t *l = &s->light_data;
        const char *kind = l->type == VX_LIGHTDIREC ? "directional" :
                           l->type == VX_LIGHTSPOT ? "spot" : "point";
        const char *ext = "KHR_lights_punctual";
        yyjson_mut_val *extensions = yyjson_mut_obj_get(root, "extensions");
        if (!extensions) extensions = yyjson_mut_obj_add_obj(doc, root, "extensions");
        yyjson_mut_val *defs = yyjson_mut_obj_get(extensions, ext);
        if (!defs) {
            yyjson_mut_arr_add_str(doc, collection(ctx, root, "extensionsUsed"), ext);
            defs = yyjson_mut_obj_add_obj(doc, extensions, ext);
        }
        yyjson_mut_val *lights = collection(ctx, defs, "lights");
        yyjson_mut_val *ref = yyjson_mut_obj_add_obj(doc, yyjson_mut_obj_add_obj(doc, node, "extensions"), ext);
        yyjson_mut_obj_add_uint(doc, ref, "light", yyjson_mut_arr_size(lights));
        yyjson_mut_val *light = append_object(ctx, lights);
        add_name(ctx, light, object);
        yyjson_mut_obj_add_str(doc, light, "type", kind);
        float rgb[] = {l->diffuse.r, l->diffuse.g, l->diffuse.b};
        for (int i = 0; i < 3; i++) rgb[i] = fminf(1, fmaxf(0, rgb[i]));
        yyjson_mut_obj_add_val(doc, light, "color", yyjson_mut_arr_with_float(doc, rgb, 3));
        yyjson_mut_obj_add_real(doc, light, "intensity", isfinite(s->light_power) ? fmax(0, s->light_power) : 1);
        if (l->type != VX_LIGHTDIREC && isfinite(l->range) && l->range > 0)
            yyjson_mut_obj_add_real(doc, light, "range", l->range);
        if (l->type == VX_LIGHTSPOT) {
            yyjson_mut_val *spot = yyjson_mut_obj_add_obj(doc, light, "spot");
            double outer = fmin(1.57079632, fmax(0.0001, l->outer_spot_cone * 0.5));
            yyjson_mut_obj_add_real(doc, spot, "outerConeAngle", outer);
            yyjson_mut_obj_add_real(doc, spot, "innerConeAngle",
                                    fmin(outer - 0.00001, fmax(0, l->inner_spot_cone * 0.5)));
        }
    }
}

/* A glTF animation targets TRS properties. A matrix is forbidden on that node.
 * VxMath stores basis rows, so use their transpose to extract a glTF quaternion. */
static bool write_trs(gltf_ctx_t *ctx, yyjson_mut_val *node, const float *m)
{
    float r[3][3], scale[3], q[4];
    for (int i = 0; i < 3; i++) {
        const float *v = m + 4*i;
        scale[i] = hypotf(hypotf(v[0], v[1]), v[2]);
        if (!isfinite(scale[i]) || scale[i] <= 0) return false;
        for (int j = 0; j < 3; j++) r[j][i] = v[j] / scale[i];
    }
    for (int i = 0; i < 3; i++) {
        int j = (i + 1) % 3;
        if (fabsf(r[0][i]*r[0][j] + r[1][i]*r[1][j] + r[2][i]*r[2][j]) > 1e-4f) return false;
    }
    if (r[0][0]*(r[1][1]*r[2][2]-r[1][2]*r[2][1]) +
        r[1][0]*(r[2][1]*r[0][2]-r[2][2]*r[0][1]) +
        r[2][0]*(r[0][1]*r[1][2]-r[0][2]*r[1][1]) < 0) {
        scale[0] = -scale[0];
        for (int j = 0; j < 3; j++) r[j][0] = -r[j][0];
    }
    nmo_quaternion_from_rotation_rows((const float (*)[3])r, q);
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_obj_add_val(doc, node, "translation", yyjson_mut_arr_with_float(doc, m+12, 3));
    yyjson_mut_obj_add_val(doc, node, "scale", yyjson_mut_arr_with_float(doc, scale, 3));
    yyjson_mut_obj_add_val(doc, node, "rotation", yyjson_mut_arr_with_float(doc, q, 4));
    return true;
}

static void write_animations(gltf_ctx_t *ctx, yyjson_mut_val *root, yyjson_mut_val *nodes,
                             const entity_t *entities, size_t count)
{
    yyjson_mut_doc *doc = ctx->doc;
    for (size_t i = 0; i < nmo_object_repository_get_count(ctx->repo); ++i) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(ctx->repo, i);
        if (!obj || nmo_object_get_class_id(obj) != NMO_CID_OBJECTANIMATION) continue;
        const nmo_objectanimation_state_t *state = nmo_object_get_state(obj);
        if (!state || !state->controllers) continue;
        size_t target = 0;
        while (target < count && nmo_object_get_id(entities[target].object) != nmo_ref_runtime_id(&state->entity))
            ++target;
        if (target == count) continue;
        yyjson_mut_val *node = yyjson_mut_arr_get(nodes, target);
        yyjson_mut_val *channels = NULL, *samplers = NULL;
        unsigned written = 0;
        for (uint32_t j = 0; j < state->controller_count; j++) {
            const nmo_objanim_controller_t *c = &state->controllers[j];
            const unsigned bit = c->type == 0x637c4301u ? 1 : c->type == 0x49ed4002u ? 2 :
                                 c->type == 0x654a3a04u ? 4 : 0;
            const uint32_t dim = bit == 2 ? 4 : 3;
            const uint32_t n = c->key_count;
            if (!bit || (bit & written) || !n || !c->data ||
                (uint64_t)n * (dim+1) * sizeof(float) != c->data_size) continue;
            float *times = nmo_arena_alloc(ctx->arena, n * sizeof(float), sizeof(float));
            float *values = nmo_arena_alloc(ctx->arena, n * dim * sizeof(float), sizeof(float));
            if (!times || !values) { fail(ctx, NMO_ERR_NOMEM); return; }
            bool valid = true;
            for (uint32_t k = 0; k < n && valid; ++k) {
                float key[5];
                memcpy(key, (const uint8_t *)c->data + k*(dim+1)*sizeof(float), (dim+1)*sizeof(float));
                /* A standalone object animation has no frame rate. Use CKAnimation's default. */
                times[k] = key[0] / 30.0f;
                if (times[k] < 0 || (k && times[k] <= times[k-1])) valid = false;
                for (unsigned v = 0; v <= dim; v++) if (!isfinite(key[v])) valid = false;
                float *out = values + k*dim;
                memcpy(out, key+1, dim*sizeof(float));
                if (bit == 1) out[2] = -out[2];
                if (bit == 2) {
                    float norm = hypotf(hypotf(out[0], out[1]), hypotf(out[2], out[3]));
                    if (!isfinite(norm) || norm <= 0) { valid = false; break; }
                    /* Transpose VxMath's rotation, then reflect Z. */
                    out[2] = -out[2];
                    for (unsigned v = 0; v < dim; v++) out[v] /= norm;
                }
            }
            if (!valid) continue;
            if (!channels) {
                if (yyjson_mut_obj_get(node, "matrix")) {
                    if (!write_trs(ctx, node, entities[target].local)) break;
                    yyjson_mut_obj_remove_key(node, "matrix");
                }
                yyjson_mut_val *anim = append_object(ctx, collection(ctx, root, "animations"));
                add_name(ctx, anim, obj);
                channels = collection(ctx, anim, "channels");
                samplers = collection(ctx, anim, "samplers");
            }
            int32_t input = add_accessor(ctx, times, n*sizeof(float), 0, GLTF_FLOAT, false, n,
                                         "SCALAR", times, times+n-1, 1);
            int32_t output = add_accessor(ctx, values, n*dim*sizeof(float), 0, GLTF_FLOAT, false, n,
                                          dim == 4 ? "VEC4" : "VEC3", NULL, NULL, 0);
            yyjson_mut_val *channel = append_object(ctx, channels);
            yyjson_mut_obj_add_uint(doc, channel, "sampler", yyjson_mut_arr_size(samplers));
            yyjson_mut_val *dest = yyjson_mut_obj_add_obj(doc, channel, "target");
            yyjson_mut_obj_add_uint(doc, dest, "node", target);
            yyjson_mut_obj_add_str(doc, dest, "path", bit == 1 ? "translation" : bit == 2 ? "rotation" : "scale");
            yyjson_mut_val *sampler = append_object(ctx, samplers);
            yyjson_mut_obj_add_int(doc, sampler, "input", input);
            yyjson_mut_obj_add_int(doc, sampler, "output", output);
            written |= bit;
        }
    }
}

static void mesh_attribute(gltf_ctx_t *ctx, yyjson_mut_val *primitives, const char *prefix,
                           unsigned set, int32_t accessor)
{
    char key[40];
    snprintf(key, sizeof(key), "%s_%u", prefix, set);
    size_t i, max;
    yyjson_mut_val *p;
    yyjson_mut_arr_foreach(primitives, i, max, p) {
        if (!yyjson_mut_obj_add(yyjson_mut_obj_get(p, "attributes"),
                                yyjson_mut_strcpy(ctx->doc, key), yyjson_mut_int(ctx->doc, accessor)))
            fail(ctx, NMO_ERR_NOMEM);
    }
}

static void write_material_channels(gltf_ctx_t *ctx, yyjson_mut_val *mesh,
                                    yyjson_mut_val *primitives, const nmo_mesh_state_t *state)
{
    if (!state->material_channels || !state->material_channel_count) return;
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *extras = yyjson_mut_obj_add_obj(doc, mesh, "extras");
    yyjson_mut_val *channels = collection(ctx, extras, "virtoolsMaterialChannels");
    unsigned set = 0;
    for (uint32_t i = 0; i < state->material_channel_count; ++i) {
        const nmo_material_channel_t *c = &state->material_channels[i];
        yyjson_mut_val *channel = append_object(ctx, channels);
        int32_t material = export_material(ctx, nmo_ref_runtime_id(&c->material));
        if (material >= 0) yyjson_mut_obj_add_int(doc, channel, "material", material);
        yyjson_mut_obj_add_uint(doc, channel, "flags", c->flags);
        yyjson_mut_obj_add_uint(doc, channel, "sourceBlend", c->source_blend);
        yyjson_mut_obj_add_uint(doc, channel, "destBlend", c->dest_blend);
        if (c->uv_coords && c->uv_count == state->vertex_count) {
            int32_t uv = add_accessor(ctx, c->uv_coords, c->uv_count * sizeof(*c->uv_coords),
                                      GLTF_ARRAY_BUFFER, GLTF_FLOAT, false, c->uv_count, "VEC2", NULL, NULL, 0);
            mesh_attribute(ctx, primitives, "TEXCOORD", ++set, uv);
            yyjson_mut_obj_add_uint(doc, channel, "texCoord", set);
        }
    }
}

/* Each skinned instance owns its joint and weight attributes, even when the
 * source mesh is shared. Preserve all influences in successive sets of four. */
static void write_skin(gltf_ctx_t *ctx, yyjson_mut_val *root, yyjson_mut_val *node,
                       int32_t mesh, const nmo_3dentity_skin_t *s, const entity_t *entities, size_t count)
{
    if (!s || !s->bones || !s->vertices || !s->bone_count || s->bone_count > 65536) return;
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *primitives = yyjson_mut_obj_get(yyjson_mut_arr_get(ctx->meshes, mesh), "primitives");
    yyjson_mut_val *attrs = yyjson_mut_obj_get(yyjson_mut_arr_get(primitives, 0), "attributes");
    uint64_t pos = yyjson_mut_get_uint(yyjson_mut_obj_get(attrs, "POSITION"));
    if (s->vertex_count != yyjson_mut_get_uint(yyjson_mut_obj_get(yyjson_mut_arr_get(ctx->accessors, pos), "count")))
        return;
    yyjson_mut_val *joints = yyjson_mut_arr(doc);
    float *matrices = nmo_arena_alloc(ctx->arena, s->bone_count * 16 * sizeof(float), sizeof(float));
    if (!matrices || !joints) { fail(ctx, NMO_ERR_NOMEM); return; }
    for (uint32_t b = 0; b < s->bone_count; b++) {
        nmo_object_id_t id = nmo_ref_runtime_id(&s->bones[b].bone);
        size_t j = 0;
        while (j < count && nmo_object_get_id(entities[j].object) != id) ++j;
        if (j == count) return;
        yyjson_mut_arr_add_uint(doc, joints, j);
        float *m = matrices + b*16;
        mat4_multiply((const float *)&s->bones[b].inverse_bind_matrix,
                      (const float *)&s->object_init_matrix, m);
        if (!mat4_is_finite(m)) return;
        mat4_flip_z(m);
    }
    uint32_t max = 0;
    const size_t n = s->vertex_count;
    float *sums = nmo_arena_alloc(ctx->arena, n*sizeof(float), sizeof(float));
    uint16_t *ids = nmo_arena_alloc(ctx->arena, n*4*sizeof(uint16_t), sizeof(uint16_t));
    float *weights = nmo_arena_alloc(ctx->arena, n*4*sizeof(float), sizeof(float));
    if (!sums || !ids || !weights) { fail(ctx, NMO_ERR_NOMEM); return; }
    for (size_t i = 0; i < n; ++i) {
        const nmo_3dentity_skin_vertex_t *v = &s->vertices[i];
        if (!v->bone_indices || !v->bone_weights || v->bone_count > s->bone_count) return;
        sums[i] = 0;
        for (uint32_t k = 0; k < v->bone_count; ++k) {
            if (v->bone_indices[k] >= s->bone_count || v->bone_weights[k] < 0) return;
            sums[i] += v->bone_weights[k];
        }
        if (!isfinite(sums[i]) || sums[i] <= 0) return;
        if (v->bone_count > max) max = v->bone_count;
    }
    for (uint32_t start = 0; start < max; start += 4) {
        for (size_t i = 0; i < n; ++i) {
            const nmo_3dentity_skin_vertex_t *v = &s->vertices[i];
            for (uint32_t k = 0; k < 4; ++k) {
                const uint32_t j = start + k;
                ids[4*i+k] = j < v->bone_count ? (uint16_t)v->bone_indices[j] : 0;
                weights[4*i+k] = j < v->bone_count ? v->bone_weights[j] / sums[i] : 0;
            }
        }
        mesh_attribute(ctx, primitives, "JOINTS", start/4,
            add_accessor(ctx, ids, n*4*sizeof(uint16_t), GLTF_ARRAY_BUFFER, GLTF_UNSIGNED_SHORT,
                         false, n, "VEC4", NULL, NULL, 0));
        mesh_attribute(ctx, primitives, "WEIGHTS", start/4,
            add_accessor(ctx, weights, n*4*sizeof(float), GLTF_ARRAY_BUFFER, GLTF_FLOAT,
                         false, n, "VEC4", NULL, NULL, 0));
    }
    yyjson_mut_val *skins = collection(ctx, root, "skins");
    yyjson_mut_obj_add_uint(doc, node, "skin", yyjson_mut_arr_size(skins));
    yyjson_mut_val *skin = append_object(ctx, skins);
    yyjson_mut_obj_add_val(doc, skin, "joints", joints);
    yyjson_mut_obj_add_int(doc, skin, "inverseBindMatrices", add_accessor(ctx, matrices,
        s->bone_count*16*sizeof(float), 0, GLTF_FLOAT, false, s->bone_count, "MAT4", NULL, NULL, 0));
}


static bool face_is_valid(const nmo_mesh_state_t *state, uint32_t face)
{
    if (!state->face_vertex_indices) return false;
    const uint16_t *v = &state->face_vertex_indices[(size_t)face * 3u];
    return v[0] < state->vertex_count && v[1] < state->vertex_count && v[2] < state->vertex_count;
}

static int32_t write_mesh(gltf_ctx_t *ctx, nmo_object_t *object, const nmo_mesh_state_t *state)
{
    const uint32_t vertex_count = state->vertex_count;
    const size_t floats3 = (size_t)vertex_count * 3u;

    /* Positions and normals, Z negated */
    float *positions = (float *)nmo_arena_alloc(ctx->arena, floats3 * sizeof(float), sizeof(float));
    float *normals = (float *)nmo_arena_alloc(ctx->arena, floats3 * sizeof(float), sizeof(float));
    float *uvs = (float *)nmo_arena_alloc(ctx->arena, (size_t)vertex_count * 2u * sizeof(float), sizeof(float));
    nmo_vector_t *built = nmo_mesh_normals_are_derived(state)
        ? (nmo_vector_t *)nmo_arena_alloc(ctx->arena, (size_t)vertex_count * sizeof(nmo_vector_t),
                                          sizeof(float))
        : NULL;
    if (positions == NULL || normals == NULL || uvs == NULL ||
        (built == NULL && nmo_mesh_normals_are_derived(state))) {
        fail(ctx, NMO_ERR_NOMEM);
        return -1;
    }
    if (built != NULL && nmo_mesh_build_vertex_normals(state, built) != NMO_OK) built = NULL;
    float min[3] = {INFINITY, INFINITY, INFINITY};
    float max[3] = {-INFINITY, -INFINITY, -INFINITY};
    for (uint32_t i = 0; i < vertex_count; ++i) {
        const nmo_vertex_t *v = &state->vertices[i];
        const float p[3] = {v->position.x, v->position.y, -v->position.z};
        nmo_vector_t n = built != NULL ? built[i] : v->normal;
        float length = sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
        if (!(length > 1e-12f) || !isfinite(length)) {
            n = (nmo_vector_t){0.0f, 1.0f, 0.0f};
            length = 1.0f;
        }
        for (int k = 0; k < 3; ++k) {
            const float value = isfinite(p[k]) ? p[k] : 0.0f;
            positions[i * 3u + (uint32_t)k] = value;
            if (value < min[k]) min[k] = value;
            if (value > max[k]) max[k] = value;
        }
        normals[i * 3u + 0u] = n.x / length;
        normals[i * 3u + 1u] = n.y / length;
        normals[i * 3u + 2u] = -n.z / length;
        uvs[i * 2u + 0u] = isfinite(v->uv.x) ? v->uv.x : 0.0f;
        uvs[i * 2u + 1u] = isfinite(v->uv.y) ? v->uv.y : 0.0f;
    }

    /* Faces by material group; faces past the groups have no material */
    const uint32_t groups = state->material_groups != NULL ? state->material_group_count : 0u;
    size_t *counts = (size_t *)nmo_arena_alloc(ctx->arena, ((size_t)groups + 1u) * sizeof(size_t),
                                               sizeof(size_t));
    if (counts == NULL) {
        fail(ctx, NMO_ERR_NOMEM);
        return -1;
    }
    memset(counts, 0, ((size_t)groups + 1u) * sizeof(size_t));
    size_t triangles = 0;
    for (uint32_t f = 0; f < state->face_count; ++f) {
        if (!face_is_valid(state, f)) continue;
        const uint32_t group = state->faces != NULL ? state->faces[f].material_group_idx : groups;
        counts[group < groups ? group : groups]++;
        triangles++;
    }
    size_t lines = 0;
    if (state->line_indices) {
        for (size_t i = 0; i < state->line_count; ++i)
            if (state->line_indices[2*i] < vertex_count && state->line_indices[2*i+1] < vertex_count) ++lines;
    }
    if (!triangles && !lines) return -1;

    const int32_t position = add_accessor(ctx, positions, floats3 * sizeof(float), GLTF_ARRAY_BUFFER,
                                          GLTF_FLOAT, false, vertex_count, "VEC3", min, max, 3);
    const int32_t normal = add_accessor(ctx, normals, floats3 * sizeof(float), GLTF_ARRAY_BUFFER,
                                        GLTF_FLOAT, false, vertex_count, "VEC3", NULL, NULL, 0);
    const int32_t uv = add_accessor(ctx, uvs, (size_t)vertex_count * 2u * sizeof(float),
                                    GLTF_ARRAY_BUFFER, GLTF_FLOAT, false, vertex_count, "VEC2",
                                    NULL, NULL, 0);
    int32_t color = -1;
    if ((state->flags & VXMESH_PRELITMODE) != 0u && state->vertex_colors != NULL) {
        uint8_t *rgba = (uint8_t *)nmo_arena_alloc(ctx->arena, (size_t)vertex_count * 4u, 4u);
        if (rgba == NULL) {
            fail(ctx, NMO_ERR_NOMEM);
            return -1;
        }
        for (uint32_t i = 0; i < vertex_count; ++i) {
            const uint32_t argb = state->vertex_colors[i];
            rgba[i * 4u + 0u] = (uint8_t)(argb >> 16);
            rgba[i * 4u + 1u] = (uint8_t)(argb >> 8);
            rgba[i * 4u + 2u] = (uint8_t)argb;
            rgba[i * 4u + 3u] = (uint8_t)(argb >> 24);
        }
        color = add_accessor(ctx, rgba, (size_t)vertex_count * 4u, GLTF_ARRAY_BUFFER,
                             GLTF_UNSIGNED_BYTE, true, vertex_count, "VEC4", NULL, NULL, 0);
    }
    if (ctx->error != NMO_OK) return -1;

    yyjson_mut_val *json = yyjson_mut_obj(ctx->doc);
    if (json == NULL) {
        fail(ctx, NMO_ERR_NOMEM);
        return -1;
    }
    add_name(ctx, json, object);
    yyjson_mut_val *primitives = yyjson_mut_obj_add_arr(ctx->doc, json, "primitives");
    uint16_t *indices = (uint16_t *)nmo_arena_alloc(ctx->arena, (triangles * 3u > lines * 2u ? triangles * 3u : lines * 2u) * sizeof(uint16_t),
                                                    sizeof(uint16_t));
    if (primitives == NULL || indices == NULL) {
        fail(ctx, NMO_ERR_NOMEM);
        return -1;
    }
    for (uint32_t group = 0; group <= groups; ++group) {
        if (counts[group] == 0) continue;
        size_t n = 0;
        for (uint32_t f = 0; f < state->face_count; ++f) {
            if (!face_is_valid(state, f)) continue;
            const uint32_t face_group = state->faces != NULL ? state->faces[f].material_group_idx : groups;
            if ((face_group < groups ? face_group : groups) != group) continue;
            const uint16_t *v = &state->face_vertex_indices[(size_t)f * 3u];
            /* Reversed winding for the right-handed frame */
            indices[n++] = v[0];
            indices[n++] = v[2];
            indices[n++] = v[1];
        }
        const int32_t accessor = add_accessor(ctx, indices, n * sizeof(uint16_t),
                                              GLTF_ELEMENT_ARRAY_BUFFER, GLTF_UNSIGNED_SHORT, false,
                                              n, "SCALAR", NULL, NULL, 0);
        const int32_t material = group < groups
            ? export_material(ctx, nmo_ref_runtime_id(&state->material_groups[group].material))
            : -1;
        if (ctx->error != NMO_OK) return -1;
        yyjson_mut_val *primitive = yyjson_mut_obj(ctx->doc);
        yyjson_mut_val *attributes = primitive != NULL
            ? yyjson_mut_obj_add_obj(ctx->doc, primitive, "attributes") : NULL;
        if (attributes == NULL || !yyjson_mut_arr_append(primitives, primitive)) {
            fail(ctx, NMO_ERR_NOMEM);
            return -1;
        }
        yyjson_mut_obj_add_int(ctx->doc, attributes, "POSITION", position);
        yyjson_mut_obj_add_int(ctx->doc, attributes, "NORMAL", normal);
        yyjson_mut_obj_add_int(ctx->doc, attributes, "TEXCOORD_0", uv);
        if (color >= 0) yyjson_mut_obj_add_int(ctx->doc, attributes, "COLOR_0", color);
        yyjson_mut_obj_add_int(ctx->doc, primitive, "indices", accessor);
        if (material >= 0) yyjson_mut_obj_add_int(ctx->doc, primitive, "material", material);
        ctx->stats.primitives++;
    }
    if (lines) {
        size_t n = 0;
        for (size_t i = 0; i < state->line_count; ++i) {
            const uint16_t *v = state->line_indices + 2*i;
            if (v[0] >= vertex_count || v[1] >= vertex_count) continue;
            indices[n++] = v[0];
            indices[n++] = v[1];
        }
        int32_t accessor = add_accessor(ctx, indices, n*sizeof(uint16_t), GLTF_ELEMENT_ARRAY_BUFFER,
                                        GLTF_UNSIGNED_SHORT, false, n, "SCALAR", NULL, NULL, 0);
        yyjson_mut_val *primitive = append_object(ctx, primitives);
        yyjson_mut_val *attrs = yyjson_mut_obj_add_obj(ctx->doc, primitive, "attributes");
        yyjson_mut_obj_add_int(ctx->doc, attrs, "POSITION", position);
        yyjson_mut_obj_add_int(ctx->doc, attrs, "TEXCOORD_0", uv);
        if (color >= 0) yyjson_mut_obj_add_int(ctx->doc, attrs, "COLOR_0", color);
        yyjson_mut_obj_add_int(ctx->doc, primitive, "indices", accessor);
        yyjson_mut_obj_add_int(ctx->doc, primitive, "mode", 1);
        ctx->stats.primitives++;
    }
    write_material_channels(ctx, json, primitives, state);
    if (!yyjson_mut_arr_append(ctx->meshes, json)) {
        fail(ctx, NMO_ERR_NOMEM);
        return -1;
    }
    ctx->stats.meshes++;
    ctx->stats.vertices += vertex_count;
    ctx->stats.triangles += triangles;
    return (int32_t)yyjson_mut_arr_size(ctx->meshes) - 1;
}

/* The glTF mesh of a CKMesh, written once; -1 when it draws nothing */
static int32_t export_mesh(gltf_ctx_t *ctx, nmo_object_id_t mesh_id, bool skinned)
{
    if (mesh_id == NMO_OBJECT_ID_NONE) return -1;
    const int32_t known = skinned ? INT32_MIN : id_map_get(&ctx->mesh_map, mesh_id);
    if (known != INT32_MIN) return known;

    int32_t index = -1;
    nmo_object_t *object = nmo_object_repository_find_by_id(ctx->repo, mesh_id);
    const nmo_mesh_state_t *state = object != NULL &&
        nmo_type_query_object_is_derived_from_class(ctx->types, object, NMO_CID_MESH)
            ? (const nmo_mesh_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(
                  ctx->types, object, CKPGUID_MESH)
            : NULL;
    if (state != NULL && state->vertex_count > 0 && state->vertices != NULL &&
        ((state->face_count && state->face_vertex_indices) || (state->line_count && state->line_indices))) {
        index = write_mesh(ctx, object, state);
    }
    if (!skinned && !id_map_put(&ctx->mesh_map, mesh_id, index)) fail(ctx, NMO_ERR_NOMEM);
    return index;
}

/* ---------------------------------------------------------------------------
 * Entities
 * --------------------------------------------------------------------------- */

static int compare_ids(const void *a, const void *b)
{
    const nmo_object_id_t x = ((const id_index_t *)a)->id;
    const nmo_object_id_t y = ((const id_index_t *)b)->id;
    return x < y ? -1 : (x > y ? 1 : 0);
}

static int32_t node_of(const id_index_t *sorted, size_t count, nmo_object_id_t id)
{
    const id_index_t key = {id, 0};
    const id_index_t *found = (const id_index_t *)bsearch(&key, sorted, count, sizeof(key), compare_ids);
    return found != NULL ? found->index : -1;
}

/* The entities, each under its parent (a parent chain that loops is cut) */
static nmo_status_t collect_entities(gltf_ctx_t *ctx, entity_t **out_entities, size_t *out_count)
{
    const size_t total = nmo_object_repository_get_count(ctx->repo);
    entity_t *entities = total > 0 ? (entity_t *)calloc(total, sizeof(entity_t)) : NULL;
    id_index_t *sorted = total > 0 ? (id_index_t *)calloc(total, sizeof(id_index_t)) : NULL;
    if (total > 0 && (entities == NULL || sorted == NULL)) {
        free(entities);
        free(sorted);
        return NMO_ERR_NOMEM;
    }
    size_t count = 0;
    for (size_t i = 0; i < total; ++i) {
        nmo_object_t *object = nmo_object_repository_get_by_index(ctx->repo, i);
        if (object == NULL ||
            !nmo_type_query_object_is_derived_from_class(ctx->types, object, NMO_CID_3DENTITY)) {
            continue;
        }
        const nmo_3dentity_state_t *state = (const nmo_3dentity_state_t *)
            nmo_type_query_object_get_ancestor_state_by_guid(ctx->types, object, CKPGUID_3DENTITY);
        if (state == NULL) continue;
        entities[count] = (entity_t){object, state, -1, {0}};
        sorted[count] = (id_index_t){nmo_object_get_id(object), (int32_t)count};
        count++;
    }
    qsort(sorted, count, sizeof(id_index_t), compare_ids);
    for (size_t i = 0; i < count; ++i) {
        const int32_t parent = node_of(sorted, count, nmo_ref_runtime_id(&entities[i].state->parent));
        entities[i].parent = parent != (int32_t)i ? parent : -1;
    }
    free(sorted);
    for (size_t i = 0; i < count; ++i) {
        size_t steps = 0;
        for (int32_t at = entities[i].parent; at >= 0; at = entities[at].parent) {
            if (++steps > count) {
                entities[i].parent = -1;
                break;
            }
        }
    }

    /* Each matrix relative to its parent's world matrix */
    static const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (size_t i = 0; i < count; ++i) {
        entity_t *e = &entities[i];
        const float *world = mat4_is_finite(e->state->world_matrix) ? e->state->world_matrix : identity;
        memcpy(e->local, world, sizeof(e->local));
        if (e->parent >= 0) {
            const float *parent_world = entities[e->parent].state->world_matrix;
            float inverse[16];
            if (mat4_is_finite(parent_world) && mat4_inverse(parent_world, inverse)) {
                mat4_multiply(inverse, world, e->local);
            } else {
                e->parent = -1;
            }
        }
        mat4_flip_z(e->local);
    }
    *out_entities = entities;
    *out_count = count;
    return NMO_OK;
}

static nmo_status_t write_nodes(gltf_ctx_t *ctx, yyjson_mut_val *root,
                                const entity_t *entities, size_t count)
{
    yyjson_mut_val *nodes = yyjson_mut_arr(ctx->doc);
    yyjson_mut_val *roots = yyjson_mut_arr(ctx->doc);
    if (nodes == NULL || roots == NULL) return NMO_ERR_NOMEM;
    for (size_t i = 0; i < count; ++i) {
        const entity_t *e = &entities[i];
        yyjson_mut_val *node = yyjson_mut_obj(ctx->doc);
        if (node == NULL || !yyjson_mut_arr_append(nodes, node)) return NMO_ERR_NOMEM;
        add_name(ctx, node, e->object);
        if (!mat4_is_identity(e->local)) {
            yyjson_mut_val *matrix = yyjson_mut_obj_add_arr(ctx->doc, node, "matrix");
            for (int k = 0; matrix != NULL && k < 16; ++k) {
                yyjson_mut_arr_add_real(ctx->doc, matrix, e->local[k]);
            }
        }
        yyjson_mut_val *children = NULL;
        for (size_t c = 0; c < count; ++c) {
            if (entities[c].parent != (int32_t)i) continue;
            if (children == NULL) children = yyjson_mut_obj_add_arr(ctx->doc, node, "children");
            if (children == NULL) return NMO_ERR_NOMEM;
            yyjson_mut_arr_add_uint(ctx->doc, children, c);
        }
        write_camera_light(ctx, root, node, e->object);
        const int32_t mesh = export_mesh(ctx, nmo_ref_runtime_id(&e->state->current_mesh), e->state->skin != NULL);
        if (mesh >= 0) write_skin(ctx, root, node, mesh, e->state->skin, entities, count);
        if (ctx->error != NMO_OK) return ctx->error;
        if (mesh >= 0) yyjson_mut_obj_add_int(ctx->doc, node, "mesh", mesh);
        if (e->parent < 0) yyjson_mut_arr_add_uint(ctx->doc, roots, i);
    }
    write_animations(ctx, root, nodes, entities, count);
    if (ctx->error != NMO_OK) return ctx->error;
    ctx->stats.nodes = count;

    yyjson_mut_obj_add_uint(ctx->doc, root, "scene", 0);
    yyjson_mut_val *scenes = yyjson_mut_obj_add_arr(ctx->doc, root, "scenes");
    yyjson_mut_val *scene = yyjson_mut_obj(ctx->doc);
    if (scenes == NULL || scene == NULL || !yyjson_mut_arr_append(scenes, scene)) return NMO_ERR_NOMEM;
    if (yyjson_mut_arr_size(roots) > 0) yyjson_mut_obj_add_val(ctx->doc, scene, "nodes", roots);
    if (count > 0) yyjson_mut_obj_add_val(ctx->doc, root, "nodes", nodes);
    return NMO_OK;
}

/* ---------------------------------------------------------------------------
 * The file
 * --------------------------------------------------------------------------- */

static void put_u32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
}

static nmo_status_t write_glb(const char *path, const char *json, size_t json_size,
                              const uint8_t *bin, size_t bin_size)
{
    const size_t json_padded = (json_size + 3u) & ~(size_t)3u;
    const size_t bin_padded = (bin_size + 3u) & ~(size_t)3u;
    const size_t total = 12u + 8u + json_padded + (bin_size > 0 ? 8u + bin_padded : 0u);
    if (json_padded < json_size || total > UINT32_MAX) return NMO_ERR_INVALID_ARGUMENT;

    nmo_txn_desc_t desc = {path, NMO_TXN_NONE, NULL};
    nmo_txn_handle_t *txn = nmo_txn_open(&desc);
    if (txn == NULL) return NMO_ERR_CANT_OPEN_FILE;
    uint8_t header[20];
    put_u32(header, GLB_MAGIC);
    put_u32(header + 4, 2u);
    put_u32(header + 8, (uint32_t)total);
    put_u32(header + 12, (uint32_t)json_padded);
    put_u32(header + 16, GLB_CHUNK_JSON);
    static const uint8_t spaces[3] = {' ', ' ', ' '};
    static const uint8_t zeros[3] = {0, 0, 0};
    nmo_status_t status = nmo_txn_write(txn, header, sizeof(header));
    if (status == NMO_OK) status = nmo_txn_write(txn, json, json_size);
    if (status == NMO_OK && json_padded > json_size) {
        status = nmo_txn_write(txn, spaces, json_padded - json_size);
    }
    if (status == NMO_OK && bin_size > 0) {
        uint8_t chunk[8];
        put_u32(chunk, (uint32_t)bin_padded);
        put_u32(chunk + 4, GLB_CHUNK_BIN);
        status = nmo_txn_write(txn, chunk, sizeof(chunk));
        if (status == NMO_OK) status = nmo_txn_write(txn, bin, bin_size);
        if (status == NMO_OK && bin_padded > bin_size) {
            status = nmo_txn_write(txn, zeros, bin_padded - bin_size);
        }
    }
    if (status == NMO_OK) {
        status = nmo_txn_commit(txn);
    } else {
        nmo_txn_rollback(txn);
    }
    nmo_txn_close(txn);
    return status;
}

nmo_gltf_export_options_t nmo_gltf_export_options_default(void)
{
    nmo_gltf_export_options_t options;
    memset(&options, 0, sizeof(options));
    options.embed_textures = true;
    options.apply_color_key = true;
    return options;
}

/* Puts arr under key in root when it holds anything */
static void add_if_any(gltf_ctx_t *ctx, yyjson_mut_val *root, const char *key, yyjson_mut_val *arr)
{
    if (yyjson_mut_arr_size(arr) > 0) yyjson_mut_obj_add_val(ctx->doc, root, key, arr);
}

nmo_status_t nmo_export_gltf(
    nmo_object_repository_t *repo,
    const nmo_type_registry_t *types,
    const char *path,
    const nmo_gltf_export_options_t *options,
    nmo_gltf_export_stats_t *out_stats)
{
    if (out_stats != NULL) memset(out_stats, 0, sizeof(*out_stats));
    if (repo == NULL || types == NULL || path == NULL) return NMO_ERR_INVALID_ARGUMENT;

    gltf_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.repo = repo;
    ctx.types = types;
    ctx.options = options != NULL ? *options : nmo_gltf_export_options_default();
    ctx.arena = nmo_arena_create(NULL, 1u << 16);
    ctx.doc = yyjson_mut_doc_new(NULL);
    yyjson_mut_val *root = ctx.doc != NULL ? yyjson_mut_obj(ctx.doc) : NULL;
    entity_t *entities = NULL;
    size_t entity_count = 0;
    char *json = NULL;
    size_t json_size = 0;
    nmo_status_t status = NMO_OK;
    if (ctx.arena == NULL || root == NULL) {
        status = NMO_ERR_NOMEM;
        goto done;
    }
    yyjson_mut_doc_set_root(ctx.doc, root);
    yyjson_mut_val *asset = yyjson_mut_obj_add_obj(ctx.doc, root, "asset");
    if (asset == NULL) {
        status = NMO_ERR_NOMEM;
        goto done;
    }
    yyjson_mut_obj_add_str(ctx.doc, asset, "version", "2.0");
    yyjson_mut_obj_add_str(ctx.doc, asset, "generator", "libnmo");
    ctx.meshes = yyjson_mut_arr(ctx.doc);
    ctx.materials = yyjson_mut_arr(ctx.doc);
    ctx.textures = yyjson_mut_arr(ctx.doc);
    ctx.samplers = yyjson_mut_arr(ctx.doc);
    ctx.images = yyjson_mut_arr(ctx.doc);
    ctx.accessors = yyjson_mut_arr(ctx.doc);
    ctx.buffer_views = yyjson_mut_arr(ctx.doc);
    if (ctx.meshes == NULL || ctx.materials == NULL || ctx.textures == NULL ||
        ctx.samplers == NULL || ctx.images == NULL || ctx.accessors == NULL ||
        ctx.buffer_views == NULL) {
        status = NMO_ERR_NOMEM;
        goto done;
    }

    status = collect_entities(&ctx, &entities, &entity_count);
    if (status == NMO_OK) status = write_nodes(&ctx, root, entities, entity_count);
    if (status == NMO_OK) status = ctx.error;
    if (status != NMO_OK) goto done;

    add_if_any(&ctx, root, "meshes", ctx.meshes);
    add_if_any(&ctx, root, "materials", ctx.materials);
    add_if_any(&ctx, root, "textures", ctx.textures);
    add_if_any(&ctx, root, "images", ctx.images);
    add_if_any(&ctx, root, "samplers", ctx.samplers);
    add_if_any(&ctx, root, "accessors", ctx.accessors);
    add_if_any(&ctx, root, "bufferViews", ctx.buffer_views);
    if (ctx.bin_size > 0) {
        yyjson_mut_val *buffers = yyjson_mut_obj_add_arr(ctx.doc, root, "buffers");
        yyjson_mut_val *buffer = yyjson_mut_obj(ctx.doc);
        if (buffers == NULL || buffer == NULL || !yyjson_mut_arr_append(buffers, buffer)) {
            status = NMO_ERR_NOMEM;
            goto done;
        }
        yyjson_mut_obj_add_uint(ctx.doc, buffer, "byteLength", ctx.bin_size);
    }

    json = yyjson_mut_write(ctx.doc, 0, &json_size);
    if (json == NULL) {
        status = NMO_ERR_NOMEM;
        goto done;
    }
    status = write_glb(path, json, json_size, ctx.bin, ctx.bin_size);
    if (status == NMO_OK && out_stats != NULL) *out_stats = ctx.stats;

done:
    free(json);
    free(entities);
    free(ctx.bin);
    free(ctx.mesh_map.items);
    free(ctx.material_map.items);
    free(ctx.image_map.items);
    free(ctx.sampler_keys);
    free(ctx.texture_keys);
    if (ctx.doc != NULL) yyjson_mut_doc_free(ctx.doc);
    nmo_arena_destroy(ctx.arena);
    return status;
}

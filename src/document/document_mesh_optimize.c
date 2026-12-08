/**
 * @file document_mesh_optimize.c
 * @brief Deterministic, semantics-preserving CKMesh and document mesh optimization.
 */

#include "object/nmo_mesh_optimize.h"

#include "core/nmo_arena.h"
#include "core/nmo_utils.h"
#include "document/nmo_document_edit.h"
#include "document_edit_internal.h"
#include "document_edit_journal_internal.h"
#include "document_internal.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_object_refs.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_ref.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_system.h"

#include <limits.h>
#include <math.h>
#include <stdalign.h>
#include <stdlib.h>
#include <string.h>

#define FORSYTH_CACHE_SIZE 32u
#define FORSYTH_VALENCE_LUT_SIZE 64u
#define FORSYTH_SEED_WINDOW 64u
#define DEFAULT_VERTEX_COLOR 0xFFFFFFFFu
#define DEFAULT_VERTEX_SPECULAR 0xFF000000u

static inline float opt_canon_f32(float v)
{
    return (v == 0.0f) ? 0.0f : v;
}

static inline uint32_t opt_f32_bits(float v)
{
    float c = opt_canon_f32(v);
    uint32_t bits = 0u;
    memcpy(&bits, &c, sizeof(bits));
    return bits;
}

static inline uint32_t opt_raw_f32_bits(float v)
{
    uint32_t bits = 0u;
    memcpy(&bits, &v, sizeof(bits));
    return bits;
}

static inline uint64_t opt_fnv_u32(uint64_t h, uint32_t v)
{
    h ^= (uint64_t)v;
    return h * 1099511628211ULL;
}

static inline uint64_t opt_fnv_f32(uint64_t h, float v)
{
    return opt_fnv_u32(h, opt_f32_bits(v));
}

static inline bool opt_refs_equal(const nmo_ref_t *a, const nmo_ref_t *b)
{
    if (a->state != b->state) {
        return false;
    }
    if (a->state == NMO_REF_NONE) {
        return true;
    }
    if (a->state == NMO_REF_RESOLVED) {
        return a->id == b->id;
    }
    return a->raw_id == b->raw_id;
}

static inline uint64_t opt_fnv_ref(uint64_t h, const nmo_ref_t *r)
{
    h = opt_fnv_u32(h, (uint32_t)r->state);
    if (r->state == NMO_REF_RESOLVED) {
        h = opt_fnv_u32(h, (uint32_t)r->id);
    } else if (r->state != NMO_REF_NONE) {
        h = opt_fnv_u32(h, (uint32_t)r->raw_id);
    }
    return h;
}

static uint32_t opt_count_material_switches(const nmo_face_t *faces, uint32_t face_count)
{
    if (faces == NULL || face_count <= 1u) {
        return 0u;
    }
    uint32_t switches = 0u;
    uint32_t prev = faces[0].material_group_idx;
    for (uint32_t f = 1u; f < face_count; ++f) {
        uint32_t cur = faces[f].material_group_idx;
        if (cur != prev) {
            switches++;
            prev = cur;
        }
    }
    return switches;
}

static size_t opt_next_pow2(size_t n)
{
    size_t cap = 64u;
    while (cap < n && cap <= SIZE_MAX / 2u) {
        cap <<= 1u;
    }
    return cap;
}

static bool opt_normals_all_zero(const nmo_vertex_t *verts, uint32_t count)
{
    for (uint32_t i = 0u; i < count; ++i) {
        if (verts[i].normal.x != 0.0f ||
            verts[i].normal.y != 0.0f ||
            verts[i].normal.z != 0.0f) {
            return false;
        }
    }
    return true;
}

uint64_t nmo_mesh_content_hash(const nmo_mesh_state_t *state)
{
    uint64_t h = 1469598103934665603ULL;
    if (state == NULL) {
        return h;
    }
    h = opt_fnv_u32(h, state->flags);
    h = opt_fnv_u32(h, state->vertex_count);
    h = opt_fnv_u32(h, state->face_count);
    h = opt_fnv_u32(h, state->line_count);
    h = opt_fnv_u32(h, state->material_group_count);
    h = opt_fnv_u32(h, state->material_channel_count);
    h = opt_fnv_u32(h, state->vertex_weight_count);
    h = opt_fnv_u32(h, (uint32_t)(state->zero_normals_stored ? 1u : 0u));
    h = opt_fnv_u32(h, (uint32_t)state->has_material_groups);
    h = opt_fnv_u32(h, (uint32_t)state->has_material_channels);
    h = opt_fnv_u32(h, (uint32_t)(state->has_progressive_mesh ? 1u : 0u));

    if (state->vertices != NULL) {
        for (uint32_t i = 0u; i < state->vertex_count; ++i) {
            const nmo_vertex_t *v = &state->vertices[i];
            h = opt_fnv_f32(h, v->position.x);
            h = opt_fnv_f32(h, v->position.y);
            h = opt_fnv_f32(h, v->position.z);
            h = opt_fnv_f32(h, v->normal.x);
            h = opt_fnv_f32(h, v->normal.y);
            h = opt_fnv_f32(h, v->normal.z);
            h = opt_fnv_f32(h, v->uv.x);
            h = opt_fnv_f32(h, v->uv.y);
        }
    }
    if (state->vertex_colors != NULL) {
        for (uint32_t i = 0u; i < state->vertex_count; ++i) {
            h = opt_fnv_u32(h, state->vertex_colors[i]);
        }
    }
    if (state->vertex_specular != NULL) {
        for (uint32_t i = 0u; i < state->vertex_count; ++i) {
            h = opt_fnv_u32(h, state->vertex_specular[i]);
        }
    }
    if (state->vertex_weights != NULL) {
        uint32_t wc = state->vertex_weight_count > 0u ? state->vertex_weight_count : state->vertex_count;
        for (uint32_t i = 0u; i < wc; ++i) {
            h = opt_fnv_f32(h, state->vertex_weights[i]);
        }
    }
    if (state->faces != NULL && state->face_vertex_indices != NULL) {
        for (uint32_t f = 0u; f < state->face_count; ++f) {
            uint32_t i0 = state->face_vertex_indices[f * 3u + 0u];
            uint32_t i1 = state->face_vertex_indices[f * 3u + 1u];
            uint32_t i2 = state->face_vertex_indices[f * 3u + 2u];
            h = opt_fnv_u32(h, i0 | (i1 << 16));
            h = opt_fnv_u32(h, i2 | ((state->faces[f].material_group_idx & 0xFFFFu) << 16));
            h = opt_fnv_u32(h, (uint32_t)state->faces[f].channel_mask);
        }
    }
    if (state->line_indices != NULL) {
        for (uint32_t l = 0u; l < state->line_count; ++l) {
            uint32_t i0 = state->line_indices[l * 2u + 0u];
            uint32_t i1 = state->line_indices[l * 2u + 1u];
            h = opt_fnv_u32(h, i0 | (i1 << 16));
        }
    }
    if (state->material_groups != NULL) {
        for (uint32_t g = 0u; g < state->material_group_count; ++g) {
            h = opt_fnv_ref(h, &state->material_groups[g].material);
            h = opt_fnv_u32(h, (uint32_t)state->material_groups[g].padding);
        }
    }
    if (state->material_channels != NULL) {
        for (uint32_t c = 0u; c < state->material_channel_count; ++c) {
            const nmo_material_channel_t *ch = &state->material_channels[c];
            h = opt_fnv_ref(h, &ch->material);
            h = opt_fnv_u32(h, ch->flags);
            h = opt_fnv_u32(h, ch->source_blend);
            h = opt_fnv_u32(h, ch->dest_blend);
            uint32_t uc = ch->uv_coords != NULL ? ch->uv_count : 0u;
            h = opt_fnv_u32(h, uc);
            for (uint32_t i = 0u; i < uc; ++i) {
                h = opt_fnv_f32(h, ch->uv_coords[i].x);
                h = opt_fnv_f32(h, ch->uv_coords[i].y);
            }
        }
    }
    if (state->has_progressive_mesh) {
        h = opt_fnv_u32(h, (uint32_t)state->pm_field_0);
        h = opt_fnv_u32(h, (uint32_t)state->pm_morph_enabled);
        h = opt_fnv_u32(h, (uint32_t)state->pm_morph_step);
        h = opt_fnv_u32(h, state->pm_data_size);
        const uint8_t *pm = (const uint8_t *)state->pm_data;
        for (uint32_t i = 0u; pm != NULL && i < state->pm_data_size; ++i) {
            h ^= (uint64_t)pm[i];
            h *= 1099511628211ULL;
        }
    }
    return h;
}

static bool opt_beobject_metadata_equal(const nmo_beobject_state_t *a, const nmo_beobject_state_t *b)
{
    if (a->scripts.count != 0u || b->scripts.count != 0u ||
        a->attributes.count != 0u || b->attributes.count != 0u ||
        a->legacy_attributes.count != 0u || b->legacy_attributes.count != 0u) {
        return false;
    }
    return a->base.base.visibility_flags == b->base.base.visibility_flags &&
           a->has_scripts_section == b->has_scripts_section &&
           a->scripts_use_legacy_identifier == b->scripts_use_legacy_identifier &&
           a->priority == b->priority &&
           a->has_data_section == b->has_data_section &&
           a->data_is_legacy == b->data_is_legacy &&
           a->data_flags == b->data_flags &&
           memcmp(a->legacy_data_words, b->legacy_data_words, sizeof(a->legacy_data_words)) == 0 &&
           a->has_runtime_data_section == b->has_runtime_data_section &&
           a->runtime_data_value == b->runtime_data_value &&
           a->has_attributes_section == b->has_attributes_section &&
           a->has_single_activity == b->has_single_activity &&
           a->single_activity_flags == b->single_activity_flags &&
           a->has_legacy_attributes == b->has_legacy_attributes &&
           a->legacy_attr_old_version == b->legacy_attr_old_version;
}

static bool opt_vec2_bits_equal(const nmo_vector2_t *a, const nmo_vector2_t *b)
{
    return opt_raw_f32_bits(a->x) == opt_raw_f32_bits(b->x) &&
           opt_raw_f32_bits(a->y) == opt_raw_f32_bits(b->y);
}

static bool opt_vec3_bits_equal(const nmo_vector_t *a, const nmo_vector_t *b)
{
    return opt_raw_f32_bits(a->x) == opt_raw_f32_bits(b->x) &&
           opt_raw_f32_bits(a->y) == opt_raw_f32_bits(b->y) &&
           opt_raw_f32_bits(a->z) == opt_raw_f32_bits(b->z);
}

static bool opt_mesh_states_equal(const nmo_mesh_state_t *a, const nmo_mesh_state_t *b)
{
    if (!opt_beobject_metadata_equal(&a->beobject, &b->beobject)) {
        return false;
    }
    if (a->flags != b->flags ||
        a->vertex_count != b->vertex_count ||
        a->face_count != b->face_count ||
        a->line_count != b->line_count ||
        a->material_group_count != b->material_group_count ||
        a->material_channel_count != b->material_channel_count ||
        a->vertex_weight_count != b->vertex_weight_count ||
        a->zero_normals_stored != b->zero_normals_stored ||
        a->has_material_groups != b->has_material_groups ||
        a->has_material_channels != b->has_material_channels ||
        a->has_progressive_mesh != b->has_progressive_mesh) {
        return false;
    }
    if (a->vertex_count > 0u) {
        if ((a->vertices == NULL) != (b->vertices == NULL)) return false;
        if (a->vertices != NULL) {
            for (uint32_t i = 0u; i < a->vertex_count; ++i) {
                if (!opt_vec3_bits_equal(&a->vertices[i].position, &b->vertices[i].position) ||
                    !opt_vec3_bits_equal(&a->vertices[i].normal, &b->vertices[i].normal) ||
                    !opt_vec2_bits_equal(&a->vertices[i].uv, &b->vertices[i].uv)) {
                    return false;
                }
            }
        }
        if ((a->vertex_colors == NULL) != (b->vertex_colors == NULL)) return false;
        if (a->vertex_colors != NULL &&
            memcmp(a->vertex_colors, b->vertex_colors, a->vertex_count * sizeof(uint32_t)) != 0) {
            return false;
        }
        if ((a->vertex_specular == NULL) != (b->vertex_specular == NULL)) return false;
        if (a->vertex_specular != NULL &&
            memcmp(a->vertex_specular, b->vertex_specular, a->vertex_count * sizeof(uint32_t)) != 0) {
            return false;
        }
    }
    if ((a->vertex_weights == NULL) != (b->vertex_weights == NULL)) return false;
    if (a->vertex_weights != NULL) {
        uint32_t wc = a->vertex_weight_count > 0u ? a->vertex_weight_count : a->vertex_count;
        for (uint32_t i = 0u; i < wc; ++i) {
            if (opt_raw_f32_bits(a->vertex_weights[i]) != opt_raw_f32_bits(b->vertex_weights[i])) {
                return false;
            }
        }
    }
    if (a->face_count > 0u) {
        if ((a->faces == NULL) != (b->faces == NULL) ||
            (a->face_vertex_indices == NULL) != (b->face_vertex_indices == NULL)) {
            return false;
        }
        if (a->face_vertex_indices != NULL &&
            memcmp(a->face_vertex_indices, b->face_vertex_indices,
                   (size_t)a->face_count * 3u * sizeof(uint16_t)) != 0) {
            return false;
        }
        if (a->faces != NULL) {
            for (uint32_t f = 0u; f < a->face_count; ++f) {
                if (a->faces[f].material_group_idx != b->faces[f].material_group_idx ||
                    a->faces[f].channel_mask != b->faces[f].channel_mask) {
                    return false;
                }
            }
        }
    }
    if (a->line_count > 0u) {
        if ((a->line_indices == NULL) != (b->line_indices == NULL)) return false;
        if (a->line_indices != NULL &&
            memcmp(a->line_indices, b->line_indices,
                   (size_t)a->line_count * 2u * sizeof(uint16_t)) != 0) {
            return false;
        }
    }
    if (a->material_group_count > 0u) {
        if ((a->material_groups == NULL) != (b->material_groups == NULL)) return false;
        for (uint32_t g = 0u; a->material_groups != NULL && g < a->material_group_count; ++g) {
            if (!opt_refs_equal(&a->material_groups[g].material, &b->material_groups[g].material) ||
                a->material_groups[g].padding != b->material_groups[g].padding) {
                return false;
            }
        }
    }
    if (a->material_channel_count > 0u) {
        if ((a->material_channels == NULL) != (b->material_channels == NULL)) return false;
        for (uint32_t c = 0u; a->material_channels != NULL && c < a->material_channel_count; ++c) {
            const nmo_material_channel_t *ca = &a->material_channels[c];
            const nmo_material_channel_t *cb = &b->material_channels[c];
            uint32_t ua = ca->uv_coords != NULL ? ca->uv_count : 0u;
            uint32_t ub = cb->uv_coords != NULL ? cb->uv_count : 0u;
            if (!opt_refs_equal(&ca->material, &cb->material) ||
                ca->flags != cb->flags ||
                ca->source_blend != cb->source_blend ||
                ca->dest_blend != cb->dest_blend ||
                ua != ub) {
                return false;
            }
            for (uint32_t i = 0u; i < ua; ++i) {
                if (!opt_vec2_bits_equal(&ca->uv_coords[i], &cb->uv_coords[i])) {
                    return false;
                }
            }
        }
    }
    if (a->has_progressive_mesh) {
        if (a->pm_field_0 != b->pm_field_0 ||
            a->pm_morph_enabled != b->pm_morph_enabled ||
            a->pm_morph_step != b->pm_morph_step ||
            a->pm_data_size != b->pm_data_size) {
            return false;
        }
        if (a->pm_data_size > 0u) {
            if (a->pm_data == NULL || b->pm_data == NULL) return false;
            if (memcmp(a->pm_data, b->pm_data, a->pm_data_size) != 0) return false;
        }
    }
    return true;
}

typedef struct opt_vkey_ctx {
    const nmo_vertex_t *verts;
    const nmo_vector_t *eff_normals; /* non-NULL if derived normals govern key */
    const uint32_t *colors;
    const uint32_t *speculars;
    const float *weights;
    const nmo_material_channel_t *channels;
    uint32_t channel_count;
    bool pos_only;
    bool ignore_normal;
} opt_vkey_ctx_t;

static uint64_t opt_vertex_hash(const opt_vkey_ctx_t *ctx, uint32_t i)
{
    uint64_t h = 1469598103934665603ULL;
    const nmo_vertex_t *v = &ctx->verts[i];
    h = opt_fnv_f32(h, v->position.x);
    h = opt_fnv_f32(h, v->position.y);
    h = opt_fnv_f32(h, v->position.z);
    if (ctx->pos_only) {
        return h;
    }
    h = opt_fnv_f32(h, v->uv.x);
    h = opt_fnv_f32(h, v->uv.y);
    if (!ctx->ignore_normal) {
        const nmo_vector_t *n = ctx->eff_normals != NULL ? &ctx->eff_normals[i] : &v->normal;
        h = opt_fnv_f32(h, n->x);
        h = opt_fnv_f32(h, n->y);
        h = opt_fnv_f32(h, n->z);
    }
    h = opt_fnv_u32(h, ctx->colors != NULL ? ctx->colors[i] : DEFAULT_VERTEX_COLOR);
    h = opt_fnv_u32(h, ctx->speculars != NULL ? ctx->speculars[i] : DEFAULT_VERTEX_SPECULAR);
    if (ctx->weights != NULL) {
        h = opt_fnv_f32(h, ctx->weights[i]);
    }
    for (uint32_t c = 0u; c < ctx->channel_count; ++c) {
        if (ctx->channels[c].uv_coords != NULL) {
            h = opt_fnv_f32(h, ctx->channels[c].uv_coords[i].x);
            h = opt_fnv_f32(h, ctx->channels[c].uv_coords[i].y);
        }
    }
    return h;
}

static bool opt_vertex_equal(const opt_vkey_ctx_t *ctx, uint32_t a, uint32_t b)
{
    const nmo_vertex_t *va = &ctx->verts[a];
    const nmo_vertex_t *vb = &ctx->verts[b];
    if (opt_f32_bits(va->position.x) != opt_f32_bits(vb->position.x) ||
        opt_f32_bits(va->position.y) != opt_f32_bits(vb->position.y) ||
        opt_f32_bits(va->position.z) != opt_f32_bits(vb->position.z)) {
        return false;
    }
    if (ctx->pos_only) {
        return true;
    }
    if (opt_f32_bits(va->uv.x) != opt_f32_bits(vb->uv.x) ||
        opt_f32_bits(va->uv.y) != opt_f32_bits(vb->uv.y)) {
        return false;
    }
    if (!ctx->ignore_normal) {
        const nmo_vector_t *na = ctx->eff_normals != NULL ? &ctx->eff_normals[a] : &va->normal;
        const nmo_vector_t *nb = ctx->eff_normals != NULL ? &ctx->eff_normals[b] : &vb->normal;
        if (opt_f32_bits(na->x) != opt_f32_bits(nb->x) ||
            opt_f32_bits(na->y) != opt_f32_bits(nb->y) ||
            opt_f32_bits(na->z) != opt_f32_bits(nb->z)) {
            return false;
        }
    }
    uint32_t ca = ctx->colors != NULL ? ctx->colors[a] : DEFAULT_VERTEX_COLOR;
    uint32_t cb = ctx->colors != NULL ? ctx->colors[b] : DEFAULT_VERTEX_COLOR;
    if (ca != cb) return false;
    uint32_t sa = ctx->speculars != NULL ? ctx->speculars[a] : DEFAULT_VERTEX_SPECULAR;
    uint32_t sb = ctx->speculars != NULL ? ctx->speculars[b] : DEFAULT_VERTEX_SPECULAR;
    if (sa != sb) return false;
    if (ctx->weights != NULL &&
        opt_f32_bits(ctx->weights[a]) != opt_f32_bits(ctx->weights[b])) {
        return false;
    }
    for (uint32_t c = 0u; c < ctx->channel_count; ++c) {
        if (ctx->channels[c].uv_coords != NULL) {
            if (opt_f32_bits(ctx->channels[c].uv_coords[a].x) !=
                    opt_f32_bits(ctx->channels[c].uv_coords[b].x) ||
                opt_f32_bits(ctx->channels[c].uv_coords[a].y) !=
                    opt_f32_bits(ctx->channels[c].uv_coords[b].y)) {
                return false;
            }
        }
    }
    return true;
}

static float opt_forsyth_vertex_score(
    const float cache_lut[FORSYTH_CACHE_SIZE],
    const float valence_lut[FORSYTH_VALENCE_LUT_SIZE],
    int8_t cache_pos,
    uint32_t active_tris)
{
    if (active_tris == 0u) {
        return -1.0f;
    }
    float score = 0.0f;
    if (cache_pos >= 0 && (uint32_t)cache_pos < FORSYTH_CACHE_SIZE) {
        score = cache_lut[(uint32_t)cache_pos];
    }
    if (active_tris < FORSYTH_VALENCE_LUT_SIZE) {
        score += valence_lut[active_tris];
    } else {
        score += 2.0f * powf((float)active_tris, -0.5f);
    }
    return score;
}

static void opt_forsyth_init_luts(
    float cache_lut[FORSYTH_CACHE_SIZE],
    float valence_lut[FORSYTH_VALENCE_LUT_SIZE])
{
    const float last_tri_score = 0.75f;
    const float decay_power = 1.5f;
    const float inv_scale = 1.0f / (float)(FORSYTH_CACHE_SIZE - 3u);
    for (uint32_t i = 0u; i < FORSYTH_CACHE_SIZE; ++i) {
        if (i < 3u) {
            cache_lut[i] = last_tri_score;
        } else {
            float s = 1.0f - (float)(i - 3u) * inv_scale;
            cache_lut[i] = powf(s > 0.0f ? s : 0.0f, decay_power);
        }
    }
    valence_lut[0] = 0.0f;
    for (uint32_t v = 1u; v < FORSYTH_VALENCE_LUT_SIZE; ++v) {
        valence_lut[v] = 2.0f * powf((float)v, -0.5f);
    }
}

static uint32_t opt_distinct_tri_verts(const uint16_t tri[3], uint16_t out[3])
{
    uint32_t n = 0u;
    out[n++] = tri[0];
    if (tri[1] != tri[0]) {
        out[n++] = tri[1];
    }
    if (tri[2] != tri[0] && tri[2] != tri[1]) {
        out[n++] = tri[2];
    }
    return n;
}

/* Reorder `slice[0..slice_len-1]` (indices into `indices[f*3..]`) using Tom Forsyth's
 * linear-speed vertex cache optimization (32-entry LRU cache). Deterministic O(V + F). */
static nmo_status_t opt_forsyth_reorder_slice(
    nmo_arena_t *scratch,
    const uint16_t *indices,
    uint32_t vertex_count,
    uint32_t *slice,
    uint32_t slice_len,
    const float cache_lut[FORSYTH_CACHE_SIZE],
    const float valence_lut[FORSYTH_VALENCE_LUT_SIZE])
{
    if (slice_len <= 2u || vertex_count == 0u) {
        return NMO_OK;
    }

    uint32_t *v_off = (uint32_t *)nmo_arena_alloc(
        scratch, ((size_t)vertex_count + 1u) * sizeof(uint32_t), alignof(uint32_t));
    uint32_t *v_active = (uint32_t *)nmo_arena_alloc(
        scratch, (size_t)vertex_count * sizeof(uint32_t), alignof(uint32_t));
    float *v_score = (float *)nmo_arena_alloc(
        scratch, (size_t)vertex_count * sizeof(float), alignof(float));
    float *t_score = (float *)nmo_arena_alloc(
        scratch, (size_t)slice_len * sizeof(float), alignof(float));
    uint8_t *t_added = (uint8_t *)nmo_arena_alloc(
        scratch, (size_t)slice_len * sizeof(uint8_t), alignof(uint8_t));
    uint32_t *out_slice = (uint32_t *)nmo_arena_alloc(
        scratch, (size_t)slice_len * sizeof(uint32_t), alignof(uint32_t));
    if (!v_off || !v_active || !v_score || !t_score || !t_added || !out_slice) {
        return NMO_ERR_NOMEM;
    }

    memset(v_active, 0, (size_t)vertex_count * sizeof(uint32_t));
    memset(t_added, 0, (size_t)slice_len * sizeof(uint8_t));

    size_t total_adj = 0u;
    for (uint32_t t = 0u; t < slice_len; ++t) {
        uint16_t dv[3];
        uint32_t dn = opt_distinct_tri_verts(&indices[(size_t)slice[t] * 3u], dv);
        for (uint32_t k = 0u; k < dn; ++k) {
            v_active[dv[k]]++;
        }
        total_adj += dn;
    }

    uint32_t *v_tris = (uint32_t *)nmo_arena_alloc(
        scratch, total_adj * sizeof(uint32_t), alignof(uint32_t));
    uint32_t *v_cursor = (uint32_t *)nmo_arena_alloc(
        scratch, (size_t)vertex_count * sizeof(uint32_t), alignof(uint32_t));
    if (!v_tris || !v_cursor) {
        return NMO_ERR_NOMEM;
    }

    uint32_t run = 0u;
    for (uint32_t v = 0u; v < vertex_count; ++v) {
        v_off[v] = run;
        v_cursor[v] = run;
        run += v_active[v];
        v_score[v] = opt_forsyth_vertex_score(cache_lut, valence_lut, -1, v_active[v]);
    }
    v_off[vertex_count] = run;

    for (uint32_t t = 0u; t < slice_len; ++t) {
        uint16_t dv[3];
        uint32_t dn = opt_distinct_tri_verts(&indices[(size_t)slice[t] * 3u], dv);
        float ts = 0.0f;
        for (uint32_t k = 0u; k < dn; ++k) {
            v_tris[v_cursor[dv[k]]++] = t;
            ts += v_score[dv[k]];
        }
        t_score[t] = ts;
    }

    uint16_t cache[FORSYTH_CACHE_SIZE + 3u];
    uint32_t cache_len = 0u;
    uint32_t scan_cursor = 0u;
    int64_t best_tri = -1;

    for (uint32_t out_i = 0u; out_i < slice_len; ++out_i) {
        if (best_tri < 0) {
            while (scan_cursor < slice_len && t_added[scan_cursor]) {
                scan_cursor++;
            }
            float best_s = -1e30f;
            uint32_t checked = 0u;
            for (uint32_t s = scan_cursor; s < slice_len && checked < FORSYTH_SEED_WINDOW; ++s) {
                if (t_added[s]) {
                    continue;
                }
                checked++;
                if (best_tri < 0 || t_score[s] > best_s) {
                    best_s = t_score[s];
                    best_tri = (int64_t)s;
                }
            }
        }

        uint32_t emit = (uint32_t)best_tri;
        out_slice[out_i] = slice[emit];
        t_added[emit] = 1u;

        uint16_t dv[3];
        uint32_t dn = opt_distinct_tri_verts(&indices[(size_t)slice[emit] * 3u], dv);

        /* Move emitted distinct vertices to cache front (keep overflow slots to update evictees). */
        uint16_t next_cache[FORSYTH_CACHE_SIZE + 3u];
        uint32_t next_len = 0u;
        for (uint32_t k = 0u; k < dn; ++k) {
            uint16_t v = dv[k];
            if (v_active[v] > 0u) {
                v_active[v]--;
            }
            next_cache[next_len++] = v;
        }
        for (uint32_t c = 0u; c < cache_len; ++c) {
            uint16_t v = cache[c];
            bool in_tri = false;
            for (uint32_t k = 0u; k < dn; ++k) {
                if (dv[k] == v) {
                    in_tri = true;
                    break;
                }
            }
            if (!in_tri) {
                next_cache[next_len++] = v;
            }
        }

        /* Update cache positions, vertex scores, and adjacent triangle scores. */
        for (uint32_t c = 0u; c < next_len; ++c) {
            uint16_t v = next_cache[c];
            int8_t new_pos = c < FORSYTH_CACHE_SIZE ? (int8_t)c : (int8_t)-1;
            float new_vs = opt_forsyth_vertex_score(cache_lut, valence_lut, new_pos, v_active[v]);
            float delta = new_vs - v_score[v];
            if (delta != 0.0f) {
                v_score[v] = new_vs;
                uint32_t end = v_off[v + 1u];
                for (uint32_t a = v_off[v]; a < end; ++a) {
                    uint32_t nt = v_tris[a];
                    if (!t_added[nt]) {
                        t_score[nt] += delta;
                    }
                }
            }
        }

        cache_len = next_len < FORSYTH_CACHE_SIZE ? next_len : FORSYTH_CACHE_SIZE;
        memcpy(cache, next_cache, cache_len * sizeof(uint16_t));

        /* Pick highest-scoring unadded triangle touching the live cache. */
        best_tri = -1;
        float best_s = -1e30f;
        for (uint32_t c = 0u; c < cache_len; ++c) {
            uint16_t v = cache[c];
            if (v_active[v] == 0u) {
                continue;
            }
            uint32_t end = v_off[v + 1u];
            for (uint32_t a = v_off[v]; a < end; ++a) {
                uint32_t nt = v_tris[a];
                if (t_added[nt]) {
                    continue;
                }
                float s = t_score[nt];
                if (best_tri < 0 || s > best_s ||
                    (s == best_s && (int64_t)nt < best_tri)) {
                    best_s = s;
                    best_tri = (int64_t)nt;
                }
            }
        }
    }

    memcpy(slice, out_slice, (size_t)slice_len * sizeof(uint32_t));
    return NMO_OK;
}

static void opt_rotate_tri_min_first(uint16_t tri[3])
{
    uint16_t a = tri[0];
    uint16_t b = tri[1];
    uint16_t c = tri[2];
    if (b < a && b <= c) {
        tri[0] = b;
        tri[1] = c;
        tri[2] = a;
    } else if (c < a && c < b) {
        tri[0] = c;
        tri[1] = a;
        tri[2] = b;
    }
}

nmo_status_t nmo_mesh_optimize(
    nmo_mesh_state_t *state,
    nmo_arena_t *arena,
    const nmo_mesh_optimize_options_t *options,
    nmo_mesh_optimize_stats_t *out_stats)
{
    if (out_stats != NULL) {
        memset(out_stats, 0, sizeof(*out_stats));
    }
    if (state == NULL || arena == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_mesh_optimize_options_t opts = options != NULL
        ? *options
        : nmo_mesh_optimize_options_default();

    const uint32_t orig_vc = state->vertex_count;
    const uint32_t orig_fc = state->face_count;
    const uint32_t orig_lc = state->line_count;
    const uint32_t orig_mgc = state->material_group_count;
    const uint32_t orig_switches = opt_count_material_switches(state->faces, orig_fc);

    if (out_stats != NULL) {
        out_stats->vertices_before = orig_vc;
        out_stats->vertices_after = orig_vc;
        out_stats->material_groups_before = orig_mgc;
        out_stats->material_groups_after = orig_mgc;
        out_stats->material_switches_before = orig_switches;
        out_stats->material_switches_after = orig_switches;
    }

    if (orig_fc > 0u && (state->faces == NULL || state->face_vertex_indices == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (orig_lc > 0u && state->line_indices == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (state->material_channel_count > 0u && state->material_channels == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (orig_mgc > 0u && state->material_groups == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    /* Skip empty, progressive (LOD collapse tables index exact vertices/faces),
     * or procedural position/UV meshes. */
    if (orig_vc == 0u || state->vertices == NULL ||
        (orig_fc == 0u && orig_lc == 0u) ||
        orig_vc > 65535u ||
        state->has_progressive_mesh ||
        (state->flags & (VXMESH_PROCEDURALPOS | VXMESH_PROCEDURALUV)) != 0u) {
        if (out_stats != NULL) {
            out_stats->skipped = true;
        }
        return NMO_OK;
    }

    /* Bounds-check face and line indices; skip malformed meshes safely. */
    for (uint32_t i = 0u; i < orig_fc * 3u; ++i) {
        if ((uint32_t)state->face_vertex_indices[i] >= orig_vc) {
            if (out_stats != NULL) out_stats->skipped = true;
            return NMO_OK;
        }
    }
    for (uint32_t i = 0u; i < orig_lc * 2u; ++i) {
        if ((uint32_t)state->line_indices[i] >= orig_vc) {
            if (out_stats != NULL) out_stats->skipped = true;
            return NMO_OK;
        }
    }

    bool can_remap_verts = true;
    const bool has_weights = state->vertex_weights != NULL &&
        (state->vertex_weight_count > 0u || orig_vc > 0u);
    if (has_weights && state->vertex_weight_count != 0u &&
        state->vertex_weight_count != orig_vc) {
        can_remap_verts = false;
    }
    for (uint32_t c = 0u; c < state->material_channel_count; ++c) {
        if (state->material_channels[c].uv_coords != NULL &&
            state->material_channels[c].uv_count != orig_vc) {
            can_remap_verts = false;
            break;
        }
    }

    bool mat_indices_valid = true;
    if (orig_mgc > 0u) {
        for (uint32_t f = 0u; f < orig_fc; ++f) {
            if (state->faces[f].material_group_idx >= orig_mgc) {
                mat_indices_valid = false;
                break;
            }
        }
    }

    nmo_arena_t *scratch = nmo_arena_create(NULL, 0);
    if (scratch == NULL) {
        return NMO_ERR_NOMEM;
    }

    nmo_status_t status = NMO_OK;
    const bool is_prelit = (state->flags & VXMESH_PRELITMODE) != 0u;
    const bool was_derived = nmo_mesh_normals_are_derived(state);
    const bool collider = opts.collider_only;

    /* Work on scratch copies so `state` is never mutated unless optimization finishes cleanly
     * and actually produces a change. */
    nmo_vertex_t *w_verts = (nmo_vertex_t *)nmo_arena_alloc(
        scratch, (size_t)orig_vc * sizeof(*w_verts), alignof(nmo_vertex_t));
    uint32_t *w_colors = (uint32_t *)nmo_arena_alloc(
        scratch, (size_t)orig_vc * sizeof(uint32_t), alignof(uint32_t));
    uint32_t *w_specs = (uint32_t *)nmo_arena_alloc(
        scratch, (size_t)orig_vc * sizeof(uint32_t), alignof(uint32_t));
    float *w_weights = (has_weights && can_remap_verts)
        ? (float *)nmo_arena_alloc(scratch, (size_t)orig_vc * sizeof(float), alignof(float))
        : NULL;
    nmo_material_channel_t *w_channels = state->material_channel_count > 0u
        ? (nmo_material_channel_t *)nmo_arena_alloc(
              scratch, (size_t)state->material_channel_count * sizeof(*w_channels),
              alignof(nmo_material_channel_t))
        : NULL;
    nmo_face_t *w_faces = orig_fc > 0u
        ? (nmo_face_t *)nmo_arena_alloc(
              scratch, (size_t)orig_fc * sizeof(*w_faces), alignof(nmo_face_t))
        : NULL;
    uint16_t *w_fidx = orig_fc > 0u
        ? (uint16_t *)nmo_arena_alloc(
              scratch, (size_t)orig_fc * 3u * sizeof(uint16_t), alignof(uint16_t))
        : NULL;
    uint16_t *w_lidx = orig_lc > 0u
        ? (uint16_t *)nmo_arena_alloc(
              scratch, (size_t)orig_lc * 2u * sizeof(uint16_t), alignof(uint16_t))
        : NULL;
    nmo_material_group_t *w_mgroups = orig_mgc > 0u
        ? (nmo_material_group_t *)nmo_arena_alloc(
              scratch, (size_t)orig_mgc * sizeof(*w_mgroups), alignof(nmo_material_group_t))
        : NULL;

    if (!w_verts || !w_colors || !w_specs ||
        (has_weights && can_remap_verts && !w_weights) ||
        (state->material_channel_count > 0u && !w_channels) ||
        (orig_fc > 0u && (!w_faces || !w_fidx)) ||
        (orig_lc > 0u && !w_lidx) ||
        (orig_mgc > 0u && !w_mgroups)) {
        nmo_arena_destroy(scratch);
        return NMO_ERR_NOMEM;
    }

    /* Step 1: Copy & canonicalize -0.0f -> +0.0f. */
    for (uint32_t i = 0u; i < orig_vc; ++i) {
        w_verts[i].position.x = opt_canon_f32(state->vertices[i].position.x);
        w_verts[i].position.y = opt_canon_f32(state->vertices[i].position.y);
        w_verts[i].position.z = opt_canon_f32(state->vertices[i].position.z);
        if (collider) {
            w_verts[i].normal = (nmo_vector_t){0.0f, 0.0f, 0.0f};
            w_verts[i].uv = (nmo_vector2_t){0.0f, 0.0f};
            w_colors[i] = DEFAULT_VERTEX_COLOR;
            w_specs[i] = DEFAULT_VERTEX_SPECULAR;
        } else {
            w_verts[i].normal.x = opt_canon_f32(state->vertices[i].normal.x);
            w_verts[i].normal.y = opt_canon_f32(state->vertices[i].normal.y);
            w_verts[i].normal.z = opt_canon_f32(state->vertices[i].normal.z);
            w_verts[i].uv.x = opt_canon_f32(state->vertices[i].uv.x);
            w_verts[i].uv.y = opt_canon_f32(state->vertices[i].uv.y);
            w_colors[i] = state->vertex_colors ? state->vertex_colors[i] : DEFAULT_VERTEX_COLOR;
            w_specs[i] = state->vertex_specular ? state->vertex_specular[i] : DEFAULT_VERTEX_SPECULAR;
        }
        if (w_weights != NULL) {
            w_weights[i] = opt_canon_f32(state->vertex_weights[i]);
        }
    }
    uint32_t w_ch_count = state->material_channel_count;
    bool w_has_channels = state->has_material_channels != 0u;
    if (collider) {
        w_ch_count = 0u;
        w_has_channels = false;
    } else if (w_ch_count > 0u) {
        memcpy(w_channels, state->material_channels, (size_t)w_ch_count * sizeof(*w_channels));
        for (uint32_t c = 0u; c < w_ch_count; ++c) {
            if (w_channels[c].uv_coords != NULL && w_channels[c].uv_count > 0u) {
                nmo_vector2_t *uvs = (nmo_vector2_t *)nmo_arena_alloc(
                    scratch, (size_t)w_channels[c].uv_count * sizeof(*uvs), alignof(nmo_vector2_t));
                if (!uvs) {
                    nmo_arena_destroy(scratch);
                    return NMO_ERR_NOMEM;
                }
                for (uint32_t i = 0u; i < w_channels[c].uv_count; ++i) {
                    uvs[i].x = opt_canon_f32(state->material_channels[c].uv_coords[i].x);
                    uvs[i].y = opt_canon_f32(state->material_channels[c].uv_coords[i].y);
                }
                w_channels[c].uv_coords = uvs;
            }
        }
    }
    if (orig_fc > 0u) {
        memcpy(w_faces, state->faces, (size_t)orig_fc * sizeof(*w_faces));
        memcpy(w_fidx, state->face_vertex_indices, (size_t)orig_fc * 3u * sizeof(uint16_t));
    }
    if (orig_lc > 0u) {
        memcpy(w_lidx, state->line_indices, (size_t)orig_lc * 2u * sizeof(uint16_t));
    }
    if (orig_mgc > 0u) {
        memcpy(w_mgroups, state->material_groups, (size_t)orig_mgc * sizeof(*w_mgroups));
    }

    uint32_t cur_vc = orig_vc;
    uint32_t cur_mgc = orig_mgc;
    bool w_zero_normals_stored = collider ? false : state->zero_normals_stored;

    /* Step 2: Unreferenced vertex pruning & exact-value vertex deduplication. */
    if ((opts.deduplicate_vertices || collider) && can_remap_verts) {
        uint8_t *ref_mask = (uint8_t *)nmo_arena_alloc(scratch, cur_vc, 1);
        uint16_t *old_to_new = (uint16_t *)nmo_arena_alloc(
            scratch, (size_t)cur_vc * sizeof(uint16_t), alignof(uint16_t));
        uint32_t *new_to_old = (uint32_t *)nmo_arena_alloc(
            scratch, (size_t)cur_vc * sizeof(uint32_t), alignof(uint32_t));
        if (!ref_mask || !old_to_new || !new_to_old) {
            nmo_arena_destroy(scratch);
            return NMO_ERR_NOMEM;
        }
        memset(ref_mask, 0, cur_vc);
        for (uint32_t i = 0u; i < orig_fc * 3u; ++i) ref_mask[w_fidx[i]] = 1u;
        for (uint32_t i = 0u; i < orig_lc * 2u; ++i) ref_mask[w_lidx[i]] = 1u;

        /* When normals are already omitted (derived), compute BuildNormals() so
         * split vertices along hard edges keep distinct keys and are never welded. */
        nmo_vector_t *eff_normals = NULL;
        if (!collider && !is_prelit && was_derived && orig_fc > 0u) {
            eff_normals = (nmo_vector_t *)nmo_arena_alloc(
                scratch, (size_t)cur_vc * sizeof(*eff_normals), alignof(nmo_vector_t));
            if (!eff_normals) {
                nmo_arena_destroy(scratch);
                return NMO_ERR_NOMEM;
            }
            nmo_mesh_state_t tmp = *state;
            tmp.vertex_count = cur_vc;
            tmp.vertices = w_verts;
            tmp.face_count = orig_fc;
            tmp.face_vertex_indices = w_fidx;
            status = nmo_mesh_build_vertex_normals(&tmp, eff_normals);
            if (status != NMO_OK) {
                nmo_arena_destroy(scratch);
                return status;
            }
            for (uint32_t i = 0u; i < cur_vc; ++i) {
                eff_normals[i].x = opt_canon_f32(eff_normals[i].x);
                eff_normals[i].y = opt_canon_f32(eff_normals[i].y);
                eff_normals[i].z = opt_canon_f32(eff_normals[i].z);
            }
        }

        opt_vkey_ctx_t kctx = {
            .verts = w_verts,
            .eff_normals = eff_normals,
            .colors = w_colors,
            .speculars = w_specs,
            .weights = w_weights,
            .channels = w_channels,
            .channel_count = w_ch_count,
            .pos_only = collider,
            .ignore_normal = collider || is_prelit,
        };

        size_t cap = opt_next_pow2((size_t)cur_vc * 2u);
        uint32_t *table = (uint32_t *)nmo_arena_alloc(
            scratch, cap * sizeof(uint32_t), alignof(uint32_t));
        if (!table) {
            nmo_arena_destroy(scratch);
            return NMO_ERR_NOMEM;
        }
        memset(table, 0, cap * sizeof(uint32_t)); /* stores new_index + 1 */

        uint32_t new_vc = 0u;
        const size_t mask = cap - 1u;
        for (uint32_t i = 0u; i < cur_vc; ++i) {
            if (!ref_mask[i]) {
                old_to_new[i] = 0u;
                continue;
            }
            size_t slot = (size_t)opt_vertex_hash(&kctx, i) & mask;
            for (;;) {
                uint32_t stored = table[slot];
                if (stored == 0u) {
                    uint32_t ni = new_vc++;
                    table[slot] = ni + 1u;
                    new_to_old[ni] = i;
                    old_to_new[i] = (uint16_t)ni;
                    break;
                }
                uint32_t cand_old = new_to_old[stored - 1u];
                if (opt_vertex_equal(&kctx, cand_old, i)) {
                    old_to_new[i] = (uint16_t)(stored - 1u);
                    break;
                }
                slot = (slot + 1u) & mask;
            }
        }

        /* Safety check for derived normals: verify post-merge BuildNormals() still
         * matches pre-merge effective normals within 1e-4f (protects degenerate fans). */
        bool apply_merge = (new_vc < cur_vc && new_vc > 0u);
        if (apply_merge && eff_normals != NULL) {
            nmo_vertex_t *chk_verts = (nmo_vertex_t *)nmo_arena_alloc(
                scratch, (size_t)new_vc * sizeof(*chk_verts), alignof(nmo_vertex_t));
            uint16_t *chk_fidx = (uint16_t *)nmo_arena_alloc(
                scratch, (size_t)orig_fc * 3u * sizeof(uint16_t), alignof(uint16_t));
            nmo_vector_t *post_n = (nmo_vector_t *)nmo_arena_alloc(
                scratch, (size_t)new_vc * sizeof(*post_n), alignof(nmo_vector_t));
            if (!chk_verts || !chk_fidx || !post_n) {
                nmo_arena_destroy(scratch);
                return NMO_ERR_NOMEM;
            }
            for (uint32_t ni = 0u; ni < new_vc; ++ni) chk_verts[ni] = w_verts[new_to_old[ni]];
            for (uint32_t k = 0u; k < orig_fc * 3u; ++k) chk_fidx[k] = old_to_new[w_fidx[k]];
            nmo_mesh_state_t chk = *state;
            chk.vertex_count = new_vc;
            chk.vertices = chk_verts;
            chk.face_count = orig_fc;
            chk.face_vertex_indices = chk_fidx;
            if (nmo_mesh_build_vertex_normals(&chk, post_n) == NMO_OK) {
                for (uint32_t i = 0u; i < cur_vc; ++i) {
                    if (!ref_mask[i]) continue;
                    const nmo_vector_t *a = &eff_normals[i];
                    const nmo_vector_t *b = &post_n[old_to_new[i]];
                    if (fabsf(a->x - b->x) > 1e-4f ||
                        fabsf(a->y - b->y) > 1e-4f ||
                        fabsf(a->z - b->z) > 1e-4f) {
                        apply_merge = false;
                        break;
                    }
                }
            } else {
                apply_merge = false;
            }
            if (!apply_merge) {
                /* Fall back to pruning unreferenced vertices only. */
                new_vc = 0u;
                for (uint32_t i = 0u; i < cur_vc; ++i) {
                    if (ref_mask[i]) {
                        new_to_old[new_vc] = i;
                        old_to_new[i] = (uint16_t)new_vc;
                        new_vc++;
                    }
                }
                apply_merge = (new_vc < cur_vc && new_vc > 0u);
            }
        }

        if (apply_merge) {
            nmo_vertex_t *nv = (nmo_vertex_t *)nmo_arena_alloc(
                scratch, (size_t)new_vc * sizeof(*nv), alignof(nmo_vertex_t));
            uint32_t *nc = (uint32_t *)nmo_arena_alloc(
                scratch, (size_t)new_vc * sizeof(uint32_t), alignof(uint32_t));
            uint32_t *ns = (uint32_t *)nmo_arena_alloc(
                scratch, (size_t)new_vc * sizeof(uint32_t), alignof(uint32_t));
            float *nw = w_weights != NULL
                ? (float *)nmo_arena_alloc(scratch, (size_t)new_vc * sizeof(float), alignof(float))
                : NULL;
            if (!nv || !nc || !ns || (w_weights != NULL && !nw)) {
                nmo_arena_destroy(scratch);
                return NMO_ERR_NOMEM;
            }
            for (uint32_t ni = 0u; ni < new_vc; ++ni) {
                uint32_t oi = new_to_old[ni];
                nv[ni] = w_verts[oi];
                nc[ni] = w_colors[oi];
                ns[ni] = w_specs[oi];
                if (nw != NULL) nw[ni] = w_weights[oi];
            }
            for (uint32_t c = 0u; c < w_ch_count; ++c) {
                if (w_channels[c].uv_coords != NULL) {
                    nmo_vector2_t *nuv = (nmo_vector2_t *)nmo_arena_alloc(
                        scratch, (size_t)new_vc * sizeof(*nuv), alignof(nmo_vector2_t));
                    if (!nuv) {
                        nmo_arena_destroy(scratch);
                        return NMO_ERR_NOMEM;
                    }
                    for (uint32_t ni = 0u; ni < new_vc; ++ni) {
                        nuv[ni] = w_channels[c].uv_coords[new_to_old[ni]];
                    }
                    w_channels[c].uv_coords = nuv;
                    w_channels[c].uv_count = new_vc;
                }
            }
            for (uint32_t k = 0u; k < orig_fc * 3u; ++k) w_fidx[k] = old_to_new[w_fidx[k]];
            for (uint32_t k = 0u; k < orig_lc * 2u; ++k) w_lidx[k] = old_to_new[w_lidx[k]];
            w_verts = nv;
            w_colors = nc;
            w_specs = ns;
            w_weights = nw;
            cur_vc = new_vc;
        }
    }

    /* Step 3: Compact unreferenced and duplicate material groups (preserving slot order). */
    if (opts.compact_materials && orig_fc > 0u && cur_mgc > 0u && mat_indices_valid) {
        uint8_t *slot_used = (uint8_t *)nmo_arena_alloc(scratch, cur_mgc, 1);
        uint32_t *slot_map = (uint32_t *)nmo_arena_alloc(
            scratch, (size_t)cur_mgc * sizeof(uint32_t), alignof(uint32_t));
        nmo_material_group_t *nmg = (nmo_material_group_t *)nmo_arena_alloc(
            scratch, (size_t)cur_mgc * sizeof(*nmg), alignof(nmo_material_group_t));
        if (!slot_used || !slot_map || !nmg) {
            nmo_arena_destroy(scratch);
            return NMO_ERR_NOMEM;
        }
        memset(slot_used, 0, cur_mgc);
        for (uint32_t f = 0u; f < orig_fc; ++f) {
            slot_used[w_faces[f].material_group_idx] = 1u;
        }
        uint32_t new_mgc = 0u;
        for (uint32_t g = 0u; g < cur_mgc; ++g) {
            if (!slot_used[g]) {
                slot_map[g] = 0u;
                continue;
            }
            uint32_t found = UINT32_MAX;
            for (uint32_t k = 0u; k < new_mgc; ++k) {
                if (opt_refs_equal(&nmg[k].material, &w_mgroups[g].material) &&
                    nmg[k].padding == w_mgroups[g].padding) {
                    found = k;
                    break;
                }
            }
            if (found != UINT32_MAX) {
                slot_map[g] = found;
            } else {
                slot_map[g] = new_mgc;
                nmg[new_mgc++] = w_mgroups[g];
            }
        }
        if (new_mgc > 0u && new_mgc < cur_mgc) {
            for (uint32_t f = 0u; f < orig_fc; ++f) {
                w_faces[f].material_group_idx = slot_map[w_faces[f].material_group_idx];
            }
            w_mgroups = nmg;
            cur_mgc = new_mgc;
        }
    }

    /* Step 4: Group faces stably by material slot + Forsyth vertex cache optimization. */
    if (orig_fc > 1u && (opts.sort_faces_by_material || opts.optimize_vertex_cache)) {
        uint32_t *order = (uint32_t *)nmo_arena_alloc(
            scratch, (size_t)orig_fc * sizeof(uint32_t), alignof(uint32_t));
        if (!order) {
            nmo_arena_destroy(scratch);
            return NMO_ERR_NOMEM;
        }

        if (opts.sort_faces_by_material && cur_mgc > 1u && mat_indices_valid) {
            uint32_t *counts = (uint32_t *)nmo_arena_alloc(
                scratch, (size_t)cur_mgc * sizeof(uint32_t), alignof(uint32_t));
            uint32_t *offsets = (uint32_t *)nmo_arena_alloc(
                scratch, (size_t)cur_mgc * sizeof(uint32_t), alignof(uint32_t));
            if (!counts || !offsets) {
                nmo_arena_destroy(scratch);
                return NMO_ERR_NOMEM;
            }
            memset(counts, 0, (size_t)cur_mgc * sizeof(uint32_t));
            for (uint32_t f = 0u; f < orig_fc; ++f) {
                counts[w_faces[f].material_group_idx]++;
            }
            uint32_t sum = 0u;
            for (uint32_t g = 0u; g < cur_mgc; ++g) {
                offsets[g] = sum;
                sum += counts[g];
            }
            for (uint32_t f = 0u; f < orig_fc; ++f) {
                uint32_t g = w_faces[f].material_group_idx;
                order[offsets[g]++] = f;
            }
        } else {
            for (uint32_t f = 0u; f < orig_fc; ++f) {
                order[f] = f;
            }
        }

        if (opts.optimize_vertex_cache) {
            float cache_lut[FORSYTH_CACHE_SIZE];
            float valence_lut[FORSYTH_VALENCE_LUT_SIZE];
            opt_forsyth_init_luts(cache_lut, valence_lut);

            /* Optimize each contiguous material run independently so batch count never grows. */
            uint32_t run_start = 0u;
            while (run_start < orig_fc) {
                uint32_t mat_id = w_faces[order[run_start]].material_group_idx;
                uint32_t run_end = run_start + 1u;
                while (run_end < orig_fc && w_faces[order[run_end]].material_group_idx == mat_id) {
                    run_end++;
                }
                if (run_end - run_start > 2u) {
                    nmo_arena_t *slice_scratch = nmo_arena_create(NULL, 0);
                    if (!slice_scratch) {
                        nmo_arena_destroy(scratch);
                        return NMO_ERR_NOMEM;
                    }
                    status = opt_forsyth_reorder_slice(
                        slice_scratch, w_fidx, cur_vc,
                        order + run_start, run_end - run_start,
                        cache_lut, valence_lut);
                    nmo_arena_destroy(slice_scratch);
                    if (status != NMO_OK) {
                        nmo_arena_destroy(scratch);
                        return status;
                    }
                }
                run_start = run_end;
            }
        }

        bool order_changed = false;
        for (uint32_t f = 0u; f < orig_fc; ++f) {
            if (order[f] != f) {
                order_changed = true;
                break;
            }
        }
        if (order_changed) {
            nmo_face_t *nf = (nmo_face_t *)nmo_arena_alloc(
                scratch, (size_t)orig_fc * sizeof(*nf), alignof(nmo_face_t));
            uint16_t *ni = (uint16_t *)nmo_arena_alloc(
                scratch, (size_t)orig_fc * 3u * sizeof(uint16_t), alignof(uint16_t));
            if (!nf || !ni) {
                nmo_arena_destroy(scratch);
                return NMO_ERR_NOMEM;
            }
            for (uint32_t f = 0u; f < orig_fc; ++f) {
                uint32_t src = order[f];
                nf[f] = w_faces[src];
                ni[f * 3u + 0u] = w_fidx[src * 3u + 0u];
                ni[f * 3u + 1u] = w_fidx[src * 3u + 1u];
                ni[f * 3u + 2u] = w_fidx[src * 3u + 2u];
            }
            w_faces = nf;
            w_fidx = ni;
        }
    }

    /* Step 5: Vertex fetch optimization (first-use vertex remap) + cyclic min-index rotation. */
    if (opts.optimize_vertex_fetch && can_remap_verts) {
        uint32_t *remap = (uint32_t *)nmo_arena_alloc(
            scratch, (size_t)cur_vc * sizeof(uint32_t), alignof(uint32_t));
        uint32_t *inv = (uint32_t *)nmo_arena_alloc(
            scratch, (size_t)cur_vc * sizeof(uint32_t), alignof(uint32_t));
        if (!remap || !inv) {
            nmo_arena_destroy(scratch);
            return NMO_ERR_NOMEM;
        }
        for (uint32_t i = 0u; i < cur_vc; ++i) remap[i] = UINT32_MAX;

        uint32_t next_v = 0u;
        for (uint32_t k = 0u; k < orig_fc * 3u; ++k) {
            uint16_t old_v = w_fidx[k];
            if (remap[old_v] == UINT32_MAX) {
                inv[next_v] = old_v;
                remap[old_v] = next_v++;
            }
            w_fidx[k] = (uint16_t)remap[old_v];
        }
        for (uint32_t k = 0u; k < orig_lc * 2u; ++k) {
            uint16_t old_v = w_lidx[k];
            if (remap[old_v] == UINT32_MAX) {
                inv[next_v] = old_v;
                remap[old_v] = next_v++;
            }
            w_lidx[k] = (uint16_t)remap[old_v];
        }
        /* Keep any trailing unreferenced vertices when deduplicate_vertices was disabled. */
        for (uint32_t i = 0u; i < cur_vc; ++i) {
            if (remap[i] == UINT32_MAX) {
                inv[next_v] = i;
                remap[i] = next_v++;
            }
        }

        bool perm_changed = false;
        for (uint32_t i = 0u; i < cur_vc; ++i) {
            if (inv[i] != i) {
                perm_changed = true;
                break;
            }
        }
        if (perm_changed) {
            nmo_vertex_t *nv = (nmo_vertex_t *)nmo_arena_alloc(
                scratch, (size_t)cur_vc * sizeof(*nv), alignof(nmo_vertex_t));
            uint32_t *nc = (uint32_t *)nmo_arena_alloc(
                scratch, (size_t)cur_vc * sizeof(uint32_t), alignof(uint32_t));
            uint32_t *ns = (uint32_t *)nmo_arena_alloc(
                scratch, (size_t)cur_vc * sizeof(uint32_t), alignof(uint32_t));
            float *nw = w_weights != NULL
                ? (float *)nmo_arena_alloc(scratch, (size_t)cur_vc * sizeof(float), alignof(float))
                : NULL;
            if (!nv || !nc || !ns || (w_weights != NULL && !nw)) {
                nmo_arena_destroy(scratch);
                return NMO_ERR_NOMEM;
            }
            for (uint32_t ni = 0u; ni < cur_vc; ++ni) {
                uint32_t oi = inv[ni];
                nv[ni] = w_verts[oi];
                nc[ni] = w_colors[oi];
                ns[ni] = w_specs[oi];
                if (nw != NULL) nw[ni] = w_weights[oi];
            }
            for (uint32_t c = 0u; c < w_ch_count; ++c) {
                if (w_channels[c].uv_coords != NULL) {
                    nmo_vector2_t *nuv = (nmo_vector2_t *)nmo_arena_alloc(
                        scratch, (size_t)cur_vc * sizeof(*nuv), alignof(nmo_vector2_t));
                    if (!nuv) {
                        nmo_arena_destroy(scratch);
                        return NMO_ERR_NOMEM;
                    }
                    for (uint32_t ni = 0u; ni < cur_vc; ++ni) {
                        nuv[ni] = w_channels[c].uv_coords[inv[ni]];
                    }
                    w_channels[c].uv_coords = nuv;
                }
            }
            w_verts = nv;
            w_colors = nc;
            w_specs = ns;
            w_weights = nw;
        }

        for (uint32_t f = 0u; f < orig_fc; ++f) {
            opt_rotate_tri_min_first(&w_fidx[(size_t)f * 3u]);
        }
    }

    /* Step 6: Omit derivable vertex normals (save flag 0x04) after hard-edge-safe dedup. */
    bool normals_omitted = false;
    if (collider) {
        normals_omitted = !was_derived;
    } else if (opts.omit_derivable_normals &&
               orig_fc > 0u &&
               !w_zero_normals_stored &&
               (state->flags & (VXMESH_GENNORMALS | VXMESH_PROCEDURALPOS)) == 0u &&
               !opt_normals_all_zero(w_verts, cur_vc)) {
        if (is_prelit) {
            for (uint32_t i = 0u; i < cur_vc; ++i) {
                w_verts[i].normal = (nmo_vector_t){0.0f, 0.0f, 0.0f};
            }
            normals_omitted = true;
        } else if (opts.normal_tolerance >= 0.0f && isfinite(opts.normal_tolerance)) {
            nmo_vector_t *rebuilt = (nmo_vector_t *)nmo_arena_alloc(
                scratch, (size_t)cur_vc * sizeof(*rebuilt), alignof(nmo_vector_t));
            if (!rebuilt) {
                nmo_arena_destroy(scratch);
                return NMO_ERR_NOMEM;
            }
            nmo_mesh_state_t tmp = *state;
            tmp.vertex_count = cur_vc;
            tmp.vertices = w_verts;
            tmp.face_count = orig_fc;
            tmp.face_vertex_indices = w_fidx;
            status = nmo_mesh_build_vertex_normals(&tmp, rebuilt);
            if (status != NMO_OK) {
                nmo_arena_destroy(scratch);
                return status;
            }
            const float tol = opts.normal_tolerance;
            bool match = true;
            for (uint32_t i = 0u; i < cur_vc; ++i) {
                const nmo_vector_t *n = &w_verts[i].normal;
                const nmo_vector_t *r = &rebuilt[i];
                if (!isfinite(n->x) || !isfinite(n->y) || !isfinite(n->z) ||
                    fabsf(n->x - r->x) > tol ||
                    fabsf(n->y - r->y) > tol ||
                    fabsf(n->z - r->z) > tol) {
                    match = false;
                    break;
                }
            }
            if (match) {
                for (uint32_t i = 0u; i < cur_vc; ++i) {
                    w_verts[i].normal = (nmo_vector_t){0.0f, 0.0f, 0.0f};
                }
                normals_omitted = true;
            }
        }
    }

    /* Check whether the optimized candidate actually differs from `state` (strict idempotency). */
    nmo_mesh_state_t cand = *state;
    cand.vertex_count = cur_vc;
    cand.vertices = w_verts;
    cand.vertex_colors = w_colors;
    cand.vertex_specular = w_specs;
    if (w_weights != NULL) {
        cand.vertex_weights = w_weights;
        cand.vertex_weight_count = state->vertex_weight_count > 0u ? cur_vc : 0u;
    }
    cand.material_channel_count = w_ch_count;
    cand.material_channels = w_ch_count > 0u ? w_channels : NULL;
    cand.has_material_channels = w_has_channels ? 1u : 0u;
    cand.faces = w_faces;
    cand.face_vertex_indices = w_fidx;
    cand.line_indices = w_lidx;
    cand.material_group_count = cur_mgc;
    cand.material_groups = cur_mgc > 0u ? w_mgroups : NULL;
    cand.zero_normals_stored = w_zero_normals_stored;

    bool changed = !opt_mesh_states_equal(state, &cand);
    const uint32_t after_switches = opt_count_material_switches(w_faces, orig_fc);

    if (changed) {
        nmo_vertex_t *out_v = (nmo_vertex_t *)nmo_arena_alloc(
            arena, (size_t)cur_vc * sizeof(*out_v), alignof(nmo_vertex_t));
        uint32_t *out_c = (uint32_t *)nmo_arena_alloc(
            arena, (size_t)cur_vc * sizeof(uint32_t), alignof(uint32_t));
        uint32_t *out_s = (uint32_t *)nmo_arena_alloc(
            arena, (size_t)cur_vc * sizeof(uint32_t), alignof(uint32_t));
        float *out_w = w_weights != NULL
            ? (float *)nmo_arena_alloc(arena, (size_t)cur_vc * sizeof(float), alignof(float))
            : NULL;
        nmo_face_t *out_f = orig_fc > 0u
            ? (nmo_face_t *)nmo_arena_alloc(
                  arena, (size_t)orig_fc * sizeof(*out_f), alignof(nmo_face_t))
            : NULL;
        uint16_t *out_fi = orig_fc > 0u
            ? (uint16_t *)nmo_arena_alloc(
                  arena, (size_t)orig_fc * 3u * sizeof(uint16_t), alignof(uint16_t))
            : NULL;
        uint16_t *out_li = orig_lc > 0u
            ? (uint16_t *)nmo_arena_alloc(
                  arena, (size_t)orig_lc * 2u * sizeof(uint16_t), alignof(uint16_t))
            : NULL;
        nmo_material_group_t *out_mg = cur_mgc > 0u
            ? (nmo_material_group_t *)nmo_arena_alloc(
                  arena, (size_t)cur_mgc * sizeof(*out_mg), alignof(nmo_material_group_t))
            : NULL;
        nmo_material_channel_t *out_ch = w_ch_count > 0u
            ? (nmo_material_channel_t *)nmo_arena_alloc(
                  arena, (size_t)w_ch_count * sizeof(*out_ch), alignof(nmo_material_channel_t))
            : NULL;

        if (!out_v || !out_c || !out_s ||
            (w_weights != NULL && !out_w) ||
            (orig_fc > 0u && (!out_f || !out_fi)) ||
            (orig_lc > 0u && !out_li) ||
            (cur_mgc > 0u && !out_mg) ||
            (w_ch_count > 0u && !out_ch)) {
            nmo_arena_destroy(scratch);
            return NMO_ERR_NOMEM;
        }

        memcpy(out_v, w_verts, (size_t)cur_vc * sizeof(*out_v));
        memcpy(out_c, w_colors, (size_t)cur_vc * sizeof(uint32_t));
        memcpy(out_s, w_specs, (size_t)cur_vc * sizeof(uint32_t));
        if (out_w != NULL) memcpy(out_w, w_weights, (size_t)cur_vc * sizeof(float));
        if (out_f != NULL) memcpy(out_f, w_faces, (size_t)orig_fc * sizeof(*out_f));
        if (out_fi != NULL) memcpy(out_fi, w_fidx, (size_t)orig_fc * 3u * sizeof(uint16_t));
        if (out_li != NULL) memcpy(out_li, w_lidx, (size_t)orig_lc * 2u * sizeof(uint16_t));
        if (out_mg != NULL) memcpy(out_mg, w_mgroups, (size_t)cur_mgc * sizeof(*out_mg));
        for (uint32_t c = 0u; c < w_ch_count; ++c) {
            out_ch[c] = w_channels[c];
            if (w_channels[c].uv_coords != NULL && w_channels[c].uv_count > 0u) {
                nmo_vector2_t *uvs = (nmo_vector2_t *)nmo_arena_alloc(
                    arena, (size_t)w_channels[c].uv_count * sizeof(*uvs), alignof(nmo_vector2_t));
                if (!uvs) {
                    nmo_arena_destroy(scratch);
                    return NMO_ERR_NOMEM;
                }
                memcpy(uvs, w_channels[c].uv_coords, (size_t)w_channels[c].uv_count * sizeof(*uvs));
                out_ch[c].uv_coords = uvs;
            }
        }

        state->vertex_count = cur_vc;
        state->vertices = out_v;
        state->vertex_colors = out_c;
        state->vertex_specular = out_s;
        if (out_w != NULL) {
            state->vertex_weights = out_w;
            state->vertex_weight_count = state->vertex_weight_count > 0u ? cur_vc : 0u;
        }
        state->material_channel_count = w_ch_count;
        state->material_channels = out_ch;
        state->has_material_channels = w_has_channels ? 1u : 0u;
        state->faces = out_f;
        state->face_vertex_indices = out_fi;
        state->line_indices = out_li;
        state->material_group_count = cur_mgc;
        state->material_groups = out_mg;
        state->zero_normals_stored = w_zero_normals_stored;
        nmo_mesh_update_bounding_volumes(state);
        nmo_mesh_update_face_normals(state);
    }

    if (out_stats != NULL) {
        out_stats->modified = changed;
        out_stats->skipped = false;
        out_stats->vertices_after = cur_vc;
        out_stats->material_groups_after = cur_mgc;
        out_stats->material_switches_after = after_switches;
        out_stats->normals_omitted = changed && normals_omitted;
    }

    nmo_arena_destroy(scratch);
    return NMO_OK;
}

/* ============================================================================
 * Document-level mesh optimization and deduplication
 * ============================================================================ */

static bool opt_name_in_list(const char *name, const char *const *list, size_t count)
{
    if (name == NULL || list == NULL) {
        return false;
    }
    for (size_t i = 0u; i < count; ++i) {
        if (list[i] != NULL && strcmp(name, list[i]) == 0) {
            return true;
        }
    }
    return false;
}

static bool opt_id_set_contains(const nmo_object_id_t *sorted_ids, size_t count, nmo_object_id_t id)
{
    size_t lo = 0u;
    size_t hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2u;
        if (sorted_ids[mid] < id) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    return lo < count && sorted_ids[lo] == id;
}

static int opt_cmp_object_id(const void *a, const void *b)
{
    nmo_object_id_t ia = *(const nmo_object_id_t *)a;
    nmo_object_id_t ib = *(const nmo_object_id_t *)b;
    return (ia < ib) ? -1 : (ia > ib ? 1 : 0);
}

static nmo_status_t opt_collect_group_members(
    nmo_object_t *const *all_objs,
    size_t obj_count,
    const char *const *group_names,
    size_t group_name_count,
    nmo_object_id_t **out_ids,
    size_t *out_count)
{
    *out_ids = NULL;
    *out_count = 0u;
    if (group_names == NULL || group_name_count == 0u) {
        return NMO_OK;
    }

    size_t total = 0u;
    for (size_t i = 0u; i < obj_count; ++i) {
        nmo_object_t *obj = all_objs[i];
        if (!obj || obj->class_id != NMO_CID_GROUP) continue;
        if (!opt_name_in_list(nmo_object_get_name(obj), group_names, group_name_count)) continue;
        const nmo_group_state_t *gs = (const nmo_group_state_t *)nmo_object_get_state(obj);
        if (gs != NULL) {
            total += gs->object_ids.count;
        }
    }
    if (total == 0u) {
        return NMO_OK;
    }

    nmo_object_id_t *ids = (nmo_object_id_t *)malloc(total * sizeof(*ids));
    if (!ids) {
        return NMO_ERR_NOMEM;
    }
    size_t n = 0u;
    for (size_t i = 0u; i < obj_count; ++i) {
        nmo_object_t *obj = all_objs[i];
        if (!obj || obj->class_id != NMO_CID_GROUP) continue;
        if (!opt_name_in_list(nmo_object_get_name(obj), group_names, group_name_count)) continue;
        const nmo_group_state_t *gs = (const nmo_group_state_t *)nmo_object_get_state(obj);
        if (!gs || gs->object_ids.data == NULL) continue;
        const nmo_ref_t *refs = (const nmo_ref_t *)gs->object_ids.data;
        for (size_t k = 0u; k < gs->object_ids.count; ++k) {
            nmo_object_id_t rid = nmo_ref_runtime_id(&refs[k]);
            if (rid != NMO_OBJECT_ID_NONE) {
                ids[n++] = rid;
            }
        }
    }
    if (n == 0u) {
        free(ids);
        return NMO_OK;
    }
    qsort(ids, n, sizeof(*ids), opt_cmp_object_id);
    size_t uniq = 1u;
    for (size_t i = 1u; i < n; ++i) {
        if (ids[i] != ids[uniq - 1u]) {
            ids[uniq++] = ids[i];
        }
    }
    *out_ids = ids;
    *out_count = uniq;
    return NMO_OK;
}

static bool opt_is_3dentity_object(
    const nmo_type_registry_t *registry,
    const nmo_object_t *obj)
{
    if (!obj) return false;
    nmo_guid_t guid = nmo_object_get_type_guid(obj);
    if (nmo_guid_is_null(guid)) {
        return obj->class_id == NMO_CID_3DENTITY || obj->class_id == NMO_CID_3DOBJECT;
    }
    if (!registry) return false;
    const nmo_type_descriptor_t *ent_type =
        nmo_type_query_find_by_class_id(registry, NMO_CID_3DENTITY);
    if (!ent_type) return false;
    return nmo_type_query_object_get_ancestor_state_by_guid(
               registry, (nmo_object_t *)obj, ent_type->guid) != NULL;
}

static nmo_3dentity_state_t *opt_get_3dentity_state(
    const nmo_type_registry_t *registry,
    const nmo_type_descriptor_t *ent_type,
    nmo_object_t *obj)
{
    if (!obj) return NULL;
    if (nmo_guid_is_null(nmo_object_get_type_guid(obj))) {
        if (obj->class_id == NMO_CID_3DENTITY || obj->class_id == NMO_CID_3DOBJECT) {
            return (nmo_3dentity_state_t *)nmo_object_get_state(obj);
        }
        return NULL;
    }
    if (!registry || !ent_type) return NULL;
    return (nmo_3dentity_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(
        registry, obj, ent_type->guid);
}

typedef struct opt_incoming_check {
    const nmo_type_registry_t *registry;
    bool has_non_entity_ref;
} opt_incoming_check_t;

static bool opt_incoming_visitor(const nmo_object_refs_edge_t *edge, void *user)
{
    opt_incoming_check_t *chk = (opt_incoming_check_t *)user;
    if (edge == NULL || !edge->is_incoming) {
        return true;
    }
    if (!opt_is_3dentity_object(chk->registry, edge->peer)) {
        chk->has_non_entity_ref = true;
        return false;
    }
    return true;
}

typedef struct opt_mesh_entry {
    nmo_object_t *obj;
    nmo_mesh_state_t *state;
    nmo_object_id_t id;
    uint32_t owner_count;
    bool keep_unique;
    bool all_owners_collider;
    bool has_non_entity_ref;
    bool has_skin;
    bool shareable;
    uint64_t hash;
    nmo_object_id_t canonical_id;
} opt_mesh_entry_t;

static int opt_find_mesh_entry(const opt_mesh_entry_t *entries, size_t count, nmo_object_id_t id)
{
    for (size_t i = 0u; i < count; ++i) {
        if (entries[i].id == id) {
            return (int)i;
        }
    }
    return -1;
}

nmo_status_t nmo_document_optimize_meshes(
    nmo_document_t *document,
    const nmo_document_optimize_options_t *options,
    nmo_document_optimize_stats_t *out_stats)
{
    if (out_stats != NULL) {
        memset(out_stats, 0, sizeof(*out_stats));
    }
    if (document == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_document_optimize_options_t opts = options != NULL
        ? *options
        : nmo_document_optimize_options_default();

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_arena_t *doc_arena = nmo_document_internal_arena(document);
    nmo_context_t *ctx = nmo_document_get_context(document);
    const nmo_type_registry_t *registry = ctx ? nmo_context_get_type_registry(ctx) : NULL;
    const nmo_type_descriptor_t *ent_type = registry
        ? nmo_type_query_find_by_class_id(registry, NMO_CID_3DENTITY)
        : NULL;
    if (!repo || !doc_arena) {
        return NMO_ERR_INVALID_STATE;
    }

    size_t obj_count = 0u;
    nmo_object_t **all_objs = nmo_object_repository_get_all(repo, &obj_count);
    if (obj_count == 0u || all_objs == NULL) {
        return NMO_OK;
    }

    size_t mesh_count = 0u;
    for (size_t i = 0u; i < obj_count; ++i) {
        if (all_objs[i] && all_objs[i]->class_id == NMO_CID_MESH &&
            nmo_object_get_state(all_objs[i]) != NULL) {
            mesh_count++;
        }
    }
    if (mesh_count == 0u) {
        return NMO_OK;
    }

    nmo_status_t status = NMO_OK;
    nmo_object_id_t *unique_eids = NULL;
    size_t unique_eid_count = 0u;
    nmo_object_id_t *collider_eids = NULL;
    size_t collider_eid_count = 0u;
    opt_mesh_entry_t *entries = NULL;
    nmo_object_id_t *dup_ids = NULL;
    size_t *hash_table = NULL;
    nmo_document_edit_t *edit = NULL;

    status = opt_collect_group_members(
        all_objs, obj_count, opts.keep_unique_groups, opts.keep_unique_group_count,
        &unique_eids, &unique_eid_count);
    if (status != NMO_OK) goto cleanup;

    status = opt_collect_group_members(
        all_objs, obj_count, opts.collider_groups, opts.collider_group_count,
        &collider_eids, &collider_eid_count);
    if (status != NMO_OK) goto cleanup;

    entries = (opt_mesh_entry_t *)calloc(mesh_count, sizeof(*entries));
    if (!entries) {
        status = NMO_ERR_NOMEM;
        goto cleanup;
    }

    size_t mi = 0u;
    for (size_t i = 0u; i < obj_count; ++i) {
        nmo_object_t *obj = all_objs[i];
        if (!obj || obj->class_id != NMO_CID_MESH) continue;
        nmo_mesh_state_t *ms = (nmo_mesh_state_t *)nmo_object_get_state(obj);
        if (!ms) continue;
        entries[mi].obj = obj;
        entries[mi].state = ms;
        entries[mi].id = nmo_object_get_id(obj);
        entries[mi].all_owners_collider = (collider_eid_count > 0u);
        entries[mi].canonical_id = entries[mi].id;
        mi++;
    }

    /* Map CK3dEntity ownership, keep-unique groups, collider groups, and skinning. */
    for (size_t i = 0u; i < obj_count; ++i) {
        nmo_object_t *obj = all_objs[i];
        nmo_3dentity_state_t *es = opt_get_3dentity_state(registry, ent_type, obj);
        if (!es) continue;
        nmo_object_id_t eid = nmo_object_get_id(obj);
        const bool is_unique = opt_id_set_contains(unique_eids, unique_eid_count, eid);
        const bool is_collider = opt_id_set_contains(collider_eids, collider_eid_count, eid);
        const bool has_skin = es->skin != NULL;

        nmo_object_id_t cur_mid = nmo_ref_runtime_id(&es->current_mesh);
        if (cur_mid != NMO_OBJECT_ID_NONE) {
            int idx = opt_find_mesh_entry(entries, mesh_count, cur_mid);
            if (idx >= 0) {
                entries[idx].owner_count++;
                if (is_unique) entries[idx].keep_unique = true;
                if (!is_collider) entries[idx].all_owners_collider = false;
                if (has_skin) entries[idx].has_skin = true;
            }
        }
        for (uint32_t k = 0u; es->mesh_ids != NULL && k < es->mesh_count; ++k) {
            nmo_object_id_t mid = nmo_ref_runtime_id(&es->mesh_ids[k]);
            if (mid == NMO_OBJECT_ID_NONE || mid == cur_mid) continue;
            int idx = opt_find_mesh_entry(entries, mesh_count, mid);
            if (idx >= 0) {
                entries[idx].owner_count++;
                if (is_unique) entries[idx].keep_unique = true;
                if (!is_collider) entries[idx].all_owners_collider = false;
                if (has_skin) entries[idx].has_skin = true;
            }
        }
    }

    /* Check incoming references so meshes directly referenced by behaviors/parameters/etc.
     * are never collapsed into colliders or deduplicated away. */
    for (size_t i = 0u; i < mesh_count; ++i) {
        opt_incoming_check_t chk = {.registry = registry, .has_non_entity_ref = false};
        nmo_status_t rstat = nmo_object_refs_iterate(
            document, entries[i].id, NMO_OBJECT_REFS_INCOMING, opt_incoming_visitor, &chk, NULL);
        if (rstat != NMO_OK || chk.has_non_entity_ref) {
            entries[i].has_non_entity_ref = true;
        }
    }

    status = nmo_document_edit_begin(document, "optimize meshes", &edit);
    if (status != NMO_OK) goto cleanup;

    nmo_document_optimize_stats_t stats;
    memset(&stats, 0, sizeof(stats));
    bool any_edit = false;
    bool any_ref_edit = false;

    for (size_t i = 0u; i < mesh_count; ++i) {
        opt_mesh_entry_t *e = &entries[i];
        stats.meshes_visited++;
        if (e->has_skin) {
            stats.meshes_skipped++;
            stats.vertices_before += e->state->vertex_count;
            stats.vertices_after += e->state->vertex_count;
            stats.material_groups_before += e->state->material_group_count;
            stats.material_groups_after += e->state->material_group_count;
            uint32_t sw = opt_count_material_switches(e->state->faces, e->state->face_count);
            stats.material_switches_before += sw;
            stats.material_switches_after += sw;
            continue;
        }

        nmo_mesh_optimize_options_t mopts = opts.mesh;
        if (e->owner_count > 0u && e->all_owners_collider &&
            !e->keep_unique && !e->has_non_entity_ref &&
            e->state->beobject.scripts.count == 0u) {
            mopts.collider_only = true;
        }

        nmo_mesh_state_t before = *e->state;
        nmo_mesh_optimize_stats_t mstats;
        status = nmo_mesh_optimize(e->state, doc_arena, &mopts, &mstats);
        if (status != NMO_OK) {
            *e->state = before;
            goto rollback;
        }
        stats.vertices_before += mstats.vertices_before;
        stats.vertices_after += mstats.vertices_after;
        stats.material_groups_before += mstats.material_groups_before;
        stats.material_groups_after += mstats.material_groups_after;
        stats.material_switches_before += mstats.material_switches_before;
        stats.material_switches_after += mstats.material_switches_after;
        if (mstats.skipped) {
            stats.meshes_skipped++;
        }
        if (mstats.modified) {
            /* Snapshot original state & chunk for rollback before keeping the update. */
            nmo_mesh_state_t after = *e->state;
            *e->state = before;
            status = nmo_document_edit_snapshot_bytes(edit, e->state, sizeof(*e->state));
            if (status == NMO_OK) {
                status = nmo_document_edit_snapshot_object_chunk(edit, e->id);
            }
            if (status != NMO_OK) goto rollback;
            *e->state = after;
            status = nmo_object_set_chunk(e->obj, NULL);
            if (status != NMO_OK) goto rollback;
            any_edit = true;
            if (mstats.material_groups_after != mstats.material_groups_before || mopts.collider_only) {
                any_ref_edit = true;
            }
            stats.meshes_modified++;
            if (mstats.normals_omitted) {
                stats.meshes_normals_omitted++;
            }
        }
    }

    /* Deduplicate identical shareable CKMesh objects across entities. */
    if (opts.deduplicate_meshes && mesh_count > 1u) {
        size_t cap = opt_next_pow2(mesh_count * 2u);
        size_t mask = cap - 1u;
        hash_table = (size_t *)calloc(cap, sizeof(size_t)); /* entry index + 1 */
        dup_ids = (nmo_object_id_t *)malloc(mesh_count * sizeof(*dup_ids));
        if (!hash_table || !dup_ids) {
            status = NMO_ERR_NOMEM;
            goto rollback;
        }

        size_t dup_count = 0u;
        for (size_t i = 0u; i < mesh_count; ++i) {
            opt_mesh_entry_t *e = &entries[i];
            if (e->owner_count == 0u || e->keep_unique || e->has_non_entity_ref || e->has_skin ||
                e->state->beobject.scripts.count > 0u ||
                e->state->beobject.attributes.count > 0u ||
                e->state->beobject.legacy_attributes.count > 0u) {
                continue;
            }
            e->shareable = true;
            e->hash = nmo_mesh_content_hash(e->state);
            size_t slot = (size_t)e->hash & mask;
            for (;;) {
                size_t stored = hash_table[slot];
                if (stored == 0u) {
                    hash_table[slot] = i + 1u;
                    break;
                }
                opt_mesh_entry_t *canon = &entries[stored - 1u];
                if (canon->hash == e->hash &&
                    nmo_object_get_flags(canon->obj) == nmo_object_get_flags(e->obj) &&
                    opt_mesh_states_equal(canon->state, e->state)) {
                    e->canonical_id = canon->id;
                    dup_ids[dup_count++] = e->id;
                    break;
                }
                slot = (slot + 1u) & mask;
            }
        }

        if (dup_count > 0u) {
            /* Rebind every CK3dEntity referencing a duplicate mesh to its canonical mesh. */
            for (size_t i = 0u; i < obj_count; ++i) {
                nmo_object_t *obj = all_objs[i];
                nmo_3dentity_state_t *es = opt_get_3dentity_state(registry, ent_type, obj);
                if (!es) continue;

                bool ent_needs_edit = false;
                nmo_object_id_t cur_mid = nmo_ref_runtime_id(&es->current_mesh);
                nmo_object_id_t new_cur = cur_mid;
                if (cur_mid != NMO_OBJECT_ID_NONE) {
                    int idx = opt_find_mesh_entry(entries, mesh_count, cur_mid);
                    if (idx >= 0 && entries[idx].canonical_id != cur_mid) {
                        new_cur = entries[idx].canonical_id;
                        ent_needs_edit = true;
                    }
                }
                for (uint32_t k = 0u; es->mesh_ids != NULL && k < es->mesh_count; ++k) {
                    nmo_object_id_t mid = nmo_ref_runtime_id(&es->mesh_ids[k]);
                    if (mid == NMO_OBJECT_ID_NONE) continue;
                    int idx = opt_find_mesh_entry(entries, mesh_count, mid);
                    if (idx >= 0 && entries[idx].canonical_id != mid) {
                        ent_needs_edit = true;
                        break;
                    }
                }
                if (!ent_needs_edit) continue;

                status = nmo_document_edit_snapshot_bytes(edit, es, sizeof(*es));
                if (status == NMO_OK && es->mesh_ids != NULL && es->mesh_count > 0u) {
                    status = nmo_document_edit_snapshot_bytes(
                        edit, es->mesh_ids, (size_t)es->mesh_count * sizeof(nmo_ref_t));
                }
                if (status == NMO_OK) {
                    status = nmo_document_edit_snapshot_object_chunk(edit, nmo_object_get_id(obj));
                }
                if (status != NMO_OK) goto rollback;

                if (new_cur != cur_mid) {
                    es->current_mesh = nmo_ref_from_id(new_cur);
                }
                for (uint32_t k = 0u; es->mesh_ids != NULL && k < es->mesh_count; ++k) {
                    nmo_object_id_t mid = nmo_ref_runtime_id(&es->mesh_ids[k]);
                    if (mid == NMO_OBJECT_ID_NONE) continue;
                    int idx = opt_find_mesh_entry(entries, mesh_count, mid);
                    if (idx >= 0 && entries[idx].canonical_id != mid) {
                        es->mesh_ids[k] = nmo_ref_from_id(entries[idx].canonical_id);
                    }
                }
                status = nmo_object_set_chunk(obj, NULL);
                if (status != NMO_OK) goto rollback;
                any_edit = true;
                any_ref_edit = true;
            }

            nmo_document_edit_mark(
                edit, NMO_DOCUMENT_EDIT_OBJECT_STATE | NMO_DOCUMENT_EDIT_REFERENCES);

            size_t destroyed = 0u;
            status = nmo_object_edit_destroy(edit, dup_ids, dup_count, 0u, &destroyed);
            if (status != NMO_OK) goto rollback;
            stats.meshes_deduplicated = destroyed;
            any_edit = true;
            any_ref_edit = true;
        }
    }

    if (any_edit) {
        nmo_document_edit_mark(
            edit,
            NMO_DOCUMENT_EDIT_OBJECT_STATE |
                (any_ref_edit ? NMO_DOCUMENT_EDIT_REFERENCES : 0u));
    }

    status = nmo_document_edit_commit(edit);
    edit = NULL;
    if (status != NMO_OK) goto cleanup;

    if (out_stats != NULL) {
        *out_stats = stats;
    }
    goto cleanup;

rollback:
    if (edit != NULL) {
        (void)nmo_document_edit_rollback(edit);
        edit = NULL;
    }

cleanup:
    free(hash_table);
    free(dup_ids);
    free(entries);
    free(collider_eids);
    free(unique_eids);
    return status;
}

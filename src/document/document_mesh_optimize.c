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

static inline void *opt_arena_array(
    nmo_arena_t *arena, size_t count, size_t elem_size, size_t alignment)
{
    size_t total = 0u;
    if (!nmo_safe_mul_size(count, elem_size, &total)) {
        return NULL;
    }
    return nmo_arena_alloc(arena, total, alignment);
}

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
    if (a->state != b->state) return false;
    if (a->state == NMO_REF_NONE) return true;
    return a->state == NMO_REF_RESOLVED ? (a->id == b->id) : (a->raw_id == b->raw_id);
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

static inline bool opt_vec2_bits_equal(const nmo_vector2_t *a, const nmo_vector2_t *b)
{
    return opt_raw_f32_bits(a->x) == opt_raw_f32_bits(b->x) &&
           opt_raw_f32_bits(a->y) == opt_raw_f32_bits(b->y);
}

static inline bool opt_vec3_bits_equal(const nmo_vector_t *a, const nmo_vector_t *b)
{
    return opt_raw_f32_bits(a->x) == opt_raw_f32_bits(b->x) &&
           opt_raw_f32_bits(a->y) == opt_raw_f32_bits(b->y) &&
           opt_raw_f32_bits(a->z) == opt_raw_f32_bits(b->z);
}

static uint32_t opt_count_material_switches(const nmo_face_t *faces, uint32_t face_count)
{
    if (faces == NULL || face_count <= 1u) return 0u;
    uint32_t switches = 0u;
    uint32_t prev = faces[0].material_group_idx;
    for (uint32_t f = 1u; f < face_count; ++f) {
        if (faces[f].material_group_idx != prev) {
            switches++;
            prev = faces[f].material_group_idx;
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

/* ============================================================================
 * Hashing & equality
 * ============================================================================ */

uint64_t nmo_mesh_content_hash(const nmo_mesh_state_t *state)
{
    uint64_t h = 1469598103934665603ULL;
    if (state == NULL) return h;

    h = opt_fnv_u32(h, state->flags);
    h = opt_fnv_u32(h, state->vertex_count);
    h = opt_fnv_u32(h, state->face_count);
    h = opt_fnv_u32(h, state->line_count);
    h = opt_fnv_u32(h, state->material_group_count);
    h = opt_fnv_u32(h, state->material_channel_count);
    h = opt_fnv_u32(h, state->vertex_weight_count);
    h = opt_fnv_u32(h, state->zero_normals_stored ? 1u : 0u);
    h = opt_fnv_u32(h, (uint32_t)state->has_material_groups);
    h = opt_fnv_u32(h, (uint32_t)state->has_material_channels);
    h = opt_fnv_u32(h, state->has_progressive_mesh ? 1u : 0u);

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
        for (size_t f = 0u; f < (size_t)state->face_count; ++f) {
            uint32_t i0 = state->face_vertex_indices[f * 3u + 0u];
            uint32_t i1 = state->face_vertex_indices[f * 3u + 1u];
            uint32_t i2 = state->face_vertex_indices[f * 3u + 2u];
            h = opt_fnv_u32(h, i0 | (i1 << 16));
            h = opt_fnv_u32(h, i2 | ((state->faces[f].material_group_idx & 0xFFFFu) << 16));
            h = opt_fnv_u32(h, (uint32_t)state->faces[f].channel_mask);
        }
    }
    if (state->line_indices != NULL) {
        for (size_t l = 0u; l < (size_t)state->line_count; ++l) {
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

/* Compares serialized geometry & material fields bitwise (independent of CKBeObject scripts/attrs
 * so in-place optimization stays strictly idempotent even on scripted meshes). */
static bool opt_mesh_geometry_equal(const nmo_mesh_state_t *a, const nmo_mesh_state_t *b)
{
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
            memcmp(a->vertex_colors, b->vertex_colors, (size_t)a->vertex_count * sizeof(uint32_t)) != 0) {
            return false;
        }
        if ((a->vertex_specular == NULL) != (b->vertex_specular == NULL)) return false;
        if (a->vertex_specular != NULL &&
            memcmp(a->vertex_specular, b->vertex_specular, (size_t)a->vertex_count * sizeof(uint32_t)) != 0) {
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

static bool opt_mesh_states_equal(const nmo_mesh_state_t *a, const nmo_mesh_state_t *b)
{
    return opt_beobject_metadata_equal(&a->beobject, &b->beobject) &&
           opt_mesh_geometry_equal(a, b);
}

/* ============================================================================
 * Scratch working mesh & per-stage optimization helpers
 * ============================================================================ */

typedef struct opt_work_mesh {
    uint32_t vc;
    uint32_t fc;
    uint32_t lc;
    uint32_t mgc;
    uint32_t ch_count;
    bool has_channels;
    bool zero_normals_stored;
    bool clear_weights;
    bool weights_had_explicit_count;
    bool can_remap_verts;
    bool mat_indices_valid;
    bool is_prelit;
    bool was_derived;
    bool collider;
    nmo_vertex_t *verts;
    uint32_t *colors;
    uint32_t *specs;
    float *weights;
    nmo_material_channel_t *channels;
    nmo_face_t *faces;
    uint16_t *fidx;
    uint16_t *lidx;
    nmo_material_group_t *mgroups;
} opt_work_mesh_t;

static nmo_status_t opt_gather_vertices(
    nmo_arena_t *scratch, opt_work_mesh_t *w, const uint32_t *new_to_old, uint32_t new_vc)
{
    nmo_vertex_t *nv = (nmo_vertex_t *)opt_arena_array(
        scratch, new_vc, sizeof(*nv), alignof(nmo_vertex_t));
    uint32_t *nc = (uint32_t *)opt_arena_array(
        scratch, new_vc, sizeof(uint32_t), alignof(uint32_t));
    uint32_t *ns = (uint32_t *)opt_arena_array(
        scratch, new_vc, sizeof(uint32_t), alignof(uint32_t));
    float *nw = w->weights != NULL
        ? (float *)opt_arena_array(scratch, new_vc, sizeof(float), alignof(float))
        : NULL;
    if (!nv || !nc || !ns || (w->weights != NULL && !nw)) {
        return NMO_ERR_NOMEM;
    }

    for (uint32_t ni = 0u; ni < new_vc; ++ni) {
        uint32_t oi = new_to_old[ni];
        nv[ni] = w->verts[oi];
        nc[ni] = w->colors[oi];
        ns[ni] = w->specs[oi];
        if (nw != NULL) nw[ni] = w->weights[oi];
    }
    for (uint32_t c = 0u; c < w->ch_count; ++c) {
        if (w->channels[c].uv_coords != NULL) {
            nmo_vector2_t *nuv = (nmo_vector2_t *)opt_arena_array(
                scratch, new_vc, sizeof(*nuv), alignof(nmo_vector2_t));
            if (!nuv) return NMO_ERR_NOMEM;
            for (uint32_t ni = 0u; ni < new_vc; ++ni) {
                nuv[ni] = w->channels[c].uv_coords[new_to_old[ni]];
            }
            w->channels[c].uv_coords = nuv;
            w->channels[c].uv_count = new_vc;
        }
    }

    w->verts = nv;
    w->colors = nc;
    w->specs = ns;
    w->weights = nw;
    w->vc = new_vc;
    return NMO_OK;
}

static nmo_status_t opt_work_init(
    nmo_arena_t *scratch,
    const nmo_mesh_state_t *state,
    bool collider,
    bool can_remap_verts,
    bool mat_indices_valid,
    bool has_weights,
    opt_work_mesh_t *w)
{
    memset(w, 0, sizeof(*w));
    const uint32_t vc = state->vertex_count;
    const uint32_t fc = state->face_count;
    const uint32_t lc = state->line_count;
    const uint32_t mgc = state->material_group_count;

    w->vc = vc;
    w->fc = fc;
    w->lc = lc;
    w->mgc = mgc;
    w->can_remap_verts = can_remap_verts;
    w->mat_indices_valid = mat_indices_valid;
    w->is_prelit = (state->flags & VXMESH_PRELITMODE) != 0u;
    w->was_derived = nmo_mesh_normals_are_derived(state);
    w->collider = collider;
    w->zero_normals_stored = collider ? false : state->zero_normals_stored;
    w->clear_weights = collider && state->vertex_weights != NULL;
    w->weights_had_explicit_count = state->vertex_weight_count > 0u;

    const bool keep_weights = !collider && has_weights && can_remap_verts;
    w->ch_count = collider ? 0u : state->material_channel_count;
    w->has_channels = collider ? false : (state->has_material_channels != 0u);

    w->verts = (nmo_vertex_t *)opt_arena_array(scratch, vc, sizeof(*w->verts), alignof(nmo_vertex_t));
    w->colors = (uint32_t *)opt_arena_array(scratch, vc, sizeof(uint32_t), alignof(uint32_t));
    w->specs = (uint32_t *)opt_arena_array(scratch, vc, sizeof(uint32_t), alignof(uint32_t));
    w->weights = keep_weights
        ? (float *)opt_arena_array(scratch, vc, sizeof(float), alignof(float))
        : NULL;
    w->channels = w->ch_count > 0u
        ? (nmo_material_channel_t *)opt_arena_array(
              scratch, w->ch_count, sizeof(*w->channels), alignof(nmo_material_channel_t))
        : NULL;
    w->faces = fc > 0u
        ? (nmo_face_t *)opt_arena_array(scratch, fc, sizeof(*w->faces), alignof(nmo_face_t))
        : NULL;
    w->fidx = fc > 0u
        ? (uint16_t *)opt_arena_array(scratch, (size_t)fc * 3u, sizeof(uint16_t), alignof(uint16_t))
        : NULL;
    w->lidx = lc > 0u
        ? (uint16_t *)opt_arena_array(scratch, (size_t)lc * 2u, sizeof(uint16_t), alignof(uint16_t))
        : NULL;
    w->mgroups = mgc > 0u
        ? (nmo_material_group_t *)opt_arena_array(
              scratch, mgc, sizeof(*w->mgroups), alignof(nmo_material_group_t))
        : NULL;

    if (!w->verts || !w->colors || !w->specs ||
        (keep_weights && !w->weights) ||
        (w->ch_count > 0u && !w->channels) ||
        (fc > 0u && (!w->faces || !w->fidx)) ||
        (lc > 0u && !w->lidx) ||
        (mgc > 0u && !w->mgroups)) {
        return NMO_ERR_NOMEM;
    }

    for (uint32_t i = 0u; i < vc; ++i) {
        w->verts[i].position.x = opt_canon_f32(state->vertices[i].position.x);
        w->verts[i].position.y = opt_canon_f32(state->vertices[i].position.y);
        w->verts[i].position.z = opt_canon_f32(state->vertices[i].position.z);
        if (collider) {
            w->verts[i].normal = (nmo_vector_t){0.0f, 0.0f, 0.0f};
            w->verts[i].uv = (nmo_vector2_t){0.0f, 0.0f};
            w->colors[i] = DEFAULT_VERTEX_COLOR;
            w->specs[i] = DEFAULT_VERTEX_SPECULAR;
        } else {
            w->verts[i].normal.x = opt_canon_f32(state->vertices[i].normal.x);
            w->verts[i].normal.y = opt_canon_f32(state->vertices[i].normal.y);
            w->verts[i].normal.z = opt_canon_f32(state->vertices[i].normal.z);
            w->verts[i].uv.x = opt_canon_f32(state->vertices[i].uv.x);
            w->verts[i].uv.y = opt_canon_f32(state->vertices[i].uv.y);
            w->colors[i] = state->vertex_colors ? state->vertex_colors[i] : DEFAULT_VERTEX_COLOR;
            w->specs[i] = state->vertex_specular ? state->vertex_specular[i] : DEFAULT_VERTEX_SPECULAR;
        }
        if (w->weights != NULL) {
            w->weights[i] = opt_canon_f32(state->vertex_weights[i]);
        }
    }
    if (w->ch_count > 0u) {
        memcpy(w->channels, state->material_channels, (size_t)w->ch_count * sizeof(*w->channels));
        for (uint32_t c = 0u; c < w->ch_count; ++c) {
            uint32_t uc = w->channels[c].uv_count;
            if (w->channels[c].uv_coords != NULL && uc > 0u) {
                nmo_vector2_t *uvs = (nmo_vector2_t *)opt_arena_array(
                    scratch, uc, sizeof(*uvs), alignof(nmo_vector2_t));
                if (!uvs) return NMO_ERR_NOMEM;
                for (uint32_t i = 0u; i < uc; ++i) {
                    uvs[i].x = opt_canon_f32(state->material_channels[c].uv_coords[i].x);
                    uvs[i].y = opt_canon_f32(state->material_channels[c].uv_coords[i].y);
                }
                w->channels[c].uv_coords = uvs;
            }
        }
    }
    if (fc > 0u) {
        memcpy(w->faces, state->faces, (size_t)fc * sizeof(*w->faces));
        if (collider) {
            for (uint32_t f = 0u; f < fc; ++f) {
                w->faces[f].channel_mask = 0xFFFFu;
            }
        }
        memcpy(w->fidx, state->face_vertex_indices, (size_t)fc * 3u * sizeof(uint16_t));
    }
    if (lc > 0u) {
        memcpy(w->lidx, state->line_indices, (size_t)lc * 2u * sizeof(uint16_t));
    }
    if (mgc > 0u) {
        memcpy(w->mgroups, state->material_groups, (size_t)mgc * sizeof(*w->mgroups));
    }
    return NMO_OK;
}

typedef struct opt_vkey_ctx {
    const opt_work_mesh_t *w;
    const nmo_vector_t *eff_normals;
    bool pos_only;
    bool ignore_normal;
} opt_vkey_ctx_t;

static uint64_t opt_vertex_hash(const opt_vkey_ctx_t *ctx, uint32_t i)
{
    const opt_work_mesh_t *w = ctx->w;
    const nmo_vertex_t *v = &w->verts[i];
    uint64_t h = 1469598103934665603ULL;
    h = opt_fnv_f32(h, v->position.x);
    h = opt_fnv_f32(h, v->position.y);
    h = opt_fnv_f32(h, v->position.z);
    if (ctx->pos_only) return h;

    h = opt_fnv_f32(h, v->uv.x);
    h = opt_fnv_f32(h, v->uv.y);
    if (!ctx->ignore_normal) {
        const nmo_vector_t *n = ctx->eff_normals ? &ctx->eff_normals[i] : &v->normal;
        h = opt_fnv_f32(h, n->x);
        h = opt_fnv_f32(h, n->y);
        h = opt_fnv_f32(h, n->z);
    }
    h = opt_fnv_u32(h, w->colors[i]);
    h = opt_fnv_u32(h, w->specs[i]);
    if (w->weights != NULL) h = opt_fnv_f32(h, w->weights[i]);
    for (uint32_t c = 0u; c < w->ch_count; ++c) {
        if (w->channels[c].uv_coords != NULL) {
            h = opt_fnv_f32(h, w->channels[c].uv_coords[i].x);
            h = opt_fnv_f32(h, w->channels[c].uv_coords[i].y);
        }
    }
    return h;
}

static bool opt_vertex_equal(const opt_vkey_ctx_t *ctx, uint32_t a, uint32_t b)
{
    const opt_work_mesh_t *w = ctx->w;
    const nmo_vertex_t *va = &w->verts[a];
    const nmo_vertex_t *vb = &w->verts[b];
    if (!opt_vec3_bits_equal(&va->position, &vb->position)) return false;
    if (ctx->pos_only) return true;
    if (!opt_vec2_bits_equal(&va->uv, &vb->uv)) return false;
    if (!ctx->ignore_normal) {
        const nmo_vector_t *na = ctx->eff_normals ? &ctx->eff_normals[a] : &va->normal;
        const nmo_vector_t *nb = ctx->eff_normals ? &ctx->eff_normals[b] : &vb->normal;
        if (!opt_vec3_bits_equal(na, nb)) return false;
    }
    if (w->colors[a] != w->colors[b] || w->specs[a] != w->specs[b]) return false;
    if (w->weights != NULL &&
        opt_raw_f32_bits(w->weights[a]) != opt_raw_f32_bits(w->weights[b])) {
        return false;
    }
    for (uint32_t c = 0u; c < w->ch_count; ++c) {
        if (w->channels[c].uv_coords != NULL &&
            !opt_vec2_bits_equal(&w->channels[c].uv_coords[a], &w->channels[c].uv_coords[b])) {
            return false;
        }
    }
    return true;
}

static nmo_status_t opt_dedup_vertices(
    nmo_arena_t *scratch, const nmo_mesh_state_t *base, opt_work_mesh_t *w)
{
    const uint32_t vc = w->vc;
    const size_t fidx_count = (size_t)w->fc * 3u;
    const size_t lidx_count = (size_t)w->lc * 2u;

    uint8_t *ref_mask = (uint8_t *)opt_arena_array(scratch, vc, 1u, 1u);
    uint16_t *old_to_new = (uint16_t *)opt_arena_array(
        scratch, vc, sizeof(uint16_t), alignof(uint16_t));
    uint32_t *new_to_old = (uint32_t *)opt_arena_array(
        scratch, vc, sizeof(uint32_t), alignof(uint32_t));
    if (!ref_mask || !old_to_new || !new_to_old) return NMO_ERR_NOMEM;

    memset(ref_mask, 0, vc);
    for (size_t i = 0u; i < fidx_count; ++i) ref_mask[w->fidx[i]] = 1u;
    for (size_t i = 0u; i < lidx_count; ++i) ref_mask[w->lidx[i]] = 1u;

    /* For already-derived normal meshes, hash BuildNormals() so split hard edges stay split. */
    nmo_vector_t *eff_normals = NULL;
    if (!w->collider && !w->is_prelit && w->was_derived && w->fc > 0u) {
        eff_normals = (nmo_vector_t *)opt_arena_array(
            scratch, vc, sizeof(*eff_normals), alignof(nmo_vector_t));
        if (!eff_normals) return NMO_ERR_NOMEM;
        nmo_mesh_state_t tmp = *base;
        tmp.vertex_count = vc;
        tmp.vertices = w->verts;
        tmp.face_count = w->fc;
        tmp.face_vertex_indices = w->fidx;
        NMO_RETURN_IF_ERROR(nmo_mesh_build_vertex_normals(&tmp, eff_normals));
        for (uint32_t i = 0u; i < vc; ++i) {
            eff_normals[i].x = opt_canon_f32(eff_normals[i].x);
            eff_normals[i].y = opt_canon_f32(eff_normals[i].y);
            eff_normals[i].z = opt_canon_f32(eff_normals[i].z);
        }
    }

    opt_vkey_ctx_t kctx = {
        .w = w,
        .eff_normals = eff_normals,
        .pos_only = w->collider,
        .ignore_normal = w->collider || w->is_prelit,
    };

    size_t cap = opt_next_pow2((size_t)vc * 2u);
    uint32_t *table = (uint32_t *)opt_arena_array(scratch, cap, sizeof(uint32_t), alignof(uint32_t));
    if (!table) return NMO_ERR_NOMEM;
    memset(table, 0, cap * sizeof(uint32_t));

    uint32_t new_vc = 0u;
    const size_t mask = cap - 1u;
    for (uint32_t i = 0u; i < vc; ++i) {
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
            if (opt_vertex_equal(&kctx, new_to_old[stored - 1u], i)) {
                old_to_new[i] = (uint16_t)(stored - 1u);
                break;
            }
            slot = (slot + 1u) & mask;
        }
    }

    bool apply_merge = (new_vc < vc && new_vc > 0u);
    if (apply_merge && eff_normals != NULL) {
        nmo_vertex_t *chk_v = (nmo_vertex_t *)opt_arena_array(
            scratch, new_vc, sizeof(*chk_v), alignof(nmo_vertex_t));
        uint16_t *chk_fi = (uint16_t *)opt_arena_array(
            scratch, fidx_count, sizeof(uint16_t), alignof(uint16_t));
        nmo_vector_t *post_n = (nmo_vector_t *)opt_arena_array(
            scratch, new_vc, sizeof(*post_n), alignof(nmo_vector_t));
        if (!chk_v || !chk_fi || !post_n) return NMO_ERR_NOMEM;
        for (uint32_t ni = 0u; ni < new_vc; ++ni) chk_v[ni] = w->verts[new_to_old[ni]];
        for (size_t k = 0u; k < fidx_count; ++k) chk_fi[k] = old_to_new[w->fidx[k]];

        nmo_mesh_state_t chk = *base;
        chk.vertex_count = new_vc;
        chk.vertices = chk_v;
        chk.face_count = w->fc;
        chk.face_vertex_indices = chk_fi;
        if (nmo_mesh_build_vertex_normals(&chk, post_n) == NMO_OK) {
            for (uint32_t i = 0u; i < vc; ++i) {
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
            new_vc = 0u;
            for (uint32_t i = 0u; i < vc; ++i) {
                if (ref_mask[i]) {
                    new_to_old[new_vc] = i;
                    old_to_new[i] = (uint16_t)new_vc;
                    new_vc++;
                }
            }
            apply_merge = (new_vc < vc && new_vc > 0u);
        }
    }

    if (apply_merge) {
        NMO_RETURN_IF_ERROR(opt_gather_vertices(scratch, w, new_to_old, new_vc));
        for (size_t k = 0u; k < fidx_count; ++k) w->fidx[k] = old_to_new[w->fidx[k]];
        for (size_t k = 0u; k < lidx_count; ++k) w->lidx[k] = old_to_new[w->lidx[k]];
    }
    return NMO_OK;
}

static inline bool opt_ref_is_null(const nmo_ref_t *r)
{
    if (r->state == NMO_REF_NONE) return true;
    if (r->state == NMO_REF_RESOLVED) return r->id == 0u;
    return r->raw_id == 0u || r->raw_id == NMO_OBJECT_ID_NONE;
}

static nmo_status_t opt_compact_materials(nmo_arena_t *scratch, opt_work_mesh_t *w)
{
    if (w->fc == 0u || w->mgc == 0u || !w->mat_indices_valid) return NMO_OK;

    uint8_t *slot_used = (uint8_t *)opt_arena_array(scratch, w->mgc, 1u, 1u);
    uint32_t *slot_map = (uint32_t *)opt_arena_array(
        scratch, w->mgc, sizeof(uint32_t), alignof(uint32_t));
    nmo_material_group_t *nmg = (nmo_material_group_t *)opt_arena_array(
        scratch, w->mgc, sizeof(*nmg), alignof(nmo_material_group_t));
    if (!slot_used || !slot_map || !nmg) return NMO_ERR_NOMEM;

    memset(slot_used, 0, w->mgc);
    /* Virtools reserves slot 0 as the no-material sentinel when null:
     * CKMesh::GetMaterial(i) reads material_groups[i + 1] and GetMaterialCount()
     * returns material_group_count - 1 (e.g. Ballance's init SkyLayer calls
     * GetMaterial(SkyLayer_Mesh, 0) expecting slot 1). */
    if (opt_ref_is_null(&w->mgroups[0].material)) {
        slot_used[0] = 1u;
    }
    for (uint32_t f = 0u; f < w->fc; ++f) {
        slot_used[w->faces[f].material_group_idx] = 1u;
    }

    uint32_t new_mgc = 0u;
    for (uint32_t g = 0u; g < w->mgc; ++g) {
        if (!slot_used[g]) {
            slot_map[g] = 0u;
            continue;
        }
        uint32_t found = UINT32_MAX;
        for (uint32_t k = 0u; k < new_mgc; ++k) {
            if (opt_refs_equal(&nmg[k].material, &w->mgroups[g].material) &&
                nmg[k].padding == w->mgroups[g].padding) {
                found = k;
                break;
            }
        }
        if (found != UINT32_MAX) {
            slot_map[g] = found;
        } else {
            slot_map[g] = new_mgc;
            nmg[new_mgc++] = w->mgroups[g];
        }
    }

    if (new_mgc > 0u && new_mgc < w->mgc) {
        for (uint32_t f = 0u; f < w->fc; ++f) {
            w->faces[f].material_group_idx = slot_map[w->faces[f].material_group_idx];
        }
        w->mgroups = nmg;
        w->mgc = new_mgc;
    }
    return NMO_OK;
}

static float opt_forsyth_vertex_score(
    const float cache_lut[FORSYTH_CACHE_SIZE],
    const float valence_lut[FORSYTH_VALENCE_LUT_SIZE],
    int8_t cache_pos,
    uint32_t active_tris)
{
    if (active_tris == 0u) return -1.0f;
    float score = (cache_pos >= 0 && (uint32_t)cache_pos < FORSYTH_CACHE_SIZE)
        ? cache_lut[(uint32_t)cache_pos]
        : 0.0f;
    score += active_tris < FORSYTH_VALENCE_LUT_SIZE
        ? valence_lut[active_tris]
        : 2.0f * powf((float)active_tris, -0.5f);
    return score;
}

static void opt_forsyth_init_luts(
    float cache_lut[FORSYTH_CACHE_SIZE],
    float valence_lut[FORSYTH_VALENCE_LUT_SIZE])
{
    const float inv_scale = 1.0f / (float)(FORSYTH_CACHE_SIZE - 3u);
    for (uint32_t i = 0u; i < FORSYTH_CACHE_SIZE; ++i) {
        if (i < 3u) {
            cache_lut[i] = 0.75f;
        } else {
            float s = 1.0f - (float)(i - 3u) * inv_scale;
            cache_lut[i] = powf(s > 0.0f ? s : 0.0f, 1.5f);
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
    if (tri[1] != tri[0]) out[n++] = tri[1];
    if (tri[2] != tri[0] && tri[2] != tri[1]) out[n++] = tri[2];
    return n;
}

/* Reorder `slice[0..slice_len-1]` with Tom Forsyth's linear-speed vertex cache optimizer
 * (32-entry LRU cache). Handles degenerate repeated-vertex triangles cleanly in O(V + F). */
static nmo_status_t opt_forsyth_reorder_slice(
    nmo_arena_t *scratch,
    const uint16_t *indices,
    uint32_t vertex_count,
    uint32_t *slice,
    uint32_t slice_len,
    const float cache_lut[FORSYTH_CACHE_SIZE],
    const float valence_lut[FORSYTH_VALENCE_LUT_SIZE])
{
    if (slice_len <= 2u || vertex_count == 0u) return NMO_OK;

    uint32_t *v_off = (uint32_t *)opt_arena_array(
        scratch, (size_t)vertex_count + 1u, sizeof(uint32_t), alignof(uint32_t));
    uint32_t *v_active = (uint32_t *)opt_arena_array(
        scratch, vertex_count, sizeof(uint32_t), alignof(uint32_t));
    float *v_score = (float *)opt_arena_array(
        scratch, vertex_count, sizeof(float), alignof(float));
    float *t_score = (float *)opt_arena_array(
        scratch, slice_len, sizeof(float), alignof(float));
    uint8_t *t_added = (uint8_t *)opt_arena_array(scratch, slice_len, 1u, 1u);
    uint32_t *out_slice = (uint32_t *)opt_arena_array(
        scratch, slice_len, sizeof(uint32_t), alignof(uint32_t));
    if (!v_off || !v_active || !v_score || !t_score || !t_added || !out_slice) {
        return NMO_ERR_NOMEM;
    }

    memset(v_active, 0, (size_t)vertex_count * sizeof(uint32_t));
    memset(t_added, 0, slice_len);

    size_t total_adj = 0u;
    for (uint32_t t = 0u; t < slice_len; ++t) {
        uint16_t dv[3];
        uint32_t dn = opt_distinct_tri_verts(&indices[(size_t)slice[t] * 3u], dv);
        for (uint32_t k = 0u; k < dn; ++k) v_active[dv[k]]++;
        total_adj += dn;
    }

    uint32_t *v_tris = (uint32_t *)opt_arena_array(
        scratch, total_adj, sizeof(uint32_t), alignof(uint32_t));
    uint32_t *v_cursor = (uint32_t *)opt_arena_array(
        scratch, vertex_count, sizeof(uint32_t), alignof(uint32_t));
    if (!v_tris || !v_cursor) return NMO_ERR_NOMEM;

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
            while (scan_cursor < slice_len && t_added[scan_cursor]) scan_cursor++;
            float best_seed = -1e30f;
            uint32_t checked = 0u;
            for (uint32_t s = scan_cursor; s < slice_len && checked < FORSYTH_SEED_WINDOW; ++s) {
                if (t_added[s]) continue;
                checked++;
                if (best_tri < 0 || t_score[s] > best_seed) {
                    best_seed = t_score[s];
                    best_tri = (int64_t)s;
                }
            }
        }

        uint32_t emit = (uint32_t)best_tri;
        out_slice[out_i] = slice[emit];
        t_added[emit] = 1u;

        uint16_t dv[3];
        uint32_t dn = opt_distinct_tri_verts(&indices[(size_t)slice[emit] * 3u], dv);

        uint16_t next_cache[FORSYTH_CACHE_SIZE + 3u];
        uint32_t next_len = 0u;
        for (uint32_t k = 0u; k < dn; ++k) {
            if (v_active[dv[k]] > 0u) v_active[dv[k]]--;
            next_cache[next_len++] = dv[k];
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
            if (!in_tri) next_cache[next_len++] = v;
        }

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
                    if (!t_added[nt]) t_score[nt] += delta;
                }
            }
        }

        cache_len = next_len < FORSYTH_CACHE_SIZE ? next_len : FORSYTH_CACHE_SIZE;
        memcpy(cache, next_cache, cache_len * sizeof(uint16_t));

        best_tri = -1;
        float best_s = -1e30f;
        for (uint32_t c = 0u; c < cache_len; ++c) {
            uint16_t v = cache[c];
            if (v_active[v] == 0u) continue;
            uint32_t end = v_off[v + 1u];
            for (uint32_t a = v_off[v]; a < end; ++a) {
                uint32_t nt = v_tris[a];
                if (t_added[nt]) continue;
                float s = t_score[nt];
                if (best_tri < 0 || s > best_s || (s == best_s && (int64_t)nt < best_tri)) {
                    best_s = s;
                    best_tri = (int64_t)nt;
                }
            }
        }
    }

    memcpy(slice, out_slice, (size_t)slice_len * sizeof(uint32_t));
    return NMO_OK;
}

static nmo_status_t opt_reorder_faces(
    nmo_arena_t *scratch, opt_work_mesh_t *w, bool sort_by_mat, bool optimize_cache)
{
    if (w->fc <= 1u || (!sort_by_mat && !optimize_cache)) return NMO_OK;

    uint32_t *order = (uint32_t *)opt_arena_array(
        scratch, w->fc, sizeof(uint32_t), alignof(uint32_t));
    if (!order) return NMO_ERR_NOMEM;

    if (sort_by_mat && w->mgc > 1u && w->mat_indices_valid) {
        uint32_t *counts = (uint32_t *)opt_arena_array(
            scratch, w->mgc, sizeof(uint32_t), alignof(uint32_t));
        uint32_t *offsets = (uint32_t *)opt_arena_array(
            scratch, w->mgc, sizeof(uint32_t), alignof(uint32_t));
        if (!counts || !offsets) return NMO_ERR_NOMEM;
        memset(counts, 0, (size_t)w->mgc * sizeof(uint32_t));
        for (uint32_t f = 0u; f < w->fc; ++f) counts[w->faces[f].material_group_idx]++;
        uint32_t sum = 0u;
        for (uint32_t g = 0u; g < w->mgc; ++g) {
            offsets[g] = sum;
            sum += counts[g];
        }
        for (uint32_t f = 0u; f < w->fc; ++f) {
            order[offsets[w->faces[f].material_group_idx]++] = f;
        }
    } else {
        for (uint32_t f = 0u; f < w->fc; ++f) order[f] = f;
    }

    if (optimize_cache) {
        float cache_lut[FORSYTH_CACHE_SIZE];
        float valence_lut[FORSYTH_VALENCE_LUT_SIZE];
        opt_forsyth_init_luts(cache_lut, valence_lut);

        nmo_arena_t *slice_scratch = NULL;
        uint32_t run_start = 0u;
        while (run_start < w->fc) {
            uint32_t mat_id = w->faces[order[run_start]].material_group_idx;
            uint32_t run_end = run_start + 1u;
            while (run_end < w->fc && w->faces[order[run_end]].material_group_idx == mat_id) {
                run_end++;
            }
            if (run_end - run_start > 2u) {
                if (slice_scratch == NULL) {
                    slice_scratch = nmo_arena_create(NULL, 0);
                    if (!slice_scratch) return NMO_ERR_NOMEM;
                } else {
                    nmo_arena_reset(slice_scratch);
                }
                nmo_status_t st = opt_forsyth_reorder_slice(
                    slice_scratch, w->fidx, w->vc,
                    order + run_start, run_end - run_start,
                    cache_lut, valence_lut);
                if (st != NMO_OK) {
                    nmo_arena_destroy(slice_scratch);
                    return st;
                }
            }
            run_start = run_end;
        }
        if (slice_scratch != NULL) nmo_arena_destroy(slice_scratch);
    }

    bool changed = false;
    for (uint32_t f = 0u; f < w->fc; ++f) {
        if (order[f] != f) {
            changed = true;
            break;
        }
    }
    if (!changed) return NMO_OK;

    nmo_face_t *nf = (nmo_face_t *)opt_arena_array(
        scratch, w->fc, sizeof(*nf), alignof(nmo_face_t));
    uint16_t *ni = (uint16_t *)opt_arena_array(
        scratch, (size_t)w->fc * 3u, sizeof(uint16_t), alignof(uint16_t));
    if (!nf || !ni) return NMO_ERR_NOMEM;
    for (size_t f = 0u; f < (size_t)w->fc; ++f) {
        size_t src = (size_t)order[f];
        nf[f] = w->faces[src];
        ni[f * 3u + 0u] = w->fidx[src * 3u + 0u];
        ni[f * 3u + 1u] = w->fidx[src * 3u + 1u];
        ni[f * 3u + 2u] = w->fidx[src * 3u + 2u];
    }
    w->faces = nf;
    w->fidx = ni;
    return NMO_OK;
}

static bool opt_tri_lex_less(
    uint16_t a0, uint16_t a1, uint16_t a2,
    uint16_t b0, uint16_t b1, uint16_t b2)
{
    if (a0 != b0) return a0 < b0;
    if (a1 != b1) return a1 < b1;
    return a2 < b2;
}

/* Rotate (a, b, c) to its lexicographically smallest cyclic permutation (preserves winding). */
static void opt_rotate_tri_min_first(uint16_t tri[3])
{
    uint16_t a = tri[0], b = tri[1], c = tri[2];
    uint16_t r0 = a, r1 = b, r2 = c;
    if (opt_tri_lex_less(b, c, a, r0, r1, r2)) {
        r0 = b; r1 = c; r2 = a;
    }
    if (opt_tri_lex_less(c, a, b, r0, r1, r2)) {
        r0 = c; r1 = a; r2 = b;
    }
    tri[0] = r0;
    tri[1] = r1;
    tri[2] = r2;
}

static nmo_status_t opt_remap_vertex_fetch(nmo_arena_t *scratch, opt_work_mesh_t *w)
{
    uint32_t *remap = (uint32_t *)opt_arena_array(
        scratch, w->vc, sizeof(uint32_t), alignof(uint32_t));
    uint32_t *inv = (uint32_t *)opt_arena_array(
        scratch, w->vc, sizeof(uint32_t), alignof(uint32_t));
    if (!remap || !inv) return NMO_ERR_NOMEM;
    for (uint32_t i = 0u; i < w->vc; ++i) remap[i] = UINT32_MAX;

    uint32_t next_v = 0u;
    const size_t fidx_count = (size_t)w->fc * 3u;
    const size_t lidx_count = (size_t)w->lc * 2u;
    for (size_t k = 0u; k < fidx_count; ++k) {
        uint16_t old_v = w->fidx[k];
        if (remap[old_v] == UINT32_MAX) {
            inv[next_v] = old_v;
            remap[old_v] = next_v++;
        }
        w->fidx[k] = (uint16_t)remap[old_v];
    }
    for (size_t k = 0u; k < lidx_count; ++k) {
        uint16_t old_v = w->lidx[k];
        if (remap[old_v] == UINT32_MAX) {
            inv[next_v] = old_v;
            remap[old_v] = next_v++;
        }
        w->lidx[k] = (uint16_t)remap[old_v];
    }
    for (uint32_t i = 0u; i < w->vc; ++i) {
        if (remap[i] == UINT32_MAX) {
            inv[next_v] = i;
            remap[i] = next_v++;
        }
    }

    bool perm_changed = false;
    for (uint32_t i = 0u; i < w->vc; ++i) {
        if (inv[i] != i) {
            perm_changed = true;
            break;
        }
    }
    if (perm_changed) {
        NMO_RETURN_IF_ERROR(opt_gather_vertices(scratch, w, inv, w->vc));
    }
    for (size_t f = 0u; f < (size_t)w->fc; ++f) {
        opt_rotate_tri_min_first(&w->fidx[f * 3u]);
    }
    return NMO_OK;
}

static nmo_status_t opt_try_omit_normals(
    nmo_arena_t *scratch,
    const nmo_mesh_state_t *base,
    opt_work_mesh_t *w,
    float tol,
    bool *out_omitted)
{
    *out_omitted = false;
    if (w->collider) {
        *out_omitted = !w->was_derived;
        return NMO_OK;
    }
    if (w->fc == 0u ||
        w->zero_normals_stored ||
        (base->flags & (VXMESH_GENNORMALS | VXMESH_PROCEDURALPOS)) != 0u ||
        opt_normals_all_zero(w->verts, w->vc)) {
        return NMO_OK;
    }
    if (w->is_prelit) {
        for (uint32_t i = 0u; i < w->vc; ++i) {
            w->verts[i].normal = (nmo_vector_t){0.0f, 0.0f, 0.0f};
        }
        *out_omitted = true;
        return NMO_OK;
    }
    if (!(tol >= 0.0f) || !isfinite(tol)) return NMO_OK;

    nmo_vector_t *rebuilt = (nmo_vector_t *)opt_arena_array(
        scratch, w->vc, sizeof(*rebuilt), alignof(nmo_vector_t));
    if (!rebuilt) return NMO_ERR_NOMEM;

    nmo_mesh_state_t tmp = *base;
    tmp.vertex_count = w->vc;
    tmp.vertices = w->verts;
    tmp.face_count = w->fc;
    tmp.face_vertex_indices = w->fidx;
    NMO_RETURN_IF_ERROR(nmo_mesh_build_vertex_normals(&tmp, rebuilt));

    for (uint32_t i = 0u; i < w->vc; ++i) {
        const nmo_vector_t *n = &w->verts[i].normal;
        const nmo_vector_t *r = &rebuilt[i];
        if (!isfinite(n->x) || !isfinite(n->y) || !isfinite(n->z) ||
            fabsf(n->x - r->x) > tol ||
            fabsf(n->y - r->y) > tol ||
            fabsf(n->z - r->z) > tol) {
            return NMO_OK;
        }
    }
    for (uint32_t i = 0u; i < w->vc; ++i) {
        w->verts[i].normal = (nmo_vector_t){0.0f, 0.0f, 0.0f};
    }
    *out_omitted = true;
    return NMO_OK;
}

static nmo_status_t opt_commit_to_arena(
    nmo_arena_t *arena, const opt_work_mesh_t *w, nmo_mesh_state_t *state)
{
    nmo_vertex_t *out_v = (nmo_vertex_t *)opt_arena_array(
        arena, w->vc, sizeof(*out_v), alignof(nmo_vertex_t));
    uint32_t *out_c = (uint32_t *)opt_arena_array(
        arena, w->vc, sizeof(uint32_t), alignof(uint32_t));
    uint32_t *out_s = (uint32_t *)opt_arena_array(
        arena, w->vc, sizeof(uint32_t), alignof(uint32_t));
    float *out_w = w->weights != NULL
        ? (float *)opt_arena_array(arena, w->vc, sizeof(float), alignof(float))
        : NULL;
    nmo_face_t *out_f = w->fc > 0u
        ? (nmo_face_t *)opt_arena_array(arena, w->fc, sizeof(*out_f), alignof(nmo_face_t))
        : NULL;
    uint16_t *out_fi = w->fc > 0u
        ? (uint16_t *)opt_arena_array(arena, (size_t)w->fc * 3u, sizeof(uint16_t), alignof(uint16_t))
        : NULL;
    uint16_t *out_li = w->lc > 0u
        ? (uint16_t *)opt_arena_array(arena, (size_t)w->lc * 2u, sizeof(uint16_t), alignof(uint16_t))
        : NULL;
    nmo_material_group_t *out_mg = w->mgc > 0u
        ? (nmo_material_group_t *)opt_arena_array(
              arena, w->mgc, sizeof(*out_mg), alignof(nmo_material_group_t))
        : NULL;
    nmo_material_channel_t *out_ch = w->ch_count > 0u
        ? (nmo_material_channel_t *)opt_arena_array(
              arena, w->ch_count, sizeof(*out_ch), alignof(nmo_material_channel_t))
        : NULL;

    if (!out_v || !out_c || !out_s ||
        (w->weights != NULL && !out_w) ||
        (w->fc > 0u && (!out_f || !out_fi)) ||
        (w->lc > 0u && !out_li) ||
        (w->mgc > 0u && !out_mg) ||
        (w->ch_count > 0u && !out_ch)) {
        return NMO_ERR_NOMEM;
    }

    memcpy(out_v, w->verts, (size_t)w->vc * sizeof(*out_v));
    memcpy(out_c, w->colors, (size_t)w->vc * sizeof(uint32_t));
    memcpy(out_s, w->specs, (size_t)w->vc * sizeof(uint32_t));
    if (out_w != NULL) memcpy(out_w, w->weights, (size_t)w->vc * sizeof(float));
    if (out_f != NULL) memcpy(out_f, w->faces, (size_t)w->fc * sizeof(*out_f));
    if (out_fi != NULL) memcpy(out_fi, w->fidx, (size_t)w->fc * 3u * sizeof(uint16_t));
    if (out_li != NULL) memcpy(out_li, w->lidx, (size_t)w->lc * 2u * sizeof(uint16_t));
    if (out_mg != NULL) memcpy(out_mg, w->mgroups, (size_t)w->mgc * sizeof(*out_mg));

    for (uint32_t c = 0u; c < w->ch_count; ++c) {
        out_ch[c] = w->channels[c];
        if (w->channels[c].uv_coords != NULL && w->channels[c].uv_count > 0u) {
            nmo_vector2_t *uvs = (nmo_vector2_t *)opt_arena_array(
                arena, w->channels[c].uv_count, sizeof(*uvs), alignof(nmo_vector2_t));
            if (!uvs) return NMO_ERR_NOMEM;
            memcpy(uvs, w->channels[c].uv_coords,
                   (size_t)w->channels[c].uv_count * sizeof(*uvs));
            out_ch[c].uv_coords = uvs;
        }
    }

    state->vertex_count = w->vc;
    state->vertices = out_v;
    state->vertex_colors = out_c;
    state->vertex_specular = out_s;
    if (w->clear_weights) {
        state->vertex_weights = NULL;
        state->vertex_weight_count = 0u;
    } else if (out_w != NULL) {
        state->vertex_weights = out_w;
        state->vertex_weight_count = w->weights_had_explicit_count ? w->vc : 0u;
    }
    state->material_channel_count = w->ch_count;
    state->material_channels = out_ch;
    state->has_material_channels = w->has_channels ? 1u : 0u;
    state->faces = out_f;
    state->face_vertex_indices = out_fi;
    state->line_indices = out_li;
    state->material_group_count = w->mgc;
    state->material_groups = out_mg;
    state->zero_normals_stored = w->zero_normals_stored;
    nmo_mesh_update_bounding_volumes(state);
    nmo_mesh_update_face_normals(state);
    return NMO_OK;
}

nmo_status_t nmo_mesh_optimize(
    nmo_mesh_state_t *state,
    nmo_arena_t *arena,
    const nmo_mesh_optimize_options_t *options,
    nmo_mesh_optimize_stats_t *out_stats)
{
    if (out_stats != NULL) memset(out_stats, 0, sizeof(*out_stats));
    if (state == NULL || arena == NULL) return NMO_ERR_INVALID_ARGUMENT;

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

    /* Skip empty, progressive, procedural, or oversized/overflowing meshes safely. */
    if (orig_vc == 0u || state->vertices == NULL ||
        (orig_fc == 0u && orig_lc == 0u) ||
        orig_vc > 65535u ||
        orig_fc > UINT32_MAX / 3u ||
        orig_lc > UINT32_MAX / 2u ||
        state->has_progressive_mesh ||
        (state->flags & (VXMESH_PROCEDURALPOS | VXMESH_PROCEDURALUV)) != 0u) {
        if (out_stats != NULL) out_stats->skipped = true;
        return NMO_OK;
    }

    for (size_t i = 0u; i < (size_t)orig_fc * 3u; ++i) {
        if ((uint32_t)state->face_vertex_indices[i] >= orig_vc) {
            if (out_stats != NULL) out_stats->skipped = true;
            return NMO_OK;
        }
    }
    for (size_t i = 0u; i < (size_t)orig_lc * 2u; ++i) {
        if ((uint32_t)state->line_indices[i] >= orig_vc) {
            if (out_stats != NULL) out_stats->skipped = true;
            return NMO_OK;
        }
    }

    bool can_remap_verts = true;
    const bool has_weights = state->vertex_weights != NULL;
    if (!opts.collider_only) {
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
    }

    bool mat_indices_valid = true;
    for (uint32_t f = 0u; orig_mgc > 0u && f < orig_fc; ++f) {
        if (state->faces[f].material_group_idx >= orig_mgc) {
            mat_indices_valid = false;
            break;
        }
    }

    nmo_arena_t *scratch = nmo_arena_create(NULL, 0);
    if (!scratch) return NMO_ERR_NOMEM;

    opt_work_mesh_t w;
    nmo_status_t status = opt_work_init(
        scratch, state, opts.collider_only, can_remap_verts, mat_indices_valid, has_weights, &w);

    if (status == NMO_OK && (opts.deduplicate_vertices || w.collider) && w.can_remap_verts) {
        status = opt_dedup_vertices(scratch, state, &w);
    }
    if (status == NMO_OK && opts.compact_materials) {
        status = opt_compact_materials(scratch, &w);
    }
    if (status == NMO_OK) {
        status = opt_reorder_faces(
            scratch, &w, opts.sort_faces_by_material, opts.optimize_vertex_cache);
    }
    if (status == NMO_OK && opts.optimize_vertex_fetch && w.can_remap_verts) {
        status = opt_remap_vertex_fetch(scratch, &w);
    }

    bool normals_omitted = false;
    if (status == NMO_OK && (opts.omit_derivable_normals || w.collider)) {
        status = opt_try_omit_normals(scratch, state, &w, opts.normal_tolerance, &normals_omitted);
    }
    if (status != NMO_OK) {
        nmo_arena_destroy(scratch);
        return status;
    }

    nmo_mesh_state_t cand = *state;
    cand.vertex_count = w.vc;
    cand.vertices = w.verts;
    cand.vertex_colors = w.colors;
    cand.vertex_specular = w.specs;
    if (w.clear_weights) {
        cand.vertex_weights = NULL;
        cand.vertex_weight_count = 0u;
    } else if (w.weights != NULL) {
        cand.vertex_weights = w.weights;
        cand.vertex_weight_count = w.weights_had_explicit_count ? w.vc : 0u;
    }
    cand.material_channel_count = w.ch_count;
    cand.material_channels = w.ch_count > 0u ? w.channels : NULL;
    cand.has_material_channels = w.has_channels ? 1u : 0u;
    cand.faces = w.faces;
    cand.face_vertex_indices = w.fidx;
    cand.line_indices = w.lidx;
    cand.material_group_count = w.mgc;
    cand.material_groups = w.mgc > 0u ? w.mgroups : NULL;
    cand.zero_normals_stored = w.zero_normals_stored;

    const bool changed = !opt_mesh_geometry_equal(state, &cand);
    const uint32_t after_switches = opt_count_material_switches(w.faces, w.fc);

    if (changed) {
        status = opt_commit_to_arena(arena, &w, state);
        if (status != NMO_OK) {
            nmo_arena_destroy(scratch);
            return status;
        }
    }

    if (out_stats != NULL) {
        out_stats->modified = changed;
        out_stats->skipped = false;
        out_stats->vertices_after = w.vc;
        out_stats->material_groups_after = w.mgc;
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
    if (name == NULL || list == NULL) return false;
    for (size_t i = 0u; i < count; ++i) {
        if (list[i] != NULL && strcmp(name, list[i]) == 0) return true;
    }
    return false;
}

static bool opt_id_set_contains(const nmo_object_id_t *sorted_ids, size_t count, nmo_object_id_t id)
{
    size_t lo = 0u, hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2u;
        if (sorted_ids[mid] < id) lo = mid + 1u;
        else hi = mid;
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
    if (group_names == NULL || group_name_count == 0u) return NMO_OK;

    size_t total = 0u;
    for (size_t i = 0u; i < obj_count; ++i) {
        nmo_object_t *obj = all_objs[i];
        if (!obj || obj->class_id != NMO_CID_GROUP) continue;
        if (!opt_name_in_list(nmo_object_get_name(obj), group_names, group_name_count)) continue;
        const nmo_group_state_t *gs = (const nmo_group_state_t *)nmo_object_get_state(obj);
        if (gs != NULL) total += gs->object_ids.count;
    }
    if (total == 0u) return NMO_OK;

    nmo_object_id_t *ids = (nmo_object_id_t *)malloc(total * sizeof(*ids));
    if (!ids) return NMO_ERR_NOMEM;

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
            if (rid != NMO_OBJECT_ID_NONE) ids[n++] = rid;
        }
    }
    if (n == 0u) {
        free(ids);
        return NMO_OK;
    }

    qsort(ids, n, sizeof(*ids), opt_cmp_object_id);
    size_t uniq = 1u;
    for (size_t i = 1u; i < n; ++i) {
        if (ids[i] != ids[uniq - 1u]) ids[uniq++] = ids[i];
    }
    *out_ids = ids;
    *out_count = uniq;
    return NMO_OK;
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
    const nmo_type_descriptor_t *ent_type;
    bool has_non_entity_ref;
} opt_incoming_check_t;

static bool opt_incoming_visitor(const nmo_object_refs_edge_t *edge, void *user)
{
    opt_incoming_check_t *chk = (opt_incoming_check_t *)user;
    if (edge == NULL || !edge->is_incoming) return true;
    if (opt_get_3dentity_state(chk->registry, chk->ent_type, edge->peer) == NULL) {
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
    uint64_t hash;
    nmo_object_id_t canonical_id;
} opt_mesh_entry_t;

typedef struct opt_mesh_id_slot {
    nmo_object_id_t id;
    size_t index;
} opt_mesh_id_slot_t;

static int opt_cmp_mesh_id_slot(const void *a, const void *b)
{
    nmo_object_id_t ia = ((const opt_mesh_id_slot_t *)a)->id;
    nmo_object_id_t ib = ((const opt_mesh_id_slot_t *)b)->id;
    return (ia < ib) ? -1 : (ia > ib ? 1 : 0);
}

static ptrdiff_t opt_find_mesh_entry(
    const opt_mesh_id_slot_t *id_index, size_t count, nmo_object_id_t id)
{
    size_t lo = 0u, hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2u;
        if (id_index[mid].id < id) lo = mid + 1u;
        else hi = mid;
    }
    return (lo < count && id_index[lo].id == id) ? (ptrdiff_t)id_index[lo].index : -1;
}

static void opt_record_mesh_owner(
    opt_mesh_entry_t *entries,
    const opt_mesh_id_slot_t *id_index,
    size_t mesh_count,
    nmo_object_id_t mid,
    bool is_unique,
    bool is_collider,
    bool has_skin)
{
    ptrdiff_t idx = opt_find_mesh_entry(id_index, mesh_count, mid);
    if (idx < 0) return;
    entries[idx].owner_count++;
    if (is_unique) entries[idx].keep_unique = true;
    if (!is_collider) entries[idx].all_owners_collider = false;
    if (has_skin) entries[idx].has_skin = true;
}

nmo_status_t nmo_document_optimize_meshes(
    nmo_document_t *document,
    const nmo_document_optimize_options_t *options,
    nmo_document_optimize_stats_t *out_stats)
{
    if (out_stats != NULL) memset(out_stats, 0, sizeof(*out_stats));
    if (document == NULL) return NMO_ERR_INVALID_ARGUMENT;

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
    if (!repo || !doc_arena) return NMO_ERR_INVALID_STATE;

    size_t obj_count = 0u;
    nmo_object_t **all_objs = nmo_object_repository_get_all(repo, &obj_count);
    if (obj_count == 0u || all_objs == NULL) return NMO_OK;

    size_t mesh_count = 0u;
    for (size_t i = 0u; i < obj_count; ++i) {
        if (all_objs[i] && all_objs[i]->class_id == NMO_CID_MESH &&
            nmo_object_get_state(all_objs[i]) != NULL) {
            mesh_count++;
        }
    }
    if (mesh_count == 0u) return NMO_OK;

    nmo_status_t status = NMO_OK;
    nmo_object_id_t *unique_eids = NULL;
    size_t unique_eid_count = 0u;
    nmo_object_id_t *collider_eids = NULL;
    size_t collider_eid_count = 0u;
    opt_mesh_entry_t *entries = NULL;
    opt_mesh_id_slot_t *id_index = NULL;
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
    id_index = (opt_mesh_id_slot_t *)malloc(mesh_count * sizeof(*id_index));
    if (!entries || !id_index) {
        status = NMO_ERR_NOMEM;
        goto cleanup;
    }

    size_t mi = 0u;
    for (size_t i = 0u; i < obj_count; ++i) {
        nmo_object_t *obj = all_objs[i];
        if (!obj || obj->class_id != NMO_CID_MESH) continue;
        nmo_mesh_state_t *ms = (nmo_mesh_state_t *)nmo_object_get_state(obj);
        if (!ms) continue;
        nmo_object_id_t id = nmo_object_get_id(obj);
        entries[mi].obj = obj;
        entries[mi].state = ms;
        entries[mi].id = id;
        entries[mi].all_owners_collider = (collider_eid_count > 0u);
        entries[mi].canonical_id = id;
        id_index[mi].id = id;
        id_index[mi].index = mi;
        mi++;
    }
    qsort(id_index, mesh_count, sizeof(*id_index), opt_cmp_mesh_id_slot);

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
            opt_record_mesh_owner(
                entries, id_index, mesh_count, cur_mid, is_unique, is_collider, has_skin);
        }
        for (uint32_t k = 0u; es->mesh_ids != NULL && k < es->mesh_count; ++k) {
            nmo_object_id_t mid = nmo_ref_runtime_id(&es->mesh_ids[k]);
            if (mid == NMO_OBJECT_ID_NONE || mid == cur_mid) continue;
            opt_record_mesh_owner(
                entries, id_index, mesh_count, mid, is_unique, is_collider, has_skin);
        }
    }

    for (size_t i = 0u; i < mesh_count; ++i) {
        opt_incoming_check_t chk = {
            .registry = registry,
            .ent_type = ent_type,
            .has_non_entity_ref = false,
        };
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
            uint32_t sw = opt_count_material_switches(e->state->faces, e->state->face_count);
            stats.meshes_skipped++;
            stats.vertices_before += e->state->vertex_count;
            stats.vertices_after += e->state->vertex_count;
            stats.material_groups_before += e->state->material_group_count;
            stats.material_groups_after += e->state->material_group_count;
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
        if (mstats.skipped) stats.meshes_skipped++;

        if (mstats.modified) {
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
            if (mstats.normals_omitted) stats.meshes_normals_omitted++;
        }
    }

    if (opts.deduplicate_meshes && mesh_count > 1u) {
        size_t cap = opt_next_pow2(mesh_count * 2u);
        size_t mask = cap - 1u;
        hash_table = (size_t *)calloc(cap, sizeof(size_t));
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
            for (size_t i = 0u; i < obj_count; ++i) {
                nmo_object_t *obj = all_objs[i];
                nmo_3dentity_state_t *es = opt_get_3dentity_state(registry, ent_type, obj);
                if (!es) continue;

                bool ent_needs_edit = false;
                nmo_object_id_t cur_mid = nmo_ref_runtime_id(&es->current_mesh);
                nmo_object_id_t new_cur = cur_mid;
                if (cur_mid != NMO_OBJECT_ID_NONE) {
                    ptrdiff_t idx = opt_find_mesh_entry(id_index, mesh_count, cur_mid);
                    if (idx >= 0 && entries[idx].canonical_id != cur_mid) {
                        new_cur = entries[idx].canonical_id;
                        ent_needs_edit = true;
                    }
                }
                for (uint32_t k = 0u; es->mesh_ids != NULL && k < es->mesh_count; ++k) {
                    nmo_object_id_t mid = nmo_ref_runtime_id(&es->mesh_ids[k]);
                    if (mid == NMO_OBJECT_ID_NONE) continue;
                    ptrdiff_t idx = opt_find_mesh_entry(id_index, mesh_count, mid);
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

                if (new_cur != cur_mid) es->current_mesh = nmo_ref_from_id(new_cur);
                for (uint32_t k = 0u; es->mesh_ids != NULL && k < es->mesh_count; ++k) {
                    nmo_object_id_t mid = nmo_ref_runtime_id(&es->mesh_ids[k]);
                    if (mid == NMO_OBJECT_ID_NONE) continue;
                    ptrdiff_t idx = opt_find_mesh_entry(id_index, mesh_count, mid);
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

    if (out_stats != NULL) *out_stats = stats;
    goto cleanup;

rollback:
    if (edit != NULL) {
        (void)nmo_document_edit_rollback(edit);
        edit = NULL;
    }

cleanup:
    free(hash_table);
    free(dup_ids);
    free(id_index);
    free(entries);
    free(collider_eids);
    free(unique_eids);
    return status;
}

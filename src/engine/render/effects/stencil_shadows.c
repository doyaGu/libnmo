/** @file render/effects/stencil_shadows.c Stencil shadow volumes and the frame render queue. */

#include "../../kernel/graph/block_util.h"
#include "effects.h"
#include "../context/context.h"
#include "../lighting/lighting.h"
#include "../view/view.h"
#include "../../objects/entity2d/entity2d.h"
#include "../../objects/material/material.h"
#include "../../objects/mesh/mesh.h"
#include "../../objects/sprite3d/sprite3d.h"
#include "engine/sdk/nmo_engine_scene_effects.h"
#include "../../services/mesh_edit/mesh_edit.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"
#include <stdlib.h>

/* The attribute type of that name; -1 for none */
static int32_t attribute_type_named(const nmo_engine_t *engine, const char *name)
{
    for (size_t t = 0; t < engine->attributes.types.count; t++) {
        const eng_attribute_type_t *type = &NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types)[t];
        if (type->present && type->name != NULL && strcmp(type->name, name) == 0) {
            return (int32_t)t;
        }
    }
    return -1;
}

/* An edge of a caster's mesh: its vertices, the faces either side (face1 -1 for an open edge) and
   their centres, as the DLL keeps it */
typedef struct stencil_edge {
    int32_t v0, v1, face0, face1;
    eng_vector_t centre0, centre1;
} stencil_edge_t;

/* An object with the StencilShadow attribute, and its shadow volume */
typedef struct stencil_caster {
    nmo_object_id_t object, mesh;          /* the object and the mesh its attribute names */
    nmo_object_id_t shadow_entity, shadow_mesh;
    float length;                          /* how far the volume reaches */
    bool fixed;                            /* the volume made at On only */
    bool redraw;                           /* the object drawn again over its shadow */
    stencil_edge_t *edges;
    int32_t edge_count;
    int32_t (*pairs)[2];                   /* the silhouette edges, facing the volume's outside */
    int32_t pair_count;
    int32_t slots;                         /* the quads the shadow mesh has room for */
} stencil_caster_t;

typedef struct stencil_block {
    int32_t node;
    nmo_object_id_t sprite, material;
    stencil_caster_t *casters;
    int32_t caster_count;
} stencil_block_t;

/* Render context post-render callbacks for stencil shadow volumes */
typedef struct stencil_shadows_state {
    nmo_array_t /* stencil_block_t */ stencil_blocks;
    nmo_array_t /* int32_t */ stencil_frame;
} stencil_shadows_state_t;

static void stencil_casters_free(nmo_engine_t *engine, stencil_block_t *block)
{
    for (int32_t i = 0; i < block->caster_count; i++) {
        eng_storage_free(engine->world_allocator, block->casters[i].edges);
        eng_storage_free(engine->world_allocator, block->casters[i].pairs);
    }
    eng_storage_free(engine->world_allocator, block->casters);
    block->casters = NULL;
    block->caster_count = 0;
}

static void stencil_shadows_destroy(nmo_engine_t *engine, void *state)
{
    stencil_shadows_state_t *tr = (stencil_shadows_state_t *)state;
    for (size_t i = 0; i < tr->stencil_blocks.count; i++) {
        stencil_casters_free(engine, &NMO_ARRAY_DATA(stencil_block_t, &tr->stencil_blocks)[i]);
    }
    nmo_array_dispose(&tr->stencil_blocks);
    nmo_array_dispose(&tr->stencil_frame);
}

static void stencil_shadow_draw(nmo_engine_t *engine, stencil_block_t *block);

static void stencil_shadows_render_hook(nmo_engine_t *engine, void *state, eng_render_stage_t stage,
                                        const eng_render_args_t *args)
{
    stencil_shadows_state_t *tr = (stencil_shadows_state_t *)state;
    if (stage != ENG_RENDER_SCENE) {
        return;
    }
    for (size_t i = 0; i < tr->stencil_frame.count; i++) {
        for (size_t k = 0; k < tr->stencil_blocks.count; k++) {
            if (NMO_ARRAY_DATA(stencil_block_t, &tr->stencil_blocks)[k].node == NMO_ARRAY_DATA(int32_t, &tr->stencil_frame)[i]) {
                stencil_shadow_draw(engine, &NMO_ARRAY_DATA(stencil_block_t, &tr->stencil_blocks)[k]);
            }
        }
    }
    if (!args->pass) {
        tr->stencil_frame.count = 0;
    }
}

static const eng_manager_desc_t stencil_shadows_manager = {
    .name = "Stencil Shadow Volumes",
    .state_size = sizeof(stencil_shadows_state_t),
    .slot = ENG_MANAGER_SLOT_STENCIL_SHADOWS,
    .destroy = stencil_shadows_destroy,
    .render = stencil_shadows_render_hook,
};

static stencil_block_t *stencil_block(nmo_engine_t *engine, int32_t node, bool make)
{
    stencil_shadows_state_t *tr =
        (stencil_shadows_state_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_STENCIL_SHADOWS);
    for (size_t i = 0; tr != NULL && i < tr->stencil_blocks.count; i++) {
        if (NMO_ARRAY_DATA(stencil_block_t, &tr->stencil_blocks)[i].node == node) {
            return &NMO_ARRAY_DATA(stencil_block_t, &tr->stencil_blocks)[i];
        }
    }
    stencil_block_t *block = NULL;
    if (tr == NULL || !make || !NMO_ARRAY_PUSH(&tr->stencil_blocks, engine->world_allocator, block)) {
        return NULL;
    }
    memset(block, 0, sizeof(*block));
    block->node = node;
    return block;
}

/* The mesh's state, and its positions and face normals now */
static const nmo_mesh_state_t *caster_mesh(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_vertex_t **vertices,
                                           const nmo_face_t **faces)
{
    const nmo_mesh_state_t *state = mesh != 0 ? nmo_world_get(engine->world, mesh, NMO_CID_MESH) : NULL;
    if (state == NULL) {
        return NULL;
    }
    *vertices = state->vertices;
    *faces = state->faces;
    return state;
}

static eng_vector_t mesh_point(const nmo_vertex_t *vertices, int32_t v)
{
    return (eng_vector_t){vertices[v].position.x, vertices[v].position.y, vertices[v].position.z};
}

static bool same_point(const eng_vector_t *a, const eng_vector_t *c)
{
    return a->x == c->x && a->y == c->y && a->z == c->z;
}

static eng_vector_t face_centre(const nmo_mesh_state_t *state, const nmo_vertex_t *vertices, int32_t face)
{
    const uint16_t *k = &state->face_vertex_indices[3 * face];
    eng_vector_t a = mesh_point(vertices, k[0]), b = mesh_point(vertices, k[1]), c = mesh_point(vertices, k[2]);
    return (eng_vector_t){(float)((b.x + a.x + c.x) * 0.33333334), (float)((b.y + a.y + c.y) * 0.33333334f),
                          (float)((b.z + a.z + c.z) * 0.33333334f)};
}

/* The DLL's AddEdge: the edge, unless one with its vertices (by index or place, either way round)
   is there */
static void stencil_add_edge(stencil_caster_t *caster, const nmo_mesh_state_t *state, const nmo_vertex_t *vertices,
                             int32_t v0, int32_t v1, int32_t face0, int32_t face1)
{
    eng_vector_t p0 = mesh_point(vertices, v0), p1 = mesh_point(vertices, v1);
    for (int32_t i = 0; i < caster->edge_count; i++) {
        const stencil_edge_t *e = &caster->edges[i];
        eng_vector_t q0 = mesh_point(vertices, e->v0), q1 = mesh_point(vertices, e->v1);
        if ((e->v0 == v0 && e->v1 == v1) || (e->v0 == v1 && e->v1 == v0) || (same_point(&p0, &q0) && same_point(&p1, &q1)) ||
            (same_point(&p0, &q1) && same_point(&p1, &q0))) {
            return;
        }
    }
    stencil_edge_t *e = &caster->edges[caster->edge_count++];
    e->v0 = v0;
    e->v1 = v1;
    e->face0 = face0;
    e->face1 = face1;
    e->centre0 = face_centre(state, vertices, face0);
    e->centre1 = face1 >= 0 ? face_centre(state, vertices, face1) : (eng_vector_t){0, 0, 0};
}

/* The DLL's edge search: another face with an edge at the same places (either way round) makes the
   edge a shared one; else it is open, added the other way round */
static void stencil_edge_of_face(stencil_caster_t *caster, const nmo_mesh_state_t *state, const nmo_vertex_t *vertices,
                                 int32_t face, int32_t a, int32_t b)
{
    eng_vector_t pa = mesh_point(vertices, a), pb = mesh_point(vertices, b);
    for (int32_t g = 0; g < (int32_t)state->face_count; g++) {
        if (g == face) {
            continue;
        }
        const uint16_t *k = &state->face_vertex_indices[3 * g];
        eng_vector_t A = mesh_point(vertices, k[0]), B = mesh_point(vertices, k[1]), C = mesh_point(vertices, k[2]);
        if ((same_point(&pa, &A) && (same_point(&pb, &B) || same_point(&pb, &C))) ||
            (same_point(&pa, &B) && (same_point(&pb, &A) || same_point(&pb, &C))) ||
            (same_point(&pa, &C) && (same_point(&pb, &B) || same_point(&pb, &A)))) {
            stencil_add_edge(caster, state, vertices, a, b, face, g);
            return;
        }
    }
    stencil_add_edge(caster, state, vertices, b, a, face, -1);
}

/* CK3dEntity::GetMesh(index) */
static nmo_object_id_t entity_mesh_at(nmo_engine_t *engine, nmo_object_id_t entity, int32_t index)
{
    const nmo_3dentity_state_t *state = nmo_world_get(engine->world, entity, NMO_CID_3DENTITY);
    if (state == NULL || index < 0) {
        return 0;
    }
    if ((uint32_t)index < state->mesh_count && state->mesh_ids != NULL) {
        return nmo_world_ref(engine->world, entity, &state->mesh_ids[index]);
    }
    return index == 0 ? nmo_world_ref(engine->world, entity, &state->current_mesh) : 0;
}

/* On: the casters' edges, and a shadow entity and mesh each (with room for every edge) */
static bool stencil_casters_make(blk_t *b, stencil_block_t *block, int32_t type, int count_local)
{
    nmo_engine_t *engine = b->engine;
    stencil_casters_free(engine, block);
    int32_t holders = 0;
    eng_attr_iter_t it = eng_attr_iter_init(engine);
    for (const eng_attribute_t *attribute; (attribute = eng_attr_iter_next(&it)) != NULL;) {
        holders += attribute->type == type ? 1 : 0;
    }
    nmo_engine_block_set_local_value(b, count_local, &holders, sizeof(holders));
    block->casters = holders > 0 ? eng_storage_calloc(engine->world_allocator, (size_t)holders, sizeof(*block->casters)) : NULL;
    it = eng_attr_iter_init(engine);
    for (const eng_attribute_t *attribute; block->casters != NULL && (attribute = eng_attr_iter_next(&it)) != NULL;) {
        if (attribute->type != type || !nmo_engine_object_is_visible(engine, attribute->object)) {
            continue;
        }
        int32_t fields[4] = {0, 0, 0, 0};
        const eng_param_t *value = eng_attribute_read_parameter(engine, attribute);
        if (value != NULL) {
            for (uint32_t f = 0; f < 4; f++) {
                eng_struct_field(engine, attribute->object, eng_param_value(engine, value)->data, eng_param_value(engine, value)->size, f, &fields[f]);
            }
        }
        stencil_caster_t *caster = &block->casters[block->caster_count];
        caster->object = attribute->object;
        caster->fixed = (fields[1] & 0xFF) != 0;
        memcpy(&caster->length, &fields[2], sizeof(float));
        caster->redraw = (fields[3] & 0xFF) != 0;
        caster->mesh = entity_mesh_at(engine, attribute->object, fields[0]);
        const nmo_vertex_t *vertices = NULL;
        const nmo_face_t *faces = NULL;
        const nmo_mesh_state_t *state = caster_mesh(engine, caster->mesh, &vertices, &faces);
        if (state == NULL || vertices == NULL) {
            return false; /* "3dEntity hat keine Mesh!" */
        }
        block->caster_count++;
        int32_t face_count = (int32_t)state->face_count;
        caster->edges = eng_storage_calloc(engine->world_allocator, (size_t)(face_count > 0 ? 3 * face_count : 1), sizeof(*caster->edges));
        for (int32_t face = 0; caster->edges != NULL && state->face_vertex_indices != NULL && face < face_count; face++) {
            const uint16_t *k = &state->face_vertex_indices[3 * face];
            if (k[0] >= state->vertex_count || k[1] >= state->vertex_count || k[2] >= state->vertex_count) {
                continue;
            }
            stencil_edge_of_face(caster, state, vertices, face, k[0], k[1]);
            stencil_edge_of_face(caster, state, vertices, face, k[1], k[2]);
            stencil_edge_of_face(caster, state, vertices, face, k[2], k[0]);
        }
        caster->pairs = (int32_t (*)[2])eng_storage_calloc(engine->world_allocator, (size_t)(caster->edge_count > 0 ? caster->edge_count : 1),
                                               sizeof(*caster->pairs));
        caster->slots = caster->edge_count > 16383 ? 16383 : caster->edge_count;
        nmo_mesh_state_t *shadow = NULL;
        caster->shadow_entity = eng_create_object(engine, NMO_CID_3DENTITY, "ShadowEnt");
        caster->shadow_mesh = eng_create_mesh(engine, "ShadowMesh", 4 * caster->slots, 2 * caster->slots, &shadow);
        if (caster->shadow_entity == 0 || caster->shadow_mesh == 0) {
            return false; /* "ShadowEntity konnte nicht erstellt werden" */
        }
        for (int32_t s = 0; s < caster->slots; s++) {
            const uint16_t q = (uint16_t)(4 * s);
            const uint16_t quad[6] = {q, (uint16_t)(q + 2), (uint16_t)(q + 1), (uint16_t)(q + 1), (uint16_t)(q + 2),
                                      (uint16_t)(q + 3)};
            memcpy(&shadow->face_vertex_indices[6 * s], quad, sizeof(quad));
        }
        eng_entity_set_current_mesh(engine, caster->shadow_entity, caster->shadow_mesh);
    }
    return true;
}

/* SquareMagnitude-based normalisation, as the DLL inlines it (no zero test) */
static eng_vector_t unit_of(const eng_vector_t *v)
{
    double inv = 1.0 / sqrt((double)(v->x * v->x + v->y * v->y + v->z * v->z));
    return (eng_vector_t){(float)(inv * v->x), (float)(v->y * inv), (float)(v->z * inv)};
}

/* The light's direction for a caster: toward its target (a spot with one), else against its Z axis
   (in the world, as the DLL takes it) */
static eng_vector_t stencil_light_direction(nmo_engine_t *engine, int32_t light, int32_t object,
                                            const eng_vector_t *at, int32_t type)
{
    if (type == VX_LIGHTSPOT) {
        nmo_object_id_t id = eng_entity_at(engine, light)->id;
        int32_t target = eng_light(engine, id) != NULL
                             ? eng_entity_index(engine, eng_light_target(engine, id)) : -1;
        if (target >= 0) {
            eng_vector_t to = eng_entity_position(engine, target, object);
            eng_vector_t d = {at->x - to.x, at->y - to.y, at->z - to.z};
            return unit_of(&d);
        }
    }
    eng_vector_t dir, up, right;
    eng_entity_orientation(engine, light, &dir, &up, &right, -1);
    return (eng_vector_t){dir.x * -1.0f, dir.y * -1.0f, dir.z * -1.0f};
}

/* The silhouette and the volume of a caster this frame, in the object's space */
static void stencil_caster_update(nmo_engine_t *engine, stencil_caster_t *caster, int32_t light, int32_t type)
{
    int32_t object = eng_entity_index(engine, caster->object);
    const nmo_vertex_t *vertices = NULL;
    const nmo_face_t *faces = NULL;
    const nmo_mesh_state_t *state = caster_mesh(engine, caster->mesh, &vertices, &faces);
    if (object < 0 || state == NULL || vertices == NULL || faces == NULL) {
        return;
    }
    eng_vector_t at = eng_entity_position(engine, light, object);
    bool point = type == VX_LIGHTPOINT;
    eng_vector_t toward = point ? (eng_vector_t){0, 0, 0} : stencil_light_direction(engine, light, object, &at, type);
    caster->pair_count = 0;
    for (int32_t i = 0; i < caster->edge_count; i++) {
        const stencil_edge_t *e = &caster->edges[i];
        const nmo_vector_t *n0 = &faces[e->face0].normal;
        if (point) {
            eng_vector_t d = {at.x - e->centre0.x, at.y - e->centre0.y, at.z - e->centre0.z};
            toward = unit_of(&d);
        }
        bool lit0 = n0->x * toward.x + toward.z * n0->z + toward.y * n0->y >= 0.0f;
        if (e->face1 == -1) {
            if (lit0) {
                caster->pairs[caster->pair_count][0] = e->v1;
                caster->pairs[caster->pair_count++][1] = e->v0;
            }
            continue;
        }
        const nmo_vector_t *n1 = &faces[e->face1].normal;
        if (point) {
            eng_vector_t d = {at.x - e->centre1.x, at.y - e->centre1.y, at.z - e->centre1.z};
            toward = unit_of(&d);
        }
        bool lit1 = n1->x * toward.x + toward.z * n1->z + toward.y * n1->y >= 0.0f;
        if (lit0 && !lit1) {
            caster->pairs[caster->pair_count][0] = e->v0;
            caster->pairs[caster->pair_count++][1] = e->v1;
        } else if (!lit0 && lit1) {
            caster->pairs[caster->pair_count][0] = e->v1;
            caster->pairs[caster->pair_count++][1] = e->v0;
        }
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, caster->shadow_mesh);
    if (copy == NULL) {
        return;
    }
    for (int32_t s = 0; s < caster->slots; s++) {
        nmo_vertex_t *v = &copy->vertices[4 * s];
        if (s >= caster->pair_count) {
            for (int k = 0; k < 4; k++) {
                v[k].position = (nmo_vector_t){0.0f, 0.0f, 0.0f}; /* a quad with no room: out of the way */
            }
            continue;
        }
        eng_vector_t pa = mesh_point(vertices, caster->pairs[s][0]), pb = mesh_point(vertices, caster->pairs[s][1]);
        eng_vector_t da = toward, db = toward;
        if (point) {
            eng_vector_t a = {at.x - pa.x, at.y - pa.y, at.z - pa.z}, c = {at.x - pb.x, at.y - pb.y, at.z - pb.z};
            da = unit_of(&a);
            db = unit_of(&c);
        }
        v[0].position = (nmo_vector_t){pa.x, pa.y, pa.z};
        v[1].position = (nmo_vector_t){pb.x, pb.y, pb.z};
        v[2].position = (nmo_vector_t){pa.x - da.x * caster->length, pa.y - da.y * caster->length,
                                       pa.z - da.z * caster->length};
        v[3].position = (nmo_vector_t){pb.x - db.x * caster->length, pb.y - db.y * caster->length,
                                       pb.z - db.z * caster->length};
    }
    eng_mesh_vertices_moved(engine, copy, false);
}

/*
 * TT_SceneStencilShadow's render callback: each caster's volume drawn to the
 * stencil only, its front then (turned over) its back; the ShadowSprite
 * over the screen where the stencil is not 0; the casters asking for it
 * drawn again there without the depth test. As in CK, a stencil-only mesh
 * writes 1 where it passes the depth test whatever the block's increment
 * and decrement states, so the shadow is wherever a volume shows. The DLL
 * clears the stencil first; the frame's clear stands in for it here.
 */
static void stencil_shadow_draw(nmo_engine_t *engine, stencil_block_t *block)
{
    nmo_engine_stencil_t saved = (*eng_render_stencil(engine));
    for (int pass = 0; pass < 2; pass++) {
        for (int32_t i = 0; i < block->caster_count; i++) {
            const stencil_caster_t *caster = &block->casters[i];
            int32_t object = eng_entity_index(engine, caster->object);
            if (object < 0 || caster->shadow_entity == 0) {
                continue;
            }
            nmo_engine_draw_t *draw = eng_render_entity_mesh(engine, caster->shadow_entity, caster->shadow_mesh,
                                                             &eng_entity_at(engine, object)->world, false);
            if (draw != NULL) {
                draw->stencil_only = true;
                draw->mirrored = pass == 1;
            }
        }
    }
    eng_render_use_stencil_bits(engine, 1u);
    nmo_engine_stencil_t *stencil = eng_render_stencil(engine);
    stencil->enabled = true;
    stencil->func = VXCMP_NOTEQUAL;
    stencil->fail = stencil->zfail = stencil->pass = VXSTENCILOP_KEEP;
    stencil->ref = 0;
    stencil->mask = 0xFFFFFFFFu;
    stencil->write_mask = 0xFFu;
    if (block->sprite != 0) {
        const eng_screen_mode_t *mode =
            &eng_screen_modes[eng_render_screen_mode(engine) >= 0 && eng_render_screen_mode(engine) < ENG_SCREEN_MODE_COUNT
                                  ? eng_render_screen_mode(engine)
                                  : 0];
        eng_show(engine, block->sprite, 1);
        eng_render_2d_entity(engine, block->sprite, (float)mode->width, (float)mode->height);
        eng_show(engine, block->sprite, 0);
    }
    for (int32_t i = 0; i < block->caster_count; i++) {
        const stencil_caster_t *caster = &block->casters[i];
        int32_t object = eng_entity_index(engine, caster->object);
        nmo_object_id_t mesh = object >= 0 ? nmo_engine_entity_mesh_id(engine, caster->object) : 0;
        if (!caster->redraw || mesh == 0) {
            continue;
        }
        nmo_engine_draw_t *draw = eng_render_entity_mesh(engine, caster->object, mesh,
                                                         &eng_entity_at(engine, object)->world, false);
        if (draw != NULL) {
            draw->no_z_test = true;
        }
    }
    (*eng_render_stencil(engine)) = saved;
}


nmo_status_t nmo_engine_stencil_shadows_register(nmo_engine_t *engine)
{
    if (eng_manager_slot_state(engine, ENG_MANAGER_SLOT_STENCIL_SHADOWS) != NULL) {
        return NMO_OK;
    }
    return eng_add_manager(engine, &stencil_shadows_manager, NULL);
}

int32_t nmo_engine_block_queue_stencil_shadow(nmo_engine_block_t *b, nmo_object_id_t light_id, int matrix_local)
{
    nmo_engine_t *engine = b->engine;
    int32_t light = eng_entity_index(engine, light_id);
    if (light < 0) return VX_LIGHTPOINT;
    const nmo_light_state_t *light_state = eng_light(engine, eng_entity_at(engine, light)->id);
    int32_t light_type = light_state != NULL ? (int32_t)light_state->light_data.type : VX_LIGHTPOINT;
    nmo_engine_block_set_local_value(b, matrix_local, &eng_entity_at(engine, light)->world, sizeof(eng_matrix_t));
    stencil_shadows_state_t *tr =
        (stencil_shadows_state_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_STENCIL_SHADOWS);
    int32_t *queued = NULL;
    if (tr != NULL && NMO_ARRAY_PUSH(&tr->stencil_frame, engine->world_allocator, queued)) {
        *queued = b->node;
    }
    stencil_block(engine, b->node, true);
    return light_type;
}

bool nmo_engine_block_prepare_stencil_shadow(nmo_engine_block_t *b, int color_input,
    const nmo_engine_stencil_shadow_slots_t *slots)
{
    nmo_engine_t *engine = b->engine;
    stencil_block_t *block = stencil_block(engine, b->node, false);
    if (block == NULL) return false;
    block->sprite = eng_create_object(engine, NMO_CID_2DENTITY, "ShadowSprite");
    block->material = eng_create_object(engine, NMO_CID_MATERIAL, "ShadowMat");
    nmo_material_state_t *material = eng_material_mut(engine, block->material);
    if (block->sprite == 0 || material == NULL) {
        return false; /* "Sprite konnte nicht erstellt werden" */
    }
    float color[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, color_input, color, sizeof(color));
    const float black[4] = {0.0f, 0.0f, 0.0f, 1.0f}, white[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    memcpy(&material->ambient, black, sizeof(black));
    memcpy(&material->diffuse, color, sizeof(color));
    memcpy(&material->specular, black, sizeof(black));
    memcpy(&material->emissive, white, sizeof(white));
    material->alpha_blend = true;
    material->source_blend = VXBLEND_SRCALPHA;
    material->dest_blend = VXBLEND_INVSRCALPHA;
    eng_add_to_level_scene(engine, block->sprite);
    const nmo_2dentity_state_t *sprite = eng_2d(engine, block->sprite);
    if (sprite != NULL) {
        /* SetHomogeneousCoordinates */
        eng_2d_set_flags(engine, block->sprite, sprite->flags | CK_2DENTITY_USEHOMOGENEOUSCOORD);
        eng_2d_set_material(engine, block->sprite, block->material);
    }
    eng_2d_set_position(engine, block->sprite, 0.0f, 0.0f, true, false, 0);
    eng_2d_set_size(engine, block->sprite, 1.0f, 1.0f, true, false);
    eng_show(engine, block->sprite, 0);
    uint32_t ids[2] = {(uint32_t)block->sprite, (uint32_t)block->material};
    nmo_engine_block_set_local_value(b, slots->sprite, &ids[0], sizeof(ids[0]));
    nmo_engine_block_set_local_value(b, slots->material, &ids[1], sizeof(ids[1]));
    int32_t type = attribute_type_named(engine, "StencilShadow");
    if (type >= 0 && !stencil_casters_make(b, block, type, slots->caster_count)) {
        return false;
    }
    return true;
}

void nmo_engine_block_update_stencil_shadow(nmo_engine_block_t *b, nmo_object_id_t light_id,
    int32_t light_type, bool include_fixed)
{
    nmo_engine_t *engine = b->engine;
    int32_t light = eng_entity_index(engine, light_id);
    stencil_block_t *block = stencil_block(engine, b->node, false);
    if (light < 0) return;
    for (int32_t i = 0; block != NULL && i < block->caster_count; i++) {
        if (block->casters[i].fixed && !include_fixed) {
            continue;
        }
        stencil_caster_update(engine, &block->casters[i], light, light_type);
    }
}

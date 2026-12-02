/** @file nodal_path.c Saved node networks, A* and route navigation. */

#include "collision_internal.h"

#include "../animation/animation_character.h"
#include "../../kernel/entity3d/curve.h"
#include "core/nmo_arena.h"
#include "engine/sdk/nmo_engine_nodal_path.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

void eng_collision_graph_free(nmo_engine_t *engine, nodal_graph_t *graph)
{
    for (int32_t i = 0; i < graph->count; i++) {
        eng_storage_free(engine->world_allocator, graph->states[i].edges);
    }
    eng_storage_free(engine->world_allocator, graph->states);
    graph->states = NULL;
    graph->count = 0;
}

#define N3DGRAPH_IDENTIFIER 2000666u

/* The nodal path of a group (its Nodal Path attribute's graph); NULL when it has none */
static nodal_graph_t *graph_of(nmo_engine_t *engine, nmo_object_id_t group)
{
    collision_manager_t *cm = eng_collision_manager(engine);
    for (size_t i = 0; cm != NULL && group != 0 && i < cm->graphs.count; i++) {
        if (NMO_ARRAY_DATA(struct nodal_graph, &cm->graphs)[i].group == group) {
            return &NMO_ARRAY_DATA(struct nodal_graph, &cm->graphs)[i];
        }
    }
    return NULL;
}

/* SeekPosition: the state of a node; -1 when it is none */
static int32_t graph_seek(const nodal_graph_t *graph, nmo_object_id_t node)
{
    for (int32_t i = 0; i < graph->count; i++) {
        if (graph->states[i].node == node) {
            return i;
        }
    }
    return -1;
}

static nodal_edge_t *graph_edge(nodal_graph_t *graph, nmo_object_id_t s, nmo_object_id_t e)
{
    int32_t si = graph_seek(graph, s), ei = graph_seek(graph, e);
    if (si < 0 || ei < 0) {
        return NULL;
    }
    for (int32_t k = 0; k < graph->states[si].edge_count; k++) {
        if (graph->states[si].edges[k].successor == ei) {
            return &graph->states[si].edges[k];
        }
    }
    return NULL;
}

/* DeleteState: the node out, its links and the links to it too */
static void graph_delete_state(nmo_engine_t *engine, nodal_graph_t *graph, int32_t ni)
{
    eng_storage_free(engine->world_allocator, graph->states[ni].edges);
    memmove(&graph->states[ni], &graph->states[ni + 1],
            (size_t)(graph->count - ni - 1) * sizeof(nodal_state_t));
    graph->count--;
    for (int32_t i = 0; i < graph->count; i++) {
        nodal_state_t *state = &graph->states[i];
        for (int32_t k = 0; k < state->edge_count;) {
            int32_t successor = state->edges[k].successor;
            if (successor == ni) {
                memmove(&state->edges[k], &state->edges[k + 1],
                        (size_t)(state->edge_count - k - 1) * sizeof(nodal_edge_t));
                state->edge_count--;
            } else {
                state->edges[k].successor = successor > ni ? successor - 1 : successor;
                k++;
            }
        }
    }
}

/* UpdateDistance: the nodes' positions (a node gone leaves the graph), then the links' lengths */
static void graph_update_distance(nmo_engine_t *engine, nodal_graph_t *graph)
{
    for (int32_t i = 0; i < graph->count;) {
        int32_t index = eng_entity_index(engine, graph->states[i].node);
        if (index < 0 && !nmo_world_has(engine->world, graph->states[i].node)) {
            graph_delete_state(engine, graph, i); /* GetSafeEntity */
            continue;
        }
        graph->states[i].position =
            index >= 0 ? eng_entity_position(engine, index, -1) : v3(0.0f, 0.0f, 0.0f);
        i++;
    }
    for (int32_t i = 0; i < graph->count; i++) {
        for (int32_t k = 0; k < graph->states[i].edge_count; k++) {
            eng_vector_t d =
                vsub(graph->states[i].position, graph->states[graph->states[i].edges[k].successor].position);
            graph->states[i].edges[k].distance = nmo_vector_magnitude(&d);
        }
    }
}

/*
 * CreateFromChunk: the graph the Create Nodal Path block saved in its state
 * chunk local (the nodes, their occupiers in version 2, each link's
 * activity, difficulty and successor), without links to themselves (Clean),
 * the lengths from the nodes' positions.
 */
static void graph_load(nmo_engine_t *engine, nodal_graph_t *graph, nmo_object_id_t chunk_param)
{
    /* a block's state chunk is a local: the module's IDs are the chunk's either way */
    const eng_module_t *module = eng_module_of(engine, chunk_param, NULL);
    nmo_object_id_t holder = 0;
    const nmo_parameter_state_t *value =
        chunk_param != 0 ? eng_parameter_saved_state(engine, chunk_param, &module, &holder) : NULL;
    if (value == NULL || value->mode != CKPARAM_MODE_SUBCHUNK || value->subchunk == NULL) {
        return;
    }
    nmo_arena_t *arena = nmo_arena_create(engine->host_allocator, 4096u);
    nmo_chunk_t *chunk = arena != NULL ? nmo_chunk_clone(value->subchunk, arena) : NULL;
    int32_t version = 0, count = 0;
    if (chunk != NULL && nmo_chunk_start_read(chunk) == NMO_OK &&
        nmo_chunk_seek_identifier(chunk, N3DGRAPH_IDENTIFIER) == NMO_OK &&
        nmo_chunk_read_int(chunk, &version) == NMO_OK && (version == 1 || version == 2) &&
        nmo_chunk_read_int(chunk, &count) == NMO_OK && count >= 0) {
        graph->states = eng_storage_calloc(engine->world_allocator, (size_t)count + 1, sizeof(nodal_state_t));
        for (int32_t i = 0; graph->states != NULL && i < count; i++) {
            nodal_state_t *state = &graph->states[graph->count++];
            nmo_object_id_t id = 0, occupier = 0;
            int32_t edges = 0;
            nmo_chunk_read_object_id(chunk, &id);
            if (version == 2) {
                nmo_chunk_read_object_id(chunk, &occupier);
            }
            state->node = id != 0 && module != NULL ? eng_module_id(module, id) : 0;
            state->occupier = occupier != 0 && module != NULL ? eng_module_id(module, occupier) : 0;
            nmo_chunk_read_int(chunk, &edges);
            state->edges =
                edges > 0 ? eng_storage_calloc(engine->world_allocator, (size_t)edges, sizeof(nodal_edge_t))
                          : NULL;
            for (int32_t k = 0; state->edges != NULL && k < edges; k++) {
                nodal_edge_t *edge = &state->edges[state->edge_count++];
                nmo_chunk_read_int(chunk, &edge->active);
                nmo_chunk_read_float(chunk, &edge->difficulty);
                nmo_chunk_read_int(chunk, &edge->successor);
            }
        }
        for (int32_t i = 0; i < graph->count; i++) {
            nodal_state_t *state = &graph->states[i];
            for (int32_t k = 0; k < state->edge_count;) {
                int32_t successor = state->edges[k].successor;
                if (successor == i || successor < 0 || successor >= graph->count) { /* Clean */
                    memmove(&state->edges[k], &state->edges[k + 1],
                            (size_t)(state->edge_count - k - 1) * sizeof(nodal_edge_t));
                    state->edge_count--;
                } else {
                    k++;
                }
            }
        }
        graph_update_distance(engine, graph);
    }
    nmo_arena_destroy(arena);
}

/* ActivateEdge: the dynamic activity, or both */
static void graph_activate_edge(nodal_graph_t *graph, nmo_object_id_t s, nmo_object_id_t e, bool active,
                                bool dynamic)
{
    nodal_edge_t *edge = graph_edge(graph, s, e);
    if (edge == NULL) {
        return;
    }
    int32_t bits = dynamic ? EDGE_DYNAMIC : (EDGE_BASIC | EDGE_DYNAMIC);
    edge->active = active ? (edge->active | bits) : (edge->active & ~bits);
}

/* ActivateState: the dynamic activity of the node's links and of the links to it */
static void graph_activate_state(nodal_graph_t *graph, nmo_object_id_t node, bool active)
{
    int32_t sp = graph_seek(graph, node);
    for (int32_t i = 0; sp >= 0 && i < graph->count; i++) {
        for (int32_t k = 0; k < graph->states[i].edge_count; k++) {
            nodal_edge_t *edge = &graph->states[i].edges[k];
            if (i == sp || edge->successor == sp) {
                edge->active = active ? (edge->active | EDGE_DYNAMIC) : (edge->active & ~EDGE_DYNAMIC);
            }
        }
    }
}

/* ResetActivity: no occupiers, the dynamic activity back to the basic one */
static void graph_reset_activity(nodal_graph_t *graph)
{
    for (int32_t i = 0; i < graph->count; i++) {
        graph->states[i].occupier = 0;
        for (int32_t k = 0; k < graph->states[i].edge_count; k++) {
            nodal_edge_t *edge = &graph->states[i].edges[k];
            edge->active =
                (edge->active & EDGE_BASIC) ? (edge->active | EDGE_DYNAMIC) : (edge->active & ~EDGE_DYNAMIC);
        }
    }
}

/* SetOccupier: false when another occupies the node (or it is none) */
static bool graph_set_occupier(nodal_graph_t *graph, nmo_object_id_t node, nmo_object_id_t occupier)
{
    int32_t i = graph_seek(graph, node);
    if (i < 0) {
        return false;
    }
    if (occupier != 0 && graph->states[i].occupier != 0 && graph->states[i].occupier != occupier) {
        return false;
    }
    graph->states[i].occupier = occupier;
    return true;
}

static nmo_object_id_t graph_occupier(const nodal_graph_t *graph, nmo_object_id_t node)
{
    int32_t i = graph_seek(graph, node);
    return i >= 0 ? graph->states[i].occupier : 0;
}

static bool graph_edge_active(nodal_graph_t *graph, nmo_object_id_t s, nmo_object_id_t e)
{
    const nodal_edge_t *edge = graph_edge(graph, s, e);
    return edge != NULL && (edge->active & EDGE_DYNAMIC) != 0;
}

static float graph_distance(const nodal_graph_t *graph, int32_t a, int32_t b)
{
    eng_vector_t d = vsub(graph->states[a].position, graph->states[b].position);
    return nmo_vector_magnitude(&d);
}

/*
 * N3DGraph::FindPath: A* over the links active (basic or dynamic), not
 * through occupied nodes with `occupation`; a link costs its difficulty
 * times its length. The path's nodes, start first, in `path` (when given);
 * the node to go to next, 0 when there is no way.
 */
static nmo_object_id_t graph_find_path(const nmo_engine_t *engine, nodal_graph_t *graph, nmo_object_id_t start,
                                       nmo_object_id_t goal, nmo_object_id_t **path, int32_t *path_count,
                                       bool basic, bool occupation)
{
    if (path != NULL) {
        *path = NULL;
        *path_count = 0;
    }
    int32_t activity = basic ? EDGE_BASIC : EDGE_DYNAMIC;
    int32_t s = graph_seek(graph, start), g = graph_seek(graph, goal);
    if (s < 0 || g < 0) {
        return 0;
    }
    size_t capacity = (size_t)graph->count * 2u + 4u;
    int32_t *open = (int32_t *)eng_storage_calloc(engine->host_allocator, capacity, sizeof(int32_t));
    int32_t opened = 0;
    if (open == NULL) {
        return 0;
    }
    nodal_state_t *states = graph->states;
    states[s].g = 0.0f;
    states[s].h = graph_distance(graph, s, g);
    states[s].f = states[s].g + states[s].h;
    states[s].parent = -1;
#define PUSH_OPEN(n)                                                                                         \
    do {                                                                                                     \
        states[n].flag |= 1u;                                                                                \
        int32_t at_ = 0;                                                                                     \
        while (at_ < opened && !(states[n].f < states[open[at_]].f))                                         \
            at_++;                                                                                           \
        if ((size_t)opened == capacity &&                                                                    \
            !eng_storage_reserve(engine->host_allocator, (void **)&open, &capacity, (size_t)opened + 1u,     \
                                 sizeof(int32_t))) {                                                         \
            break;                                                                                           \
        }                                                                                                    \
        memmove(&open[at_ + 1], &open[at_], (size_t)(opened - at_) * sizeof(int32_t));                       \
        open[at_] = (n);                                                                                     \
        opened++;                                                                                            \
    } while (0)
    PUSH_OPEN(s);
    nmo_object_id_t next = 0;
    bool found = false;
    while (opened > 0) {
        int32_t n = open[0];
        memmove(&open[0], &open[1], (size_t)(opened - 1) * sizeof(int32_t));
        opened--;
        states[n].flag &= ~1u;
        if (n == g) {
            found = true;
            int32_t count = 0;
            for (int32_t k = n; states[k].parent >= 0 && k != states[k].parent; k = states[k].parent) {
                count++;
            }
            if (path != NULL) {
                *path = (nmo_object_id_t *)eng_storage_calloc(engine->host_allocator, (size_t)count + 1u,
                                                              sizeof(nmo_object_id_t));
                int32_t k = n, at = count;
                while (*path != NULL && states[k].parent >= 0 && k != states[k].parent) {
                    (*path)[at--] = states[k].node;
                    k = states[k].parent;
                }
                if (*path != NULL) {
                    (*path)[0] = states[k].node;
                    *path_count = count + 1;
                    next = count > 0 ? (*path)[1] : 0;
                }
            } else {
                int32_t k = n;
                while (states[k].parent >= 0 && k != states[k].parent) {
                    next = states[k].node;
                    k = states[k].parent;
                }
            }
            break;
        }
        for (int32_t e = 0; e < states[n].edge_count; e++) {
            const nodal_edge_t *edge = &states[n].edges[e];
            if (!(edge->active & activity)) {
                continue;
            }
            int32_t m = edge->successor;
            if (occupation && states[m].occupier != 0) {
                continue;
            }
            float newg = states[n].g + edge->difficulty * edge->distance;
            if (states[m].flag != 0 && states[m].g <= newg) {
                continue;
            }
            states[m].parent = n;
            states[m].g = newg;
            states[m].h = graph_distance(graph, m, g);
            states[m].f = states[m].g + states[m].h;
            states[m].flag &= ~2u;
            if (!(states[m].flag & 1u)) {
                PUSH_OPEN(m);
            }
        }
        states[n].flag |= 2u;
    }
#undef PUSH_OPEN
    (void)found;
    for (int32_t i = 0; i < graph->count; i++) {
        states[i].flag = 0;
    }
    eng_storage_free(engine->host_allocator, open);
    return next;
}

/* The group's nodal path the block's input names; NULL (an exception in the DLL) when it has none */

bool nmo_engine_nodal_exists(nmo_engine_t *engine, nmo_object_id_t network)
{
    return graph_of(engine, network) != NULL;
}

void nmo_engine_nodal_load(nmo_engine_t *engine, nmo_object_id_t group, nmo_object_id_t parameter)
{
    collision_manager_t *cm = eng_collision_manager(engine);
    if (cm == NULL) {
        return;
    }
    nodal_graph_t *graph = graph_of(engine, group);
    if (graph == NULL) {
        if (!NMO_ARRAY_PUSH(&cm->graphs, engine->world_allocator, graph)) {
            return;
        }
        graph->group = group;
    } else {
        eng_collision_graph_free(engine, graph);
    }
    graph_load(engine, graph, parameter);
}

void nmo_engine_nodal_reset(nmo_engine_t *engine, nmo_object_id_t group)
{
    nodal_graph_t *graph = graph_of(engine, group);
    if (graph != NULL) {
        graph_reset_activity(graph);
    }
}

void nmo_engine_nodal_refresh(nmo_engine_t *engine, nmo_object_id_t group)
{
    nodal_graph_t *graph = graph_of(engine, group);
    if (graph != NULL) {
        graph_update_distance(engine, graph);
    }
}

void nmo_engine_nodal_set_link(nmo_engine_t *engine, nmo_object_id_t group, nmo_object_id_t from,
                               nmo_object_id_t to, bool active)
{
    nodal_graph_t *graph = graph_of(engine, group);
    if (graph != NULL) {
        graph_activate_edge(graph, from, to, active, true);
    }
}

void nmo_engine_nodal_set_node(nmo_engine_t *engine, nmo_object_id_t group, nmo_object_id_t node, bool active)
{
    nodal_graph_t *graph = graph_of(engine, group);
    if (graph != NULL) {
        graph_activate_state(graph, node, active);
    }
}

void nmo_engine_nodal_release_node(nmo_engine_t *engine, nmo_object_id_t group, nmo_object_id_t node)
{
    nodal_graph_t *graph = graph_of(engine, group);
    if (graph != NULL) {
        graph_set_occupier(graph, node, 0);
    }
}

bool nmo_engine_nodal_route(nmo_engine_t *engine, nmo_object_id_t group, nmo_object_id_t from,
                            nmo_object_id_t to, nmo_object_id_t result)
{
    nodal_graph_t *graph = graph_of(engine, group);
    if (graph == NULL || result == 0 || graph_seek(graph, from) < 0 || graph_seek(graph, to) < 0) {
        return false;
    }
    nmo_object_id_t *path = NULL;
    int32_t count = 0;
    eng_group_clear(engine, result);
    graph_find_path(engine, graph, from, to, &path, &count, false, false);
    for (int32_t i = 0; i < count; i++) {
        eng_group_add(engine, result, path[i]);
    }
    eng_storage_free(engine->host_allocator, path);
    return true;
}

bool nmo_engine_nodal_curve(nmo_engine_t *engine, nmo_object_id_t group, nmo_object_id_t curve)
{
    if (engine == NULL) {
        return false;
    }
    int32_t count = nmo_engine_group_count(engine, group);
    eng_curve_properties_t properties;
    if (curve == 0 || !eng_curve_get_properties(engine, curve, &properties)) {
        return false;
    }
    const eng_curve_points_t *points = eng_curve_points(engine, curve);
    eng_curve_points_t old = {NULL, 0};
    if (points != NULL) {
        eng_curve_clone_points(engine->host_allocator, &old, points);
    }
    const eng_curve_points_t none = {NULL, 0};
    eng_curve_set_points(engine, curve, &none);
    for (size_t i = 0; i < old.count; i++) {
        nmo_engine_destroy_object(engine, old.ids[i]);
    }
    eng_storage_free(engine->host_allocator, old.ids);
    for (int32_t i = 0; i < count; i++) {
        int32_t node = eng_entity_index(engine, nmo_engine_group_object(engine, group, i));
        nmo_object_id_t point =
            eng_create_related_object_with_options(engine, curve, NMO_CID_CURVEPOINT, "CurvePoint", false);
        int32_t index = eng_entity_index(engine, point);
        if (index < 0 || node < 0) {
            continue;
        }
        eng_vector_t pos = eng_entity_position(engine, node, -1);
        eng_entity_set_position(engine, index, &pos, -1, false);
        eng_curve_insert_point(engine, curve, 0, point);
    }
    return true;
}

nmo_object_id_t nmo_engine_nodal_nearest(nmo_engine_t *engine, nmo_object_id_t group, nmo_object_id_t entity)
{
    int32_t object = engine != NULL ? eng_entity_index(engine, entity) : -1;
    if (object < 0) {
        return 0;
    }
    eng_vector_t pos = eng_entity_position(engine, object, -1);
    nmo_object_id_t s = 0;
    float least = FLT_MAX;
    int32_t count = nmo_engine_group_count(engine, group);
    for (int32_t i = 0; i < count; i++) {
        nmo_object_id_t id = nmo_engine_group_object(engine, group, i);
        int32_t index = eng_entity_index(engine, id);
        if (index < 0) {
            continue;
        }
        eng_vector_t d = vsub(eng_entity_position(engine, index, -1), pos);
        float m = d.x * d.x + d.y * d.y + d.z * d.z;
        if (m < least) {
            least = m;
            s = id;
        }
    }
    return s;
}

nmo_object_id_t nmo_engine_nodal_driver(nmo_engine_t *engine, nmo_object_id_t self, nmo_vector_t *position)
{
    if (engine == NULL || position == NULL) {
        return 0;
    }
    int32_t carac = eng_entity_index(engine, eng_character_floor_reference(engine, self));
    if (carac < 0) {
        carac = eng_entity_index(engine, nmo_engine_character_root(engine, self));
        if (carac < 0) {
            return 0;
        }
    }
    nmo_object_id_t carac_id = eng_entity_at(engine, carac)->id;
    eng_vector_t carpos = eng_entity_position(engine, carac, -1);
    carpos.y = 0.0f;
    *position = carpos;
    return carac_id;
}

nmo_object_id_t nmo_engine_nodal_nearest_reachable(nmo_engine_t *engine, nmo_object_id_t group,
                                                   const nmo_vector_t *position, nmo_object_id_t goal)
{
    nodal_graph_t *graph = graph_of(engine, group);
    if (graph == NULL || position == NULL) {
        return 0;
    }
    nmo_vector_t carpos = *position;
    nmo_object_id_t nearest = 0;
    float least = 1e17f;
    for (int32_t i = 0; i < graph->count; i++) {
        nmo_object_id_t node = graph->states[i].node;
        int32_t index = eng_entity_index(engine, node);
        if (index < 0) {
            continue;
        }
        eng_vector_t pos = eng_entity_position(engine, index, -1);
        float d2 = (carpos.x - pos.x) * (carpos.x - pos.x) + (carpos.z - pos.z) * (carpos.z - pos.z);
        if (d2 < least &&
            (goal == node || graph_find_path(engine, graph, node, goal, NULL, NULL, true, false) != 0)) {
            least = d2;
            nearest = node;
        }
    }
    return nearest;
}

nmo_engine_nodal_progress_t nmo_engine_nodal_advance(nmo_engine_t *engine, nmo_object_id_t group,
                                                     const nmo_engine_nodal_travel_t *travel,
                                                     nmo_engine_nodal_leg_t *leg,
                                                     nmo_engine_nodal_visit_fn visit, void *user)
{
    nodal_graph_t *graph = graph_of(engine, group);
    if (graph == NULL || travel == NULL || leg == NULL) {
        return NMO_ENGINE_NODAL_INVALID;
    }
    *leg = (nmo_engine_nodal_leg_t){0};
    nmo_object_id_t self = travel->character, oldnode = travel->previous, nodetogo = travel->next,
                    goal = travel->goal;
    nmo_vector_t carpos = travel->position;
    float prox = travel->guard_distance;
    bool occupation = travel->mark_occupation;
    int32_t old_index = eng_entity_index(engine, oldnode);
    if (old_index >= 0 && occupation) {
        eng_vector_t d = vsub(eng_entity_position(engine, old_index, -1), carpos);
        if (sqrtf(d.x * d.x + d.z * d.z) > prox) {
            graph_set_occupier(graph, oldnode, 0);
        }
    }
    if (nodetogo == 0) {
        return NMO_ENGINE_NODAL_INVALID;
    }
    if (oldnode != 0 && occupation) {
        nmo_object_id_t occ = graph_occupier(graph, nodetogo);
        if (occ != 0 && occ != self && nodetogo != goal) {
            nodetogo = oldnode;
        }
    }
    int32_t to = eng_entity_index(engine, nodetogo);
    eng_vector_t nodepos = to >= 0 ? eng_entity_position(engine, to, -1) : v3(0.0f, 0.0f, 0.0f);
    eng_vector_t dist = v3(nodepos.x - carpos.x, 0.0f, nodepos.z - carpos.z);
    float distance = sqrtf(dist.x * dist.x + dist.z * dist.z);
    if (distance < prox) {
        if (oldnode != 0) {
            graph_activate_edge(graph, oldnode, nodetogo, true, true);
            graph_activate_edge(graph, nodetogo, oldnode, true, true);
        }
        if (nodetogo == goal) {
            return NMO_ENGINE_NODAL_REACHED;
        }
        if (occupation && !graph_set_occupier(graph, nodetogo, self)) {
            return NMO_ENGINE_NODAL_WAITING;
        }
        oldnode = nodetogo;
        if (visit != NULL) {
            visit(user, oldnode);
            graph = graph_of(engine, group);
            if (graph == NULL) {
                return NMO_ENGINE_NODAL_BLOCKED;
            }
        }
        nodetogo = graph_find_path(engine, graph, oldnode, goal, NULL, NULL, false, false);
        if (nodetogo == 0) {
            nodetogo = graph_find_path(engine, graph, oldnode, goal, NULL, NULL, true, false);
            if (nodetogo == 0) {
                return NMO_ENGINE_NODAL_BLOCKED;
            }
            if (!graph_edge_active(graph, oldnode, nodetogo)) {
                nodetogo = oldnode;
            }
        }
        if (occupation) {
            nmo_object_id_t occ = graph_occupier(graph, nodetogo);
            if (occ != 0 && occ != self && nodetogo != goal) {
                nodetogo = graph_find_path(engine, graph, oldnode, goal, NULL, NULL, true, true);
                if (nodetogo == 0 || !graph_edge_active(graph, oldnode, nodetogo)) {
                    nodetogo = oldnode;
                }
            }
        }
        graph_activate_edge(graph, oldnode, nodetogo, false, true);
        graph_activate_edge(graph, nodetogo, oldnode, false, true);
        to = eng_entity_index(engine, nodetogo);
        nodepos = to >= 0 ? eng_entity_position(engine, to, -1) : v3(0.0f, 0.0f, 0.0f);
        dist = v3(nodepos.x - carpos.x, 0.0f, nodepos.z - carpos.z);
        distance = sqrtf(dist.x * dist.x + dist.z * dist.z);
        leg->next_changed = true;
    }
    leg->next = nodetogo;
    leg->distance = distance;
    leg->displacement = dist;
    return NMO_ENGINE_NODAL_MOVING;
}

bool nmo_engine_nodal_heading(nmo_engine_t *engine, nmo_object_id_t id, int32_t direction,
                              const nmo_engine_nodal_leg_t *leg, nmo_engine_nodal_heading_t *heading)
{
    int32_t character = engine != NULL ? eng_entity_index(engine, id) : -1;
    if (character < 0 || leg == NULL || heading == NULL) {
        return false;
    }
    nmo_vector_t dist = leg->displacement;
    float distance = leg->distance;
    eng_vector_t dir = v3(0.0f, 0.0f, 0.0f), dirx = v3(0.0f, 0.0f, 0.0f);
    switch (direction) {
    case 1:
    case 2:
        eng_entity_orientation(engine, character, &dirx, NULL, &dir, -1);
        break;
    case 3:
    case 4:
        eng_entity_orientation(engine, character, NULL, &dir, &dirx, -1);
        break;
    case 5:
    case 6:
        eng_entity_orientation(engine, character, &dir, NULL, &dirx, -1);
        break;
    default:
        break;
    }
    if (direction == 2 || direction == 4 || direction == 6) {
        dir = v3(-dir.x, -dir.y, -dir.z);
    }
    if (direction == 1 || direction == 4 || direction == 6) {
        dirx = v3(-dirx.x, -dirx.y, -dirx.z);
    }
    eng_vector_t up = eng_vector_cross(&dir, &dirx);
    float inv = 1.0f / distance;
    float ahead = dir.x * dist.x * inv + dir.z * dist.z * inv,
          side = dirx.x * dist.x * inv + dirx.z * dist.z * inv;
    *heading = (nmo_engine_nodal_heading_t){up, ahead, side};
    return true;
}

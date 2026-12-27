/**
 * @file path.c Route graph, path searches and character followers.
 *
 * The manager searches before behavior execution. It uses A* across grid
 * cells and between linkers such as doors and teleporters. A search runs to
 * completion in that manager pass and follower timers use engine time.
 */


#include "path_internal.h"

const float eng_gp_successor_index_cost[12] = {DISTANCE_DIAGONAL, DISTANCE_JUXTAPOSE, DISTANCE_DIAGONAL,
                                               DISTANCE_JUXTAPOSE, DISTANCE_DIAGONAL, DISTANCE_JUXTAPOSE,
                                               DISTANCE_DIAGONAL, DISTANCE_JUXTAPOSE, DISTANCE_DIAGONAL,
                                               DISTANCE_JUXTAPOSE, DISTANCE_DIAGONAL, DISTANCE_JUXTAPOSE};
const float eng_gp_successor_index_cost2[6] = {DISTANCE_JUXTAPOSE, DISTANCE_JUXTAPOSE, DISTANCE_JUXTAPOSE,
                                               DISTANCE_JUXTAPOSE, DISTANCE_JUXTAPOSE, DISTANCE_JUXTAPOSE};

/* ============================================================================
 * Nodes, linkers, paths and open lists
 * ============================================================================ */

static bool node_set(nmo_allocator_t *allocator, gp_node_t *node, int32_t index, int32_t grids)
{
    node->ctx = nmo_alloc_zeroed_array(allocator, 1, sizeof(*node->ctx), 0);
    node->case_index = index;
    node->linker_obs = grids > 0 ? nmo_alloc_zeroed_array(allocator, (size_t)grids, sizeof(*node->linker_obs), 0) : NULL;
    return node->ctx != NULL && (grids == 0 || node->linker_obs != NULL);
}

static gp_linker_t *linker_new(nmo_allocator_t *allocator, size_t contexts, int32_t layers)
{
    gp_linker_t *linker = nmo_alloc_zeroed_array(allocator, 1, sizeof(*linker), 0);
    if (linker == NULL) {
        return NULL;
    }
    linker->type = TC_DOOR;
    linker->ctx = nmo_alloc_zeroed_array(allocator, contexts, sizeof(*linker->ctx), 0);
    linker->layer_count = layers;
    if (layers > 0) {
        linker->indoor = nmo_alloc_zeroed_array(allocator, (size_t)layers, sizeof(*linker->indoor), 0);
    }
    if (linker->ctx == NULL || (layers > 0 && linker->indoor == NULL)) {
        nmo_free(allocator, linker->ctx);
        nmo_free(allocator, linker->indoor);
        nmo_free(allocator, linker);
        return NULL;
    }
    return linker;
}

void eng_gp_linker_clear_connected(gp_linker_t *linker)
{
    linker->connected.count = 0;
    for (int32_t i = 0; i < linker->layer_count; i++) {
        linker->indoor[i].count = 0;
    }
}

void eng_gp_linker_clear_dyn(gp_linker_t *linker, size_t contexts)
{
    for (size_t i = 0; i < contexts; ++i) {
        linker->ctx[i].dynamic_link = NULL;
    }
}

static void linker_free(gp_t *gp, gp_linker_t *linker)
{
    if (linker == NULL) {
        return;
    }
    nmo_array_dispose(&linker->connected);
    for (int32_t i = 0; i < linker->layer_count; i++) {
        nmo_free(gp->allocator, linker->indoor[i].data);
    }
    nmo_free(gp->allocator, linker->indoor);
    nmo_free(gp->allocator, linker->ctx);
    nmo_free(gp->allocator, linker);
}

bool eng_gp_indoor_push(gp_t *gp, nmo_array_t *link, gp_linker_t *neighbor, float cost, int32_t layer_cost,
                        int32_t max_layer_cost)
{
    indoor_edge_t *slot = NULL;
    if (!NMO_ARRAY_PUSH(link, gp->allocator, slot)) {
        return false;
    }
    *slot = (indoor_edge_t){neighbor, cost, layer_cost, max_layer_cost};
    return true;
}

sub_path_t *eng_gp_sub_path_new(nmo_allocator_t *storage, nmo_object_id_t grid, float cost)
{
    sub_path_t *sub = eng_storage_calloc(storage, 1, sizeof(*sub));
    if (sub != NULL) {
        sub->storage = storage;
        sub->grid = grid;
        sub->cost = cost;
    }
    return sub;
}

void eng_gp_sub_path_free(sub_path_t *sub)
{
    if (sub != NULL) {
        nmo_array_dispose(&sub->cases);
        eng_storage_free(sub->storage, sub);
    }
}

bool eng_gp_sub_push_back(sub_path_t *sub, int32_t value)
{
    int32_t *slot = NULL;
    if (!NMO_ARRAY_PUSH(&sub->cases, sub->storage, slot)) {
        return false;
    }
    *slot = value;
    return true;
}

bool eng_gp_sub_push_front(sub_path_t *sub, int32_t value)
{
    int32_t *slot = NULL;
    if (!NMO_ARRAY_PUSH(&sub->cases, sub->storage, slot)) {
        return false;
    }
    memmove(&NMO_ARRAY_DATA(int32_t, &sub->cases)[1], &NMO_ARRAY_DATA(int32_t, &sub->cases)[0], (sub->cases.count - 1u) * sizeof(int32_t));
    NMO_ARRAY_DATA(int32_t, &sub->cases)[0] = value;
    return true;
}

int32_t eng_gp_sub_case(const sub_path_t *sub, int32_t index)
{
    if (sub->inversed) {
        return NMO_ARRAY_DATA(int32_t, &sub->cases)[sub->cases.count - 1u - (size_t)index];
    }
    return NMO_ARRAY_DATA(int32_t, &sub->cases)[index];
}

void eng_gp_path_clear(gp_path_t *path)
{
    for (size_t i = 0; i < path->subs.count; i++) {
        eng_gp_sub_path_free(NMO_ARRAY_DATA(sub_path_t *, &path->subs)[i]);
    }
    path->subs.count = 0;
    path->inversed = false;
}

bool eng_gp_path_add_back(gp_path_t *path, sub_path_t *sub)
{
    sub_path_t **slot = NULL;
    if (!NMO_ARRAY_PUSH(&path->subs, path->storage, slot)) {
        return false;
    }
    path->cost += sub->cost + 1.0f;
    *slot = sub;
    return true;
}

bool eng_gp_path_add_front(gp_path_t *path, sub_path_t *sub)
{
    sub_path_t **slot = NULL;
    if (!NMO_ARRAY_PUSH(&path->subs, path->storage, slot)) {
        return false;
    }
    path->cost += sub->cost + 1.0f;
    memmove(&NMO_ARRAY_DATA(sub_path_t *, &path->subs)[1], &NMO_ARRAY_DATA(sub_path_t *, &path->subs)[0], (path->subs.count - 1u) * sizeof(sub_path_t *));
    NMO_ARRAY_DATA(sub_path_t *, &path->subs)[0] = sub;
    return true;
}

sub_path_t *eng_gp_path_sub(const gp_path_t *path, int32_t index)
{
    if (path->inversed) {
        return NMO_ARRAY_DATA(sub_path_t *, &path->subs)[path->subs.count - 1u - (size_t)index];
    }
    return NMO_ARRAY_DATA(sub_path_t *, &path->subs)[index];
}

/* Path::CopyAndErase: the sub-paths move over */
void eng_gp_path_copy_and_erase(gp_path_t *to, gp_path_t *from)
{
    /* Both callers hand the route to an empty path. Swap its reusable
     * buffer back to the producer so handing off cannot lose a sub-path on OOM. */
    nmo_array_t empty = to->subs;
    to->subs = from->subs;
    from->subs = empty;
    to->storage = from->storage;
    if (from->inversed) {
        for (size_t i = 0; i < to->subs.count / 2; i++) {
            size_t other = to->subs.count - 1u - i;
            sub_path_t *sub = NMO_ARRAY_DATA(sub_path_t *, &to->subs)[i];
            NMO_ARRAY_DATA(sub_path_t *, &to->subs)[i] = NMO_ARRAY_DATA(sub_path_t *, &to->subs)[other];
            NMO_ARRAY_DATA(sub_path_t *, &to->subs)[other] = sub;
        }
    }
    for (size_t i = 0; i < to->subs.count; i++)
        to->cost += NMO_ARRAY_DATA(sub_path_t *, &to->subs)[i]->cost + 1.0f;
    to->obstacle_layer = from->obstacle_layer;
    to->obstacle_threshold = from->obstacle_threshold;
    to->last_point = from->last_point;
    to->linker_obs = from->linker_obs;
}

void eng_gp_path_inverse(gp_path_t *path)
{
    path->inversed = !path->inversed;
    for (size_t i = 0; i < path->subs.count; i++) {
        NMO_ARRAY_DATA(sub_path_t *, &path->subs)[i]->inversed = !NMO_ARRAY_DATA(sub_path_t *, &path->subs)[i]->inversed;
    }
}

static float open_f(const open_list_t *list, const void *item)
{
    return list->linkers ? ((const gp_linker_t *)item)->ctx[list->context].f
                         : ((const gp_node_t *)item)->ctx[list->context].f;
}

/* OpenList::Push: kept from the highest F; ties go before the equal ones */
bool eng_gp_open_push(open_list_t *list, void *item)
{
    void **slot = NULL;
    if (list->items.count == 0) {
        if (!NMO_ARRAY_PUSH(&list->items, list->storage, slot)) {
            return false;
        }
        *slot = item;
        return true;
    }
    float f = open_f(list, item);
    if (open_f(list, NMO_ARRAY_DATA(void *, &list->items)[list->items.count - 1u]) > f) {
        if (!NMO_ARRAY_PUSH(&list->items, list->storage, slot)) {
            return false;
        }
        *slot = item;
        return true;
    }
    size_t at = 0;
    while (at < list->items.count && f < open_f(list, NMO_ARRAY_DATA(void *, &list->items)[at])) {
        ++at;
    }
    if (!NMO_ARRAY_PUSH(&list->items, list->storage, slot)) {
        return false;
    }
    memmove(&NMO_ARRAY_DATA(void *, &list->items)[at + 1u], &NMO_ARRAY_DATA(void *, &list->items)[at], (list->items.count - 1u - at) * sizeof(void *));
    NMO_ARRAY_DATA(void *, &list->items)[at] = item;
    return true;
}

/* OpenList::Update: the DLL's one pass that moves the first node out of order */
void eng_gp_open_update(open_list_t *list)
{
    float oldf = FLT_MAX, f;
    size_t it = 0, end = list->items.count;
    for (; it != end; ++it) {
        f = open_f(list, NMO_ARRAY_DATA(void *, &list->items)[it]);
        if (f > oldf) {
            break;
        }
        oldf = f;
    }
    for (; it != end; ++it) {
        f = open_f(list, NMO_ARRAY_DATA(void *, &list->items)[it]);
        if (oldf > f) {
            break;
        }
        void *swap = NMO_ARRAY_DATA(void *, &list->items)[it];
        NMO_ARRAY_DATA(void *, &list->items)[it] = NMO_ARRAY_DATA(void *, &list->items)[it - 1u];
        NMO_ARRAY_DATA(void *, &list->items)[it - 1u] = swap;
    }
}

void *eng_gp_open_pop(open_list_t *list)
{
    return NMO_ARRAY_DATA(void *, &list->items)[--list->items.count];
}

/* ============================================================================
 * The manager
 * ============================================================================ */

grid_info_t *eng_gp_info_of(gp_t *gp, nmo_object_id_t grid)
{
    for (size_t i = 0; i < gp->infos.count; i++) {
        if (NMO_ARRAY_DATA(grid_info_t, &gp->infos)[i].grid == grid) {
            return &NMO_ARRAY_DATA(grid_info_t, &gp->infos)[i];
        }
    }
    return NULL;
}

int32_t *eng_gp_index_of(id_index_t *items, size_t count, int32_t key)
{
    for (size_t i = 0; i < count; i++) {
        if (items[i].key == key) {
            return &items[i].value;
        }
    }
    return NULL;
}

void eng_gp_index_remove(id_index_t *items, size_t *count, int32_t key)
{
    for (size_t i = 0; i < *count; i++) {
        if (items[i].key == key) {
            memmove(&items[i], &items[i + 1u], (*count - i - 1u) * sizeof(*items));
            --*count;
            return;
        }
    }
}

int32_t eng_gp_queue_pop_front(int32_t *items, size_t *count)
{
    int32_t first = items[0];
    memmove(&items[0], &items[1], (*count - 1u) * sizeof(int32_t));
    --*count;
    return first;
}

static void problem_free(path_problem_t *problem)
{
    if (problem == NULL) {
        return;
    }
    for (size_t i = 0; i < problem->hyp_start.count; i++) {
        eng_gp_sub_path_free(NMO_ARRAY_DATA(sub_path_t *, &problem->hyp_start)[i]);
    }
    for (size_t i = 0; i < problem->hyp_end.count; i++) {
        eng_gp_sub_path_free(NMO_ARRAY_DATA(sub_path_t *, &problem->hyp_end)[i]);
    }
    nmo_array_dispose(&problem->hyp_start);
    nmo_array_dispose(&problem->hyp_end);
    nmo_array_dispose(&problem->open_linkers.items);
    nmo_array_dispose(&problem->open_grid.items);
    linker_free(problem->gp, problem->dyn_start);
    linker_free(problem->gp, problem->dyn_end);
    eng_gp_sub_path_free(problem->sub_start);
    eng_gp_sub_path_free(problem->sub_end);
    eng_gp_sub_path_free(problem->hyp_start_to_end);
    eng_gp_path_clear(&problem->path);
    nmo_array_dispose(&problem->path.subs);
    nmo_free(problem->gp->allocator, problem);
}

static void follow_free(follow_problem_t *follow)
{
    if (follow != NULL) {
        eng_gp_path_clear(&follow->path);
        nmo_array_dispose(&follow->path.subs);
        eng_storage_free(follow->path.storage, follow);
    }
}

void eng_gp_path_free(gp_path_t *path)
{
    if (path != NULL) {
        eng_gp_path_clear(path);
        nmo_array_dispose(&path->subs);
        eng_storage_free(path->storage, path);
    }
}

/* GridPathManager::Reset */
static void gp_reset(gp_t *gp)
{
    for (size_t i = 0; i < gp->linkers.count; i++) {
        linker_free(gp, NMO_ARRAY_DATA(gp_linker_t *, &gp->linkers)[i]);
    }
    gp->linkers.count = 0;
    eng_storage_free(gp->storage, gp->layer_index);
    gp->layer_index = NULL;
    gp->layer_index_count = 0;
    for (size_t i = 0; i < gp->problems.count; i++) {
        problem_free(NMO_ARRAY_DATA(path_problem_t *, &gp->problems)[i]);
    }
    for (int32_t i = 0; i < gp->node_count; i++) {
        nmo_free(gp->allocator, gp->nodes[i].ctx);
        nmo_free(gp->allocator, gp->nodes[i].linker_obs);
    }
    eng_storage_free(gp->storage, gp->nodes);
    gp->nodes = NULL;
    gp->node_count = 0;
    for (size_t i = 0; i < gp->infos.count; i++) {
        nmo_array_dispose(&NMO_ARRAY_DATA(grid_info_t, &gp->infos)[i].linkers);
    }
    gp->infos.count = 0;
    gp->free_paths.count = 0;
    for (size_t i = 0; i < gp->paths.count; i++) {
        eng_gp_path_free(NMO_ARRAY_DATA(path_entry_t, &gp->paths)[i].path);
    }
    gp->paths.count = 0;
    for (size_t i = 0; i < gp->follows.count; i++) {
        follow_free(NMO_ARRAY_DATA(follow_problem_t *, &gp->follows)[i]);
    }
    gp->problems.count = 0;
    gp->follows.count = 0;
    gp->target_contexts.count = 0;
    gp->follow_contexts.count = 0;
    gp->free_follows.count = 0;
    gp->num_follow = 0;
    gp->max_follow = 0;
    gp->graph_done = false;
}

static void gp_free(gp_t *gp)
{
    gp_reset(gp);
    nmo_array_dispose(&gp->target_contexts);
    nmo_array_dispose(&gp->problems);
    nmo_array_dispose(&gp->free_paths);
    nmo_array_dispose(&gp->paths);
    nmo_array_dispose(&gp->follow_contexts);
    nmo_array_dispose(&gp->follows);
    nmo_array_dispose(&gp->free_follows);
    nmo_array_dispose(&gp->linkers);
    nmo_array_dispose(&gp->infos);
}

/* GridPathManager::ResetArrayContextInfo */
void eng_gp_reset_grid_contexts(gp_t *gp, int32_t context, int32_t count)
{
    for (int32_t i = 0; i < count && i < gp->node_count; i++) {
        grid_ctx_t *ctx = &gp->nodes[i].ctx[context];
        ctx->cost = 0.0f;
        ctx->layer_cost = 0.0f;
        ctx->closed = false;
        ctx->in_open = false;
        ctx->parent = NULL;
    }
}

void eng_gp_reset_linker_contexts(gp_t *gp, int32_t context)
{
    for (size_t i = 0; i < gp->linkers.count; i++) {
        linker_ctx_t *ctx = &NMO_ARRAY_DATA(gp_linker_t *, &gp->linkers)[i]->ctx[context];
        ctx->cost = 0.0f;
        ctx->layer_cost = 0.0f;
        ctx->closed = false;
        ctx->in_open = false;
        ctx->parent = NULL;
    }
}

/* FillSuccessor (grid): the 8 squares round, those under 255 on the layer */
static void fill_successor_grid(gp_t *gp, nmo_engine_t *engine, nmo_object_id_t grid, int32_t index, int32_t layer)
{
    int32_t count = 0, succ = 0;
    int32_t w = grid_width(engine, grid), l = grid_length(engine, grid);
    int32_t case_y = index / w, case_x = index - case_y * w;
    eng_grid_t *g = eng_grid(engine, grid);
    eng_layer_t *lay = g != NULL ? eng_grid_layer(engine, g, layer) : NULL;
    for (int32_t i = case_x - 1; i <= case_x + 1; ++i) {
        for (int32_t j = case_y - 1; j <= case_y + 1; ++j) {
            if (i >= 0 && i < w && j >= 0 && j < l && (case_x != i || case_y != j)) {
                int32_t value = lay != NULL ? eng_layer_value(g, lay, i, j) : 0;
                if (value < 255) {
                    gp->successor_id[succ] = j * w + i;
                    gp->successor_cost[succ] = (count == 0 || count == 2 || count == 6 || count == 8)
                                                   ? DISTANCE_DIAGONAL
                                                   : DISTANCE_JUXTAPOSE;
                    gp->successor_layer_cost[succ++] = value;
                }
            }
            ++count;
        }
    }
    gp->successor_id[succ] = -1;
}

/* CasesDistance: the A* cost between two squares of a grid, and the highest layer value on the way */
static grid_ctx_t *cases_distance(gp_t *gp, nmo_engine_t *engine, nmo_object_id_t grid, int32_t layer, int32_t sx,
                                  int32_t sy, int32_t ex, int32_t ey, int32_t *max_layer_value, bool *out_oom)
{
    *out_oom = false;
    open_list_t list = {.storage = engine->host_allocator}; /* discarded before returning */
    int32_t w = grid_width(engine, grid);
    int32_t goal = ey * w + ex;
    int32_t index = sy * w + sx;
    gp->nodes[index].ctx[0].cost = 0.0f;
    gp->nodes[index].ctx[0].f = sqrtf((float)((sx - ex) * (sx - ex) + (sy - ey) * (sy - ey)));
    if (!eng_gp_open_push(&list, &gp->nodes[index])) {
        nmo_array_dispose(&list.items);
        *out_oom = true;
        return NULL;
    }
    while (list.items.count > 0) {
        gp_node_t *node = (gp_node_t *)eng_gp_open_pop(&list);
        node->ctx[0].in_open = false;
        if (node->case_index == goal) {
            *max_layer_value = 0;
            for (gp_node_t *n = node; n != NULL; n = n->ctx[0].parent) {
                if (*max_layer_value < n->layer_value) {
                    *max_layer_value = n->layer_value;
                }
            }
            nmo_array_dispose(&list.items);
            return &node->ctx[0];
        }
        fill_successor_grid(gp, engine, grid, node->case_index, layer);
        for (int32_t s = 0; gp->successor_id[s] != -1; s++) {
            gp_node_t *succ = &gp->nodes[gp->successor_id[s]];
            grid_ctx_t *cs = &succ->ctx[0];
            float cost = node->ctx[0].cost + gp->successor_cost[s];
            if ((cs->in_open || cs->closed) && cs->cost <= cost) {
                continue;
            }
            cs->cost = cost;
            div_t dt = div(succ->case_index, w);
            int32_t succ_y = dt.quot, succ_x = dt.rem;
            cs->f = cost + sqrtf((float)((succ_x - ex) * (succ_x - ex) + (succ_y - ey) * (succ_y - ey)));
            cs->parent = node;
            succ->layer_value = gp->successor_layer_cost[s];
            cs->closed = false;
            if (!cs->in_open) {
                if (!eng_gp_open_push(&list, succ)) {
                    nmo_array_dispose(&list.items);
                    *out_oom = true;
                    return NULL;
                }
                cs->in_open = true;
            } else {
                eng_gp_open_update(&list);
            }
        }
        node->ctx[0].closed = true;
    }
    nmo_array_dispose(&list.items);
    return NULL;
}

/* GridContainOneLayer */
static bool grid_has_one_layer(nmo_engine_t *engine, nmo_object_id_t grid, const int32_t *layers, int32_t count)
{
    for (int32_t i = 0; i < count; i++) {
        if (grid_layer(engine, grid, layers[i]) != NULL) {
            return true;
        }
    }
    return false;
}

static void set_layer_index(gp_t *gp, int32_t layer, int32_t index)
{
    if (layer >= 0 && layer < gp->layer_index_count) {
        gp->layer_index[layer] = index;
    }
}

int32_t eng_gp_layer_index_of(const gp_t *gp, int32_t layer)
{
    return layer >= 0 && layer < gp->layer_index_count ? gp->layer_index[layer] : 0;
}

/* ConstructListNodeLinker */
static bool construct_linkers(gp_t *gp, nmo_engine_t *engine, const int32_t *layers, int32_t layer_count)
{
    int32_t num_grid = 0;
    size_t total = eng_grid_count(engine);
    bool any = false;
    for (size_t i = 0; i < total; i++) {
        eng_grid_t *grid = eng_grid_at(engine, i);
        if (grid == NULL || !eng_in_scene(engine, grid->id)) {
            continue;
        }
        any = true;
        if (!grid_has_one_layer(engine, grid->id, layers, layer_count)) {
            continue;
        }
        grid_info_t *info = NULL;
        if (!NMO_ARRAY_PUSH(&gp->infos, gp->storage, info)) {
            return false;
        }
        info->grid = grid->id;
        info->num = num_grid++;
        int32_t w = grid->width, l = grid->length;
        if (w * l > gp->max_case) {
            gp->max_case = w * l;
        }
        int32_t type_count = eng_grid_type_count(engine);
        for (int32_t j = 0; j < type_count; ++j) {
            if (!nmo_guid_equals(eng_grid_type_param(engine, j), CKPGUID_LINKERGRAPH_ENUM)) {
                continue;
            }
            grid = eng_grid_at(engine, i);
            eng_layer_t *layer = eng_grid_layer(engine, grid, j);
            if (layer == NULL) {
                continue;
            }
            const char *layer_name = nmo_engine_object_name(engine, layer->id);
            for (int32_t x = 0; x < w; ++x) {
                for (int32_t y = 0; y < l; ++y) {
                    int32_t value = eng_layer_value(grid, layer, x, y);
                    if (value == 0) {
                        continue;
                    }
                    gp_linker_t *linker = linker_new(gp->allocator, 1u, layer_count);
                    gp_linker_t **slot = NULL;
                    if (linker == NULL) {
                        return false;
                    }
                    linker->attribute = attribute_type_named(engine, layer_name);
                    linker->grid = grid->id;
                    linker->type = value == 1 ? TC_TELE1 : value == 2 ? TC_TELE2 : value == 3 ? TC_TELE3 : TC_DOOR;
                    linker->linker_id = j;
                    linker->x = x;
                    linker->y = y;
                    if (value == 4) {
                        linker->pos = grid_position(engine, grid->id, x, y);
                        linker->has_pos = true;
                    }
                    if (!NMO_ARRAY_PUSH(&gp->linkers, gp->storage, slot)) {
                        linker_free(gp, linker);
                        return false;
                    }
                    *slot = linker;
                    if (!NMO_ARRAY_PUSH(&info->linkers, gp->storage, slot)) {
                        return false;
                    }
                    *slot = linker;
                }
            }
        }
    }
    if (!any) {
        return false;
    }
    int32_t max_layer = 0;
    for (int32_t i = 0; i < layer_count; i++) {
        if (max_layer < layers[i]) {
            max_layer = layers[i];
        }
    }
    gp->layer_index_count = max_layer + 1;
    gp->layer_index = eng_storage_calloc(gp->storage, (size_t)gp->layer_index_count, sizeof(int32_t));
    gp->nodes = gp->max_case > 0 ? eng_storage_calloc(gp->storage, (size_t)gp->max_case, sizeof(*gp->nodes)) : NULL;
    if (gp->layer_index == NULL || (gp->max_case > 0 && gp->nodes == NULL)) {
        return false;
    }
    gp->node_count = gp->max_case;
    for (int32_t i = 0; i < gp->max_case; ++i) {
        if (!node_set(gp->allocator, &gp->nodes[i], i, num_grid)) return false;
    }
    for (size_t g = 0; g < gp->infos.count; g++) {
        grid_info_t *info = &NMO_ARRAY_DATA(grid_info_t, &gp->infos)[g];
        for (size_t k = 0; k < info->linkers.count; k++) {
            gp_linker_t *node = NMO_ARRAY_DATA(gp_linker_t *, &info->linkers)[k];
            int32_t index = node->y * grid_width(engine, node->grid) + node->x;
            if (index >= 0 && index < gp->node_count) {
                gp->nodes[index].linker_obs[info->num] = node;
            }
        }
    }
    for (size_t a = 0; a < gp->linkers.count; a++) {
        gp_linker_t *linker1 = NMO_ARRAY_DATA(gp_linker_t *, &gp->linkers)[a];
        for (size_t b = 0; b < gp->linkers.count; b++) {
            gp_linker_t *linker2 = NMO_ARRAY_DATA(gp_linker_t *, &gp->linkers)[b];
            if (linker1 == linker2 || linker1->linker_id != linker2->linker_id) {
                continue;
            }
            if ((linker1->type == TC_DOOR && linker2->type == TC_DOOR) ||
                ((linker1->type == TC_TELE1 || linker1->type == TC_TELE3) &&
                 (linker2->type == TC_TELE2 || linker2->type == TC_TELE3))) {
                gp_linker_t **slot = NULL;
                if (!NMO_ARRAY_PUSH(&linker1->connected, gp->storage, slot)) {
                    return false;
                }
                *slot = linker2;
            }
        }
        int32_t num_layer = 0;
        for (int32_t li = 0; li < layer_count; li++) {
            for (size_t b = a; b < gp->linkers.count; b++) {
                gp_linker_t *linker2 = NMO_ARRAY_DATA(gp_linker_t *, &gp->linkers)[b];
                if (linker1->linker_id == linker2->linker_id || linker1->grid != linker2->grid) {
                    continue;
                }
                int32_t w = grid_width(engine, linker1->grid);
                eng_gp_reset_grid_contexts(gp, 0, w * grid_length(engine, linker1->grid));
                int32_t max_layer_value = 0;
                bool oom = false;
                grid_ctx_t *ctx = cases_distance(gp, engine, linker1->grid, layers[li], linker1->x, linker1->y,
                                                 linker2->x, linker2->y, &max_layer_value, &oom);
                if (oom) {
                    return false;
                }
                if (ctx != NULL &&
                    (!eng_gp_indoor_push(gp, &linker1->indoor[num_layer], linker2, ctx->cost, (int32_t)ctx->layer_cost,
                                  max_layer_value) ||
                     !eng_gp_indoor_push(gp, &linker2->indoor[num_layer], linker1, ctx->cost, (int32_t)ctx->layer_cost,
                                  max_layer_value))) {
                    return false;
                }
            }
            set_layer_index(gp, layers[li], num_layer);
            ++num_layer;
        }
    }
    if (gp->linkers.count == 0) {
        int32_t num_layer = 0;
        for (int32_t li = 0; li < layer_count; li++) {
            set_layer_index(gp, layers[li], num_layer++);
        }
    }
    return true;
}

static path_problem_t *problem_new(gp_t *gp, int32_t context)
{
    path_problem_t *problem = nmo_alloc_zeroed_array(gp->allocator, 1, sizeof(*problem), 0);
    if (problem == NULL) {
        return NULL;
    }
    problem->gp = gp;
    problem->path.storage = gp->storage;
    problem->open_grid.storage = gp->storage;
    problem->open_linkers.storage = gp->storage;
    problem->state = NMO_ENGINE_GRID_PATH_SEARCHING;
    problem->obstacle_layer = -1;
    problem->hyp_start_to_end_cost = FLT_MAX;
    problem->open_linkers.context = context;
    problem->open_linkers.linkers = true;
    problem->open_grid.context = context;
    problem->dyn_start = linker_new(gp->allocator, (size_t)context + 1u, gp->num_layer);
    problem->dyn_end = linker_new(gp->allocator, (size_t)context + 1u, gp->num_layer);
    if (problem->dyn_start == NULL || problem->dyn_end == NULL) {
        problem_free(problem);
        return NULL;
    }
    return problem;
}

/* Only the prefix of problems.count contexts is live. Private buffers may
 * grow before registration commits. A retry copies just that live prefix. */
static void *grow_contexts(nmo_allocator_t *allocator, void *data, size_t old, size_t item_size)
{
    if (old >= SIZE_MAX / item_size) return NULL;
    void *grown = nmo_realloc_copy(allocator, data, old * item_size, (old + 1u) * item_size, 0);
    if (grown != NULL) memset((char *)grown + old * item_size, 0, item_size);
    return grown;
}

static bool grow_linker_contexts(gp_t *gp, gp_linker_t *linker)
{
    linker_ctx_t *ctx = grow_contexts(gp->allocator, linker->ctx, gp->problems.count, sizeof(*ctx));
    if (ctx == NULL) return false;
    linker->ctx = ctx;
    return true;
}

static bool add_path_context(gp_t *gp)
{
    size_t old = gp->problems.count;
    if (old >= INT32_MAX) return false;
    size_t needed = old + 1u;
    /* One mapping and one free-queue slot per problem make registration
     * and subsequent release allocation-free once the context is ready. */
    if (!NMO_ARRAY_RESERVE(path_problem_t *, &gp->problems, needed, gp->allocator) ||
        !NMO_ARRAY_RESERVE(id_index_t, &gp->target_contexts, needed, gp->allocator) ||
        !NMO_ARRAY_RESERVE(int32_t, &gp->free_paths, needed, gp->allocator)) {
        return false;
    }
    for (size_t i = 0; i < old; ++i) {
        path_problem_t *p = NMO_ARRAY_DATA(path_problem_t *, &gp->problems)[i];
        if (!grow_linker_contexts(gp, p->dyn_start) || !grow_linker_contexts(gp, p->dyn_end)) return false;
    }
    /* Graph construction already allocated context zero for its distance search. */
    if (old != 0) {
        for (size_t i = 0; i < gp->linkers.count; ++i) {
            if (!grow_linker_contexts(gp, NMO_ARRAY_DATA(gp_linker_t *, &gp->linkers)[i])) return false;
        }
        for (int32_t i = 0; i < gp->node_count; ++i) {
            gp_node_t *node = &gp->nodes[i];
            grid_ctx_t *ctx = grow_contexts(gp->allocator, node->ctx, old, sizeof(*ctx));
            if (ctx == NULL) return false;
            node->ctx = ctx;
        }
    }
    path_problem_t *problem = problem_new(gp, (int32_t)old);
    if (problem == NULL) return false;
    problem->function = eng_gp_st_finish;
    NMO_ARRAY_DATA(path_problem_t *, &gp->problems)[gp->problems.count++] = problem;
    return true;
}

/* ConstructGraph: the layers to search on, or (NULL) every type but the linker ones */
static bool construct_graph(gp_t *gp, nmo_engine_t *engine, const int32_t *layers, int32_t layer_count)
{
    int32_t *all = NULL;
    gp_reset(gp);
    if (layers == NULL) {
        int32_t type_count = eng_grid_type_count(engine);
        all = nmo_alloc_zeroed_array(engine->host_allocator, (size_t)(type_count > 0 ? type_count : 1),
                                     sizeof(int32_t), 0);
        if (all == NULL) {
            return false;
        }
        layer_count = 0;
        for (int32_t j = 0; j < type_count; ++j) {
            if (!nmo_guid_equals(eng_grid_type_param(engine, j), CKPGUID_LINKERGRAPH_ENUM)) {
                all[layer_count++] = j;
            }
        }
        layers = all;
    }
    bool ok = construct_linkers(gp, engine, layers, layer_count);
    if (ok) {
        gp->num_layer = layer_count;
        ok = add_path_context(gp);
    }
    if (ok) {
        NMO_ARRAY_DATA(int32_t, &gp->free_paths)[gp->free_paths.count++] = 0;
        gp->graph_done = true;
    } else {
        gp_reset(gp);
    }
    nmo_free(engine->host_allocator, all);
    return ok;
}

static path_problem_t *problem_of(gp_t *gp, nmo_object_id_t target)
{
    int32_t *context = eng_gp_index_of(gp->target_contexts.data, gp->target_contexts.count, (int32_t)target);
    return context != NULL ? NMO_ARRAY_DATA(path_problem_t *, &gp->problems)[*context] : NULL;
}

/* GetTargetStatus: 0 none, 1 searching, 2 found, 3 not found */
static nmo_engine_grid_path_status_t target_status(gp_t *gp, nmo_object_id_t target)
{
    path_problem_t *problem = problem_of(gp, target);
    return problem != NULL ? problem->state : NMO_ENGINE_GRID_PATH_NONE;
}

/* RegisterPathProblem, with PathProblem::Set */
static bool register_problem(gp_t *gp, nmo_engine_t *engine, nmo_object_id_t target, const nmo_engine_grid_path_request_t *s)
{
    if (!gp->graph_done && !construct_graph(gp, engine, NULL, 0)) {
        return false;
    }
    int32_t context;
    if (gp->free_paths.count > 0) {
        context = eng_gp_queue_pop_front(gp->free_paths.data, &gp->free_paths.count);
    } else {
        context = (int32_t)gp->problems.count;
        if (!add_path_context(gp)) {
            return false;
        }
    }
    path_problem_t *p = NMO_ARRAY_DATA(path_problem_t *, &gp->problems)[context];
    p->target = target;
    int32_t target_entity = entity_of(engine, target);
    p->target_pos = s->start;
    if (target_entity >= 0) {
        eng_entity_transform(engine, target_entity, &p->target_pos, &s->start, -1);
    }
    int32_t goal_entity = s->goal_reference != 0 ? entity_of(engine, s->goal_reference) : -1;
    p->goal_pos = s->goal;
    if (goal_entity >= 0) {
        eng_entity_transform(engine, goal_entity, &p->goal_pos, &s->goal, -1);
    }
    p->obstacle_layer = s->obstacle_layer;
    p->obstacle_threshold = s->obstacle_threshold > 255 ? 255 : s->obstacle_threshold < 0 ? 0 : s->obstacle_threshold;
    p->slowing_factor = fabsf(s->slowing_factor);
    p->slowing_div_threshold = p->slowing_factor / (float)(p->obstacle_threshold + 1);
    p->linker = s->use_linkers;
    p->linker_obs = s->avoid_linker_obstacles;
    p->heuristic_coef = s->heuristic_weight < 0.0f ? 0.0f : s->heuristic_weight;
    p->heuristic = s->heuristic;
    p->diagonal = s->diagonal;
    p->optimize = s->optimize;
    p->function = eng_gp_st_get_start_end;
    NMO_ARRAY_DATA(id_index_t, &gp->target_contexts)[gp->target_contexts.count++] = (id_index_t){(int32_t)target, context};
    return true;
}

/* PathProblem::Reset */
static void problem_reset(path_problem_t *p)
{
    p->state = NMO_ENGINE_GRID_PATH_SEARCHING;
    p->grid_start = 0;
    p->grid_end = 0;
    p->open_grid.items.count = 0;
    p->open_linkers.items.count = 0;
    p->start_part = false;
    eng_gp_linker_clear_connected(p->dyn_start);
    eng_gp_linker_clear_dyn(p->dyn_start, p->gp->problems.count);
    eng_gp_linker_clear_connected(p->dyn_end);
    eng_gp_linker_clear_dyn(p->dyn_end, p->gp->problems.count);
    for (size_t i = 0; i < p->path.subs.count; i++) {
        eng_gp_sub_path_free(NMO_ARRAY_DATA(sub_path_t *, &p->path.subs)[i]);
    }
    p->path.subs.count = 0;
    p->path.cost = 0.0f;
    for (size_t i = 0; i < p->hyp_start.count; i++) {
        eng_gp_sub_path_free(NMO_ARRAY_DATA(sub_path_t *, &p->hyp_start)[i]);
    }
    p->hyp_start.count = 0;
    for (size_t i = 0; i < p->hyp_end.count; i++) {
        eng_gp_sub_path_free(NMO_ARRAY_DATA(sub_path_t *, &p->hyp_end)[i]);
    }
    p->hyp_end.count = 0;
    eng_gp_sub_path_free(p->sub_start);
    p->sub_start = NULL;
    eng_gp_sub_path_free(p->sub_end);
    p->sub_end = NULL;
    eng_gp_sub_path_free(p->hyp_start_to_end);
    p->hyp_start_to_end = NULL;
    p->hyp_start_to_end_cost = FLT_MAX;
}

/* UnregisterPathProblem: the found path kept for a follower under its path ID when asked */
bool eng_gp_unregister_problem(gp_t *gp, nmo_object_id_t target, bool give_to_follower)
{
    int32_t *found = eng_gp_index_of(gp->target_contexts.data, gp->target_contexts.count, (int32_t)target);
    if (found == NULL) {
        return false;
    }
    int32_t context = *found;
    path_problem_t *p = NMO_ARRAY_DATA(path_problem_t *, &gp->problems)[context];
    if (give_to_follower) {
        /* Reserve both destinations before transferring ownership of any sub-path. */
        if (gp->follow_path_id == INT32_MAX) return false;
        gp_path_t *path = eng_storage_calloc(gp->storage, 1, sizeof(*path));
        if (!path) return false;
        path_entry_t *entry = NULL;
        if (!NMO_ARRAY_PUSH(&gp->paths, gp->storage, entry)) {
            eng_storage_free(gp->storage, path);
            return false;
        }
        entry->id = gp->follow_path_id++;
        entry->path = path;
        eng_gp_path_copy_and_erase(path, &p->path);
        path->obstacle_layer = p->obstacle_layer;
        path->obstacle_threshold = p->obstacle_threshold;
        for (size_t i = 0; i < path->subs.count; ++i) {
            NMO_ARRAY_DATA(sub_path_t *, &path->subs)[i]->path_fid = entry->id;
        }
    }
    eng_gp_index_remove(gp->target_contexts.data, &gp->target_contexts.count, (int32_t)target);
    problem_reset(p);
    for (size_t i = 0; i < gp->linkers.count; i++) {
        NMO_ARRAY_DATA(gp_linker_t *, &gp->linkers)[i]->ctx[context].dynamic_link = NULL;
    }
    NMO_ARRAY_DATA(int32_t, &gp->free_paths)[gp->free_paths.count++] = context;
    return true;
}


/* ============================================================================
 * Manager lifecycle and operations
 * ============================================================================ */

static void gp_pre_process(nmo_engine_t *engine, void *state)
{
    gp_t *gp = (gp_t *)state;
    gp->engine = engine;
    if (!gp->graph_done) {
        return;
    }
    eng_gp_forget_destroyed(gp, engine);
    eng_gp_manage_path_finding(gp);
    eng_gp_manage_path_follow(gp, engine);
}

/* GridManager::OnCKReset: a new path manager */
static void gp_on_reset(nmo_engine_t *engine, void *state)
{
    (void)engine;
    gp_t *gp = (gp_t *)state;
    gp_free(gp);
    memset(gp, 0, sizeof(*gp));
}

static void gp_destroy(nmo_engine_t *engine, void *state)
{
    (void)engine;
    gp_free((gp_t *)state);
}

static const eng_manager_desc_t grid_path_manager = {
    .name = "Grid Path Manager",
    .guid = NMO_GUID_INIT(0x7f004791, 0),
    .state_size = sizeof(gp_t),
    .slot = ENG_MANAGER_SLOT_GRID_PATH,
    .destroy = gp_destroy,
    .pre_process = gp_pre_process,
    .reset = gp_on_reset,
};

static gp_t *gp_of(nmo_engine_t *engine)
{
    gp_t *gp = (gp_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_GRID_PATH);
    if (gp != NULL) {
        gp->allocator = engine->world_allocator;
        gp->storage = engine->world_allocator;
        gp->engine = engine;
    }
    return gp;
}

nmo_status_t nmo_engine_grid_path_register(nmo_engine_t *engine)
{
    return engine != NULL ? eng_add_manager(engine, &grid_path_manager, NULL) : NMO_ERR_INVALID_ARGUMENT;
}

bool nmo_engine_grid_path_available(nmo_engine_t *engine)
{
    return gp_of(engine) != NULL;
}

bool nmo_engine_grid_path_build(nmo_engine_t *engine, const int32_t *layers, int32_t count)
{
    gp_t *gp = gp_of(engine);
    return gp != NULL && count >= 0 && (count == 0 || layers != NULL) &&
           construct_graph(gp, engine, layers, count);
}

bool nmo_engine_grid_path_start(nmo_engine_t *engine, nmo_object_id_t target,
                                const nmo_engine_grid_path_request_t *request)
{
    gp_t *gp = gp_of(engine);
    return gp != NULL && target != 0 && request != NULL && request->obstacle_layer != 0 &&
           target_status(gp, target) == NMO_ENGINE_GRID_PATH_NONE &&
           register_problem(gp, engine, target, request);
}

nmo_engine_grid_path_status_t nmo_engine_grid_path_status(nmo_engine_t *engine, nmo_object_id_t target)
{
    gp_t *gp = gp_of(engine);
    return gp != NULL ? target_status(gp, target) : NMO_ENGINE_GRID_PATH_NONE;
}

void nmo_engine_grid_path_cancel(nmo_engine_t *engine, nmo_object_id_t target)
{
    gp_t *gp = gp_of(engine);
    if (gp != NULL) {
        eng_gp_unregister_problem(gp, target, false);
    }
}

bool nmo_engine_grid_path_take(nmo_engine_t *engine, nmo_object_id_t target, nmo_engine_grid_path_form_t form,
                               uint32_t *value, float *cost)
{
    gp_t *gp = gp_of(engine);
    path_problem_t *problem = gp != NULL ? problem_of(gp, target) : NULL;
    if (problem == NULL || problem->state != NMO_ENGINE_GRID_PATH_FOUND || value == NULL || cost == NULL) {
        return false;
    }
    float length = problem->path.cost - 1.0f;
    uint32_t result;
    if (form == NMO_ENGINE_GRID_PATH_FOLLOW_ID) {
        result = (uint32_t)gp->follow_path_id;
    } else if (form == NMO_ENGINE_GRID_PATH_ARRAY || form == NMO_ENGINE_GRID_PATH_CURVE) {
        result = *value;
        if (!eng_gp_export_path(engine, &problem->path, form, &result)) return false;
    } else {
        return false;
    }
    if (!eng_gp_unregister_problem(gp, target, form == NMO_ENGINE_GRID_PATH_FOLLOW_ID)) return false;
    *value = result;
    *cost = length;
    return true;
}

bool nmo_engine_grid_path_publish(nmo_engine_block_t *block, nmo_object_id_t target,
                                  nmo_engine_grid_path_form_t form)
{
    if (!block) return false;
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[block->node];
    eng_param_t *path_out = eng_node_param(engine, node->first_pout, node->pout_count, 0);
    eng_param_t *cost_out = eng_node_param(engine, node->first_pout, node->pout_count, 1);
    uint32_t path = 0;
    float cost = -1.0f;
    bool reuse = form == NMO_ENGINE_GRID_PATH_ARRAY || form == NMO_ENGINE_GRID_PATH_CURVE;
    /* Take transfers the route to the follower table or replaces an existing
     * object. After that point neither output may require another allocation. */
    eng_fixed_writes_t batch = {.pending_values = true};
    bool ok = eng_prepare_fixed_write(engine, &batch, path_out, &path, sizeof(path)) &&
              eng_prepare_fixed_write(engine, &batch, cost_out, &cost, sizeof(cost)) &&
              (!reuse || nmo_engine_block_get_output_value(block, 0, &path, sizeof(path)) == NMO_OK) &&
              nmo_engine_grid_path_take(engine, target, form, &path, &cost);
    eng_finish_fixed_writes(engine, &batch, ok);
    return ok;
}

bool nmo_engine_grid_follow_start(nmo_engine_block_t *block, nmo_object_id_t target, int32_t path_id,
                                  const nmo_engine_grid_follow_settings_t *settings,
                                  nmo_engine_grid_follow_event_fn on_event)
{
    if (block == NULL) {
        return false;
    }
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    gp_t *gp = gp_of(engine);
    return gp != NULL && target != 0 && path_id >= 0 && settings != NULL && on_event != NULL &&
           eng_gp_register_follow(gp, engine, block->node, target, path_id, settings, on_event,
                           attribute_type_named(engine, "Path Finding Obstacle"));
}

bool nmo_engine_grid_follow_set_paused(nmo_engine_t *engine, int32_t path_id, bool paused)
{
    gp_t *gp = gp_of(engine);
    follow_problem_t *follow = gp != NULL ? eng_gp_follow_of(gp, path_id) : NULL;
    if (follow == NULL || (!paused && follow->state != FS_OFF)) {
        return false;
    }
    follow->state = paused ? FS_OFF : FS_ON;
    return true;
}

void nmo_engine_grid_follow_cancel(nmo_engine_t *engine, int32_t path_id)
{
    gp_t *gp = gp_of(engine);
    if (gp != NULL) {
        eng_gp_unregister_follow(gp, engine, path_id);
    }
}

nmo_engine_grid_follow_status_t nmo_engine_grid_follow_status(nmo_engine_t *engine, int32_t path_id)
{
    gp_t *gp = gp_of(engine);
    const follow_problem_t *follow = gp != NULL ? eng_gp_follow_of(gp, path_id) : NULL;
    if (follow != NULL && follow->state == FS_FINISH) {
        return NMO_ENGINE_GRID_FOLLOW_FINISHED;
    }
    if (follow != NULL && follow->state == FS_TIMEOUT) {
        return NMO_ENGINE_GRID_FOLLOW_TIMED_OUT;
    }
    return NMO_ENGINE_GRID_FOLLOW_WAITING;
}

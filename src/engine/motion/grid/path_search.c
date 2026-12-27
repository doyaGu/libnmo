/** @file path_search.c Grid/linker A* search states and path recovery. */

#include "path_internal.h"

/* ============================================================================
 * The search states
 * ============================================================================ */

static bool case_is_linker_at(gp_t *gp, path_problem_t *p, int32_t num_grid, int32_t index)
{
    if (index < 0 || index >= gp->node_count || num_grid < 0) {
        return false;
    }
    gp_linker_t *linker = gp->nodes[index].linker_obs[num_grid];
    if (linker == NULL) {
        return false;
    }
    if (linker->type == TC_DOOR) {
        return false;
    }
    if (has_attribute(gp->engine, p->target, linker->attribute)) {
        return index != p->end_index;
    }
    return true;
}

/* CaseIsLinker (of a grid) */
static bool case_is_linker(gp_t *gp, path_problem_t *p, nmo_object_id_t grid, int32_t index)
{
    grid_info_t *info = eng_gp_info_of(gp, grid);
    return info != NULL && case_is_linker_at(gp, p, info->num, index);
}

/* PathProblem::InitBeforeCase2Case */
static void init_before_case2case(gp_t *gp, path_problem_t *p, nmo_object_id_t grid)
{
    nmo_engine_t *engine = gp->engine;
    p->open_grid.items.count = 0;
    p->grid_search = grid;
    grid_info_t *info = eng_gp_info_of(gp, grid);
    p->num_grid = info != NULL ? info->num : 0;
    p->grid_w = grid_width(engine, grid);
    p->grid_l = grid_length(engine, grid);
    eng_layer_t *layer = grid_layer(engine, grid, p->obstacle_layer);
    p->square = layer != NULL ? layer->squares : NULL;
    p->square_count = layer != NULL ? layer->count : 0;
    int32_t w = p->grid_w;
    if (p->diagonal) {
        const int32_t index[12] = {w - 1, w, w + 1, 1, -w + 1, -w, -w - 1, -1, w - 1, w, w + 1, 1};
        memcpy(p->successor_index, index, sizeof(index));
    } else {
        const int32_t index[6] = {w, 1, -w, -1, w, 1};
        memcpy(p->successor_index, index, sizeof(index));
    }
}

static int32_t square_at(const path_problem_t *p, int32_t index)
{
    return index >= 0 && index < p->square_count ? p->square[index] : 0;
}

/* FillSuccessor (problem): the squares one may step to that are no wall (or linker) */
static void fill_successor(gp_t *gp, path_problem_t *p, int32_t index)
{
    int32_t w = p->grid_w, l = p->grid_l;
    div_t dt = div(index, w);
    int32_t case_y = dt.quot, case_x = dt.rem;
    int32_t start, end, succ = 0;
    const float *costs;
    if (p->diagonal) {
        costs = eng_gp_successor_index_cost;
        if (case_y == 0) {
            start = case_x == 0 ? 1 : 7;
            end = case_x == 0 ? 3 : case_x == w - 1 ? 9 : 11;
        } else if (case_y == l - 1) {
            start = case_x == 0 ? 3 : case_x == w - 1 ? 5 : 3;
            end = case_x == 0 ? 5 : 7;
        } else if (case_x == 0) {
            start = 1;
            end = 5;
        } else if (case_x == w - 1) {
            start = 5;
            end = 9;
        } else {
            start = 0;
            end = 7;
        }
    } else {
        costs = eng_gp_successor_index_cost2;
        if (case_y == 0) {
            start = case_x == 0 ? 0 : 3;
            end = case_x == 0 ? 1 : case_x == w - 1 ? 4 : 5;
        } else if (case_y == l - 1) {
            start = case_x == 0 ? 1 : case_x == w - 1 ? 2 : 1;
            end = case_x == 0 ? 2 : 3;
        } else if (case_x == 0) {
            start = 0;
            end = 2;
        } else if (case_x == w - 1) {
            start = 2;
            end = 4;
        } else {
            start = 0;
            end = 3;
        }
    }
    for (int32_t i = start; i <= end; ++i) {
        int32_t index_succ = p->successor_index[i] + index;
        if (p->linker_obs && case_is_linker_at(gp, p, p->num_grid, index_succ)) {
            continue;
        }
        int32_t layer_cost = 0;
        if (p->square == NULL || (layer_cost = square_at(p, index_succ)) <= p->obstacle_threshold) {
            gp->successor_id[succ] = index_succ;
            gp->successor_cost[succ] = costs[i];
            gp->successor_layer_cost[succ++] = layer_cost;
        }
    }
    gp->successor_id[succ] = -1;
}

/* GetCase2CasePath: 2 when the end square is reached (node_end), 0 when it cannot be */
static int case2case(gp_t *gp, path_problem_t *p, int32_t context)
{
    int32_t w = p->grid_w;
    for (;;) {
        if (p->open_grid.items.count == 0) {
            return 0;
        }
        gp_node_t *node = (gp_node_t *)eng_gp_open_pop(&p->open_grid);
        node->ctx[context].in_open = false;
        grid_ctx_t *ctx = &node->ctx[context];
        if (node->case_index == p->end_index) {
            p->node_end = node;
            return 2;
        }
        fill_successor(gp, p, node->case_index);
        for (int32_t s = 0; gp->successor_id[s] != -1; s++) {
            if (gp->successor_id[s] < 0 || gp->successor_id[s] >= gp->node_count) {
                continue;
            }
            gp_node_t *succ = &gp->nodes[gp->successor_id[s]];
            grid_ctx_t *cs = &succ->ctx[context];
            float cost = ctx->cost + gp->successor_cost[s];
            float layer_cost = ctx->layer_cost + (float)gp->successor_layer_cost[s] * p->slowing_div_threshold;
            if ((cs->in_open || cs->closed) && cs->cost + cs->layer_cost <= cost + layer_cost) {
                continue;
            }
            cs->cost = cost;
            cs->layer_cost = layer_cost;
            div_t dt = div(succ->case_index, w);
            int32_t dy = dt.quot - p->y_end_search, dx = dt.rem - p->x_end_search;
            switch (p->heuristic) {
            case 1:
                cs->f = cost + layer_cost + sqrtf((float)dx * (float)dx + (float)(dy * dy)) * p->heuristic_coef;
                break;
            case 2:
                cs->f = cost + layer_cost + (float)(abs(dx) + abs(dy)) * p->heuristic_coef;
                break;
            case 3:
                cs->f = cost + layer_cost + (float)(dx * dx + dy * dy) * p->heuristic_coef;
                break;
            case 4: {
                dx = abs(dx);
                dy = abs(dy);
                if (dy > dx) {
                    int32_t t = dx;
                    dx = dy;
                    dy = t;
                }
                cs->f = cost + layer_cost + (0.9604f * (float)dx + 0.3978f * (float)dy) * p->heuristic_coef;
                break;
            }
            default:
                cs->f = cost + layer_cost;
                break;
            }
            cs->parent = node;
            cs->closed = false;
            if (!cs->in_open) {
                if (!eng_gp_open_push(&p->open_grid, succ)) {
                    return -1;
                }
                cs->in_open = true;
            } else {
                eng_gp_open_update(&p->open_grid);
            }
        }
        ctx->closed = true;
    }
}

/* PathProblem::BuildSubPath: the squares from the end node back, a square where the way turns
   (every square when not optimizing) */
static bool build_sub_path(const path_problem_t *p, int32_t context, sub_path_t *sub, bool back)
{
    int32_t width = grid_width(p->gp->engine, sub->grid);
    gp_node_t *end = p->node_end;
    int32_t last_case = end->case_index;
    int32_t old_dir = 0, dir = 0;
    sub->linker_start = p->linker1;
    sub->linker_end = p->linker2;
    if (end->ctx[context].parent == NULL) {
        return eng_gp_sub_push_back(sub, end->case_index) &&
               eng_gp_sub_push_front(sub, end->case_index);
    }
    if (!eng_gp_sub_push_back(sub, end->case_index)) {
        return false;
    }
    gp_node_t *node = end->ctx[context].parent;
    int32_t diff = node->case_index - end->case_index;
#define DIR_OF(d, out)                                                                                   \
    do {                                                                                                 \
        if ((d) == 1) (out) = 1;                                                                         \
        else if ((d) == -1) (out) = 2;                                                                   \
        else if ((d) == width) (out) = 3;                                                                \
        else if ((d) == -width) (out) = 4;                                                               \
        else if ((d) == width + 1) (out) = 5;                                                            \
        else if ((d) == width - 1) (out) = 6;                                                            \
        else if ((d) == -width + 1) (out) = 7;                                                           \
        else if ((d) == -width - 1) (out) = 8;                                                           \
    } while (0)
    DIR_OF(diff, old_dir);
    int32_t old_case = node->case_index;
    node = node->ctx[context].parent;
    if (node == NULL) {
        return back ? eng_gp_sub_push_back(sub, old_case) : eng_gp_sub_push_front(sub, old_case);
    }
    gp_node_t *prev = NULL;
    while (node != NULL) {
        diff = node->case_index - old_case;
        DIR_OF(diff, dir);
        if (dir != old_dir || !p->optimize) {
            if (!(back ? eng_gp_sub_push_back(sub, old_case) : eng_gp_sub_push_front(sub, old_case))) {
                return false;
            }
            old_dir = dir;
            last_case = old_case;
        }
        old_case = node->case_index;
        prev = node;
        node = node->ctx[context].parent;
    }
#undef DIR_OF
    if (last_case != prev->case_index) {
        if (!(back ? eng_gp_sub_push_back(sub, prev->case_index) : eng_gp_sub_push_front(sub, prev->case_index))) {
            return false;
        }
    }
    return true;
}

static int st_direct_path(gp_t *gp, path_problem_t *p, int32_t context);
static int st_before_start_linker(gp_t *gp, path_problem_t *p, int32_t context);
static int st_linker_from_start(gp_t *gp, path_problem_t *p, int32_t context);
static int st_linker_from_end(gp_t *gp, path_problem_t *p, int32_t context);
static int st_grid2grid(gp_t *gp, path_problem_t *p, int32_t context);
static int st_all_case2case(gp_t *gp, path_problem_t *p, int32_t context);
static int st_path_found(gp_t *gp, path_problem_t *p, int32_t context);
static int st_path_not_found(gp_t *gp, path_problem_t *p, int32_t context);

#define NO_NODE ((gp_node_t *)1)

static float start_heuristic(int32_t x1, int32_t y1, int32_t x2, int32_t y2)
{
    return sqrtf((float)((x1 - x2) * (x1 - x2) + (y1 - y2) * (y1 - y2)));
}

/* Starts a search of a grid from (x1, y1) */
static bool push_start(gp_t *gp, path_problem_t *p, int32_t context, int32_t index, float f)
{
    if (index < 0 || index >= gp->node_count) {
        return true;
    }
    gp_node_t *node = &gp->nodes[index];
    node->ctx[context].cost = 0.0f;
    node->ctx[context].f = f;
    node->ctx[context].parent = NULL;
    return eng_gp_open_push(&p->open_grid, node);
}

/* GetStartEndGridID */
int eng_gp_st_get_start_end(gp_t *gp, path_problem_t *p, int32_t context)
{
    (void)context;
    nmo_engine_t *engine = gp->engine;
    eng_grid_t *start = eng_grid_preferred(engine, &p->target_pos, -1);
    if (start == NULL) {
        p->function = st_path_not_found;
        return 0;
    }
    nmo_object_id_t grid_start = start->id;
    if (eng_gp_info_of(gp, grid_start) != NULL) {
        eng_grid_t *end = eng_grid_preferred(engine, &p->goal_pos, -1);
        if (end == NULL) {
            p->function = st_path_not_found;
            return 0;
        }
        nmo_object_id_t grid_end = end->id;
        if (eng_gp_info_of(gp, grid_end) != NULL) {
            gp_linker_t *node_start = p->dyn_start, *node_end = p->dyn_end;
            p->grid_start = grid_start;
            p->grid_end = grid_end;
            eng_gp_linker_clear_connected(node_start);
            eng_gp_linker_clear_dyn(node_start, gp->problems.count);
            node_start->grid = grid_start;
            node_start->linker_id = -1;
            grid_coords(engine, grid_start, &p->target_pos, &node_start->x, &node_start->y);
            eng_gp_linker_clear_connected(node_end);
            eng_gp_linker_clear_dyn(node_end, gp->problems.count);
            node_end->grid = grid_end;
            node_end->linker_id = -2;
            grid_coords(engine, grid_end, &p->goal_pos, &node_end->x, &node_end->y);
            if (node_start->x == node_end->x && node_start->y == node_end->y) {
                p->function = st_path_not_found;
                return 0;
            }
            if (p->linker_obs &&
                case_is_linker(gp, p, grid_end, node_end->x + node_end->y * grid_width(engine, grid_end))) {
                p->function = st_path_not_found;
                return 0;
            }
            int32_t value = 0;
            if (layer_value(engine, grid_end, p->obstacle_layer, node_end->x, node_end->y, &value) &&
                value > p->obstacle_threshold) {
                p->function = st_path_not_found;
                return 0;
            }
            if (!p->linker || gp->linkers.count == 0 || attribute_count(engine, p->target) == 0) {
                if (grid_start == grid_end) {
                    p->function = st_direct_path;
                    return 1;
                }
                p->function = st_path_not_found;
                return 0;
            }
            p->function = st_before_start_linker;
            return 1;
        }
    }
    p->function = st_path_not_found;
    return 0;
}

/* BeforeStartLinker: on one grid, the direct way first, as the bound for the linkers */
static int st_before_start_linker(gp_t *gp, path_problem_t *p, int32_t context)
{
    nmo_engine_t *engine = gp->engine;
    gp_linker_t *node_start = p->dyn_start, *node_end = p->dyn_end;
    for (;;) {
        if (!p->start_part && p->grid_start == p->grid_end) {
            p->start_part = true;
            init_before_case2case(gp, p, p->grid_start);
            eng_gp_reset_grid_contexts(gp, context, p->grid_w * p->grid_l);
            p->linker1 = p->linker2 = NULL;
            int32_t w = grid_width(engine, node_end->grid);
            if (!push_start(gp, p, context, node_end->y * w + node_end->x,
                            start_heuristic(node_end->x, node_end->y, node_start->x, node_start->y))) {
                p->function = st_path_not_found;
                return 0;
            }
            p->x_end_search = node_start->x;
            p->y_end_search = node_start->y;
            p->end_index = node_start->y * grid_width(engine, node_start->grid) + node_start->x;
            p->node_end = NULL;
            return 1;
        }
        if (p->grid_start == p->grid_end) {
            int result = case2case(gp, p, context);
            if (result < 0) {
                p->function = st_path_not_found;
                return 0;
            }
            if (result == 0) {
                p->start_part = false;
                p->function = st_linker_from_start;
                return 1;
            }
            if (p->node_end != NULL) {
                nmo_array_t *link = &node_start->indoor[eng_gp_layer_index_of(gp, p->obstacle_layer)];
                if (!eng_gp_indoor_push(gp, link, node_end, p->node_end->ctx[context].cost, 0, 0)) {
                    p->function = st_path_not_found;
                    return 0;
                }
                p->hyp_start_to_end = eng_gp_sub_path_new(p->gp->storage, p->grid_search, p->node_end->ctx[context].cost);
                if (p->hyp_start_to_end == NULL || !build_sub_path(p, context, p->hyp_start_to_end, true)) {
                    eng_gp_sub_path_free(p->hyp_start_to_end);
                    p->hyp_start_to_end = NULL;
                    p->function = st_path_not_found;
                    return 0;
                }
                p->hyp_start_to_end_cost = p->hyp_start_to_end->cost;
                p->start_part = false;
                p->function = st_linker_from_start;
                return 1;
            }
        } else {
            p->start_part = false;
            p->function = st_linker_from_start;
            return 1;
        }
    }
}

/* Linker2StartIsGood / Linker2EndIsGood: near enough and usable by the target */
static bool linker_is_good(path_problem_t *p, const gp_linker_t *from, const gp_linker_t *linker)
{
    int32_t dx = from->x - linker->x, dy = from->y - linker->y;
    if (sqrtf((float)(dx * dx + dy * dy)) > p->hyp_start_to_end_cost) {
        return false;
    }
    return has_attribute(p->gp->engine, p->target, linker->attribute);
}

/* GetLinkerFromStart / GetLinkerFromEnd: the way from the start (the end) to each linker of its grid */
static int linkers_from(gp_t *gp, path_problem_t *p, int32_t context, bool from_start)
{
    nmo_engine_t *engine = gp->engine;
    nmo_object_id_t grid = from_start ? p->grid_start : p->grid_end;
    gp_linker_t *dyn = from_start ? p->dyn_start : p->dyn_end;
    for (;;) {
        if (!p->start_part) {
            p->it_info = eng_gp_info_of(gp, grid);
            p->it_linker = 0;
            p->it_linker_end = p->it_info != NULL ? (int32_t)p->it_info->linkers.count : 0;
            p->grid_search = grid;
            grid_coords(engine, grid, from_start ? &p->target_pos : &p->goal_pos, &p->x_start_search,
                        &p->y_start_search);
            p->node_end = NO_NODE;
            p->start_part = true;
        }
        if (p->node_end == NULL) {
            int result = case2case(gp, p, context);
            if (result < 0) {
                p->function = st_path_not_found;
                return 0;
            }
            if (result == 0) {
                p->node_end = NO_NODE;
            } else if (p->node_end != NULL) {
                sub_path_t *sub = eng_gp_sub_path_new(p->gp->storage, p->grid_search, p->node_end->ctx[context].cost);
                sub_path_t **slot = NULL;
                nmo_array_t *list = from_start ? &p->hyp_start : &p->hyp_end;
                if (sub == NULL || !build_sub_path(p, context, sub, !from_start) ||
                    !NMO_ARRAY_PUSH(list, p->gp->storage, slot)) {
                    eng_gp_sub_path_free(sub);
                    p->function = st_path_not_found;
                    return 0;
                }
                *slot = sub;
                gp_linker_t *linker = NMO_ARRAY_DATA(gp_linker_t *, &p->it_info->linkers)[p->it_linker - 1];
                if (from_start) {
                    nmo_array_t *link = &p->dyn_start->indoor[eng_gp_layer_index_of(gp, p->obstacle_layer)];
                    if (!eng_gp_indoor_push(gp, link, linker, p->node_end->ctx[context].cost, 0, 0)) {
                        p->function = st_path_not_found;
                        return 0;
                    }
                } else {
                    linker->ctx[context].dynamic_link = p->dyn_end;
                    linker->ctx[context].dynamic_cost = p->node_end->ctx[context].cost;
                }
            }
        } else {
            if (p->it_linker != p->it_linker_end || p->node_end == NULL) {
                while (!linker_is_good(p, dyn, NMO_ARRAY_DATA(gp_linker_t *, &p->it_info->linkers)[p->it_linker])) {
                    p->it_linker++;
                    if (p->it_linker == p->it_linker_end) {
                        break;
                    }
                }
            }
            if (p->it_linker == p->it_linker_end && p->node_end != NULL) {
                size_t found = from_start ? p->hyp_start.count : p->hyp_end.count;
                if (found == 0) {
                    if (p->grid_start == p->grid_end) {
                        p->start_part = false;
                        p->function = st_direct_path;
                        return 1;
                    }
                    p->function = st_path_not_found;
                    return 0;
                }
                p->start_part = false;
                if (from_start) {
                    p->function = st_linker_from_end;
                    return 1;
                }
                p->linker_end = NULL;
                eng_gp_reset_linker_contexts(gp, context);
                linker_ctx_t *ctx = &p->dyn_start->ctx[context];
                ctx->cost = 0.0f;
                ctx->f = 0.0f;
                ctx->parent = NULL;
                if (!eng_gp_open_push(&p->open_linkers, p->dyn_start)) {
                    p->function = st_path_not_found;
                    return 0;
                }
                p->node_end = NO_NODE;
                p->start_part = true;
                p->function = st_grid2grid;
                return 1;
            }
            init_before_case2case(gp, p, grid);
            eng_gp_reset_grid_contexts(gp, context, p->grid_w * p->grid_l);
            gp_linker_t *linker = NMO_ARRAY_DATA(gp_linker_t *, &p->it_info->linkers)[p->it_linker];
            p->x_end_search = linker->x;
            p->y_end_search = linker->y;
            p->end_index = p->y_end_search * grid_width(engine, grid) + p->x_end_search;
            p->linker1 = linker;
            p->linker2 = NULL;
            if (!push_start(gp, p, context, p->y_start_search * grid_width(engine, p->grid_search) + p->x_start_search,
                            start_heuristic(p->x_start_search, p->y_start_search, p->x_end_search, p->y_end_search))) {
                p->function = st_path_not_found;
                return 0;
            }
            p->node_end = NULL;
            p->it_linker++;
        }
    }
}

static int st_linker_from_start(gp_t *gp, path_problem_t *p, int32_t context)
{
    return linkers_from(gp, p, context, true);
}

static int st_linker_from_end(gp_t *gp, path_problem_t *p, int32_t context)
{
    return linkers_from(gp, p, context, false);
}

/* DirectPath: the start and the end on one grid, no linker */
static int st_direct_path(gp_t *gp, path_problem_t *p, int32_t context)
{
    nmo_engine_t *engine = gp->engine;
    for (;;) {
        if (!p->start_part) {
            init_before_case2case(gp, p, p->grid_start);
            eng_gp_reset_grid_contexts(gp, context, p->grid_w * p->grid_l);
            p->linker1 = p->linker2 = NULL;
            gp_linker_t *node_start = p->dyn_start, *node_end = p->dyn_end;
            if (!push_start(gp, p, context, node_end->y * grid_width(engine, node_end->grid) + node_end->x,
                            start_heuristic(node_end->x, node_end->y, node_start->x, node_start->y))) {
                p->function = st_path_not_found;
                return 0;
            }
            p->x_end_search = node_start->x;
            p->y_end_search = node_start->y;
            p->end_index = node_start->y * grid_width(engine, node_start->grid) + node_start->x;
            p->start_part = true;
            p->node_end = NULL;
        } else {
            if (case2case(gp, p, context) <= 0) {
                p->function = st_path_not_found;
                return 0;
            }
            if (p->node_end != NULL) {
                sub_path_t *sub = eng_gp_sub_path_new(p->gp->storage, p->grid_search, p->node_end->ctx[context].cost);
                if (sub == NULL || !build_sub_path(p, context, sub, true) || !eng_gp_path_add_back(&p->path, sub)) {
                    eng_gp_sub_path_free(sub);
                    p->function = st_path_not_found;
                    return 0;
                }
                p->function = st_path_found;
                return 1;
            }
        }
    }
}

/* ManageNodeLinkerSuccesor */
static bool linker_successor(path_problem_t *p, int32_t context, gp_linker_t *linker, gp_linker_t *succ, float distance)
{
    nmo_engine_t *engine = p->gp->engine;
    if (succ->linker_id >= 0 && !has_attribute(engine, p->target, succ->attribute)) {
        return true;
    }
    int32_t value = 0;
    if (layer_value(engine, succ->grid, p->obstacle_layer, succ->x, succ->y, &value) && value > p->obstacle_threshold) {
        return true;
    }
    if (linker->type == TC_DOOR && succ->type == TC_DOOR && linker->linker_id == succ->linker_id) {
        distance = magnitude(sub3(linker->pos, succ->pos));
    }
    linker_ctx_t *cs = &succ->ctx[context];
    float cost = linker->ctx[context].cost + distance;
    if ((cs->in_open || cs->closed) && cs->cost <= cost) {
        return true;
    }
    cs->cost = cost;
    cs->f = cost;
    cs->parent = linker;
    cs->closed = false;
    if (!cs->in_open) {
        if (!eng_gp_open_push(&p->open_linkers, succ)) {
            return false;
        }
        cs->in_open = true;
    } else {
        eng_gp_open_update(&p->open_linkers);
    }
    return true;
}

/* FindHypPath: the start's way that ends at the first linker, the end's that starts at the last */
static void find_hyp_path(path_problem_t *p, const gp_linker_t *first, const gp_linker_t *last)
{
    int32_t index = first->y * grid_width(p->gp->engine, first->grid) + first->x;
    for (size_t i = 0; i < p->hyp_start.count; ++i) {
        sub_path_t *sub = NMO_ARRAY_DATA(sub_path_t *, &p->hyp_start)[i];
        if (sub->cases.count > 0 && NMO_ARRAY_DATA(int32_t, &sub->cases)[sub->cases.count - 1u] == index) {
            p->sub_start = sub;
            memmove(&NMO_ARRAY_DATA(sub_path_t *, &p->hyp_start)[i], &NMO_ARRAY_DATA(sub_path_t *, &p->hyp_start)[i + 1u], (p->hyp_start.count - i - 1u) * sizeof(sub));
            p->hyp_start.count--;
            break;
        }
    }
    for (size_t i = 0; i < p->hyp_start.count; ++i) {
        eng_gp_sub_path_free(NMO_ARRAY_DATA(sub_path_t *, &p->hyp_start)[i]);
    }
    p->hyp_start.count = 0;
    index = last->y * grid_width(p->gp->engine, last->grid) + last->x;
    for (size_t i = 0; i < p->hyp_end.count; ++i) {
        sub_path_t *sub = NMO_ARRAY_DATA(sub_path_t *, &p->hyp_end)[i];
        if (sub->cases.count > 0 && NMO_ARRAY_DATA(int32_t, &sub->cases)[0] == index) {
            p->sub_end = sub;
            memmove(&NMO_ARRAY_DATA(sub_path_t *, &p->hyp_end)[i], &NMO_ARRAY_DATA(sub_path_t *, &p->hyp_end)[i + 1u], (p->hyp_end.count - i - 1u) * sizeof(sub));
            p->hyp_end.count--;
            break;
        }
    }
    for (size_t i = 0; i < p->hyp_end.count; ++i) {
        eng_gp_sub_path_free(NMO_ARRAY_DATA(sub_path_t *, &p->hyp_end)[i]);
    }
    p->hyp_end.count = 0;
}

/* AnalyseGrid2GridPath: the linker path found, the linkers between which a grid is crossed kept */
static void analyse_grid2grid(path_problem_t *p, int32_t context)
{
    gp_linker_t *first = NULL, *second = NULL, *third = NULL, *fourth = NULL, *last;
    int32_t num_node = 0;
    gp_linker_t *linker = p->dyn_end;
    last = linker;
    while (linker != NULL) {
        ++num_node;
        fourth = third;
        third = second;
        second = first;
        first = linker;
        if ((num_node & 1) && num_node >= 3 && second->linker_id != first->linker_id) {
            third->ctx[context].parent = first;
            second = third;
            third = fourth;
            --num_node;
        }
        linker = linker->ctx[context].parent;
    }
    if (num_node == 2) {
        for (size_t i = 0; i < p->hyp_start.count; ++i) {
            eng_gp_sub_path_free(NMO_ARRAY_DATA(sub_path_t *, &p->hyp_start)[i]);
        }
        p->hyp_start.count = 0;
        for (size_t i = 0; i < p->hyp_end.count; ++i) {
            eng_gp_sub_path_free(NMO_ARRAY_DATA(sub_path_t *, &p->hyp_end)[i]);
        }
        p->hyp_end.count = 0;
        if (p->hyp_start_to_end == NULL) {
            p->function = st_path_not_found;
            return;
        }
        sub_path_t *direct = p->hyp_start_to_end;
        p->hyp_start_to_end = NULL;
        if (!eng_gp_path_add_back(&p->path, direct)) {
            eng_gp_sub_path_free(direct);
            p->function = st_path_not_found;
            return;
        }
        p->function = st_path_found;
        return;
    }
    find_hyp_path(p, second, last->ctx[context].parent);
    if (p->sub_end == NULL || p->sub_start == NULL || p->sub_start->cases.count == 0 ||
        NMO_ARRAY_DATA(int32_t, &p->sub_start->cases)[0] !=
            p->dyn_start->y * grid_width(p->gp->engine, p->dyn_start->grid) + p->dyn_start->x) {
        p->function = st_path_not_found;
        return;
    }
    if (num_node == 4) {
        sub_path_t *end_sub = p->sub_end;
        sub_path_t *start_sub = p->sub_start;
        p->sub_end = NULL;
        p->sub_start = NULL;
        if (!eng_gp_path_add_back(&p->path, end_sub)) {
            eng_gp_sub_path_free(end_sub);
            eng_gp_sub_path_free(start_sub);
            p->function = st_path_not_found;
            return;
        }
        if (!eng_gp_path_add_back(&p->path, start_sub)) {
            eng_gp_sub_path_free(start_sub);
            p->function = st_path_not_found;
            return;
        }
        p->function = st_path_found;
        return;
    }
    third->ctx[context].parent = NULL;
    p->linker_end = p->linker_end->ctx[context].parent->ctx[context].parent;
    p->start_part = false;
    p->function = st_all_case2case;
}

/* GetGrid2GridPath: Dijkstra over the linkers, from the start to the end */
static int st_grid2grid(gp_t *gp, path_problem_t *p, int32_t context)
{
    nmo_engine_t *engine = gp->engine;
    for (;;) {
        if (p->open_linkers.items.count == 0) {
            p->function = st_path_not_found;
            return 0;
        }
        gp_linker_t *linker = (gp_linker_t *)eng_gp_open_pop(&p->open_linkers);
        linker->ctx[context].in_open = false;
        if (linker == p->dyn_end) {
            p->linker_end = p->dyn_end;
            analyse_grid2grid(p, context);
            return 2;
        }
        float cost = 1.0f;
        if (linker->linker_id != -1) {
            const eng_attribute_t *attribute =
                linker->attribute >= 0 ? eng_attribute_find(engine, p->target, linker->attribute) : NULL;
            const eng_param_t *value = eng_attribute_read_parameter(engine, attribute);
            if (value != NULL && eng_param_value(engine, value)->size >= sizeof(float)) {
                memcpy(&cost, eng_param_value(engine, value)->data, sizeof(float));
                if (cost <= 0.0f) {
                    cost = 0.001f;
                }
            }
        }
        for (size_t i = 0; i < linker->connected.count; i++) {
            if (!linker_successor(p, context, linker, NMO_ARRAY_DATA(gp_linker_t *, &linker->connected)[i], cost)) {
                p->function = st_path_not_found;
                return 0;
            }
        }
        if (linker->indoor != NULL) {
            nmo_array_t *link = &linker->indoor[eng_gp_layer_index_of(gp, p->obstacle_layer)];
            const indoor_edge_t *edges = NMO_ARRAY_DATA(indoor_edge_t, link);
            for (size_t i = 0; i < link->count; i++) {
                const indoor_edge_t *edge = &edges[i];
                if (edge->max_layer_cost <= p->obstacle_threshold &&
                    !linker_successor(p, context, linker, edge->neighbor,
                                      edge->cost + (float)edge->layer_cost * p->slowing_div_threshold)) {
                    p->function = st_path_not_found;
                    return 0;
                }
            }
        }
        linker_ctx_t *ctx = &linker->ctx[context];
        if (ctx->dynamic_link != NULL &&
            !linker_successor(p, context, linker, ctx->dynamic_link, ctx->dynamic_cost)) {
            p->function = st_path_not_found;
            return 0;
        }
        ctx->closed = true;
    }
}

/* GetAllCase2CasePath: the squares between each pair of linkers on the way */
static int st_all_case2case(gp_t *gp, path_problem_t *p, int32_t context)
{
    for (;;) {
        if (!p->start_part) {
            sub_path_t *end_sub = p->sub_end;
            p->sub_end = NULL;
            if (!eng_gp_path_add_front(&p->path, end_sub)) {
                eng_gp_sub_path_free(end_sub);
                p->function = st_path_not_found;
                return 0;
            }
            p->node_end = NO_NODE;
            p->start_part = true;
        }
        if (p->linker_end == NULL && p->node_end != NULL) {
            sub_path_t *start_sub = p->sub_start;
            p->sub_start = NULL;
            if (!eng_gp_path_add_back(&p->path, start_sub)) {
                eng_gp_sub_path_free(start_sub);
                p->function = st_path_not_found;
                return 0;
            }
            p->start_part = false;
            p->function = st_path_found;
            return 1;
        }
        if (p->node_end == NULL) {
            if (case2case(gp, p, context) <= 0) {
                p->function = st_path_not_found;
                return 0;
            }
            if (p->node_end != NULL) {
                sub_path_t *sub = eng_gp_sub_path_new(p->gp->storage, p->grid_search, p->node_end->ctx[context].cost);
                if (sub == NULL || !build_sub_path(p, context, sub, true) || !eng_gp_path_add_back(&p->path, sub)) {
                    eng_gp_sub_path_free(sub);
                    p->function = st_path_not_found;
                    return 0;
                }
            }
        } else {
            gp_linker_t *end = p->linker_end;
            gp_linker_t *parent = end->ctx[context].parent;
            init_before_case2case(gp, p, end->grid);
            eng_gp_reset_grid_contexts(gp, context, p->grid_w * p->grid_l);
            p->linker1 = end;
            p->linker2 = parent;
            p->x_start_search = end->x;
            p->y_start_search = end->y;
            p->x_end_search = parent->x;
            p->y_end_search = parent->y;
            p->end_index = p->y_end_search * p->grid_w + p->x_end_search;
            int32_t index = p->y_start_search * p->grid_w + p->x_start_search;
            if (index >= 0 && index < gp->node_count) {
                gp->nodes[index].ctx[context].parent = NULL;
                if (!eng_gp_open_push(&p->open_grid, &gp->nodes[index])) {
                    p->function = st_path_not_found;
                    return 0;
                }
            }
            p->node_end = NULL;
            p->linker_end = parent->ctx[context].parent;
        }
    }
}

/* ObsBetweenPoint: a wall (or linker) on the squares the line between two squares crosses */
static bool obstacle_between(gp_t *gp, path_problem_t *p, int32_t start, int32_t end, int32_t index_max)
{
    int32_t w = p->grid_w;
    div_t dt = div(start, w);
    int32_t y1 = dt.quot, x1 = dt.rem;
    dt = div(end, w);
    int32_t y2 = dt.quot, x2 = dt.rem;
    uint32_t obs = (uint32_t)p->obstacle_threshold;
    int32_t num_grid = p->num_grid;
    if (!p->linker_obs && p->square == NULL) {
        return false;
    }
#define BLOCKED(index)                                                                                             \
    ((p->square != NULL && (uint32_t)square_at(p, (index)) > obs) ||                                              \
     (p->linker_obs && (index) >= 0 && (index) < gp->node_count && gp->nodes[(index)].linker_obs[num_grid] != NULL))
    if (x1 == x2) {
        if (y1 > y2) {
            int32_t t = y1;
            y1 = y2;
            y2 = t;
        }
        for (int32_t j = y1; j <= y2; j++) {
            int32_t index = j * w + x1;
            if (BLOCKED(index)) {
                return true;
            }
        }
        return false;
    }
    if (x1 > x2) {
        int32_t t = x1;
        x1 = x2;
        x2 = t;
        t = y1;
        y1 = y2;
        y2 = t;
    }
    float x1bis = (float)-x1 + 0.5f;
    float x1bis2 = x1bis + 1.0f;
    float dy = (float)(y2 - y1) / (float)(x2 - x1);
    int32_t ya = y1, yb = y1 + (int32_t)ceilf(((float)x1 + x1bis) * dy);
    if (ya > yb) {
        int32_t t = ya;
        ya = yb;
        yb = t;
    }
    yb = (int32_t)ceilf((float)yb);
    for (int32_t j = ya; j <= yb; ++j) {
        int32_t index = j * w + x1;
        if (index == start || index == end || index >= index_max || index < 0) {
            continue;
        }
        if (BLOCKED(index)) {
            return true;
        }
    }
    for (int32_t i = x1; i < x2 - 1; ++i) {
        ya = (int32_t)((float)y1 + ((float)i + x1bis) * dy);
        yb = (int32_t)ceilf((float)y1 + ((float)i + x1bis2) * dy);
        if (ya > yb) {
            int32_t t = ya;
            ya = yb;
            yb = t;
        }
        for (int32_t j = ya; j <= yb; ++j) {
            int32_t index = j * w + i + 1;
            if (index >= index_max || index < 0) {
                continue;
            }
            if (BLOCKED(index)) {
                return true;
            }
        }
    }
    ya = (int32_t)ceilf((float)y1 + ((float)(x2 - 2) + x1bis2) * dy);
    yb = y2;
    if (ya > yb) {
        int32_t t = ya;
        ya = yb;
        yb = t;
    }
    for (int32_t j = ya; j <= yb; ++j) {
        int32_t index = j * w + x2;
        if (index == start || index == end || index >= index_max || index < 0) {
            continue;
        }
        if (BLOCKED(index)) {
            return true;
        }
    }
#undef BLOCKED
    return false;
}

/* OptimizePath: the squares between two that see each other dropped */
static void optimize_path(gp_t *gp, path_problem_t *p)
{
    int32_t size = (int32_t)p->path.subs.count;
    for (int32_t i = 0; i < size; ++i) {
        sub_path_t *sub = eng_gp_path_sub(&p->path, i);
        eng_layer_t *layer = grid_layer(gp->engine, sub->grid, p->obstacle_layer);
        p->square = layer != NULL ? layer->squares : NULL;
        p->square_count = layer != NULL ? layer->count : 0;
        p->grid_w = grid_width(gp->engine, sub->grid);
        p->num_grid = sub->num_grid;
        int32_t index_max = p->grid_w * grid_length(gp->engine, sub->grid);
        int32_t count = (int32_t)sub->cases.count;
        for (int32_t j = 0; j < count - 2; ++j) {
            int32_t next = j + 1, k = j + 2;
            while (k < count && !obstacle_between(gp, p, NMO_ARRAY_DATA(int32_t, &sub->cases)[j], NMO_ARRAY_DATA(int32_t, &sub->cases)[k], index_max)) {
                next = k;
                ++k;
            }
            for (int32_t r = j + 1; r < next; ++r) {
                memmove(&NMO_ARRAY_DATA(int32_t, &sub->cases)[j + 1], &NMO_ARRAY_DATA(int32_t, &sub->cases)[j + 2],
                        (size_t)(count - j - 2) * sizeof(int32_t));
                sub->cases.count--;
                --count;
            }
        }
    }
}

static int st_path_found(gp_t *gp, path_problem_t *p, int32_t context)
{
    (void)context;
    for (size_t i = 0; i < p->path.subs.count; ++i) {
        sub_path_t *sub = eng_gp_path_sub(&p->path, (int32_t)i);
        grid_info_t *info = eng_gp_info_of(gp, sub->grid);
        sub->num_grid = info != NULL ? info->num : 0;
    }
    p->path.last_point = p->goal_pos;
    p->path.linker_obs = p->linker_obs;
    if (p->optimize) {
        optimize_path(gp, p);
    }
    p->state = NMO_ENGINE_GRID_PATH_FOUND;
    p->function = eng_gp_st_finish;
    return 2;
}

static int st_path_not_found(gp_t *gp, path_problem_t *p, int32_t context)
{
    (void)gp;
    (void)context;
    p->state = NMO_ENGINE_GRID_PATH_NOT_FOUND;
    p->function = eng_gp_st_finish;
    return 0;
}

int eng_gp_st_finish(gp_t *gp, path_problem_t *p, int32_t context)
{
    (void)gp;
    (void)p;
    (void)context;
    return 0;
}

/* ManagePathFinding: each problem searched to its end */
void eng_gp_manage_path_finding(gp_t *gp)
{
    size_t left = gp->target_contexts.count;
    for (int32_t i = 0; i < (int32_t)gp->problems.count; ++i) {
        if (left == 0) {
            return;
        }
        path_problem_t *p = NMO_ARRAY_DATA(path_problem_t *, &gp->problems)[i];
        if (p->function != eng_gp_st_finish) {
            --left;
            do {
                p->function(gp, p, i);
            } while (p->state == NMO_ENGINE_GRID_PATH_SEARCHING && p->function != eng_gp_st_finish);
        }
    }
}

/* ============================================================================
 * Path recovery
 * ============================================================================ */

/* The path's squares, from the start, in the world */
static size_t path_points(nmo_engine_t *engine, const gp_path_t *path, eng_vector_t **out)
{
    size_t total = 0;
    for (size_t i = 0; i < path->subs.count; i++) {
        size_t count = NMO_ARRAY_DATA(sub_path_t *, &path->subs)[i]->cases.count;
        if (count > INT32_MAX - total) return 0;
        total += count;
    }
    eng_vector_t *points = total > 0
        ? nmo_alloc_zeroed_array(engine->host_allocator, total, sizeof(eng_vector_t), 0)
        : NULL;
    size_t n = 0;
    for (int32_t i = (int32_t)path->subs.count - 1; points != NULL && i >= 0; --i) {
        const sub_path_t *sub = eng_gp_path_sub(path, i);
        int32_t w = grid_width(engine, sub->grid);
        for (int32_t j = 0; j < (int32_t)sub->cases.count; ++j) {
            div_t dt = div(eng_gp_sub_case(sub, j), w);
            points[n++] = grid_position(engine, sub->grid, dt.rem, dt.quot);
        }
    }
    *out = points;
    return points != NULL ? n : 0;
}

/* Reuse the common prefix. Only discard surplus points once the replacement
   list is installed, and discard newly created points if installation fails. */
static bool write_path_curve(nmo_engine_t *engine, nmo_object_id_t curve,
                             const eng_vector_t *points, size_t count)
{
    const eng_curve_points_t *old = eng_curve_points(engine, curve);
    eng_curve_points_t had;
    if (!old || !eng_curve_clone_points(engine->host_allocator, &had, old)) return false;
    nmo_object_id_t *ids = nmo_alloc_zeroed_array(engine->host_allocator, count, sizeof(*ids), 0);
    size_t made = 0;
    bool ok = false;
    if (!ids) goto done;
    for (size_t i = 0; i < count; i++) {
        nmo_object_id_t point = i < had.count ? had.ids[i] : eng_create_object(engine, NMO_CID_CURVEPOINT, "");
        if (!point) goto done;
        ids[made++] = point;
    }
    ok = eng_curve_set_linear_points(engine, curve, &(eng_curve_points_t){ids, count}, points);
done:
    if (ok) {
        for (size_t i = count; i < had.count; i++) nmo_engine_destroy_object(engine, had.ids[i]);
    } else {
        for (size_t i = had.count; i < made; i++) nmo_engine_destroy_object(engine, ids[i]);
    }
    eng_storage_free(engine->host_allocator, had.ids);
    nmo_free(engine->host_allocator, ids);
    return ok;
}

bool eng_gp_export_path(nmo_engine_t *engine, const gp_path_t *path,
                        nmo_engine_grid_path_form_t form, nmo_object_id_t *result)
{
    bool array = form == NMO_ENGINE_GRID_PATH_ARRAY;
    nmo_class_id_t type = array ? NMO_CID_DATAARRAY : NMO_CID_CURVE;
    nmo_object_id_t id = *result;
    bool create = !id || !nmo_world_has(engine->world, id);
    if (!create && !nmo_world_is_a(engine->world, id, type)) return false;
    eng_vector_t *points = NULL;
    size_t count = path_points(engine, path, &points);
    if (!points) return false;
    if (create) id = eng_create_object(engine, type, array ? "PathArray" : "Result Path");
    bool ok = id != 0;
    if (ok && create && array) {
        ok = nmo_engine_array_insert_column(engine, id, -1, CKARRAYTYPE_PARAMETER, CKPGUID_VECTOR) == NMO_OK &&
             nmo_engine_array_set_column_name(engine, id, 0, "path node") == NMO_OK;
    }
    if (ok) {
        ok = array ? eng_array_replace_vectors(engine, id, points, count)
                   : write_path_curve(engine, id, points, count);
    }
    nmo_free(engine->host_allocator, points);
    if (!ok && create && id) nmo_engine_destroy_object(engine, id);
    if (ok) *result = id;
    return ok;
}

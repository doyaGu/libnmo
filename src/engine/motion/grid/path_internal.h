/**
 * @file path_internal.h
 * @brief Internal types, inline math helpers, and cross-unit declarations for grid pathfinding.
 */

#ifndef ENG_MOTION_GRID_PATH_INTERNAL_H
#define ENG_MOTION_GRID_PATH_INTERNAL_H

#include "../../engine_internal.h"
#include "grid.h"
#include "../animation/animation_character.h"
#include "../floor/floor.h"
#include "core/nmo_allocator_util.h"
#include "engine/sdk/nmo_engine_grid_path.h"

#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_type_guids.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define CKPGUID_LINKERGRAPH_ENUM NMO_GUID(0x16a90c1bu, 0x740d0f12u)
#define DISTANCE_JUXTAPOSE 1.0f
#define DISTANCE_DIAGONAL 1.414f
#define RAND_MAX_MSVC 32767.0f

typedef enum { TC_NORMAL, TC_TELE1, TC_TELE2, TC_TELE3, TC_DOOR } type_case_t;

typedef enum {
    FS_DONTEXIST,
    FS_ON,
    FS_SLOW,
    FS_TIMEOUT,
    FS_OFF,
    FS_ENTERTELE,
    FS_TRAVELTELE,
    FS_EXITTELE,
    FS_FINISH
} follow_state_t;

typedef struct gp_node gp_node_t;
typedef struct gp_linker gp_linker_t;

/* ContextInfo: a node's A* state in one problem's search */
typedef struct grid_ctx {
    float cost, layer_cost, f;
    bool closed, in_open;
    gp_node_t *parent;
} grid_ctx_t;

typedef struct linker_ctx {
    float cost, layer_cost, f;
    bool closed, in_open;
    gp_linker_t *parent;
    gp_linker_t *dynamic_link;
    float dynamic_cost;
} linker_ctx_t;

/* NodeGrid: a square (by index, shared by every grid), and the linker each grid has there */
struct gp_node {
    int32_t case_index;
    int32_t layer_value;
    grid_ctx_t *ctx;
    gp_linker_t **linker_obs;
};

/* IndoorLink: the linkers of the same grid one can walk to on a layer, and what it costs */
typedef struct indoor_edge {
    gp_linker_t *neighbor;
    float cost;
    int32_t layer_cost, max_layer_cost;
} indoor_edge_t;

/* NodeLinker: a teleporter or door square, or a problem's start or end (linker IDs -1, -2) */
struct gp_linker {
    nmo_object_id_t grid;
    int32_t x, y;
    int32_t linker_id;
    type_case_t type;
    bool has_pos;
    eng_vector_t pos;
    nmo_array_t /* gp_linker_t * */ connected;
    int32_t layer_count;
    nmo_array_t *indoor; /* indoor_edge_t */
    linker_ctx_t *ctx;
    int32_t attribute;
    bool occupy;
};

typedef struct grid_info {
    nmo_object_id_t grid;
    nmo_array_t /* gp_linker_t * */ linkers;
    int32_t num;
} grid_info_t;

typedef struct sub_path {
    nmo_allocator_t *storage;
    nmo_object_id_t grid;
    int32_t num_grid;
    gp_linker_t *linker_start, *linker_end;
    nmo_array_t /* int32_t */ cases;
    float cost;
    bool inversed;
    int32_t path_fid;
} sub_path_t;

typedef struct gp_path {
    nmo_allocator_t *storage;
    nmo_array_t /* sub_path_t * */ subs;
    eng_vector_t last_point;
    float cost;
    bool inversed;
    bool linker_obs;
    int32_t obstacle_layer, obstacle_threshold;
} gp_path_t;

/* An open list, highest F first: the next node is the last */
typedef struct open_list {
    nmo_allocator_t *storage;
    nmo_array_t /* void * */ items;
    int32_t context;
    bool linkers;
} open_list_t;

typedef struct gp gp_t;
typedef struct path_problem path_problem_t;
typedef int (*state_fn)(gp_t *, path_problem_t *, int32_t);

struct path_problem {
    gp_t *gp;
    nmo_engine_grid_path_status_t state;
    state_fn function;
    nmo_object_id_t target;
    eng_vector_t target_pos, goal_pos;
    int32_t obstacle_layer, obstacle_threshold;
    float slowing_factor;
    bool linker, linker_obs;
    float heuristic_coef;
    int32_t heuristic;
    bool diagonal, optimize;
    float slowing_div_threshold;
    open_list_t open_linkers, open_grid;
    nmo_object_id_t grid_start, grid_end, grid_search;
    int32_t x_start_search, y_start_search, x_end_search, y_end_search, end_index;
    gp_linker_t *dyn_start, *dyn_end;
    gp_node_t *node_end; /* (gp_node_t *)1 stands for "none yet" as in the DLL */
    gp_linker_t *linker_end;
    int32_t it_linker, it_linker_end; /* in grid_info linkers */
    grid_info_t *it_info;
    bool start_part;
    gp_linker_t *linker1, *linker2;
    nmo_array_t /* sub_path_t * */ hyp_start;
    nmo_array_t /* sub_path_t * */ hyp_end;
    sub_path_t *sub_start, *sub_end;
    sub_path_t *hyp_start_to_end;
    float hyp_start_to_end_cost;
    gp_path_t path;
    int32_t follow_path_id;
    int32_t successor_index[12];
    const int32_t *square;
    int32_t square_count;
    int32_t grid_w, grid_l;
    int32_t num_grid;
};

typedef struct follow_problem follow_problem_t;
typedef void (*follow_fn)(gp_t *, follow_problem_t *);

struct follow_problem {
    nmo_object_id_t target;
    int32_t path_id;
    float min_distance_factor, limit_angle_cos, fuzzyness, fuzzyness2;
    bool pingpong;
    float max_blocked_time, distance_blocked;
    int32_t collision_filter;
    float radius_collision, radius_avoid;
    float enter_tele_time, travel_tele_time, exit_tele_time;
    int32_t node; /* the behavior's */
    nmo_engine_grid_follow_event_fn on_event;
    follow_state_t state;
    follow_fn function, align, move;
    bool invisible, linker_obs;
    int32_t test_turn_angle_count;
    nmo_object_id_t charac;
    gp_path_t path;
    int32_t num_sub_path;
    sub_path_t *sub, *next_sub;
    int32_t num_point, total_point;
    nmo_object_id_t grid;
    int32_t layer_type;
    int32_t w, l;
    eng_vector_t old_position, position, real_position, dir, real_dir, dir1, dir2, dir_fp;
    eng_vector_t next_point, next_point_fuzzy, grid_scale, pos_to_move_from;
    float distance_to_point, radius_cgrid;
    int32_t next_x, next_y;
    float min_distance, distance;
    type_case_t old_type_case;
    double time_tele, time_blocked;
};

typedef struct id_index {
    int32_t key;
    int32_t value;
} id_index_t;

typedef struct path_entry {
    int32_t id;
    gp_path_t *path;
} path_entry_t;

/* GridPathManager */
struct gp {
    nmo_engine_t *engine;
    nmo_allocator_t *allocator;
    nmo_allocator_t *storage; /* working arrays that use the C heap in an ordinary world */
    bool graph_done;
    nmo_array_t /* id_index_t */ target_contexts; /* target -> problem */
    int32_t num_layer, max_case;
    nmo_array_t /* path_problem_t * */ problems;
    nmo_array_t /* int32_t */ free_paths; /* a queue: taken from the front */
    nmo_array_t /* path_entry_t */ paths; /* the paths given to followers, by path ID */
    int32_t follow_path_id;
    nmo_array_t /* id_index_t */ follow_contexts; /* path ID -> follower */
    nmo_array_t /* follow_problem_t * */ follows;
    nmo_array_t /* int32_t */ free_follows;
    int32_t max_follow, num_follow;
    nmo_array_t /* gp_linker_t * */ linkers;
    nmo_array_t /* grid_info_t */ infos;
    int32_t *layer_index;
    int32_t layer_index_count;
    gp_node_t *nodes;
    int32_t node_count;
    int32_t successor_id[13];
    float successor_cost[12];
    int32_t successor_layer_cost[12];
};



/* ============================================================================
 * Engine services
 * ============================================================================ */

static inline int32_t attribute_type_named(const nmo_engine_t *engine, const char *name)
{
    for (size_t t = 0; name != NULL && t < engine->attributes.types.count; t++) {
        const eng_attribute_type_t *type = &NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types)[t];
        if (type->present && type->name != NULL && strcmp(type->name, name) == 0) {
            return (int32_t)t;
        }
    }
    return -1;
}

static inline bool has_attribute(const nmo_engine_t *engine, nmo_object_id_t object, int32_t type)
{
    return type >= 0 && eng_attribute_find(engine, object, type) != NULL;
}

static inline int32_t attribute_count(const nmo_engine_t *engine, nmo_object_id_t object)
{
    const eng_object_attributes_t *holder =
        engine != NULL && object != 0 && engine->attributes.object_cid != 0
            ? (const eng_object_attributes_t *)nmo_world_get(engine->world, object, engine->attributes.object_cid)
            : NULL;
    return holder != NULL ? (int32_t)holder->items.count : 0;
}

/* A field of a structure attribute (as its bits); false for none */
static inline bool attribute_field(nmo_engine_t *engine, nmo_object_id_t object, int32_t type, uint32_t field,
                            int32_t *out)
{
    const eng_attribute_t *attribute = eng_attribute_find(engine, object, type);
    if (attribute == NULL) {
        return false;
    }
    if (attribute->fields != NULL) {
        if (field < attribute->field_count) {
            *out = attribute->fields[field];
        }
        return true;
    }
    const eng_param_t *value = eng_attribute_read_parameter(engine, attribute);
    if (value != NULL) {
        eng_struct_field(engine, object, eng_param_value(engine, value)->data, eng_param_value(engine, value)->size, field, out);
    }
    return true;
}

static inline float bits_float(int32_t bits)
{
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static inline int32_t entity_of(nmo_engine_t *engine, nmo_object_id_t id)
{
    return eng_entity_index(engine, id);
}

static inline eng_vector_t grid_to_world(nmo_engine_t *engine, nmo_object_id_t grid, eng_vector_t local)
{
    eng_vector_t world = local;
    int32_t index = entity_of(engine, grid);
    if (index >= 0) {
        eng_entity_transform(engine, index, &world, &local, -1);
    }
    return world;
}

static inline eng_vector_t world_to_grid(nmo_engine_t *engine, nmo_object_id_t grid, eng_vector_t world)
{
    eng_vector_t local = world;
    int32_t index = entity_of(engine, grid);
    if (index >= 0) {
        eng_entity_inverse_transform(engine, index, &local, &world, -1);
    }
    return local;
}

/* CKGrid::Get2dCoordsFrom3dPos */
static inline void grid_coords(nmo_engine_t *engine, nmo_object_id_t grid, const eng_vector_t *pos, int32_t *x, int32_t *y)
{
    eng_vector_t local = world_to_grid(engine, grid, *pos);
    *x = (int32_t)local.x;
    *y = (int32_t)local.z;
}

/* CKGrid::Get3dPosFrom2dCoords: the square's centre at the grid's base */
static inline eng_vector_t grid_position(nmo_engine_t *engine, nmo_object_id_t grid, int32_t x, int32_t y)
{
    eng_vector_t local = {(float)((double)x + 0.5), 0.0f, (float)((double)y + 0.5)};
    return grid_to_world(engine, grid, local);
}

static inline int32_t grid_width(nmo_engine_t *engine, nmo_object_id_t id)
{
    const eng_grid_t *grid = eng_grid(engine, id);
    return grid != NULL ? grid->width : 0;
}

static inline int32_t grid_length(nmo_engine_t *engine, nmo_object_id_t id)
{
    const eng_grid_t *grid = eng_grid(engine, id);
    return grid != NULL ? grid->length : 0;
}

static inline eng_layer_t *grid_layer(nmo_engine_t *engine, nmo_object_id_t id, int32_t type)
{
    eng_grid_t *grid = eng_grid(engine, id);
    return grid != NULL ? eng_grid_layer(engine, grid, type) : NULL;
}

/* CKLayer::GetValue of the grid's layer of that type; false when the grid has none */
static inline bool layer_value(nmo_engine_t *engine, nmo_object_id_t id, int32_t type, int32_t x, int32_t y, int32_t *out)
{
    eng_grid_t *grid = eng_grid(engine, id);
    eng_layer_t *layer = grid != NULL ? eng_grid_layer(engine, grid, type) : NULL;
    if (layer == NULL) {
        return false;
    }
    *out = eng_layer_value(grid, layer, x, y);
    return true;
}

static inline float magnitude(eng_vector_t v)
{
    return sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
}

static inline eng_vector_t sub3(eng_vector_t a, eng_vector_t b)
{
    return (eng_vector_t){a.x - b.x, a.y - b.y, a.z - b.z};
}

static inline eng_vector_t add3(eng_vector_t a, eng_vector_t b)
{
    return (eng_vector_t){a.x + b.x, a.y + b.y, a.z + b.z};
}

static inline eng_vector_t scale3(eng_vector_t a, float s)
{
    return (eng_vector_t){a.x * s, a.y * s, a.z * s};
}

static inline float dot3(eng_vector_t a, eng_vector_t b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}


extern const float eng_gp_successor_index_cost[12];
extern const float eng_gp_successor_index_cost2[6];
bool eng_gp_indoor_push(gp_t *gp, nmo_array_t *link, gp_linker_t *neighbor, float cost, int32_t layer_cost, int32_t max_layer_cost);
sub_path_t *eng_gp_sub_path_new(nmo_allocator_t *storage, nmo_object_id_t grid, float cost);
void eng_gp_sub_path_free(sub_path_t *sub);
bool eng_gp_sub_push_back(sub_path_t *sub, int32_t value);
bool eng_gp_sub_push_front(sub_path_t *sub, int32_t value);
int32_t eng_gp_sub_case(const sub_path_t *sub, int32_t index);
void eng_gp_path_clear(gp_path_t *path);
bool eng_gp_path_add_back(gp_path_t *path, sub_path_t *sub);
bool eng_gp_path_add_front(gp_path_t *path, sub_path_t *sub);
sub_path_t *eng_gp_path_sub(const gp_path_t *path, int32_t index);
void eng_gp_path_copy_and_erase(gp_path_t *to, gp_path_t *from);
void eng_gp_path_inverse(gp_path_t *path);
bool eng_gp_open_push(open_list_t *list, void *item);
void eng_gp_open_update(open_list_t *list);
void *eng_gp_open_pop(open_list_t *list);
void eng_gp_linker_clear_connected(gp_linker_t *linker);
void eng_gp_linker_clear_dyn(gp_linker_t *linker, size_t contexts);
grid_info_t *eng_gp_info_of(gp_t *gp, nmo_object_id_t grid);
int32_t *eng_gp_index_of(id_index_t *items, size_t count, int32_t key);
void eng_gp_index_remove(id_index_t *items, size_t *count, int32_t key);
int32_t eng_gp_queue_pop_front(int32_t *items, size_t *count);
void eng_gp_path_free(gp_path_t *path);
void eng_gp_reset_grid_contexts(gp_t *gp, int32_t context, int32_t count);
void eng_gp_reset_linker_contexts(gp_t *gp, int32_t context);
int32_t eng_gp_layer_index_of(const gp_t *gp, int32_t layer);
bool eng_gp_unregister_problem(gp_t *gp, nmo_object_id_t target, bool give_to_follower);
int eng_gp_st_finish(gp_t *gp, path_problem_t *p, int32_t context);
int eng_gp_st_get_start_end(gp_t *gp, path_problem_t *p, int32_t context);
void eng_gp_manage_path_finding(gp_t *gp);
void eng_gp_path_to_array(nmo_engine_t *engine, const gp_path_t *path, nmo_object_id_t array);
void eng_gp_path_to_curve(nmo_engine_t *engine, const gp_path_t *path, nmo_object_id_t curve);
follow_problem_t *eng_gp_follow_of(gp_t *gp, int32_t path_id);
bool eng_gp_register_follow(gp_t *gp, nmo_engine_t *engine, int32_t node, nmo_object_id_t target, int32_t path_id, const nmo_engine_grid_follow_settings_t *s, nmo_engine_grid_follow_event_fn on_event, int32_t attribute);
bool eng_gp_unregister_follow(gp_t *gp, nmo_engine_t *engine, int32_t path_id);
void eng_gp_manage_path_follow(gp_t *gp, nmo_engine_t *engine);
void eng_gp_forget_destroyed(gp_t *gp, nmo_engine_t *engine);

#endif /* ENG_MOTION_GRID_PATH_INTERNAL_H */

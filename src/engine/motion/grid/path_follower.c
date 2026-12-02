/** @file path_follower.c Grid path follower state machine and obstacle avoidance. */

#include "path_internal.h"

/* ============================================================================
 * The follower
 * ============================================================================ */

static nmo_object_id_t charac_of(nmo_engine_t *engine, nmo_object_id_t character)
{
    nmo_object_id_t floor = eng_character_floor_reference(engine, character);
    if (floor == 0) {
        floor = nmo_engine_character_root(engine, character);
    }
    return floor != 0 ? floor : character;
}

static eng_vector_t world_position(nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t index = entity_of(engine, id);
    return index >= 0 ? eng_entity_position(engine, index, -1) : (eng_vector_t){0.0f, 0.0f, 0.0f};
}

static void send_joy(nmo_engine_t *engine, follow_problem_t *f, int which)
{
    static const char *const names[4] = {"Joy_Up", "Joy_Down", "Joy_Left", "Joy_Right"};
    eng_message_t message;
    memset(&message, 0, sizeof(message));
    message.type = eng_message_type_add(engine, names[which]);
    message.sending = ENG_MESSAGE_SINGLE;
    message.sender = f->target;
    message.recipient = f->target;
    message.sent_by = -1;
    if (message.type >= 0) {
        eng_send(engine, &message);
    }
}

static void follow_output(nmo_engine_t *engine, follow_problem_t *f, int pos)
{
    nmo_engine_block_t handle = {engine, f->node};
    if (pos >= 0 && pos < nmo_engine_block_output_count(&handle)) {
        nmo_engine_block_activate_output(&handle, pos, true);
    }
}

static void follow_output_object(nmo_engine_t *engine, follow_problem_t *f, int pos, nmo_object_id_t object)
{
    nmo_engine_block_t handle = {engine, f->node};
    if (pos >= 0) {
        nmo_engine_block_set_output_value(&handle, pos, &object, sizeof(object));
    }
}

static float follow_time(nmo_engine_t *engine, double since)
{
    return (float)(engine->time - since);
}

static void align1(gp_t *gp, follow_problem_t *f);
static void fs_compute_dir(gp_t *gp, follow_problem_t *f);
static void fs_turn_and_up(gp_t *gp, follow_problem_t *f);

/* The grid of the sub-path, and what is measured on it */
static void follow_take_grid(nmo_engine_t *engine, follow_problem_t *f)
{
    f->total_point = (int32_t)f->sub->cases.count;
    f->grid = f->sub->grid;
    f->layer_type = f->path.obstacle_layer;
    int32_t index = entity_of(engine, f->grid);
    f->grid_scale = index >= 0 ? eng_entity_scale(engine, index, true) : (eng_vector_t){1.0f, 1.0f, 1.0f};
    f->grid_scale.y = 0.0f;
    f->radius_cgrid = f->radius_collision / f->grid_scale.x;
    f->min_distance = magnitude(f->grid_scale) * f->min_distance_factor;
    f->w = grid_width(engine, f->grid);
    f->l = grid_length(engine, f->grid);
}

static void fuzz(nmo_engine_t *engine, follow_problem_t *f)
{
    if (f->fuzzyness != 0.0f) {
        f->next_point = world_to_grid(engine, f->grid, f->next_point);
        f->next_point.x += (float)eng_random_u15(engine) * f->fuzzyness - f->fuzzyness2;
        f->next_point.z += (float)eng_random_u15(engine) * f->fuzzyness - f->fuzzyness2;
        f->next_point = grid_to_world(engine, f->grid, f->next_point);
    }
}

static void real_dir_from_points(follow_problem_t *f)
{
    f->next_point.y = 0.0f;
    f->real_dir = sub3(f->next_point, f->next_point_fuzzy);
    f->distance_to_point = magnitude(f->real_dir);
    f->real_dir.y = 0.0f;
    eng_vector_normalize(&f->real_dir);
}

/* PointAndDir2: towards the second square, from where it stands */
static void point_and_dir2(nmo_engine_t *engine, follow_problem_t *f)
{
    div_t dt = div(eng_gp_sub_case(f->sub, 1), f->w);
    f->next_y = dt.quot;
    f->next_x = dt.rem;
    f->next_point = grid_position(engine, f->grid, f->next_x, f->next_y);
    fuzz(engine, f);
    f->next_point.y = 0.0f;
    f->next_point_fuzzy = f->position;
    real_dir_from_points(f);
}

/* PointAndDir: towards the next square (the goal itself for the last) */
static void point_and_dir(nmo_engine_t *engine, follow_problem_t *f)
{
    f->next_point_fuzzy = f->next_point;
    if (f->num_sub_path == 0 && f->num_point == f->total_point - 1) {
        eng_vector_t last = world_to_grid(engine, f->grid, f->path.last_point);
        last.y = 0.0f;
        f->next_point = grid_to_world(engine, f->grid, last);
    } else {
        div_t dt = div(eng_gp_sub_case(f->sub, f->num_point), f->w);
        f->next_y = dt.quot;
        f->next_x = dt.rem;
        f->next_point = grid_position(engine, f->grid, f->next_x, f->next_y);
    }
    fuzz(engine, f);
    real_dir_from_points(f);
}

/* FirstOrient: from the path's first sub-path (after `first`) */
static void first_orient(nmo_engine_t *engine, follow_problem_t *f, int32_t first)
{
    f->num_sub_path = (int32_t)f->path.subs.count - 1 - first;
    f->sub = eng_gp_path_sub(&f->path, f->num_sub_path);
    if (f->num_sub_path != 0) {
        f->next_sub = eng_gp_path_sub(&f->path, f->num_sub_path - 1);
    }
    follow_take_grid(engine, f);
    f->charac = charac_of(engine, f->target);
    f->real_position = world_position(engine, f->charac);
    f->position = f->real_position;
    f->position.y = 0.0f;
    f->old_position = f->position;
    f->pos_to_move_from = f->position;
    f->num_point = 1;
    point_and_dir2(engine, f);
}

static void fs_enter_tele(gp_t *gp, follow_problem_t *f);
static void fs_travel_tele(gp_t *gp, follow_problem_t *f);
static void fs_exit_tele(gp_t *gp, follow_problem_t *f);

static void fs_enter_tele(gp_t *gp, follow_problem_t *f)
{
    (void)gp;
    nmo_engine_t *engine = gp->engine;
    if (f->next_sub->linker_start->occupy) {
        f->time_tele = engine->time;
    }
    if (follow_time(engine, f->time_tele) < f->enter_tele_time) {
        return;
    }
    f->state = FS_TRAVELTELE;
    f->function = fs_travel_tele;
    eng_show(engine, f->target, 2); /* CKHIERARCHICALHIDE */
    f->invisible = true;
    f->time_tele = engine->time;
    follow_output(engine, f, f->ports.traveling_teleporter);
    f->next_sub->linker_start->occupy = true;
}

static void fs_travel_tele(gp_t *gp, follow_problem_t *f)
{
    (void)gp;
    nmo_engine_t *engine = gp->engine;
    if (follow_time(engine, f->time_tele) < f->travel_tele_time) {
        return;
    }
    f->state = FS_EXITTELE;
    f->function = fs_exit_tele;
    int32_t index = entity_of(engine, f->target);
    if (index >= 0) {
        eng_entity_set_position(engine, index, &f->position, -1, false);
    }
    f->real_position = f->position;
    eng_show(engine, f->target, 1);
    f->invisible = false;
    f->time_tele = engine->time;
    follow_output(engine, f, f->ports.exiting_teleporter);
}

static void fs_exit_tele(gp_t *gp, follow_problem_t *f)
{
    (void)gp;
    nmo_engine_t *engine = gp->engine;
    if (follow_time(engine, f->time_tele) < f->exit_tele_time) {
        return;
    }
    f->next_sub->linker_start->occupy = false;
    f->state = FS_ON;
    f->function = fs_compute_dir;
    point_and_dir2(engine, f);
}

/* ComputeDir: the next square once near enough to this one, and the way to go */
static void fs_compute_dir(gp_t *gp, follow_problem_t *f)
{
    (void)gp;
    nmo_engine_t *engine = gp->engine;
    f->charac = charac_of(engine, f->target);
    f->real_position = world_position(engine, f->charac);
    f->position = f->real_position;
    f->position.y = 0.0f;
    int32_t grid_entity = entity_of(engine, f->grid);
    if (grid_entity >= 0 && (eng_entity_at(engine, grid_entity)->moveable_flags & VX_MOVEABLE_HASMOVED) != 0) {
        point_and_dir(engine, f);
    }
    f->distance = magnitude(sub3(f->next_point, f->position));
    if (f->distance < f->min_distance) {
        f->old_type_case = f->sub->linker_start != NULL ? f->sub->linker_start->type : TC_NORMAL;
        ++f->num_point;
        if (f->num_point == f->total_point) {
            if (--f->num_sub_path < 0 || f->old_type_case == TC_TELE2) {
                if (f->pingpong) {
                    eng_gp_path_inverse(&f->path);
                    first_orient(engine, f, f->old_type_case == TC_TELE2 ? ++f->num_sub_path : 0);
                    return;
                }
                f->state = FS_FINISH;
                return;
            }
            f->sub = eng_gp_path_sub(&f->path, f->num_sub_path);
            if (f->num_sub_path != 0) {
                f->next_sub = eng_gp_path_sub(&f->path, f->num_sub_path - 1);
            }
            follow_take_grid(engine, f);
            if (f->old_type_case != TC_DOOR) {
                f->num_point = 1;
                div_t dt = div(eng_gp_sub_case(f->sub, 0), f->w);
                f->next_y = dt.quot;
                f->next_x = dt.rem;
                f->position = grid_position(engine, f->grid, f->next_x, f->next_y);
                f->time_tele = engine->time;
                f->state = FS_ENTERTELE;
                f->function = fs_enter_tele;
                follow_output(engine, f, f->ports.entering_teleporter);
                fs_enter_tele(gp, f);
                return;
            }
            f->num_point = 0;
        }
        point_and_dir(engine, f);
    }
    eng_vector_t vector = sub3(f->position, f->next_point_fuzzy);
    eng_vector_t point = add3(f->next_point_fuzzy, scale3(f->real_dir, dot3(vector, f->real_dir) + f->grid_scale.x));
    point.y = 0.0f;
    if (magnitude(sub3(f->next_point_fuzzy, point)) < f->distance_to_point) {
        f->dir = sub3(point, f->position);
    } else {
        f->dir = sub3(f->next_point, f->position);
    }
    f->dir.y = 0.0f;
    eng_vector_normalize(&f->dir);
}

static void translate_target(nmo_engine_t *engine, follow_problem_t *f, eng_vector_t t, nmo_object_id_t ref)
{
    int32_t index = entity_of(engine, f->target);
    int32_t ref_index = ref != 0 ? entity_of(engine, ref) : -1;
    if (index >= 0) {
        eng_entity_translate(engine, index, &t, ref_index, false);
    }
}

/* RejectByObstacle: out of the nearest wall (or linker) square it overlaps */
static void reject_by_obstacle(gp_t *gp, follow_problem_t *f)
{
    nmo_engine_t *engine = gp->engine;
    if (f->num_point == 0) {
        return;
    }
    float dist = 999999999.0f;
    int32_t si = -1, sj = 0;
    eng_vector_t pos = world_to_grid(engine, f->grid, f->real_position);
    float min_x = pos.x - f->radius_cgrid - 1.0f, min_z = pos.z - f->radius_cgrid - 1.0f;
    float max_x = pos.x + f->radius_cgrid + 1.0f, max_z = pos.z + f->radius_cgrid + 1.0f;
    if (min_x < 0.0f) {
        min_x = 0.0f;
    }
    if (max_x >= (float)f->w) {
        max_x = (float)f->w - 1.0f;
    }
    if (min_z < 0.0f) {
        min_z = 0.0f;
    }
    if (max_z >= (float)f->l) {
        max_z = (float)f->l - 1.0f;
    }
    for (int32_t i = (int32_t)min_x; i <= (int32_t)max_x; ++i) {
        for (int32_t j = (int32_t)min_z; j <= (int32_t)max_z; ++j) {
            int32_t value = 0;
            layer_value(engine, f->grid, f->layer_type, i, j, &value);
            eng_vector_t centre = {(float)i + 0.5f, 0.0f, (float)j + 0.5f};
            float d2;
            if (value > f->path.obstacle_threshold) {
                if ((d2 = magnitude(sub3(pos, centre))) < dist) {
                    si = i;
                    sj = j;
                    dist = d2;
                }
            } else if (f->linker_obs) {
                int32_t index = j * f->w + i;
                gp_linker_t *linker = index >= 0 && index < gp->node_count && f->sub->num_grid >= 0
                                          ? gp->nodes[index].linker_obs[f->sub->num_grid]
                                          : NULL;
                if (linker != NULL && linker->type != TC_DOOR &&
                    !(index == eng_gp_sub_case(f->sub, 0) || index == eng_gp_sub_case(f->sub, f->total_point - 1)) &&
                    (d2 = magnitude(sub3(pos, centre))) < dist) {
                    si = i;
                    sj = j;
                    dist = d2;
                }
            }
        }
    }
    if (si == -1) {
        return;
    }
    eng_vector_t trans = {0.0f, 0.0f, 0.0f};
    eng_vector_t vector = sub3(pos, (eng_vector_t){(float)si + 0.5f, 0.0f, (float)sj + 0.5f});
    eng_vector_normalize(&vector);
    float y;
    if (vector.x != 0.0f) {
        float slope = vector.z / vector.x;
        float q = (float)sj + 0.5f - slope * ((float)si + 0.5f);
        y = vector.x > 0.0f ? slope * ((float)si + 1.0f) + q : slope * (float)si + q;
    } else {
        y = (float)sj + 2.0f;
    }
    if (y > (float)(sj + 1) || y < (float)sj) {
        if (vector.z > 0.0f) {
            trans.z = pos.z - (float)(sj + 1);
            if (trans.z >= f->radius_cgrid) {
                return;
            }
            trans.z = f->radius_cgrid - trans.z;
        } else {
            trans.z = (float)sj - pos.z;
            if (trans.z >= f->radius_cgrid) {
                return;
            }
            trans.z = -f->radius_cgrid + trans.z;
        }
    } else {
        if (vector.x > 0.0f) {
            trans.x = pos.x - (float)(si + 1);
            if (trans.x >= f->radius_cgrid) {
                return;
            }
            trans.x = f->radius_cgrid - trans.x;
        } else {
            trans.x = (float)si - pos.x;
            if (trans.x >= f->radius_cgrid) {
                return;
            }
            trans.x = -f->radius_cgrid + trans.x;
        }
    }
    translate_target(engine, f, trans, f->grid);
}

/* ScanRadius (followers): the last follower of the same grid in collision, and in avoid range */
static bool scan_followers(gp_t *gp, follow_problem_t *f, follow_problem_t **collision, follow_problem_t **avoid)
{
    *collision = NULL;
    *avoid = NULL;
    if (f->collision_filter == 0) {
        return false;
    }
    for (size_t i = 0; i < gp->follows.count; ++i) {
        follow_problem_t *other = NMO_ARRAY_DATA(follow_problem_t *, &gp->follows)[i];
        if (other->grid != f->grid || other->target == f->target || (other->collision_filter & f->collision_filter) == 0) {
            continue;
        }
        float distance = magnitude(sub3(other->position, f->position));
        if (distance <= f->radius_collision + other->radius_collision) {
            *collision = other;
        }
        if (distance <= f->radius_avoid + other->radius_collision) {
            *avoid = other;
        }
        if (*collision != NULL && *avoid != NULL) {
            return true;
        }
    }
    return false;
}

/* ScanRadius (entities): the Path Finding Obstacle entities of the scene in range */
static bool scan_entities(nmo_engine_t *engine, follow_problem_t *f, int32_t attribute, nmo_object_id_t *collision,
                          nmo_object_id_t *avoid, float *radius)
{
    *collision = 0;
    *avoid = 0;
    if (f->collision_filter == 0) {
        return false;
    }
    eng_attr_iter_t it = eng_attr_iter_init(engine);
    for (const eng_attribute_t *value; attribute >= 0 && (value = eng_attr_iter_next(&it)) != NULL;) {
        nmo_object_id_t entity = value->object;
        if (value->type != attribute || entity == f->target || !eng_in_scene(engine, entity)) {
            continue;
        }
        int32_t filter = 0, radius_bits = 0;
        attribute_field(engine, entity, attribute, 0, &filter);
        if ((filter & f->collision_filter) == 0) {
            continue;
        }
        attribute_field(engine, entity, attribute, 1, &radius_bits);
        *radius = bits_float(radius_bits);
        eng_vector_t pos = world_position(engine, entity);
        pos.y = 0.0f;
        float distance = magnitude(sub3(pos, f->position));
        if (distance <= f->radius_collision + *radius) {
            *collision = entity;
        }
        if (distance <= f->radius_avoid + *radius) {
            *avoid = entity;
        }
        if (*collision != 0 && *avoid != 0) {
            return true;
        }
    }
    return false;
}

/* AnalyseTarget: where the other is, which way it goes and whether it is faster */
static void analyse_target(follow_problem_t *f, follow_problem_t *other, int32_t *pos, int32_t *dir, int32_t *speed)
{
    eng_vector_t perp = {f->dir1.z, 0.0f, -f->dir1.x};
    f->dir_fp = sub3(other->position, f->position);
    f->dir_fp.y = 0.0f;
    eng_vector_normalize(&f->dir_fp);
    eng_vector_t perp_fp = {-f->dir_fp.z, 0.0f, f->dir_fp.x};
    float angle_p1 = dot3(f->dir1, f->dir_fp);
    float angle_p2 = dot3(perp_fp, other->dir1);
    float angle_d1 = dot3(f->dir1, other->dir1);
    float angle_d2 = dot3(perp, other->dir1);
    *pos = angle_p2 < 0.0f ? 0 : 1;
    if (angle_p1 < -0.707) {
        *pos += 6;
    } else if (angle_p1 < 0.0f) {
        *pos += 4;
    } else if (angle_p1 < 0.707) {
        *pos += 2;
    }
    *dir = angle_d2 > 0.0f ? 0 : 1;
    if (angle_d1 < -0.707) {
        *dir += 6;
    } else if (angle_d1 < 0.0f) {
        *dir += 4;
    } else if (angle_d1 < 0.707) {
        *dir += 2;
    }
    float speed1 = magnitude(sub3(f->position, f->old_position));
    float speed2 = magnitude(sub3(other->position, other->old_position));
    if (fabsf(speed1 - speed2) < 0.001) {
        *speed = 0;
    } else {
        *speed = speed2 > speed1 ? 1 : -1;
    }
}

static void reject_by(nmo_engine_t *engine, follow_problem_t *f, eng_vector_t other_position, float other_radius)
{
    eng_vector_t correct = sub3(f->position, other_position);
    correct.y = 0.0f;
    float factor = f->radius_collision + other_radius - magnitude(correct);
    eng_vector_normalize(&correct);
    translate_target(engine, f, scale3(correct, factor), 0);
}

/* DetectBlocked: timeout once it stayed within Blocked Distance for Max Blocked Time */
static void detect_blocked(nmo_engine_t *engine, follow_problem_t *f)
{
    if (magnitude(sub3(f->position, f->pos_to_move_from)) > f->distance_blocked) {
        f->pos_to_move_from = f->position;
        f->time_blocked = engine->time;
    } else if (follow_time(engine, f->time_blocked) >= f->max_blocked_time) {
        f->state = FS_TIMEOUT;
        f->pos_to_move_from = f->position;
    }
}

static void fs_turn_and_up2(gp_t *gp, follow_problem_t *f);

/* CorrectDirection: out of the others and the walls, round the ones ahead */
static void correct_direction(gp_t *gp, follow_problem_t *f, int32_t obstacle_attribute)
{
    nmo_engine_t *engine = gp->engine;
    if (f->state != FS_ON && f->state != FS_SLOW) {
        return;
    }
    f->move = fs_turn_and_up;
    f->state = FS_ON;
    follow_problem_t *fp_collision = NULL, *fp_avoid = NULL;
    nmo_object_id_t ent_collision = 0, ent_avoid = 0;
    float ent_radius = 0.0f;
    if (!scan_followers(gp, f, &fp_collision, &fp_avoid)) {
        scan_entities(engine, f, obstacle_attribute, &ent_collision, &ent_avoid, &ent_radius);
    }
    if (fp_collision != NULL) {
        reject_by(engine, f, fp_collision->position, fp_collision->radius_collision);
        follow_output(engine, f, f->ports.collision);
        follow_output_object(engine, f, f->ports.collision_entity, fp_collision->target);
    } else if (ent_collision != 0) {
        eng_vector_t pos = world_position(engine, ent_collision);
        pos.y = 0.0f;
        reject_by(engine, f, pos, ent_radius);
        follow_output(engine, f, f->ports.collision);
        follow_output_object(engine, f, f->ports.collision_entity, ent_collision);
    }
    if (fp_avoid != NULL) {
        int32_t pos, dir, speed;
        analyse_target(f, fp_avoid, &pos, &dir, &speed);
        if (pos <= 3 && dir > 2) { /* AvoidTarget */
            f->dir = (pos & 1) ? f->dir2 : scale3(f->dir2, -1.0f);
            f->test_turn_angle_count = 10;
            f->move = fs_turn_and_up2;
        }
        follow_output(engine, f, f->ports.avoidance);
        follow_output_object(engine, f, f->ports.avoidance_entity, fp_avoid->target);
    } else if (ent_avoid != 0) {
        eng_vector_t pos = world_position(engine, ent_avoid);
        pos.y = 0.0f;
        eng_vector_t to = sub3(pos, f->position);
        if (!(dot3(to, f->dir1) < 0.5f)) {
            f->dir = dot3(to, f->dir2) > 0.0f ? scale3(f->dir2, -1.0f) : f->dir2;
            f->test_turn_angle_count = 100;
            f->move = fs_turn_and_up2;
        }
        follow_output(engine, f, f->ports.avoidance);
        follow_output_object(engine, f, f->ports.avoidance_entity, ent_avoid);
    }
    reject_by_obstacle(gp, f);
    detect_blocked(engine, f);
}

/* AlignOnPath1..6: the character's forward (dir1) and side (dir2) by the Character Direction,
   from its GetOrientation (dir, up, right) */
static void orientation(nmo_engine_t *engine, follow_problem_t *f, int direction)
{
    eng_vector_t d = {0.0f, 0.0f, 0.0f}, u = {0.0f, 0.0f, 0.0f}, r = {0.0f, 0.0f, 0.0f};
    int32_t index = entity_of(engine, f->target);
    if (index >= 0) {
        eng_entity_orientation(engine, index, &d, &u, &r, -1);
    }
    switch (direction) {
    case 1:
        f->dir2 = scale3(d, -1.0f);
        f->dir1 = r;
        break;
    case 2:
        f->dir2 = d;
        f->dir1 = scale3(r, -1.0f);
        break;
    case 3:
        f->dir1 = u;
        f->dir2 = r;
        break;
    case 4:
        f->dir1 = scale3(u, -1.0f);
        f->dir2 = scale3(r, -1.0f);
        break;
    case 5:
        f->dir1 = d;
        f->dir2 = r;
        break;
    default:
        f->dir1 = scale3(d, -1.0f);
        f->dir2 = scale3(r, -1.0f);
        break;
    }
}

#define ALIGN_FN(n)                                                                                 \
    static void align##n(gp_t *gp, follow_problem_t *f)                                             \
    {                                                                                               \
        (void)gp;                                                                                   \
        orientation(gp->engine, f, n);                                          \
    }
ALIGN_FN(1)
ALIGN_FN(2)
ALIGN_FN(3)
ALIGN_FN(4)
ALIGN_FN(5)
ALIGN_FN(6)

static void fs_turn_and_up(gp_t *gp, follow_problem_t *f)
{
    nmo_engine_t *engine = gp->engine;
    f->old_position = f->position;
    if (f->state != FS_ON) {
        return;
    }
    f->align(gp, f);
    float angle1 = dot3(f->dir1, f->dir), angle2 = dot3(f->dir2, f->dir);
    if (angle1 < 0.9f) {
        send_joy(engine, f, angle2 < 0.0f ? 2 : 3);
    }
    if (f->test_turn_angle_count != 0 || angle1 > f->limit_angle_cos) {
        send_joy(engine, f, 0);
    }
    if (f->test_turn_angle_count != 0) {
        --f->test_turn_angle_count;
    }
}

static void fs_turn_and_up2(gp_t *gp, follow_problem_t *f)
{
    nmo_engine_t *engine = gp->engine;
    f->old_position = f->position;
    if (f->state != FS_ON) {
        return;
    }
    f->align(gp, f);
    float angle1 = dot3(f->dir1, f->dir), angle2 = dot3(f->dir2, f->dir);
    if (angle1 < 0.99f) {
        send_joy(engine, f, angle2 < 0.0f ? 2 : 3);
    }
    send_joy(engine, f, 0);
}

/* FollowProblem::Set */
static void follow_set(nmo_engine_t *engine, follow_problem_t *f, int32_t node,
    nmo_object_id_t target, int32_t path_id, const nmo_engine_grid_follow_settings_t *s,
    const nmo_engine_grid_follow_ports_t *ports, gp_path_t *path, int32_t attribute)
{
    f->node = node;
    f->ports = *ports;
    f->target = target;
    eng_gp_path_copy_and_erase(&f->path, path);
    f->path_id = path_id;
    f->min_distance_factor = s->min_distance_factor > 1.0f   ? 1.0f
                             : s->min_distance_factor < 0.0f ? 0.0001f
                                                             : s->min_distance_factor;
    f->limit_angle_cos = fabsf(cosf(s->limit_angle));
    f->fuzzyness = fabsf(s->fuzziness);
    if (f->fuzzyness > 1.0f) {
        f->fuzzyness = 1.0f;
    }
    f->fuzzyness2 = 0.5f * f->fuzzyness;
    f->fuzzyness /= RAND_MAX_MSVC;
    f->pingpong = s->pingpong;
    f->max_blocked_time = s->max_blocked_ms >= 0.0f ? s->max_blocked_ms : 0.0f;
    f->distance_blocked = fabsf(s->distance_blocked);
    int32_t filter = 0, radius = 0, avoid = 0;
    if (attribute >= 0 && eng_attribute_find(engine, f->target, attribute) != NULL) {
        attribute_field(engine, f->target, attribute, 0, &filter);
        attribute_field(engine, f->target, attribute, 1, &radius);
        attribute_field(engine, f->target, attribute, 2, &avoid);
        f->collision_filter = filter;
        f->radius_collision = bits_float(radius);
        f->radius_avoid = bits_float(avoid);
    } else {
        f->collision_filter = 0;
        f->radius_collision = 1.0f;
        f->radius_avoid = 1.0f;
    }
    f->enter_tele_time = s->teleporter_enter_ms >= 0.0f ? s->teleporter_enter_ms : 0.0f;
    f->travel_tele_time = s->teleporter_travel_ms != 0.0f ? s->teleporter_travel_ms : 0.0f;
    f->exit_tele_time = s->teleporter_exit_ms != 0.0f ? s->teleporter_exit_ms : 0.0f;
    f->state = FS_ON;
    f->function = fs_compute_dir;
    f->test_turn_angle_count = 0;
    f->linker_obs = path->linker_obs;
    static const follow_fn aligns[6] = {align1, align2, align3, align4, align5, align6};
    if (s->direction >= 1 && s->direction <= 6) {
        f->align = aligns[s->direction - 1];
    }
    f->time_blocked = engine->time;
}

/* FollowProblem::Reset */
static void follow_reset(nmo_engine_t *engine, follow_problem_t *f)
{
    f->state = FS_FINISH;
    f->function = fs_compute_dir;
    eng_gp_path_clear(&f->path);
    if (f->invisible) {
        f->invisible = false;
        eng_show(engine, f->target, 1);
    }
}

follow_problem_t *eng_gp_follow_of(gp_t *gp, int32_t path_id)
{
    int32_t *context = eng_gp_index_of(gp->follow_contexts.data, gp->follow_contexts.count, path_id);
    return context != NULL ? NMO_ARRAY_DATA(follow_problem_t *, &gp->follows)[*context] : NULL;
}

/* RegisterFollowProblem: the path kept under its ID, followed */
bool eng_gp_register_follow(gp_t *gp, nmo_engine_t *engine, int32_t node, nmo_object_id_t target, int32_t path_id,
    const nmo_engine_grid_follow_settings_t *s, const nmo_engine_grid_follow_ports_t *ports, int32_t attribute)
{
    size_t at = 0;
    while (at < gp->paths.count && NMO_ARRAY_DATA(path_entry_t, &gp->paths)[at].id != path_id) {
        at++;
    }
    if (at == gp->paths.count) {
        return false;
    }
    gp_path_t *path = NMO_ARRAY_DATA(path_entry_t, &gp->paths)[at].path;
    bool has_route = path->subs.count != 0;
    int32_t context = 0;
    if (has_route) {
        if (eng_gp_index_of(gp->follow_contexts.data, gp->follow_contexts.count, path_id) != NULL ||
            !NMO_ARRAY_RESERVE(id_index_t, &gp->follow_contexts, gp->follow_contexts.count + 1u, engine->world_allocator)) return false;
        if (gp->free_follows.count > 0) {
            context = eng_gp_queue_pop_front(gp->free_follows.data, &gp->free_follows.count);
        } else {
            if (!NMO_ARRAY_RESERVE(int32_t, &gp->free_follows, gp->follows.count + 1u, engine->world_allocator) ||
                !NMO_ARRAY_RESERVE(follow_problem_t *, &gp->follows, gp->follows.count + 1u, engine->world_allocator)) return false;
            follow_problem_t *f = eng_storage_calloc(gp->storage, 1, sizeof(*f));
            if (f == NULL) return false;
            context = gp->max_follow++;
            f->move = fs_turn_and_up;
            f->align = align1;
            NMO_ARRAY_DATA(follow_problem_t *, &gp->follows)[gp->follows.count++] = f;
        }
    }
    memmove(&NMO_ARRAY_DATA(path_entry_t, &gp->paths)[at], &NMO_ARRAY_DATA(path_entry_t, &gp->paths)[at + 1u], (gp->paths.count - at - 1u) * sizeof(path_entry_t));
    gp->paths.count--;
    if (!has_route) {
        eng_gp_path_free(path);
        return false;
    }
    ++gp->num_follow;
    follow_problem_t *f = NMO_ARRAY_DATA(follow_problem_t *, &gp->follows)[context];
    follow_set(engine, f, node, target, path_id, s, ports, path, attribute);
    eng_gp_path_free(path);
    first_orient(engine, f, 0);
    NMO_ARRAY_DATA(id_index_t, &gp->follow_contexts)[gp->follow_contexts.count++] = (id_index_t){path_id, context};
    return true;
}

bool eng_gp_unregister_follow(gp_t *gp, nmo_engine_t *engine, int32_t path_id)
{
    int32_t *found = eng_gp_index_of(gp->follow_contexts.data, gp->follow_contexts.count, path_id);
    if (found == NULL) {
        return false;
    }
    int32_t context = *found;
    eng_gp_index_remove(gp->follow_contexts.data, &gp->follow_contexts.count, path_id);
    follow_reset(engine, NMO_ARRAY_DATA(follow_problem_t *, &gp->follows)[context]);
    NMO_ARRAY_DATA(int32_t, &gp->free_follows)[gp->free_follows.count++] = context;
    --gp->num_follow;
    return true;
}

/* ManagePathFollow: every follower's direction, then the corrections, then the moves */
void eng_gp_manage_path_follow(gp_t *gp, nmo_engine_t *engine)
{
    int32_t attribute = attribute_type_named(engine, "Path Finding Obstacle");
    for (int pass = 0; pass < 3; pass++) {
        int32_t left = gp->num_follow;
        for (int32_t i = 0; i < gp->max_follow && i < (int32_t)gp->follows.count; ++i) {
            if (left == 0) {
                break;
            }
            follow_problem_t *f = NMO_ARRAY_DATA(follow_problem_t *, &gp->follows)[i];
            if (f->state == FS_FINISH) {
                continue;
            }
            --left;
            if (pass == 0) {
                if (f->state != FS_OFF) {
                    f->function(gp, f);
                }
            } else if (pass == 1) {
                correct_direction(gp, f, attribute);
            } else {
                f->move(gp, f);
            }
        }
    }
}

/* SequenceToBeDeleted: the problems of objects gone end */
void eng_gp_forget_destroyed(gp_t *gp, nmo_engine_t *engine)
{
    for (size_t i = 0; gp->target_contexts.count > 0 && i < gp->problems.count; ++i) {
        path_problem_t *p = NMO_ARRAY_DATA(path_problem_t *, &gp->problems)[i];
        if (p->target == 0 || p->function == eng_gp_st_finish) {
            continue;
        }
        if (!nmo_world_has(engine->world, p->target) ||
            (p->grid_start != 0 && !nmo_world_has(engine->world, p->grid_start)) ||
            (p->grid_end != 0 && !nmo_world_has(engine->world, p->grid_end)) ||
            (p->grid_search != 0 && !nmo_world_has(engine->world, p->grid_search))) {
            eng_gp_unregister_problem(gp, p->target, false);
            p->function = eng_gp_st_finish;
        }
    }
    for (size_t i = 0; i < gp->follows.count; ++i) {
        follow_problem_t *f = NMO_ARRAY_DATA(follow_problem_t *, &gp->follows)[i];
        if (f->state == FS_FINISH) {
            continue;
        }
        if (!nmo_world_has(engine->world, f->target) || !nmo_world_has(engine->world, f->charac) ||
            !nmo_world_has(engine->world, f->grid)) {
            eng_gp_unregister_follow(gp, engine, f->path_id);
        }
    }
}


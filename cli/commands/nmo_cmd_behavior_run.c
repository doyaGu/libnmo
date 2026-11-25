/**
 * @file nmo_cmd_behavior_run.c
 * @brief CLI behavior run: execute the behavior graphs of a file frame by frame
 */

#include "nmo_cmd_behavior.h"
#include "nmo_cmd_behavior_internal.h"

#include "../nmo_cmd_ctx.h"
#include "../nmo_cli_record.h"
#include "../nmo_opt.h"
#include "../nmo_run_host.h"
#include "nmo_cmd_behavior_run_lua.h"
#include "nmo_cmd_behavior_run_uses.h"

#include "nmo_engine.h"
#include "bb/nmo_bb_physics.h"
#include "bb/nmo_bb_terratools.h"
#include "bb/nmo_bb_virtools.h"
#include "engine/nmo_engine_render.h"
#include "behavior/nmo_behavior_view.h"
#include "behavior/nmo_script_model.h"
#include "object/nmo_object_enum_defs.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/platform/platform.h"

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
#include <signal.h>
#include <unistd.h>
#define RUN_CONTROL_FORK 1
#endif

#ifdef NMO_HAS_PHYSICS_IVP
#include "engine/nmo_physics_ivp.h"
#endif
#ifdef NMO_HAS_VIEW
#include "engine/nmo_view.h"
#endif
#ifdef NMO_HAS_RENDER_SOFT
#include "render/nmo_render_soft.h"
#endif
#ifdef NMO_HAS_RENDER_GPU
#include "render/nmo_render_gpu.h"
#endif

/* What draws a run's frames (--renderer) */
typedef enum run_renderer {
    RUN_RENDERER_DEFAULT, /* gl3, then gl, then soft (whichever the build has), soft headless */
    RUN_RENDERER_GL,
    RUN_RENDERER_GL3,
    RUN_RENDERER_GPU,
    RUN_RENDERER_SOFT,
} run_renderer_t;

typedef struct run_args {
    uint32_t frames;
    float delta_ms;
    nmo_engine_start_mode_t start;
    nmo_object_id_t script_id;
    nmo_engine_unknown_block_t unknown;
    uint32_t max_iterations;
    uint32_t seed;
    bool trace;
    bool strict;
    const char *path; /* --path: where loaded files are found, besides the file's folder */
    const char *write; /* --write: where saved files go, and where loading looks first */
    const char *keys; /* "Space@30-35,Enter@60": keys and the frames they are down */
    const char *steer; /* "X,Z[,Y[,F]];...@FRAME[-FRAME]": points an object is steered through */
    const char *steer_objects; /* "NAME,NAME": the objects --steer may steer, first shown */
    const char *steer_log;     /* CSV file of the steered object's frames, or NULL */
    const char *physics_log;   /* CSV world matrices of movable physical bodies */
    const char *observe;       /* named entities whose final world poses are reported */
    const char *observe_arrays; /* named data arrays whose final cells are reported */
    const char *lua;            /* --lua: a script whose on_frame/on_end watch the run */
    const char *record_uses;    /* --record-uses: where to write what blocks used */
    const char *const *lua_args; /* after "--": the script's arg[1]... */
    size_t lua_arg_count;
    const char *messages; /* "Level_Finish@4000:All_Gameplay,...": messages the host sends */
    const char *registry; /* "Software\Game\Settings\Language=1;...": registry values */
    bool physics_ivp;     /* --physics ivp: simulate the physics blocks with libivp */
    bool window;          /* --window: show the frames and take the keyboard and mouse */
    bool frames_given;    /* -n given: a window closes after that many frames */
    const char *shots;    /* "menu.png@700,...": frames a window saves */
    bool mute;            /* --mute: the window plays no sound */
    bool mipmaps;         /* --mipmaps: the window mipmaps every texture */
    bool headless;        /* --headless: the --shot frames drawn in memory, without a window */
    run_renderer_t renderer; /* --renderer */
    bool quiet;           /* --quiet, or a window played until it closes: no events listed */
    bool control;         /* stdin step commands; the engine waits between commands */
    bool real_time;       /* a window with no --delta or --shot: frames take the time that passed */
} run_args_t;

/*
 * --steer: from frame `first` (to `last`), the arrow keys roll an object through the
 * points in turn, as a player would, in the camera's frame: the first shown
 * of the objects --steer-object names (a game swaps the object a player
 * rolls). A point is passed once the object comes within STEER_REACH of it
 * (STEER_STOP_REACH of one it must stop at), and, if the point has a height,
 * is at least that high there (it waits to be lifted), and, if it has a frame
 * count, after that many more frames heading for it (it keeps pushing
 * there), and, if it names an object, once that object is within a reach of
 * a place (it waits for something moving to come by); after a jump (a
 * respawn), it heads for the point after the nearest one.  A point whose
 * frame count is "rush" is run at flat out, never braking, as a jump's
 * run-up is; "precision" follows narrow beams slowly with tighter tracking.
 * One whose count is "push:N" is headed for N frames,
 * reached or not, or until the object is as high as its height, and passed
 * then (a ball rocked where it may stick till something lifts it).  Between points it follows the path without
 * stopping, slowing down only as much as the bends ahead need
 * (run_steer_heading).  When the object has not moved at all for
 * STEER_NUDGE frames with keys held, the keys are let go of for a frame,
 * as a player's finger lifts: physics puts a body at rest to sleep, and
 * only a force set anew wakes it.
 */
typedef struct run_steer {
    float *points; /* x, z, y (-INFINITY: any height), frames to hold (-1: rush;
                      -1.25: precision;
                      -1 - N: push for N frames) */
    char **waits;  /* each point's object to wait for, or NULL */
    float *wait_at; /* where it is waited for: x, z, reach */
    long count;
    uint32_t first, last;
    long next;
    long held; /* frames spent at the next point since reaching it */
    long still; /* frames the object has not moved with keys held */
    bool placed;
    float x, y, z; /* the object last frame */
    float err_ahead, err_right; /* precision-mode delta-sigma accumulators */
    unsigned last_keys; /* arrow key bitmask applied on the last steered frame */
    const char *objects; /* "NAME,NAME" */
    nmo_object_id_t *ids; /* each name's object once found, or 0 */
    float pace;           /* its speeds on the road and through bends, times this; 0: as they are */
    FILE *log;           /* frame, position, speed, next point and keys, or NULL */
} run_steer_t;

static char *run_strndup(const char *text, size_t length);

#define STEER_REACH 3.5f
#define STEER_STOP_REACH 1.5f
#define STEER_STOP_SPEED 0.03f /* a frame: slower than this at a point, it has stopped there */
#define STEER_JUMP 10.0f
#define STEER_LOOKAHEAD 20.0f /* frames of the object's speed to allow for */
#define STEER_DEAD 0.5f
#define STEER_CARROT 6.0f /* how far along the path ahead of the object to aim */
#define STEER_PLAN 40.0f  /* how far along the path to look for bends to slow down for */
#define STEER_FAST 0.45f  /* speeds, a frame: on straight road */
#define STEER_SLOW 0.1f   /* through a right-angled bend */
#define STEER_BRAKE 0.006f /* how much speed braking takes off a frame */
#define STEER_EASE 0.02f  /* how far off the speed wanted to push or brake */
#define STEER_TRACK 1.0f  /* how hard it is pulled back onto the path, a unit off */
#define STEER_NUDGE 30    /* frames held still before the keys are let go of */
#define STEER_PRECISION -1.25f /* point action: narrow single-beam tracking */

static bool run_steer_precise(const run_steer_t *steer, long i)
{
    return steer->points[i * 4 + 3] == STEER_PRECISION;
}

/* Whether the object must stop at point i: the last (unless marked "rush"),
 * or one with a height to wait for, frames to hold or an object to wait for. */
static bool run_steer_stops(const run_steer_t *steer, long i)
{
    const float *point = &steer->points[i * 4];
    if (isfinite(point[2]) || point[3] > 0.0f || point[3] < -1.5f || steer->waits[i] != NULL) {
        return true;
    }
    return i + 1 >= steer->count && point[3] != -1.0f;
}

/* The frames point i is pushed for, reached or not; 0 for another point. */
static long run_steer_push(const run_steer_t *steer, long i)
{
    float hold = steer->points[i * 4 + 3];
    return hold < -1.5f ? (long)(-hold - 1.0f) : 0;
}

typedef struct run_steer_profile {
    float fast;
    float slow;
    float brake;
    float lookahead;
    float track;
    float dead;
} run_steer_profile_t;

static run_steer_profile_t run_steer_profile(const nmo_engine_t *engine, nmo_object_id_t steered)
{
    const char *name = steered != 0 ? nmo_engine_object_name(engine, steered) : NULL;
    if (name != NULL && strcmp(name, "Ball_Stone") == 0) {
        return (run_steer_profile_t){
            .fast = 0.45f, .slow = 0.10f, .brake = 0.0052f,
            .lookahead = 21.0f, .track = 1.05f, .dead = 0.48f,
        };
    }
    if (name != NULL && strcmp(name, "Ball_Paper") == 0) {
        return (run_steer_profile_t){
            .fast = 0.44f, .slow = 0.10f, .brake = 0.0075f,
            .lookahead = 16.0f, .track = 1.05f, .dead = 0.42f,
        };
    }
    return (run_steer_profile_t){
        .fast = STEER_FAST, .slow = STEER_SLOW, .brake = STEER_BRAKE,
        .lookahead = STEER_LOOKAHEAD, .track = STEER_TRACK, .dead = STEER_DEAD,
    };
}

/* The speed point i may be passed at: prof->fast where the path goes on
 * straight, less the sharper it bends there, down to prof->slow at a right
 * angle; 0 where it must stop. */
static float run_steer_corner_speed(const run_steer_t *steer, const run_steer_profile_t *prof,
                                    long i, float x, float z)
{
    if (run_steer_stops(steer, i)) {
        return 0.0f;
    }
    const float *point = &steer->points[i * 4];
    float ax = i > 0 ? point[-4] : x, az = i > 0 ? point[-3] : z;
    float ux = point[0] - ax, uz = point[1] - az, wx = point[4] - point[0], wz = point[5] - point[1];
    float ul = hypotf(ux, uz), wl = hypotf(wx, wz);
    float pace = steer->pace > 0.0f ? steer->pace : 1.0f;
    if (ul <= 0.0f || wl <= 0.0f) {
        return prof->slow * pace;
    }
    float bend = acosf(fmaxf(-1.0f, fminf(1.0f, (ux * wx + uz * wz) / (ul * wl))));
    float t = fminf(bend / 1.5707964f, 1.0f); /* of a right angle */
    float fast = (run_steer_precise(steer, i) ? 0.22f : prof->fast) * pace;
    return fast + (prof->slow * pace - fast) * t;
}

/*
 * Where to push from (x, z), moving (vx, vy, vz) a frame.  The object aims at
 * the point STEER_CARROT ahead along the path, so it rounds the path's bends
 * rather than stopping at each point, and never past a point it must stop at;
 * its drift across that aim is taken off as it would carry it over
 * lookahead frames.  Along the aim, it speeds up, coasts or brakes
 * toward the speed it may have now: the least, over the points within
 * STEER_PLAN ahead, of what still lets it brake down to their speed by then,
 * compensated for downhill/uphill slope.
 * At a point it must stop at, within reach, it heads for the point itself.
 */
static void run_steer_heading(const run_steer_t *steer, const run_steer_profile_t *prof,
                              float x, float z, float vx, float vy, float vz,
                              float *dx, float *dz)
{
    long i = steer->next;
    const float *point = &steer->points[i * 4];
    bool precise = run_steer_precise(steer, i);
    float carrot = precise ? 2.0f : STEER_CARROT;
    float lookahead = precise ? fminf(prof->lookahead, 14.0f) : prof->lookahead;
    float dead = precise ? 0.12f : prof->dead;
    float left = hypotf(point[0] - x, point[1] - z);
    if (run_steer_stops(steer, i) && left < STEER_REACH) {
        *dx = point[0] - x - vx * prof->lookahead;
        *dz = point[1] - z - vz * prof->lookahead;
        return;
    }
    float speed_xz = hypotf(vx, vz);
    float eff_brake = prof->brake;
    if (speed_xz > 0.08f) {
        float slope = vy / fmaxf(speed_xz, 0.15f);
        if (slope < -0.15f) {
            float down = fminf(0.8f, -slope - 0.15f);
            eff_brake = fmaxf(0.0030f, prof->brake - 0.0035f * down);
        } else if (slope > 0.15f) {
            float up = fminf(0.8f, slope - 0.15f);
            eff_brake = prof->brake + 0.003f * up;
        }
    }
    /* the aim: STEER_CARROT along the path, or the first point it must stop
     * at if that comes sooner; and the speed it may have now */
    float tx = point[0], tz = point[1], walked = left;
    float wanted = (precise ? 0.22f : prof->fast) * (steer->pace > 0.0f ? steer->pace : 1.0f);
    bool aimed = left >= carrot;
    for (long k = i; k < steer->count; k++) {
        const float *pk = &steer->points[k * 4];
        if (k > i) {
            float seg = hypotf(pk[0] - pk[-4], pk[1] - pk[-3]);
            walked += seg;
            if (!aimed && walked >= carrot && seg > 0.0f) {
                float back = walked - carrot;
                tx = pk[0] - (pk[0] - pk[-4]) / seg * back;
                tz = pk[1] - (pk[1] - pk[-3]) / seg * back;
                aimed = true;
            }
        }
        float corner = run_steer_corner_speed(steer, prof, k, x, z);
        wanted = fminf(wanted, sqrtf(corner * corner + 2.0f * eff_brake * walked));
        if (run_steer_stops(steer, k)) {
            if (!aimed) {
                tx = pk[0];
                tz = pk[1];
            }
            break;
        }
        if (walked > STEER_PLAN) {
            break;
        }
    }
    bool rushing = point[3] == -1.0f;
    if (rushing) {
        wanted = INFINITY; /* a run-up */
    }
    float cx = tx - x, cz = tz - z, cl = hypotf(cx, cz);
    if (cl <= 0.0f) {
        *dx = -vx * prof->lookahead;
        *dz = -vz * prof->lookahead;
        return;
    }
    float ux = cx / cl, uz = cz / cl;
    float along = vx * ux + vz * uz;
    float sx = vx - ux * along, sz = vz - uz * along; /* drift across the aim */
    float push = along < wanted - STEER_EASE ? 1.0f : along > wanted + STEER_EASE ? -1.0f : 0.0f;
    float push_gain = rushing ? 4.8f : 4.0f;
    float lat_lookahead = rushing ? lookahead * 0.85f : lookahead;
    *dx = ux * push * dead * push_gain - sx * lat_lookahead;
    *dz = uz * push * dead * push_gain - sz * lat_lookahead;
    /* away from the next point, off the line to it from the point before,
     * it is pulled back across: the aim alone lets it settle as far off as
     * the keys' dead zone */
    if (i > 0 && (precise || left > STEER_CARROT)) {
        const float *from = &steer->points[(i - 1) * 4];
        float px = point[0] - from[0], pz = point[1] - from[1], pl = hypotf(px, pz);
        if (pl > 0.0f) {
            float off = ((x - from[0]) * pz - (z - from[1]) * px) / pl;
            *dx -= pz / pl * off * prof->track;
            *dz += px / pl * off * prof->track;
        }
    }
}

/* Parse "X,Z[,Y[,F]];...@FRAME[-FRAME]" into `out` (points left NULL when only checking);
 * Y may be left empty ("X,Z,,F"). */
/* A number that is all of text[0..length). */
static bool run_steer_number(const char *text, size_t length, float *out)
{
    char *end = NULL;
    float value = strtof(text, &end);
    if (length == 0 || end != text + length || !isfinite(value)) {
        return false;
    }
    *out = value;
    return true;
}

static void run_free_steer(run_steer_t *steer)
{
    for (long i = 0; steer->waits != NULL && i < steer->count; i++) {
        free(steer->waits[i]);
    }
    free(steer->waits);
    free(steer->wait_at);
    free(steer->points);
    free(steer->ids);
    steer->ids = NULL;
    steer->waits = NULL;
    steer->wait_at = NULL;
    steer->points = NULL;
}

static bool run_parse_steer(const char *spec, run_steer_t *out)
{
    const char *at = strrchr(spec, '@');
    if (at == NULL) {
        return false;
    }
    const char *p = at + 1;
    uint32_t first = 0, last = UINT32_MAX;
    if (!nmo_run_frame_number(&p, &first)) {
        return false;
    }
    if (*p == '-' && (++p, !nmo_run_frame_number(&p, &last) || last < first)) {
        return false;
    }
    if (*p != '\0') {
        return false;
    }
    long count = 0;
    for (const char *q = spec; q < at; q++) {
        count += *q == ';';
    }
    count++;
    run_steer_t steer = {.count = count, .first = first, .last = last};
    if (out != NULL) {
        steer.points = (float *)calloc((size_t)count * 4u, sizeof(float));
        steer.waits = (char **)calloc((size_t)count, sizeof(char *));
        steer.wait_at = (float *)calloc((size_t)count * 3u, sizeof(float));
        if (steer.points == NULL || steer.waits == NULL || steer.wait_at == NULL) {
            run_free_steer(&steer);
            return false;
        }
    }
    const char *q = spec;
    for (long i = 0; i < count; i++) {
        /* X,Z[,Y[,F[,NAME,X,Z,REACH]]] */
        const char *stop = memchr(q, ';', (size_t)(at - q));
        if (stop == NULL) {
            stop = at;
        }
        const char *fields[8] = {NULL};
        size_t lengths[8] = {0};
        int n = 0;
        for (const char *f = q;;) {
            const char *comma = memchr(f, ',', (size_t)(stop - f));
            const char *end = comma != NULL ? comma : stop;
            if (n == 8) {
                run_free_steer(&steer);
                return false;
            }
            fields[n] = f;
            lengths[n] = (size_t)(end - f);
            n++;
            if (comma == NULL) {
                break;
            }
            f = comma + 1;
        }
        float x = 0.0f, z = 0.0f, y = -INFINITY, hold = 0.0f, wait[3] = {0.0f, 0.0f, 0.0f};
        bool rush = n >= 4 && lengths[3] == 4 && memcmp(fields[3], "rush", 4) == 0;
        bool precise = n == 4 && lengths[3] == 9 && memcmp(fields[3], "precision", 9) == 0;
        float push = 0.0f;
        bool pushed = n >= 4 && lengths[3] > 5 && memcmp(fields[3], "push:", 5) == 0 &&
                      run_steer_number(fields[3] + 5, lengths[3] - 5, &push) && push >= 1.0f;
        bool ok = (n == 2 || n == 3 || n == 4 || n == 8) &&
                  run_steer_number(fields[0], lengths[0], &x) &&
                  run_steer_number(fields[1], lengths[1], &z) &&
                  (n < 3 || lengths[2] == 0 || run_steer_number(fields[2], lengths[2], &y)) &&
                  (n < 4 || rush || pushed || precise || (n == 8 && lengths[3] == 0) ||
                   (run_steer_number(fields[3], lengths[3], &hold) && hold >= 0.0f));
        if (rush) {
            hold = -1.0f;
        } else if (pushed) {
            hold = -1.0f - floorf(push);
        } else if (precise) {
            hold = STEER_PRECISION;
        }
        for (int k = 0; ok && n == 8 && k < 3; k++) {
            ok = run_steer_number(fields[5 + k], lengths[5 + k], &wait[k]);
        }
        if (!ok || (n == 8 && (lengths[4] == 0 || wait[2] <= 0.0f))) {
            run_free_steer(&steer);
            return false;
        }
        if (out != NULL) {
            steer.points[i * 4] = x;
            steer.points[i * 4 + 1] = z;
            steer.points[i * 4 + 2] = y;
            steer.points[i * 4 + 3] = hold;
            if (n == 8) {
                steer.waits[i] = run_strndup(fields[4], lengths[4]);
                if (steer.waits[i] == NULL) {
                    run_free_steer(&steer);
                    return false;
                }
                memcpy(&steer.wait_at[i * 3], wait, sizeof(wait));
            }
        }
        q = stop + 1;
    }
    if (out != NULL) {
        *out = steer;
    }
    return true;
}

/* The object to steer: the first shown of those named. */
static nmo_object_id_t run_steer_object(const nmo_engine_t *engine, run_steer_t *steer)
{
    size_t k = 0;
    for (const char *item = steer->objects; item != NULL && *item != '\0'; k++) {
        const char *end = strchr(item, ',');
        size_t length = end != NULL ? (size_t)(end - item) : strlen(item);
        /* A name is looked up until an object has it, and again once that object is gone */
        nmo_object_id_t id = steer->ids != NULL ? steer->ids[k] : 0;
        if (id == 0 || nmo_engine_object_name(engine, id) == NULL) {
            char *name = run_strndup(item, length);
            id = name != NULL ? nmo_engine_object_named(engine, name, NMO_CID_3DENTITY) : 0;
            free(name);
            if (steer->ids != NULL) {
                steer->ids[k] = id;
            }
        }
        if (id != 0 && nmo_engine_object_is_visible(engine, id)) {
            return id;
        }
        item = end != NULL ? end + 1 : NULL;
    }
    return 0;
}

/* Whether name and wanted are copies of one object: the same name once the
 * digits the game numbers copies with are taken off both ends
 * (P_Modul_08_Schaukel, P_Modul_08_Schaukel001, ...). */
static bool run_steer_copy_of(const char *name, const char *wanted)
{
    size_t n = strlen(wanted);
    while (n > 0 && wanted[n - 1] >= '0' && wanted[n - 1] <= '9') {
        n--;
    }
    if (name == NULL || strncmp(name, wanted, n) != 0) {
        return false;
    }
    for (const char *c = name + n; *c != '\0'; c++) {
        if (*c < '0' || *c > '9') {
            return false;
        }
    }
    return true;
}

/* Whether point i's object to wait for, if it has one, is within its reach
 * of its place, on X and Z.  The game names the copies of a module's moving
 * part by the order it makes them in, which changes with the sectors live at
 * the time, so any moving copy of it within reach of the place will do: the
 * place itself tells the copies apart. */
static bool run_steer_waited(const nmo_engine_t *engine, const run_steer_t *steer, long i)
{
    if (steer->waits[i] == NULL) {
        return true;
    }
    float m[16];
    const float *at = &steer->wait_at[i * 3];
    for (int32_t k = 0; k < nmo_engine_physics_object_count(engine); k++) {
        nmo_engine_physics_object_t object;
        if (nmo_engine_physics_object_at(engine, k, &object) && !object.fixed &&
            run_steer_copy_of(nmo_engine_object_name(engine, object.entity), steer->waits[i]) &&
            nmo_engine_entity_world_matrix(engine, object.entity, m) &&
            hypotf(m[12] - at[0], m[14] - at[1]) <= at[2]) {
            return true;
        }
    }
    nmo_object_id_t id = nmo_engine_object_named(engine, steer->waits[i], NMO_CID_3DENTITY);
    return id != 0 && nmo_engine_entity_world_matrix(engine, id, m) &&
           hypotf(m[12] - at[0], m[14] - at[1]) <= at[2];
}

static void run_steer_frame(nmo_engine_t *engine, run_steer_t *steer, uint32_t frame)
{
    if (frame < steer->first || frame > steer->last) {
        return;
    }
    static const char *const arrows[] = {"Up", "Down", "Left", "Right"};
    bool down[4] = {false, false, false, false};
    nmo_object_id_t steered = frame >= steer->first && frame <= steer->last
                                  ? run_steer_object(engine, steer)
                                  : 0;
    float m[16] = {0};
    float vx_last = 0.0f, vz_last = 0.0f;
    float view[16];
    if (steered != 0 && nmo_engine_entity_world_matrix(engine, steered, m) &&
        nmo_engine_camera_view(engine, view) == NMO_OK) {
        float x = m[12], y = m[13], z = m[14];
        float vx = steer->placed ? x - steer->x : 0.0f;
        float vy = steer->placed ? y - steer->y : 0.0f;
        float vz = steer->placed ? z - steer->z : 0.0f;
        vx_last = vx;
        vz_last = vz;
        if (!steer->placed || hypotf(vx, vz) > STEER_JUMP) {
            long nearest = 0;
            for (long i = 1; i < steer->count; i++) {
                if (hypotf(steer->points[i * 4] - x, steer->points[i * 4 + 1] - z) <
                    hypotf(steer->points[nearest * 4] - x, steer->points[nearest * 4 + 1] - z)) {
                    nearest = i;
                }
            }
            steer->next = nearest + 1 < steer->count ? nearest + 1 : nearest;
            steer->held = 0;
            steer->err_ahead = 0.0f;
            steer->err_right = 0.0f;
            vx = vy = vz = 0.0f;
        }
        steer->placed = true;
        steer->x = x;
        steer->y = y;
        steer->z = z;
        if (steer->next + 1 < steer->count && run_steer_push(steer, steer->next) > 0 &&
            (++steer->held >= run_steer_push(steer, steer->next) ||
             m[13] >= steer->points[steer->next * 4 + 2])) {
            steer->next++;
            steer->held = 0;
        }
        while (steer->next + 1 < steer->count && run_steer_push(steer, steer->next) == 0 &&
               hypotf(steer->points[steer->next * 4] - x,
                      steer->points[steer->next * 4 + 1] - z) <
                   (run_steer_stops(steer, steer->next) ? STEER_STOP_REACH :
                    run_steer_precise(steer, steer->next) ? 1.0f : STEER_REACH) &&
               m[13] >= steer->points[steer->next * 4 + 2] &&
               run_steer_waited(engine, steer, steer->next)) {
            if ((float)steer->held < steer->points[steer->next * 4 + 3]) {
                steer->held++;
                break;
            }
            steer->next++;
            steer->held = 0;
        }
        run_steer_profile_t prof = run_steer_profile(engine, steered);
        float dx, dz;
        run_steer_heading(steer, &prof, x, z, vx, vy, vz, &dx, &dz);
        /* the camera's X and Z axes, flat */
        float rx = view[0], rz = view[2], fx = view[8], fz = view[10];
        float rl = hypotf(rx, rz), fl = hypotf(fx, fz);
        bool precise = run_steer_precise(steer, steer->next);
        if (rl > 0.0f && fl > 0.0f) {
            float ahead = (dx * fx + dz * fz) / fl, right = (dx * rx + dz * rz) / rl;
            float dead = precise ? 0.12f : prof.dead;
            if (precise) {
                if (fabsf(ahead) > dead) {
                    down[0] = ahead > dead;
                    down[1] = ahead < -dead;
                    steer->err_ahead = 0.0f;
                } else if (fabsf(ahead) > 0.015f) {
                    steer->err_ahead += ahead;
                    if (steer->err_ahead > dead) {
                        down[0] = true;
                        steer->err_ahead -= dead;
                    } else if (steer->err_ahead < -dead) {
                        down[1] = true;
                        steer->err_ahead += dead;
                    }
                } else {
                    steer->err_ahead *= 0.5f;
                }
                if (fabsf(right) > dead) {
                    down[2] = right < -dead;
                    down[3] = right > dead;
                    steer->err_right = 0.0f;
                } else if (fabsf(right) > 0.015f) {
                    steer->err_right += right;
                    if (steer->err_right > dead) {
                        down[3] = true;
                        steer->err_right -= dead;
                    } else if (steer->err_right < -dead) {
                        down[2] = true;
                        steer->err_right += dead;
                    }
                } else {
                    steer->err_right *= 0.5f;
                }
            } else {
                steer->err_ahead = 0.0f;
                steer->err_right = 0.0f;
                down[0] = ahead > dead;
                down[1] = ahead < -dead;
                down[2] = right < -dead;
                down[3] = right > dead;
            }
        }
        bool pushed = down[0] || down[1] || down[2] || down[3];
        steer->still = pushed && vx_last == 0.0f && vz_last == 0.0f ? steer->still + 1 : 0;
        if (steer->still >= STEER_NUDGE) {
            memset(down, 0, sizeof(down));
            steer->still = 0;
            steer->err_ahead = 0.0f;
            steer->err_right = 0.0f;
        }
    }
    if (frame >= steer->first) {
        unsigned mask = 0;
        for (int k = 0; k < 4; k++) {
            nmo_engine_set_key(engine, nmo_run_key_code(arrows[k], strlen(arrows[k])), down[k]);
            if (down[k]) {
                mask |= 1u << k;
            }
        }
        steer->last_keys = mask;
        if (steer->log != NULL && steered != 0 && steer->placed) {
            fprintf(steer->log, "%u,%.3f,%.3f,%.3f,%.4f,%ld,%d,%d,%d,%d,%u,\"", frame, m[12], m[13],
                    m[14], hypotf(vx_last, vz_last), steer->next, down[0], down[1], down[2],
                    down[3], steered);
            const char *name = nmo_engine_object_name(engine, steered);
            for (const char *p = name != NULL ? name : ""; *p; p++) {
                if (*p == '"') {
                    fputc('"', steer->log);
                }
                fputc(*p, steer->log);
            }
            fputs("\"\n", steer->log);
        }
    }
}

/* A message the host sends before frame `frame` steps, to the object named `recipient`. */
typedef struct run_message {
    char *name;
    uint32_t frame;
    char *recipient;
} run_message_t;

static char *run_strndup(const char *text, size_t length)
{
    char *copy = (char *)malloc(length + 1u);
    if (copy != NULL) {
        memcpy(copy, text, length);
        copy[length] = '\0';
    }
    return copy;
}

/*
 * Parse "NAME@FRAME:OBJECT,..." into `out` (when not NULL; the names are
 * allocated); the count, or -1 when the text is malformed. A message name
 * ends at its '@' and an object name at the next ',', so both may hold
 * spaces.
 */
static long run_parse_messages(const char *spec, run_message_t *out)
{
    long count = 0;
    const char *p = spec;
    while (p != NULL && *p != '\0') {
        const char *at = strchr(p, '@');
        if (at == NULL || at == p) {
            return -1;
        }
        const char *name = p;
        size_t name_length = (size_t)(at - p);
        p = at + 1;
        uint32_t frame = 0;
        if (!nmo_run_frame_number(&p, &frame) || *p != ':') {
            return -1;
        }
        const char *recipient = ++p;
        const char *end = strchr(p, ',');
        size_t recipient_length = end != NULL ? (size_t)(end - p) : strlen(p);
        if (recipient_length == 0) {
            return -1;
        }
        if (out != NULL) {
            out[count].name = run_strndup(name, name_length);
            out[count].frame = frame;
            out[count].recipient = run_strndup(recipient, recipient_length);
            if (out[count].name == NULL || out[count].recipient == NULL) {
                return -1;
            }
        }
        count++;
        p = end != NULL ? end + 1 : NULL;
    }
    return count;
}

/* Send the messages due before frame `frame`; a warning for a type or object the run lacks */
static void run_send_messages(nmo_engine_t *engine, const run_message_t *messages, long count,
                              uint32_t frame)
{
    for (long i = 0; i < count; i++) {
        if (messages[i].frame != frame) {
            continue;
        }
        int32_t type = nmo_engine_message_type(engine, messages[i].name);
        nmo_object_id_t recipient = nmo_engine_object_named(engine, messages[i].recipient, 0);
        if (type < 0 || recipient == 0) {
            fprintf(stderr, "Warning: --message %s@%u:%s: no %s of that name at frame %u\n",
                    messages[i].name, frame, messages[i].recipient,
                    type < 0 ? "message type" : "object", frame);
            continue;
        }
        nmo_engine_send_message(engine, type, recipient, 0);
    }
}

typedef struct run_unknown {
    nmo_guid_t prototype;
    nmo_object_id_t first_behavior;
    uint64_t count;
} run_unknown_t;

typedef struct run_state {
    const nmo_script_model_t *model;
    const nmo_engine_t *engine;
    const run_args_t *args;
    nmo_cli_record_array_t *events;
    run_unknown_t *unknown;
    size_t unknown_count;
    size_t unknown_capacity;
    uint64_t executions;
    nmo_object_id_t last_unknown;  /* the block an "unknown block" event named last */
    nmo_object_id_t op_behavior;   /* the Op block whose operation ran last */
    nmo_object_id_t effect_behavior; /* the block an effect event named last */
    nmo_object_id_t effect_target;
    int32_t op_status;
    uint64_t deaths;
    uint64_t death_frame;
    uint64_t checkpoints;      /* frames a "Checkpoint reached" was sent in */
    uint64_t checkpoint_frame; /* the last of them */
    bool finished;
    bool ok;
    run_uses_t *uses; /* --record-uses */
} run_state_t;

/* "Name#id" from the script model of the file the engine runs it from; NULL on OOM. */
static char *run_label_dup(const nmo_engine_t *engine, nmo_object_id_t id)
{
    size_t length = nmo_engine_label(engine, id, NULL, 0);
    char *label = (char *)malloc(length + 1u);
    if (label != NULL) {
        nmo_engine_label(engine, id, label, length + 1u);
    }
    return label;
}

static bool run_event_shown(const run_args_t *args, const nmo_engine_event_t *event,
                            const nmo_script_node_t *node)
{
    if (args->trace) {
        return true;
    }
    switch (event->kind) {
    case NMO_ENGINE_EVENT_ACTIVATE:
    case NMO_ENGINE_EVENT_INFINITE_LOOP:
    case NMO_ENGINE_EVENT_MESSAGE_SENT:
    case NMO_ENGINE_EVENT_MESSAGE_RECEIVED:
    case NMO_ENGINE_EVENT_FILE_LOADED:
        return true;
    case NMO_ENGINE_EVENT_EXECUTE:
        return node != NULL && node->kind == NMO_SCRIPT_NODE_BUILDING_BLOCK;
    default:
        return false;
    }
}

static void run_count_unknown(run_state_t *state, nmo_object_id_t id, const nmo_script_node_t *node)
{
    if (node == NULL) {
        return;
    }
    for (size_t i = 0; i < state->unknown_count; i++) {
        if (nmo_guid_equals(state->unknown[i].prototype, node->prototype_guid)) {
            state->unknown[i].count++;
            return;
        }
    }
    if (state->unknown_count == state->unknown_capacity) {
        size_t capacity = state->unknown_capacity ? state->unknown_capacity * 2u : 16u;
        run_unknown_t *grown =
            (run_unknown_t *)realloc(state->unknown, capacity * sizeof(*grown));
        if (grown == NULL) {
            state->ok = false;
            return;
        }
        state->unknown = grown;
        state->unknown_capacity = capacity;
    }
    state->unknown[state->unknown_count++] = (run_unknown_t){
        .prototype = node->prototype_guid,
        .first_behavior = id,
        .count = 1,
    };
}

static void run_trace(const nmo_engine_event_t *event, void *user_data)
{
    run_state_t *state = (run_state_t *)user_data;
    run_uses_event(state->uses, state->engine, event);
    if (state->args->control && event->kind == NMO_ENGINE_EVENT_MESSAGE_SENT) {
        const char *message = nmo_engine_message_type_name(state->engine, event->result);
        if (message != NULL && strcmp(message, "Ball Off") == 0) {
            state->deaths++;
            state->death_frame = event->frame;
        }
        if (message != NULL && strcmp(message, "Level_Finish") == 0) state->finished = true;
        /* a checkpoint's objects each send it, in the one frame */
        if (message != NULL && strcmp(message, "Checkpoint reached") == 0 &&
            (state->checkpoints == 0 || event->frame != state->checkpoint_frame)) {
            state->checkpoints++;
            state->checkpoint_frame = event->frame;
        }
    }
    const nmo_script_node_t *node =
        event->behavior_id != 0 ? nmo_engine_script_node(state->engine, event->behavior_id)
                                : NULL;
    if (event->kind == NMO_ENGINE_EVENT_EXECUTE && node != NULL &&
        node->kind == NMO_SCRIPT_NODE_BUILDING_BLOCK) {
        state->executions++;
    }
    if (event->kind == NMO_ENGINE_EVENT_UNKNOWN_BLOCK) {
        run_count_unknown(state, event->behavior_id, node);
        state->last_unknown = event->behavior_id;
    }
    if (event->kind == NMO_ENGINE_EVENT_EFFECT) {
        state->effect_behavior = event->behavior_id;
        state->effect_target = event->object_id;
    }
    if (event->kind == NMO_ENGINE_EVENT_OPERATION && event->behavior_id != 0) {
        state->op_behavior = event->behavior_id;
        state->op_status = event->result;
    }
    /* What an execute line notes about the block, from the events just before it */
    const char *note = "";
    char *effect_note = NULL;
    if (event->kind == NMO_ENGINE_EVENT_EXECUTE && event->behavior_id == state->effect_behavior) {
        char *target = state->effect_target != 0
                           ? run_label_dup(state->engine, state->effect_target)
                           : NULL;
        const char *shown = target != NULL ? target : "the scene";
        size_t length = strlen(" (effect on )") + strlen(shown) + 1u;
        effect_note = (char *)malloc(length);
        if (effect_note != NULL) {
            snprintf(effect_note, length, " (effect on %s)", shown);
            note = effect_note;
        }
        free(target);
        state->effect_behavior = 0;
    } else if (event->kind == NMO_ENGINE_EVENT_EXECUTE) {
        if (event->behavior_id == state->last_unknown) {
            note = " (no function)";
        } else if (event->behavior_id == state->op_behavior && state->op_status != 0) {
            note = " (operation not supported)";
        } else if (event->result == NMO_ENGINE_BR_ACTIVATENEXTFRAME) {
            note = " (stays active)";
        } else if (event->result != NMO_ENGINE_BR_OK) {
            note = " (error)";
        }
        state->last_unknown = 0;
        state->op_behavior = 0;
    }
    if (!state->ok || state->args->quiet || !run_event_shown(state->args, event, node)) {
        free(effect_note);
        return;
    }

    const char *kind = nmo_engine_event_kind_name(event->kind);
    char *behavior = event->behavior_id != 0 ? run_label_dup(state->engine, event->behavior_id)
                                             : NULL;
    nmo_cli_record_t *item = nmo_cli_record_new();
    bool ok = item != NULL && (event->behavior_id == 0 || behavior != NULL);
    ok = ok && nmo_cli_record_uint(item, "frame", NULL, event->frame);
    ok = ok && nmo_cli_record_str(item, "kind", NULL, kind);
    if (event->behavior_id != 0) {
        ok = ok && nmo_cli_record_uint(item, "behavior_id", NULL, event->behavior_id);
        ok = ok && nmo_cli_record_str(item, "behavior", NULL, behavior);
    }
    if (event->object_id != 0) {
        ok = ok && nmo_cli_record_uint(item, "object_id", NULL, event->object_id);
    }
    ok = ok && nmo_cli_record_int(item, "result", NULL, event->result);
    ok = ok && nmo_cli_record_uint(item, "depth", NULL, event->depth);

    unsigned indent = 2u + 2u * event->depth;
    switch (event->kind) {
    case NMO_ENGINE_EVENT_FRAME_BEGIN:
        ok = ok && nmo_cli_record_set_summary_fmt(item, "frame %llu (t = %.3f ms)",
                                                  (unsigned long long)event->frame,
                                                  event->time);
        break;
    case NMO_ENGINE_EVENT_FRAME_END:
        nmo_cli_record_omit_json(item);
        ok = ok && nmo_cli_record_set_summary(item, "");
        break;
    case NMO_ENGINE_EVENT_ACTIVATE:
        ok = ok && nmo_cli_record_set_summary_fmt(item, "[%llu]%*s%s %s",
                                                  (unsigned long long)event->frame, indent, "",
                                                  event->result ? "activate" : "deactivate",
                                                  behavior);
        break;
    case NMO_ENGINE_EVENT_EXECUTE:
        ok = ok && nmo_cli_record_set_summary_fmt(item, "[%llu]%*s%s%s",
                                                  (unsigned long long)event->frame, indent, "",
                                                  behavior, note);
        break;
    case NMO_ENGINE_EVENT_OPERATION:
        ok = ok && nmo_cli_record_set_summary_fmt(item, "[%llu]%*soperation #%u%s%s%s",
                                                  (unsigned long long)event->frame, indent, "",
                                                  event->object_id,
                                                  behavior != NULL ? " in " : "",
                                                  behavior != NULL ? behavior : "",
                                                  event->result == 0 ? "" : " (not run)");
        break;
    case NMO_ENGINE_EVENT_UNKNOWN_BLOCK:
        ok = ok && nmo_cli_record_set_summary_fmt(item, "[%llu]%*s%s: no function",
                                                  (unsigned long long)event->frame, indent, "",
                                                  behavior);
        break;
    case NMO_ENGINE_EVENT_MESSAGE_SENT:
    case NMO_ENGINE_EVENT_MESSAGE_RECEIVED: {
        const char *message = nmo_engine_message_type_name(state->engine, event->result);
        char *object = event->object_id != 0 ? run_label_dup(state->engine, event->object_id)
                                             : NULL;
        ok = ok && (event->object_id == 0 || object != NULL);
        ok = ok && nmo_cli_record_str(item, "message", NULL, message != NULL ? message : "");
        if (event->kind == NMO_ENGINE_EVENT_MESSAGE_SENT) {
            ok = ok && nmo_cli_record_set_summary_fmt(
                item, "[%llu]%*s%s sends \"%s\" to %s", (unsigned long long)event->frame,
                indent, "", behavior != NULL ? behavior : "host", message != NULL ? message : "?",
                object != NULL ? object : "a broadcast");
        } else {
            ok = ok && nmo_cli_record_set_summary_fmt(
                item, "[%llu]  \"%s\" reaches %s: %s stops waiting",
                (unsigned long long)event->frame, message != NULL ? message : "?",
                object != NULL ? object : "?", behavior);
        }
        free(object);
        break;
    }
    case NMO_ENGINE_EVENT_FILE_LOADED: {
        const char *file = nmo_engine_loaded_file_name(state->engine, event->result);
        ok = ok && nmo_cli_record_str(item, "file", NULL, file != NULL ? file : "");
        ok = ok && (event->result >= 0
                        ? nmo_cli_record_set_summary_fmt(item, "[%llu]  load \"%s\"",
                                                         (unsigned long long)event->frame,
                                                         file != NULL ? file : "?")
                        : nmo_cli_record_set_summary_fmt(item, "[%llu]  load failed",
                                                         (unsigned long long)event->frame));
        break;
    }
    case NMO_ENGINE_EVENT_INFINITE_LOOP:
        ok = ok && nmo_cli_record_set_summary_fmt(item, "[%llu]%*s%s: infinite loop, stopped after %d iterations",
                                                  (unsigned long long)event->frame, indent, "",
                                                  behavior, event->result);
        break;
    default:
        ok = ok && nmo_cli_record_set_summary_fmt(item, "[%llu]%*s%s #%u in %s",
                                                  (unsigned long long)event->frame, indent, "",
                                                  kind, event->object_id,
                                                  behavior != NULL ? behavior : "?");
        break;
    }
    free(behavior);
    free(effect_note);
    if (!ok || !nmo_cli_record_array_add(state->events, item)) {
        if (!ok) {
            nmo_cli_record_free(item);
        }
        state->ok = false;
    }
}

/* With --physics: where each movable physical object ended */
static bool run_log_physics(FILE *log, nmo_engine_t *engine)
{
    for (int32_t i = 0; i < nmo_engine_physics_object_count(engine); i++) {
        nmo_engine_physics_object_t object;
        float m[16];
        if (!nmo_engine_physics_object_at(engine, i, &object) || object.fixed ||
            !nmo_engine_entity_world_matrix(engine, object.entity, m)) {
            continue;
        }
        fprintf(log, "%llu,%u,\"", (unsigned long long)nmo_engine_frame(engine), object.entity);
        const char *name = nmo_engine_object_name(engine, object.entity);
        for (const char *p = name != NULL ? name : ""; *p; p++) {
            if (*p == '"') {
                fputc('"', log);
            }
            fputc(*p, log);
        }
        fputc('"', log);
        for (int k = 0; k < 16; k++) {
            fprintf(log, ",%.9g", (double)m[k]);
        }
        fputc('\n', log);
    }
    return !ferror(log);
}

static bool run_add_physics(nmo_cli_record_t *rec, const run_state_t *state)
{
    if (!state->args->physics_ivp) {
        return true;
    }
    nmo_cli_record_array_t *list =
        nmo_cli_record_array(rec, "physics_objects", "Movable physical objects");
    if (list == NULL) {
        return false;
    }
    for (int32_t i = 0; i < nmo_engine_physics_object_count(state->engine); i++) {
        nmo_engine_physics_object_t object;
        float m[16];
        if (!nmo_engine_physics_object_at(state->engine, i, &object) || object.fixed ||
            !nmo_engine_entity_world_matrix(state->engine, object.entity, m)) {
            continue;
        }
        const char *name = nmo_engine_object_name(state->engine, object.entity);
        nmo_cli_record_t *item = nmo_cli_record_new();
        bool ok = item != NULL &&
                  nmo_cli_record_uint(item, "id", NULL, object.entity) &&
                  nmo_cli_record_str(item, "name", NULL, name != NULL ? name : "") &&
                  nmo_cli_record_set_summary_fmt(item, "  %s#%u at (%.3f, %.3f, %.3f)",
                                                 name != NULL ? name : "", object.entity,
                                                 (double)m[12], (double)m[13], (double)m[14]);
        if (!ok || !nmo_cli_record_array_add(list, item)) {
            if (!ok) {
                nmo_cli_record_free(item);
            }
            return false;
        }
    }
    return true;
}

static bool run_add_observed(nmo_cli_record_t *rec, const run_state_t *state)
{
    if (state->args->observe == NULL) {
        return true;
    }
    nmo_cli_record_array_t *list = nmo_cli_record_array(rec, "observed_entities", "Observed entities");
    if (list == NULL) {
        return false;
    }
    const char *cursor = state->args->observe;
    while (*cursor) {
        const char *end = strchr(cursor, ',');
        size_t length = end ? (size_t)(end - cursor) : strlen(cursor);
        char *name = malloc(length + 1);
        if (name == NULL) {
            return false;
        }
        memcpy(name, cursor, length);
        name[length] = '\0';
        nmo_object_id_t id = nmo_engine_object_named(state->engine, name, NMO_CID_3DENTITY);
        float matrix[16];
        bool found = id != 0 && nmo_engine_entity_world_matrix(state->engine, id, matrix);
        nmo_cli_record_t *item = nmo_cli_record_new();
        bool ok = item != NULL && nmo_cli_record_str(item, "name", NULL, name) &&
                  nmo_cli_record_uint(item, "id", NULL, id) &&
                  nmo_cli_record_bool(item, "found", NULL, found);
        for (int k = 0; ok && found && k < 16; k++) {
            char key[8];
            snprintf(key, sizeof(key), "m%d", k);
            ok = nmo_cli_record_real(item, key, NULL, matrix[k], "%.9g");
        }
        /* the text line: where it is (VxMatrix rows, the position in row 3) */
        ok = ok && (found ? nmo_cli_record_set_summary_fmt(item, "%s#%u at (%.6g, %.6g, %.6g)", name,
                                                           (unsigned)id, (double)matrix[12],
                                                           (double)matrix[13], (double)matrix[14])
                          : nmo_cli_record_set_summary_fmt(item, "%s: not found", name));
        free(name);
        if (!ok) {
            nmo_cli_record_free(item);
            return false;
        }
        if (!nmo_cli_record_array_add(list, item)) {
            return false;
        }
        cursor += length;
        if (*cursor) {
            cursor++;
        }
    }
    return true;
}

/* One observed cell: "Energy[0].Points = 200" in text, typed value in JSON. */
static bool run_add_observed_cell(nmo_cli_record_array_t *list,
                                  const nmo_engine_t *engine,
                                  const char *array_name,
                                  nmo_object_id_t array_id,
                                  int32_t row,
                                  int32_t column)
{
    nmo_engine_cell_t cell;
    if (nmo_engine_array_get_cell(engine, array_id, row, column, &cell) != NMO_OK) {
        return true;
    }
    const char *column_name = nmo_engine_array_column_name(engine, array_id, column);
    nmo_cli_record_t *item = nmo_cli_record_new();
    bool ok = item != NULL && nmo_cli_record_str(item, "array", NULL, array_name) &&
              nmo_cli_record_int(item, "row", NULL, row) &&
              nmo_cli_record_int(item, "column", NULL, column) &&
              nmo_cli_record_str(item, "column_name", NULL, column_name);
    float real = 0.0f;
    switch (cell.type) {
    case CKARRAYTYPE_INT:
        ok = ok && nmo_cli_record_int(item, "value", NULL, (int32_t)cell.value) &&
             nmo_cli_record_set_summary_fmt(item, "%s[%d].%s = %d", array_name, (int)row,
                                            column_name ? column_name : "?", (int)(int32_t)cell.value);
        break;
    case CKARRAYTYPE_FLOAT:
        memcpy(&real, &cell.value, sizeof(real));
        ok = ok && nmo_cli_record_real(item, "value", NULL, real, "%.9g") &&
             nmo_cli_record_set_summary_fmt(item, "%s[%d].%s = %.9g", array_name, (int)row,
                                            column_name ? column_name : "?", (double)real);
        break;
    case CKARRAYTYPE_STRING:
        ok = ok && nmo_cli_record_str(item, "value", NULL, cell.text) &&
             nmo_cli_record_set_summary_fmt(item, "%s[%d].%s = \"%s\"", array_name, (int)row,
                                            column_name ? column_name : "?",
                                            cell.text ? cell.text : "");
        break;
    case CKARRAYTYPE_OBJECT:
        ok = ok && nmo_cli_record_uint(item, "value", NULL, cell.value) &&
             nmo_cli_record_set_summary_fmt(item, "%s[%d].%s = #%u", array_name, (int)row,
                                            column_name ? column_name : "?", (unsigned)cell.value);
        break;
    default: /* a parameter: its size only */
        ok = ok && nmo_cli_record_uint(item, "size", NULL, cell.size) &&
             nmo_cli_record_set_summary_fmt(item, "%s[%d].%s = (%zu bytes)", array_name, (int)row,
                                            column_name ? column_name : "?", cell.size);
        break;
    }
    if (!ok) {
        nmo_cli_record_free(item);
        return false;
    }
    return nmo_cli_record_array_add(list, item);
}

static bool run_add_observed_arrays(nmo_cli_record_t *rec, const run_state_t *state)
{
    if (state->args->observe_arrays == NULL) {
        return true;
    }
    nmo_cli_record_array_t *list =
        nmo_cli_record_array(rec, "observed_arrays", "Observed array cells");
    if (list == NULL) {
        return false;
    }
    const char *cursor = state->args->observe_arrays;
    bool ok = true;
    while (ok && *cursor) {
        const char *end = strchr(cursor, ',');
        size_t length = end ? (size_t)(end - cursor) : strlen(cursor);
        char *name = malloc(length + 1);
        if (name == NULL) {
            return false;
        }
        memcpy(name, cursor, length);
        name[length] = '\0';
        nmo_object_id_t id = nmo_engine_object_named(state->engine, name, NMO_CID_DATAARRAY);
        int32_t rows = id != 0 ? nmo_engine_array_row_count(state->engine, id) : -1;
        int32_t columns = id != 0 ? nmo_engine_array_column_count(state->engine, id) : -1;
        if (rows < 0 || columns < 0) {
            nmo_cli_record_t *item = nmo_cli_record_new();
            ok = item != NULL && nmo_cli_record_str(item, "array", NULL, name) &&
                 nmo_cli_record_bool(item, "found", NULL, false) &&
                 nmo_cli_record_set_summary_fmt(item, "%s: no such data array", name);
            if (ok) {
                ok = nmo_cli_record_array_add(list, item);
            } else {
                nmo_cli_record_free(item);
            }
        }
        for (int32_t row = 0; ok && row < rows; row++) {
            for (int32_t column = 0; ok && column < columns; column++) {
                ok = run_add_observed_cell(list, state->engine, name, id, row, column);
            }
        }
        free(name);
        cursor += length;
        if (*cursor) {
            cursor++;
        }
    }
    return ok;
}

static bool run_observe_matches(const char *patterns, const char *name)
{
    if (patterns == NULL || name == NULL) {
        return false;
    }
    for (const char *pattern = patterns; *pattern;) {
        const char *end = strchr(pattern, ',');
        size_t length = end != NULL ? (size_t)(end - pattern) : strlen(pattern);
        bool prefix = length > 0 && pattern[length - 1] == '*';
        size_t match_length = length - (prefix ? 1u : 0u);
        bool length_matches = prefix ? strlen(name) >= match_length : strlen(name) == match_length;
        if (length_matches && memcmp(name, pattern, match_length) == 0) {
            return true;
        }
        if (end == NULL) {
            break;
        }
        pattern = end + 1;
    }
    return false;
}

/* Controlled runs emit one JSON line at each pause, then wait without stepping.
 * "step COUNT MASK" holds Up/Down/Left/Right bits 1/2/4/8 for COUNT frames.
 * "step 0 0" inspects the same state; EOF or "quit" releases the engine. */
/*
 * --control: the engine waits for a command on stdin between frames, and
 * answers each with one JSON line of what the world is then.
 *   step COUNT MASK          run COUNT frames with the arrow keys of MASK held
 *                            (1 up, 2 down, 4 left, 8 right); 0 frames: only hold them
 *   steer COUNT PASS [pace=F] POINTS
 *                            run up to COUNT frames rolling the --steer-object
 *                            through POINTS, as --steer does (its speeds on the
 *                            road and through bends times F): until it has
 *                            stopped at the last one, or, where PASS is not 0,
 *                            until it heads for one of the last PASS (points
 *                            given only for it to see the road ahead by)
 *   probe COUNT AFTER KEYS,... POINTS
 *                            for each KEYS, a copy of the game holds them for
 *                            COUNT frames, steers on through POINTS for up to
 *                            AFTER, and tells in a line of its own where that
 *                            left it; the game itself runs no frame
 *   bodies 0|1|2             list the movable physical bodies in the answers: 1 with
 *                            their places, 2 with the three axes of each as well
 *   fork IN OUT              go on as two processes: this one, and a copy of it
 *                            that reads its commands from the file IN and
 *                            answers to the file OUT (FIFOs, as a rule); what
 *                            either does then, the other never sees
 *   quit
 * A command's frames end early when the ball is lost, a checkpoint is
 * reached, or the level is finished.
 */
typedef struct run_control {
    int remaining;          /* frames left of the command running */
    bool steering;          /* a steer command runs: its points hold the arrow keys */
    unsigned pass;          /* it ends heading for this many last points, not stopped at the last */
    unsigned bodies;        /* the answers list the movable physical bodies: 1 places, 2 axes too */
    unsigned keys;          /* the arrow keys a step command holds */
    int probe;              /* in a probe's copy: 1 holding its keys, 2 steering on; else 0 */
    int probe_index;        /* which of the probe's keys this copy holds */
    unsigned probe_after;   /* frames it steers on for */
    uint64_t probe_deaths;  /* the deaths when it began */
    char *probe_points;     /* and the points it steers through */
    nmo_object_id_t ball;   /* the --steer-object shown, or 0 */
    float at[3], before[3]; /* where it is, and where it was a frame ago */
    float prev_vy;          /* vertical move the frame before */
    bool has_prev_vy;
    bool airborne;          /* true once free-fall acceleration begins, until landing */
    int ground_frames;      /* consecutive non-accelerating frames while airborne */
    float grounded[3];      /* last ball position before entering free fall */
    bool has_grounded;
} run_control_t;

/* Where the steered object is after a frame */
static void run_control_track(nmo_engine_t *engine, run_control_t *control, run_steer_t *steer)
{
    float m[16];
    nmo_object_id_t ball = steer->objects != NULL ? run_steer_object(engine, steer) : 0;
    if (ball == 0 || !nmo_engine_entity_world_matrix(engine, ball, m)) {
        control->ball = 0;
        control->has_prev_vy = false;
        return;
    }
    bool same_ball = (ball == control->ball);
    memcpy(control->before, same_ball ? control->at : &m[12], sizeof(control->before));
    memcpy(control->at, &m[12], sizeof(control->at));
    control->ball = ball;
    if (!same_ball) {
        control->has_prev_vy = false;
        control->airborne = false;
        control->ground_frames = 0;
        memcpy(control->grounded, control->at, sizeof(control->grounded));
        control->has_grounded = true;
        return;
    }
    float vy = control->at[1] - control->before[1];
    if (!control->has_prev_vy) {
        control->prev_vy = vy;
        control->has_prev_vy = true;
        if (!control->airborne) {
            memcpy(control->grounded, control->at, sizeof(control->grounded));
            control->has_grounded = true;
        }
        return;
    }
    float ay = vy - control->prev_vy;
    control->prev_vy = vy;
    if (!control->airborne) {
        if (ay < -0.011f || vy < -0.45f) {
            control->airborne = true;
            control->ground_frames = 0;
        } else {
            memcpy(control->grounded, control->at, sizeof(control->grounded));
            control->has_grounded = true;
        }
    } else if (vy > -0.35f && ay > 0.006f) {
        control->airborne = false;
        control->ground_frames = 0;
        memcpy(control->grounded, control->at, sizeof(control->grounded));
        control->has_grounded = true;
    } else if (vy > -0.35f && ay > -0.008f) {
        if (++control->ground_frames >= 2) {
            control->airborne = false;
            control->ground_frames = 0;
            memcpy(control->grounded, control->at, sizeof(control->grounded));
            control->has_grounded = true;
        }
    } else {
        control->ground_frames = 0;
    }
}

static bool run_control_arrived(const run_control_t *control, const run_steer_t *steer)
{
    if (!control->steering || steer->points == NULL) {
        return false;
    }
    if (control->pass > 0) {
        return steer->next + (long)control->pass >= steer->count;
    }
    if (steer->next + 1 < steer->count) {
        return false;
    }
    const float *last = &steer->points[(steer->count - 1) * 4];
    if (control->ball == 0) {
        return false;
    }
    float dist = hypotf(last[0] - control->at[0], last[1] - control->at[2]);
    if (last[3] == -1.0f && !isfinite(last[2]) && steer->waits[steer->count - 1] == NULL) {
        return dist < STEER_STOP_REACH;
    }
    return dist < STEER_STOP_REACH &&
           hypotf(control->at[0] - control->before[0], control->at[2] - control->before[2]) <
               STEER_STOP_SPEED;
}

static bool run_control_world(yyjson_mut_doc *doc, yyjson_mut_val *root, nmo_engine_t *engine,
                              const run_control_t *control, const run_steer_t *steer)
{
    bool ok = true;
    if (control->ball != 0) {
        const char *name = nmo_engine_object_name(engine, control->ball);
        yyjson_mut_val *ball = yyjson_mut_obj_add_obj(doc, root, "ball");
        ok = ball != NULL && yyjson_mut_obj_add_uint(doc, ball, "id", control->ball) &&
             yyjson_mut_obj_add_strcpy(doc, ball, "name", name != NULL ? name : "");
        yyjson_mut_val *position = yyjson_mut_obj_add_arr(doc, ball, "position");
        yyjson_mut_val *velocity = yyjson_mut_obj_add_arr(doc, ball, "velocity");
        ok = ok && position != NULL && velocity != NULL;
        for (int k = 0; ok && k < 3; k++) {
            ok = yyjson_mut_arr_add_real(doc, position, control->at[k]) &&
                 yyjson_mut_arr_add_real(doc, velocity, control->at[k] - control->before[k]);
        }
    }
    if (ok && control->steering && steer->points != NULL) {
        yyjson_mut_val *steering = yyjson_mut_obj_add_obj(doc, root, "steer");
        ok = steering != NULL && yyjson_mut_obj_add_int(doc, steering, "next", steer->next) &&
             yyjson_mut_obj_add_int(doc, steering, "count", steer->count);
    }
    if (ok) {
        float view[16];
        if (nmo_engine_camera_view(engine, view) == NMO_OK) {
            float rx = view[0], rz = view[2], fx = view[8], fz = view[10];
            float rl = hypotf(rx, rz), fl = hypotf(fx, fz);
            if (rl > 0.0f && fl > 0.0f) {
                yyjson_mut_val *camera = yyjson_mut_obj_add_arr(doc, root, "camera");
                ok = camera != NULL &&
                     yyjson_mut_arr_add_real(doc, camera, fx / fl) &&
                     yyjson_mut_arr_add_real(doc, camera, fz / fl) &&
                     yyjson_mut_arr_add_real(doc, camera, rx / rl) &&
                     yyjson_mut_arr_add_real(doc, camera, rz / rl);
            }
        }
        ok = ok && yyjson_mut_obj_add_uint(doc, root, "keys",
                                           control->steering ? steer->last_keys : control->keys);
    }
    if (ok && control->bodies) {
        yyjson_mut_val *bodies = yyjson_mut_obj_add_arr(doc, root, "bodies");
        ok = bodies != NULL;
        for (int32_t i = 0; ok && i < nmo_engine_physics_object_count(engine); i++) {
            nmo_engine_physics_object_t object;
            float m[16];
            if (!nmo_engine_physics_object_at(engine, i, &object) || object.fixed ||
                !nmo_engine_entity_world_matrix(engine, object.entity, m)) {
                continue;
            }
            const char *name = nmo_engine_object_name(engine, object.entity);
            yyjson_mut_val *body = yyjson_mut_arr_add_arr(doc, bodies);
            ok = body != NULL && yyjson_mut_arr_add_uint(doc, body, object.entity) &&
                 yyjson_mut_arr_add_strcpy(doc, body, name != NULL ? name : "") &&
                 yyjson_mut_arr_add_real(doc, body, m[12]) &&
                 yyjson_mut_arr_add_real(doc, body, m[13]) &&
                 yyjson_mut_arr_add_real(doc, body, m[14]);
            for (int k = 0; ok && control->bodies > 1 && k < 11; k++) {
                if (k % 4 != 3) {
                    ok = yyjson_mut_arr_add_real(doc, body, m[k]);
                }
            }
        }
    }
    return ok;
}

static bool run_control_snapshot(nmo_engine_t *engine, const run_args_t *args, const run_state_t *state,
                                 const run_control_t *control, const run_steer_t *steer)
{
    yyjson_mut_doc *doc = yyjson_mut_doc_new(NULL);
    if (doc == NULL) {
        return false;
    }
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    bool ok = root != NULL && yyjson_mut_obj_add_uint(doc, root, "frame", nmo_engine_frame(engine)) &&
              yyjson_mut_obj_add_real(doc, root, "time_ms", nmo_engine_time(engine));
    yyjson_mut_val *gameplay = yyjson_mut_obj_add_obj(doc, root, "gameplay");
    ok = ok && gameplay != NULL && yyjson_mut_obj_add_uint(doc, gameplay, "deaths", state->deaths) &&
         yyjson_mut_obj_add_uint(doc, gameplay, "death_frame", state->death_frame) &&
         yyjson_mut_obj_add_uint(doc, gameplay, "checkpoints", state->checkpoints) &&
         yyjson_mut_obj_add_bool(doc, gameplay, "finished", state->finished);
    if (ok && control->has_grounded) {
        yyjson_mut_val *grounded = yyjson_mut_obj_add_arr(doc, gameplay, "grounded");
        ok = grounded != NULL;
        for (int k = 0; ok && k < 3; k++) {
            ok = yyjson_mut_arr_add_real(doc, grounded, control->grounded[k]);
        }
    }
    ok = ok && run_control_world(doc, root, engine, control, steer);
    yyjson_mut_val *entities = yyjson_mut_obj_add_arr(doc, root, "entities");
    ok = ok && entities != NULL;
    for (size_t i = 0; ok && i < nmo_engine_entity_count(engine); i++) {
        nmo_object_id_t id = nmo_engine_entity_id(engine, i);
        const char *name = nmo_engine_object_name(engine, id);
        float matrix[16];
        if (!run_observe_matches(args->observe, name) ||
            !nmo_engine_entity_world_matrix(engine, id, matrix)) {
            continue;
        }
        yyjson_mut_val *item = yyjson_mut_arr_add_obj(doc, entities);
        ok = item != NULL && yyjson_mut_obj_add_uint(doc, item, "id", id) &&
             yyjson_mut_obj_add_strcpy(doc, item, "name", name) &&
             yyjson_mut_obj_add_bool(doc, item, "visible", nmo_engine_object_is_visible(engine, id));
        yyjson_mut_val *pose = yyjson_mut_obj_add_arr(doc, item, "matrix");
        ok = ok && pose != NULL;
        for (int k = 0; ok && k < 16; k++) {
            ok = yyjson_mut_arr_add_real(doc, pose, matrix[k]);
        }
    }
    char *json = ok ? yyjson_mut_write(doc, 0, NULL) : NULL;
    ok = json != NULL && puts(json) >= 0 && fflush(stdout) == 0;
    free(json);
    yyjson_mut_doc_free(doc);
    return ok;
}

/* A line of stdin without its end, however long; NULL at the end of the input or on OOM */
static char *run_control_line(void)
{
    size_t length = 0, capacity = 64;
    char *line = (char *)malloc(capacity);
    int c = EOF;
    while (line != NULL && (c = fgetc(stdin)) != EOF && c != '\n') {
        if (length + 2 > capacity) {
            char *grown = (char *)realloc(line, capacity * 2);
            if (grown == NULL) {
                free(line);
                return NULL;
            }
            line = grown;
            capacity *= 2;
        }
        line[length++] = (char)c;
    }
    if (line == NULL || (c == EOF && length == 0)) {
        free(line);
        return NULL;
    }
    if (length > 0 && line[length - 1] == '\r') {
        length--;
    }
    line[length] = '\0';
    return line;
}

/* The points of a steer command in place of the last one's; none for NULL */
static bool run_control_steer(run_steer_t *steer, const char *points)
{
    run_steer_t next = {0};
    if (points != NULL) {
        size_t length = strlen(points);
        char *spec = (char *)malloc(length + 3);
        if (spec == NULL) {
            return false;
        }
        memcpy(spec, points, length);
        memcpy(spec + length, "@0", 3);
        bool ok = run_parse_steer(spec, &next);
        free(spec);
        if (!ok) {
            return false;
        }
    }
    next.objects = steer->objects;
    next.ids = steer->ids;
    next.log = steer->log;
    steer->ids = NULL;
    run_free_steer(steer);
    *steer = next;
    return true;
}

static bool run_control_fork(const char *in, const char *out)
{
#ifdef RUN_CONTROL_FORK
    fflush(stdout);
    signal(SIGCHLD, SIG_IGN); /* a copy that ends is not waited for */
    pid_t child = fork();
    if (child < 0) {
        fprintf(stderr, "Error: cannot fork\n");
        return false;
    }
    if (child == 0 && (freopen(in, "r", stdin) == NULL || freopen(out, "w", stdout) == NULL)) {
        _exit(3);
    }
    return true;
#else
    (void)in;
    (void)out;
    fprintf(stderr, "Error: control cannot fork on this platform\n");
    return false;
#endif
}

/* The arrow keys a step command holds, held: again each frame, since a window lets go of the
   keys its keyboard does not hold */
static void run_control_keys(nmo_engine_t *engine, const run_control_t *control)
{
    const char *arrows[] = {"Up", "Down", "Left", "Right"};
    for (int k = 0; k < 4; k++) {
        uint32_t key = nmo_run_key_code(arrows[k], strlen(arrows[k]));
        nmo_engine_set_key(engine, key, (control->keys & (1u << k)) != 0);
    }
}

/* The frames a command asks for; 0 for one that asks for none, -1 for none known */
/* A steer command's points, with the pace before them if one is given, begun */
static bool run_control_start(run_control_t *control, run_steer_t *steer, const char *points,
                              unsigned pass)
{
    float pace = 0.0f;
    int paced = 0;
    if (sscanf(points, "pace=%f %n", &pace, &paced) == 1 && paced > 0) {
        points += paced;
    }
    if (pace < 0.0f || pace > 4.0f || steer->objects == NULL || !run_control_steer(steer, points)) {
        return false;
    }
    steer->pace = pace;
    /* it starts at its first point, moving as the object does now */
    steer->placed = control->ball != 0;
    steer->x = control->before[0];
    steer->y = control->before[1];
    steer->z = control->before[2];
    steer->err_ahead = 0.0f;
    steer->err_right = 0.0f;
    control->steering = true;
    control->pass = pass;
    return true;
}

/* probe COUNT AFTER KEYS,KEYS,... POINTS: for each KEYS, a copy of the game holds them for COUNT
   frames and then steers through POINTS for up to AFTER, tells in a line where that left it, and
   ends. The game itself waits for them all, having run no frame. In a copy, the frames it is to
   run first; in the game, 0; -1 when the command is not one. */
static int run_control_probe(nmo_engine_t *engine, run_control_t *control, run_steer_t *steer,
                             const run_state_t *state, char *text)
{
#ifdef RUN_CONTROL_FORK
    char *end = NULL;
    unsigned long count = strtoul(text, &end, 10);
    if (end == text) {
        return -1;
    }
    text = end;
    unsigned long after = strtoul(text, &end, 10);
    if (end == text || count < 1 || count > 10000 || after > 10000) {
        return -1;
    }
    while (*end == ' ') {
        end++;
    }
    char *keys = end, *points = strchr(end, ' ');
    if (points == NULL) {
        return -1;
    }
    *points++ = '\0';
    size_t copies = 1;
    for (const char *c = keys; *c != '\0'; c++) {
        copies += *c == ',';
    }
    /* The copies are waited for by a pipe each holds open till it ends: copies made by fork
       commands are the game's children too, and go on, so waiting for children would not do. */
    int ended[2];
    if (pipe(ended) != 0) {
        return -1;
    }
    signal(SIGCHLD, SIG_IGN);
    fflush(stdout);
    size_t made = 0;
    bool ok = true;
    for (char *item = keys; ok && made < copies; made++) {
        unsigned long mask = strtoul(item, &end, 10);
        ok = end != item && mask <= 15 && (*end == ',' || *end == '\0');
        if (!ok) {
            break;
        }
        pid_t child = fork();
        if (child == 0) {
            close(ended[0]);
            control->probe = 1;
            control->probe_index = (int)made;
            control->probe_after = (unsigned)after;
            control->probe_deaths = state->deaths;
            control->probe_points = run_strndup(points, strlen(points));
            run_control_steer(steer, NULL);
            control->steering = false;
            control->keys = (unsigned)mask;
            run_control_keys(engine, control);
            return (int)count;
        }
        ok = child > 0;
        item = *end == ',' ? end + 1 : end;
    }
    close(ended[1]);
    char byte;
    while (read(ended[0], &byte, 1) > 0) {
    }
    close(ended[0]);
    return ok ? 0 : -1;
#else
    (void)engine;
    (void)control;
    (void)steer;
    (void)state;
    (void)text;
    fprintf(stderr, "Error: control cannot probe on this platform\n");
    return -1;
#endif
}

/* In a probe's copy, between its two parts and at its end: the frames it steers on for, or its
   line told and the copy ended */
static int run_control_probed(nmo_engine_t *engine, const run_state_t *state, run_control_t *control,
                              run_steer_t *steer)
{
#ifdef RUN_CONTROL_FORK
    if (control->probe == 1 && control->probe_after > 0 && state->deaths == control->probe_deaths &&
        !state->finished && control->probe_points != NULL &&
        run_control_start(control, steer, control->probe_points, 0)) {
        control->probe = 2;
        return (int)control->probe_after;
    }
    printf("{\"probe\":%d,\"frame\":%llu,\"deaths\":%llu,\"checkpoints\":%llu,\"finished\":%s,"
           "\"at\":[%.4f,%.4f,%.4f],\"speed\":%.5f,\"velocity\":[%.5f,%.5f,%.5f]}\n",
           control->probe_index, (unsigned long long)nmo_engine_frame(engine),
           (unsigned long long)state->deaths, (unsigned long long)state->checkpoints,
           state->finished ? "true" : "false", (double)control->at[0], (double)control->at[1],
           (double)control->at[2],
           (double)hypotf(control->at[0] - control->before[0], control->at[2] - control->before[2]),
           (double)(control->at[0] - control->before[0]),
           (double)(control->at[1] - control->before[1]),
           (double)(control->at[2] - control->before[2]));
    fflush(stdout);
    _exit(0);
#else
    (void)engine;
    (void)state;
    (void)control;
    (void)steer;
    return -1;
#endif
}

static int run_control_command(nmo_engine_t *engine, run_control_t *control, run_steer_t *steer,
                               const run_state_t *state, char *line)
{
    unsigned count = 0, mask = 0, pass = 0;
    int used = 0;
    char extra;
    if (strncmp(line, "fork ", 5) == 0) {
        char *in = line + 5, *out = strchr(in, ' ');
        if (out == NULL) {
            return -1;
        }
        *out++ = '\0';
        return run_control_fork(in, out) ? 0 : -1;
    }
    if (sscanf(line, "bodies %u %c", &mask, &extra) == 1 && mask <= 2) {
        control->bodies = mask;
        return 0;
    }
    if (strncmp(line, "probe ", 6) == 0) {
        return run_control_probe(engine, control, steer, state, line + 6);
    }
    if (sscanf(line, "steer %u %u %n", &count, &pass, &used) == 2 && used > 0) {
        if (count < 1 || count > 10000 || pass > 255 ||
            !run_control_start(control, steer, line + used, pass)) {
            return -1;
        }
        return (int)count;
    }
    if (sscanf(line, "step %u %u %c", &count, &mask, &extra) != 2 || count > 10000 || mask > 15) {
        return -1;
    }
    run_control_steer(steer, NULL);
    control->steering = false;
    control->keys = mask;
    run_control_keys(engine, control);
    return (int)count;
}

static int run_control_request(nmo_engine_t *engine, const run_args_t *args, const run_state_t *state,
                               run_control_t *control, run_steer_t *steer)
{
    if (control->probe != 0) {
        return run_control_probed(engine, state, control, steer);
    }
    for (;;) {
        if (!run_control_snapshot(engine, args, state, control, steer)) {
            return -1;
        }
        char *line = run_control_line();
        if (line == NULL || strcmp(line, "quit") == 0) {
            free(line);
            return 0;
        }
        int frames = run_control_command(engine, control, steer, state, line);
        free(line);
        if (frames < 0) {
            fprintf(stderr, "Error: control expects step COUNT(0..10000) MASK(0..15), "
                            "steer COUNT(1..10000) PASS(0..255) [pace=F(0..4)] POINTS, "
                            "probe COUNT AFTER KEYS,... POINTS, bodies 0|1|2, fork IN OUT, or quit\n");
        }
        if (frames != 0) {
            return frames;
        }
    }
}

static bool run_add_failure(nmo_cli_record_t *rec, const nmo_engine_t *engine)
{
    nmo_engine_event_t event;
    bool failed = nmo_engine_failure(engine, &event);
    if (!nmo_cli_record_bool(rec, "failed", "Failed", failed)) {
        return false;
    }
    if (!failed) {
        return true;
    }
    nmo_cli_record_t *failure = nmo_cli_record_object(rec, "failure");
    char *behavior = event.behavior_id != 0 ? run_label_dup(engine, event.behavior_id) : NULL;
    char *object = event.object_id != 0 ? run_label_dup(engine, event.object_id) : NULL;
    bool ok = failure != NULL && (event.behavior_id == 0 || behavior != NULL) &&
              (event.object_id == 0 || object != NULL) &&
              nmo_cli_record_str(failure, "kind", "Failure kind", nmo_engine_event_kind_name(event.kind)) &&
              nmo_cli_record_uint(failure, "frame", "Failure frame", event.frame) &&
              nmo_cli_record_real(failure, "time_ms", NULL, event.time, "%.3f") &&
              nmo_cli_record_uint(failure, "behavior_id", NULL, event.behavior_id) &&
              nmo_cli_record_uint(failure, "object_id", NULL, event.object_id) &&
              nmo_cli_record_int(failure, "result", "Failure result", event.result);
    if (ok && behavior != NULL) {
        ok = nmo_cli_record_str(failure, "behavior", "Failure behavior", behavior);
    }
    if (ok && object != NULL) {
        ok = nmo_cli_record_str(failure, "object", "Failure object", object);
    }
    free(behavior);
    free(object);
    return ok;
}

static bool run_add_unknown(nmo_cli_record_t *rec, const run_state_t *state)
{
    nmo_cli_record_array_t *list =
        nmo_cli_record_array(rec, "unknown_blocks", "Building blocks without a function");
    if (list == NULL) {
        return false;
    }
    nmo_cli_record_array_omit_empty(list);
    for (size_t i = 0; i < state->unknown_count; i++) {
        const run_unknown_t *u = &state->unknown[i];
        const nmo_script_node_t *node = nmo_engine_script_node(state->engine, u->first_behavior);
        const char *name = node != NULL && node->prototype_name != NULL ? node->prototype_name
                                                                         : "?";
        char guid[NMO_GUID_STRING_SIZE];
        nmo_guid_format(u->prototype, guid, sizeof(guid));
        nmo_cli_record_t *item = nmo_cli_record_new();
        bool ok = item != NULL && nmo_cli_record_str(item, "prototype", NULL, name) &&
                  nmo_cli_record_guid(item, "guid", NULL, u->prototype) &&
                  nmo_cli_record_uint(item, "executions", NULL, u->count) &&
                  nmo_cli_record_set_summary_fmt(item, "  %s %s: %llu execution%s", name, guid,
                                                 (unsigned long long)u->count,
                                                 u->count == 1 ? "" : "s");
        if (!ok || !nmo_cli_record_array_add(list, item)) {
            if (!ok) {
                nmo_cli_record_free(item);
            }
            return false;
        }
    }
    return true;
}

/* The operations asked for with no function for their types: their outputs never changed */
static bool run_add_missing_operations(nmo_cli_record_t *rec, const nmo_engine_t *engine)
{
    nmo_cli_record_array_t *list =
        nmo_cli_record_array(rec, "missing_operations", "Operations without a function");
    if (list == NULL) {
        return false;
    }
    nmo_cli_record_array_omit_empty(list);
    size_t count = 0;
    const nmo_engine_missing_operation_t *missing = nmo_engine_missing_operations(engine, &count);
    for (size_t i = 0; i < count; i++) {
        const nmo_engine_missing_operation_t *m = &missing[i];
        nmo_cli_record_t *item = nmo_cli_record_new();
        bool ok = item != NULL && nmo_cli_record_str(item, "operation", NULL, m->operation_name) &&
                  nmo_cli_record_guid(item, "guid", NULL, m->operation) &&
                  nmo_cli_record_str(item, "result", NULL, m->result_name) &&
                  (m->input1_name == NULL || nmo_cli_record_str(item, "input1", NULL, m->input1_name)) &&
                  (m->input2_name == NULL || nmo_cli_record_str(item, "input2", NULL, m->input2_name)) &&
                  nmo_cli_record_uint(item, "runs", NULL, m->count) &&
                  nmo_cli_record_set_summary_fmt(item, "  %s: %s <- %s, %s: %u run%s", m->operation_name,
                                                 m->result_name, m->input1_name != NULL ? m->input1_name : "None",
                                                 m->input2_name != NULL ? m->input2_name : "None", m->count,
                                                 m->count == 1u ? "" : "s");
        if (!ok || !nmo_cli_record_array_add(list, item)) {
            if (!ok) {
                nmo_cli_record_free(item);
            }
            return false;
        }
    }
    return true;
}

static bool run_add_active_scripts(nmo_cli_record_t *rec, const nmo_engine_t *engine)
{
    nmo_cli_record_array_t *list =
        nmo_cli_record_array(rec, "active_scripts", "Active scripts");
    if (list == NULL) {
        return false;
    }
    /* The scripts of every file the engine runs, loaded ones too */
    int32_t count = nmo_engine_script_count(engine);
    for (int32_t i = 0; i < count; i++) {
        nmo_object_id_t id = nmo_engine_script_id(engine, i);
        if (!nmo_engine_behavior_is_active(engine, id)) {
            continue;
        }
        const char *name = nmo_engine_object_name(engine, id);
        char *label = run_label_dup(engine, id);
        nmo_cli_record_t *item = nmo_cli_record_new();
        bool ok = label != NULL && item != NULL &&
                  nmo_cli_record_uint(item, "id", NULL, id) &&
                  nmo_cli_record_str(item, "name", NULL, name != NULL ? name : "") &&
                  nmo_cli_record_set_summary_fmt(item, "  %s", label);
        free(label);
        if (!ok || !nmo_cli_record_array_add(list, item)) {
            if (!ok) {
                nmo_cli_record_free(item);
            }
            return false;
        }
    }
    return true;
}

static const char *run_start_name(nmo_engine_start_mode_t mode)
{
    switch (mode) {
    case NMO_ENGINE_START_ALL: return "all";
    case NMO_ENGINE_START_NONE: return "none";
    default: return "scene";
    }
}

/*
 * Where a run shows its frames: a window (--window, --shot; the view, in a
 * build that has one) or memory (--headless; the software renderer, in a
 * build with nmo_render). A build without one never has it
 * (run_parse_args refuses the options), and these do nothing.
 */
typedef struct run_window {
#ifdef NMO_HAS_VIEW
    nmo_view_t *view;
#endif
#ifdef NMO_HAS_RENDER_SOFT
    nmo_render_t *render; /* --headless: the frames drawn in memory */
#endif
    bool none;
} run_window_t;

#ifdef NMO_HAS_VIEW
/*
 * The player's loop (CGamePlayer, CKTimeManager): wait out the frame rate
 * limit when the game set one (vertical sync paces the others), then step
 * by the time that passed.
 */
static float run_real_time_delta(nmo_engine_t *engine, nmo_view_t *view, double *last_frame)
{
    nmo_engine_time_settings_t settings;
    nmo_engine_time_settings(engine, &settings);
    double now = nmo_view_time(view);
    if ((settings.limit_options & 0x40u) != 0 && settings.frame_rate_limit > 0.0f) {
        double wait = 1000.0 / settings.frame_rate_limit - (now - *last_frame);
        if (wait > 0.0) {
            nmo_view_wait(view, wait);
            now = nmo_view_time(view);
        }
    }
    float elapsed = (float)(now - *last_frame);
    *last_frame = now;
    return elapsed;
}

/*
 * A window stepping a fixed time a frame (--delta, --shot) shows each frame
 * for that long, so that it plays at the game's own speed rather than at
 * the display's refresh rate, evenly.
 */
static void run_pace(nmo_view_t *view, float delta, double *last_frame)
{
    double now = nmo_view_time(view);
    double wait = (double)delta - (now - *last_frame);
    if (wait > 0.0) {
        nmo_view_wait(view, wait);
        *last_frame += (double)delta;
    } else {
        *last_frame = now; /* behind: start afresh rather than rush to catch up */
    }
}
#endif

/* Save the frame to `path`: the window as it shows it, or the frame drawn in memory */
static nmo_status_t run_window_save(run_window_t *window, const char *path)
{
#ifdef NMO_HAS_VIEW
    if (window->view != NULL) {
        return nmo_view_screenshot(window->view, path);
    }
#endif
#ifdef NMO_HAS_RENDER_SOFT
    if (window->render != NULL) {
        int width = 0, height = 0;
        nmo_render_frame_size(window->render, &width, &height);
        return nmo_render_screenshot(window->render, width, height, path);
    }
#endif
    (void)window;
    (void)path;
    return NMO_ERR_INVALID_STATE;
}

/* Save the frame if the --shot list names frame `frame`: FILE@FRAME,... */
static void run_take_shots(run_window_t *window, const char *shots, uint64_t frame)
{
    for (const char *item = shots; item != NULL && *item != '\0';) {
        const char *end = strchr(item, ',');
        size_t length = end != NULL ? (size_t)(end - item) : strlen(item);
        const char *at = memchr(item, '@', length);
        if (at != NULL && strtoull(at + 1, NULL, 10) == frame) {
            char *path = run_strndup(item, (size_t)(at - item));
            if (path != NULL && run_window_save(window, path) != NMO_OK) {
                fprintf(stderr, "Error: Could not save %s\n", path);
            }
            free(path);
        }
        item = end != NULL ? end + 1 : NULL;
    }
}

static nmo_status_t run_window_open(nmo_engine_t *engine, const char *title, const run_args_t *args,
                                    run_window_t **out_window)
{
    (void)engine;
    (void)title;
    run_window_t *window = (run_window_t *)calloc(1, sizeof(*window));
    *out_window = window;
    if (window == NULL) {
        return NMO_ERR_NOMEM;
    }
    nmo_status_t status = NMO_ERR_INVALID_STATE;
#ifdef NMO_HAS_RENDER_SOFT
    if (args->headless) {
#ifdef NMO_HAS_RENDER_GPU
        status = args->renderer == RUN_RENDERER_GPU
                     ? nmo_render_create_gpu_offscreen(engine, &window->render)
                     : nmo_render_create_soft(engine, &window->render);
#else
        status = nmo_render_create_soft(engine, &window->render);
#endif
        nmo_render_set_mipmaps(window->render, args->mipmaps);
    }
#endif
#ifdef NMO_HAS_VIEW
    if (!args->headless) {
        nmo_view_renderer_t renderer =
            args->renderer == RUN_RENDERER_GPU  ? NMO_VIEW_RENDERER_GPU
            : args->renderer == RUN_RENDERER_GL ? NMO_VIEW_RENDERER_GL
            : args->renderer == RUN_RENDERER_GL3  ? NMO_VIEW_RENDERER_GL3
            : args->renderer == RUN_RENDERER_SOFT ? NMO_VIEW_RENDERER_SOFT
            /* the default: the richest the build has */
            : nmo_view_has_renderer(NMO_VIEW_RENDERER_GL3)  ? NMO_VIEW_RENDERER_GL3
            : nmo_view_has_renderer(NMO_VIEW_RENDERER_GL)   ? NMO_VIEW_RENDERER_GL
                                                             : NMO_VIEW_RENDERER_SOFT;
        status = nmo_view_open_with(engine, title, 2, renderer, &window->view);
        if (status == NMO_ERR_NOT_SUPPORTED) {
            fprintf(stderr, "Error: This build's view has no such renderer\n");
        }
        nmo_view_set_mipmaps(window->view, args->mipmaps);
    }
#endif
    (void)args;
    if (status != NMO_OK) {
        free(window);
        *out_window = NULL;
    }
    return status;
}

static void run_window_close(run_window_t *window)
{
    if (window == NULL) {
        return;
    }
#ifdef NMO_HAS_VIEW
    nmo_view_close(window->view);
#endif
#ifdef NMO_HAS_RENDER_SOFT
    nmo_render_destroy(window->render);
#endif
    free(window);
}

static double run_window_time(const run_window_t *window)
{
#ifdef NMO_HAS_VIEW
    if (window != NULL && window->view != NULL) {
        return nmo_view_time(window->view);
    }
#endif
    (void)window;
    return 0.0;
}

/* Pass the window's input to the engine; false once it is closed */
static bool run_window_poll(run_window_t *window)
{
#ifdef NMO_HAS_VIEW
    if (window->view != NULL) {
        return nmo_view_poll(window->view);
    }
#endif
    (void)window;
    return true;
}

static nmo_status_t run_window_step(nmo_engine_t *engine, run_window_t *window, const run_args_t *args,
                                   float delta, double *last_frame)
{
#ifdef NMO_HAS_VIEW
    if (window->view != NULL) {
        if (args->real_time) {
            return nmo_engine_step_elapsed(engine, run_real_time_delta(engine, window->view, last_frame));
        }
        run_pace(window->view, delta, last_frame);
    }
#endif
    (void)window;
    (void)args;
    (void)last_frame;
    return nmo_engine_step(engine, delta);
}

/* Draw the frame, play its sounds and save the shots it is in. In memory only the shots are
   drawn. */
static nmo_status_t run_window_show(run_window_t *window, nmo_engine_t *engine, const run_args_t *args)
{
    nmo_status_t status = NMO_OK;
#ifdef NMO_HAS_VIEW
    if (window->view != NULL) {
        status = nmo_view_draw(window->view);
        if (!args->mute) {
            nmo_view_play_sounds(window->view);
        }
    }
#endif
    run_take_shots(window, args->shots, nmo_engine_frame(engine));
    return status;
}

static int run_execute(nmo_cmd_ctx_t *ctx, const run_args_t *args)
{
    nmo_engine_options_t options = nmo_engine_options_default();
    options.unknown_block = args->unknown;
    options.max_iterations = (int32_t)args->max_iterations;
    options.random_seed = args->seed;
    options.fail_on = args->strict ? NMO_ENGINE_FAIL_ALL : 0;

    nmo_engine_t *engine = NULL;
    nmo_status_t status = nmo_engine_create(ctx->workspace, &options, &engine);
    /* The block packs, as a player loads the building block DLLs */
    if (status == NMO_OK) {
        status = nmo_bb_virtools_register(engine);
    }
    if (status == NMO_OK) {
        status = nmo_bb_physics_register(engine);
    }
    if (status == NMO_OK) {
        status = nmo_bb_terratools_register(engine);
    }
    if (status != NMO_OK) {
        fprintf(stderr, "Error: Failed to create the behavior engine (%s)\n",
                nmo_error_string(status));
        nmo_engine_destroy(engine);
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }
#ifdef NMO_HAS_PHYSICS_IVP
    nmo_physics_ivp_t *physics = NULL;
    if (args->physics_ivp && nmo_physics_ivp_attach(engine, &physics) != NMO_OK) {
        fprintf(stderr, "Error: Out of memory\n");
        nmo_engine_destroy(engine);
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }
#endif
    run_window_t *window = NULL;
    if ((args->window || args->headless) &&
        run_window_open(engine, ctx->file_path, args, &window) != NMO_OK) {
#ifdef NMO_HAS_PHYSICS_IVP
        nmo_physics_ivp_detach(physics);
#endif
        nmo_engine_destroy(engine);
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }
    const nmo_script_model_t *model = nmo_engine_script_model(engine);
    /* A window or headless run without --write saves into a temporary folder */
    nmo_run_files_t files;
    bool files_ok = nmo_run_files_init(&files, ctx->file_path, args->path, args->write,
                                       args->window || args->headless);
    nmo_run_files_attach(&files, engine);
    if (!files_ok || !nmo_run_set_registry(engine, args->registry) ||
        !nmo_run_add_paths(engine)) {
        fprintf(stderr, "Error: Out of memory\n");
#ifdef NMO_HAS_PHYSICS_IVP
        nmo_physics_ivp_detach(physics);
#endif
        nmo_engine_destroy(engine);
        nmo_run_files_release(&files);
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = nmo_cli_record_new();
    run_state_t state = {.model = model, .engine = engine, .args = args, .ok = rec != NULL};
    if (state.ok) {
        state.events = nmo_cli_record_array(rec, "events", NULL);
        state.ok = state.events != NULL;
    }
    if (state.ok) {
        nmo_cli_record_array_omit_heading(state.events);
    }
    nmo_engine_set_trace(engine, run_trace, &state);

    int exit_code = NMO_CLI_EXIT_SUCCESS;
    status = nmo_engine_start(engine, args->start);
    if (status == NMO_OK && args->script_id != 0) {
        status = nmo_engine_activate_script(engine, args->script_id, true, true);
        if (status == NMO_ERR_NOT_FOUND) {
            fprintf(stderr, "Error: #%u is not a script\n", args->script_id);
            exit_code = NMO_CLI_EXIT_ARG_ERROR;
        }
    }
    long key_count = args->keys != NULL ? nmo_run_parse_keys(args->keys, NULL) : 0;
    nmo_run_key_t *keys = key_count > 0 ? (nmo_run_key_t *)calloc((size_t)key_count, sizeof(nmo_run_key_t))
                                    : NULL;
    if (key_count > 0 && keys == NULL) {
        status = NMO_ERR_NOMEM;
    } else if (keys != NULL) {
        nmo_run_parse_keys(args->keys, keys);
    }
    long message_count = args->messages != NULL ? run_parse_messages(args->messages, NULL) : 0;
    run_message_t *messages = message_count > 0
                                  ? (run_message_t *)calloc((size_t)message_count, sizeof(run_message_t))
                                  : NULL;
    if ((message_count > 0 && messages == NULL) ||
        (messages != NULL && run_parse_messages(args->messages, messages) != message_count)) {
        status = NMO_ERR_NOMEM;
    }
    run_steer_t steer = {0};
    if (args->steer != NULL && !run_parse_steer(args->steer, &steer)) {
        status = NMO_ERR_NOMEM;
    }
    steer.objects = args->steer_objects;
    if (steer.objects != NULL) {
        size_t names = 1;
        for (const char *c = steer.objects; *c != '\0'; c++) {
            names += *c == ',';
        }
        steer.ids = (nmo_object_id_t *)calloc(names, sizeof(nmo_object_id_t)); /* NULL: looked up each frame */
    }
    FILE *physics_log = NULL;
    if (status == NMO_OK && args->physics_log != NULL) {
        physics_log = fopen(args->physics_log, "w");
        if (physics_log == NULL) {
            fprintf(stderr, "Error: cannot write %s\n", args->physics_log);
            status = NMO_ERR_INVALID_ARGUMENT;
        } else {
            fputs("frame,id,name,m0,m1,m2,m3,m4,m5,m6,m7,m8,m9,m10,m11,m12,m13,m14,m15\n", physics_log);
        }
    }
    if (status == NMO_OK && args->steer_log != NULL) {
        steer.log = fopen(args->steer_log, "w");
        if (steer.log == NULL) {
            fprintf(stderr, "Error: cannot write %s\n", args->steer_log);
            status = NMO_ERR_INVALID_ARGUMENT;
        } else {
            fputs("frame,x,y,z,speed,next,up,down,left,right,object_id,object_name\n", steer.log);
        }
    }
    if (status == NMO_OK && args->record_uses != NULL) {
        state.uses = run_uses_create();
        if (state.uses == NULL) {
            status = NMO_ERR_NOMEM;
        }
    }
    run_lua_t *lua = NULL;
    if (status == NMO_OK && args->lua != NULL) {
        lua = run_lua_open(args->lua, args->lua_args, args->lua_arg_count, engine);
        if (lua == NULL) {
            status = NMO_ERR_INVALID_ARGUMENT;
        }
    }
    double last_frame = run_window_time(window);
    run_control_t control = {0};
    for (uint32_t f = 0;
         status == NMO_OK &&
         (args->control || f < args->frames || (args->window && !args->frames_given));
         f++) {
        if (args->control && control.remaining == 0) {
            control.remaining = run_control_request(engine, args, &state, &control, &steer);
            if (control.remaining <= 0) {
                if (control.remaining < 0) {
                    status = NMO_ERR_INVALID_ARGUMENT;
                }
                break;
            }
        }
        /* Release steering once, before collecting this frame's player
           input. Later frames must leave the player's arrow keys alone. */
        if (steer.points != NULL && f > steer.last && f - steer.last == 1) {
            const char *const arrows[] = {"Up", "Down", "Left", "Right"};
            for (int k = 0; k < 4; k++) {
                nmo_engine_set_key(engine, nmo_run_key_code(arrows[k], strlen(arrows[k])), false);
            }
        }
        if (window != NULL && !run_window_poll(window)) {
            break;
        }
        run_send_messages(engine, messages, message_count, f);
        nmo_run_apply_keys(engine, keys, key_count, f);
        if (args->control && !control.steering) {
            run_control_keys(engine, &control);
        }
        if (steer.points != NULL) {
            run_steer_frame(engine, &steer, f);
        }
        uint64_t deaths_before = state.deaths, checkpoints_before = state.checkpoints;
        status = window != NULL ? run_window_step(engine, window, args, args->delta_ms, &last_frame)
                                : nmo_engine_step(engine, args->delta_ms);
        /* A command ends at the native terminal event, before automatic respawn
         * can hide the failed attempt from an interactive authoring client, and
         * where its steering was to take the object. */
        if (args->control) {
            control.remaining--;
            run_control_track(engine, &control, &steer);
            if (state.deaths != deaths_before || state.checkpoints != checkpoints_before ||
                state.finished || run_control_arrived(&control, &steer)) {
                control.remaining = 0;
            }
        }
        if (status == NMO_OK && physics_log != NULL && !run_log_physics(physics_log, engine)) {
            status = NMO_ERR_INVALID_ARGUMENT;
        }
        if (status == NMO_OK && window != NULL) {
            status = run_window_show(window, engine, args);
        }
        if (status == NMO_OK && nmo_engine_exit_requested(engine)) {
            break; /* the player quits after the frame */
        }
        if (status == NMO_OK && lua != NULL && !run_lua_frame(lua, f)) {
            break; /* the script stopped the run, or failed */
        }
    }
    if (state.uses != NULL) {
        if (!run_uses_write(state.uses, args->record_uses) && exit_code == NMO_CLI_EXIT_SUCCESS) {
            exit_code = NMO_CLI_EXIT_IO_ERROR;
        }
        run_uses_free(state.uses);
        state.uses = NULL;
    }
    if (lua != NULL) {
        if (status == NMO_OK && !run_lua_failed(lua)) {
            (void)run_lua_end(lua);
        }
        if (run_lua_failed(lua) && exit_code == NMO_CLI_EXIT_SUCCESS) {
            exit_code = NMO_CLI_EXIT_STRICT_FAILURE;
        }
        run_lua_close(lua);
        lua = NULL;
    }
    free(keys);
    run_free_steer(&steer);
    if (steer.log != NULL) {
        bool failed = ferror(steer.log) != 0;
        if (fclose(steer.log) != 0 || failed) {
            fprintf(stderr, "Error: cannot finish writing %s\n", args->steer_log);
            status = NMO_ERR_INVALID_ARGUMENT;
        }
    }
    if (physics_log != NULL && fclose(physics_log) != 0) {
        fprintf(stderr, "Error: cannot finish writing %s\n", args->physics_log);
        status = NMO_ERR_INVALID_ARGUMENT;
    }
    for (long i = 0; messages != NULL && i < message_count; i++) {
        free(messages[i].name);
        free(messages[i].recipient);
    }
    free(messages);
    if (status != NMO_OK && exit_code == NMO_CLI_EXIT_SUCCESS) {
        if (status == NMO_ERR_VALIDATION_FAILED && nmo_engine_failure(engine, NULL)) {
            exit_code = NMO_CLI_EXIT_STRICT_FAILURE;
        } else {
            fprintf(stderr, "Error: Behavior engine failed (%s)\n", nmo_error_string(status));
            exit_code = NMO_CLI_EXIT_INTERNAL_ERROR;
        }
    }
    nmo_engine_set_trace(engine, NULL, NULL);

    bool report = exit_code == NMO_CLI_EXIT_SUCCESS || exit_code == NMO_CLI_EXIT_STRICT_FAILURE;
    bool ok = state.ok && report;
    ok = ok && nmo_cli_record_uint(rec, "frames", "Frames", nmo_engine_frame(engine));
    ok = ok && nmo_cli_record_real(rec, "delta_ms", "Frame time (ms)", args->delta_ms, "%.3f");
    ok = ok && nmo_cli_record_real(rec, "time_ms", "Time (ms)", nmo_engine_time(engine), "%.3f");
    ok = ok && nmo_cli_record_str(rec, "start", "Start", args->script_id != 0
                                                          ? "script"
                                                          : run_start_name(args->start));
    ok = ok && nmo_cli_record_uint(rec, "block_executions", "Building block executions",
                                   state.executions);
    ok = ok && nmo_cli_record_bool(rec, "exited", "Exited to system",
                                   nmo_engine_exit_requested(engine));
    ok = ok && run_add_failure(rec, engine);
    ok = ok && run_add_unknown(rec, &state);
    ok = ok && run_add_missing_operations(rec, engine);
    ok = ok && run_add_physics(rec, &state);
    ok = ok && run_add_observed(rec, &state);
    ok = ok && run_add_observed_arrays(rec, &state);
    ok = ok && run_add_active_scripts(rec, engine);

    if (report) {
        if (!ok) {
            nmo_cli_record_free(rec);
            rec = NULL;
        }
        int output_status = nmo_cmd_ctx_emit_record(ctx, rec, "behavior.run", 0, false);
        if (output_status != NMO_CLI_EXIT_SUCCESS) {
            exit_code = output_status;
        }
    } else {
        nmo_cli_record_free(rec);
    }
    free(state.unknown);
    run_window_close(window);
#ifdef NMO_HAS_PHYSICS_IVP
    nmo_physics_ivp_detach(physics);
#endif
    nmo_engine_destroy(engine);
    nmo_run_files_release(&files);
    return exit_code;
}

static bool run_parse_args(nmo_cmd_ctx_t *c, int argc, char **argv, bool expect_file,
                           run_args_t *out)
{
    static const nmo_opt_def_t opts[] = {
        {"--frames", "-n", NMO_OPT_UINT, "Frames to run (default: 1)"},
        {"--delta", NULL, NMO_OPT_FLOAT, "Frame time in ms (default: 16.667)"},
        {"--start", NULL, NMO_OPT_STRING, "Scripts to start: scene, all or none (default: scene)"},
        {"--script", "-s", NMO_OPT_UINT, "Start only this script (reset)"},
        {"--unknown", NULL, NMO_OPT_STRING,
         "Building blocks without a function: stop or pass (default: stop)"},
        {"--strict", NULL, NMO_OPT_FLAG,
         "Exit with code 3 on an unknown block, execution error or iteration limit"},
        {"--max-iterations", NULL, NMO_OPT_UINT, "Override iterations per graph (default: file budget, otherwise 8000)"},
        {"--seed", NULL, NMO_OPT_UINT, "Random seed (default: 1)"},
        {"--trace", "-t", NMO_OPT_FLAG, "Show links, operations and graphs too"},
        {"--keys", "-k", NMO_OPT_STRING,
         "Keys held down: KEY@FRAME[-FRAME],... (names like Space, or scan codes)"},
        {"--steer", NULL, NMO_OPT_STRING,
         "From FRAME (to FRAME), roll --steer-object through the points with the arrow keys, "
         "waiting at a point with a Y until it is that high, with an F for F more frames, and "
         "with a NAME until that object is within REACH of WX,WZ, run at flat out where F "
         "is rush, track narrow beams slowly where F is precision, and head for it N frames, "
         "reached or not (or till Y), where F is push:N: "
         "X,Z[,Y[,F[,NAME,WX,WZ,REACH]]];...@FRAME[-FRAME] (empty Y or F: none)"},
        {"--steer-object", NULL, NMO_OPT_STRING,
         "The objects --steer rolls: NAME,NAME,... (the first one shown)"},
        {"--steer-log", NULL, NMO_OPT_STRING,
         "Write the steered object's frames to a CSV file: frame, x, y, z, speed, the point "
         "it heads for, and the arrow keys held"},
        {"--physics-log", NULL, NMO_OPT_STRING,
         "Write movable physical bodies after every step: CSV frame, id, name, and 16 world matrix values"},
        {"--control", NULL, NMO_OPT_FLAG, "Pause for commands on stdin (step COUNT MASK, steer COUNT PASS POINTS, bodies 0|1|2, "
         "fork IN OUT, quit) and answer each with a JSON snapshot"},
        {"--observe", NULL, NMO_OPT_STRING, "Report final world matrices of named entities: NAME,NAME,..."},
        {"--observe-array", NULL, NMO_OPT_STRING, "Report the final cells of named data arrays: NAME,NAME,..."},
        {"--record-uses", NULL, NMO_OPT_STRING,
         "Write what blocks did at run time (messages sent and received, arrays their targets "
         "held) to a Lua file, by block path, for Model:annotate()"},
        {"--lua", NULL, NMO_OPT_STRING,
         "A Lua script whose on_frame(run) runs after each frame and on_end(run) after the last; "
         "an error in it fails the run (exit 3). Its arguments follow --"},
        {"--path", NULL, NMO_OPT_STRING,
         "Folder of the files the document loads, before its own folder"},
        {"--write", NULL, NMO_OPT_STRING,
         "Folder the files the document saves go to, read before the others (default: none; "
         "a window run saves into a temporary folder removed at the end); the only folder the "
         "file blocks change"},
        {"--message", NULL, NMO_OPT_STRING,
         "Messages the host sends: NAME@FRAME:OBJECT,... (before that frame steps)"},
        {"--registry", NULL, NMO_OPT_STRING,
         "Registry values the TT blocks read: KEY\\NAME=VALUE;..."},
        {"--physics", NULL, NMO_OPT_STRING,
         "Simulate the physics blocks: none or ivp (default: none; ivp when built with libivp)"},
        {"--window", "-w", NMO_OPT_FLAG,
         "Show the frames in a window and play with its keyboard and mouse, until it closes"},
        {"--shot", NULL, NMO_OPT_STRING, "Save the window at frames: FILE.png@FRAME,..."},
        {"--headless", NULL, NMO_OPT_FLAG,
         "Draw the --shot frames in memory with the software renderer, without a window"},
        {"--renderer", NULL, NMO_OPT_STRING,
         "Draw with gl, gl3 (OpenGL 3.3 core, OpenGL ES 3.0 or WebGL 2), gpu (an SDL GPU "
         "device: Metal or Vulkan) or soft (the software renderer, scaled to the window); "
         "default: the richest the build has in a window, soft headless"},
        {"--mute", NULL, NMO_OPT_FLAG, "Play no sound in the window"},
        {"--mipmaps", NULL, NMO_OPT_FLAG,
         "Mipmap every texture in the window but cutouts (default: only those CK mipmaps)"},
        {"--quiet", "-q", NMO_OPT_FLAG,
         "List no events, only the summary (the default for a window played until it closes)"},
    };
    enum { OPT_FRAMES, OPT_DELTA, OPT_START, OPT_SCRIPT, OPT_UNKNOWN, OPT_STRICT, OPT_MAX_ITER, OPT_SEED,
           OPT_TRACE, OPT_KEYS, OPT_STEER, OPT_STEER_OBJECT, OPT_STEER_LOG, OPT_PHYSICS_LOG, OPT_CONTROL, OPT_OBSERVE, OPT_OBSERVE_ARRAY, OPT_RECORD_USES, OPT_LUA, OPT_PATH, OPT_WRITE, OPT_MESSAGE, OPT_REGISTRY, OPT_PHYSICS,
           OPT_WINDOW, OPT_SHOT, OPT_HEADLESS, OPT_RENDERER, OPT_MUTE, OPT_MIPMAPS, OPT_QUIET, OPT_COUNT };

    nmo_opt_val_t vals[OPT_COUNT];
    const char *pos[8];
    nmo_opt_result_t result = NMO_OPT_RESULT(vals, pos);
    /* the arguments after "--" are the --lua script's */
    int split = argc;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--") == 0) {
            split = i;
            break;
        }
    }
    if (nmo_cmd_ctx_parse(c, split, argv, opts, OPT_COUNT, &result) != NMO_CLI_EXIT_SUCCESS) {
        return false;
    }
    out->lua_args = (const char *const *)&argv[split < argc ? split + 1 : argc];
    out->lua_arg_count = split < argc ? (size_t)(argc - split - 1) : 0u;
    if (result.pos_count != (expect_file ? 1u : 0u)) {
        return false;
    }

    out->frames = nmo_opt_uint_or(&vals[OPT_FRAMES], 1u);
    out->frames_given = vals[OPT_FRAMES].present;
    out->window = nmo_opt_flag(&vals[OPT_WINDOW]);
    out->shots = nmo_opt_str(&vals[OPT_SHOT]);
    out->mute = nmo_opt_flag(&vals[OPT_MUTE]);
    out->mipmaps = nmo_opt_flag(&vals[OPT_MIPMAPS]);
    out->headless = nmo_opt_flag(&vals[OPT_HEADLESS]);
    const char *renderer = nmo_opt_str(&vals[OPT_RENDERER]);
    out->renderer = RUN_RENDERER_DEFAULT;
    if (renderer != NULL) {
        out->renderer = strcmp(renderer, "gl") == 0     ? RUN_RENDERER_GL
                        : strcmp(renderer, "gl3") == 0  ? RUN_RENDERER_GL3
                        : strcmp(renderer, "gpu") == 0  ? RUN_RENDERER_GPU
                        : strcmp(renderer, "soft") == 0 ? RUN_RENDERER_SOFT
                                                        : RUN_RENDERER_DEFAULT;
        if (out->renderer == RUN_RENDERER_DEFAULT ||
            ((out->renderer == RUN_RENDERER_GL || out->renderer == RUN_RENDERER_GL3) && out->headless)) {
            fprintf(stderr, "Error: --renderer is gl or gl3 (in a window), gpu or soft\n");
            return false;
        }
    }
#ifndef NMO_HAS_RENDER_GPU
    if (out->renderer == RUN_RENDERER_GPU) {
        fprintf(stderr, "Error: --renderer gpu needs a build with the GPU renderer (NMO_RENDER_GPU)\n");
        return false;
    }
#endif
    /* --renderer gl and --renderer gl3 need no such compile-time check: a build without
       either reports it at runtime instead (nmo_view_has_renderer, run_window_open). */
    if (out->headless && out->window) {
        fprintf(stderr, "Error: --headless draws without a window: leave out --window\n");
        return false;
    }
    if (out->shots != NULL && !out->headless) {
        out->window = true;
    }
#ifndef NMO_HAS_RENDER_SOFT
    if (out->headless) {
        fprintf(stderr, "Error: --headless needs a build with the renderer (NMO_RENDER)\n");
        return false;
    }
#endif
    /* A played window runs for minutes: listing its events would grow without end */
    out->quiet = nmo_opt_flag(&vals[OPT_QUIET]) || (out->window && !out->frames_given);
#ifndef NMO_HAS_VIEW
    if (out->window) {
        fprintf(stderr, "Error: --window and --shot need a build with the view (NMO_VIEWER)\n");
        return false;
    }
#endif
    out->delta_ms = nmo_opt_float_or(&vals[OPT_DELTA], 1000.0f / 60.0f);
    out->real_time = out->window && out->shots == NULL && !vals[OPT_DELTA].present;
    out->script_id = nmo_opt_uint_or(&vals[OPT_SCRIPT], 0u);
    out->max_iterations = nmo_opt_uint_or(&vals[OPT_MAX_ITER], 0u);
    out->seed = nmo_opt_uint_or(&vals[OPT_SEED], 1u);
    out->trace = nmo_opt_flag(&vals[OPT_TRACE]);
    out->strict = nmo_opt_flag(&vals[OPT_STRICT]) || (c->global != NULL && c->global->strict_mode);
    out->keys = nmo_opt_str(&vals[OPT_KEYS]);
    out->steer = nmo_opt_str(&vals[OPT_STEER]);
    out->steer_objects = nmo_opt_str(&vals[OPT_STEER_OBJECT]);
    out->steer_log = nmo_opt_str(&vals[OPT_STEER_LOG]);
    out->physics_log = nmo_opt_str(&vals[OPT_PHYSICS_LOG]);
    out->observe = nmo_opt_str(&vals[OPT_OBSERVE]);
    out->observe_arrays = nmo_opt_str(&vals[OPT_OBSERVE_ARRAY]);
    out->lua = nmo_opt_str(&vals[OPT_LUA]);
    out->record_uses = nmo_opt_str(&vals[OPT_RECORD_USES]);
    out->control = nmo_opt_flag(&vals[OPT_CONTROL]);
    if (out->steer_log != NULL && out->steer == NULL && !out->control) {
        fprintf(stderr, "Error: --steer-log needs --steer or --control\n");
        return false;
    }
    if (out->steer != NULL && !run_parse_steer(out->steer, NULL)) {
        fprintf(stderr, "Error: Invalid --steer: %s\n", out->steer);
        return false;
    }
    if (out->steer != NULL && out->steer_objects == NULL) {
        fprintf(stderr, "Error: --steer needs --steer-object\n");
        return false;
    }
    out->path = nmo_opt_str(&vals[OPT_PATH]);
    out->write = nmo_opt_str(&vals[OPT_WRITE]);
    out->messages = nmo_opt_str(&vals[OPT_MESSAGE]);
    if (out->messages != NULL && run_parse_messages(out->messages, NULL) < 0) {
        fprintf(stderr, "Error: Invalid --message: %s\n", out->messages);
        return false;
    }
    out->registry = nmo_opt_str(&vals[OPT_REGISTRY]);
    if (!nmo_run_set_registry(NULL, out->registry)) {
        fprintf(stderr, "Error: Invalid --registry: %s\n", out->registry);
        return false;
    }
    if (out->keys != NULL && nmo_run_parse_keys(out->keys, NULL) < 0) {
        fprintf(stderr, "Error: Invalid --keys: %s\n", out->keys);
        return false;
    }
    if (out->delta_ms < 0.0f || out->max_iterations > (uint32_t)INT32_MAX) {
        return false;
    }

    if (out->control) {
        if (out->steer != NULL || out->keys != NULL || out->observe == NULL || !expect_file) {
            fprintf(stderr, "Error: --control needs --observe and a file, without --steer or --keys\n");
            return false;
        }
        out->quiet = true;
    }
    const char *start = nmo_opt_str(&vals[OPT_START]);
    if (start == NULL) {
        out->start = out->script_id != 0 ? NMO_ENGINE_START_NONE
                                         : NMO_ENGINE_START_SCENE_DEFAULT;
    } else if (strcmp(start, "scene") == 0) {
        out->start = NMO_ENGINE_START_SCENE_DEFAULT;
    } else if (strcmp(start, "all") == 0) {
        out->start = NMO_ENGINE_START_ALL;
    } else if (strcmp(start, "none") == 0) {
        out->start = NMO_ENGINE_START_NONE;
    } else {
        return false;
    }

    const char *physics = nmo_opt_str(&vals[OPT_PHYSICS]);
    out->physics_ivp = physics != NULL && strcmp(physics, "ivp") == 0;
    if (physics != NULL && strcmp(physics, "none") != 0 && !out->physics_ivp) {
        return false;
    }
#ifndef NMO_HAS_PHYSICS_IVP
    if (out->physics_ivp) {
        fprintf(stderr, "Error: --physics ivp needs a build with libivp (NMO_IVP_SOURCE_DIR)\n");
        return false;
    }
#endif

    const char *unknown = nmo_opt_str(&vals[OPT_UNKNOWN]);
    if (unknown == NULL || strcmp(unknown, "stop") == 0) {
        out->unknown = NMO_ENGINE_UNKNOWN_BLOCK_STOP;
    } else if (strcmp(unknown, "pass") == 0) {
        out->unknown = NMO_ENGINE_UNKNOWN_BLOCK_PASS;
    } else {
        return false;
    }
    return true;
}

int nmo_cmd_behavior_run(int argc, char **argv, const nmo_cli_global_opts_t *global)
{
    const char *usage = "nmo behavior run [options] <file>";
    run_args_t args;
    nmo_cmd_ctx_t c;
    nmo_cmd_ctx_begin(&c, global);
    if (!run_parse_args(&c, argc, argv, true, &args)) {
        fprintf(stderr, "Error: Missing or invalid arguments\n");
        fprintf(stderr, "Usage: %s\n", usage);
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    int rc = nmo_cmd_ctx_open(&c);
    if (rc) {
        return nmo_cmd_ctx_done(&c, rc);
    }
    return nmo_cmd_ctx_done(&c, run_execute(&c, &args));
}

int nmo_cmd_behavior_run_in_session(nmo_cmd_ctx_t *ctx, int argc, char **argv)
{
    run_args_t args;
    if (!run_parse_args(ctx, argc, argv, false, &args)) {
        fprintf(stderr, "Error: Missing or invalid arguments\n");
        fprintf(stderr, "Usage: behavior run [options]\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    return run_execute(ctx, &args);
}

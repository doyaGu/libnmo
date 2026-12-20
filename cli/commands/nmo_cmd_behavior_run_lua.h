/**
 * @file nmo_cmd_behavior_run_lua.h
 * @brief nmo behavior run --lua: a Lua script that watches and steers a run.
 *
 * on_start(run) runs before the first step. Watch callbacks observe the result
 * and parent name during dispatch, and cannot call back into the engine.
 * The script's on_frame(run) runs after every frame and on_end(run) after the
 * last one; through `run` it reads data arrays and entities, sends messages,
 * holds keys and stops the run. An error in it (assert() included) fails the run.
 */

#ifndef NMO_CMD_BEHAVIOR_RUN_LUA_H
#define NMO_CMD_BEHAVIOR_RUN_LUA_H

#include "nmo_engine.h"

#include <stdbool.h>
#include <stddef.h>

typedef struct run_lua run_lua_t;
struct nmo_physics_ivp;

void run_lua_event(run_lua_t *lua, const nmo_engine_event_t *event);
float run_lua_delta_ms(const run_lua_t *lua);

/* Load `path` with `args` as its arg[1]...; NULL (message printed) on failure. */
run_lua_t *run_lua_open(const char *path, const char *const *args, size_t arg_count,
                        nmo_engine_t *engine, struct nmo_physics_ivp *physics, bool pool);

/* After frame `frame`: on_frame(run). False when the script failed or stopped the run. */
bool run_lua_frame(run_lua_t *lua, uint32_t frame);

/* After the run: on_end(run). False when the script failed. */
bool run_lua_end(run_lua_t *lua);

/* Whether the script failed (an error, not a stop). */
bool run_lua_failed(const run_lua_t *lua);

void run_lua_close(run_lua_t *lua);

#endif /* NMO_CMD_BEHAVIOR_RUN_LUA_H */

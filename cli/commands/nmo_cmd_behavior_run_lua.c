/**
 * @file nmo_cmd_behavior_run_lua.c
 * @brief nmo behavior run --lua: start, event, frame and end hooks.
 */

#include "nmo_cmd_behavior_run_lua.h"

#include "../nmo_run_host.h"
#include "../../src/format/zlib_codec.h"
#ifdef NMO_HAS_PHYSICS_IVP
#include "engine/nmo_physics_ivp.h"
#endif
#include "core/nmo_error.h"
#include "lua/nmo_lua_runtime.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"

#include "lauxlib.h"
#include "lua.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    RUN_WATCH_ACTIVATE,
    RUN_WATCH_EXECUTE,
    RUN_WATCH_RECEIVE,
    RUN_WATCH_COUNT
};

struct run_lua {
    nmo_lua_runtime_t *runtime;
    nmo_engine_t *engine;
    uint32_t frame;
    float delta_ms;
    int watch[RUN_WATCH_COUNT];
    int methods;
    bool dispatching;
    struct nmo_physics_ivp *physics;
    bool stopped;
    bool failed;
};

static run_lua_t *run_lua_self(lua_State *L)
{
    run_lua_t *lua = lua_touserdata(L, lua_upvalueindex(1));
    if (lua->dispatching) luaL_error(L, "run methods are unavailable during event dispatch");
    return lua;
}

/* The data array named at `index`; 0 while the run has none (a level not loaded yet) */
static nmo_object_id_t run_lua_array(lua_State *L, run_lua_t *lua, int index)
{
    const char *name = luaL_checkstring(L, index);
    nmo_object_id_t id = nmo_engine_object_named(lua->engine, name, NMO_CID_DATAARRAY);
    return id != 0 && nmo_engine_array_row_count(lua->engine, id) >= 0 ? id : 0;
}

/* A column: its name, or its 0-based index */
static int32_t run_lua_column(lua_State *L, run_lua_t *lua, nmo_object_id_t array, int index)
{
    int32_t count = nmo_engine_array_column_count(lua->engine, array);
    if (lua_type(L, index) == LUA_TNUMBER) {
        lua_Integer column = luaL_checkinteger(L, index);
        if (column < 0 || column >= count) {
            luaL_error(L, "column %d is outside the array (%d columns)", (int)column, (int)count);
        }
        return (int32_t)column;
    }
    const char *name = luaL_checkstring(L, index);
    for (int32_t c = 0; c < count; c++) {
        const char *column_name = nmo_engine_array_column_name(lua->engine, array, c);
        if (column_name != NULL && strcmp(column_name, name) == 0) {
            return c;
        }
    }
    luaL_error(L, "the array has no column \"%s\"", name);
    return -1;
}

static void run_lua_push_cell(lua_State *L, run_lua_t *lua, nmo_object_id_t array, int32_t row,
                              int32_t column)
{
    nmo_engine_cell_t cell;
    if (nmo_engine_array_get_cell(lua->engine, array, row, column, &cell) != NMO_OK) {
        lua_pushnil(L);
        return;
    }
    float real = 0.0f;
    switch (cell.type) {
    case CKARRAYTYPE_INT:
        lua_pushinteger(L, (int32_t)cell.value);
        break;
    case CKARRAYTYPE_FLOAT:
        memcpy(&real, &cell.value, sizeof(real));
        lua_pushnumber(L, real);
        break;
    case CKARRAYTYPE_STRING:
        lua_pushstring(L, cell.text != NULL ? cell.text : "");
        break;
    case CKARRAYTYPE_OBJECT:
        lua_pushinteger(L, (lua_Integer)cell.value);
        break;
    case CKARRAYTYPE_PARAMETER:
        if (cell.data) lua_pushlstring(L, cell.data, cell.size);
        else lua_pushnil(L);
        break;
    default:
        lua_pushnil(L);
        break;
    }
}

/* run:cell(array, row, column): a cell, row 0-based, column by name or 0-based
 * index; nil while the run has no such array */
static int run_lua_cell(lua_State *L)
{
    run_lua_t *lua = run_lua_self(L);
    nmo_object_id_t array = run_lua_array(L, lua, 2);
    if (array == 0) {
        lua_pushnil(L);
        return 1;
    }
    lua_Integer row = luaL_checkinteger(L, 3);
    if (row < 0 || row >= nmo_engine_array_row_count(lua->engine, array)) {
        return luaL_error(L, "row %d is outside the array", (int)row);
    }
    run_lua_push_cell(L, lua, array, (int32_t)row, run_lua_column(L, lua, array, 4));
    return 1;
}

/* run:array(name): its rows, each a table of its cells by column name; nil
 * while the run has no such array */
static int run_lua_rows(lua_State *L)
{
    run_lua_t *lua = run_lua_self(L);
    nmo_object_id_t array = run_lua_array(L, lua, 2);
    if (array == 0) {
        lua_pushnil(L);
        return 1;
    }
    int32_t rows = nmo_engine_array_row_count(lua->engine, array);
    int32_t columns = nmo_engine_array_column_count(lua->engine, array);
    lua_createtable(L, rows, 0);
    for (int32_t r = 0; r < rows; r++) {
        lua_createtable(L, 0, columns);
        for (int32_t c = 0; c < columns; c++) {
            const char *name = nmo_engine_array_column_name(lua->engine, array, c);
            run_lua_push_cell(L, lua, array, r, c);
            if (name != NULL) {
                lua_setfield(L, -2, name);
            } else {
                lua_rawseti(L, -2, c);
            }
        }
        lua_rawseti(L, -2, r + 1);
    }
    return 1;
}

/* run:entity(name): its world position x, y, z; nil when there is none */
static int run_lua_entity(lua_State *L)
{
    run_lua_t *lua = run_lua_self(L);
    nmo_object_id_t id = nmo_engine_object_named(lua->engine, luaL_checkstring(L, 2),
                                                 NMO_CID_3DENTITY);
    float matrix[16];
    if (id == 0 || !nmo_engine_entity_world_matrix(lua->engine, id, matrix)) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushnumber(L, matrix[12]);
    lua_pushnumber(L, matrix[13]);
    lua_pushnumber(L, matrix[14]);
    return 3;
}

/* run:send(message, recipient): as --message does, now */
static int run_lua_send(lua_State *L)
{
    run_lua_t *lua = run_lua_self(L);
    const char *message = luaL_checkstring(L, 2);
    const char *recipient = luaL_checkstring(L, 3);
    int32_t type = nmo_engine_message_type(lua->engine, message);
    nmo_object_id_t object = nmo_engine_object_named(lua->engine, recipient, 0);
    if (type < 0 || object == 0) {
        return luaL_error(L, "no %s named \"%s\"", type < 0 ? "message type" : "object",
                          type < 0 ? message : recipient);
    }
    nmo_engine_send_message(lua->engine, type, object, 0);
    return 0;
}

/* run:key(name_or_scan_code, down): hold a key down (true) or let it go */
static int run_lua_key(lua_State *L)
{
    run_lua_t *lua = run_lua_self(L);
    if (lua_isinteger(L, 2)) {
        lua_Integer code = lua_tointeger(L, 2);
        if (code <= 0 || code >= 256) return luaL_error(L, "invalid keyboard scan code");
        nmo_engine_set_key(lua->engine, (uint32_t)code, lua_toboolean(L, 3) != 0);
        return 0;
    }
    size_t length = 0;
    const char *name = luaL_checklstring(L, 2, &length);
    uint32_t code = nmo_run_key_code(name, length);
    if (code == 0) {
        return luaL_error(L, "no key named \"%s\"", name);
    }
    nmo_engine_set_key(lua->engine, code, lua_toboolean(L, 3) != 0);
    return 0;
}

static nmo_object_id_t run_lua_graph(lua_State *L, nmo_engine_t *engine)
{
    const char *name = luaL_checkstring(L, 2);
    nmo_object_id_t id = nmo_engine_object_named(engine, name, NMO_CID_BEHAVIOR);
    if (!id) luaL_error(L, "unknown behavior graph %s", name);
    return id;
}

static int run_lua_redirect(lua_State *L)
{
    nmo_engine_t *engine = run_lua_self(L)->engine;
    nmo_object_id_t graph = run_lua_graph(L, engine);
    nmo_object_id_t edge = nmo_engine_behavior_link(engine, graph, luaL_optstring(L, 3, NULL),
                                                    luaL_checkstring(L, 4));
    nmo_object_id_t other = nmo_engine_behavior_link(engine, graph, luaL_checkstring(L, 5),
                                                     luaL_checkstring(L, 6));
    if (!nmo_engine_behavior_redirect_link(engine, edge, other))
        return luaL_error(L, "cannot redirect link in %s", lua_tostring(L, 2));
    return 0;
}

static nmo_object_id_t run_lua_child(lua_State *L, nmo_engine_t *engine, int counts)
{
    nmo_object_id_t graph = run_lua_graph(L, engine);
    const char *name = luaL_checkstring(L, 3);
    lua_Integer inputs = luaL_optinteger(L, counts, -1);
    lua_Integer outputs = luaL_optinteger(L, counts + 1, -1);
    if (inputs < -1 || inputs > INT32_MAX || outputs < -1 || outputs > INT32_MAX)
        luaL_error(L, "invalid behavior port count");
    nmo_object_id_t id = nmo_engine_behavior_child(engine, graph, name, (int32_t)inputs,
                                                    (int32_t)outputs);
    if (!id) luaL_error(L, "no unique behavior %s in %s", name, lua_tostring(L, 2));
    return id;
}

static int run_lua_activate(lua_State *L)
{
    nmo_engine_t *engine = run_lua_self(L)->engine;
    nmo_object_id_t id = run_lua_child(L, engine, 5);
    lua_Integer port = luaL_optinteger(L, 4, 0);
    if (port < 0 || port > UINT32_MAX ||
        !nmo_engine_behavior_activate_input(engine, id, (uint32_t)port))
        return luaL_error(L, "invalid behavior input");
    return 0;
}

static int run_lua_disconnect(lua_State *L)
{
    nmo_engine_t *engine = run_lua_self(L)->engine;
    if (!nmo_engine_behavior_disconnect(engine, run_lua_child(L, engine, 4)))
        return luaL_error(L, "cannot disconnect behavior");
    return 0;
}

static int run_lua_order_owners(lua_State *L)
{
    nmo_engine_order_owners_by_id(run_lua_self(L)->engine);
    return 0;
}

static int run_lua_delta(lua_State *L)
{
    float delta = (float)luaL_checknumber(L, 2);
    if (!(delta > 0) || !isfinite(delta)) return luaL_error(L, "invalid frame delta");
    run_lua_self(L)->delta_ms = delta;
    return 0;
}

static int run_lua_set_integer(lua_State *L)
{
    run_lua_t *lua = run_lua_self(L);
    nmo_object_id_t array = run_lua_array(L, lua, 2);
    lua_Integer row = luaL_checkinteger(L, 3), value = luaL_checkinteger(L, 5);
    if (!array || row < 0 || row >= nmo_engine_array_row_count(lua->engine, array))
        return luaL_error(L, "invalid array or row");
    int32_t col = run_lua_column(L, lua, array, 4);
    nmo_engine_cell_t cell;
    if (value < INT32_MIN || value > INT32_MAX ||
        nmo_engine_array_get_cell(lua->engine, array, (int32_t)row, col, &cell) != NMO_OK ||
        cell.type != CKARRAYTYPE_INT) return luaL_error(L, "expected a 32-bit integer cell");
    cell.value = (uint32_t)value;
    if (nmo_engine_array_set_cell(lua->engine, array, (int32_t)row, col, &cell) != NMO_OK)
        return luaL_error(L, "cannot update cell");
    return 0;
}

static int run_lua_inflate(lua_State *L)
{
    size_t length = 0;
    const char *input = luaL_checklstring(L, 2, &length);
    lua_Integer size = luaL_checkinteger(L, 3);
    if (size <= 0 || (uint64_t)size > SIZE_MAX) return luaL_error(L, "invalid output size");
    size_t written = (size_t)size;
    luaL_Buffer buffer;
    char *out = luaL_buffinitsize(L, &buffer, written);
    if (nmo_zlib_uncompress((uint8_t *)out, &written, (const uint8_t *)input, length) ||
        written != (size_t)size) return luaL_error(L, "invalid zlib stream or output size");
    luaL_pushresultsize(&buffer, written);
    return 1;
}

#ifdef NMO_HAS_PHYSICS_IVP
static int run_lua_reset_clock(lua_State *L)
{
    run_lua_t *lua = run_lua_self(L);
    double next = luaL_checknumber(L, 2);
    if (!nmo_physics_ivp_reset_clock(lua->physics, next, lua->delta_ms))
        return luaL_error(L, "expected an active IVP clock, next PSI time and frame delta");
    return 0;
}
#endif

/* Subscriptions are keyed by event kind and behavior or message name. Only
 * the callback arguments are exposed during dispatch. Edits belong between ticks. */
static int run_lua_watch(lua_State *L)
{
    static const char *const kinds[RUN_WATCH_COUNT + 1] = {
        [RUN_WATCH_ACTIVATE] = "activate",
        [RUN_WATCH_EXECUTE] = "execute",
        [RUN_WATCH_RECEIVE] = "receive",
    };
    int kind = luaL_checkoption(L, 2, NULL, kinds);
    const char *name = luaL_checkstring(L, 3);
    luaL_checktype(L, 4, LUA_TFUNCTION);
    run_lua_t *lua = run_lua_self(L);
    if (!lua->watch[kind]) {
        lua_newtable(L);
        lua->watch[kind] = luaL_ref(L, LUA_REGISTRYINDEX);
    }
    lua_rawgeti(L, LUA_REGISTRYINDEX, lua->watch[kind]);
    lua_pushvalue(L, 4);
    lua_setfield(L, -2, name);
    return 0;
}

void run_lua_event(run_lua_t *lua, const nmo_engine_event_t *event)
{
    if (!lua || lua->failed) return;
    int kind;
    switch (event->kind) {
    case NMO_ENGINE_EVENT_ACTIVATE: kind = RUN_WATCH_ACTIVATE; break;
    case NMO_ENGINE_EVENT_EXECUTE: kind = RUN_WATCH_EXECUTE; break;
    case NMO_ENGINE_EVENT_MESSAGE_RECEIVED: kind = RUN_WATCH_RECEIVE; break;
    default: return;
    }
    if (!lua->watch[kind]) return;
    nmo_engine_t *engine = lua->engine;
    const char *name = event->kind == NMO_ENGINE_EVENT_MESSAGE_RECEIVED
        ? nmo_engine_message_type_name(engine, event->result)
        : nmo_engine_object_name(engine, event->behavior_id);
    if (!name) return;
    lua_State *L = nmo_lua_runtime_state(lua->runtime);
    lua_rawgeti(L, LUA_REGISTRYINDEX, lua->watch[kind]);
    if (lua_getfield(L, -1, name) != LUA_TFUNCTION) {
        lua_pop(L, 2);
        return;
    }
    nmo_object_id_t parent = nmo_engine_behavior_parent(engine, event->behavior_id);
    lua_pushinteger(L, event->result);
    lua_pushstring(L, parent ? nmo_engine_object_name(engine, parent) : NULL);
    lua->dispatching = true;
    int status = lua_pcall(L, 2, 0, 0);
    lua->dispatching = false;
    if (status != LUA_OK) {
        const char *error = lua_tostring(L, -1);
        fprintf(stderr, "Error: --lua event %s: %s\n", name, error ? error : "callback failed");
        lua->failed = true;
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
}

float run_lua_delta_ms(const run_lua_t *lua)
{
    return lua ? lua->delta_ms : 0.0f;
}

/* run:stop(): end the run after this frame */
static int run_lua_stop(lua_State *L)
{
    run_lua_self(L)->stopped = true;
    return 0;
}

static void run_lua_push_run(lua_State *L, run_lua_t *lua)
{
    static const luaL_Reg methods[] = {
        {"cell", run_lua_cell},     {"array", run_lua_rows}, {"entity", run_lua_entity},
        {"set_integer", run_lua_set_integer}, {"watch", run_lua_watch},
        {"redirect", run_lua_redirect}, {"activate", run_lua_activate},
        {"disconnect", run_lua_disconnect}, {"order_owners_by_id", run_lua_order_owners},
        {"set_delta", run_lua_delta}, {"inflate", run_lua_inflate},
#ifdef NMO_HAS_PHYSICS_IVP
        {"reset_physics_clock", run_lua_reset_clock},
#endif
        {"send", run_lua_send},     {"key", run_lua_key},    {"stop", run_lua_stop},
        {NULL, NULL},
    };
    /* Keep the per-frame values independent, but bind the method closures only once. */
    if (!lua->methods) {
        lua_createtable(L, 0, 2);
        lua_createtable(L, 0, (int)(sizeof(methods) / sizeof(methods[0])) - 1);
        lua_pushlightuserdata(L, lua);
        luaL_setfuncs(L, methods, 1);
        lua_setfield(L, -2, "__index");
        lua_pushboolean(L, 0);
        lua_setfield(L, -2, "__metatable");
        lua->methods = luaL_ref(L, LUA_REGISTRYINDEX);
    }
    lua_createtable(L, 0, 2);
    lua_rawgeti(L, LUA_REGISTRYINDEX, lua->methods);
    lua_setmetatable(L, -2);
    lua_pushinteger(L, (lua_Integer)lua->frame);
    lua_setfield(L, -2, "frame");
    lua_pushnumber(L, nmo_engine_time(lua->engine));
    lua_setfield(L, -2, "time");
}

/* Call global `name`(run) when the script defines it; false on an error */
static bool run_lua_call(run_lua_t *lua, const char *name)
{
    lua_State *L = nmo_lua_runtime_state(lua->runtime);
    if (lua_getglobal(L, name) != LUA_TFUNCTION) {
        lua_pop(L, 1);
        return true;
    }
    run_lua_push_run(L, lua);
    if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
        fprintf(stderr, "Error: --lua %s failed at frame %u: %s\n", name, (unsigned)lua->frame,
                lua_tostring(L, -1) != NULL ? lua_tostring(L, -1) : "(no message)");
        lua_pop(L, 1);
        lua->failed = true;
        return false;
    }
    return true;
}

/* The scheduler owns stdout. Emit each worker's print call as one line. */
static int run_lua_print(lua_State *L)
{
    int count = lua_gettop(L);
    luaL_Buffer line;
    luaL_buffinit(L, &line);
    for (int i = 1; i <= count; ++i) {
        if (i > 1) luaL_addchar(&line, '\t');
        luaL_tolstring(L, i, NULL);
        luaL_addvalue(&line);
    }
    luaL_addchar(&line, '\n');
    luaL_pushresult(&line);
    size_t length;
    const char *text = lua_tolstring(L, -1, &length);
    fwrite(text, 1, length, stderr);
    return 0;
}

run_lua_t *run_lua_open(const char *path, const char *const *args, size_t arg_count,
                        nmo_engine_t *engine, struct nmo_physics_ivp *physics, bool pool)
{
    run_lua_t *lua = calloc(1, sizeof(*lua));
    if (lua == NULL) {
        return NULL;
    }
    lua->engine = engine;
    lua->physics = physics;
    lua->runtime = nmo_lua_runtime_create();
    if (pool && lua->runtime) {
        lua_State *L = nmo_lua_runtime_state(lua->runtime);
        lua_pushcfunction(L, run_lua_print);
        lua_setglobal(L, "print");
    }
    if (lua->runtime == NULL ||
        nmo_lua_runtime_execute_file(lua->runtime, path, args, arg_count) != NMO_OK) {
        const char *message = nmo_last_error_message();
        fprintf(stderr, "Error: --lua %s: %s\n", path,
                message != NULL ? message : "cannot run the script");
        run_lua_close(lua);
        return NULL;
    }
    if (!run_lua_call(lua, "on_start")) {
        run_lua_close(lua);
        return NULL;
    }
    return lua;
}

bool run_lua_frame(run_lua_t *lua, uint32_t frame)
{
    lua->frame = frame;
    return !lua->failed && run_lua_call(lua, "on_frame") && !lua->stopped;
}

bool run_lua_end(run_lua_t *lua)
{
    return run_lua_call(lua, "on_end");
}

bool run_lua_failed(const run_lua_t *lua)
{
    return lua->failed;
}

void run_lua_close(run_lua_t *lua)
{
    if (lua == NULL) {
        return;
    }
    nmo_lua_runtime_destroy(lua->runtime);
    free(lua);
}

/**
 * @file nmo_cmd_behavior_run_uses.c
 * @brief nmo behavior run --record-uses: messages and arrays blocks used at run time.
 */

#include "nmo_cmd_behavior_run_uses.h"

#include "behavior/nmo_script_model.h"
#include "object/nmo_class_ids.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct run_use {
    char *key;      /* kind \t path \t proto \t value \t object: what the entry is */
    uint64_t count;
    uint64_t first_frame;
} run_use_t;

typedef struct run_path {
    nmo_object_id_t id;
    char *path;
} run_path_t;

struct run_uses {
    run_use_t *entries; /* open addressing by key */
    size_t capacity, count;
    run_path_t *paths;  /* behavior id -> path, open addressing */
    size_t path_capacity, path_count;
    bool failed;
};

static uint32_t run_uses_hash(const char *text)
{
    uint32_t hash = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)text; *p != 0; p++) {
        hash = (hash ^ *p) * 16777619u;
    }
    return hash;
}

run_uses_t *run_uses_create(void)
{
    return calloc(1, sizeof(run_uses_t));
}

static bool run_uses_grow(run_uses_t *uses)
{
    size_t capacity = uses->capacity != 0u ? uses->capacity * 2u : 256u;
    run_use_t *entries = calloc(capacity, sizeof(*entries));
    if (entries == NULL) {
        return false;
    }
    for (size_t i = 0; i < uses->capacity; i++) {
        if (uses->entries[i].key == NULL) {
            continue;
        }
        size_t at = run_uses_hash(uses->entries[i].key) & (capacity - 1u);
        while (entries[at].key != NULL) {
            at = (at + 1u) & (capacity - 1u);
        }
        entries[at] = uses->entries[i];
    }
    free(uses->entries);
    uses->entries = entries;
    uses->capacity = capacity;
    return true;
}

static void run_uses_note(run_uses_t *uses, const char *key, uint64_t frame)
{
    if (uses->failed) {
        return;
    }
    if ((uses->count + 1u) * 2u > uses->capacity && !run_uses_grow(uses)) {
        uses->failed = true;
        return;
    }
    size_t at = run_uses_hash(key) & (uses->capacity - 1u);
    while (uses->entries[at].key != NULL) {
        if (strcmp(uses->entries[at].key, key) == 0) {
            uses->entries[at].count++;
            return;
        }
        at = (at + 1u) & (uses->capacity - 1u);
    }
    size_t length = strlen(key);
    char *copy = malloc(length + 1u);
    if (copy == NULL) {
        uses->failed = true;
        return;
    }
    memcpy(copy, key, length + 1u);
    uses->entries[at] = (run_use_t){.key = copy, .count = 1u, .first_frame = frame};
    uses->count++;
}

/* The behavior's path of names, cached */
static const char *run_uses_path(run_uses_t *uses, const nmo_engine_t *engine, nmo_object_id_t id)
{
    if ((uses->path_count + 1u) * 2u > uses->path_capacity) {
        size_t capacity = uses->path_capacity != 0u ? uses->path_capacity * 2u : 256u;
        run_path_t *paths = calloc(capacity, sizeof(*paths));
        if (paths == NULL) {
            return NULL;
        }
        for (size_t i = 0; i < uses->path_capacity; i++) {
            if (uses->paths[i].id == 0) {
                continue;
            }
            size_t at = (uses->paths[i].id * 2654435761u) & (capacity - 1u);
            while (paths[at].id != 0) {
                at = (at + 1u) & (capacity - 1u);
            }
            paths[at] = uses->paths[i];
        }
        free(uses->paths);
        uses->paths = paths;
        uses->path_capacity = capacity;
    }
    size_t at = (id * 2654435761u) & (uses->path_capacity - 1u);
    while (uses->paths[at].id != 0) {
        if (uses->paths[at].id == id) {
            return uses->paths[at].path;
        }
        at = (at + 1u) & (uses->path_capacity - 1u);
    }
    size_t length = nmo_engine_behavior_path(engine, id, NULL, 0u);
    char *path = length != 0u ? malloc(length + 1u) : NULL;
    if (path == NULL) {
        return NULL;
    }
    nmo_engine_behavior_path(engine, id, path, length + 1u);
    uses->paths[at] = (run_path_t){.id = id, .path = path};
    uses->path_count++;
    return path;
}

static void run_uses_add(run_uses_t *uses, uint64_t frame, const char *kind, const char *path,
                         const char *proto, const char *value, const char *object)
{
    size_t length = strlen(kind) + strlen(path) + strlen(proto) + strlen(value) + strlen(object) + 5u;
    char *key = malloc(length);
    if (key == NULL) {
        uses->failed = true;
        return;
    }
    snprintf(key, length, "%s\t%s\t%s\t%s\t%s", kind, path, proto, value, object);
    run_uses_note(uses, key, frame);
    free(key);
}

void run_uses_event(run_uses_t *uses, const nmo_engine_t *engine, const nmo_engine_event_t *event)
{
    if (uses == NULL || event->behavior_id == 0) {
        return;
    }
    if (event->kind == NMO_ENGINE_EVENT_EXECUTE) {
        /* a block that (de)activates scripts: the scripts its Script inputs name now */
        const nmo_script_node_t *block = nmo_engine_script_node(engine, event->behavior_id);
        const char *name = block != NULL ? block->prototype_name : NULL;
        bool on = name != NULL && (strcmp(name, "Activate Script") == 0 ||
                                   strcmp(name, "Execute Script") == 0);
        if (on || (name != NULL && strcmp(name, "Deactivate Script") == 0)) {
            const char *block_path = run_uses_path(uses, engine, event->behavior_id);
            for (uint32_t i = 0; block_path != NULL; i++) {
                nmo_object_id_t pin = nmo_engine_behavior_input_parameter(engine, event->behavior_id, i);
                if (pin == 0) {
                    break;
                }
                const char *pin_name = nmo_engine_object_name(engine, pin);
                const void *data = NULL;
                size_t size = 0;
                nmo_guid_t type;
                nmo_object_id_t script = 0;
                if (pin_name == NULL || strncmp(pin_name, "Script", 6u) != 0 ||
                    nmo_engine_param_value(engine, pin, &data, &size, &type) != NMO_OK ||
                    size != sizeof(script)) {
                    continue;
                }
                memcpy(&script, data, sizeof(script));
                size_t length = script != 0 ? nmo_engine_behavior_path(engine, script, NULL, 0u) : 0u;
                char *script_path = length != 0u ? malloc(length + 1u) : NULL;
                if (script_path == NULL) {
                    continue;
                }
                nmo_engine_behavior_path(engine, script, script_path, length + 1u);
                run_uses_add(uses, event->frame, on ? "activate" : "deactivate", block_path, name,
                             script_path, "");
                free(script_path);
            }
            return;
        }
    }
    const char *kind = NULL;
    const char *value = NULL;
    const char *object = "";
    if (event->kind == NMO_ENGINE_EVENT_MESSAGE_SENT ||
        event->kind == NMO_ENGINE_EVENT_MESSAGE_RECEIVED) {
        kind = event->kind == NMO_ENGINE_EVENT_MESSAGE_SENT ? "send" : "receive";
        value = nmo_engine_message_type_name(engine, event->result);
        if (event->object_id != 0) {
            object = nmo_engine_object_name(engine, event->object_id);
        }
    } else if (event->kind == NMO_ENGINE_EVENT_EXECUTE) {
        /* a block whose target is a data array now */
        nmo_object_id_t target = nmo_engine_behavior_target(engine, event->behavior_id);
        const void *data = NULL;
        size_t size = 0;
        nmo_guid_t type;
        if (target == 0 || nmo_engine_param_value(engine, target, &data, &size, &type) != NMO_OK ||
            size != sizeof(nmo_object_id_t)) {
            return;
        }
        nmo_object_id_t array = 0;
        memcpy(&array, data, sizeof(array));
        if (array == 0 || nmo_engine_array_row_count(engine, array) < 0) {
            return;
        }
        kind = "array";
        value = nmo_engine_object_name(engine, array);
    }
    if (kind == NULL) {
        return;
    }
    const char *path = run_uses_path(uses, engine, event->behavior_id);
    if (path == NULL) {
        return;
    }
    const nmo_script_node_t *node = nmo_engine_script_node(engine, event->behavior_id);
    const char *proto = node != NULL && node->prototype_name != NULL ? node->prototype_name : "";
    run_uses_add(uses, event->frame, kind, path, proto, value != NULL ? value : "",
                 object != NULL ? object : "");
}

static int run_uses_compare(const void *a, const void *b)
{
    return strcmp(((const run_use_t *)a)->key, ((const run_use_t *)b)->key);
}

/* A Lua string literal */
static void run_uses_quote(FILE *file, const char *text, size_t length)
{
    fputc('"', file);
    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c == '"' || c == '\\') {
            fprintf(file, "\\%c", c);
        } else if (c < 32 || c >= 127) {
            fprintf(file, "\\%03u", c);
        } else {
            fputc(c, file);
        }
    }
    fputc('"', file);
}

bool run_uses_write(const run_uses_t *uses, const char *path)
{
    if (uses->failed) {
        fprintf(stderr, "Error: --record-uses ran out of memory\n");
        return false;
    }
    run_use_t *sorted = calloc(uses->count != 0u ? uses->count : 1u, sizeof(*sorted));
    FILE *file = sorted != NULL ? fopen(path, "wb") : NULL;
    if (file == NULL) {
        free(sorted);
        fprintf(stderr, "Error: cannot write %s\n", path);
        return false;
    }
    size_t n = 0;
    for (size_t i = 0; i < uses->capacity; i++) {
        if (uses->entries[i].key != NULL) {
            sorted[n++] = uses->entries[i];
        }
    }
    qsort(sorted, n, sizeof(*sorted), run_uses_compare);
    static const char *const fields[] = {"kind", "path", "proto", "value", "object"};
    fputs("-- nmo behavior run --record-uses: what blocks did at run time, for Model:annotate()\n"
          "return {\n", file);
    for (size_t i = 0; i < n; i++) {
        fputs("  { ", file);
        const char *field = sorted[i].key;
        for (size_t f = 0; f < sizeof(fields) / sizeof(fields[0]); f++) {
            const char *end = strchr(field, '\t');
            size_t length = end != NULL ? (size_t)(end - field) : strlen(field);
            fprintf(file, "%s = ", fields[f]);
            run_uses_quote(file, field, length);
            fputs(", ", file);
            field = end != NULL ? end + 1 : field + length;
        }
        fprintf(file, "count = %llu, first_frame = %llu },\n",
                (unsigned long long)sorted[i].count, (unsigned long long)sorted[i].first_frame);
    }
    fputs("}\n", file);
    bool ok = ferror(file) == 0;
    ok = fclose(file) == 0 && ok;
    free(sorted);
    if (!ok) {
        fprintf(stderr, "Error: cannot write %s\n", path);
    }
    return ok;
}

void run_uses_free(run_uses_t *uses)
{
    if (uses == NULL) {
        return;
    }
    for (size_t i = 0; i < uses->capacity; i++) {
        free(uses->entries[i].key);
    }
    for (size_t i = 0; i < uses->path_capacity; i++) {
        free(uses->paths[i].path);
    }
    free(uses->entries);
    free(uses->paths);
    free(uses);
}

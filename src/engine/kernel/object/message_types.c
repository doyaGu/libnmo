/* The message types (CKMessageManager) by name: the vocabulary modules and parameters name */
#include "../../engine_internal.h"

#include <string.h>

int32_t nmo_engine_message_type(const nmo_engine_t *engine, const char *name)
{
    if (engine == NULL || name == NULL) {
        return -1;
    }
    for (size_t i = 0; i < engine->messages.names.count; i++) {
        if (strcmp(NMO_ARRAY_DATA(char *, &engine->messages.names)[i], name) == 0) {
            return (int32_t)i;
        }
    }
    return -1;
}

const char *nmo_engine_message_type_name(const nmo_engine_t *engine, int32_t type)
{
    if (engine == NULL || type < 0 || (size_t)type >= engine->messages.names.count) {
        return NULL;
    }
    return NMO_ARRAY_DATA(char *, &engine->messages.names)[type];
}

int32_t eng_message_type_append(nmo_engine_t *engine, const char *name)
{
    char *copy = eng_storage_strdup(engine->world_allocator, name);
    char **slot = NULL;
    if (!copy || !NMO_ARRAY_PUSH(&engine->messages.names, engine->world_allocator, slot)) {
        eng_storage_free(engine->world_allocator, copy);
        return -1;
    }
    *slot = copy;
    return (int32_t)engine->messages.names.count - 1;
}
int32_t eng_message_type_add(nmo_engine_t *engine, const char *name)
{
    int32_t type = nmo_engine_message_type(engine, name);
    return type >= 0 ? type : eng_message_type_append(engine, name);
}


/**
 * @file kernel/base/base.h
 * @brief The containers the engine's state is made of: growing arrays and
 *        object ID maps.
 */

#ifndef ENG_KERNEL_BASE_BASE_H
#define ENG_KERNEL_BASE_BASE_H

#include "core/nmo_allocator.h"
#include "engine/nmo_engine.h"
#include "engine/nmo_engine_block.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Every index the engine keeps is a position in the engine array of that kind; -1 is none. */

/* Types several engine headers name: a module's object ID window (kernel/object/module.h), an
   object copy as the managers see it (kernel/lifecycle/scene.h), a manager (kernel/object/manager.h), an
   object kind (kernel/object/object_kind.h) and a scene (kernel/lifecycle/scene.h) */
typedef struct eng_range eng_range_t;
typedef struct eng_copy eng_copy_t;
typedef struct eng_manager_desc eng_manager_desc_t;
typedef struct eng_object_kind eng_object_kind_t;
typedef struct eng_scene eng_scene_t;
typedef struct eng_dependencies eng_dependencies_t;
typedef struct eng_lifecycle_services eng_lifecycle_services_t;

#define ENG_VEC(type) struct { type *data; size_t count; size_t capacity; }

bool eng_vec_reserve(void **data, size_t *capacity, size_t needed, size_t item_size);
#define ENG_VEC_PUSH(vec, out_item)                                                         \
    (eng_vec_reserve((void **)&(vec).data, &(vec).capacity, (vec).count + 1u,               \
                     sizeof(*(vec).data))                                                   \
         ? ((out_item) = &(vec).data[(vec).count++], memset((out_item), 0, sizeof(*(out_item))), true) \
         : false)

typedef struct eng_map_slot {
    nmo_object_id_t key;
    int32_t value;
} eng_map_slot_t;

/* Object ID -> index, open addressing */
typedef struct eng_map {
    eng_map_slot_t *slots;
    size_t capacity;
    size_t count;
    nmo_allocator_t *allocator;
} eng_map_t;

int32_t eng_map_get(const eng_map_t *map, nmo_object_id_t key);
bool eng_map_reserve(eng_map_t *map, size_t additional);
void eng_map_release(eng_map_t *map);
bool eng_map_put(eng_map_t *map, nmo_object_id_t key, int32_t value);

/* A new heap string from a printf format, sized exactly; NULL when out of memory */
char *eng_text_printf(const char *format, ...);

/* The first `length` bytes of `text` in a new heap string; NULL when out of memory */
static inline char *eng_text_copy(const char *text, size_t length)
{
    char *copy = (char *)malloc(length + 1u);
    if (copy != NULL) {
        memcpy(copy, text, length);
        copy[length] = '\0';
    }
    return copy;
}

/* An ARGB word as four floats in 0..1 (r, g, b, a), and back (kernel/base/color.c) */
void eng_color_floats(uint32_t argb, float out[4]);
uint32_t eng_color_argb(const float c[4]);

/* kernel/base/vector.c */
float eng_vector_magnitude(const nmo_vector_t *v);

#endif /* ENG_KERNEL_BASE_BASE_H */

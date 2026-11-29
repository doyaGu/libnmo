/**
 * @file engine_subsystem.h
 * @brief The engine's built-in subsystems as the core sees them: what each
 *        drops when an object is destroyed, does at the points of a frame
 *        and frees with the engine.
 *
 * The kernel's frame, destroy, load and copy paths walk the table in kernel/subsystems.c
 * instead of naming each subsystem. The behavior graphs, parameters, attributes, data
 * arrays, groups, scenes, messages, managers and loaded modules are the
 * core's own and stay out of it.
 */

#ifndef NMO_ENGINE_SUBSYSTEM_H
#define NMO_ENGINE_SUBSYSTEM_H

#include "engine_base.h"
#include "engine_scene.h"

typedef struct eng_range eng_range_t;

/* An object copy as the subsystems see it (kernel/copy.c): the originals and
   their copies in the same order, and the dependency options of the copy */
typedef struct eng_copy {
    const nmo_object_id_t *originals;
    const nmo_object_id_t *copies;
    size_t count;
    const eng_dependencies_t *deps;
} eng_copy_t;

/* CKDependenciesContext::GetClassDependencies for the copy's options */
uint32_t eng_copy_class_dependencies(const eng_copy_t *copy, uint32_t class_id);

typedef struct eng_subsystem {
    const char *name;
    /* `id` is being destroyed: drop what refers to it. Runs in table order,
       after the object's attributes and data array go and before the graphs
       and scenes let go of it. NULL for nothing to drop. */
    void (*forget_object)(nmo_engine_t *engine, nmo_object_id_t id);
    /* The engine is destroyed: free the subsystem's own state. It touches no
       other subsystem's, so the order of these does not matter. NULL for
       nothing to free. */
    void (*free)(nmo_engine_t *engine);
    /* A frame starts, before the console clears and the managers' PreProcess.
       Touches only the subsystem's own state and the frame time. */
    void (*begin_frame)(nmo_engine_t *engine);
    /* After the managers' PreProcess, before a pending scene launches */
    void (*pre_process)(nmo_engine_t *engine);
    /* After the messages and the managers' PostProcess, before the dynamic
       objects are deleted */
    void (*post_process)(nmo_engine_t *engine);
    /* A module's objects in `range` are loaded: build the subsystem's state for
       them. Runs in table order, after the 3D entities and before the
       attributes; the first failure stops the load. */
    nmo_status_t (*load)(nmo_engine_t *engine, const eng_range_t *range);
    /* `copy` takes the subsystem's values of `original`'s class, right after
       its behavior and parameter state; false out of memory. A class has at
       most one such subsystem, so the order does not matter. */
    bool (*copy_values)(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy);
    /* `copy` takes the subsystem's state of `original`, after the kernel's
       own (attributes, 3D sprites, curves, arrays, groups). Table order. */
    void (*copy_state)(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy,
                       const eng_copy_t *set);
} eng_subsystem_t;

/* Every subsystem's forget_object, in table order */
void eng_subsystems_forget_object(nmo_engine_t *engine, nmo_object_id_t id);
/* Every subsystem's free */
void eng_subsystems_free(nmo_engine_t *engine);
/* Every subsystem's begin_frame, pre_process or post_process, in table order */
void eng_subsystems_begin_frame(nmo_engine_t *engine);
void eng_subsystems_pre_process(nmo_engine_t *engine);
void eng_subsystems_post_process(nmo_engine_t *engine);
/* Every subsystem's load, in table order, until one fails */
nmo_status_t eng_subsystems_load(nmo_engine_t *engine, const eng_range_t *range);
/* Every subsystem's copy_values, until one fails; and every copy_state */
bool eng_subsystems_copy_values(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy);
void eng_subsystems_copy_state(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy,
                               const eng_copy_t *set);

#endif /* NMO_ENGINE_SUBSYSTEM_H */

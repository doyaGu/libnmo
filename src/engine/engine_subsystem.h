/**
 * @file engine_subsystem.h
 * @brief The engine's built-in subsystems as the core sees them: what each
 *        drops when an object is destroyed, does at the points of a frame
 *        and frees with the engine.
 *
 * The kernel's frame and destroy paths walk the table in kernel/subsystems.c
 * instead of naming each subsystem. The behavior graphs, parameters, attributes, data
 * arrays, groups, scenes, messages, managers and loaded modules are the
 * core's own and stay out of it.
 */

#ifndef NMO_ENGINE_SUBSYSTEM_H
#define NMO_ENGINE_SUBSYSTEM_H

#include "engine_base.h"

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
} eng_subsystem_t;

/* Every subsystem's forget_object, in table order */
void eng_subsystems_forget_object(nmo_engine_t *engine, nmo_object_id_t id);
/* Every subsystem's free */
void eng_subsystems_free(nmo_engine_t *engine);
/* Every subsystem's begin_frame, pre_process or post_process, in table order */
void eng_subsystems_begin_frame(nmo_engine_t *engine);
void eng_subsystems_pre_process(nmo_engine_t *engine);
void eng_subsystems_post_process(nmo_engine_t *engine);

#endif /* NMO_ENGINE_SUBSYSTEM_H */

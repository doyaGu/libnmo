/** Behavior PreDelete: retire runtime topology without changing the source document. */
#include "../../engine_internal.h"
#include "object/nmo_object_enum_defs.h"

#include <string.h>

static void remove_index(nmo_engine_t *engine, uint32_t first, uint32_t *count, int32_t removed)
{
    uint32_t kept = 0;
    for (uint32_t i = 0; i < *count; i++) {
        int32_t value = engine->indexes.data[first + i];
        if (value != removed) engine->indexes.data[first + kept++] = value;
    }
    *count = kept;
}

void eng_retire_behavior(nmo_engine_t *engine, int32_t index)
{
    eng_clear_ticketed_waits(engine, index);
    /* Destroying a graph also retires its contained behaviors. */
    while (engine->nodes.data[index].child_count > 0) {
        int32_t child = engine->indexes.data[engine->nodes.data[index].first_child];
        eng_destroy_object_now(engine, engine->nodes.data[child].id);
    }
    for (size_t i = 0; i < engine->nodes.count; i++) {
        eng_node_t *graph = &engine->nodes.data[i];
        remove_index(engine, graph->first_child, &graph->child_count, index);
        remove_index(engine, graph->first_stack, &graph->stack_count, index);
    }
    uint32_t object_count = 0;
    eng_object_t *objects = eng_beobjects_slice(engine, &object_count);
    for (uint32_t i = 0; i < object_count; i++) {
        eng_object_t *owner = &objects[i];
        remove_index(engine, owner->first_script, &owner->script_count, index);
    }
    for (size_t i = 0; i < engine->ios.count; i++) {
        eng_io_t *io = &engine->ios.data[i];
        if (io->node != index) continue;
        uint32_t first_link = io->first_link;
        io->active = false;
        io->node = -1;
        io->first_link = 0u;
        io->link_count = 0u;
        eng_free_indexes(engine, first_link);
        for (size_t k = 0; k < engine->links.count; k++) {
            eng_link_t *link = &engine->links.data[k];
            if (link->source == (int32_t)i || link->target == (int32_t)i) {
                link->source = link->target = -1;
                link->delay = 0;
                link->in_delayed_list = false;
            }
        }
    }
    for (size_t i = 0; i < engine->nodes.count; i++) {
        eng_node_t *graph = &engine->nodes.data[i];
        uint32_t kept = 0;
        for (uint32_t k = 0; k < graph->delayed_count; k++) {
            int32_t link = engine->indexes.data[graph->first_delayed + k];
            if (engine->links.data[link].in_delayed_list) {
                engine->indexes.data[graph->first_delayed + kept++] = link;
            }
        }
        graph->delayed_count = kept;
    }
    eng_node_t *node = &engine->nodes.data[index];
    eng_free_indexes(engine, node->first_input);
    eng_free_indexes(engine, node->first_output);
    eng_free_indexes(engine, node->first_pin);
    eng_free_indexes(engine, node->first_pout);
    eng_free_indexes(engine, node->first_local);
    eng_free_indexes(engine, node->first_child);
    eng_free_indexes(engine, node->first_stack);
    eng_free_indexes(engine, node->first_delayed);
    node->first_input = node->first_output = node->first_pin = node->first_pout = 0u;
    node->first_local = node->first_child = node->first_stack = node->first_delayed = 0u;
    node->input_count = node->output_count = node->pin_count = node->pout_count = 0u;
    node->local_count = node->child_count = node->stack_count = node->delayed_count = 0u;
    node->delayed_capacity = 0u;
    node->flags &= ~(uint32_t)(CKBEHAVIOR_ACTIVE | CKBEHAVIOR_WAITSFORMESSAGE | ENG_NEXT_FRAME_FLAGS);
    node->in_stack = false;
    node->scene_active = false;
    node->parent = -1;
    eng_remove_from_level_scene(engine, node->id);
}

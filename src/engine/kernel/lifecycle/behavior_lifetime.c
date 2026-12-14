/** Behavior PreDelete: retire runtime topology without changing the source document. */
#include "../../engine_internal.h"
#include "object/nmo_object_enum_defs.h"

#include <string.h>

static void remove_index(nmo_engine_t *engine, uint32_t first, uint32_t *count, int32_t removed)
{
    uint32_t kept = 0;
    for (uint32_t i = 0; i < *count; i++) {
        int32_t value = NMO_ARRAY_DATA(int32_t, &engine->indexes)[first + i];
        if (value != removed) NMO_ARRAY_DATA(int32_t, &engine->indexes)[first + kept++] = value;
    }
    *count = kept;
}

void eng_retire_behavior(nmo_engine_t *engine, int32_t index)
{
    eng_clear_ticketed_waits(engine, index);
    /* Destroying a graph also retires its contained behaviors. */
    while (NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index].child_count > 0) {
        int32_t child = NMO_ARRAY_DATA(int32_t, &engine->indexes)[NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index].first_child];
        eng_destroy_object_now(engine, NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[child].id);
    }
    int32_t parent_idx = NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index].parent;
    if (parent_idx >= 0 && (size_t)parent_idx < engine->nodes.count) {
        eng_node_t *graph = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[parent_idx];
        remove_index(engine, graph->first_child, &graph->child_count, index);
        remove_index(engine, graph->first_stack, &graph->stack_count, index);
    }
    nmo_object_id_t host_id = NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index].script_host;
    NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index].script_host = 0u;
    if (host_id == UINT32_MAX) {
        uint32_t object_count = 0;
        eng_object_t *objects = eng_beobjects_slice(engine, &object_count);
        for (uint32_t i = 0; i < object_count; i++) {
            eng_object_t *owner = &objects[i];
            remove_index(engine, owner->first_script, &owner->script_count, index);
        }
    } else if (host_id != 0u) {
        eng_object_t *owner = eng_beobject_find(engine, host_id);
        if (owner != NULL) {
            remove_index(engine, owner->first_script, &owner->script_count, index);
        }
    }
    int32_t io_idx = NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index].first_owned_io;
    NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index].first_owned_io = -1;
    while (io_idx >= 0) {
        eng_io_t *io = &NMO_ARRAY_DATA(eng_io_t, &engine->ios)[io_idx];
        int32_t next_io = io->next_owned_io;
        io->next_owned_io = -1;
        if (io->node == index) {
            eng_retire_io_links(engine, io_idx);
        }
        io_idx = next_io;
    }
    eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index];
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
    eng_clear_script_request(engine, node);
    node->flags &= ~(uint32_t)(CKBEHAVIOR_ACTIVE | CKBEHAVIOR_WAITSFORMESSAGE);
    eng_set_node_active(engine, index, false);
    eng_set_node_wait_msg(engine, index, false);
    eng_set_node_in_stack(engine, index, false);
    node->scene_active = false;
    node->parent = -1;
    eng_remove_from_level_scene(engine, node->id);
}

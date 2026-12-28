/** Runtime port edits made by built-in callbacks. The authored behavior stays in the document. */
#include "block_util.h"
#include "engine/sdk/nmo_engine_attribute.h"

#include "object/nmo_class_ids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

#include <stdlib.h>
#include <string.h>

static uint32_t append_range(nmo_engine_t *engine, uint32_t first, uint32_t count)
{
    uint32_t next = eng_alloc_indexes(engine, (size_t)count + 1);
    if (next != UINT32_MAX && count != 0) {
        memcpy(&NMO_ARRAY_DATA(int32_t, &engine->indexes)[next], &NMO_ARRAY_DATA(int32_t, &engine->indexes)[first], count * sizeof(int32_t));
    }
    return next;
}

static int32_t remove_position(nmo_engine_t *engine, uint32_t first, uint32_t *count, uint32_t pos)
{
    if (pos >= *count) return -1;
    int32_t *list = &NMO_ARRAY_DATA(int32_t, &engine->indexes)[first];
    int32_t index = list[pos];
    (*count)--;
    memmove(&list[pos], &list[pos + 1u], (*count - pos) * sizeof(*list));
    return index;
}

bool eng_block_append_io(nmo_engine_block_t *block, bool output, const char *name)
{
    if (block) eng_bump_vm_epoch(block->engine);
    nmo_engine_t *engine = block->engine;
    eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[block->node];
    uint32_t *first = output ? &node->first_output : &node->first_input;
    uint32_t *count = output ? &node->output_count : &node->input_count;
    /* Reserve the side tables before publishing an object into the repository. */
    if (engine->ios.count > INT32_MAX ||
        !eng_hot_ios(engine, &engine->hot, engine->ios.count + 1u) ||
        !NMO_ARRAY_RESERVE(eng_io_t, &engine->ios, engine->ios.count + 1u, engine->world_allocator) ||
        !eng_map_reserve(&engine->io_map, 1)) return false;
    uint32_t next = append_range(engine, *first, *count);
    if (next == UINT32_MAX) return false;
    nmo_object_id_t id = eng_create_runtime_object(engine, NMO_CID_BEHAVIORIO, name);
    if (id == 0) {
        eng_free_indexes(engine, next);
        return false;
    }
    int32_t index = (int32_t)engine->ios.count++;
    eng_set_io_active(engine, index, false);
    node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[block->node];
    NMO_ARRAY_DATA(eng_io_t, &engine->ios)[index] = (eng_io_t){
        .id = id,
        .node = block->node,
        .is_output = output,
        .first_out_link = -1,
        .first_in_link = -1,
        .next_owned_io = node->first_owned_io,
    };
    node->first_owned_io = index;
    (void)eng_map_put(&engine->io_map, id, index); /* its slot was reserved above */
    NMO_ARRAY_DATA(int32_t, &engine->indexes)[next + (*count)++] = index;
    uint32_t old_first = *first;
    *first = next;
    eng_free_indexes(engine, old_first);
    return true;
}

/* Out of the world; hidden when the world cannot take it out now */
static void discard_staged_object(nmo_engine_t *engine, nmo_object_id_t id)
{
    if (!eng_discard_object(engine, id)) {
        eng_set_hidden(engine, id, true);
    }
}

bool nmo_engine_block_replace_outputs(nmo_engine_block_t *block, uint32_t count,
                               void (*name_at)(uint32_t, char *, size_t))
{
    if (block) eng_bump_vm_epoch(block->engine);
    if (block == NULL || (count != 0 && name_at == NULL)) return false;
    nmo_engine_t *engine = block->engine;
    eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[block->node];
    size_t base = engine->ios.count;
    if (base > (size_t)INT32_MAX + 1u || count > (size_t)INT32_MAX + 1u - base ||
        !eng_hot_ios(engine, &engine->hot, base + count) ||
        !NMO_ARRAY_RESERVE(eng_io_t, &engine->ios, base + count, engine->world_allocator) ||
        !eng_map_reserve(&engine->io_map, count)) return false;
    uint32_t first = eng_alloc_indexes(engine, count);
    if (first == UINT32_MAX) return false;

    /* Stage all IO objects before changing the owning Behavior or any links. */
    for (uint32_t i = 0; i < count; i++) {
        char name[32];
        name_at(i, name, sizeof(name));
        nmo_object_id_t id = eng_create_runtime_object(engine, NMO_CID_BEHAVIORIO, name);
        if (id == 0) {
            while (i != 0) discard_staged_object(engine, NMO_ARRAY_DATA(eng_io_t, &engine->ios)[base + --i].id);
            eng_free_indexes(engine, first);
            return false;
        }
        NMO_ARRAY_DATA(eng_io_t, &engine->ios)[base + i] = (eng_io_t){
            .id = id,
            .node = block->node,
            .is_output = true,
            .first_out_link = -1,
            .first_in_link = -1,
            .next_owned_io = -1,
        };
        NMO_ARRAY_DATA(int32_t, &engine->indexes)[first + i] = (int32_t)(base + i);
    }
    while (node->output_count > 0) eng_block_remove_io(block, true, 0, true);
    node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[block->node];
    for (uint32_t i = 0; i < count; i++) {
        int32_t io_idx = (int32_t)(base + i);
        eng_set_io_active(engine, io_idx, false);
        eng_io_t *io = &NMO_ARRAY_DATA(eng_io_t, &engine->ios)[io_idx];
        io->next_owned_io = node->first_owned_io;
        node->first_owned_io = io_idx;
        (void)eng_map_put(&engine->io_map, io->id, io_idx);
    }
    engine->ios.count = base + count;
    uint32_t old_first = node->first_output;
    node->first_output = first;
    node->output_count = count;
    eng_free_indexes(engine, old_first);
    return true;
}

void eng_block_remove_io(nmo_engine_block_t *block, bool output, uint32_t pos, bool destroy)
{
    if (block) eng_bump_vm_epoch(block->engine);
    nmo_engine_t *engine = block->engine;
    eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[block->node];
    int32_t index = output ? remove_position(engine, node->first_output, &node->output_count, pos)
                           : remove_position(engine, node->first_input, &node->input_count, pos);
    if (index < 0 || !destroy) return; /* CKBehavior::RemoveInput leaves the IO object alive. */
    engine->lifecycle->destroy_object_now(engine, NMO_ARRAY_DATA(eng_io_t, &engine->ios)[index].id);
}

static const eng_io_t *block_io(const nmo_engine_block_t *block, bool output, int pos)
{
    if (block == NULL) return NULL;
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &block->engine->nodes)[block->node];
    return eng_node_io(block->engine, node, output, pos);
}

const char *nmo_engine_block_io_name(const nmo_engine_block_t *block, bool output, int pos)
{
    const eng_io_t *io = block_io(block, output, pos);
    return io != NULL ? nmo_engine_object_name(block->engine, io->id) : NULL;
}

bool nmo_engine_block_sync_io_names(nmo_engine_block_t *block,
    const char *const *inputs, uint32_t input_count, const char *const *outputs, uint32_t output_count)
{
    if (!block || (input_count && !inputs) || (output_count && !outputs) ||
        input_count > INT32_MAX || output_count > INT32_MAX) return false;
    nmo_engine_t *engine = block->engine;
    const uint32_t old[] = {(uint32_t)nmo_engine_block_input_count(block),
                            (uint32_t)nmo_engine_block_output_count(block)};
    const uint32_t count[] = {input_count, output_count};
    const char *const *names[] = {inputs, outputs};
    uint32_t live[] = {old[0], old[1]};
    nmo_world_staged_name_t *edits = NULL;
    uint32_t staged = 0;
    /* Append and stage all renames before deleting an IO or changing a link. */
    for (int side = 0; side < 2; ++side) {
        for (uint32_t i = 0; i < count[side]; ++i) {
            const char *name = names[side][i];
            if (!name) goto rollback;
            if (i >= old[side]) {
                if (!eng_block_append_io(block, side != 0, name)) goto rollback;
                ++live[side];
                continue;
            }
            const eng_io_t *io = block_io(block, side != 0, (int)i);
            if (!io) goto rollback;
            const char *previous = nmo_engine_object_name(engine, io->id);
            if (previous && strcmp(previous, name) == 0) continue;
            if (!edits) {
                edits = eng_storage_calloc(engine->host_allocator, input_count + output_count, sizeof(*edits));
                if (!edits || !nmo_world_storage_reserve_name_buckets(engine->world, input_count + output_count))
                    goto rollback;
            }
            if (!nmo_world_storage_stage_name(engine->world, io->id, name, &edits[staged])) goto rollback;
            ++staged;
        }
    }
    for (uint32_t i = 0; i < staged; ++i) nmo_world_storage_commit_name(engine->world, &edits[i]);
    eng_storage_free(engine->host_allocator, edits);
    for (int side = 0; side < 2; ++side)
        while (live[side] > count[side]) eng_block_remove_io(block, side != 0, --live[side], true);
    return true;

rollback:
    while (staged) nmo_world_storage_abort_name(engine->world, &edits[--staged]);
    eng_storage_free(engine->host_allocator, edits);
    for (int side = 0; side < 2; ++side)
        while (live[side] > old[side]) eng_block_remove_io(block, side != 0, --live[side], true);
    return false;
}

bool nmo_engine_block_append_input(nmo_engine_block_t *block, const char *name)
{
    return block != NULL && name != NULL && eng_block_append_io(block, false, name);
}

void nmo_engine_block_detach_input(nmo_engine_block_t *block, uint32_t pos)
{
    if (block != NULL) eng_block_remove_io(block, false, pos, false);
}

bool nmo_engine_block_append_io_pair(nmo_engine_block_t *block, const char *input, const char *output)
{
    if (block == NULL || input == NULL || output == NULL) return false;
    const int position = nmo_engine_block_input_count(block);
    if (!eng_block_append_io(block, false, input)) return false;
    if (eng_block_append_io(block, true, output)) return true;
    eng_block_remove_io(block, false, (uint32_t)position, true);
    return false;
}

void nmo_engine_block_remove_io_pair(nmo_engine_block_t *block, uint32_t input, uint32_t output)
{
    if (block == NULL) return;
    eng_block_remove_io(block, false, input, true);
    eng_block_remove_io(block, true, output, true);
}

bool nmo_engine_block_replace_ports(nmo_engine_block_t *block,
    const char *const *inputs, uint32_t new_inputs, uint32_t old_inputs,
    const char *const *outputs, uint32_t new_outputs, uint32_t old_outputs,
    const nmo_engine_block_output_parameter_t *parameters, uint32_t new_parameters,
    uint32_t old_parameters)
{
    if (block == NULL || (new_inputs && inputs == NULL) || (new_outputs && outputs == NULL) ||
        (new_parameters && parameters == NULL)) return false;
    int input_count = nmo_engine_block_input_count(block);
    int output_count = nmo_engine_block_output_count(block);
    int param_count = nmo_engine_block_output_parameter_count(block);
    for (uint32_t i = 0; i < new_inputs; ++i) {
        if (!eng_block_append_io(block, false, inputs[i])) goto rollback;
    }
    for (uint32_t i = 0; i < new_outputs; ++i) {
        if (!eng_block_append_io(block, true, outputs[i])) goto rollback;
    }
    for (uint32_t i = 0; i < new_parameters; ++i) {
        if (!eng_block_append_parameter(block, ENG_PARAM_OUTPUT, parameters[i].type,
                                        parameters[i].name)) goto rollback;
    }
    for (uint32_t i = 0; i < old_inputs || i < old_outputs; ++i) {
        if (i < old_inputs) eng_block_remove_io(block, false, 0, true);
        if (i < old_outputs) eng_block_remove_io(block, true, 0, true);
    }
    while (old_parameters != 0) {
        eng_block_remove_parameter(block, ENG_PARAM_OUTPUT, --old_parameters);
    }
    return true;

rollback:
    while (nmo_engine_block_input_count(block) > input_count) {
        eng_block_remove_io(block, false, (uint32_t)input_count, true);
    }
    while (nmo_engine_block_output_count(block) > output_count) {
        eng_block_remove_io(block, true, (uint32_t)output_count, true);
    }
    while (nmo_engine_block_output_parameter_count(block) > param_count) {
        eng_block_remove_parameter(block, ENG_PARAM_OUTPUT, (uint32_t)param_count);
    }
    return false;
}

static void unlink_graph_dead_delays(nmo_engine_t *engine, int32_t graph_idx)
{
    if (graph_idx < 0 || (size_t)graph_idx >= engine->nodes.count) return;
    eng_node_t *graph = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[graph_idx];
    if (graph->delayed_count == 0u) return;
    uint32_t kept = 0;
    for (uint32_t j = 0; j < graph->delayed_count; j++) {
        int32_t link = NMO_ARRAY_DATA(int32_t, &engine->indexes)[graph->first_delayed + j];
        if (NMO_ARRAY_DATA(eng_link_t, &engine->links)[link].source >= 0 &&
            NMO_ARRAY_DATA(eng_link_t, &engine->links)[link].target >= 0) {
            NMO_ARRAY_DATA(int32_t, &engine->indexes)[graph->first_delayed + kept++] = link;
        }
    }
    graph->delayed_count = kept;
}

static void retire_link_at(nmo_engine_t *engine, int32_t link_idx)
{
    eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &engine->links)[link_idx];
    int32_t delayed_graph = link->delayed_graph;
    nmo_object_id_t lid = link->id;
    link->source = link->target = -1;
    eng_set_link_delay(engine, link_idx, 0);
    link->in_delayed_list = false;
    link->delayed_graph = -1;
    if (lid != 0u) {
        eng_map_remove(&engine->link_map, lid);
    }
    if (delayed_graph >= 0) {
        unlink_graph_dead_delays(engine, delayed_graph);
    }
}

bool nmo_engine_behavior_redirect_link(nmo_engine_t *engine, nmo_object_id_t id,
                                        nmo_object_id_t destination)
{
    if (!engine || !id || !destination) return false;
    int32_t index = eng_map_get(&engine->link_map, id);
    int32_t other = eng_map_get(&engine->link_map, destination);
    if (index < 0 || other < 0) return false;
    eng_link_t *links = engine->links.data;
    eng_io_t *ios = engine->ios.data;
    eng_link_t *link = &links[index];
    int32_t target = links[other].target;
    if (target < 0 || links[other].graph != link->graph ||
        link->target < 0 || link->in_delayed_list) return false;
    if (link->target == target) return true;

    int32_t *next = &ios[link->target].first_in_link;
    while (*next >= 0 && *next != index) next = &links[*next].next_in_link;
    if (*next < 0) return false;
    *next = link->next_in_link;
    link->target = target;
    link->next_in_link = ios[target].first_in_link;
    ios[target].first_in_link = index;
    eng_bump_vm_epoch(engine);
    return true;
}

static void disconnect_io_links(nmo_engine_t *engine, int32_t io_index)
{
    eng_io_t *io = &NMO_ARRAY_DATA(eng_io_t, &engine->ios)[io_index];
    uint32_t first_link = io->first_link;
    int32_t out_link = io->first_out_link;
    int32_t in_link = io->first_in_link;
    eng_set_io_active(engine, io_index, false);
    io->first_link = 0u;
    io->link_count = 0u;
    io->first_out_link = -1;
    io->first_in_link = -1;
    eng_free_indexes(engine, first_link);
    for (int32_t li = out_link; li >= 0; ) {
        const eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &engine->links)[li];
        int32_t next = link->next_out_link;
        if (link->source == io_index) {
            retire_link_at(engine, li);
        }
        li = next;
    }
    for (int32_t li = in_link; li >= 0; ) {
        const eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &engine->links)[li];
        int32_t next = link->next_in_link;
        if (link->target == io_index) {
            retire_link_at(engine, li);
        }
        li = next;
    }
}

bool nmo_engine_behavior_disconnect(nmo_engine_t *engine, nmo_object_id_t behavior)
{
    if (!engine) return false;
    int32_t index = eng_map_get(&engine->node_map, behavior);
    if (index < 0) return false;
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index];
    for (int32_t io = node->first_owned_io; io >= 0; ) {
        eng_io_t *port = &NMO_ARRAY_DATA(eng_io_t, &engine->ios)[io];
        if (port->node == index) disconnect_io_links(engine, io);
        io = port->next_owned_io;
    }
    eng_behavior_activate(engine, index, false, false);
    eng_bump_vm_epoch(engine);
    return true;
}

void eng_retire_io_links(nmo_engine_t *engine, int32_t io_index)
{
    disconnect_io_links(engine, io_index);
    NMO_ARRAY_DATA(eng_io_t, &engine->ios)[io_index].node = -1;
}

void eng_retire_graph_object(nmo_engine_t *engine, nmo_object_id_t id, uint32_t class_id)
{
    eng_bump_vm_epoch(engine);
    if (class_id == NMO_CID_PARAMETEROUT || class_id == NMO_CID_PARAMETERLOCAL || class_id == NMO_CID_PARAMETER) {
        int32_t p = eng_map_get(&engine->param_map, id);
        if (p >= 0) {
            uint32_t first = NMO_ARRAY_DATA(eng_param_t, &engine->params)[p].first_destination;
            NMO_ARRAY_DATA(eng_param_t, &engine->params)[p].first_destination = 0u;
            NMO_ARRAY_DATA(eng_param_t, &engine->params)[p].destination_count = 0u;
            eng_free_indexes(engine, first);
        }
        return;
    }
    if (class_id == NMO_CID_BEHAVIORLINK) {
        int32_t li = eng_map_get(&engine->link_map, id);
        if (li >= 0) {
            retire_link_at(engine, li);
        }
        return;
    }
    if (class_id != NMO_CID_BEHAVIORIO) return;
    int32_t index = eng_map_get(&engine->io_map, id);
    if (index < 0) return;
    eng_io_t *io = &NMO_ARRAY_DATA(eng_io_t, &engine->ios)[index];
    if (io->node >= 0) {
        eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[io->node];
        uint32_t first = io->is_output ? node->first_output : node->first_input;
        uint32_t *count = io->is_output ? &node->output_count : &node->input_count;
        for (uint32_t i = 0; i < *count; i++) {
            if (NMO_ARRAY_DATA(int32_t, &engine->indexes)[first + i] != index) continue;
            remove_position(engine, first, count, i);
            break;
        }
    }
    eng_retire_io_links(engine, index);
    eng_map_remove(&engine->io_map, id);
}

static uint32_t parameter_range(eng_node_t *node, eng_param_kind_t kind, uint32_t **first, uint32_t **count)
{
    switch (kind) {
    case ENG_PARAM_INPUT:
        *first = &node->first_pin;
        *count = &node->pin_count;
        return NMO_CID_PARAMETERIN;
    case ENG_PARAM_OUTPUT:
        *first = &node->first_pout;
        *count = &node->pout_count;
        return NMO_CID_PARAMETEROUT;
    case ENG_PARAM_LOCAL:
        *first = &node->first_local;
        *count = &node->local_count;
        return NMO_CID_PARAMETERLOCAL;
    default:
        return 0;
    }
}

bool eng_block_insert_parameter(nmo_engine_block_t *block, eng_param_kind_t kind, uint32_t pos,
                                nmo_guid_t type, const char *name)
{
    if (block) eng_bump_vm_epoch(block->engine);
    nmo_engine_t *engine = block->engine;
    uint32_t *first = NULL, *count = NULL;
    uint32_t class_id = parameter_range(&NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[block->node], kind, &first, &count);
    const nmo_type_descriptor_t *desc = nmo_type_registry_find_by_guid(engine->types, type);
    if (class_id == 0 || desc == NULL) return false;
    if (pos > *count) pos = *count;
    uint32_t next = append_range(engine, *first, *count);
    if (next == UINT32_MAX) return false;

    eng_param_t val = {.kind = kind, .type = type, .type_desc = desc,
                       .source = -1, .owner_node = block->node, .operation = -1};
    if (kind != ENG_PARAM_INPUT && !eng_param_resize(engine, &val, desc->size)) {
        eng_free_indexes(engine, next);
        return false;
    }
    val.id = eng_create_runtime_object(engine, class_id, name);
    eng_param_t *slot = NULL;
    if (val.id == 0 || !eng_param_reserve(engine, engine->params.count + 1u) ||
        !NMO_ARRAY_PUSH(&engine->params, engine->world_allocator, slot)) {
        eng_param_release_data(engine, &val);
        if (val.id != 0) engine->lifecycle->destroy_object_now(engine, val.id);
        eng_free_indexes(engine, next);
        return false;
    }
    int32_t index = (int32_t)(engine->params.count - 1u);
    if (!eng_map_put(&engine->param_map, val.id, index)) {
        engine->params.count--;
        eng_param_release_data(engine, &val);
        engine->lifecycle->destroy_object_now(engine, val.id);
        eng_free_indexes(engine, next);
        return false;
    }
    *slot = val;
    eng_param_bind(engine, (uint32_t)index);
    int32_t *list = &NMO_ARRAY_DATA(int32_t, &engine->indexes)[next];
    memmove(&list[pos + 1], &list[pos], (*count - pos) * sizeof(*list));
    list[pos] = index;
    (*count)++;
    uint32_t old_first = *first;
    *first = next;
    eng_free_indexes(engine, old_first);
    return true;
}

bool eng_block_append_parameter(nmo_engine_block_t *block, eng_param_kind_t kind,
                                nmo_guid_t type, const char *name)
{
    return eng_block_insert_parameter(block, kind, UINT32_MAX, type, name);
}

void eng_block_remove_parameter(nmo_engine_block_t *block, eng_param_kind_t kind, uint32_t pos)
{
    if (block) eng_bump_vm_epoch(block->engine);
    nmo_engine_t *engine = block->engine;
    uint32_t *first = NULL, *count = NULL;
    if (parameter_range(&NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[block->node], kind, &first, &count) == 0) return;
    int32_t index = remove_position(engine, *first, count, pos);
    if (index < 0) return;
    for (size_t i = 0; i < engine->params.count; i++) {
        eng_param_t *param = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[i];
        if (param->source == index) param->source = -1;
        uint32_t kept = 0;
        for (uint32_t j = 0; j < param->destination_count; j++) {
            int32_t dest = NMO_ARRAY_DATA(int32_t, &engine->indexes)[param->first_destination + j];
            if (dest != index) NMO_ARRAY_DATA(int32_t, &engine->indexes)[param->first_destination + kept++] = dest;
        }
        param->destination_count = kept;
    }
    for (size_t i = 0; i < engine->operations.count; i++) {
        eng_operation_t *op = &NMO_ARRAY_DATA(eng_operation_t, &engine->operations)[i];
        if (op->in1 == index) op->in1 = -1;
        if (op->in2 == index) op->in2 = -1;
        if (op->out == index) op->out = -1;
    }
    eng_param_t *param = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[index];
    uint32_t first_dest = param->first_destination;
    param->first_destination = 0u;
    param->destination_count = 0u;
    eng_free_indexes(engine, first_dest);
    engine->lifecycle->destroy_object_now(engine, param->id);
    eng_map_put(&engine->param_map, param->id, -1);
    eng_param_release_data(engine, param);
    *param = (eng_param_t){.source = -1, .owner_node = -1, .operation = -1};
}

bool nmo_engine_block_replace_parameter_direction(nmo_engine_block_t *block, bool as_output,
    nmo_guid_t type, const char *name)
{
    if (block == NULL || name == NULL) return false;
    eng_param_kind_t add = as_output ? ENG_PARAM_OUTPUT : ENG_PARAM_INPUT;
    eng_param_kind_t remove = as_output ? ENG_PARAM_INPUT : ENG_PARAM_OUTPUT;
    if (!eng_block_insert_parameter(block, add, 0, type, name)) return false;
    eng_block_remove_parameter(block, remove, 0);
    return true;
}

bool nmo_engine_block_replace_input_tail(nmo_engine_block_t *block, uint32_t prefix, uint32_t count,
                                 nmo_guid_t (*describe)(uint32_t, char *, size_t, const void *),
                                 const void *data)
{
    if (block) eng_bump_vm_epoch(block->engine);
    if (block == NULL || (count != 0 && describe == NULL)) return false;
    nmo_engine_t *engine = block->engine;
    eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[block->node];
    if (prefix > node->pin_count) prefix = node->pin_count;
    size_t base = engine->params.count;
    if (base > (size_t)INT32_MAX + 1u || count > (size_t)INT32_MAX + 1u - base ||
        !eng_param_reserve(engine, base + count) ||
        !NMO_ARRAY_RESERVE(eng_param_t, &engine->params, base + count, engine->world_allocator) ||
        !eng_map_reserve(&engine->param_map, count)) return false;
    uint32_t first = eng_alloc_indexes(engine, (size_t)prefix + count);
    if (first == UINT32_MAX) return false;
    if (prefix != 0) {
        memcpy(&NMO_ARRAY_DATA(int32_t, &engine->indexes)[first], &NMO_ARRAY_DATA(int32_t, &engine->indexes)[node->first_pin],
               (size_t)prefix * sizeof(int32_t));
    }

    /* Publish the new range only once every unbound input has been created. */
    for (uint32_t i = 0; i < count; i++) {
        char name[32];
        nmo_guid_t type = describe(i, name, sizeof(name), data);
        const nmo_type_descriptor_t *desc = nmo_type_registry_find_by_guid(engine->types, type);
        nmo_object_id_t id = desc != NULL ? eng_create_runtime_object(engine, NMO_CID_PARAMETERIN, name) : 0;
        if (id == 0) {
            while (i != 0) discard_staged_object(engine, NMO_ARRAY_DATA(eng_param_t, &engine->params)[base + --i].id);
            eng_free_indexes(engine, first);
            return false;
        }
        NMO_ARRAY_DATA(eng_param_t, &engine->params)[base + i] = (eng_param_t){.id = id, .kind = ENG_PARAM_INPUT,
            .type = type, .type_desc = desc, .source = -1, .owner_node = block->node, .operation = -1};
        NMO_ARRAY_DATA(int32_t, &engine->indexes)[first + prefix + i] = (int32_t)(base + i);
    }
    while (node->pin_count > prefix) {
        eng_block_remove_parameter(block, ENG_PARAM_INPUT, node->pin_count - 1u);
    }
    for (uint32_t i = 0; i < count; i++) {
        (void)eng_map_put(&engine->param_map, NMO_ARRAY_DATA(eng_param_t, &engine->params)[base + i].id, (int32_t)(base + i));
    }
    engine->params.count = base + count;
    for (uint32_t i = 0; i < count; ++i) eng_param_bind(engine, (uint32_t)(base + i));
    uint32_t old_first = node->first_pin;
    node->first_pin = first;
    node->pin_count = prefix + count;
    eng_free_indexes(engine, old_first);
    return true;
}

static bool retype_parameter(nmo_engine_t *engine, eng_param_t *param,
                             const nmo_type_descriptor_t *desc, const char *name)
{
    eng_bump_vm_epoch(engine);
    if (param == NULL || desc == NULL) return false;
    nmo_world_staged_name_t staged = {0};
    if (name != NULL && !nmo_world_storage_stage_name(engine->world, param->id, name, &staged)) {
        return false;
    }

    /* CKParameterIn::SetGUID(..., FALSE) keeps its source. CKParameter::SetType
       keeps the old value for compatible storage with a compatible object class. */
    const nmo_type_descriptor_t *old = param->type_desc;
    if (param->kind != ENG_PARAM_INPUT && desc != old &&
        !(old != NULL && old->size == desc->size && nmo_type_guids_compatible(engine->types, desc->guid, param->type) &&
          (old->object_class_id == 0 || nmo_type_registry_is_class_derived_from(
              engine->types, old->object_class_id, desc->object_class_id)))) {
        if (!eng_param_resize(engine, param, desc->size)) {
            nmo_world_storage_abort_name(engine->world, &staged);
            return false;
        }
        if (param->value.size != 0) {
            void *dst = eng_param_bytes_mut(engine, param);
            if (!dst) {
                nmo_world_storage_abort_name(engine->world, &staged);
                return false;
            }
            memset(dst, 0, param->value.size);
        }
    }
    if (name != NULL) {
        nmo_world_storage_commit_name(engine->world, &staged);
    }
    param->type_desc = desc;
    param->type = desc->guid;
    return true;
}

/* Rename the input and the value holder at the end of its source chain.
 * Intermediate shared inputs keep their names. Stage the full edit so the
 * caller can retry if allocation fails. */
bool nmo_engine_block_rename_input_sources(nmo_engine_block_t *block, uint32_t count,
                                    const char *const *names)
{
    if (block == NULL || (count != 0 && names == NULL)) return false;
    nmo_engine_t *engine = block->engine;
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[block->node];
    if (count == 0) return true;
    if (count > node->pin_count) return false;
    if (!nmo_world_storage_reserve_name_buckets(engine->world, count * 2u)) return false;
    struct {
        eng_param_t *pin, *source;
        nmo_world_staged_name_t pin_name, source_name;
    } *edits = eng_storage_calloc(engine->host_allocator, count, sizeof(*edits));
    if (edits == NULL) return false;

    uint32_t i;
    for (i = 0; i < count; i++) {
        edits[i].pin = eng_node_param(engine, node->first_pin, node->pin_count, i);
        if (edits[i].pin == NULL) break;
        edits[i].source = eng_param_real_source(engine, edits[i].pin);
        if (edits[i].source != NULL && !nmo_world_has(engine->world, edits[i].source->id)) {
            edits[i].source = NULL;
        }
        if (!nmo_world_storage_stage_name(engine->world, edits[i].pin->id, names[i], &edits[i].pin_name)) break;
        if (edits[i].source != NULL &&
            !nmo_world_storage_stage_name(engine->world, edits[i].source->id, names[i], &edits[i].source_name)) break;
    }
    const bool complete = i == count;
    for (i = 0; i < count; i++) {
        if (complete) {
            nmo_world_storage_commit_name(engine->world, &edits[i].pin_name);
            if (edits[i].source != NULL) {
                nmo_world_storage_commit_name(engine->world, &edits[i].source_name);
            }
        } else {
            nmo_world_storage_abort_name(engine->world, &edits[i].pin_name);
            nmo_world_storage_abort_name(engine->world, &edits[i].source_name);
        }
    }
    eng_storage_free(engine->host_allocator, edits);
    return complete;
}

bool eng_block_retype_parameter(nmo_engine_block_t *block, eng_param_kind_t kind, uint32_t pos,
                                nmo_guid_t type, const char *name)
{
    nmo_engine_t *engine = block->engine;
    uint32_t *first = NULL, *count = NULL;
    if (parameter_range(&NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[block->node], kind, &first, &count) == 0) return false;
    return retype_parameter(engine, eng_node_param(engine, *first, *count, pos),
                            nmo_type_registry_find_by_guid(engine->types, type), name);
}

/* CKParameterIn::SetGUID(..., TRUE) walks toward the parent graphs. A direct
 * source is changed only when it is a local owned by the immediate parent. */
bool eng_block_retype_input_chain(nmo_engine_block_t *block, uint32_t pos, nmo_guid_t type, const char *name)
{
    nmo_engine_t *engine = block->engine;
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[block->node];
    const nmo_type_descriptor_t *desc = nmo_type_registry_find_by_guid(engine->types, type);
    eng_param_t *param = eng_node_param(engine, node->first_pin, node->pin_count, pos);
    if (!retype_parameter(engine, param, desc, name)) return false;
    while (param->source >= 0 && param->owner_node >= 0) {
        int32_t parent = NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[param->owner_node].parent;
        eng_param_t *source = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[param->source];
        if (source->owner_node != parent) break;
        if (!param->shared) {
            return source->kind != ENG_PARAM_LOCAL || retype_parameter(engine, source, desc, name);
        }
        if (parent < 0 || source->kind != ENG_PARAM_INPUT) break;
        if (!retype_parameter(engine, source, desc, name)) return false;
        param = source;
    }
    return true;
}

bool nmo_engine_block_append_output(nmo_engine_block_t *block, const char *name)
{
    return block != NULL && name != NULL && eng_block_append_io(block, true, name);
}

void nmo_engine_block_remove_output(nmo_engine_block_t *block, uint32_t pos)
{
    if (block != NULL) eng_block_remove_io(block, true, pos, true);
}

static eng_param_kind_t parameter_role(nmo_engine_block_parameter_role_t role)
{
    switch (role) {
    case NMO_ENGINE_PARAMETER_INPUT: return ENG_PARAM_INPUT;
    case NMO_ENGINE_PARAMETER_OUTPUT: return ENG_PARAM_OUTPUT;
    case NMO_ENGINE_PARAMETER_LOCAL: return ENG_PARAM_LOCAL;
    }
    return ENG_PARAM_PLAIN;
}

static const eng_param_t *block_parameter(const nmo_engine_block_t *block,
    nmo_engine_block_parameter_role_t role, uint32_t position)
{
    if (block == NULL) return NULL;
    nmo_engine_t *engine = block->engine;
    eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[block->node];
    uint32_t *first = NULL, *count = NULL;
    if (parameter_range(node, parameter_role(role), &first, &count) == 0 || position >= *count) return NULL;
    return eng_node_param(engine, *first, *count, (int)position);
}

bool nmo_engine_block_has_parameter(const nmo_engine_block_t *block,
    nmo_engine_block_parameter_role_t role, uint32_t position)
{
    return block_parameter(block, role, position) != NULL;
}

const char *nmo_engine_block_parameter_name(const nmo_engine_block_t *block,
    nmo_engine_block_parameter_role_t role, uint32_t position)
{
    const eng_param_t *value = block_parameter(block, role, position);
    return value != NULL ? nmo_engine_object_name(block->engine, value->id) : NULL;
}

bool nmo_engine_block_insert_parameter(nmo_engine_block_t *block,
    nmo_engine_block_parameter_role_t role, uint32_t position, nmo_guid_t type, const char *name, bool setting)
{
    if (block == NULL || (setting && role != NMO_ENGINE_PARAMETER_LOCAL)) return false;
    eng_param_kind_t kind = parameter_role(role);
    if (!eng_block_insert_parameter(block, kind, position, type, name)) return false;
    if (setting) {
        nmo_engine_t *engine = block->engine;
        eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[block->node];
        uint32_t pos = position < node->local_count ? position : node->local_count - 1u;
        eng_node_param(engine, node->first_local, node->local_count, (int)pos)->setting = true;
    }
    return true;
}

void nmo_engine_block_remove_parameter(nmo_engine_block_t *block,
    nmo_engine_block_parameter_role_t role, uint32_t position)
{
    if (block != NULL) eng_block_remove_parameter(block, parameter_role(role), position);
}

bool nmo_engine_block_retype_parameter(nmo_engine_block_t *block,
    nmo_engine_block_parameter_role_t role, uint32_t position, nmo_guid_t type, const char *name)
{
    return block != NULL && eng_block_retype_parameter(block, parameter_role(role), position, type, name);
}

bool nmo_engine_block_retype_input_chain(nmo_engine_block_t *block,
    uint32_t position, nmo_guid_t type, const char *name)
{
    return block != NULL && eng_block_retype_input_chain(block, position, type, name);
}

void nmo_engine_block_set_local_setting(nmo_engine_block_t *block, int position, bool setting)
{
    if (block) eng_bump_vm_epoch(block->engine);
    if (block == NULL) return;
    nmo_engine_t *engine = block->engine;
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[block->node];
    eng_param_t *param = eng_node_param(engine, node->first_local, node->local_count, position);
    if (param != NULL) param->setting = setting;
}

void nmo_engine_block_read_attribute(nmo_engine_block_t *block, nmo_object_id_t object,
    int32_t type, int output)
{
    if (block == NULL) return;
    nmo_engine_t *engine = block->engine;
    eng_param_t *value = eng_attribute_parameter(engine, eng_attribute_find(engine, object, type));
    eng_param_t *destination = block_output(block, output);
    if (destination != NULL && value != NULL) eng_param_copy(engine, destination, value, false);
}

void nmo_engine_block_write_attribute(nmo_engine_block_t *block, nmo_object_id_t object,
    int32_t type, int input)
{
    if (block == NULL) return;
    nmo_engine_t *engine = block->engine;
    nmo_engine_object_set_attribute(engine, object, type);
    eng_param_t *value = eng_attribute_parameter(engine, eng_attribute_find(engine, object, type));
    if (value == NULL) return;
    eng_param_t *source = input_source(block, input, false);
    if (source != NULL) eng_param_copy(engine, value, source, true);
}

void nmo_engine_block_write_back(nmo_engine_block_t *b, int destination, int source_input)
{
    nmo_engine_t *engine = b->engine;
    const eng_node_t *node = block_node(b);
    eng_param_t *pin = eng_node_param(engine, node->first_pin, node->pin_count, destination);
    if (pin != NULL && !pin->shared && pin->source >= 0) {
        const int32_t dest_index = pin->source;
        eng_param_t *dest = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[dest_index];
        eng_param_t *source = input_source(b, source_input, false);
        if (source != NULL && eng_types_compatible(engine, dest, source) &&
            eng_types_compatible(engine, source, dest)) {
            source = input_source(b, source_input, true);
            if (source != NULL && eng_param_value(engine, source)->data != NULL &&
                eng_param_value(engine, source)->size != 0) {
                eng_param_write(engine, &NMO_ARRAY_DATA(eng_param_t, &engine->params)[dest_index],
                                eng_param_value(engine, source)->data,
                                eng_param_value(engine, source)->size);
            }
        }
    }
}

char *nmo_engine_block_format_input(nmo_engine_block_t *block, int pos,
    nmo_allocator_t *allocator)
{
    eng_param_t *source = block != NULL ? input_source(block, pos, true) : NULL;
    if (source == NULL) return NULL;
    if (nmo_guid_equals(source->type, CKPGUID_STRING)) {
        const char *text = eng_param_value(block->engine, source)->data != NULL &&
                                   eng_param_value(block->engine, source)->size > 0 &&
                                   memchr(eng_param_value(block->engine, source)->data, '\0',
                                          eng_param_value(block->engine, source)->size) != NULL
                               ? (const char *)eng_param_value(block->engine, source)->data
                               : "";
        return nmo_strdup(allocator, text);
    }
    char *formatted = eng_param_text(block->engine, source);
    char *copy = formatted != NULL ? nmo_strdup(allocator, formatted) : NULL;
    eng_storage_free(block->engine->host_allocator, formatted);
    return copy;
}

size_t nmo_engine_block_input_text(nmo_engine_block_t *block, int pos, char *buffer, size_t size)
{
    char *text = eng_param_text(block->engine, input_source(block, pos, false));
    if (text == NULL) {
        if (buffer != NULL && size > 0) {
            buffer[0] = '\0';
        }
        return 0;
    }
    size_t length = strlen(text);
    if (buffer != NULL && size > 0) {
        size_t n = length < size - 1u ? length : size - 1u;
        memcpy(buffer, text, n);
        buffer[n] = '\0';
    }
    eng_storage_free(block->engine->host_allocator, text);
    return length + 1u;
}

nmo_status_t nmo_engine_block_set_output_text(nmo_engine_block_t *block, int pos,
                                              const char *text)
{
    eng_param_t *param = block_output(block, pos);
    return param != NULL ? eng_param_set_text(block->engine, param, text) : NMO_ERR_NOT_FOUND;
}

static char format_conversion(const char *format)
{
    char conversion = 0;
    for (const char *p = format; *p != '\0'; p++) {
        if (*p != '%') {
            continue;
        }
        if (p[1] == '%') {
            p++;
            continue;
        }
        if (conversion != 0) {
            return 0;
        }
        p++;
        while (*p != '\0' && strchr("-+ #0123456789.", *p) != NULL) {
            p++;
        }
        while (*p == 'l' || *p == 'h') {
            p++;
        }
        if (*p == '\0' || strchr("diouxXcfeEgGs", *p) == NULL) {
            return 0;
        }
        conversion = *p;
    }
    return conversion;
}

char *nmo_engine_block_format_input_local(nmo_engine_block_t *b, int pos, int format_local)
{
    if (b == NULL) return NULL;
    eng_param_t *source = input_source(b, pos, true);
    if (source == NULL) {
        return NULL;
    }
    const eng_node_t *node = block_node(b);
    eng_param_t *local = eng_node_param(b->engine, node->first_local, node->local_count, format_local);
    const char *format =
        local != NULL && eng_param_value(b->engine, local)->data != NULL &&
                eng_param_value(b->engine, local)->size > 0 &&
                memchr(eng_param_value(b->engine, local)->data, '\0',
                       eng_param_value(b->engine, local)->size) != NULL
            ? (const char *)eng_param_value(b->engine, local)->data
            : NULL;
    if (format == NULL || format[0] == '\0') {
        return eng_param_text(b->engine, source);
    }
    char conversion = format_conversion(format);
    if (nmo_guid_equals(source->type, CKPGUID_INT)) {
        if (conversion != 0 && strchr("diouxXc", conversion) != NULL) {
            return nmo_alloc_printf(b->engine->host_allocator, format,
                                    eng_param_read_int(b->engine, source));
        }
        return eng_param_text(b->engine, source);
    }
    if (nmo_guid_equals(source->type, CKPGUID_FLOAT)) {
        float value = 0.0f;
        eng_param_read_floats(b->engine, source, &value, 1);
        if (conversion != 0 && strchr("feEgG", conversion) != NULL) {
            return nmo_alloc_printf(b->engine->host_allocator, format, (double)value);
        }
        return eng_param_text(b->engine, source);
    }
    char *text = eng_param_text(b->engine, source);
    if (text == NULL || format[strlen(format) - 1] != 's' || conversion != 's') {
        return text;
    }
    char *formatted = nmo_alloc_printf(b->engine->host_allocator, format, text);
    eng_storage_free(b->engine->host_allocator, text);
    return formatted;
}

nmo_status_t nmo_engine_block_write_string_slice(nmo_engine_block_t *block, int output,
    const char *text, size_t length)
{
    if (block == NULL || text == NULL || length == SIZE_MAX) return NMO_ERR_INVALID_ARGUMENT;
    eng_param_t *dest = block_output(block, output);
    if (dest == NULL) return NMO_ERR_NOT_FOUND;
    if (length >= eng_param_value(block->engine, dest)->size &&
        !eng_param_resize(block->engine, dest, length + 1u)) {
        return NMO_ERR_NOMEM;
    }
    uint8_t *dst = eng_param_bytes_mut(block->engine, dest);
    if (!dst) return NMO_ERR_NOMEM;
    if (length != 0) memmove(dst, text, length);
    dst[length] = '\0';
    return eng_param_write(block->engine, dest, NULL, 0);
}

void nmo_engine_block_reverse_input_string(nmo_engine_block_t *block, int input)
{
    if (block == NULL) return;
    eng_param_t *source = input_source(block, input, true);
    if (source == NULL || eng_param_value(block->engine, source)->data == NULL ||
        memchr(eng_param_value(block->engine, source)->data, '\0',
               eng_param_value(block->engine, source)->size) == NULL) {
        return;
    }
    char *text = (char *)eng_param_bytes_mut(block->engine, source);
    if (!text) return;
    size_t length = strlen(text);
    for (size_t i = 0; i < length / 2u; i++) {
        char value = text[i];
        text[i] = text[length - 1u - i];
        text[length - 1u - i] = value;
    }
    eng_trace_param_write(block->engine, source->id);
}

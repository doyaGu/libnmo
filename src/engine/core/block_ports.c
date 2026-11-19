/** Runtime port edits made by built-in callbacks. The authored behavior stays in the document. */
#include "../engine_internal.h"

#include "object/nmo_class_ids.h"

#include <stdlib.h>
#include <string.h>

static uint32_t append_range(nmo_engine_t *engine, uint32_t first, uint32_t count)
{
    uint32_t next = eng_alloc_indexes(engine, (size_t)count + 1);
    if (next != UINT32_MAX && count != 0) {
        memcpy(&engine->indexes.data[next], &engine->indexes.data[first], count * sizeof(int32_t));
    }
    return next;
}

static int32_t remove_position(nmo_engine_t *engine, uint32_t first, uint32_t *count, uint32_t pos)
{
    if (pos >= *count) return -1;
    int32_t *list = &engine->indexes.data[first];
    int32_t index = list[pos];
    (*count)--;
    memmove(&list[pos], &list[pos + 1u], (*count - pos) * sizeof(*list));
    return index;
}

bool eng_block_append_io(nmo_engine_block_t *block, bool output, const char *name)
{
    nmo_engine_t *engine = block->engine;
    eng_node_t *node = &engine->nodes.data[block->node];
    uint32_t *first = output ? &node->first_output : &node->first_input;
    uint32_t *count = output ? &node->output_count : &node->input_count;
    uint32_t next = append_range(engine, *first, *count);
    if (next == UINT32_MAX) return false;
    nmo_object_id_t id = eng_create_runtime_object(engine, NMO_CID_BEHAVIORIO, name);
    eng_io_t *io = NULL;
    if (id == 0) return false;
    if (!ENG_VEC_PUSH(engine->ios, io)) {
        eng_destroy_object_now(engine, id);
        return false;
    }
    int32_t index = (int32_t)(engine->ios.count - 1u);
    if (!eng_map_put(&engine->io_map, id, index)) {
        engine->ios.count--;
        eng_destroy_object_now(engine, id);
        return false;
    }
    *io = (eng_io_t){.id = id, .node = block->node, .is_output = output};
    engine->indexes.data[next + (*count)++] = index;
    *first = next;
    return true;
}

void eng_block_remove_io(nmo_engine_block_t *block, bool output, uint32_t pos, bool destroy)
{
    nmo_engine_t *engine = block->engine;
    eng_node_t *node = &engine->nodes.data[block->node];
    int32_t index = output ? remove_position(engine, node->first_output, &node->output_count, pos)
                           : remove_position(engine, node->first_input, &node->input_count, pos);
    if (index < 0 || !destroy) return; /* CKBehavior::RemoveInput leaves the IO object alive. */
    eng_io_t *io = &engine->ios.data[index];
    io->active = false;
    io->node = -1;
    for (size_t i = 0; i < engine->links.count; i++) {
        eng_link_t *link = &engine->links.data[i];
        if (link->source == index || link->target == index) {
            link->source = link->target = -1;
            link->delay = 0;
            link->in_delayed_list = false;
        }
    }
    for (size_t i = 0; i < engine->nodes.count; i++) {
        eng_node_t *graph = &engine->nodes.data[i];
        uint32_t kept = 0;
        for (uint32_t j = 0; j < graph->delayed_count; j++) {
            int32_t link = engine->indexes.data[graph->first_delayed + j];
            if (engine->links.data[link].in_delayed_list) {
                engine->indexes.data[graph->first_delayed + kept++] = link;
            }
        }
        graph->delayed_count = kept;
    }
    eng_destroy_object_now(engine, io->id);
    eng_map_put(&engine->io_map, io->id, -1);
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

bool eng_block_append_parameter(nmo_engine_block_t *block, eng_param_kind_t kind,
                                nmo_guid_t type, const char *name)
{
    nmo_engine_t *engine = block->engine;
    uint32_t *first = NULL, *count = NULL;
    uint32_t class_id = parameter_range(&engine->nodes.data[block->node], kind, &first, &count);
    const nmo_type_descriptor_t *desc = nmo_type_registry_find_by_guid(engine->types, type);
    if (class_id == 0 || desc == NULL) return false;
    uint32_t next = append_range(engine, *first, *count);
    if (next == UINT32_MAX) return false;

    eng_param_t val = {.kind = kind, .type = type, .type_desc = desc, .source = -1, .operation = -1};
    if (kind != ENG_PARAM_INPUT && !eng_param_resize(&val, desc->size)) return false;
    val.id = eng_create_runtime_object(engine, class_id, name);
    eng_param_t *slot = NULL;
    if (val.id == 0 || !ENG_VEC_PUSH(engine->params, slot)) {
        free(val.data);
        if (val.id != 0) eng_destroy_object_now(engine, val.id);
        return false;
    }
    int32_t index = (int32_t)(engine->params.count - 1u);
    if (!eng_map_put(&engine->param_map, val.id, index)) {
        engine->params.count--;
        free(val.data);
        eng_destroy_object_now(engine, val.id);
        return false;
    }
    *slot = val;
    engine->indexes.data[next + (*count)++] = index;
    *first = next;
    return true;
}

void eng_block_remove_parameter(nmo_engine_block_t *block, eng_param_kind_t kind, uint32_t pos)
{
    nmo_engine_t *engine = block->engine;
    uint32_t *first = NULL, *count = NULL;
    if (parameter_range(&engine->nodes.data[block->node], kind, &first, &count) == 0) return;
    int32_t index = remove_position(engine, *first, count, pos);
    if (index < 0) return;
    for (size_t i = 0; i < engine->params.count; i++) {
        eng_param_t *param = &engine->params.data[i];
        if (param->source == index) param->source = -1;
        uint32_t kept = 0;
        for (uint32_t j = 0; j < param->destination_count; j++) {
            int32_t dest = engine->indexes.data[param->first_destination + j];
            if (dest != index) engine->indexes.data[param->first_destination + kept++] = dest;
        }
        param->destination_count = kept;
    }
    for (size_t i = 0; i < engine->operations.count; i++) {
        eng_operation_t *op = &engine->operations.data[i];
        if (op->in1 == index) op->in1 = -1;
        if (op->in2 == index) op->in2 = -1;
        if (op->out == index) op->out = -1;
    }
    eng_param_t *param = &engine->params.data[index];
    eng_destroy_object_now(engine, param->id);
    eng_map_put(&engine->param_map, param->id, -1);
    free(param->runtime_name);
    free(param->data);
    *param = (eng_param_t){.source = -1, .operation = -1};
}

/* CKParameterIn::SetGUID with UpdateSource disabled retains the existing wiring. */
bool eng_block_retype_input(nmo_engine_block_t *block, uint32_t pos, nmo_guid_t type, const char *name)
{
    nmo_engine_t *engine = block->engine;
    const eng_node_t *node = &engine->nodes.data[block->node];
    eng_param_t *pin = eng_node_param(engine, node->first_pin, node->pin_count, pos);
    const nmo_type_descriptor_t *desc = nmo_type_registry_find_by_guid(engine->types, type);
    if (pin == NULL || desc == NULL) return false;
    char *renamed = name != NULL ? eng_text_printf("%s", name) : NULL;
    if (name != NULL && renamed == NULL) return false;
    if (renamed != NULL) {
        free(pin->runtime_name);
        pin->runtime_name = renamed;
    }
    pin->type_desc = desc;
    pin->type = type;
    return true;
}

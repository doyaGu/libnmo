/** @file parameter_sources.c Runtime parameter source lookup and rewiring. */

#include "../graph/block_util.h"

#include <stdio.h>
#include <stdlib.h>

/* A parameter named `name` among the behavior's outputs and locals, then its sub-behaviors' (depth first) */
static eng_param_t *find_named_param(nmo_engine_t *engine, int32_t node, const char *name)
{
    const eng_node_t *n = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node];
    for (int pass = 0; pass < 2; pass++) {
        uint32_t first = pass == 0 ? n->first_pout : n->first_local, count = pass == 0 ? n->pout_count : n->local_count;
        for (uint32_t i = 0; i < count; i++) {
            eng_param_t *param = eng_node_param(engine, first, count, (int)i);
            const char *pname = param != NULL ? nmo_engine_object_name(engine, param->id) : NULL;
            if (pname != NULL && strcmp(pname, name) == 0) {
                return param;
            }
        }
    }
    for (uint32_t c = 0; c < n->child_count; c++) {
        eng_param_t *found = find_named_param(engine, *eng_index(engine, n->first_child + c), name);
        if (found != NULL) {
            return found;
        }
    }
    return NULL;
}

/* The inputs (not shared) of the behavior and its sub-behaviors reading a source named `name` read
   `param` instead, the source renamed "~* Replaced by: <param> *~", when the types fit */
static void replace_named_sources(nmo_engine_t *engine, int32_t node, const char *name, eng_param_t *param)
{
    const eng_node_t *n = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node];
    const char *pname = nmo_engine_object_name(engine, param->id);
    for (uint32_t i = 0; i < n->pin_count; i++) {
        eng_param_t *pin = eng_node_param(engine, n->first_pin, n->pin_count, (int)i);
        if (pin == NULL || pin->shared || pin->source < 0) {
            continue;
        }
        eng_param_t *source = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[pin->source];
        const char *sname = nmo_engine_object_name(engine, source->id);
        if (sname == NULL || strcmp(sname, name) != 0 || !eng_types_compatible(engine, source, param)) {
            continue;
        }
        const char *format = "~* Replaced by: %s *~";
        int length = snprintf(NULL, 0, format, pname != NULL ? pname : "(null)");
        char *renamed =
            length >= 0 ? (char *)eng_storage_alloc(engine->host_allocator, (size_t)length + 1)
                        : NULL;
        if (renamed != NULL) {
            snprintf(renamed, (size_t)length + 1, format, pname != NULL ? pname : "(null)");
            (void)eng_set_object_name(engine, source->id, renamed);
            eng_storage_free(engine->host_allocator, renamed);
        }
        pin->source = (int32_t)(param - NMO_ARRAY_DATA(eng_param_t, &engine->params));
    }
    for (uint32_t c = 0; c < n->child_count; c++) {
        replace_named_sources(engine, *eng_index(engine, n->first_child + c), name, param);
    }
}


bool nmo_engine_replace_named_input_sources(nmo_engine_t *engine, nmo_object_id_t from_graph,
    const char *from_name, nmo_object_id_t to_graph, const char *to_name)
{
    if (engine == NULL || from_name == NULL || from_name[0] == '\0' ||
        to_name == NULL || to_name[0] == '\0') return false;
    int32_t from = eng_map_get(&engine->node_map, from_graph);
    int32_t to = eng_map_get(&engine->node_map, to_graph);
    if (from < 0 || to < 0) return false;
    eng_param_t *param = find_named_param(engine, from, from_name);
    if (param == NULL) return false;
    replace_named_sources(engine, to, to_name, param);
    return true;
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
            if (source != NULL && eng_param_value(engine, source)->data != NULL && eng_param_value(engine, source)->size != 0) {
                eng_param_write(engine, &NMO_ARRAY_DATA(eng_param_t, &engine->params)[dest_index], eng_param_value(engine, source)->data, eng_param_value(engine, source)->size);
            }
        }
    }
}

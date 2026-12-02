/* Load the same KernelDelay .nmo as the historical CK2 probe. Each argument
 * is a root input mask for one direct Execute. The output is observed here;
 * the Lean checker supplies the expected mask independently. */
#include "behavior_kernel_parameter_words.h"
#include "bb/nmo_bb_virtools.h"
#include "document/nmo_document_load.h"
#include "engine/engine_internal.h"
#include "engine/sdk/nmo_engine_block.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_context.h"
#include "document/nmo_document_edit.h"
#include <stdio.h>
#include <string.h>

static inline eng_node_t *probe_node(const nmo_engine_t *engine, int32_t i) {
    return &((eng_node_t *)engine->nodes.data)[i];
}
static inline eng_param_t *probe_param(const nmo_engine_t *engine, int32_t i) {
    return &((eng_param_t *)engine->params.data)[i];
}
static inline eng_operation_t *probe_op(const nmo_engine_t *engine, int32_t i) {
    return &((eng_operation_t *)engine->operations.data)[i];
}
static inline int32_t probe_index(const nmo_engine_t *engine, uint32_t i) {
    return ((const int32_t *)engine->indexes.data)[i];
}

static eng_param_t *words[MIXED_MINMAX_WORDS];
static int word_count;
static unsigned visit_no;
static int bad_copy;
static float *clock_ms;
static enum kernel_fixture current_fixture;

void nmo_kernel_probe_active_copy(void)
{
    if (visit_no && current_fixture == K_FALLBACK_NO_OUTPUT) printf("A %u\n", visit_no);
}

static void snapshot(const nmo_engine_t *engine)
{
    uint32_t values[MIXED_MINMAX_WORDS + 1];
    for (int i = 0; i < word_count; ++i)
        memcpy(&values[i], (const uint8_t *)eng_param_value(engine, words[i])->data + 4 * k_sample_lane(), sizeof(values[i]));
    if (clock_ms) memcpy(&values[word_count], clock_ms, 4);
    k_print_words(values, word_count + (clock_ms != NULL));
}

void nmo_kernel_probe_copy(nmo_engine_t *engine, const eng_param_t *source, const eng_param_t *dest,
                           nmo_status_t status)
{
    (void)engine;
    if (!visit_no || (status != NMO_OK && current_fixture != K_IDENTITY_DEMAND && !k_is_fallback(current_fixture))) return;
    int src = 0, dst = 0;
    while (dst < word_count && words[dst] != dest) ++dst;
    if (status == NMO_ERR_INVALID_ARGUMENT && !source) {
        if (current_fixture != K_FALLBACK_NO_FIRST_SLOT) return;
        if (dst == word_count) { bad_copy = 1; return; }
        printf("A %u\n", visit_no);
        return;
    }
    while (src < word_count && words[src] != source) ++src;
    if (src == word_count || dst == word_count) { bad_copy = 1; return; }
    if (clock_ms && k_change_clock(src, dst)) *clock_ms = K_FEEDBACK_DELTA_MS;
    if (status == NMO_OK) printf("C %u %d %d", visit_no, src, dst);
    else if (status == NMO_ERR_NOT_SUPPORTED) printf("F %u %d %d incompatible", visit_no, src, dst);
    else { bad_copy = 1; return; }
    snapshot(engine);
}

static void observe_identity(const nmo_engine_event_t *event, void *context)
{
    const nmo_engine_block_t *child = context;
    if (event->kind == NMO_ENGINE_EVENT_EXECUTE && visit_no &&
        event->behavior_id == probe_node(child->engine, child->node)->id) {
        printf("B %u %d %d %d", visit_no, event->result,
               nmo_engine_block_is_input_active(child, 0), nmo_engine_block_is_output_active(child, 0));
        snapshot(child->engine);
    }
}

static int bind_copy_fixture(nmo_engine_block_t *root, nmo_engine_block_t *child)
{
    nmo_engine_t *engine = root->engine;
    const eng_node_t *g = probe_node(engine, root->node);
    bool computed = current_fixture == K_IDENTITY_DEMAND;
    if (g->child_count != 1 || g->local_count != (computed ? 5u : 6u) ||
        g->pout_count != (computed ? 1u : 2u)) return 0;
    child->engine = engine;
    child->node = probe_index(engine, g->first_child);
    if (child->node < 0 || (size_t)child->node >= engine->nodes.count) return 0;
    const eng_node_t *id = probe_node(engine, child->node);
    if (!id->fn || id->pin_count != (computed ? 4u : 3u) || id->pin_count != id->pout_count) return 0;
    unsigned n = 0;
    for (unsigned i = 0; i < g->local_count; ++i)
        words[n++] = eng_node_param(engine, g->first_local, g->local_count, (int)i);
    for (unsigned i = 0; i < g->pout_count; ++i)
        words[n++] = eng_node_param(engine, g->first_pout, g->pout_count, (int)i);
    if (computed) {
        eng_param_t *result = eng_param_real_source(engine, eng_node_param(engine, id->first_pin, id->pin_count, 1));
        if (!result || result->operation < 0 || result != eng_param_real_source(engine,
            eng_node_param(engine, id->first_pin, id->pin_count, 3))) return 0;
        words[n++] = result;
    }
    for (unsigned i = 0; i < id->pout_count; ++i)
        words[n++] = eng_node_param(engine, id->first_pout, id->pout_count, (int)i);
    if (n != COPY_WORDS) return 0;
    for (unsigned i = 0; i < n; ++i)
        if (!words[i] || !eng_param_value(engine, words[i])->data || eng_param_value(engine, words[i])->size != 4) return 0;
    if (computed) {
        if (eng_types_compatible(engine, words[8], words[6]) || !eng_types_compatible(engine, words[10], words[6]))
            return 0;
    } else {
        eng_param_t *relay = words[6], *bad = words[7];
        if (relay->destination_count != 3 ||
            probe_index(engine, relay->first_destination + 1) != bad - (const eng_param_t *)engine->params.data ||
            eng_param_copy(engine, bad, relay, false) != NMO_ERR_NOT_SUPPORTED ||
            nmo_engine_block_copy_input_to_output(child, 1, 1) != NMO_ERR_NOT_FOUND) return 0;
    }
    nmo_engine_set_trace(engine, observe_identity, child);
    return 1;
}

static int fallback_calls(nmo_engine_block_t *root, int count, char **masks)
{
    nmo_engine_t *engine = root->engine;
    word_count = k_fallback_words(current_fixture);
    const eng_node_t *g = probe_node(engine, root->node);
    bool absent = current_fixture == K_FALLBACK_NO_FIRST_SLOT;
    bool no_output = current_fixture == K_FALLBACK_NO_OUTPUT;
    if (g->pin_count != (no_output ? 1u : absent ? 3u : 2u)) return 1;
    for (int i = 0; i < word_count; ++i) {
        bool local = k_fallback_local(i);
        nmo_object_id_t word = nmo_engine_object_named(engine, k_fallback_name(current_fixture, i),
            local ? NMO_CID_PARAMETERLOCAL : NMO_CID_PARAMETEROUT);
        int32_t idx = eng_map_get(&engine->param_map, word);
        if (!word || idx < 0) return 1;
        words[i] = probe_param(engine, idx);
        if (!eng_param_value(engine, words[i])->data || eng_param_value(engine, words[i])->size != 4) return 1;
    }
    eng_operation_t *operations[2];
    for (int slot = 0; slot < 2; ++slot) {
        if (no_output && slot == 1) {
            nmo_object_id_t id = nmo_engine_object_named(engine, "FNoOutputOperation", NMO_CID_PARAMETEROPERATION);
            int32_t idx = eng_map_get(&engine->operation_map, id);
            if (!id || idx < 0) return 1;
            eng_operation_t *op = probe_op(engine, idx);
            if (op->out >= 0 || op->in1 < 0 || eng_param_real_source(engine, probe_param(engine, op->in1)) != words[F_NOT]) return 1;
            operations[slot] = op;
            continue;
        }
        eng_param_t *out = words[slot ? F_SECOND_OUT : F_FIRST_OUT];
        if (out != eng_param_real_source(engine, eng_node_param(engine, g->first_pin, g->pin_count, slot)) ||
            out->operation < 0) return 1;
        eng_operation_t *op = probe_op(engine, out->operation);
        operations[slot] = op;
        if ((op->in1 < 0) != (absent && slot == 0)) return 1;
        eng_param_t *first = op->in1 < 0 ? NULL : eng_param_real_source(engine, probe_param(engine, op->in1));
        if (absent || (current_fixture == K_FALLBACK_MISSING_FIRST && slot == 0)) {
            if (first || op->in2 < 0 || eng_param_real_source(engine, probe_param(engine, op->in2)) != words[F_NOT])
                return 1;
        } else if (first != words[F_NOT]) return 1;
        uint32_t initial = k_fallback_initial(current_fixture, slot);
        memcpy(eng_param_value(engine, out)->data, &initial, sizeof(initial));
    }
    printf("I"); snapshot(engine);
    for (int j = 0; j < count; ++j) {
        if (strlen(masks[j]) != 1 || masks[j][0] < '0') return 2;
        int action = masks[j][0] - '0', slot = k_fallback_slot(current_fixture, action);
        if (slot < 0) return 2;
        visit_no = (unsigned)j + 1;
        if (action % 2) {
            uint32_t value = 0xdeadbeef;
            nmo_status_t rc = nmo_engine_block_get_input_value(root, slot, &value, sizeof(value));
            printf("G %u %d %u", visit_no, (int)rc, value);
        } else {
            nmo_status_t rc = eng_operation_run(engine, operations[slot]);
            printf("D %u %d", visit_no, (int)rc);
        }
        snapshot(engine);
    }
    return bad_copy;
}

static int binary_calls(nmo_engine_t *engine, int count, char **actions)
{
    if (k_per_second()) {
        clock_ms = &engine->delta;
        *clock_ms = K_INITIAL_DELTA_MS;
    }
    const int first_result = k_first_result(current_fixture);
    word_count = k_binary_words(current_fixture);
    for (int i = 0; i < word_count; ++i) {
        nmo_object_id_t id = nmo_engine_object_named(engine, k_binary_name(current_fixture, i),
            i < 4 ? NMO_CID_PARAMETERLOCAL : NMO_CID_PARAMETEROUT);
        int32_t idx = eng_map_get(&engine->param_map, id);
        if (!id || idx < 0) return 1;
        words[i] = probe_param(engine, idx);
        if (!eng_param_value(engine, words[i])->data || eng_param_value(engine, words[i])->size != (size_t)k_sample_size()) return 1;
    }
    for (int variant = 0; variant < word_count - first_result; ++variant) {
        eng_param_t *out = words[first_result + variant];
        if (out->operation < 0) return 1;
        eng_operation_t *op = probe_op(engine, out->operation);
        const int l = k_binary_source(current_fixture, variant, 0), r = k_unary_tag() ? -1 : k_binary_source(current_fixture, variant, 1);
        if (op->in1 < 0 || op->in2 < 0 ||
            eng_param_real_source(engine, probe_param(engine, op->in1)) != (l < 0 ? NULL : words[l]) ||
            eng_param_real_source(engine, probe_param(engine, op->in2)) != (r < 0 ? NULL : words[r])) return 1;
        const uint32_t initial = k_result_seed(current_fixture, first_result + variant);
        k_write_sample(eng_param_value(engine, out)->data, initial);
    }
    printf("I"); snapshot(engine);
    unsigned pair = 0;
    for (int j = 0; j < count; ++j) {
        visit_no = (unsigned)j + 1;
        int action = k_parse_action(actions[j], k_pair_action(current_fixture) == 16 ? 16 : 9);
        if (action < 0) return 2;
        if (k_has_pair_stimulus(current_fixture) && action == k_pair_action(current_fixture)) {
            const uint32_t *bits = k_float_pair(current_fixture, pair++);
            if (!bits) return 2;
            for (int side = 0; side < 2; ++side)
                k_write_sample(eng_param_value(engine, words[4 + side])->data, bits[side]);
            if (clock_ms) memcpy(clock_ms, &bits[1], 4);
            printf("S %u", visit_no); snapshot(engine);
            continue;
        }
        if (action >= word_count - first_result) return 2;
        eng_param_t *out = words[first_result + action];
        nmo_status_t rc = eng_operation_run(engine, probe_op(engine, out->operation));
        printf("D %u %d", visit_no, (int)rc); snapshot(engine);
    }
    return bad_copy;
}

static int visits(nmo_engine_t *engine, int count, char **masks)
{
    bool parameters = current_fixture != K_DELAY;
    bool identity = current_fixture == K_COPY_FAILURE || current_fixture == K_IDENTITY_DEMAND;
    nmo_object_id_t id = nmo_engine_object_named(engine, k_graph_name(current_fixture), NMO_CID_BEHAVIOR);
    int32_t node = eng_map_get(&engine->node_map, id);
    if (!id || node < 0)
        return 1;
    nmo_engine_block_t root = {.engine = engine, .node = node};
    if (k_is_binary_fixture(current_fixture)) return binary_calls(engine, count, masks);
    if (k_is_fallback(current_fixture)) return fallback_calls(&root, count, masks);
    int inputs_count = identity ? 1 : parameters ? 3 : 2;
    int outputs_count = identity ? 1 : parameters ? 6 : 2;
    if (nmo_engine_block_input_count(&root) != inputs_count || nmo_engine_block_output_count(&root) != outputs_count)
        return 1;
    nmo_engine_block_t child = {0};
    word_count = identity ? COPY_WORDS : K_WORDS;
    if (identity) {
        if (!bind_copy_fixture(&root, &child)) return 1;
    } else if (parameters) {
        for (int j = 0; j < K_WORDS; ++j) {
            nmo_object_id_t word = nmo_engine_object_named(engine, k_word_names[j],
                j < 3 ? NMO_CID_PARAMETERLOCAL : NMO_CID_PARAMETEROUT);
            int32_t idx = eng_map_get(&engine->param_map, word);
            if (!word || idx < 0) { fprintf(stderr, "missing %s\n", k_word_names[j]); return 1; }
            words[j] = probe_param(engine, idx);
            if (eng_param_value(engine, words[j])->size != 4 || !eng_param_value(engine, words[j])->data) return 1;
        }
    }
    if (parameters) { printf("I"); snapshot(engine); }
    engine->delta = 16.0f;
    for (int i = 0; i < count; ++i) {
        if (strlen(masks[i]) != 1 || masks[i][0] < '0' || masks[i][0] >= '0' + (1 << inputs_count))
            return 2;
        unsigned mask = (unsigned)(masks[i][0] - '0');
        for (int slot = 0; slot < inputs_count; ++slot)
            nmo_engine_block_activate_input(&root, slot, (mask & (1u << slot)) != 0);
        for (int slot = 0; slot < outputs_count; ++slot) nmo_engine_block_activate_output(&root, slot, false);
        visit_no = parameters ? (unsigned)i + 1 : 0;
        if (eng_execute_behavior(engine, node) != NMO_ENGINE_BR_OK)
            return 1;
        unsigned outputs = 0;
        for (int slot = 0; slot < outputs_count; ++slot)
            if (nmo_engine_block_is_output_active(&root, slot))
                outputs |= 1u << slot;
        if (parameters) {
            printf("V %u %u", visit_no, outputs);
            snapshot(engine);
        } else printf("V %u\n", outputs);
    }
    visit_no = 0;
    if (identity) nmo_engine_set_trace(engine, NULL, NULL);
    return bad_copy;
}

int main(int argc, char **argv)
{
    current_fixture = argc > 1 ? k_fixture_option(argv[1]) : K_DELAY;
    int parameters = current_fixture != K_DELAY;
    int file = parameters ? 2 : 1;
    if (argc < file + 2)
        return 2;
    nmo_context_t *context = nmo_context_create(NULL);
    nmo_document_t *doc = NULL;
    nmo_engine_t *engine = NULL;
    int status = 1;
    if (context && nmo_document_load_file(context, argv[file], NULL, &doc) == NMO_OK &&
        nmo_engine_create(doc, NULL, &engine) == NMO_OK &&
        (!parameters || nmo_bb_virtools_register(engine) == NMO_OK) &&
        nmo_engine_start(engine, NMO_ENGINE_START_NONE) == NMO_OK)
        status = visits(engine, argc - file - 1, argv + file + 1);
    visit_no = 0;
    if (engine) {
        nmo_engine_set_trace(engine, NULL, NULL);
        nmo_engine_destroy(engine);
    }
    if (doc) nmo_document_release(doc);
    if (context) nmo_context_release(context);
    if (status) fprintf(stderr, "kernel fixture load or execution failed\n");
    return status;
}

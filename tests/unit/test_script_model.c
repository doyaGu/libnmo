#include "test_framework.h"

#include "behavior/nmo_script_index.h"
#include "behavior/nmo_script_model.h"
#include "type/nmo_object_guids.h"
#include "behavior/nmo_behavior_query.h"
#include "core/nmo_array.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_behaviorlink_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_context.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_object_repository.h"
#include "document/nmo_document.h"
#include "document/nmo_object_source.h"
#include "../../src/document/document_internal.h"
#include "type/nmo_param_guids.h"

#include <stdint.h>
#include <string.h>

static nmo_object_id_t test_create_object(nmo_document_t *document,
                                          nmo_class_id_t class_id,
                                          const char *name)
{
    nmo_object_id_t id = 0;
    if (nmo_document_internal_create_object(document, class_id, name, (nmo_guid_t){0, 0}, &id, NULL) !=
        NMO_OK) {
        return 0;
    }
    return id;
}

static void *test_state(nmo_document_t *document, nmo_object_id_t id)
{
    nmo_object_t *object = nmo_object_repository_find_by_id(nmo_document_internal_repository(document), id);
    return object != NULL ? nmo_object_get_state(object) : NULL;
}

static void test_append_id(nmo_array_t *array, nmo_object_id_t id)
{
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(array, id, NULL));
}

static nmo_status_t test_open_document(const char *path,
                                        nmo_context_t **out_ctx,
                                        nmo_document_t **out_document)
{
    char errbuf[256] = {0};
    if (!nmo_document_internal_open_file_with_context(path, out_ctx, out_document, errbuf,
                                                      sizeof(errbuf))) {
        return NMO_ERR_CANT_OPEN_FILE;
    }
    return NMO_OK;
}

static void test_close_document(nmo_context_t *ctx, nmo_document_t *document)
{
    nmo_document_internal_close_with_context(ctx, document);
}

/* The data edge of graph `graph_id` from `source_id` to `target_id`, or NULL. */
static const nmo_script_data_edge_t *test_find_edge(const nmo_script_model_t *model,
                                                    nmo_object_id_t graph_id,
                                                    nmo_object_id_t source_id,
                                                    nmo_object_id_t target_id)
{
    const nmo_script_node_t *graph = nmo_script_model_find_node(model, graph_id);
    size_t count = 0;
    const nmo_script_data_edge_t *edges = nmo_script_model_data_edges(model, &count);
    for (size_t i = 0; graph != NULL && i < graph->data_edge_count; i++) {
        const nmo_script_data_edge_t *edge = &edges[graph->first_data_edge + i];
        if (edge->source_id == source_id && edge->target_id == target_id) {
            return edge;
        }
    }
    return NULL;
}

TEST(script_model, models_a_graph_no_script_holds) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t graph = test_create_object(document, NMO_CID_BEHAVIOR, "Graph");
    nmo_object_id_t child = test_create_object(document, NMO_CID_BEHAVIOR, "Child");
    nmo_object_id_t graph_in = test_create_object(document, NMO_CID_BEHAVIORIO, "Start");
    nmo_object_id_t child_in = test_create_object(document, NMO_CID_BEHAVIORIO, "In");
    nmo_object_id_t child_out = test_create_object(document, NMO_CID_BEHAVIORIO, "Out");
    nmo_object_id_t local = test_create_object(document, NMO_CID_PARAMETERLOCAL, "Speed");
    nmo_object_id_t pin = test_create_object(document, NMO_CID_PARAMETERIN, "Value");
    nmo_object_id_t link = test_create_object(document, NMO_CID_BEHAVIORLINK, "Link");
    ASSERT_TRUE(graph && child && graph_in && child_in && child_out && local && pin && link);

    nmo_behavior_state_t *graph_state = (nmo_behavior_state_t *)test_state(document, graph);
    nmo_behavior_state_t *child_state = (nmo_behavior_state_t *)test_state(document, child);
    nmo_behaviorlink_state_t *link_state = (nmo_behaviorlink_state_t *)test_state(document, link);
    nmo_parameterin_state_t *pin_state = (nmo_parameterin_state_t *)test_state(document, pin);
    ASSERT_NOT_NULL(graph_state);
    ASSERT_NOT_NULL(child_state);
    ASSERT_NOT_NULL(link_state);
    ASSERT_NOT_NULL(pin_state);

    child_state->flags |= CKBEHAVIOR_BUILDINGBLOCK;
    test_append_id(&graph_state->sub_behaviors, child);
    test_append_id(&graph_state->inputs, graph_in);
    test_append_id(&graph_state->local_parameters, local);
    test_append_id(&graph_state->sub_behavior_links, link);
    test_append_id(&child_state->inputs, child_in);
    test_append_id(&child_state->outputs, child_out);
    test_append_id(&child_state->in_parameters, pin);
    nmo_parameterin_set_source_id(pin_state, local);
    nmo_behaviorlink_set_in_io_id(link_state, graph_in);
    nmo_behaviorlink_set_out_io_id(link_state, child_in);
    link_state->activation_delay = 2;


    nmo_script_model_t *model = NULL;
    ASSERT_EQ(NMO_OK, nmo_script_model_build(document, NULL, &model));

    /* The graph is a root although no object holds it as a script */
    size_t root_count = 0;
    const nmo_object_id_t *roots = nmo_script_model_roots(model, &root_count);
    ASSERT_EQ(1u, root_count);
    ASSERT_EQ(graph, roots[0]);

    const nmo_script_node_t *g = nmo_script_model_find_node(model, graph);
    const nmo_script_node_t *c = nmo_script_model_find_node(model, child);
    ASSERT_NOT_NULL(g);
    ASSERT_NOT_NULL(c);
    ASSERT_EQ(NMO_SCRIPT_NODE_GRAPH, g->kind);
    ASSERT_EQ(NMO_SCRIPT_NODE_BUILDING_BLOCK, c->kind);
    ASSERT_EQ(graph, c->parent_id);
    ASSERT_EQ(1u, c->depth);
    ASSERT_EQ(1u, g->child_count);
    ASSERT_EQ(1u, c->input_count);
    ASSERT_EQ(1u, c->output_count);
    ASSERT_TRUE(nmo_script_model_is_ancestor(model, graph, child));
    ASSERT_FALSE(nmo_script_model_is_ancestor(model, child, graph));

    /* The link and its endpoints' nodes */
    size_t link_count = 0;
    const nmo_script_link_t *const *from_start =
        nmo_script_model_links_from_io(model, graph_in, &link_count);
    ASSERT_EQ(1u, link_count);
    ASSERT_EQ(link, from_start[0]->id);
    ASSERT_EQ(graph, from_start[0]->source_node_id);
    ASSERT_EQ(child, from_start[0]->target_node_id);
    ASSERT_EQ(2, from_start[0]->activation_delay);
    nmo_script_model_links_from_io(model, child_out, &link_count);
    ASSERT_EQ(0u, link_count);

    /* The child's input reads the graph's local */
    const nmo_script_param_t *p = nmo_script_model_find_param(model, pin);
    ASSERT_NOT_NULL(p);
    ASSERT_EQ(NMO_SCRIPT_PARAM_INPUT, p->role);
    ASSERT_EQ(child, p->owner_id);
    ASSERT_EQ(local, p->source_id);
    ASSERT_EQ(NMO_SCRIPT_REACH_LOCAL, nmo_script_model_reach(model, graph, local));
    ASSERT_EQ(NMO_SCRIPT_REACH_ANCESTOR_LOCAL, nmo_script_model_reach(model, child, local));
    const nmo_script_data_edge_t *read = test_find_edge(model, graph, local, pin);
    ASSERT_NOT_NULL(read);
    ASSERT_EQ(NMO_SCRIPT_DATA_READ, read->kind);
    ASSERT_EQ(graph, read->source_owner_id);
    ASSERT_EQ(child, read->target_owner_id);
    ASSERT_EQ(NMO_SCRIPT_REACH_LOCAL, read->source_reach);
    ASSERT_EQ(NMO_SCRIPT_REACH_CHILD_INPUT, read->target_reach);
    size_t use_count = 0;
    const nmo_script_data_edge_t *const *uses =
        nmo_script_model_param_uses(model, local, &use_count);
    ASSERT_EQ(1u, use_count);
    ASSERT_TRUE(uses[0] == read);

    char label[64];
    nmo_script_model_label(model, child, label, sizeof(label));
    char expected[64];
    snprintf(expected, sizeof(expected), "Child#%u", (unsigned)child);
    ASSERT_STR_EQ(expected, label);
    ASSERT_STR_EQ("local", nmo_script_reach_name(read->source_reach));

    nmo_script_model_destroy(model);
    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(script_model, separates_role_from_function_metadata) {
    const uint32_t flags[] = {
        CKBEHAVIOR_SCRIPT | CKBEHAVIOR_BUILDINGBLOCK | CKBEHAVIOR_USEFUNCTION,
        CKBEHAVIOR_USEFUNCTION,
        CKBEHAVIOR_BUILDINGBLOCK,
    };
    const nmo_script_node_kind_t roles[] = {
        NMO_SCRIPT_NODE_SCRIPT, NMO_SCRIPT_NODE_GRAPH, NMO_SCRIPT_NODE_BUILDING_BLOCK,
    };
    const nmo_guid_t prototype = NMO_GUID(0x302561c4, 0x0d282980);
    for (size_t i = 0; i < sizeof(flags) / sizeof(flags[0]); i++) {
        nmo_context_t *ctx = nmo_context_create(NULL);
        ASSERT_NOT_NULL(ctx);
        nmo_document_t *document = nmo_document_create(ctx, NULL);
        ASSERT_NOT_NULL(document);
        nmo_object_id_t id = test_create_object(document, NMO_CID_BEHAVIOR, "Behavior");
        nmo_behavior_state_t *state = test_state(document, id);
        ASSERT_NOT_NULL(state);
        state->flags = flags[i];
        state->block_guid = prototype;
        state->block_version = 0x00010000u;

        nmo_script_model_t *model = NULL;
        ASSERT_EQ(NMO_OK, nmo_script_model_build(document, NULL, &model));
        const nmo_script_node_t *node = nmo_script_model_find_node(model, id);
        ASSERT_NOT_NULL(node);
        ASSERT_EQ(roles[i], node->kind);
        ASSERT_EQ(flags[i], node->flags);
        if ((flags[i] & CKBEHAVIOR_USEFUNCTION) != 0) {
            ASSERT_TRUE(nmo_guid_equals(prototype, node->prototype_guid));
        } else {
            ASSERT_TRUE(nmo_guid_is_null(node->prototype_guid));
        }
        nmo_script_model_destroy(model);
        test_close_document(ctx, document);
    }
}

TEST(script_model, rejects_cyclic_and_multiple_parent_hierarchies) {
    for (unsigned mode = 0; mode < 3; mode++) {
        nmo_context_t *ctx = nmo_context_create(NULL);
        ASSERT_NOT_NULL(ctx);
        nmo_document_t *document = nmo_document_create(ctx, NULL);
        ASSERT_NOT_NULL(document);
        nmo_object_id_t a = test_create_object(document, NMO_CID_BEHAVIOR, "A");
        nmo_object_id_t b = test_create_object(document, NMO_CID_BEHAVIOR, "B");
        nmo_object_id_t c = test_create_object(document, NMO_CID_BEHAVIOR, "C");
        nmo_behavior_state_t *sa = test_state(document, a), *sb = test_state(document, b);
        test_append_id(&sa->sub_behaviors, b);
        if (mode == 0) { /* no root */
            test_append_id(&sb->sub_behaviors, a);
        } else if (mode == 1) { /* a reachable cycle */
            test_append_id(&sb->sub_behaviors, b);
        } else { /* two parents */
            nmo_behavior_state_t *sc = test_state(document, c);
            test_append_id(&sc->sub_behaviors, b);
        }
        nmo_script_model_t *model = NULL;
        ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_script_model_build(document, NULL, &model));
        ASSERT_NULL(model);
        test_close_document(ctx, document);
    }
}

TEST(script_model, models_ballance_base_scripts) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_context_t *ctx = NULL;
    nmo_document_t *document = NULL;
    ASSERT_EQ(NMO_OK, test_open_document(NMO_TEST_DATA_FILE("Ballance/base.cmo"),
                                          &ctx, &document));
    nmo_script_model_t *model = NULL;
    ASSERT_EQ(NMO_OK, nmo_script_model_build(document, NULL, &model));

    /* Loading_Manager #363 is a script; Register & Activate Init_Script #237 a graph in it */
    const nmo_script_node_t *script = nmo_script_model_find_node(model, 363);
    const nmo_script_node_t *graph = nmo_script_model_find_node(model, 237);
    ASSERT_NOT_NULL(script);
    ASSERT_NOT_NULL(graph);
    ASSERT_EQ(NMO_SCRIPT_NODE_SCRIPT, script->kind);
    ASSERT_TRUE(script->owner_object_id != 0);
    ASSERT_EQ(NMO_SCRIPT_NODE_GRAPH, graph->kind);
    ASSERT_EQ(363u, graph->parent_id);

    /* Op #160 runs Subtraction; its name needs the Virtools data the CLI loads */
    const nmo_script_node_t *op = nmo_script_model_find_node(model, 160);
    ASSERT_NOT_NULL(op);
    ASSERT_NOT_NULL(op->operation_name);
    ASSERT_EQ(0x67641171u, op->operation_guid.d1);
    ASSERT_EQ(0x6499077Au, op->operation_guid.d2);
    char label[64];
    nmo_script_model_label(model, 160, label, sizeof(label));
    ASSERT_TRUE(strncmp(label, "Op(", 3) == 0);

    /* A sub-behavior output writes a local: TT List ScreenModes #411 into Screen Modes #660 */
    const nmo_script_data_edge_t *write = test_find_edge(model, 660, 410, 409);
    ASSERT_NOT_NULL(write);
    ASSERT_EQ(NMO_SCRIPT_DATA_WRITE, write->kind);
    ASSERT_EQ(411u, write->source_owner_id);
    ASSERT_EQ(NMO_SCRIPT_REACH_CHILD_OUTPUT, write->source_reach);
    ASSERT_EQ(NMO_SCRIPT_REACH_LOCAL, write->target_reach);

    /* Every graph's data edges stay inside its range */
    size_t node_count = 0, edge_count = 0;
    const nmo_script_node_t *nodes = nmo_script_model_nodes(model, &node_count);
    const nmo_script_data_edge_t *edges = nmo_script_model_data_edges(model, &edge_count);
    size_t total = 0;
    for (size_t i = 0; i < node_count; i++) {
        for (size_t e = 0; e < nodes[i].data_edge_count; e++) {
            ASSERT_EQ(nodes[i].id, edges[nodes[i].first_data_edge + e].graph_id);
        }
        total += nodes[i].data_edge_count;
    }
    ASSERT_EQ(edge_count, total);

    char value[64];
    ASSERT_EQ(NMO_OK, nmo_script_model_param_value(model, write->target_id, value,
                                                   sizeof(value)));

    /* Get Object By Name #3682 reads the name local #3674, which two Additions write:
     * its saved "DB_Highscore_Lv02" is only the value it starts with */
    nmo_object_id_t holder = 0;
    ASSERT_EQ(NMO_SCRIPT_VALUE_WRITTEN, nmo_script_model_value_source(model, 3675, &holder));
    ASSERT_EQ(3674u, holder);
    size_t writer_count = 0;
    const nmo_script_data_edge_t *const *writers =
        nmo_script_model_param_writers(model, holder, &writer_count);
    ASSERT_EQ(2u, writer_count);
    ASSERT_EQ(NMO_SCRIPT_DATA_WRITE, writers[0]->kind);
    ASSERT_EQ(holder, writers[1]->target_id);
    /* so is the Screen Modes local TT List ScreenModes writes; nothing writes the output */
    ASSERT_EQ(NMO_SCRIPT_VALUE_WRITTEN,
              nmo_script_model_value_source(model, write->target_id, &holder));
    ASSERT_EQ(write->target_id, holder);
    (void)nmo_script_model_param_writers(model, write->source_id, &writer_count);
    ASSERT_EQ(0u, writer_count);

    nmo_script_model_destroy(model);
    test_close_document(ctx, document);
}

TEST(script_model, names_the_holder_of_an_exported_input) {
    TEST_REQUIRE_FIXTURE("Ballance/Menu.nmo");
    nmo_context_t *ctx = NULL;
    nmo_document_t *document = NULL;
    ASSERT_EQ(NMO_OK, test_open_document(NMO_TEST_DATA_FILE("Ballance/Menu.nmo"),
                                          &ctx, &document));
    nmo_script_model_t *model = NULL;
    ASSERT_EQ(NMO_OK, nmo_script_model_build(document, NULL, &model));

    /*
     * Folded graph Secure Key #464 lists Key Event #434's input #432 as its own.
     * Read in Keyboard #541 it is the graph's input; inside #464, Key Event's.
     */
    const nmo_script_param_t *pin = nmo_script_model_find_param(model, 432);
    ASSERT_NOT_NULL(pin);
    const nmo_script_data_edge_t *outer = test_find_edge(model, 541, pin->source_id, 432);
    const nmo_script_data_edge_t *inner = test_find_edge(model, 464, pin->source_id, 432);
    ASSERT_NOT_NULL(outer);
    ASSERT_NOT_NULL(inner);
    ASSERT_EQ(464u, outer->target_owner_id);
    ASSERT_EQ(434u, inner->target_owner_id);
    ASSERT_EQ(NMO_SCRIPT_REACH_CHILD_INPUT, inner->target_reach);
    ASSERT_EQ(NMO_SCRIPT_REACH_ANCESTOR_LOCAL, inner->source_reach);

    nmo_script_model_destroy(model);
    test_close_document(ctx, document);
}

/* The use of building block `node_id`, or NULL. */
static const nmo_script_use_t *test_find_use(const nmo_script_index_t *index,
                                             nmo_object_id_t node_id)
{
    size_t count = 0;
    const nmo_script_use_t *uses = nmo_script_index_uses(index, &count);
    for (size_t i = 0; i < count; i++) {
        if (uses[i].node_id == node_id) {
            return &uses[i];
        }
    }
    return NULL;
}

TEST(script_index, indexes_messages_arrays_and_scripts) {
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    nmo_context_t *ctx = NULL;
    nmo_document_t *document = NULL;
    ASSERT_EQ(NMO_OK, test_open_document(NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"),
                                          &ctx, &document));
    nmo_script_model_t *model = NULL;
    nmo_script_index_t *index = NULL;
    ASSERT_EQ(NMO_OK, nmo_script_model_build(document, NULL, &model));
    ASSERT_EQ(NMO_OK, nmo_script_index_build(document, model, &index));

    /* Send Message #495 sends "BallNav deactivate" to All_Gameplay #10713 */
    const nmo_script_use_t *send = test_find_use(index, 495);
    ASSERT_NOT_NULL(send);
    ASSERT_EQ(NMO_SCRIPT_USE_MESSAGE_SEND, send->kind);
    ASSERT_STR_EQ("BallNav deactivate", send->message);
    ASSERT_EQ(NMO_SCRIPT_ROUTE_OBJECT, send->route);
    ASSERT_EQ(10713u, send->route_object_id);
    ASSERT_EQ(877u, send->graph_id);
    ASSERT_EQ(3128u, send->root_id);

    /* Send Message #845 sends to All_Sound, which Gameplay_Init looks up by name in
     * another file */
    const nmo_script_use_t *by_name_dest = test_find_use(index, 845);
    ASSERT_NOT_NULL(by_name_dest);
    ASSERT_EQ(NMO_SCRIPT_ROUTE_OBJECT, by_name_dest->route);
    ASSERT_EQ(0u, by_name_dest->route_object_id);
    ASSERT_STR_EQ("All_Sound", by_name_dest->route_object_name);

    /* Send Message To Group #10664 sends "Donner" to the group All_Sound */
    const nmo_script_use_t *to_group = test_find_use(index, 10664);
    ASSERT_NOT_NULL(to_group);
    ASSERT_EQ(NMO_SCRIPT_ROUTE_GROUP, to_group->route);
    ASSERT_STR_EQ("All_Sound", to_group->route_object_name);

    /* Wait Message #3074 has no target: it waits on the object its script belongs to */
    const nmo_script_use_t *wait = test_find_use(index, 3074);
    ASSERT_NOT_NULL(wait);
    ASSERT_EQ(NMO_SCRIPT_USE_MESSAGE_WAIT, wait->kind);
    ASSERT_EQ(NMO_SCRIPT_ROUTE_OBJECT, wait->route);
    ASSERT_EQ(10713u, wait->route_object_id);
    ASSERT_STR_EQ("object", nmo_script_route_name(wait->route));

    /* Get Cell #989 reads column Ball_Pos_Frame of CurrentLevel #10703 */
    const nmo_script_use_t *read = test_find_use(index, 989);
    ASSERT_NOT_NULL(read);
    ASSERT_EQ(NMO_SCRIPT_USE_ARRAY_READ, read->kind);
    ASSERT_EQ(10703u, read->object_id);
    ASSERT_STR_EQ("Ball_Pos_Frame", read->column_name);

    /* Get Cell #1300 reads the array Gameplay_Init looks up as "AllLevel" */
    const nmo_script_use_t *by_name = test_find_use(index, 1300);
    ASSERT_NOT_NULL(by_name);
    ASSERT_EQ(0u, by_name->object_id);
    ASSERT_STR_EQ("AllLevel", by_name->object_name);
    ASSERT_EQ(2, by_name->column);

    /* Activate Script #1094 activates Gameplay_Energy #4969 */
    const nmo_script_use_t *activate = test_find_use(index, 1094);
    ASSERT_NOT_NULL(activate);
    ASSERT_EQ(NMO_SCRIPT_USE_SCRIPT_ACTIVATE, activate->kind);
    ASSERT_EQ(4969u, activate->object_id);
    ASSERT_STR_EQ("activate", nmo_script_use_kind_name(activate->kind));

    nmo_script_index_destroy(index);
    nmo_script_model_destroy(model);
    test_close_document(ctx, document);
}

TEST(script_index, indexes_function_scripts_without_changing_their_role) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_id_t id = test_create_object(document, NMO_CID_BEHAVIOR, "Function Script");
    nmo_object_id_t input = test_create_object(document, NMO_CID_PARAMETERIN, "Message");
    nmo_behavior_state_t *state = test_state(document, id);
    nmo_parameterin_state_t *pin = test_state(document, input);
    ASSERT_NOT_NULL(state);
    ASSERT_NOT_NULL(pin);
    state->flags = CKBEHAVIOR_SCRIPT | CKBEHAVIOR_BUILDINGBLOCK | CKBEHAVIOR_USEFUNCTION;
    state->block_guid = NMO_GUID(0x12345678, 0x87654321);
    pin->type_guid = CKPGUID_MESSAGE;
    nmo_parameterin_set_owner_id(pin, id);
    test_append_id(&state->in_parameters, input);
    nmo_script_model_t *model = NULL;
    nmo_script_index_t *index = NULL;
    ASSERT_EQ(NMO_OK, nmo_script_model_build(document, NULL, &model));
    ASSERT_EQ(NMO_SCRIPT_NODE_SCRIPT, nmo_script_model_find_node(model, id)->kind);
    ASSERT_EQ(NMO_OK, nmo_script_index_build(document, model, &index));
    const nmo_script_use_t *use = test_find_use(index, id);
    ASSERT_NOT_NULL(use);
    ASSERT_EQ(NMO_SCRIPT_USE_MESSAGE_OTHER, use->kind);
    ASSERT_EQ(id, use->root_id);
    ASSERT_EQ(input, use->key_param_id);
    nmo_script_index_destroy(index);
    nmo_script_model_destroy(model);
    test_close_document(ctx, document);
}

TEST(script_model, decodes_saved_values_as_data) {
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    nmo_context_t *ctx = NULL;
    nmo_document_t *document = NULL;
    ASSERT_EQ(NMO_OK, test_open_document(NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"),
                                          &ctx, &document));
    nmo_script_model_t *model = NULL;
    ASSERT_EQ(NMO_OK, nmo_script_model_build(document, NULL, &model));

    /* Every kind of value a script saves turns up */
    size_t kinds[NMO_SCRIPT_DATUM_OTHER + 1] = {0};
    size_t param_count = 0;
    const nmo_script_param_t *params = nmo_script_model_params(model, &param_count);
    char text[256];
    nmo_script_datum_t datum;
    for (size_t i = 0; i < param_count; i++) {
        if (nmo_script_model_param_datum(model, params[i].id, &datum, text, sizeof(text)) ==
            NMO_OK) {
            kinds[datum.kind]++;
        }
    }
    for (int kind = NMO_SCRIPT_DATUM_BOOLEAN; kind < NMO_SCRIPT_DATUM_OTHER; kind++) {
        ASSERT_TRUE(kinds[kind] > 0);
    }

    /* Send Message #495 sends the message its Message input reads */
    const nmo_script_node_t *send = nmo_script_model_find_node(model, 495);
    ASSERT_NOT_NULL(send);
    nmo_object_id_t holder = 0;
    const nmo_script_param_t *message = NULL;
    for (size_t i = 0; i < send->param_count; i++) {
        if (strcmp(params[send->first_param + i].name, "Message") == 0) {
            message = &params[send->first_param + i];
        }
    }
    ASSERT_NOT_NULL(message);
    ASSERT_EQ(NMO_SCRIPT_VALUE_SAVED, nmo_script_model_value_source(model, message->id, &holder));
    ASSERT_EQ(NMO_OK, nmo_script_model_param_datum(model, holder, &datum, text, sizeof(text)));
    ASSERT_EQ(NMO_SCRIPT_DATUM_MESSAGE, datum.kind);
    ASSERT_STR_EQ("BallNav deactivate", datum.text);

    /* An input holds no value of its own */
    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_script_model_param_datum(model, message->id, &datum, text, sizeof(text)));
    ASSERT_EQ(NMO_SCRIPT_DATUM_NONE, datum.kind);

    nmo_script_model_destroy(model);
    test_close_document(ctx, document);
}

/* A source over the document that counts its calls, to see the model read through it */
typedef struct counting_source {
    nmo_object_source_t inner;
    size_t calls;
} counting_source_t;

static nmo_class_id_t counted_class(void *user, nmo_object_id_t id)
{
    counting_source_t *c = user;
    c->calls++;
    return c->inner.class_of(c->inner.user, id);
}

static const void *counted_state(void *user, nmo_object_id_t id)
{
    counting_source_t *c = user;
    c->calls++;
    return c->inner.state(c->inner.user, id);
}

static const void *counted_layer(void *user, nmo_object_id_t id, const nmo_type_descriptor_t *layer)
{
    counting_source_t *c = user;
    c->calls++;
    return c->inner.layer(c->inner.user, id, layer);
}

static const char *counted_name(void *user, nmo_object_id_t id)
{
    counting_source_t *c = user;
    c->calls++;
    return c->inner.name(c->inner.user, id);
}

static bool counted_next(void *user, size_t *cursor, nmo_object_id_t *out_id)
{
    counting_source_t *c = user;
    c->calls++;
    return c->inner.next(c->inner.user, cursor, out_id);
}

#define SAME_ARRAY(accessor, a, b)                                                     \
    do {                                                                               \
        size_t na = 0, nb = 0;                                                         \
        const void *pa = accessor(a, &na), *pb = accessor(b, &nb);                     \
        ASSERT_EQ(na, nb);                                                             \
        if (na != 0) ASSERT_MEM_EQ(pa, pb, na * sizeof(*accessor(a, NULL)));            \
    } while (0)

/* A model built from the document's source, through a source that only forwards, is the
   document's model: the same arrays (names are the same document strings) and the same
   values read back */
TEST(script_model, a_model_from_the_documents_source_is_the_documents)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"), NULL,
                                             NULL, &document));
    nmo_script_model_t *built = NULL, *from = NULL;
    ASSERT_EQ(NMO_OK, nmo_script_model_build(document, NULL, &built));
    counting_source_t counting = {0};
    ASSERT_EQ(NMO_OK, nmo_document_object_source(document, &counting.inner));
    nmo_object_source_t source = counting.inner;
    source.user = &counting;
    source.class_of = counted_class;
    source.state = counted_state;
    source.layer = counted_layer;
    source.name = counted_name;
    source.next = counted_next;
    source.message_name = NULL; /* the values are compared through the document's source below */
    ASSERT_EQ(NMO_OK, nmo_script_model_build_from(&source, NULL, &from));
    ASSERT_GT(counting.calls, (size_t)1000);
    SAME_ARRAY(nmo_script_model_nodes, built, from);
    SAME_ARRAY(nmo_script_model_roots, built, from);
    SAME_ARRAY(nmo_script_model_children, built, from);
    SAME_ARRAY(nmo_script_model_ios, built, from);
    SAME_ARRAY(nmo_script_model_params, built, from);
    SAME_ARRAY(nmo_script_model_operations, built, from);
    SAME_ARRAY(nmo_script_model_links, built, from);
    SAME_ARRAY(nmo_script_model_data_edges, built, from);
    size_t nodes = 0;
    (void)nmo_script_model_nodes(built, &nodes);
    ASSERT_GT(nodes, (size_t)100);
    nmo_script_model_destroy(from);
    /* The document's own source: every parameter's value text is the same */
    ASSERT_EQ(NMO_OK, nmo_document_object_source(document, &source));
    ASSERT_EQ(NMO_OK, nmo_script_model_build_from(&source, NULL, &from));
    size_t params = 0;
    const nmo_script_param_t *list = nmo_script_model_params(built, &params);
    size_t texts = 0;
    for (size_t i = 0; i < params; i++) {
        char a[256], b[256]; /* nmo_script_model_param_value fills a caller's buffer */
        nmo_status_t sa = nmo_script_model_param_value(built, list[i].id, a, sizeof(a));
        nmo_status_t sb = nmo_script_model_param_value(from, list[i].id, b, sizeof(b));
        ASSERT_EQ(sa, sb);
        if (sa == NMO_OK) {
            ASSERT_STR_EQ(a, b);
            texts++;
        }
    }
    ASSERT_GT(texts, (size_t)100);
    nmo_script_model_destroy(from);
    nmo_script_model_destroy(built);
    nmo_document_release(document);
    nmo_context_release(ctx);
}

/* Every script's owner in the model is the one the behavior query gives (the first object
   listing it, by the object's own type), with and without an explicit type GUID */
static void assert_owners_match_the_query(nmo_document_t *document, size_t at_least)
{
    nmo_script_model_t *model = NULL;
    ASSERT_EQ(NMO_OK, nmo_script_model_build(document, NULL, &model));
    nmo_array_t scripts;
    ASSERT_EQ(NMO_OK, nmo_array_init(&scripts, sizeof(nmo_behavior_script_view_t), 32, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_query_collect_scripts(document, &scripts));
    const nmo_behavior_script_view_t *views = scripts.data;
    size_t checked = 0;
    for (size_t i = 0; i < scripts.count; i++) {
        bool first = true;
        for (size_t j = 0; j < i; j++) first = first && views[j].script_id != views[i].script_id;
        const nmo_script_node_t *node = nmo_script_model_find_node(model, views[i].script_id);
        if (!first || node == NULL || node->parent_id != 0) continue;
        ASSERT_EQ(views[i].owner_id, node->owner_object_id);
        checked++;
    }
    size_t roots = 0;
    const nmo_object_id_t *root = nmo_script_model_roots(model, &roots);
    for (size_t r = 0; r < roots; r++) {
        bool listed = false;
        for (size_t i = 0; i < scripts.count && !listed; i++) {
            listed = views[i].script_id == root[r];
        }
        if (!listed) ASSERT_EQ(0u, nmo_script_model_find_node(model, root[r])->owner_object_id);
    }
    ASSERT_GE(checked, at_least);
    ASSERT_GT(roots, (size_t)0);
    nmo_array_dispose(&scripts);
    nmo_script_model_destroy(model);
}

TEST(script_model, script_owners_are_the_behavior_querys)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"), NULL,
                                             NULL, &document));
    assert_owners_match_the_query(document, 1);
    /* An owner whose explicit type GUID says it is no BeObject owns nothing, as the query says */
    nmo_array_t scripts;
    ASSERT_EQ(NMO_OK, nmo_array_init(&scripts, sizeof(nmo_behavior_script_view_t), 32, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_query_collect_scripts(document, &scripts));
    ASSERT_GT(scripts.count, (size_t)0);
    nmo_object_id_t owner = ((const nmo_behavior_script_view_t *)scripts.data)[0].owner_id;
    nmo_array_dispose(&scripts);
    nmo_object_t *object =
        nmo_object_repository_find_by_id(nmo_document_internal_repository(document), owner);
    ASSERT_NOT_NULL(object);
    nmo_guid_t type_guid = object->type_guid;
    object->type_guid = CKPGUID_PARAMETER;
    assert_owners_match_the_query(document, 0);
    object->type_guid = type_guid; /* the document frees the state by its type */
    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(script_model, separates_role_from_function_metadata);
    REGISTER_TEST(script_model, rejects_cyclic_and_multiple_parent_hierarchies);
    REGISTER_TEST(script_model, models_a_graph_no_script_holds);
    REGISTER_TEST(script_model, models_ballance_base_scripts);
    REGISTER_TEST(script_model, names_the_holder_of_an_exported_input);
    REGISTER_TEST(script_model, decodes_saved_values_as_data);
    REGISTER_TEST(script_model, a_model_from_the_documents_source_is_the_documents);
    REGISTER_TEST(script_model, script_owners_are_the_behavior_querys);
    REGISTER_TEST(script_index, indexes_messages_arrays_and_scripts);
    REGISTER_TEST(script_index, indexes_function_scripts_without_changing_their_role);
TEST_MAIN_END()

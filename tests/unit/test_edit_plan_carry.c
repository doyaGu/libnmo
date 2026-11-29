/**
 * @file test_edit_plan_carry.c
 * @brief The plan steps that carry what a copy from another file needs:
 *        set_parameter_subchunk, set_attributes and set_interface, and the
 *        manager entry set_parameter_value gives a parameter holding bytes.
 *        Everything is built in memory: no game data.
 */

#include "test_framework.h"

#include "edit/nmo_edit_plan.h"
#include "edit/nmo_script_edit.h"
#include "core/nmo_arena.h"
#include "core/nmo_array.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_interface_chunk.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_behaviorio_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_context.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_object_repository.h"
#include "runtime/nmo_document.h"
#include "runtime/nmo_workspace.h"
#include "session/nmo_session.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

#include <stdio.h>
#include <string.h>

typedef struct carry_fixture {
    nmo_context_t *ctx;
    nmo_session_t *session;
    nmo_document_t *document;
    nmo_workspace_t *workspace;
    nmo_object_repository_t *repo;
} carry_fixture_t;

static void carry_fixture_init(carry_fixture_t *f)
{
    memset(f, 0, sizeof(*f));
    f->ctx = nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(f->ctx);
    f->session = nmo_session_create(f->ctx);
    ASSERT_NOT_NULL(f->session);
    f->repo = nmo_session_get_repository(f->session);
    ASSERT_NOT_NULL(f->repo);
    ASSERT_EQ(NMO_OK, nmo_session_borrow_document(f->session, &f->document));
    ASSERT_EQ(NMO_OK, nmo_workspace_create(f->ctx, f->document, &f->workspace));
}

static void carry_fixture_dispose(carry_fixture_t *f)
{
    if (f->workspace != NULL) nmo_workspace_destroy(f->workspace);
    if (f->document != NULL) nmo_document_release(f->document);
    if (f->session != NULL) nmo_session_destroy(f->session);
    if (f->ctx != NULL) nmo_context_release(f->ctx);
    memset(f, 0, sizeof(*f));
}

/* Run `plan` on the fixture's workspace, expecting `expected`; the plan is
   destroyed. `out_id` (may be NULL) gets the result id of the first step. */
static void carry_run(carry_fixture_t *f, nmo_edit_plan_t *plan, nmo_status_t expected,
                      nmo_object_id_t *out_id)
{
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(expected, nmo_edit_executor_execute(nmo_workspace_get_document(f->workspace), plan, NULL, &report));
    if (out_id != NULL) {
        *out_id = expected == NMO_OK && report.operation_count > 0u
            ? report.operations[0].result_id
            : 0u;
    }
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
}

/* A script "G" of a new group, with an input "In" and an input parameter "P" */
typedef struct carry_graph {
    nmo_object_id_t group, graph, io, input;
} carry_graph_t;

static void carry_make_graph(carry_fixture_t *f, bool with_io, carry_graph_t *out)
{
    carry_graph_t g = {0};
    ASSERT_EQ(NMO_OK, nmo_session_create_object(f->session, NMO_CID_GROUP, "Owner",
                                                (nmo_guid_t){0, 0}, &g.group, NULL));
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_graph(plan, g.group, NULL, "G"));
    carry_run(f, plan, NMO_OK, &g.graph);
    ASSERT_TRUE(g.graph != 0u);
    if (with_io) {
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_io(plan, g.graph, NMO_SCRIPT_EDIT_IO_INPUT, "In"));
        carry_run(f, plan, NMO_OK, &g.io);
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(plan, g.graph, NMO_SCRIPT_EDIT_PARAM_IN,
                                                      CKPGUID_INT, "P"));
        carry_run(f, plan, NMO_OK, &g.input);
        ASSERT_TRUE(g.io != 0u && g.input != 0u);
    }
    *out = g;
}

static nmo_behavior_state_t *carry_behavior(carry_fixture_t *f, nmo_object_id_t id)
{
    nmo_object_t *object = nmo_object_repository_find_by_id(f->repo, id);
    return object != NULL ? (nmo_behavior_state_t *)nmo_object_get_state(object) : NULL;
}

static void carry_string_parameter(carry_fixture_t *f, nmo_object_id_t *out_id,
                                   nmo_parameter_state_t **out_state)
{
    ASSERT_EQ(NMO_OK, nmo_session_create_object(f->session, NMO_CID_PARAMETER, "param",
                                                (nmo_guid_t){0, 0}, out_id, NULL));
    nmo_object_t *object = nmo_object_repository_find_by_id(f->repo, *out_id);
    ASSERT_NOT_NULL(object);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(object);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_STRING;
    state->mode = CKPARAM_MODE_BUFFER;
    state->has_state = true;
    ASSERT_EQ(NMO_OK, nmo_array_alloc(&state->buffer_data, sizeof(uint8_t), 4u, NULL));
    memcpy(state->buffer_data.data, "old", 4u);
    *out_state = state;
}

/* A sub-chunk value (a 2D curve of another file, say) given as bytes: the
 * parameter holds the chunk from then on; a failing later step undoes it. */
TEST(edit_plan_carry, sets_a_parameter_subchunk_and_rolls_it_back)
{
    carry_fixture_t f;
    carry_fixture_init(&f);
    nmo_object_id_t param_id = 0u;
    nmo_parameter_state_t *state = NULL;
    carry_string_parameter(&f, &param_id, &state);

    nmo_arena_t *arena = nmo_arena_create(NULL, 4096u);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 3));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1234));
    nmo_chunk_close(chunk);
    void *bytes = NULL;
    size_t size = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_serialize_version1(chunk, &bytes, &size, arena));

    /* undone when a later step fails */
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_subchunk(plan, param_id, NULL,
                                                               (const uint8_t *)bytes, size));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(plan, 999999u, NULL, "bad", NULL));
    carry_run(&f, plan, NMO_ERR_NOT_FOUND, NULL);
    ASSERT_EQ(CKPARAM_MODE_BUFFER, state->mode);
    ASSERT_NULL(state->subchunk);
    ASSERT_EQ(0, memcmp(state->buffer_data.data, "old", 4u));

    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_subchunk(plan, param_id, NULL,
                                                               (const uint8_t *)bytes, size));
    carry_run(&f, plan, NMO_OK, NULL);
    ASSERT_EQ(CKPARAM_MODE_SUBCHUNK, state->mode);
    ASSERT_NOT_NULL(state->subchunk);
    int32_t value = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(state->subchunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(state->subchunk, &value));
    ASSERT_EQ(3, value);
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(state->subchunk, &value));
    ASSERT_EQ(1234, value);

    /* bytes that are no chunk are refused */
    const uint8_t junk[3] = {1, 2, 3};
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_subchunk(plan, param_id, NULL, junk, 3u));
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_NE(NMO_OK, nmo_edit_executor_execute(nmo_workspace_get_document(f.workspace), plan, NULL, &report));
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    nmo_arena_destroy(arena);
    carry_fixture_dispose(&f);
}

/* A manager entry with no name (a Font Type's), as a value of one reads,
 * given to a parameter holding bytes: it holds the entry from then on. */
TEST(edit_plan_carry, gives_a_bytes_parameter_a_manager_entry)
{
    carry_fixture_t f;
    carry_fixture_init(&f);
    nmo_object_id_t param_id = 0u;
    nmo_parameter_state_t *state = NULL;
    carry_string_parameter(&f, &param_id, &state);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(
                          plan, param_id, NULL, "manager{{64FB5810-73262D3B}} = 3", NULL));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(plan, 999999u, NULL, "bad", NULL));
    carry_run(&f, plan, NMO_ERR_NOT_FOUND, NULL);
    ASSERT_EQ(CKPARAM_MODE_BUFFER, state->mode);

    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(
                          plan, param_id, NULL, "manager{{64FB5810-73262D3B}} = 3", NULL));
    carry_run(&f, plan, NMO_OK, NULL);
    ASSERT_EQ(CKPARAM_MODE_MANAGER, state->mode);
    ASSERT_TRUE(nmo_guid_equals(nmo_guid_parse("64FB5810-73262D3B"), state->manager_guid));
    ASSERT_EQ(3u, state->manager_value);

    /* text that is no manager entry still writes bytes */
    nmo_object_id_t other_id = 0u;
    nmo_parameter_state_t *other = NULL;
    carry_string_parameter(&f, &other_id, &other);
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(plan, other_id, NULL, "a = b", NULL));
    carry_run(&f, plan, NMO_OK, NULL);
    ASSERT_EQ(CKPARAM_MODE_BUFFER, other->mode);
    ASSERT_EQ(0, memcmp(other->buffer_data.data, "a = b", 6u));
    carry_fixture_dispose(&f);
}

/* set_attributes gives a behavior, an IO or an input the attributes it
 * carries, as copy_attributes gives another's (one setter for both) */
TEST(edit_plan_carry, sets_attributes_as_copy_attributes_copies_them)
{
    carry_fixture_t f;
    carry_fixture_init(&f);
    carry_graph_t a, b;
    carry_make_graph(&f, true, &a);
    carry_make_graph(&f, true, &b);

    nmo_script_edit_attributes_t behavior = {
        .kind = NMO_SCRIPT_EDIT_ATTRIBUTES_BEHAVIOR,
        .flags = 0x2u | 0x4000u, /* a script, and another flag */
        .priority = -5,
        .compatible_class_id = (int32_t)NMO_CID_GROUP,
        .block_version = 0x10005u,
        .runtime_flags = 0x1u,
        .single_activity_flags = 0x3u,
        .has_single_activity = true,
    };
    nmo_script_edit_attributes_t io = {.kind = NMO_SCRIPT_EDIT_ATTRIBUTES_IO, .active = true};
    nmo_script_edit_attributes_t input = {.kind = NMO_SCRIPT_EDIT_ATTRIBUTES_INPUT,
                                          .disabled = true};
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_attributes(plan, a.graph, NULL, &behavior));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_attributes(plan, a.io, NULL, &io));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_attributes(plan, a.input, NULL, &input));
    carry_run(&f, plan, NMO_OK, NULL);

    nmo_script_edit_attributes_t read;
    ASSERT_EQ(NMO_OK, nmo_script_edit_get_attributes(nmo_workspace_get_document(f.workspace), a.graph, &read));
    ASSERT_EQ(NMO_SCRIPT_EDIT_ATTRIBUTES_BEHAVIOR, read.kind);
    ASSERT_EQ(behavior.flags, read.flags);
    ASSERT_EQ(-5, read.priority);
    ASSERT_EQ((int32_t)NMO_CID_GROUP, read.compatible_class_id);
    ASSERT_EQ(0x10005u, read.block_version);
    ASSERT_EQ(0x1u, read.runtime_flags);
    ASSERT_EQ(0x3u, read.single_activity_flags);
    ASSERT_TRUE(read.has_single_activity);
    ASSERT_EQ(NMO_OK, nmo_script_edit_get_attributes(nmo_workspace_get_document(f.workspace), a.io, &read));
    ASSERT_EQ(NMO_SCRIPT_EDIT_ATTRIBUTES_IO, read.kind);
    ASSERT_TRUE(read.active);
    ASSERT_EQ(NMO_OK, nmo_script_edit_get_attributes(nmo_workspace_get_document(f.workspace), a.input, &read));
    ASSERT_EQ(NMO_SCRIPT_EDIT_ATTRIBUTES_INPUT, read.kind);
    ASSERT_TRUE(read.disabled);

    /* copy_attributes gives b's the same */
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_copy_attributes(plan, b.io, NULL, a.io, NULL));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_copy_attributes(plan, b.input, NULL, a.input, NULL));
    carry_run(&f, plan, NMO_OK, NULL);
    ASSERT_EQ(NMO_OK, nmo_script_edit_get_attributes(nmo_workspace_get_document(f.workspace), b.io, &read));
    ASSERT_TRUE(read.active);
    ASSERT_EQ(NMO_OK, nmo_script_edit_get_attributes(nmo_workspace_get_document(f.workspace), b.input, &read));
    ASSERT_TRUE(read.disabled);

    /* a behavior's attributes are not an IO's */
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_attributes(plan, b.io, NULL, &behavior));
    carry_run(&f, plan, NMO_ERR_INVALID_ARGUMENT, NULL);
    carry_fixture_dispose(&f);
}

/* A layout of script `graph`: its header names it, and one link goes from
 * its input `io` to `outside` (an object outside the subtree) */
static void carry_layout_data(nmo_interface_data_t *data, nmo_interface_link_t *link,
                              nmo_object_id_t graph, nmo_object_id_t io, nmo_object_id_t outside)
{
    memset(data, 0, sizeof(*data));
    memset(link, 0, sizeof(*link));
    link->type = NMO_INTERFACE_LINK_BEHAVIOR;
    link->start = (nmo_interface_endpoint_t){.id = io, .index = 0,
                                             .type = NMO_INTERFACE_ENDPOINT_START_BIN};
    link->end = (nmo_interface_endpoint_t){.id = outside, .index = 0,
                                           .type = NMO_INTERFACE_ENDPOINT_BIN};
    data->version = 0x15u;
    data->script.behavior_id = graph;
    data->script.h_pos = 100.0f;
    data->script.v_pos = 50.0f;
    data->script.v_size = 20.0f;
    data->script.body.has_body = true;
    data->script.body.has_params = true;
    data->script.body.links = link;
    data->script.body.link_count = 1u;
}

/* Export the layouts of `original` (of `source`), give them to `copy` (of
 * `target`, shaped as the original) with a set_interface step, and check the
 * copy's layout names the copy's objects where the original's named the
 * original's, and none where it named an object outside */
static void carry_check_layout_route(carry_fixture_t *source, const carry_graph_t *original,
                                     carry_fixture_t *target, const carry_graph_t *copy,
                                     uint32_t expected_form)
{
    uint8_t *layouts = NULL;
    size_t layout_size = 0u;
    nmo_object_id_t *labels = NULL;
    size_t label_count = 0u;
    ASSERT_EQ(NMO_OK, nmo_script_edit_export_layouts(nmo_workspace_get_document(source->workspace), original->graph,
                                                     &layouts, &layout_size, &labels,
                                                     &label_count));
    ASSERT_EQ(3u, label_count); /* the graph, its input, its input parameter */
    ASSERT_EQ(original->graph, labels[0]);
    ASSERT_TRUE(layout_size >= 8u);
    ASSERT_EQ(expected_form, (uint32_t)layouts[0]);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_interface(plan, copy->graph, NULL, layouts,
                                                      layout_size, labels, label_count));
    carry_run(target, plan, NMO_OK, NULL);
    nmo_behavior_state_t *state = carry_behavior(target, copy->graph);
    ASSERT_NOT_NULL(state);
    ASSERT_TRUE(state->has_interface);
    ASSERT_TRUE(state->interface_ids_are_runtime);
    const nmo_interface_data_t *data = state->interface_data;
    nmo_interface_data_t parsed;
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096u);
    ASSERT_NOT_NULL(arena);
    if (data == NULL) {
        ASSERT_NOT_NULL(state->interface_chunk);
        nmo_chunk_t *chunk = nmo_chunk_clone(state->interface_chunk, arena);
        ASSERT_NOT_NULL(chunk);
        ASSERT_EQ(NMO_OK, nmo_interface_chunk_parse(chunk, arena, NULL, &parsed));
        data = &parsed;
    }
    ASSERT_EQ(copy->graph, data->script.behavior_id);
    ASSERT_EQ(1u, data->script.body.link_count);
    ASSERT_EQ(copy->io, data->script.body.links[0].start.id);
    ASSERT_EQ(NMO_OBJECT_ID_INVALID, data->script.body.links[0].end.id);
    nmo_arena_destroy(arena);

    /* a graph without the original's input and parameter is not its copy */
    carry_graph_t other;
    carry_make_graph(target, false, &other);
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_interface(plan, other.graph, NULL, layouts,
                                                      layout_size, labels, label_count));
    carry_run(target, plan, NMO_ERR_VALIDATION_FAILED, NULL);
    ASSERT_FALSE(carry_behavior(target, other.graph)->has_interface);
    free(layouts);
    free(labels);
}

/* set_interface gives a copy in another file its original's layout: kept
 * parsed (as a file libnmo saved has it), or as a chunk with its id table
 * (Virtools Dev's). The ids it names are the copy's; one outside the copy is
 * none (dropped on save); a copy shaped otherwise is refused. */
TEST(edit_plan_carry, sets_a_layout_from_another_file)
{
    carry_fixture_t source, target;
    carry_fixture_init(&source);
    carry_fixture_init(&target);
    carry_graph_t parsed_original, chunk_original, parsed_copy, chunk_copy;
    carry_make_graph(&source, true, &parsed_original);
    carry_make_graph(&source, true, &chunk_original);
    /* the copies' ids are another file's: some equal the originals' */
    carry_make_graph(&target, true, &parsed_copy);
    carry_make_graph(&target, true, &chunk_copy);

    nmo_interface_data_t data;
    nmo_interface_link_t link;
    carry_layout_data(&data, &link, parsed_original.graph, parsed_original.io,
                      parsed_original.group);
    nmo_object_t *object = nmo_object_repository_find_by_id(source.repo, parsed_original.graph);
    ASSERT_NOT_NULL(object);
    nmo_behavior_state_t *state = (nmo_behavior_state_t *)nmo_object_get_state(object);
    ASSERT_EQ(NMO_OK, nmo_interface_data_copy(nmo_object_get_storage_arena(object),
                                              &state->interface_data, &data));
    state->interface_chunk = NULL;
    state->has_interface = true;
    state->interface_ids_are_runtime = true;
    carry_check_layout_route(&source, &parsed_original, &target, &parsed_copy, 2u);

    carry_layout_data(&data, &link, chunk_original.graph, chunk_original.io,
                      chunk_original.group);
    object = nmo_object_repository_find_by_id(source.repo, chunk_original.graph);
    ASSERT_NOT_NULL(object);
    state = (nmo_behavior_state_t *)nmo_object_get_state(object);
    nmo_chunk_t *chunk = nmo_chunk_create(nmo_object_get_storage_arena(object));
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_interface_chunk_write(chunk, &data, NULL));
    ASSERT_TRUE(chunk->ids.count > 0u); /* its ids in its id table */
    state->interface_chunk = chunk;
    state->interface_data = NULL;
    state->has_interface = true;
    state->interface_ids_are_runtime = true;
    carry_check_layout_route(&source, &chunk_original, &target, &chunk_copy, 1u);

    carry_fixture_dispose(&target);
    carry_fixture_dispose(&source);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(edit_plan_carry, sets_a_parameter_subchunk_and_rolls_it_back);
    REGISTER_TEST(edit_plan_carry, gives_a_bytes_parameter_a_manager_entry);
    REGISTER_TEST(edit_plan_carry, sets_attributes_as_copy_attributes_copies_them);
    REGISTER_TEST(edit_plan_carry, sets_a_layout_from_another_file);
TEST_MAIN_END()

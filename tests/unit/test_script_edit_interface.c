#include "test_framework.h"
#include "../../src/behavior/behavior_internal.h"

#include "document/nmo_document_save.h"
#include "edit/nmo_script_edit.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_repository.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "type/nmo_object_guids.h"
#include "object/nmo_context.h"
#include "../../src/document/document_internal.h"
#include "document/nmo_document_edit.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_chunk_residue.h"
#include "format/nmo_interface_chunk.h"
#include "format/nmo_object.h"
#include "type/nmo_type_query.h"

#include <stdio.h>
#include <string.h>

#define NMO_SCRIPT_INTERFACE_FIXTURE NMO_TEST_DATA_FILE("BBSamples/Collisions/Prevent Collision.cmo")
#define NMO_SCRIPT_INTERFACE_TARGET_ID 253u

static void remove_file_if_exists(const char *path)
{
    if (path != NULL) {
        remove(path);
    }
}

static bool save_session_to_path(nmo_document_t *session, const char *path)
{
    nmo_save_options_t save_opts = nmo_save_options_default();
    remove_file_if_exists(path);
    return nmo_save_file(session, path, &save_opts) == NMO_OK;
}

static nmo_status_t begin_test_script_edit(
    nmo_context_t *ctx,
    nmo_document_t *session,
    const char *label,
    nmo_script_edit_tx_t **out_tx)
{
    nmo_document_t *document = NULL;
    nmo_status_t rc = NMO_OK;

    if (!ctx || !session || !label || !out_tx) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    *out_tx = NULL;
    document = nmo_document_retain(session);
    rc = document != NULL ? NMO_OK : NMO_ERR_INVALID_ARGUMENT;
    if (rc != NMO_OK) {
        return rc;
    }
    rc = nmo_script_edit_begin(document, label, out_tx);
    nmo_document_release(document);
    return rc;
}

static nmo_behavior_state_t *find_behavior_state(
    nmo_document_t *session,
    nmo_object_id_t behavior_id,
    nmo_object_t **out_object)
{
    nmo_object_repository_t *repo = NULL;
    nmo_object_t *obj = NULL;

    if (out_object != NULL) {
        *out_object = NULL;
    }
    repo = nmo_document_internal_repository(session);
    obj = repo ? nmo_object_repository_find_by_id(repo, behavior_id) : NULL;
    if (obj == NULL) {
        return NULL;
    }
    if (out_object != NULL) {
        *out_object = obj;
    }
    return (nmo_behavior_state_t *)nmo_object_get_state(obj);
}

static bool create_interface_sub_fixture(const char *input_path,
                                         const char *output_path,
                                         uint32_t behavior_id)
{
    nmo_context_t *ctx = NULL;
    nmo_document_t *session = NULL;
    nmo_object_t *obj = NULL;
    nmo_behavior_state_t *state = NULL;
    nmo_interface_behavior_t *subs = NULL;
    nmo_arena_t *arena = NULL;
    bool ok = false;

    ctx = nmo_context_create(&(nmo_context_desc_t){ .data_dir = NMO_TEST_DATA_DIR });
    if (!ctx) {
        return false;
    }
    session = nmo_document_create(ctx, NULL);
    if (!session) {
        nmo_context_release(ctx);
        return false;
    }
    if (nmo_document_internal_load_file(session, input_path, NULL, NULL) != NMO_OK ||
        nmo_document_internal_ensure_behavior_acceleration(session) != NMO_OK) {
        goto cleanup;
    }

    state = find_behavior_state(session, NMO_SCRIPT_INTERFACE_TARGET_ID, &obj);
    if (!state || !obj || !state->interface_data || state->interface_data->sub_count == 0u) {
        goto cleanup;
    }

    arena = nmo_object_get_storage_arena(obj);
    if (!arena) {
        goto cleanup;
    }

    subs = (nmo_interface_behavior_t *)nmo_arena_alloc(
        arena,
        (state->interface_data->sub_count + 1u) * sizeof(*subs),
        alignof(nmo_interface_behavior_t));
    if (!subs) {
        goto cleanup;
    }

    memcpy(subs,
           state->interface_data->subs,
           state->interface_data->sub_count * sizeof(*subs));
    subs[state->interface_data->sub_count] = state->interface_data->subs[0];
    subs[state->interface_data->sub_count].behavior_id = behavior_id;
    state->interface_data->subs = subs;
    state->interface_data->sub_count += 1u;

    ok = save_session_to_path(session, output_path);

cleanup:
    if (session) {
        nmo_document_release(session);
    }
    if (ctx) {
        nmo_context_release(ctx);
    }
    return ok;
}

static bool create_interface_graph_io_fixture(const char *input_path,
                                              const char *output_path,
                                              uint32_t owner_behavior_id,
                                              int32_t input_index)
{
    nmo_context_t *ctx = NULL;
    nmo_document_t *session = NULL;
    nmo_object_t *obj = NULL;
    nmo_behavior_state_t *state = NULL;
    nmo_interface_behavior_t *subs = NULL;
    nmo_interface_behavior_t *target_sub = NULL;
    const nmo_interface_behavior_t *template_sub = NULL;
    int32_t *inputs = NULL;
    nmo_arena_t *arena = NULL;
    bool ok = false;

    ctx = nmo_context_create(&(nmo_context_desc_t){ .data_dir = NMO_TEST_DATA_DIR });
    if (!ctx) {
        return false;
    }
    session = nmo_document_create(ctx, NULL);
    if (!session) {
        nmo_context_release(ctx);
        return false;
    }
    if (nmo_document_internal_load_file(session, input_path, NULL, NULL) != NMO_OK ||
        nmo_document_internal_ensure_behavior_acceleration(session) != NMO_OK) {
        goto cleanup;
    }

    state = find_behavior_state(session, NMO_SCRIPT_INTERFACE_TARGET_ID, &obj);
    if (!state || !obj || !state->interface_data) {
        goto cleanup;
    }

    for (size_t i = 0; i < state->interface_data->sub_count; ++i) {
        if (state->interface_data->subs[i].body.has_graph_io &&
            state->interface_data->subs[i].body.graph_io) {
            template_sub = &state->interface_data->subs[i];
            break;
        }
    }
    if (!template_sub) {
        goto cleanup;
    }

    arena = nmo_object_get_storage_arena(obj);
    if (!arena) {
        goto cleanup;
    }

    subs = (nmo_interface_behavior_t *)nmo_arena_alloc(
        arena,
        (state->interface_data->sub_count + 1u) * sizeof(*subs),
        alignof(nmo_interface_behavior_t));
    if (!subs) {
        goto cleanup;
    }

    memcpy(subs,
           state->interface_data->subs,
           state->interface_data->sub_count * sizeof(*subs));
    subs[state->interface_data->sub_count] = *template_sub;
    subs[state->interface_data->sub_count].behavior_id = owner_behavior_id;
    state->interface_data->subs = subs;
    state->interface_data->sub_count += 1u;
    target_sub = &state->interface_data->subs[state->interface_data->sub_count - 1u];

    inputs = (int32_t *)nmo_arena_alloc(
        arena,
        (target_sub->body.graph_io->outward_input_count + 1u) * sizeof(*inputs),
        alignof(int32_t));
    if (!inputs) {
        goto cleanup;
    }

    memcpy(inputs,
           target_sub->body.graph_io->outward_inputs,
           target_sub->body.graph_io->outward_input_count * sizeof(*inputs));
    inputs[target_sub->body.graph_io->outward_input_count] = input_index;
    target_sub->body.graph_io->outward_inputs = inputs;
    target_sub->body.graph_io->outward_input_count += 1u;

    ok = save_session_to_path(session, output_path);

cleanup:
    if (session) {
        nmo_document_release(session);
    }
    if (ctx) {
        nmo_context_release(ctx);
    }
    return ok;
}

static int body_contains_outward_input_index(const nmo_interface_body_t *body,
                                             int32_t input_index)
{
    if (!body || !body->has_graph_io || !body->graph_io) {
        return 0;
    }
    for (size_t i = 0; i < body->graph_io->outward_input_count; ++i) {
        if (body->graph_io->outward_inputs[i] == input_index) {
            return 1;
        }
    }
    return 0;
}

TEST(script_edit_interface, remove_io_canonicalize_updates_interface_data_in_memory)
{
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    const char *io_add_path = "test_script_edit_interface_io_add.cmo";
    const char *iface_io_path = "test_script_edit_interface_io_present.cmo";
    nmo_context_t *ctx = NULL;
    nmo_document_t *session = NULL;
    nmo_script_edit_tx_t *tx = NULL;
    nmo_behavior_state_t *owner_state = NULL;
    nmo_behavior_state_t *root_state = NULL;
    nmo_object_t *root_obj = NULL;
    nmo_object_id_t io_id = 0u;
    uint32_t io_index = 0u;
    nmo_interface_body_t *body = NULL;

    remove_file_if_exists(io_add_path);
    remove_file_if_exists(iface_io_path);

    ctx = nmo_context_create(&(nmo_context_desc_t){ .data_dir = NMO_TEST_DATA_DIR });
    ASSERT_NOT_NULL(ctx);
    session = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(session);
    ASSERT_EQ(NMO_OK, nmo_document_internal_load_file(session, NMO_SCRIPT_INTERFACE_FIXTURE, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_ensure_behavior_acceleration(session));
    ASSERT_EQ(NMO_OK, begin_test_script_edit(ctx, session, "io add", &tx));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_io(tx, 229u, NMO_SCRIPT_EDIT_IO_INPUT, "IfaceIo", &io_id));
    ASSERT_TRUE(io_id != 0u);
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(tx));
    tx = NULL;
    ASSERT_TRUE(save_session_to_path(session, io_add_path));

    owner_state = find_behavior_state(session, 229u, NULL);
    ASSERT_NOT_NULL(owner_state);
    ASSERT_TRUE(owner_state->inputs.count > 1u);
    {
        for (size_t i = 0; i < owner_state->inputs.count; ++i) {
            if (nmo_behavior_ref_array_get_id(&owner_state->inputs, i) == io_id) {
                io_index = (uint32_t)i;
                break;
            }
        }
    }
    ASSERT_TRUE(io_index != 0u);

    nmo_document_release(session);
    nmo_context_release(ctx);
    session = NULL;
    ctx = NULL;

    ASSERT_TRUE(create_interface_graph_io_fixture(io_add_path, iface_io_path, 229u, (int32_t)io_index));

    ctx = nmo_context_create(&(nmo_context_desc_t){ .data_dir = NMO_TEST_DATA_DIR });
    ASSERT_NOT_NULL(ctx);
    session = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(session);
    ASSERT_EQ(NMO_OK, nmo_document_internal_load_file(session, iface_io_path, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_ensure_behavior_acceleration(session));
    ASSERT_EQ(NMO_OK, begin_test_script_edit(ctx, session, "io remove", &tx));
    ASSERT_EQ(NMO_OK, nmo_script_edit_remove_io(tx, io_id, false));
    ASSERT_EQ(NMO_OK, nmo_script_edit_validate(tx, NMO_SCRIPT_EDIT_VALIDATE_ROUNDTRIP_READY));
    ASSERT_EQ(NMO_OK, nmo_script_edit_validate(tx, NMO_SCRIPT_EDIT_VALIDATE_REFERENCES));
    ASSERT_EQ(NMO_OK, nmo_script_edit_validate(tx, NMO_SCRIPT_EDIT_VALIDATE_BEHAVIOR_INDEX));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_apply_interface_policy(tx,
                                                     NMO_SCRIPT_INTERFACE_TARGET_ID,
                                                     NMO_SCRIPT_EDIT_INTERFACE_CANONICALIZE));

    root_state = find_behavior_state(session, NMO_SCRIPT_INTERFACE_TARGET_ID, &root_obj);
    ASSERT_NOT_NULL(root_state);
    ASSERT_NOT_NULL(root_obj);
    ASSERT_NOT_NULL(root_state->interface_data);
    for (size_t i = 0; i < root_state->interface_data->sub_count; ++i) {
        if (root_state->interface_data->subs[i].behavior_id == 229u) {
            body = &root_state->interface_data->subs[i].body;
            break;
        }
    }
    ASSERT_NOT_NULL(body);
    ASSERT_FALSE(body_contains_outward_input_index(body, (int32_t)io_index));

    nmo_script_edit_rollback(tx);
    nmo_document_release(session);
    nmo_context_release(ctx);
}

TEST(script_edit_interface, remove_node_canonicalize_roundtrips_after_save)
{
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    const char *node_add_path = "test_script_edit_interface_node_add.cmo";
    const char *iface_node_path = "test_script_edit_interface_node_present.cmo";
    const char *node_remove_path = "test_script_edit_interface_node_remove.cmo";
    nmo_context_t *ctx = NULL;
    nmo_document_t *session = NULL;
    nmo_script_edit_tx_t *tx = NULL;
    nmo_behavior_state_t *root_state = NULL;
    nmo_object_id_t node_id = 0u;
    int found_removed_sub = 0;

    remove_file_if_exists(node_add_path);
    remove_file_if_exists(iface_node_path);
    remove_file_if_exists(node_remove_path);

    ctx = nmo_context_create(&(nmo_context_desc_t){ .data_dir = NMO_TEST_DATA_DIR });
    ASSERT_NOT_NULL(ctx);
    session = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(session);
    ASSERT_EQ(NMO_OK, nmo_document_internal_load_file(session, NMO_SCRIPT_INTERFACE_FIXTURE, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_ensure_behavior_acceleration(session));
    ASSERT_EQ(NMO_OK, begin_test_script_edit(ctx, session, "node add", &tx));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_node(tx,
                                       NMO_SCRIPT_INTERFACE_TARGET_ID,
                                       (nmo_guid_t){ 0x18655B3Fu, 0x68291DC3u },
                                       "Iface Canon",
                                       &node_id));
    ASSERT_TRUE(node_id != 0u);
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(tx));
    tx = NULL;
    ASSERT_TRUE(save_session_to_path(session, node_add_path));
    nmo_document_release(session);
    nmo_context_release(ctx);
    session = NULL;
    ctx = NULL;

    ASSERT_TRUE(create_interface_sub_fixture(node_add_path, iface_node_path, node_id));

    ctx = nmo_context_create(&(nmo_context_desc_t){ .data_dir = NMO_TEST_DATA_DIR });
    ASSERT_NOT_NULL(ctx);
    session = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(session);
    ASSERT_EQ(NMO_OK, nmo_document_internal_load_file(session, iface_node_path, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_ensure_behavior_acceleration(session));
    ASSERT_EQ(NMO_OK, begin_test_script_edit(ctx, session, "node remove", &tx));
    ASSERT_EQ(NMO_OK, nmo_script_edit_remove_node(tx, NMO_SCRIPT_INTERFACE_TARGET_ID, node_id, 0u));
    ASSERT_EQ(NMO_OK, nmo_script_edit_validate(tx, NMO_SCRIPT_EDIT_VALIDATE_ROUNDTRIP_READY));
    ASSERT_EQ(NMO_OK, nmo_script_edit_validate(tx, NMO_SCRIPT_EDIT_VALIDATE_REFERENCES));
    ASSERT_EQ(NMO_OK, nmo_script_edit_validate(tx, NMO_SCRIPT_EDIT_VALIDATE_BEHAVIOR_INDEX));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_apply_interface_policy(tx,
                                                     NMO_SCRIPT_INTERFACE_TARGET_ID,
                                                     NMO_SCRIPT_EDIT_INTERFACE_CANONICALIZE));

    root_state = find_behavior_state(session, NMO_SCRIPT_INTERFACE_TARGET_ID, NULL);
    ASSERT_NOT_NULL(root_state);
    ASSERT_NOT_NULL(root_state->interface_data);
    for (size_t i = 0; i < root_state->interface_data->sub_count; ++i) {
        if (root_state->interface_data->subs[i].behavior_id == node_id) {
            found_removed_sub = 1;
            break;
        }
    }
    ASSERT_FALSE(found_removed_sub);

    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(tx));
    tx = NULL;
    ASSERT_TRUE(save_session_to_path(session, node_remove_path));
    nmo_document_release(session);
    nmo_context_release(ctx);
    session = NULL;
    ctx = NULL;

    ctx = nmo_context_create(&(nmo_context_desc_t){ .data_dir = NMO_TEST_DATA_DIR });
    ASSERT_NOT_NULL(ctx);
    session = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(session);
    ASSERT_EQ(NMO_OK, nmo_document_internal_load_file(session, node_remove_path, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_ensure_behavior_acceleration(session));
    root_state = find_behavior_state(session, NMO_SCRIPT_INTERFACE_TARGET_ID, NULL);
    ASSERT_NOT_NULL(root_state);
    ASSERT_NOT_NULL(root_state->interface_data);

    nmo_document_release(session);
    nmo_context_release(ctx);
}

TEST(script_edit_interface, canonicalize_resolves_explicit_interface_objects)
{
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    nmo_context_t *ctx = NULL;
    nmo_document_t *session = NULL;
    nmo_script_edit_tx_t *tx = NULL;
    nmo_object_repository_t *repo = NULL;
    nmo_object_t *root_object = NULL;
    nmo_object_t *link_object = NULL;
    nmo_object_t *parameter_object = NULL;
    nmo_object_t *operation_object = NULL;
    nmo_behavior_state_t *root_state = NULL;
    nmo_parameteroperation_state_t *operation_state = NULL;
    nmo_interface_body_t *script_body = NULL;
    nmo_interface_param_t *shared_param = NULL;
    nmo_interface_operation_t *interface_operation = NULL;
    nmo_object_id_t local_parameter_id = 0u;
    nmo_object_id_t operation_id = 0u;

    ctx = nmo_context_create(&(nmo_context_desc_t){ .data_dir = NMO_TEST_DATA_DIR });
    ASSERT_NOT_NULL(ctx);
    session = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(session);
    ASSERT_EQ(NMO_OK, nmo_document_internal_load_file(session, NMO_SCRIPT_INTERFACE_FIXTURE, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_ensure_behavior_acceleration(session));

    repo = nmo_document_internal_repository(session);
    ASSERT_NOT_NULL(repo);
    root_state = find_behavior_state(
        session, NMO_SCRIPT_INTERFACE_TARGET_ID, &root_object);
    ASSERT_NOT_NULL(root_state);
    ASSERT_NOT_NULL(root_object);
    ASSERT_NOT_NULL(root_state->interface_data);
    ASSERT_FALSE(root_state->interface_ids_are_runtime);
    ASSERT_EQ((nmo_object_id_t)250u, root_state->interface_data->script.behavior_id);
    script_body = &root_state->interface_data->script.body;
    ASSERT_TRUE(script_body->link_count > 0u);
    ASSERT_EQ(NMO_INTERFACE_LINK_BEHAVIOR, script_body->links[0].type);
    link_object = nmo_object_repository_find_by_file_id(
        repo, script_body->links[0].link_id);
    ASSERT_NOT_NULL(link_object);
    ASSERT_TRUE(root_state->local_parameters.count > 0u);
    local_parameter_id = nmo_behavior_ref_array_get_id(
        &root_state->local_parameters, 0u);
    parameter_object = nmo_object_repository_find_by_id(repo, local_parameter_id);
    ASSERT_NOT_NULL(parameter_object);
    ASSERT_EQ(NMO_CID_PARAMETERLOCAL,
              nmo_object_get_class_id(parameter_object));

    shared_param = (nmo_interface_param_t *)nmo_arena_alloc(
        nmo_object_get_storage_arena(root_object),
        sizeof(*shared_param),
        alignof(nmo_interface_param_t));
    ASSERT_NOT_NULL(shared_param);
    memset(shared_param, 0, sizeof(*shared_param));
    shared_param->source_id = parameter_object->file_id;
    ASSERT_TRUE(shared_param->source_id != 0u);
    script_body->has_params = true;
    script_body->params.shared = shared_param;
    script_body->params.shared_count = 1u;

    ASSERT_EQ(NMO_OK,
              nmo_document_internal_create_object(
                  session,
                  0,
                  "Typed interface operation",
                  CKPGUID_PARAMETEROPERATION,
                  &operation_id,
                  NULL));
    operation_object = nmo_object_repository_find_by_id(repo, operation_id);
    operation_state = (nmo_parameteroperation_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            nmo_context_get_type_registry(ctx),
            operation_object,
            CKPGUID_PARAMETEROPERATION);
    ASSERT_NOT_NULL(operation_object);
    ASSERT_NOT_NULL(operation_state);
    nmo_parameteroperation_set_owner_id(
        operation_state, NMO_SCRIPT_INTERFACE_TARGET_ID);
    operation_state->has_owner = 1u;
    ASSERT_EQ(NMO_OK,
              nmo_behavior_ref_array_append(
                  &root_state->operations, operation_id, NULL));
    interface_operation = (nmo_interface_operation_t *)nmo_arena_alloc(
        nmo_object_get_storage_arena(root_object),
        sizeof(*interface_operation),
        alignof(nmo_interface_operation_t));
    ASSERT_NOT_NULL(interface_operation);
    *interface_operation = (nmo_interface_operation_t){ .id = operation_id };
    script_body->operations = interface_operation;
    script_body->operation_count = 1u;

    ASSERT_EQ(NMO_OK,
              nmo_object_repository_set_type_guid(
                  repo, NMO_SCRIPT_INTERFACE_TARGET_ID, CKPGUID_BEHAVIOR));
    root_object->class_id = 0;
    ASSERT_EQ(NMO_OK,
              nmo_object_repository_set_type_guid(
                  repo, nmo_object_get_id(link_object), CKPGUID_BEHAVIORLINK));
    link_object->class_id = 0;
    ASSERT_EQ(NMO_OK,
              nmo_object_repository_set_type_guid(
                  repo, local_parameter_id, CKPGUID_PARAMETERLOCAL));
    parameter_object->class_id = 0;

    ASSERT_EQ(NMO_OK, begin_test_script_edit(ctx, session, "raw interface ids", &tx));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_validate_interface_refs(tx, NMO_SCRIPT_INTERFACE_TARGET_ID));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_apply_interface_policy(tx,
                                                     NMO_SCRIPT_INTERFACE_TARGET_ID,
                                                     NMO_SCRIPT_EDIT_INTERFACE_CANONICALIZE));

    root_state = find_behavior_state(session, NMO_SCRIPT_INTERFACE_TARGET_ID, NULL);
    ASSERT_NOT_NULL(root_state);
    ASSERT_NOT_NULL(root_state->interface_data);
    ASSERT_TRUE(root_state->interface_ids_are_runtime);
    ASSERT_EQ(NMO_SCRIPT_INTERFACE_TARGET_ID,
              root_state->interface_data->script.behavior_id);
    ASSERT_EQ(0, nmo_object_get_class_id(root_object));
    ASSERT_EQ(0, nmo_object_get_class_id(link_object));
    ASSERT_EQ(0, nmo_object_get_class_id(parameter_object));
    ASSERT_EQ(0, nmo_object_get_class_id(operation_object));
    ASSERT_EQ(local_parameter_id, shared_param->source_id);
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_validate_interface_refs(tx, NMO_SCRIPT_INTERFACE_TARGET_ID));

    nmo_script_edit_rollback(tx);
    nmo_document_release(session);
    nmo_context_release(ctx);
}

TEST(script_edit_interface, removes_interface_from_explicit_behavior_type)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *session = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(session);

    nmo_object_id_t behavior_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        session,
        0,
        "Typed behavior",
        CKPGUID_BEHAVIOR,
        &behavior_id,
        NULL));
    nmo_object_t *object = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(session), behavior_id);
    nmo_behavior_state_t *state = (nmo_behavior_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            nmo_context_get_type_registry(ctx),
            object,
            CKPGUID_BEHAVIOR);
    ASSERT_NOT_NULL(state);
    state->has_interface = true;

    nmo_script_edit_tx_t *tx = NULL;
    ASSERT_EQ(NMO_OK, begin_test_script_edit(
        ctx, session, "remove typed interface", &tx));
    ASSERT_EQ(NMO_OK, nmo_script_edit_apply_interface_policy(
        tx, behavior_id, NMO_SCRIPT_EDIT_INTERFACE_REMOVE));
    ASSERT_FALSE(state->has_interface);
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(tx));
    ASSERT_EQ(0, nmo_object_get_class_id(object));

    nmo_document_release(session);
    nmo_context_release(ctx);
}

/* The interface of a script as the chunk it writes. */
static nmo_chunk_t *encode_interface(nmo_arena_t *arena, const nmo_interface_data_t *data)
{
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    if (chunk == NULL || nmo_chunk_start_write(chunk) != NMO_OK ||
        nmo_interface_chunk_write(chunk, data, NULL) != NMO_OK) {
        return NULL;
    }
    nmo_chunk_close(chunk);
    return chunk;
}

TEST(script_edit_interface, rollback_restores_the_interface_the_policy_canonicalized)
{
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");

    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){ .data_dir = NMO_TEST_DATA_DIR });
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *session = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(session);
    ASSERT_EQ(NMO_OK, nmo_document_internal_load_file(session, NMO_SCRIPT_INTERFACE_FIXTURE, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_ensure_behavior_acceleration(session));

    nmo_behavior_state_t *state = find_behavior_state(session, NMO_SCRIPT_INTERFACE_TARGET_ID, NULL);
    ASSERT_NOT_NULL(state);
    ASSERT_NOT_NULL(state->interface_data);
    const size_t interface_subs_before = state->interface_data->sub_count;
    const size_t graph_subs_before = state->sub_behaviors.count;
    ASSERT_GE(graph_subs_before, 1u);

    nmo_arena_t *arena = nmo_arena_create(NULL, 1u << 20);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t *before = encode_interface(arena, state->interface_data);
    ASSERT_NOT_NULL(before);

    /* Remove a node and canonicalize: the interface drops the node's entry. */
    nmo_script_edit_tx_t *tx = NULL;
    ASSERT_EQ(NMO_OK, begin_test_script_edit(ctx, session, "interface rollback", &tx));
    const nmo_object_id_t node_id = nmo_behavior_ref_array_get_id(&state->sub_behaviors, 0u);
    ASSERT_EQ(NMO_OK, nmo_script_edit_remove_node(tx, NMO_SCRIPT_INTERFACE_TARGET_ID, node_id, 0u));
    ASSERT_EQ(NMO_OK, nmo_script_edit_apply_interface_policy(
        tx, NMO_SCRIPT_INTERFACE_TARGET_ID, NMO_SCRIPT_EDIT_INTERFACE_CANONICALIZE));
    ASSERT_LT(state->interface_data->sub_count, interface_subs_before);
    nmo_chunk_t *during = encode_interface(arena, state->interface_data);
    ASSERT_NOT_NULL(during);
    ASSERT_FALSE(nmo_chunk_equivalent_to_tracked(before, during));

    nmo_script_edit_rollback(tx);

    /* The graph came back, and so did the interface that describes it. */
    state = find_behavior_state(session, NMO_SCRIPT_INTERFACE_TARGET_ID, NULL);
    ASSERT_NOT_NULL(state);
    ASSERT_EQ(graph_subs_before, state->sub_behaviors.count);
    ASSERT_NOT_NULL(state->interface_data);
    ASSERT_EQ(interface_subs_before, state->interface_data->sub_count);
    nmo_chunk_t *after = encode_interface(arena, state->interface_data);
    ASSERT_NOT_NULL(after);
    ASSERT_TRUE(nmo_chunk_equivalent_to_tracked(before, after));

    nmo_arena_destroy(arena);
    nmo_document_release(session);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(script_edit_interface,
                  remove_io_canonicalize_updates_interface_data_in_memory);
    REGISTER_TEST(script_edit_interface,
                  remove_node_canonicalize_roundtrips_after_save);
    REGISTER_TEST(script_edit_interface,
                  canonicalize_resolves_explicit_interface_objects);
    REGISTER_TEST(script_edit_interface,
                  removes_interface_from_explicit_behavior_type);
    REGISTER_TEST(script_edit_interface,
                  rollback_restores_the_interface_the_policy_canonicalized);
TEST_MAIN_END()



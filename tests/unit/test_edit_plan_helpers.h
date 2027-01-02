/**
 * @file test_edit_plan_helpers.h
 * @brief Shared fixtures, builders, and assertion helpers for edit plan tests.
 */

#ifndef NMO_TEST_EDIT_PLAN_HELPERS_H
#define NMO_TEST_EDIT_PLAN_HELPERS_H

#include "test_framework.h"

#include "edit/nmo_edit_plan.h"
#include "edit/nmo_edit_plan_json.h"
#include "edit/nmo_semantic_validator.h"
#include "edit/nmo_behavior_edit.h"
#include "extension/nmo_behavior_registry.h"
#include "edit/nmo_probe_analyzer.h"
#include "core/nmo_array.h"
#include "core/nmo_arena.h"
#include "document/nmo_document.h"
#include "format/nmo_data.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_behaviorlink_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_manager_guids.h"
#include "type/nmo_object_guids.h"
#include "object/nmo_object_repository.h"
#include "../../src/edit/edit_plan_internal.h"
#include "../../src/document/document_internal.h"
#include "object/nmo_context.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_query.h"

#include <math.h>
#include <string.h>

typedef struct edit_plan_fixture {
    nmo_context_t *ctx;
    nmo_document_t *document;
    nmo_object_repository_t *repo;
} edit_plan_fixture_t;

typedef struct edit_plan_tree {
    nmo_object_id_t owner_id;
    nmo_object_id_t root_id;
    nmo_object_id_t child_id;
    nmo_object_id_t grandchild_id;
} edit_plan_tree_t;

static inline void create_object_or_fail(
    nmo_document_t *document,
    nmo_class_id_t class_id,
    const char *name,
    nmo_object_id_t *out_id)
{
    ASSERT_EQ(NMO_OK,
              nmo_document_internal_create_object(
                  document, class_id, name, (nmo_guid_t){0, 0}, out_id, NULL));
    ASSERT_TRUE(*out_id != 0u);
}

static inline nmo_edit_handle_ref_t edit_plan_test_handle_ref(
    size_t operation_index,
    const char *handle_name)
{
    return (nmo_edit_handle_ref_t){
        .has_ref = true,
        .operation_index = operation_index,
        .handle_name = handle_name,
    };
}

static inline void edit_plan_fixture_init(edit_plan_fixture_t *fixture)
{
    memset(fixture, 0, sizeof(*fixture));
    fixture->ctx = nmo_context_create(
        &(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(fixture->ctx);
    fixture->document = nmo_document_create(fixture->ctx, NULL);
    ASSERT_NOT_NULL(fixture->document);
    fixture->repo = nmo_document_internal_repository(fixture->document);
    ASSERT_NOT_NULL(fixture->repo);
}

static inline void edit_plan_fixture_dispose(edit_plan_fixture_t *fixture)
{
    if (fixture->document != NULL) {
        nmo_document_release(fixture->document);
    }
    if (fixture->ctx != NULL) {
        nmo_context_release(fixture->ctx);
    }
    memset(fixture, 0, sizeof(*fixture));
}

static inline void edit_plan_seed_behavior_tree(
    edit_plan_fixture_t *fixture,
    edit_plan_tree_t *tree,
    bool with_child,
    bool with_grandchild)
{
    memset(tree, 0, sizeof(*tree));
    create_object_or_fail(fixture->document, NMO_CID_3DENTITY, "Owner", &tree->owner_id);
    create_object_or_fail(fixture->document, NMO_CID_BEHAVIOR, "Root", &tree->root_id);

    nmo_object_t *owner_obj =
        nmo_object_repository_find_by_id(fixture->repo, tree->owner_id);
    nmo_object_t *root_obj =
        nmo_object_repository_find_by_id(fixture->repo, tree->root_id);
    nmo_beobject_state_t *owner_state = owner_obj
        ? (nmo_beobject_state_t *)nmo_object_get_state(owner_obj)
        : NULL;
    nmo_behavior_state_t *root_state = root_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(root_obj)
        : NULL;
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(root_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(&owner_state->scripts, tree->root_id));
    root_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(root_state, tree->owner_id);

    if (with_child) {
        create_object_or_fail(fixture->document, NMO_CID_BEHAVIOR, "Child", &tree->child_id);
        nmo_object_t *child_obj =
            nmo_object_repository_find_by_id(fixture->repo, tree->child_id);
        nmo_behavior_state_t *child_state = child_obj
            ? (nmo_behavior_state_t *)nmo_object_get_state(child_obj)
            : NULL;
        ASSERT_NOT_NULL(child_state);
        ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(
            &root_state->sub_behaviors, tree->child_id, NULL));
        nmo_behavior_set_owner_id(child_state, tree->root_id);

        if (with_grandchild) {
            create_object_or_fail(
                fixture->document, NMO_CID_BEHAVIOR, "Grandchild", &tree->grandchild_id);
            nmo_object_t *grandchild_obj =
                nmo_object_repository_find_by_id(fixture->repo, tree->grandchild_id);
            nmo_behavior_state_t *grandchild_state = grandchild_obj
                ? (nmo_behavior_state_t *)nmo_object_get_state(grandchild_obj)
                : NULL;
            ASSERT_NOT_NULL(grandchild_state);
            ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(
                &child_state->sub_behaviors, tree->grandchild_id, NULL));
            child_state->flags |= 0x00000002u;
            nmo_behavior_set_owner_id(grandchild_state, tree->child_id);
        }
    }
}

static inline void edit_plan_seed_add_int_operation(
    nmo_document_t *document,
    nmo_object_id_t owner_id,
    nmo_object_id_t *out_in1_id,
    nmo_object_id_t *out_in2_id,
    nmo_object_id_t *out_out_id,
    nmo_object_id_t *out_operation_id)
{
    nmo_script_edit_tx_t *seed_tx = NULL;
    nmo_object_id_t in1_id = 0u, in2_id = 0u, out_id = 0u, op_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(document, "seed op", &seed_tx));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(
        seed_tx, owner_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_INT, "A", &in1_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(
        seed_tx, owner_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_INT, "B", &in2_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(
        seed_tx, owner_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_INT, "Out", &out_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(
        seed_tx, owner_id, nmo_guid_parse("33CC6B49-3589282B"),
        in1_id, in2_id, out_id, &op_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    if (out_in1_id) *out_in1_id = in1_id;
    if (out_in2_id) *out_in2_id = in2_id;
    if (out_out_id) *out_out_id = out_id;
    if (out_operation_id) *out_operation_id = op_id;
}

static inline void edit_plan_get_operation_slots(
    nmo_object_repository_t *repo,
    nmo_object_id_t operation_id,
    nmo_object_id_t *out_in1_slot,
    nmo_object_id_t *out_in2_slot,
    nmo_object_id_t *out_out_slot)
{
    nmo_object_t *op_obj = nmo_object_repository_find_by_id(repo, operation_id);
    nmo_parameteroperation_state_t *op_state = op_obj
        ? (nmo_parameteroperation_state_t *)nmo_object_get_state(op_obj)
        : NULL;
    ASSERT_NOT_NULL(op_state);
    if (out_in1_slot) *out_in1_slot = nmo_parameteroperation_in1_id(op_state);
    if (out_in2_slot) *out_in2_slot = nmo_parameteroperation_in2_id(op_state);
    if (out_out_slot) *out_out_slot = nmo_parameteroperation_out_id(op_state);
}

static inline void create_string_parameter(
    edit_plan_fixture_t *fixture,
    const char *initial,
    nmo_object_id_t *out_param_id,
    nmo_parameter_state_t **out_state)
{
    ASSERT_NOT_NULL(out_state);
    *out_state = NULL;
    create_object_or_fail(fixture->document, NMO_CID_PARAMETER, "param", out_param_id);
    nmo_object_t *param_obj =
        nmo_object_repository_find_by_id(fixture->repo, *out_param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_STRING;
    state->mode = CKPARAM_MODE_BUFFER;
    state->has_state = true;
    ASSERT_EQ(NMO_OK,
              nmo_array_alloc(
                  &state->buffer_data,
                  sizeof(uint8_t),
                  strlen(initial) + 1u,
                  NULL));
    memcpy(state->buffer_data.data, initial, strlen(initial) + 1u);
    *out_state = state;
}

static inline void create_manager_parameter(
    edit_plan_fixture_t *fixture,
    nmo_object_id_t *out_param_id,
    nmo_parameter_state_t **out_state)
{
    ASSERT_NOT_NULL(out_state);
    *out_state = NULL;
    create_object_or_fail(fixture->document, NMO_CID_PARAMETER,
                          "manager-param", out_param_id);
    nmo_object_t *param_obj =
        nmo_object_repository_find_by_id(fixture->repo, *out_param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_INT;
    state->mode = CKPARAM_MODE_MANAGER;
    state->has_state = true;
    state->manager_guid = nmo_guid_parse("11111111-22222222");
    state->manager_value = 7u;
    *out_state = state;
}

static inline void create_int_parameter_with_buffer_size(
    edit_plan_fixture_t *fixture,
    size_t buffer_size,
    nmo_object_id_t *out_param_id,
    nmo_parameter_state_t **out_state)
{
    ASSERT_NOT_NULL(out_state);
    *out_state = NULL;
    create_object_or_fail(fixture->document, NMO_CID_PARAMETER, "int-param", out_param_id);
    nmo_object_t *param_obj =
        nmo_object_repository_find_by_id(fixture->repo, *out_param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_INT;
    state->mode = CKPARAM_MODE_BUFFER;
    state->has_state = true;
    ASSERT_EQ(NMO_OK,
              nmo_array_alloc(&state->buffer_data, sizeof(uint8_t), buffer_size, NULL));
    memset(state->buffer_data.data, 0, buffer_size);
    *out_state = state;
}

static inline void create_object_reference_parameter(
    edit_plan_fixture_t *fixture,
    nmo_object_id_t initial_ref,
    nmo_object_id_t *out_param_id,
    nmo_parameter_state_t **out_state)
{
    ASSERT_NOT_NULL(out_state);
    *out_state = NULL;
    create_object_or_fail(fixture->document, NMO_CID_PARAMETER,
                          "object-param", out_param_id);
    nmo_object_t *param_obj =
        nmo_object_repository_find_by_id(fixture->repo, *out_param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_OBJECT;
    state->mode = CKPARAM_MODE_OBJECT;
    state->has_state = true;
    state->object_ref = nmo_ref_from_id(initial_ref);
    *out_state = state;
}

static inline nmo_object_id_t find_named_parameter_in_ids(
    nmo_object_repository_t *repo,
    const nmo_array_t *ids,
    const char *name)
{
    for (size_t i = 0u; ids != NULL && i < ids->count; ++i) {
        nmo_object_id_t id = nmo_behavior_ref_array_get_id(ids, i);
        nmo_object_t *param_obj = nmo_object_repository_find_by_id(repo, id);
        const char *param_name = param_obj ? nmo_object_get_name(param_obj) : NULL;
        if (param_name != NULL && strcmp(param_name, name) == 0) {
            return id;
        }
    }
    return 0u;
}

static inline bool find_message_manager_value(
    nmo_document_t *document,
    const char *message_name,
    uint32_t *out_value)
{
    const nmo_file_state_t *file_state = nmo_document_get_file_state(document);
    if (!file_state || !file_state->manager_data || !message_name || !out_value) {
        return false;
    }

    for (uint32_t i = 0u; i < file_state->manager_data_count; ++i) {
        nmo_manager_data_t *manager = &file_state->manager_data[i];
        if (!nmo_guid_equals(manager->guid, NMO_MANAGER_GUID_MESSAGE) ||
            manager->chunk == NULL) {
            continue;
        }

        nmo_chunk_t *chunk =
            nmo_chunk_clone(manager->chunk, nmo_document_internal_arena(document));
        if (chunk == NULL ||
            nmo_chunk_start_read(chunk) != NMO_OK ||
            nmo_chunk_seek_identifier(chunk, 0x53u) != NMO_OK) {
            continue;
        }

        int32_t count = 0;
        if (nmo_chunk_read_int(chunk, &count) != NMO_OK || count < 0) {
            continue;
        }
        for (int32_t index = 0; index < count; ++index) {
            char *name = NULL;
            (void)nmo_chunk_read_string(chunk, &name);
            if (name != NULL && strcmp(name, message_name) == 0) {
                *out_value = (uint32_t)index;
                return true;
            }
        }
    }

    return false;
}

static inline void install_single_manager_chunk_or_fail(
    nmo_document_t *document,
    nmo_guid_t guid,
    nmo_chunk_t *chunk)
{
    nmo_arena_t *arena = nmo_document_internal_arena(document);
    ASSERT_NOT_NULL(arena);
    nmo_manager_data_t *manager_data =
        (nmo_manager_data_t *)nmo_arena_alloc(
            arena, sizeof(*manager_data), _Alignof(nmo_manager_data_t));
    ASSERT_NOT_NULL(manager_data);
    memset(manager_data, 0, sizeof(*manager_data));
    manager_data->guid = guid;
    manager_data->chunk = chunk;
    manager_data->data_size = (uint32_t)nmo_chunk_get_size(chunk);
    nmo_document_internal_set_manager_data(document, manager_data, 1u);
}

static inline void install_message_manager_or_fail(
    nmo_document_t *document,
    const char *const *names,
    uint32_t name_count)
{
    nmo_arena_t *arena = nmo_document_internal_arena(document);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0x53u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, (int32_t)name_count));
    for (uint32_t i = 0u; i < name_count; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_string(chunk, names[i]));
    }
    nmo_chunk_close(chunk);
    install_single_manager_chunk_or_fail(document, NMO_MANAGER_GUID_MESSAGE, chunk);
}

static inline void install_truncated_manager_or_fail(
    nmo_document_t *document,
    bool attribute_manager)
{
    nmo_arena_t *arena = nmo_document_internal_arena(document);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, attribute_manager ? 0x52u : 0x53u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    if (attribute_manager) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    }
    nmo_chunk_close(chunk);
    install_single_manager_chunk_or_fail(
        document,
        attribute_manager ? NMO_MANAGER_GUID_ATTRIBUTE : NMO_MANAGER_GUID_MESSAGE,
        chunk);
}

static inline void install_invalid_identifier_manager_or_fail(
    nmo_document_t *document,
    bool attribute_manager)
{
    nmo_arena_t *arena = nmo_document_internal_arena(document);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, attribute_manager ? 0x52u : 0x53u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
    if (attribute_manager) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
    }
    nmo_chunk_close(chunk);
    NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data)[1] = (uint32_t)chunk->data.count;
    install_single_manager_chunk_or_fail(
        document,
        attribute_manager ? NMO_MANAGER_GUID_ATTRIBUTE : NMO_MANAGER_GUID_MESSAGE,
        chunk);
}

static inline void install_cross_section_manager_or_fail(
    nmo_document_t *document,
    bool attribute_manager)
{
    nmo_arena_t *arena = nmo_document_internal_arena(document);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, attribute_manager ? 0x52u : 0x53u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    if (attribute_manager) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 8u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0x44434241u));
    if (attribute_manager) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 17u));
    }
    nmo_chunk_close(chunk);
    install_single_manager_chunk_or_fail(
        document,
        attribute_manager ? NMO_MANAGER_GUID_ATTRIBUTE : NMO_MANAGER_GUID_MESSAGE,
        chunk);
}

static inline const nmo_edit_object_impact_t *report_find_impact(
    const nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id,
    const char *role)
{
    for (size_t i = 0u; i < count; ++i) {
        if (items[i].id != id) {
            continue;
        }
        if (role == NULL) {
            return &items[i];
        }
        if (items[i].role != NULL && strcmp(items[i].role, role) == 0) {
            return &items[i];
        }
    }
    return NULL;
}

static inline bool report_has_impact(
    const nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id,
    const char *role)
{
    return report_find_impact(items, count, id, role) != NULL;
}

static inline bool report_contains_object_id(
    const nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id)
{
    return report_has_impact(items, count, id, NULL);
}

static inline bool report_has_semantic_risk(
    const nmo_edit_report_t *report,
    const char *code,
    nmo_object_id_t object_id)
{
    for (size_t i = 0u; i < report->semantic_risk_count; ++i) {
        if (report->semantic_risks[i].code == NULL ||
            strcmp(report->semantic_risks[i].code, code) != 0) {
            continue;
        }
        if (object_id == 0u || report->semantic_risks[i].object_id == object_id) {
            return true;
        }
    }
    return false;
}

static inline nmo_object_id_t edit_plan_test_report_handle(
    const nmo_edit_report_t *report,
    size_t operation_index,
    const char *name)
{
    const nmo_edit_operation_result_t *op = &report->operations[operation_index];
    for (size_t i = 0u; i < op->handle_count; ++i) {
        if (strcmp(op->handles[i].name, name) == 0) {
            return op->handles[i].id;
        }
    }
    return 0u;
}

static inline const nmo_array_t *edit_plan_test_scripts_of(
    edit_plan_fixture_t *fixture,
    nmo_object_id_t owner_id)
{
    nmo_object_t *owner = nmo_object_repository_find_by_id(fixture->repo, owner_id);
    const nmo_beobject_state_t *state = owner != NULL
        ? (const nmo_beobject_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(
              nmo_context_get_type_registry(fixture->ctx), owner, CKPGUID_BEOBJECT)
        : NULL;
    return state != NULL ? &state->scripts : NULL;
}

static inline void assert_named_ids_match_strings(
    nmo_object_repository_t *repo,
    const nmo_array_t *ids,
    const char *const *names,
    uint32_t count)
{
    ASSERT_EQ((size_t)count, ids->count);
    if (count == 0u) {
        return;
    }
    ASSERT_NOT_NULL(ids->data);
    for (uint32_t i = 0u; i < count; ++i) {
        nmo_object_id_t id = nmo_behavior_ref_array_get_id(ids, i);
        nmo_object_t *obj = nmo_object_repository_find_by_id(repo, id);
        ASSERT_NOT_NULL(obj);
        ASSERT_STR_EQ(names[i], nmo_object_get_name(obj));
    }
}

static inline void assert_param_ids_match_proto(
    edit_plan_fixture_t *fixture,
    const nmo_array_t *ids,
    const nmo_behavior_param_desc_t *params,
    uint32_t count,
    nmo_class_id_t expected_class,
    bool expect_settings,
    const nmo_edit_report_t *report)
{
    ASSERT_EQ((size_t)count, ids->count);
    if (count == 0u) {
        return;
    }
    ASSERT_NOT_NULL(ids->data);
    for (uint32_t i = 0u; i < count; ++i) {
        nmo_object_id_t id = nmo_behavior_ref_array_get_id(ids, i);
        nmo_object_t *obj = nmo_object_repository_find_by_id(fixture->repo, id);
        ASSERT_NOT_NULL(obj);
        ASSERT_EQ(expected_class, nmo_object_get_class_id(obj));
        ASSERT_STR_EQ(params[i].name, nmo_object_get_name(obj));
        ASSERT_TRUE(report_contains_object_id(
            report->created_objects, report->created_object_count, id));

        if (expected_class == NMO_CID_PARAMETERIN) {
            nmo_parameterin_state_t *state =
                (nmo_parameterin_state_t *)nmo_object_get_state(obj);
            ASSERT_NOT_NULL(state);
            ASSERT_TRUE(nmo_guid_equals(params[i].type_guid, state->type_guid));
            if (params[i].default_value != NULL && params[i].default_value[0] != '\0') {
                ASSERT_TRUE(nmo_parameterin_source_id(state) != 0u);
                ASSERT_NOT_NULL(nmo_object_repository_find_by_id(
                    fixture->repo, nmo_parameterin_source_id(state)));
                ASSERT_TRUE(report_contains_object_id(
                    report->created_objects,
                    report->created_object_count,
                    nmo_parameterin_source_id(state)));
            }
        } else if (expected_class == NMO_CID_PARAMETEROUT) {
            nmo_parameterout_state_t *state =
                (nmo_parameterout_state_t *)nmo_object_get_state(obj);
            ASSERT_NOT_NULL(state);
            ASSERT_TRUE(nmo_guid_equals(params[i].type_guid, state->base.type_guid));
        } else if (expected_class == NMO_CID_PARAMETERLOCAL) {
            nmo_parameterlocal_state_t *state =
                (nmo_parameterlocal_state_t *)nmo_object_get_state(obj);
            ASSERT_NOT_NULL(state);
            ASSERT_TRUE(nmo_guid_equals(params[i].type_guid, state->base.type_guid));
            ASSERT_EQ(expect_settings ? 1u : 0u, (uint32_t)state->is_setting);
        }
    }
}

static inline nmo_behavior_state_t *find_first_behavior_by_block_guid(
    nmo_object_repository_t *repo,
    nmo_guid_t guid,
    nmo_object_t **out_object)
{
    if (out_object != NULL) {
        *out_object = NULL;
    }
    if (repo == NULL) {
        return NULL;
    }
    size_t count = nmo_object_repository_get_count(repo);
    for (size_t i = 0u; i < count; ++i) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(repo, i);
        if (obj == NULL || nmo_object_get_class_id(obj) != NMO_CID_BEHAVIOR) {
            continue;
        }
        nmo_behavior_state_t *state =
            (nmo_behavior_state_t *)nmo_object_get_state(obj);
        if (state != NULL && nmo_guid_equals(state->block_guid, guid)) {
            if (out_object != NULL) {
                *out_object = obj;
            }
            return state;
        }
    }
    return NULL;
}

static inline nmo_guid_t parameter_type_guid_for_object(nmo_object_t *obj)
{
    if (obj == NULL) {
        return NMO_GUID_NULL;
    }
    switch (nmo_object_get_class_id(obj)) {
    case NMO_CID_PARAMETERIN:
        return ((nmo_parameterin_state_t *)nmo_object_get_state(obj))->type_guid;
    case NMO_CID_PARAMETEROUT:
        return ((nmo_parameterout_state_t *)nmo_object_get_state(obj))->base.type_guid;
    case NMO_CID_PARAMETERLOCAL:
        return ((nmo_parameterlocal_state_t *)nmo_object_get_state(obj))->base.type_guid;
    default:
        return NMO_GUID_NULL;
    }
}

static inline nmo_object_id_t parameter_source_id_for_object(nmo_object_t *obj)
{
    if (obj == NULL || nmo_object_get_class_id(obj) != NMO_CID_PARAMETERIN) {
        return 0u;
    }
    return nmo_parameterin_source_id(
        (nmo_parameterin_state_t *)nmo_object_get_state(obj));
}

static inline void assert_named_object_arrays_match(
    nmo_object_repository_t *golden_repo,
    const nmo_array_t *golden_ids,
    nmo_object_repository_t *actual_repo,
    const nmo_array_t *actual_ids)
{
    ASSERT_EQ(golden_ids ? golden_ids->count : 0u,
              actual_ids ? actual_ids->count : 0u);
    for (size_t i = 0u; golden_ids != NULL && i < golden_ids->count; ++i) {
        ASSERT_NOT_NULL(golden_ids->data);
        ASSERT_NOT_NULL(actual_ids->data);
        nmo_object_id_t golden_id = nmo_behavior_ref_array_get_id(golden_ids, i);
        nmo_object_id_t actual_id = nmo_behavior_ref_array_get_id(actual_ids, i);
        nmo_object_t *golden_obj = nmo_object_repository_find_by_id(golden_repo, golden_id);
        nmo_object_t *actual_obj = nmo_object_repository_find_by_id(actual_repo, actual_id);
        ASSERT_NOT_NULL(golden_obj);
        ASSERT_NOT_NULL(actual_obj);
        ASSERT_EQ(nmo_object_get_class_id(golden_obj), nmo_object_get_class_id(actual_obj));
        ASSERT_STR_EQ(nmo_object_get_name(golden_obj), nmo_object_get_name(actual_obj));
    }
}

static inline void assert_parameter_shape_arrays_match(
    nmo_object_repository_t *golden_repo,
    const nmo_array_t *golden_ids,
    nmo_object_repository_t *actual_repo,
    const nmo_array_t *actual_ids)
{
    ASSERT_EQ(golden_ids ? golden_ids->count : 0u,
              actual_ids ? actual_ids->count : 0u);
    for (size_t i = 0u; golden_ids != NULL && i < golden_ids->count; ++i) {
        ASSERT_NOT_NULL(golden_ids->data);
        ASSERT_NOT_NULL(actual_ids->data);
        nmo_object_id_t golden_id = nmo_behavior_ref_array_get_id(golden_ids, i);
        nmo_object_id_t actual_id = nmo_behavior_ref_array_get_id(actual_ids, i);
        nmo_object_t *golden_obj = nmo_object_repository_find_by_id(golden_repo, golden_id);
        nmo_object_t *actual_obj = nmo_object_repository_find_by_id(actual_repo, actual_id);
        ASSERT_NOT_NULL(golden_obj);
        ASSERT_NOT_NULL(actual_obj);
        ASSERT_EQ(nmo_object_get_class_id(golden_obj), nmo_object_get_class_id(actual_obj));
        ASSERT_STR_EQ(nmo_object_get_name(golden_obj), nmo_object_get_name(actual_obj));
        ASSERT_TRUE(nmo_guid_equals(parameter_type_guid_for_object(golden_obj),
                                    parameter_type_guid_for_object(actual_obj)));
        ASSERT_EQ(parameter_source_id_for_object(golden_obj) != 0u ? 1u : 0u,
                  parameter_source_id_for_object(actual_obj) != 0u ? 1u : 0u);
    }
}

static inline void edit_plan_load_fixture_document(
    const char *path,
    bool with_data_dir,
    nmo_context_t **out_ctx,
    nmo_document_t **out_document)
{
    nmo_context_t *ctx = with_data_dir
        ? nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR})
        : nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_internal_load(ctx, path);
    ASSERT_NOT_NULL(document);
    *out_ctx = ctx;
    *out_document = document;
}

#endif /* NMO_TEST_EDIT_PLAN_HELPERS_H */

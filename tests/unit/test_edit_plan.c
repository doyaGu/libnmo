#include "test_framework.h"
#include "../../src/core/array_size.h"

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
#include "../src/edit/edit_plan_internal.h"
#include "../../src/document/document_internal.h"
#include "object/nmo_context.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_query.h"

#include <math.h>
#include <string.h>

static void create_object_or_fail(
    nmo_document_t *document,
    nmo_class_id_t class_id,
    const char *name,
    nmo_object_id_t *out_id)
{
    ASSERT_EQ(NMO_OK,
              nmo_document_internal_create_object(
                  document, class_id, name, (nmo_guid_t){0, 0}, out_id, NULL));
    ASSERT_TRUE(*out_id != 0);
}

static nmo_edit_handle_ref_t edit_plan_test_handle_ref(
    size_t operation_index,
    const char *handle_name)
{
    return (nmo_edit_handle_ref_t){
        .has_ref = true,
        .operation_index = operation_index,
        .handle_name = handle_name,
    };
}

typedef struct edit_plan_fixture {
    nmo_context_t *ctx;
    nmo_document_t *document;
    nmo_object_repository_t *repo;
} edit_plan_fixture_t;

static void edit_plan_fixture_init(edit_plan_fixture_t *fixture)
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

static void edit_plan_fixture_dispose(edit_plan_fixture_t *fixture)
{
    if (fixture->document != NULL) {
        nmo_document_release(fixture->document);
    }
    if (fixture->ctx != NULL) {
        nmo_context_release(fixture->ctx);
    }
    memset(fixture, 0, sizeof(*fixture));
}

static void create_string_parameter(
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

static void create_manager_parameter(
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

static void create_int_parameter_with_buffer_size(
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
              nmo_array_alloc(
                  &state->buffer_data,
                  sizeof(uint8_t),
                  buffer_size,
                  NULL));
    memset(state->buffer_data.data, 0, buffer_size);
    *out_state = state;
}

static void create_object_reference_parameter(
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

static nmo_object_id_t find_named_parameter_in_ids(
    nmo_object_repository_t *repo,
    const nmo_array_t *ids,
    const char *name)
{
    for (size_t i = 0; ids != NULL && i < ids->count; ++i) {
        nmo_object_id_t id = nmo_behavior_ref_array_get_id(ids, i);
        nmo_object_t *param_obj = nmo_object_repository_find_by_id(repo, id);
        const char *param_name = param_obj ? nmo_object_get_name(param_obj) : NULL;
        if (param_name != NULL && strcmp(param_name, name) == 0) {
            return id;
        }
    }
    return 0u;
}

static bool find_message_manager_value(
    nmo_document_t *document,
    const char *message_name,
    uint32_t *out_value)
{
    const nmo_file_state_t *file_state = nmo_document_get_file_state(document);
    if (!file_state || !file_state->manager_data || !message_name || !out_value) {
        return false;
    }

    for (uint32_t i = 0; i < file_state->manager_data_count; ++i) {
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

static void install_message_manager_or_fail(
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
    for (uint32_t i = 0; i < name_count; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_string(chunk, names[i]));
    }
    nmo_chunk_close(chunk);

    nmo_manager_data_t *manager_data =
        (nmo_manager_data_t *)nmo_arena_alloc(
            arena, sizeof(*manager_data), _Alignof(nmo_manager_data_t));
    ASSERT_NOT_NULL(manager_data);
    memset(manager_data, 0, sizeof(*manager_data));
    manager_data->guid = NMO_MANAGER_GUID_MESSAGE;
    manager_data->chunk = chunk;
    manager_data->data_size = (uint32_t)nmo_chunk_get_size(chunk);
    nmo_document_internal_set_manager_data(document, manager_data, 1u);
}

static void install_truncated_manager_or_fail(
    nmo_document_t *document,
    bool attribute_manager)
{
    nmo_arena_t *arena = nmo_document_internal_arena(document);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK,
              nmo_chunk_write_identifier(
                  chunk, attribute_manager ? 0x52u : 0x53u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    if (attribute_manager) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    }
    nmo_chunk_close(chunk);

    nmo_manager_data_t *manager_data =
        (nmo_manager_data_t *)nmo_arena_alloc(
            arena, sizeof(*manager_data), _Alignof(nmo_manager_data_t));
    ASSERT_NOT_NULL(manager_data);
    memset(manager_data, 0, sizeof(*manager_data));
    manager_data->guid = attribute_manager
        ? NMO_MANAGER_GUID_ATTRIBUTE
        : NMO_MANAGER_GUID_MESSAGE;
    manager_data->chunk = chunk;
    manager_data->data_size = (uint32_t)nmo_chunk_get_size(chunk);
    nmo_document_internal_set_manager_data(document, manager_data, 1u);
}

static void install_invalid_identifier_manager_or_fail(
    nmo_document_t *document,
    bool attribute_manager)
{
    nmo_arena_t *arena = nmo_document_internal_arena(document);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        chunk, attribute_manager ? 0x52u : 0x53u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
    if (attribute_manager) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
    }
    nmo_chunk_close(chunk);
    NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data)[1] =
        (uint32_t)chunk->data.count;

    nmo_manager_data_t *manager_data =
        (nmo_manager_data_t *)nmo_arena_alloc(
            arena, sizeof(*manager_data), _Alignof(nmo_manager_data_t));
    ASSERT_NOT_NULL(manager_data);
    memset(manager_data, 0, sizeof(*manager_data));
    manager_data->guid = attribute_manager
        ? NMO_MANAGER_GUID_ATTRIBUTE
        : NMO_MANAGER_GUID_MESSAGE;
    manager_data->chunk = chunk;
    manager_data->data_size = (uint32_t)nmo_chunk_get_size(chunk);
    nmo_document_internal_set_manager_data(document, manager_data, 1u);
}

static void install_cross_section_manager_or_fail(
    nmo_document_t *document,
    bool attribute_manager)
{
    nmo_arena_t *arena = nmo_document_internal_arena(document);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        chunk, attribute_manager ? 0x52u : 0x53u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    if (attribute_manager) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 8u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        chunk, 0x44434241u));
    if (attribute_manager) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 17u));
    }
    nmo_chunk_close(chunk);

    nmo_manager_data_t *manager_data =
        (nmo_manager_data_t *)nmo_arena_alloc(
            arena, sizeof(*manager_data), _Alignof(nmo_manager_data_t));
    ASSERT_NOT_NULL(manager_data);
    memset(manager_data, 0, sizeof(*manager_data));
    manager_data->guid = attribute_manager
        ? NMO_MANAGER_GUID_ATTRIBUTE
        : NMO_MANAGER_GUID_MESSAGE;
    manager_data->chunk = chunk;
    manager_data->data_size = (uint32_t)nmo_chunk_get_size(chunk);
    nmo_document_internal_set_manager_data(document, manager_data, 1u);
}

static bool report_contains_object_id(
    const nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id)
{
    for (size_t i = 0; i < count; ++i) {
        if (items[i].id == id) {
            return true;
        }
    }
    return false;
}

static void assert_named_ids_match_strings(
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
    for (uint32_t i = 0; i < count; ++i) {
        nmo_object_id_t id = nmo_behavior_ref_array_get_id(ids, i);
        nmo_object_t *obj = nmo_object_repository_find_by_id(repo, id);
        ASSERT_NOT_NULL(obj);
        ASSERT_STR_EQ(names[i], nmo_object_get_name(obj));
    }
}

static void assert_param_ids_match_proto(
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
    for (uint32_t i = 0; i < count; ++i) {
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

static nmo_behavior_state_t *find_first_behavior_by_block_guid(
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
    for (size_t i = 0; i < count; ++i) {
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

static nmo_guid_t parameter_type_guid_for_object(nmo_object_t *obj)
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

static nmo_object_id_t parameter_source_id_for_object(nmo_object_t *obj)
{
    if (obj == NULL || nmo_object_get_class_id(obj) != NMO_CID_PARAMETERIN) {
        return 0u;
    }
    return nmo_parameterin_source_id(
        (nmo_parameterin_state_t *)nmo_object_get_state(obj));
}

static void assert_named_object_arrays_match(
    nmo_object_repository_t *golden_repo,
    const nmo_array_t *golden_ids,
    nmo_object_repository_t *actual_repo,
    const nmo_array_t *actual_ids)
{
    ASSERT_EQ(golden_ids ? golden_ids->count : 0u,
              actual_ids ? actual_ids->count : 0u);
    for (size_t i = 0; golden_ids != NULL && i < golden_ids->count; ++i) {
        ASSERT_NOT_NULL(golden_ids->data);
        ASSERT_NOT_NULL(actual_ids->data);
        nmo_object_id_t golden_id = nmo_behavior_ref_array_get_id(golden_ids, i);
        nmo_object_id_t actual_id = nmo_behavior_ref_array_get_id(actual_ids, i);
        nmo_object_t *golden_obj =
            nmo_object_repository_find_by_id(golden_repo, golden_id);
        nmo_object_t *actual_obj =
            nmo_object_repository_find_by_id(actual_repo, actual_id);
        ASSERT_NOT_NULL(golden_obj);
        ASSERT_NOT_NULL(actual_obj);
        ASSERT_EQ(nmo_object_get_class_id(golden_obj),
                  nmo_object_get_class_id(actual_obj));
        ASSERT_STR_EQ(nmo_object_get_name(golden_obj),
                      nmo_object_get_name(actual_obj));
    }
}

static void assert_parameter_shape_arrays_match(
    nmo_object_repository_t *golden_repo,
    const nmo_array_t *golden_ids,
    nmo_object_repository_t *actual_repo,
    const nmo_array_t *actual_ids)
{
    ASSERT_EQ(golden_ids ? golden_ids->count : 0u,
              actual_ids ? actual_ids->count : 0u);
    for (size_t i = 0; golden_ids != NULL && i < golden_ids->count; ++i) {
        ASSERT_NOT_NULL(golden_ids->data);
        ASSERT_NOT_NULL(actual_ids->data);
        nmo_object_id_t golden_id = nmo_behavior_ref_array_get_id(golden_ids, i);
        nmo_object_id_t actual_id = nmo_behavior_ref_array_get_id(actual_ids, i);
        nmo_object_t *golden_obj =
            nmo_object_repository_find_by_id(golden_repo, golden_id);
        nmo_object_t *actual_obj =
            nmo_object_repository_find_by_id(actual_repo, actual_id);
        ASSERT_NOT_NULL(golden_obj);
        ASSERT_NOT_NULL(actual_obj);
        ASSERT_EQ(nmo_object_get_class_id(golden_obj),
                  nmo_object_get_class_id(actual_obj));
        ASSERT_STR_EQ(nmo_object_get_name(golden_obj),
                      nmo_object_get_name(actual_obj));
        ASSERT_TRUE(nmo_guid_equals(parameter_type_guid_for_object(golden_obj),
                                    parameter_type_guid_for_object(actual_obj)));
        ASSERT_EQ(parameter_source_id_for_object(golden_obj) != 0u ? 1u : 0u,
                  parameter_source_id_for_object(actual_obj) != 0u ? 1u : 0u);
    }
}

TEST(edit_plan, stores_parameter_value_ops) {
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(0u, nmo_edit_plan_count(plan));

    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(plan, 42, NULL, "value", NULL));
    ASSERT_EQ(1u, nmo_edit_plan_count(plan));
    const nmo_edit_op_t *op = nmo_edit_plan_get(plan, 0);
    ASSERT_NOT_NULL(op);
    ASSERT_EQ(NMO_EDIT_OP_SET_PARAMETER_VALUE, op->kind);
    ASSERT_EQ(42u, op->primary_id);
    ASSERT_STR_EQ("value", op->data.set_value.value);

    nmo_edit_plan_destroy(plan);
}

TEST(edit_plan, stores_full_script_edit_ops_and_clones_plan) {
    nmo_edit_plan_t *plan = NULL;
    nmo_edit_plan_t *clone = NULL;
    nmo_behavior_fold_map_t map = {
        .kind = NMO_BEHAVIOR_FOLD_MAP_INPUT,
        .old_index = 0,
        .new_index = 1,
        .old_id = 11,
        .new_id = 22,
        .label = "In",
    };
    nmo_object_id_t fold_nodes[] = {101, 102};
    nmo_behavior_fold_desc_t fold = {
        .parent_id = 500,
        .node_ids = fold_nodes,
        .node_count = 2,
        .anchor_id = 101,
        .block_guid = nmo_guid_parse("11111111-22222222"),
        .name = "Folded",
        .preserve_boundary = true,
        .input_maps = &map,
        .input_map_count = 1,
    };
    nmo_behavior_replace_bb_desc_t replace = {
        .behavior_id = 600,
        .block_guid = nmo_guid_parse("33333333-44444444"),
        .name = "Replacement",
        .preserve_links = true,
        .preserve_params = true,
    };

    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_node(plan, 1, 2, 3));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_io(
        plan, 4, NMO_SCRIPT_EDIT_IO_INPUT, "Input"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_rename_io(plan, 5, "Renamed"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_io(plan, 6, true));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_behavior_link(plan, 7, 8, NULL, 9, NULL, 10));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_rewire_behavior_link(plan, 11, 12, 13));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_behavior_link_delay(plan, 14, 15));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_behavior_link(plan, 16, 17));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(
        plan, 18, NMO_SCRIPT_EDIT_PARAM_IN, CKPGUID_STRING, "Param"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_connect_parameter(plan, 19, 20, NULL));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_disconnect_parameter(plan, 21));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_parameter(plan, 22, true));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_operation(
        plan, 23, nmo_guid_parse("55555555-66666666"), 24, NULL, 25, NULL, 26, NULL));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_rewire_operation(
        plan, 27, NMO_SCRIPT_EDIT_OP_SLOT_IN1, 28, NULL, 29, NULL, 30, NULL));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_operation(plan, 31));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_interface_policy(
        plan, 32, NMO_SCRIPT_EDIT_INTERFACE_CANONICALIZE));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_data_cell(plan, 33, 1, 2, "cell"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_fold(plan, &fold));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_replace_bb(plan, &replace));

    ASSERT_EQ(19u, nmo_edit_plan_count(plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_clone(plan, &clone));
    ASSERT_EQ(nmo_edit_plan_count(plan), nmo_edit_plan_count(clone));

    const nmo_edit_op_t *op = nmo_edit_plan_get(clone, 17);
    ASSERT_NOT_NULL(op);
    ASSERT_EQ(NMO_EDIT_OP_FOLD, op->kind);
    ASSERT_EQ(500u, op->primary_id);
    ASSERT_EQ(2u, op->data.fold.desc.node_count);
    ASSERT_EQ(101u, op->data.fold.node_ids[0]);
    ASSERT_EQ(102u, op->data.fold.node_ids[1]);
    ASSERT_EQ(1u, op->data.fold.input_maps[0].new_index);
    ASSERT_STR_EQ("Folded", op->data.fold.desc.name);

    op = nmo_edit_plan_get(clone, 18);
    ASSERT_NOT_NULL(op);
    ASSERT_EQ(NMO_EDIT_OP_REPLACE_BB, op->kind);
    ASSERT_STR_EQ("Replacement", op->data.replace_bb.desc.name);

    nmo_edit_plan_destroy(clone);
    nmo_edit_plan_destroy(plan);
}

TEST(edit_plan, report_dispose_releases_schema_v2_arrays) {
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));

    ASSERT_EQ(NMO_OK, nmo_edit_report_add_operation_handle(&report, 0, "node", 42));
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_created_object(
        &report, 42, NMO_EDIT_OP_ADD_NODE, "behavior"));
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_deleted_object(
        &report, 43, NMO_EDIT_OP_REMOVE_NODE, "behavior"));
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_changed_object(
        &report, 44, NMO_EDIT_OP_SET_PARAMETER_VALUE, "parameter"));

    ASSERT_EQ(1u, report.created_object_count);
    ASSERT_EQ(42u, report.created_objects[0].id);
    ASSERT_STR_EQ("behavior", report.created_objects[0].role);
    ASSERT_EQ(1u, report.deleted_object_count);
    ASSERT_EQ(43u, report.deleted_objects[0].id);
    ASSERT_EQ(1u, report.changed_object_count);
    ASSERT_EQ(44u, report.changed_objects[0].id);

    nmo_edit_report_dispose(&report);
    ASSERT_EQ(0u, report.created_object_count);
    ASSERT_EQ(NULL, report.created_objects);
    ASSERT_EQ(NULL, report.deleted_objects);
    ASSERT_EQ(NULL, report.changed_objects);
}

TEST(edit_plan, report_preserves_distinct_impact_roles) {
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));

    ASSERT_EQ(NMO_OK, nmo_edit_report_add_changed_object(
        &report, 44, NMO_EDIT_OP_CONNECT_PARAMETER, "primary"));
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_changed_object(
        &report, 44, NMO_EDIT_OP_CONNECT_PARAMETER, "parameter_edge_target"));
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_changed_object(
        &report, 44, NMO_EDIT_OP_CONNECT_PARAMETER, "parameter_edge_target"));

    ASSERT_EQ(2u, report.changed_object_count);
    ASSERT_EQ(44u, report.changed_objects[0].id);
    ASSERT_STR_EQ("primary", report.changed_objects[0].role);
    ASSERT_EQ(44u, report.changed_objects[1].id);
    ASSERT_STR_EQ("parameter_edge_target", report.changed_objects[1].role);

    nmo_edit_report_dispose(&report);
}

TEST(edit_plan, report_owns_schema_v2_output_path) {
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));

    ASSERT_EQ(NMO_OK, nmo_edit_report_set_output_path(&report, "first.cmo"));
    ASSERT_STR_EQ("first.cmo", report.output_path);
    ASSERT_EQ(NMO_OK, nmo_edit_report_set_output_path(&report, "second.cmo"));
    ASSERT_STR_EQ("second.cmo", report.output_path);
    ASSERT_EQ(NMO_OK, nmo_edit_report_set_output_path(&report, NULL));
    ASSERT_EQ(NULL, report.output_path);

    nmo_edit_report_dispose(&report);
}

TEST(edit_plan, executor_commits_parameter_value_plan) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t param_id = 0;
    nmo_parameter_state_t *state = NULL;
    create_string_parameter(&fixture, "old", &param_id, &state);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(plan, param_id, NULL, "new value", NULL));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_FALSE(report.dry_run);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_OK, report.operations[0].status);
    ASSERT_EQ(1u, report.changed_object_count);
    ASSERT_EQ(param_id, report.changed_objects[0].id);
    ASSERT_EQ(0, memcmp(state->buffer_data.data, "new value", strlen("new value") + 1u));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_report_carries_probe_selector_analysis) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t param_id = 0;
    nmo_parameter_state_t *state = NULL;
    create_string_parameter(&fixture, "old", &param_id, &state);

    nmo_probe_selector_result_t analysis;
    nmo_probe_selector_result_init(&analysis);
    analysis.mode = NMO_PROBE_SELECTOR_MODE_AUTO;
    analysis.status = NMO_PROBE_SELECTOR_STATUS_SELECTED;
    analysis.selected_node_id = 1667u;
    analysis.selected_link_id = 2152u;
    analysis.safe_insertion.selected = true;
    analysis.safe_insertion.selected_node_id = 1667u;
    analysis.safe_insertion.remove_link_id = 2152u;
    ASSERT_EQ(NMO_OK,
              nmo_probe_selector_result_add_candidate(
                  &analysis,
                  &(nmo_probe_selector_candidate_t){
                      .node_id = 1667u,
                      .parent_id = 2172u,
                      .boundary_behavior_id = 2172u,
                      .link_id = 2152u,
                      .confidence = 1.0,
                      .role = NMO_PROBE_CANDIDATE_MESSAGE_SENDER,
                  }));

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(plan, param_id, NULL, "new value", NULL));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_set_probe_selector_analysis(plan, &analysis));

    ASSERT_EQ(NMO_OK,
              nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_TRUE(report.has_probe_selector_analysis);
    ASSERT_EQ(NMO_PROBE_SELECTOR_MODE_AUTO, report.probe_selector_analysis.mode);
    ASSERT_EQ(NMO_PROBE_SELECTOR_STATUS_SELECTED,
              report.probe_selector_analysis.status);
    ASSERT_EQ(1u, report.probe_selector_analysis.candidate_count);
    ASSERT_EQ(1667u, report.probe_selector_analysis.candidates[0].node_id);
    ASSERT_TRUE(report.probe_selector_analysis.safe_insertion.selected);

    nmo_edit_report_dispose(&report);
    nmo_probe_analysis_dispose(&analysis);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_rolls_back_failed_plan) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t param_id = 0;
    nmo_parameter_state_t *state = NULL;
    create_string_parameter(&fixture, "old", &param_id, &state);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(plan, param_id, NULL, "new value", NULL));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(plan, 999999u, NULL, "bad", NULL));

    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_FALSE(report.ok);
    ASSERT_EQ(2u, report.operation_count);
    ASSERT_EQ(NMO_OK, report.operations[0].status);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, report.operations[1].status);
    ASSERT_EQ(0, memcmp(state->buffer_data.data, "old", 4));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_rolls_back_created_handle_chain_failure) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_parameter(
                  plan,
                  root_id,
                  NMO_SCRIPT_EDIT_PARAM_IN,
                  CKPGUID_STRING,
                  "Created Before Failure"));
    nmo_edit_handle_ref_t missing_ref =
        edit_plan_test_handle_ref(0u, "missing-parameter-handle");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan,
                  0u,
                  &missing_ref,
                  "bad",
                  NULL));

    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_FALSE(report.ok);
    ASSERT_EQ(2u, report.operation_count);
    ASSERT_EQ(NMO_OK, report.operations[0].status);
    ASSERT_TRUE(report.operations[0].result_id != 0u);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, report.operations[1].status);
    ASSERT_STR_EQ("handle_not_found", report.operations[1].diagnostic_code);
    ASSERT_TRUE(nmo_object_repository_find_by_id(
                    fixture.repo, report.operations[0].result_id) == NULL);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

/* An output given a destination, then a value that outgrows its buffer, then
 * a step that fails: the rollback frees that buffer once (the destination's
 * undo leaves the value alone). */
TEST(edit_plan, executor_rolls_back_output_destination_and_grown_value) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    const nmo_parameter_write_options_t resize = {
        .resize = true, .manager_entry = nmo_manager_entry_options_default()};
    nmo_edit_handle_ref_t output = edit_plan_test_handle_ref(0u, "parameter");
    nmo_edit_handle_ref_t local = edit_plan_test_handle_ref(2u, "parameter");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(plan, root_id, NMO_SCRIPT_EDIT_PARAM_OUT,
                                                  CKPGUID_STRING, "S"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(plan, 0u, &output, "a", &resize));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(plan, root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                  CKPGUID_STRING, "L"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_connect_parameter_ex(plan, 0u, &output, 0u, &local));
    char grown[4001];
    memset(grown, 'x', sizeof(grown) - 1u);
    grown[sizeof(grown) - 1u] = '\0';
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(plan, 0u, &output, grown, &resize));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(plan, 999999u, NULL, "bad", NULL));

    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_FALSE(report.ok);
    ASSERT_EQ(6u, report.operation_count);
    for (size_t i = 0; i < 5u; ++i) {
        ASSERT_EQ(NMO_OK, report.operations[i].status);
    }

    nmo_object_t *root = nmo_object_repository_find_by_id(fixture.repo, root_id);
    ASSERT_NOT_NULL(root);
    const nmo_behavior_state_t *root_state = (const nmo_behavior_state_t *)nmo_object_get_state(root);
    ASSERT_NOT_NULL(root_state);
    ASSERT_EQ(0u, root_state->out_parameters.count);
    ASSERT_EQ(0u, root_state->local_parameters.count);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

static const nmo_array_t *edit_plan_test_scripts_of(edit_plan_fixture_t *fixture,
                                                    nmo_object_id_t owner_id)
{
    nmo_object_t *owner = nmo_object_repository_find_by_id(fixture->repo, owner_id);
    const nmo_beobject_state_t *state = owner != NULL
        ? (const nmo_beobject_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(
              nmo_context_get_type_registry(fixture->ctx), owner, CKPGUID_BEOBJECT)
        : NULL;
    return state != NULL ? &state->scripts : NULL;
}

/* A graph added to an object with scripts is a script of it; scripts move
 * among their owner's scripts and are removed from them. */
TEST(edit_plan, executor_adds_moves_and_removes_scripts) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t group_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_GROUP, "Owner", &group_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    nmo_edit_handle_ref_t first = edit_plan_test_handle_ref(0u, "node");
    nmo_edit_handle_ref_t second = edit_plan_test_handle_ref(1u, "node");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_graph(plan, group_id, NULL, "First"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_graph(plan, group_id, NULL, "Second"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_move_node(plan, 0u, &second, 0u, &first));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    nmo_object_id_t first_id = report.operations[0].result_id;
    nmo_object_id_t second_id = report.operations[1].result_id;
    ASSERT_TRUE(first_id != 0u && second_id != 0u);

    const nmo_array_t *scripts = edit_plan_test_scripts_of(&fixture, group_id);
    ASSERT_NOT_NULL(scripts);
    ASSERT_EQ(2u, scripts->count);
    ASSERT_EQ(second_id, nmo_beobject_script_array_get_id(scripts, 0));
    ASSERT_EQ(first_id, nmo_beobject_script_array_get_id(scripts, 1));
    nmo_object_t *script = nmo_object_repository_find_by_id(fixture.repo, first_id);
    ASSERT_NOT_NULL(script);
    const nmo_behavior_state_t *state = (const nmo_behavior_state_t *)nmo_object_get_state(script);
    ASSERT_TRUE((state->flags & CKBEHAVIOR_SCRIPT) != 0u);
    ASSERT_EQ((int32_t)NMO_CID_GROUP, state->compatible_class_id);
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    /* a removal that a later failing step rolls back leaves the script */
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_node(plan, group_id, first_id, 0u));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(plan, 999999u, NULL, "bad", NULL));
    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_EQ(2u, scripts->count);
    ASSERT_EQ(first_id, nmo_beobject_script_array_get_id(scripts, 1));
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_node(plan, group_id, first_id, 0u));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_EQ(1u, scripts->count);
    ASSERT_EQ(second_id, nmo_beobject_script_array_get_id(scripts, 0));
    ASSERT_TRUE(nmo_object_repository_find_by_id(fixture.repo, first_id) == NULL);
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    /* a graph without a parent is a script of no object, as a behavior file
       holds one; it is removed without a parent */
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_graph(plan, 0u, NULL, "Free"));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    nmo_object_id_t free_id = report.operations[0].result_id;
    nmo_object_t *free_script = nmo_object_repository_find_by_id(fixture.repo, free_id);
    ASSERT_NOT_NULL(free_script);
    const nmo_behavior_state_t *free_state =
        (const nmo_behavior_state_t *)nmo_object_get_state(free_script);
    ASSERT_TRUE((free_state->flags & CKBEHAVIOR_SCRIPT) != 0u);
    ASSERT_EQ(1u, scripts->count);
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_node(plan, 0u, free_id, 0u));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(nmo_object_repository_find_by_id(fixture.repo, free_id) == NULL);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_dry_run_reports_without_persisting) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t param_id = 0;
    nmo_parameter_state_t *state = NULL;
    create_string_parameter(&fixture, "old", &param_id, &state);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(plan, param_id, NULL, "new value", NULL));
    nmo_edit_executor_options_t options = nmo_edit_executor_options_default();
    options.dry_run = true;

    ASSERT_EQ(NMO_OK,
              nmo_edit_executor_execute(fixture.document, plan, &options, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_TRUE(report.dry_run);
    ASSERT_EQ(1u, report.changed_object_count);
    ASSERT_EQ(0, memcmp(state->buffer_data.data, "old", 4));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_writes_manager_parameter_values) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t param_id = 0;
    nmo_parameter_state_t *state = NULL;
    create_manager_parameter(&fixture, &param_id, &state);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan, param_id, NULL, "12345678-9ABCDEF0:77", NULL));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(NMO_OK, report.operations[0].status);
    ASSERT_TRUE(nmo_guid_equals(
        nmo_guid_parse("12345678-9ABCDEF0"), state->manager_guid));
    ASSERT_EQ(77u, state->manager_value);
    ASSERT_EQ(1u, report.changed_object_count);
    ASSERT_EQ(param_id, report.changed_objects[0].id);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_writes_display_formatted_manager_parameter_values) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t param_id = 0;
    nmo_parameter_state_t *state = NULL;
    create_manager_parameter(&fixture, &param_id, &state);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan, param_id, NULL, "manager{12345678-9ABCDEF0} = 99", NULL));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(nmo_guid_equals(
        nmo_guid_parse("12345678-9ABCDEF0"), state->manager_guid));
    ASSERT_EQ(99u, state->manager_value);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_resizes_typed_parameter_values_when_requested) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t param_id = 0;
    nmo_parameter_state_t *state = NULL;
    create_int_parameter_with_buffer_size(&fixture, 1u, &param_id, &state);

    nmo_parameter_write_options_t options = {
        .resize = true,
    };
    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    int32_t value = 0;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan, param_id, NULL, "123", &options));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_TRUE(state->buffer_data.count >= sizeof(value));
    memcpy(&value, state->buffer_data.data, sizeof(value));
    ASSERT_EQ(123, value);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_rejects_truncated_typed_parameter_values_without_resize) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t param_id = 0;
    nmo_parameter_state_t *state = NULL;
    create_int_parameter_with_buffer_size(&fixture, 1u, &param_id, &state);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan, param_id, NULL, "123", NULL));

    ASSERT_EQ(NMO_ERR_OUT_OF_BOUNDS,
              nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_FALSE(report.ok);
    ASSERT_EQ(1u, state->buffer_data.count);
    ASSERT_EQ(0, ((uint8_t *)state->buffer_data.data)[0]);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_writes_object_reference_display_values) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t target_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR,
                          "Referenced Object", &target_id);

    nmo_object_id_t param_id = 0;
    nmo_parameter_state_t *state = NULL;
    create_object_reference_parameter(&fixture, 0u, &param_id, &state);

    char object_ref[64];
    snprintf(object_ref, sizeof(object_ref), "object:%u", target_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan, param_id, NULL, object_ref, NULL));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(target_id, nmo_parameter_object_id(state));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    char hash_ref[64];
    snprintf(hash_ref, sizeof(hash_ref), "#%u", target_id);
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan, param_id, NULL, hash_ref, NULL));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(target_id, nmo_parameter_object_id(state));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_adds_node_with_created_object_report) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_node(
                  plan,
                  root_id,
                  nmo_guid_parse("055B29FE-662D5CA0"),
                  "Plan 2D Text"));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_OK, report.operations[0].status);
    ASSERT_TRUE(report.operations[0].result_id != 0u);
    ASSERT_TRUE(report.operations[0].handle_count > 1u);
    ASSERT_STR_EQ("node", report.operations[0].handles[0].name);
    ASSERT_EQ(report.operations[0].result_id, report.operations[0].handles[0].id);
    ASSERT_TRUE(report.created_object_count > 1u);
    ASSERT_EQ(report.operations[0].result_id, report.created_objects[0].id);

    const nmo_object_id_t created_node_id = report.operations[0].result_id;
    nmo_object_t *node_obj =
        nmo_object_repository_find_by_id(fixture.repo, created_node_id);
    nmo_behavior_state_t *node_state = node_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(node_obj)
        : NULL;
    ASSERT_NOT_NULL(node_obj);
    ASSERT_NOT_NULL(node_state);
    ASSERT_EQ(NMO_CID_2DENTITY, node_state->compatible_class_id);
    ASSERT_TRUE(nmo_behavior_target_parameter_id(node_state) != 0u);
    {
        bool found_target = false;
        for (size_t i = 0; i < report.created_object_count; ++i) {
            if (report.created_objects[i].id ==
                nmo_behavior_target_parameter_id(node_state)) {
                found_target = true;
            }
        }
        ASSERT_TRUE(found_target);
    }
    {
        bool found_target_handle = false;
        bool found_input_handle = false;
        bool found_output_handle = false;
        for (size_t i = 0; i < report.operations[0].handle_count; ++i) {
            if (strcmp(report.operations[0].handles[i].name, "target") == 0 &&
                report.operations[0].handles[i].id ==
                    nmo_behavior_target_parameter_id(node_state)) {
                found_target_handle = true;
            }
            if (strcmp(report.operations[0].handles[i].name, "input:On") == 0) {
                found_input_handle = true;
            }
            if (strcmp(report.operations[0].handles[i].name, "output:Exit On") == 0) {
                found_output_handle = true;
            }
        }
        ASSERT_TRUE(found_target_handle);
        ASSERT_TRUE(found_input_handle);
        ASSERT_TRUE(found_output_handle);
    }

    const nmo_object_id_t target_parameter_id =
        nmo_behavior_target_parameter_id(node_state);
    const nmo_object_id_t first_input_id =
        node_state->inputs.count > 0u
            ? nmo_behavior_ref_array_get_id(&node_state->inputs, 0)
            : 0u;
    ASSERT_TRUE(first_input_id != 0u);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_remove_node(
                  plan,
                  root_id,
                  created_node_id,
                  0u));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_REMOVE_NODE, report.operations[0].kind);

    bool reported_target_deleted = false;
    bool reported_input_deleted = false;
    for (size_t i = 0; i < report.deleted_object_count; ++i) {
        if (report.deleted_objects[i].id == target_parameter_id) {
            reported_target_deleted = true;
        } else if (report.deleted_objects[i].id == first_input_id) {
            reported_input_deleted = true;
        }
    }
    ASSERT_TRUE(reported_target_deleted);
    ASSERT_TRUE(reported_input_deleted);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_materializes_building_block_defaults) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_node(
                  plan,
                  root_id,
                  nmo_guid_parse("055B29FE-662D5CA0"),
                  "Defaulted 2D Text"));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);

    nmo_object_t *node_obj =
        nmo_object_repository_find_by_id(fixture.repo, report.operations[0].result_id);
    nmo_behavior_state_t *node_state = node_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(node_obj)
        : NULL;
    ASSERT_NOT_NULL(node_state);

    nmo_object_id_t caret_id =
        find_named_parameter_in_ids(fixture.repo, &node_state->in_parameters, "Caret Size");
    nmo_object_t *caret_obj =
        nmo_object_repository_find_by_id(fixture.repo, caret_id);
    nmo_parameterin_state_t *caret_state = caret_obj
        ? (nmo_parameterin_state_t *)nmo_object_get_state(caret_obj)
        : NULL;
    ASSERT_NOT_NULL(caret_state);
    ASSERT_TRUE(nmo_parameterin_source_id(caret_state) != 0u);

    nmo_object_t *source_obj =
        nmo_object_repository_find_by_id(
            fixture.repo, nmo_parameterin_source_id(caret_state));
    nmo_parameter_state_t *source_state = source_obj
        ? nmo_parameter_get_mutable_state(source_obj)
        : NULL;
    ASSERT_NOT_NULL(source_state);
    ASSERT_EQ(CKPARAM_MODE_BUFFER, source_state->mode);
    ASSERT_TRUE(source_state->buffer_data.count >= sizeof(float));

    /* "10" in percent units, as CKPercentageStringFunc reads it: 0.1 */
    float caret_value = 0.0f;
    memcpy(&caret_value, source_state->buffer_data.data, sizeof(caret_value));
    ASSERT_TRUE(fabsf(caret_value - 0.1f) < 0.0001f);

    bool reported_created_source = false;
    for (size_t i = 0; i < report.created_object_count; ++i) {
        if (report.created_objects[i].id ==
            nmo_parameterin_source_id(caret_state)) {
            reported_created_source = true;
        }
    }
    ASSERT_TRUE(reported_created_source);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_materializes_targetable_beobject_target) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_node(
                  plan,
                  root_id,
                  nmo_guid_parse("18655B3F-68291DC3"),
                  "Plan Output To Console"));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);

    nmo_object_t *node_obj =
        nmo_object_repository_find_by_id(fixture.repo, report.operations[0].result_id);
    nmo_behavior_state_t *node_state = node_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(node_obj)
        : NULL;
    ASSERT_NOT_NULL(node_state);
    ASSERT_EQ(NMO_CID_BEOBJECT, node_state->compatible_class_id);
    ASSERT_TRUE((node_state->flags & CKBEHAVIOR_TARGETABLE) != 0u);
    ASSERT_TRUE(nmo_behavior_target_parameter_id(node_state) != 0u);

    nmo_object_t *target_obj =
        nmo_object_repository_find_by_id(
            fixture.repo, nmo_behavior_target_parameter_id(node_state));
    nmo_parameterin_state_t *target_state = target_obj
        ? (nmo_parameterin_state_t *)nmo_object_get_state(target_obj)
        : NULL;
    ASSERT_NOT_NULL(target_state);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_BEOBJECT, target_state->type_guid));

    bool reported_target = false;
    bool handle_target = false;
    for (size_t i = 0; i < report.created_object_count; ++i) {
        if (report.created_objects[i].id ==
            nmo_behavior_target_parameter_id(node_state)) {
            reported_target = true;
        }
    }
    for (size_t i = 0; i < report.operations[0].handle_count; ++i) {
        if (strcmp(report.operations[0].handles[i].name, "target") == 0 &&
            report.operations[0].handles[i].id ==
                nmo_behavior_target_parameter_id(node_state)) {
            handle_target = true;
        }
    }
    ASSERT_TRUE(reported_target);
    ASSERT_TRUE(handle_target);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_materializes_common_building_block_prototypes) {
    static const struct {
        const char *label;
        nmo_guid_t guid;
    } cases[] = {
        {"2D Text", NMO_GUID_INIT(0x055B29FEu, 0x662D5CA0u)},
        {"Output To Console", NMO_GUID_INIT(0x18655B3Fu, 0x68291DC3u)},
        {"Send Message", NMO_GUID_INIT(0xA20E8D5Bu, 0xDF002150u)},
        {"Wait Message", NMO_GUID_INIT(0x4587FFEEu, 0x4587FFDDu)},
        {"Add Row", NMO_GUID_INIT(0x1C7E5DC6u, 0x3F6423C2u)},
        {"Set Cell", NMO_GUID_INIT(0x30ED1C6Du, 0x4A3B7067u)},
        {"Get Cell", NMO_GUID_INIT(0x33B99F51u, 0x07D95C45u)},
        {"Remove Row", NMO_GUID_INIT(0x1FA57136u, 0x14310857u)},
        {"Sort Rows", NMO_GUID_INIT(0x6F623E68u, 0x62BB5A98u)},
        {"Get Current Scene", NMO_GUID_INIT(0x00DC125Fu, 0x592B00A8u)},
        {"Show", NMO_GUID_INIT(0xA85A213Au, 0xEF78D52Au)},
    };

    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); ++c) {
        edit_plan_fixture_t fixture;
        edit_plan_fixture_init(&fixture);

        const nmo_behavior_proto_t *proto = nmo_behavior_registry_find(
            nmo_context_get_bb_registry(fixture.ctx), cases[c].guid);
        ASSERT_NOT_NULL(proto);
        ASSERT_STR_EQ(cases[c].label, proto->name);

        nmo_object_id_t root_id = 0;
        create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
        const char *const messages[] = {"", "Start", "OnClick"};
        install_message_manager_or_fail(
            fixture.document,
            messages,
            (uint32_t)(sizeof(messages) / sizeof(messages[0])));

        nmo_edit_plan_t *plan = NULL;
        nmo_edit_report_t report;
        ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK,
                  nmo_edit_plan_add_node(plan, root_id, cases[c].guid, proto->name));

        ASSERT_EQ(NMO_OK,
                  nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
        ASSERT_TRUE(report.ok);
        ASSERT_EQ(1u, report.operation_count);
        ASSERT_TRUE(report.operations[0].result_id != 0u);
        ASSERT_TRUE(report_contains_object_id(
            report.created_objects,
            report.created_object_count,
            report.operations[0].result_id));

        nmo_object_t *node_obj = nmo_object_repository_find_by_id(
            fixture.repo, report.operations[0].result_id);
        nmo_behavior_state_t *node_state = node_obj
            ? (nmo_behavior_state_t *)nmo_object_get_state(node_obj)
            : NULL;
        ASSERT_NOT_NULL(node_state);
        ASSERT_TRUE((node_state->flags & CKBEHAVIOR_BUILDINGBLOCK) != 0u);
        ASSERT_TRUE((node_state->flags & CKBEHAVIOR_USEFUNCTION) != 0u);
        ASSERT_TRUE(nmo_guid_equals(proto->guid, node_state->block_guid));
        ASSERT_EQ(proto->version != 0u ? proto->version : 65536u,
                  node_state->block_version);
        ASSERT_EQ(proto->compatible_class_id, node_state->compatible_class_id);

        assert_named_ids_match_strings(
            fixture.repo, &node_state->inputs, proto->inputs, proto->input_count);
        assert_named_ids_match_strings(
            fixture.repo, &node_state->outputs, proto->outputs, proto->output_count);
        assert_param_ids_match_proto(
            &fixture,
            &node_state->in_parameters,
            proto->input_params,
            proto->input_param_count,
            NMO_CID_PARAMETERIN,
            false,
            &report);
        assert_param_ids_match_proto(
            &fixture,
            &node_state->out_parameters,
            proto->output_params,
            proto->output_param_count,
            NMO_CID_PARAMETEROUT,
            false,
            &report);

        ASSERT_EQ((size_t)(proto->local_param_count + proto->setting_count),
                  node_state->local_parameters.count);
        nmo_array_t local_ids = {0};
        nmo_array_t setting_ids = {0};
        local_ids = node_state->local_parameters;
        local_ids.count = proto->local_param_count;
        setting_ids = node_state->local_parameters;
        setting_ids.data = (void *)(
            NMO_ARRAY_DATA(nmo_behavior_ref_t, &node_state->local_parameters) +
            proto->local_param_count);
        setting_ids.count = proto->setting_count;
        if (proto->local_param_count > 0u) {
            assert_param_ids_match_proto(
                &fixture,
                &local_ids,
                proto->local_params,
                proto->local_param_count,
                NMO_CID_PARAMETERLOCAL,
                false,
                &report);
        }
        if (proto->setting_count > 0u) {
            assert_param_ids_match_proto(
                &fixture,
                &setting_ids,
                proto->settings,
                proto->setting_count,
                NMO_CID_PARAMETERLOCAL,
                true,
                &report);
        }

        if ((proto->behavior_flags & CKBEHAVIOR_TARGETABLE) != 0u) {
            ASSERT_TRUE(nmo_behavior_target_parameter_id(node_state) != 0u);
            ASSERT_TRUE(report_contains_object_id(
                report.created_objects,
                report.created_object_count,
                nmo_behavior_target_parameter_id(node_state)));
        } else {
            ASSERT_EQ(0u, nmo_behavior_target_parameter_id(node_state));
        }

        nmo_edit_report_dispose(&report);
        nmo_edit_plan_destroy(plan);
        edit_plan_fixture_dispose(&fixture);
    }
}

TEST(edit_plan, executor_matches_authored_2d_text_golden_shape) {
    TEST_REQUIRE_FIXTURE("Ballance/2D Text.nmo");
    nmo_context_t *golden_ctx = nmo_context_create(
        &(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(golden_ctx);
    nmo_document_t *golden_document =
        nmo_document_internal_load(golden_ctx, NMO_TEST_DATA_FILE("Ballance/2D Text.nmo"));
    ASSERT_NOT_NULL(golden_document);
    nmo_object_repository_t *golden_repo =
        nmo_document_internal_repository(golden_document);
    ASSERT_NOT_NULL(golden_repo);

    const nmo_guid_t text_guid = NMO_GUID_INIT(0x055B29FEu, 0x662D5CA0u);
    nmo_behavior_state_t *golden_state =
        find_first_behavior_by_block_guid(golden_repo, text_guid, NULL);
    ASSERT_NOT_NULL(golden_state);

    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_node(
                  plan,
                  root_id,
                  text_guid,
                  "Golden 2D Text"));
    ASSERT_EQ(NMO_OK,
              nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);

    nmo_object_t *actual_obj = nmo_object_repository_find_by_id(
        fixture.repo, report.operations[0].result_id);
    nmo_behavior_state_t *actual_state = actual_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(actual_obj)
        : NULL;
    ASSERT_NOT_NULL(actual_state);

    const uint32_t behavior_flag_mask =
        CKBEHAVIOR_BUILDINGBLOCK | CKBEHAVIOR_USEFUNCTION |
        CKBEHAVIOR_TARGETABLE;
    ASSERT_EQ(golden_state->flags & behavior_flag_mask,
              actual_state->flags & behavior_flag_mask);
    ASSERT_TRUE(nmo_guid_equals(golden_state->block_guid,
                                actual_state->block_guid));
    ASSERT_EQ(golden_state->block_version, actual_state->block_version);
    ASSERT_EQ(golden_state->compatible_class_id,
              actual_state->compatible_class_id);
    ASSERT_EQ(nmo_behavior_target_parameter_id(golden_state) != 0u ? 1u : 0u,
              nmo_behavior_target_parameter_id(actual_state) != 0u ? 1u : 0u);

    assert_named_object_arrays_match(
        golden_repo, &golden_state->inputs,
        fixture.repo, &actual_state->inputs);
    assert_named_object_arrays_match(
        golden_repo, &golden_state->outputs,
        fixture.repo, &actual_state->outputs);
    assert_parameter_shape_arrays_match(
        golden_repo, &golden_state->in_parameters,
        fixture.repo, &actual_state->in_parameters);
    assert_parameter_shape_arrays_match(
        golden_repo, &golden_state->out_parameters,
        fixture.repo, &actual_state->out_parameters);
    assert_parameter_shape_arrays_match(
        golden_repo, &golden_state->local_parameters,
        fixture.repo, &actual_state->local_parameters);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
    nmo_document_internal_close_with_context(golden_ctx, golden_document);
}

TEST(edit_plan, executor_resolves_symbolic_message_default_from_manager_data) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    const char *const messages[] = {"", "Start", "OnClick"};
    install_message_manager_or_fail(
        fixture.document,
        messages,
        (uint32_t)(sizeof(messages) / sizeof(messages[0])));
    uint32_t onclick_value = 0u;
    ASSERT_TRUE(find_message_manager_value(
        fixture.document, "OnClick", &onclick_value));
    ASSERT_TRUE(onclick_value != 0u);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    static const struct {
        const char *guid;
        const char *name;
    } cases[] = {
        {"A20E8D5B-DF002150", "Send Message Probe"},
        {"4587FFEE-4587FFDD", "Wait Message Probe"},
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        nmo_edit_plan_t *plan = NULL;
        nmo_edit_report_t report;
        ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK,
                  nmo_edit_plan_add_node(
                      plan,
                      root_id,
                      nmo_guid_parse(cases[i].guid),
                      cases[i].name));

        ASSERT_EQ(NMO_OK,
                  nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
        ASSERT_TRUE(report.ok);

        nmo_object_repository_t *repo = fixture.repo;
        ASSERT_NOT_NULL(repo);
        nmo_object_t *node_obj =
            nmo_object_repository_find_by_id(repo, report.operations[0].result_id);
        nmo_behavior_state_t *node_state = node_obj
            ? (nmo_behavior_state_t *)nmo_object_get_state(node_obj)
            : NULL;
        ASSERT_NOT_NULL(node_state);
        nmo_object_id_t message_input_id =
            find_named_parameter_in_ids(repo, &node_state->in_parameters, "Message");
        ASSERT_TRUE(message_input_id != 0u);
        nmo_object_t *message_input_obj =
            nmo_object_repository_find_by_id(repo, message_input_id);
        nmo_parameterin_state_t *message_input =
            message_input_obj
                ? (nmo_parameterin_state_t *)nmo_object_get_state(message_input_obj)
                : NULL;
        ASSERT_NOT_NULL(message_input);
        ASSERT_TRUE(nmo_parameterin_source_id(message_input) != 0u);

        nmo_object_t *source_obj =
            nmo_object_repository_find_by_id(
                repo, nmo_parameterin_source_id(message_input));
        nmo_parameter_state_t *source_state = source_obj
            ? nmo_parameter_get_mutable_state(source_obj)
            : NULL;
        ASSERT_NOT_NULL(source_state);
        ASSERT_EQ(CKPARAM_MODE_MANAGER, source_state->mode);
        ASSERT_TRUE(nmo_guid_equals(NMO_MANAGER_GUID_MESSAGE,
                                    source_state->manager_guid));
        ASSERT_EQ(onclick_value, source_state->manager_value);

        nmo_edit_report_dispose(&report);
        nmo_edit_plan_destroy(plan);
    }
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_creates_missing_symbolic_message_default_when_opted_in) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "root", &root_id);

    nmo_edit_plan_t *strict_plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&strict_plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_node(
                  strict_plan,
                  root_id,
                  nmo_guid_parse("A20E8D5B-DF002150"),
                  "Strict Send Message"));

    nmo_edit_report_t strict_report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&strict_report));
    ASSERT_NE(NMO_OK,
              nmo_edit_executor_execute(
                  fixture.document, strict_plan,
                  &(nmo_edit_executor_options_t){0}, &strict_report));
    ASSERT_EQ(0u, strict_report.operations[0].result_id);
    uint32_t missing_value = 0;
    ASSERT_FALSE(find_message_manager_value(
        fixture.document, "OnClick", &missing_value));
    nmo_edit_report_dispose(&strict_report);
    nmo_edit_plan_destroy(strict_plan);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_node_ex(
                  plan,
                  root_id,
                  nmo_guid_parse("A20E8D5B-DF002150"),
                  "Opt In Send Message",
                  &(nmo_add_node_options_t){
                      .manager_entry.policy =
                          NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING,
                  }));

    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK,
              nmo_edit_executor_execute(
                  fixture.document, plan,
                  &(nmo_edit_executor_options_t){0}, &report));

    uint32_t onclick_value = UINT32_MAX;
    ASSERT_TRUE(find_message_manager_value(
        fixture.document, "OnClick", &onclick_value));
    ASSERT_EQ(0u, onclick_value);
    ASSERT_TRUE(report_contains_object_id(
        report.changed_objects,
        report.changed_object_count,
        NMO_EDIT_MANAGER_ENTRY_IMPACT_ID));
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_resolves_parameter_value_from_prior_handle) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_node(
                  plan,
                  root_id,
                  nmo_guid_parse("055B29FE-662D5CA0"),
                  "Probe 2D Text"));
    nmo_edit_handle_ref_t alignment_ref =
        edit_plan_test_handle_ref(0u, "input_param_source:Alignment");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan, 0u, &alignment_ref, "Top-Left", NULL));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(2u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_SET_PARAMETER_VALUE, report.operations[1].kind);
    ASSERT_EQ(NMO_OK, report.operations[1].status);
    ASSERT_TRUE(report.operations[1].result_id != 0u);
    ASSERT_EQ(report.operations[1].result_id, report.changed_objects[1].id);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_materializes_input_source_for_handle_value) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_node(
                  plan,
                  root_id,
                  nmo_guid_parse("055B29FE-662D5CA0"),
                  "Probe 2D Text"));
    nmo_edit_handle_ref_t text_ref =
        edit_plan_test_handle_ref(0u, "input_param:Text");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan, 0u, &text_ref, "loading trace", NULL));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(NMO_OK, report.operations[1].status);
    ASSERT_TRUE(report.operations[1].result_id != 0u);
    bool reported_created_source = false;
    for (size_t i = 0; i < report.created_object_count; ++i) {
        if (report.created_objects[i].id == report.operations[1].result_id) {
            reported_created_source = true;
        }
    }
    ASSERT_TRUE(reported_created_source);

    nmo_object_t *node_obj =
        nmo_object_repository_find_by_id(fixture.repo, report.operations[0].result_id);
    nmo_behavior_state_t *node_state = node_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(node_obj)
        : NULL;
    ASSERT_NOT_NULL(node_state);
    nmo_object_id_t text_in_id =
        find_named_parameter_in_ids(fixture.repo, &node_state->in_parameters, "Text");
    nmo_object_t *text_in_obj =
        nmo_object_repository_find_by_id(fixture.repo, text_in_id);
    nmo_parameterin_state_t *text_in_state = text_in_obj
        ? (nmo_parameterin_state_t *)nmo_object_get_state(text_in_obj)
        : NULL;
    ASSERT_NOT_NULL(text_in_state);
    ASSERT_EQ(report.operations[1].result_id,
              nmo_parameterin_source_id(text_in_state));

    nmo_object_t *source_obj =
        nmo_object_repository_find_by_id(
            fixture.repo, nmo_parameterin_source_id(text_in_state));
    nmo_parameter_state_t *source_state = source_obj
        ? nmo_parameter_get_mutable_state(source_obj)
        : NULL;
    ASSERT_NOT_NULL(source_state);
    ASSERT_EQ(CKPARAM_MODE_BUFFER, source_state->mode);
    ASSERT_TRUE(source_state->buffer_data.count >= strlen("loading trace") + 1u);
    ASSERT_EQ(0, memcmp(source_state->buffer_data.data,
                        "loading trace",
                        strlen("loading trace") + 1u));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_materializes_input_source_for_handle_bytes) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    static const uint8_t trace_bytes[] = {
        'r', 'a', 'w', ' ', 't', 'r', 'a', 'c', 'e', '\0',
    };
    const nmo_parameter_write_options_t options = {
        .resize = true,
    };
    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_node(
                  plan,
                  root_id,
                  nmo_guid_parse("055B29FE-662D5CA0"),
                  "Probe 2D Text"));
    nmo_edit_handle_ref_t text_ref =
        edit_plan_test_handle_ref(0u, "input_param:Text");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_bytes(
                  plan,
                  0u,
                  &text_ref,
                  trace_bytes,
                  sizeof(trace_bytes),
                  &options));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(NMO_OK, report.operations[1].status);
    ASSERT_TRUE(report.operations[1].result_id != 0u);

    nmo_object_t *node_obj =
        nmo_object_repository_find_by_id(fixture.repo, report.operations[0].result_id);
    nmo_behavior_state_t *node_state = node_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(node_obj)
        : NULL;
    ASSERT_NOT_NULL(node_state);
    nmo_object_id_t text_in_id =
        find_named_parameter_in_ids(fixture.repo, &node_state->in_parameters, "Text");
    nmo_object_t *text_in_obj =
        nmo_object_repository_find_by_id(fixture.repo, text_in_id);
    nmo_parameterin_state_t *text_in_state = text_in_obj
        ? (nmo_parameterin_state_t *)nmo_object_get_state(text_in_obj)
        : NULL;
    ASSERT_NOT_NULL(text_in_state);
    ASSERT_EQ(report.operations[1].result_id,
              nmo_parameterin_source_id(text_in_state));

    nmo_object_t *source_obj =
        nmo_object_repository_find_by_id(
            fixture.repo, nmo_parameterin_source_id(text_in_state));
    nmo_parameter_state_t *source_state = source_obj
        ? nmo_parameter_get_mutable_state(source_obj)
        : NULL;
    ASSERT_NOT_NULL(source_state);
    ASSERT_EQ(CKPARAM_MODE_BUFFER, source_state->mode);
    ASSERT_TRUE(source_state->buffer_data.count >= sizeof(trace_bytes));
    ASSERT_EQ(0,
              memcmp(source_state->buffer_data.data,
                     trace_bytes,
                     sizeof(trace_bytes)));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_connects_parameter_to_prior_node_handle) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t owner_id = 0;
    nmo_object_id_t root_id = 0;
    nmo_object_id_t source_parameter_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_3DENTITY, "Owner", &owner_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
    nmo_object_t *owner_obj =
        nmo_object_repository_find_by_id(fixture.repo, owner_id);
    nmo_object_t *root_obj =
        nmo_object_repository_find_by_id(fixture.repo, root_id);
    nmo_beobject_state_t *owner_state = owner_obj
        ? (nmo_beobject_state_t *)nmo_object_get_state(owner_obj)
        : NULL;
    nmo_behavior_state_t *root_state = root_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(root_obj)
        : NULL;
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(root_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &owner_state->scripts, root_id));
    root_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(root_state, owner_id);

    nmo_script_edit_tx_t *seed_tx = NULL;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed source", &seed_tx));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx,
                  root_id,
                  NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_STRING,
                  "Trace Source",
                  &source_parameter_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_node(
                  plan,
                  root_id,
                  nmo_guid_parse("18655B3F-68291DC3"),
                  "Parameter Logger"));
    nmo_edit_handle_ref_t target_ref =
        edit_plan_test_handle_ref(0u, "input_param:String");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_connect_parameter(
                  plan, source_parameter_id, 0u, &target_ref));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(2u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_CONNECT_PARAMETER, report.operations[1].kind);
    ASSERT_EQ(NMO_OK, report.operations[1].status);
    ASSERT_TRUE(report.operations[1].result_id != 0u);

    nmo_object_t *target_obj =
        nmo_object_repository_find_by_id(fixture.repo, report.operations[1].result_id);
    nmo_parameterin_state_t *target_state = target_obj
        ? (nmo_parameterin_state_t *)nmo_object_get_state(target_obj)
        : NULL;
    ASSERT_NOT_NULL(target_state);
    ASSERT_EQ(source_parameter_id,
              nmo_parameterin_source_id(target_state));

    bool reported_source_endpoint = false;
    for (size_t i = 0; i < report.changed_object_count; ++i) {
        if (report.changed_objects[i].id == source_parameter_id &&
            report.changed_objects[i].role != NULL &&
            strcmp(report.changed_objects[i].role, "parameter_edge_source") == 0) {
            reported_source_endpoint = true;
        }
    }
    ASSERT_TRUE(reported_source_endpoint);

    const nmo_object_id_t target_parameter_id = report.operations[1].result_id;

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_disconnect_parameter(
                  plan,
                  target_parameter_id));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_DISCONNECT_PARAMETER, report.operations[0].kind);
    reported_source_endpoint = false;
    for (size_t i = 0; i < report.changed_object_count; ++i) {
        if (report.changed_objects[i].id == source_parameter_id &&
            report.changed_objects[i].role != NULL &&
            strcmp(report.changed_objects[i].role, "parameter_edge_source") == 0) {
            reported_source_endpoint = true;
        }
    }
    ASSERT_TRUE(reported_source_endpoint);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

static nmo_object_id_t edit_plan_test_report_handle(
    const nmo_edit_report_t *report,
    size_t operation_index,
    const char *name)
{
    const nmo_edit_operation_result_t *op = &report->operations[operation_index];
    for (size_t i = 0; i < op->handle_count; ++i) {
        if (strcmp(op->handles[i].name, name) == 0) {
            return op->handles[i].id;
        }
    }
    return 0u;
}

TEST(edit_plan, executor_wires_graph_through_handles_only) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t owner_id = 0;
    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_3DENTITY, "Owner", &owner_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
    nmo_beobject_state_t *owner_state = (nmo_beobject_state_t *)nmo_object_get_state(
        nmo_object_repository_find_by_id(fixture.repo, owner_id));
    nmo_behavior_state_t *root_state = (nmo_behavior_state_t *)nmo_object_get_state(
        nmo_object_repository_find_by_id(fixture.repo, root_id));
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(root_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(&owner_state->scripts, root_id));
    root_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(root_state, owner_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    /* 0: an Activate Script; 1: an output added to it, named by its handle */
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_node(
        plan, root_id, nmo_guid_parse("4C7E7BC3-0B693155"), "Start"));
    nmo_edit_handle_ref_t node_ref = edit_plan_test_handle_ref(0u, "node");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter_ex(
        plan, 0u, &node_ref, NMO_SCRIPT_EDIT_PARAM_OUT, CKPGUID_STRING, "Added Out"));
    /* 2, 3: a name and a Script local; 4: Get Object By Name on the name,
     * giving a Script (the local picks the signature) */
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(
        plan, root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_STRING, "Name"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(
        plan, root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_SCRIPT, "Result"));
    nmo_edit_handle_ref_t name_ref = edit_plan_test_handle_ref(2u, "parameter");
    nmo_edit_handle_ref_t result_ref = edit_plan_test_handle_ref(3u, "parameter");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_operation(
        plan, root_id, nmo_guid_parse("599203F6-23B06096"), 0u, &name_ref, 0u, NULL, 0u,
        &result_ref));
    /* 5: the Activate Script's Script reads the operation's output */
    nmo_edit_handle_ref_t out_ref = edit_plan_test_handle_ref(4u, "out");
    nmo_edit_handle_ref_t script_ref = edit_plan_test_handle_ref(0u, "input_param:Script");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_connect_parameter_ex(
        plan, 0u, &out_ref, 0u, &script_ref));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(6u, report.operation_count);

    nmo_object_id_t node_id = report.operations[0].result_id;
    nmo_behavior_state_t *node_state = (nmo_behavior_state_t *)nmo_object_get_state(
        nmo_object_repository_find_by_id(fixture.repo, node_id));
    ASSERT_NOT_NULL(node_state);
    ASSERT_TRUE(nmo_behavior_ref_array_find(
        &node_state->out_parameters, report.operations[1].result_id, NULL));

    nmo_object_id_t pout_id = edit_plan_test_report_handle(&report, 4u, "out");
    nmo_object_id_t pin_id = edit_plan_test_report_handle(&report, 0u, "input_param:Script");
    ASSERT_TRUE(pout_id != 0u);
    ASSERT_TRUE(edit_plan_test_report_handle(&report, 4u, "in1") != 0u);
    nmo_parameterin_state_t *pin_state = (nmo_parameterin_state_t *)nmo_object_get_state(
        nmo_object_repository_find_by_id(fixture.repo, pin_id));
    ASSERT_NOT_NULL(pin_state);
    ASSERT_EQ(pout_id, nmo_parameterin_source_id(pin_state));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_resolves_behavior_link_io_handles) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t owner_id = 0;
    nmo_object_id_t root_id = 0;
    nmo_object_id_t child_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_3DENTITY, "Owner", &owner_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Child", &child_id);
    nmo_object_t *owner_obj =
        nmo_object_repository_find_by_id(fixture.repo, owner_id);
    nmo_object_t *root_obj =
        nmo_object_repository_find_by_id(fixture.repo, root_id);
    nmo_object_t *child_obj =
        nmo_object_repository_find_by_id(fixture.repo, child_id);
    nmo_beobject_state_t *owner_state = owner_obj
        ? (nmo_beobject_state_t *)nmo_object_get_state(owner_obj)
        : NULL;
    nmo_behavior_state_t *root_state = root_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(root_obj)
        : NULL;
    nmo_behavior_state_t *child_state = child_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(child_obj)
        : NULL;
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(root_state);
    ASSERT_NOT_NULL(child_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &owner_state->scripts, root_id));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_state->sub_behaviors, child_id, NULL));
    root_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(root_state, owner_id);
    nmo_behavior_set_owner_id(child_state, root_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_io(
                  plan,
                  root_id,
                  NMO_SCRIPT_EDIT_IO_INPUT,
                  "Enter"));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_io(
                  plan,
                  child_id,
                  NMO_SCRIPT_EDIT_IO_INPUT,
                  "Child In"));
    nmo_edit_handle_ref_t from_ref = edit_plan_test_handle_ref(0u, "io");
    nmo_edit_handle_ref_t to_ref = edit_plan_test_handle_ref(1u, "io");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_behavior_link(
                  plan,
                  root_id,
                  0u,
                  &from_ref,
                  0u,
                  &to_ref,
                  0u));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(3u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_ADD_BEHAVIOR_LINK, report.operations[2].kind);
    ASSERT_EQ(NMO_OK, report.operations[2].status);
    ASSERT_TRUE(report.operations[2].result_id != 0u);

    bool reported_created_link = false;
    bool reported_from_endpoint = false;
    bool reported_to_endpoint = false;
    for (size_t i = 0; i < report.created_object_count; ++i) {
        if (report.created_objects[i].id == report.operations[2].result_id) {
            reported_created_link = true;
        }
    }
    for (size_t i = 0; i < report.changed_object_count; ++i) {
        if (report.changed_objects[i].role == NULL ||
            strcmp(report.changed_objects[i].role, "control_link_endpoint") != 0) {
            continue;
        }
        if (report.changed_objects[i].id == report.operations[0].result_id) {
            reported_from_endpoint = true;
        } else if (report.changed_objects[i].id == report.operations[1].result_id) {
            reported_to_endpoint = true;
        }
    }
    ASSERT_TRUE(reported_created_link);
    ASSERT_TRUE(reported_from_endpoint);
    ASSERT_TRUE(reported_to_endpoint);

    const nmo_object_id_t link_id = report.operations[2].result_id;
    const nmo_object_id_t from_io_id = report.operations[0].result_id;
    const nmo_object_id_t to_io_id = report.operations[1].result_id;

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_rewire_behavior_link(
                  plan,
                  link_id,
                  from_io_id,
                  to_io_id));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_REWIRE_BEHAVIOR_LINK, report.operations[0].kind);
    reported_from_endpoint = false;
    reported_to_endpoint = false;
    for (size_t i = 0; i < report.changed_object_count; ++i) {
        if (report.changed_objects[i].role == NULL ||
            strcmp(report.changed_objects[i].role, "control_link_endpoint") != 0) {
            continue;
        }
        if (report.changed_objects[i].id == from_io_id) {
            reported_from_endpoint = true;
        } else if (report.changed_objects[i].id == to_io_id) {
            reported_to_endpoint = true;
        }
    }
    ASSERT_TRUE(reported_from_endpoint);
    ASSERT_TRUE(reported_to_endpoint);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_remove_behavior_link(
                  plan,
                  root_id,
                  link_id));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_REMOVE_BEHAVIOR_LINK, report.operations[0].kind);
    reported_from_endpoint = false;
    reported_to_endpoint = false;
    for (size_t i = 0; i < report.changed_object_count; ++i) {
        if (report.changed_objects[i].role == NULL ||
            strcmp(report.changed_objects[i].role, "control_link_endpoint") != 0) {
            continue;
        }
        if (report.changed_objects[i].id == from_io_id) {
            reported_from_endpoint = true;
        } else if (report.changed_objects[i].id == to_io_id) {
            reported_to_endpoint = true;
        }
    }
    ASSERT_TRUE(reported_from_endpoint);
    ASSERT_TRUE(reported_to_endpoint);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_behavior_link(
                  plan,
                  root_id,
                  from_io_id,
                  NULL,
                  to_io_id,
                  NULL,
                  0u));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    const nmo_object_id_t detach_link_id = report.operations[0].result_id;

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_remove_io(
                  plan,
                  from_io_id,
                  true));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_REMOVE_IO, report.operations[0].kind);
    bool reported_detached_link = false;
    for (size_t i = 0; i < report.deleted_object_count; ++i) {
        if (report.deleted_objects[i].id == detach_link_id &&
            report.deleted_objects[i].role != NULL &&
            strcmp(report.deleted_objects[i].role, "detached_control_link") == 0) {
            reported_detached_link = true;
        }
    }
    ASSERT_TRUE(reported_detached_link);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_remove_node_detached_link_impact) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t owner_id = 0;
    nmo_object_id_t root_id = 0;
    nmo_object_id_t child_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_3DENTITY, "Owner", &owner_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Child", &child_id);
    nmo_object_t *owner_obj =
        nmo_object_repository_find_by_id(fixture.repo, owner_id);
    nmo_object_t *root_obj =
        nmo_object_repository_find_by_id(fixture.repo, root_id);
    nmo_object_t *child_obj =
        nmo_object_repository_find_by_id(fixture.repo, child_id);
    nmo_beobject_state_t *owner_state = owner_obj
        ? (nmo_beobject_state_t *)nmo_object_get_state(owner_obj)
        : NULL;
    nmo_behavior_state_t *root_state = root_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(root_obj)
        : NULL;
    nmo_behavior_state_t *child_state = child_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(child_obj)
        : NULL;
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(root_state);
    ASSERT_NOT_NULL(child_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &owner_state->scripts, root_id));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_state->sub_behaviors, child_id, NULL));
    root_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(root_state, owner_id);
    nmo_behavior_set_owner_id(child_state, root_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_io(
                  plan,
                  root_id,
                  NMO_SCRIPT_EDIT_IO_INPUT,
                  "Enter"));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_io(
                  plan,
                  child_id,
                  NMO_SCRIPT_EDIT_IO_INPUT,
                  "Child In"));
    nmo_edit_handle_ref_t from_ref = edit_plan_test_handle_ref(0u, "io");
    nmo_edit_handle_ref_t to_ref = edit_plan_test_handle_ref(1u, "io");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_behavior_link(
                  plan,
                  root_id,
                  0u,
                  &from_ref,
                  0u,
                  &to_ref,
                  0u));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(3u, report.operation_count);
    const nmo_object_id_t linked_child_io_id = report.operations[1].result_id;
    const nmo_object_id_t link_id = report.operations[2].result_id;

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_remove_node(
                  plan,
                  root_id,
                  child_id,
                  0u));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_REMOVE_NODE, report.operations[0].kind);

    bool reported_detached_link = false;
    bool reported_child_io = false;
    for (size_t i = 0; i < report.deleted_object_count; ++i) {
        if (report.deleted_objects[i].id == link_id &&
            report.deleted_objects[i].role != NULL &&
            strcmp(report.deleted_objects[i].role, "detached_control_link") == 0) {
            reported_detached_link = true;
        } else if (report.deleted_objects[i].id == linked_child_io_id) {
            reported_child_io = true;
        }
    }
    ASSERT_TRUE(reported_detached_link);
    ASSERT_TRUE(reported_child_io);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_remove_node_parameter_edge_impact) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t owner_id = 0;
    nmo_object_id_t root_id = 0;
    nmo_object_id_t child_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_3DENTITY, "Owner", &owner_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Child", &child_id);
    nmo_object_t *owner_obj =
        nmo_object_repository_find_by_id(fixture.repo, owner_id);
    nmo_object_t *root_obj =
        nmo_object_repository_find_by_id(fixture.repo, root_id);
    nmo_object_t *child_obj =
        nmo_object_repository_find_by_id(fixture.repo, child_id);
    nmo_beobject_state_t *owner_state = owner_obj
        ? (nmo_beobject_state_t *)nmo_object_get_state(owner_obj)
        : NULL;
    nmo_behavior_state_t *root_state = root_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(root_obj)
        : NULL;
    nmo_behavior_state_t *child_state = child_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(child_obj)
        : NULL;
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(root_state);
    ASSERT_NOT_NULL(child_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &owner_state->scripts, root_id));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_state->sub_behaviors, child_id, NULL));
    root_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(root_state, owner_id);
    nmo_behavior_set_owner_id(child_state, root_id);

    nmo_script_edit_tx_t *seed_tx = NULL;
    nmo_object_id_t source_id = 0;
    nmo_object_id_t target_id = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed param edge", &seed_tx));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT, "Source", &source_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, child_id, NMO_SCRIPT_EDIT_PARAM_IN,
                  CKPGUID_INT, "Target", &target_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_connect_parameter(seed_tx, source_id, target_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_remove_node(
                  plan,
                  root_id,
                  child_id,
                  0u));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_REMOVE_NODE, report.operations[0].kind);

    bool reported_source = false;
    bool reported_target_deleted = false;
    for (size_t i = 0; i < report.changed_object_count; ++i) {
        if (report.changed_objects[i].id == source_id &&
            report.changed_objects[i].role != NULL &&
            strcmp(report.changed_objects[i].role, "parameter_edge_source") == 0) {
            reported_source = true;
        }
    }
    for (size_t i = 0; i < report.deleted_object_count; ++i) {
        if (report.deleted_objects[i].id == target_id) {
            reported_target_deleted = true;
        }
    }
    ASSERT_TRUE(reported_source);
    ASSERT_TRUE(reported_target_deleted);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_detaches_removed_node_parameter_edges) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t owner_id = 0;
    nmo_object_id_t root_id = 0;
    nmo_object_id_t child_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_3DENTITY, "Owner", &owner_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Child", &child_id);
    nmo_object_t *owner_obj =
        nmo_object_repository_find_by_id(fixture.repo, owner_id);
    nmo_object_t *root_obj =
        nmo_object_repository_find_by_id(fixture.repo, root_id);
    nmo_object_t *child_obj =
        nmo_object_repository_find_by_id(fixture.repo, child_id);
    nmo_beobject_state_t *owner_state = owner_obj
        ? (nmo_beobject_state_t *)nmo_object_get_state(owner_obj)
        : NULL;
    nmo_behavior_state_t *root_state = root_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(root_obj)
        : NULL;
    nmo_behavior_state_t *child_state = child_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(child_obj)
        : NULL;
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(root_state);
    ASSERT_NOT_NULL(child_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &owner_state->scripts, root_id));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_state->sub_behaviors, child_id, NULL));
    root_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(root_state, owner_id);
    nmo_behavior_set_owner_id(child_state, root_id);

    nmo_script_edit_tx_t *seed_tx = NULL;
    nmo_object_id_t source_id = 0;
    nmo_object_id_t target_id = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed param edge", &seed_tx));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, root_id, NMO_SCRIPT_EDIT_PARAM_OUT,
                  CKPGUID_INT, "Source", &source_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, child_id, NMO_SCRIPT_EDIT_PARAM_IN,
                  CKPGUID_INT, "Target", &target_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_connect_parameter(seed_tx, source_id, target_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));
    nmo_object_t *source_obj =
        nmo_object_repository_find_by_id(fixture.repo, source_id);
    nmo_parameterout_state_t *source_state = source_obj
        ? (nmo_parameterout_state_t *)nmo_object_get_state(source_obj)
        : NULL;
    ASSERT_NOT_NULL(source_state);
    ASSERT_EQ(0u, source_state->destination_count);
    ASSERT_NULL(source_state->destination_ids);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_remove_node(
                  plan,
                  root_id,
                  child_id,
                  0u));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);

    source_obj = nmo_object_repository_find_by_id(fixture.repo, source_id);
    source_state = source_obj
        ? (nmo_parameterout_state_t *)nmo_object_get_state(source_obj)
        : NULL;
    ASSERT_NOT_NULL(source_state);
    ASSERT_EQ(0u, source_state->destination_count);
    ASSERT_NULL(source_state->destination_ids);
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, target_id));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_nested_removed_node_impact) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t owner_id = 0;
    nmo_object_id_t root_id = 0;
    nmo_object_id_t child_id = 0;
    nmo_object_id_t grandchild_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_3DENTITY, "Owner", &owner_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Child", &child_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Grandchild", &grandchild_id);
    nmo_object_t *owner_obj =
        nmo_object_repository_find_by_id(fixture.repo, owner_id);
    nmo_object_t *root_obj =
        nmo_object_repository_find_by_id(fixture.repo, root_id);
    nmo_object_t *child_obj =
        nmo_object_repository_find_by_id(fixture.repo, child_id);
    nmo_object_t *grandchild_obj =
        nmo_object_repository_find_by_id(fixture.repo, grandchild_id);
    nmo_beobject_state_t *owner_state = owner_obj
        ? (nmo_beobject_state_t *)nmo_object_get_state(owner_obj)
        : NULL;
    nmo_behavior_state_t *root_state = root_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(root_obj)
        : NULL;
    nmo_behavior_state_t *child_state = child_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(child_obj)
        : NULL;
    nmo_behavior_state_t *grandchild_state = grandchild_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(grandchild_obj)
        : NULL;
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(root_state);
    ASSERT_NOT_NULL(child_state);
    ASSERT_NOT_NULL(grandchild_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &owner_state->scripts, root_id));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_state->sub_behaviors, child_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&child_state->sub_behaviors, grandchild_id, NULL));
    root_state->flags |= 0x00000002u;
    child_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(root_state, owner_id);
    nmo_behavior_set_owner_id(child_state, root_id);
    nmo_behavior_set_owner_id(grandchild_state, child_id);

    nmo_script_edit_tx_t *seed_tx = NULL;
    nmo_object_id_t grandchild_param_id = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed nested param", &seed_tx));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, grandchild_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT, "Nested", &grandchild_param_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_remove_node(
                  plan,
                  root_id,
                  child_id,
                  0u));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);

    bool reported_grandchild = false;
    bool reported_grandchild_param = false;
    for (size_t i = 0; i < report.deleted_object_count; ++i) {
        if (report.deleted_objects[i].id == grandchild_id) {
            reported_grandchild = true;
        }
        if (report.deleted_objects[i].id == grandchild_param_id) {
            reported_grandchild_param = true;
        }
    }
    ASSERT_TRUE(reported_grandchild);
    ASSERT_TRUE(reported_grandchild_param);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_nested_removed_node_parameter_impact) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t owner_id = 0;
    nmo_object_id_t root_id = 0;
    nmo_object_id_t child_id = 0;
    nmo_object_id_t grandchild_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_3DENTITY, "Owner", &owner_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Child", &child_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Grandchild", &grandchild_id);
    nmo_object_t *owner_obj =
        nmo_object_repository_find_by_id(fixture.repo, owner_id);
    nmo_object_t *root_obj =
        nmo_object_repository_find_by_id(fixture.repo, root_id);
    nmo_object_t *child_obj =
        nmo_object_repository_find_by_id(fixture.repo, child_id);
    nmo_object_t *grandchild_obj =
        nmo_object_repository_find_by_id(fixture.repo, grandchild_id);
    nmo_beobject_state_t *owner_state = owner_obj
        ? (nmo_beobject_state_t *)nmo_object_get_state(owner_obj)
        : NULL;
    nmo_behavior_state_t *root_state = root_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(root_obj)
        : NULL;
    nmo_behavior_state_t *child_state = child_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(child_obj)
        : NULL;
    nmo_behavior_state_t *grandchild_state = grandchild_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(grandchild_obj)
        : NULL;
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(root_state);
    ASSERT_NOT_NULL(child_state);
    ASSERT_NOT_NULL(grandchild_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &owner_state->scripts, root_id));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_state->sub_behaviors, child_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&child_state->sub_behaviors, grandchild_id, NULL));
    root_state->flags |= 0x00000002u;
    child_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(root_state, owner_id);
    nmo_behavior_set_owner_id(child_state, root_id);
    nmo_behavior_set_owner_id(grandchild_state, child_id);

    nmo_script_edit_tx_t *seed_tx = NULL;
    nmo_object_id_t source_id = 0;
    nmo_object_id_t target_id = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed nested edge", &seed_tx));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, child_id, NMO_SCRIPT_EDIT_PARAM_OUT,
                  CKPGUID_INT, "Source", &source_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, grandchild_id, NMO_SCRIPT_EDIT_PARAM_IN,
                  CKPGUID_INT, "Target", &target_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_connect_parameter(seed_tx, source_id, target_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_remove_node(
                  plan,
                  root_id,
                  child_id,
                  0u));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);

    bool reported_target = false;
    for (size_t i = 0; i < report.changed_object_count; ++i) {
        if (report.changed_objects[i].id == target_id &&
            report.changed_objects[i].role != NULL &&
            strcmp(report.changed_objects[i].role, "parameter_edge_target") == 0) {
            reported_target = true;
        }
    }
    ASSERT_TRUE(reported_target);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_removed_node_operation_impact) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t owner_id = 0;
    nmo_object_id_t root_id = 0;
    nmo_object_id_t child_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_3DENTITY, "Owner", &owner_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Child", &child_id);
    nmo_object_t *owner_obj =
        nmo_object_repository_find_by_id(fixture.repo, owner_id);
    nmo_object_t *root_obj =
        nmo_object_repository_find_by_id(fixture.repo, root_id);
    nmo_object_t *child_obj =
        nmo_object_repository_find_by_id(fixture.repo, child_id);
    nmo_beobject_state_t *owner_state = owner_obj
        ? (nmo_beobject_state_t *)nmo_object_get_state(owner_obj)
        : NULL;
    nmo_behavior_state_t *root_state = root_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(root_obj)
        : NULL;
    nmo_behavior_state_t *child_state = child_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(child_obj)
        : NULL;
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(root_state);
    ASSERT_NOT_NULL(child_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &owner_state->scripts, root_id));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_state->sub_behaviors, child_id, NULL));
    root_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(root_state, owner_id);
    nmo_behavior_set_owner_id(child_state, root_id);

    nmo_script_edit_tx_t *seed_tx = NULL;
    nmo_object_id_t in1_id = 0;
    nmo_object_id_t in2_id = 0;
    nmo_object_id_t out_id = 0;
    nmo_object_id_t operation_id = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed child op", &seed_tx));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, child_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT, "A", &in1_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, child_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT, "B", &in2_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, child_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT, "Out", &out_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_operation(
                  seed_tx,
                  child_id,
                  nmo_guid_parse("33CC6B49-3589282B"),
                  in1_id,
                  in2_id,
                  out_id,
                  &operation_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    nmo_object_t *operation_object =
        nmo_object_repository_find_by_id(fixture.repo, operation_id);
    nmo_parameteroperation_state_t *operation_state = operation_object
        ? (nmo_parameteroperation_state_t *)nmo_object_get_state(operation_object)
        : NULL;
    ASSERT_NOT_NULL(operation_state);
    const nmo_object_id_t in1_slot_id =
        nmo_parameteroperation_in1_id(operation_state);
    const nmo_object_id_t in2_slot_id =
        nmo_parameteroperation_in2_id(operation_state);
    const nmo_object_id_t out_slot_id =
        nmo_parameteroperation_out_id(operation_state);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_remove_node(
                  plan,
                  root_id,
                  child_id,
                  0u));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, operation_id));
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, in1_slot_id));
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, in2_slot_id));
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, out_slot_id));

    bool reported_operation = false;
    bool reported_in1_slot = false;
    bool reported_in2_slot = false;
    bool reported_out_slot = false;
    for (size_t i = 0; i < report.deleted_object_count; ++i) {
        if (report.deleted_objects[i].id == operation_id &&
            report.deleted_objects[i].role != NULL &&
            strcmp(report.deleted_objects[i].role, "owned_operation") == 0) {
            reported_operation = true;
        } else if (report.deleted_objects[i].role != NULL &&
                   strcmp(report.deleted_objects[i].role, "operation_slot") == 0) {
            if (report.deleted_objects[i].id == in1_slot_id) {
                reported_in1_slot = true;
            } else if (report.deleted_objects[i].id == in2_slot_id) {
                reported_in2_slot = true;
            } else if (report.deleted_objects[i].id == out_slot_id) {
                reported_out_slot = true;
            }
        }
    }
    ASSERT_TRUE(reported_operation);
    ASSERT_TRUE(reported_in1_slot);
    ASSERT_TRUE(reported_in2_slot);
    ASSERT_TRUE(reported_out_slot);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_removed_node_control_link_impact) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t owner_id = 0;
    nmo_object_id_t root_id = 0;
    nmo_object_id_t child_id = 0;
    nmo_object_id_t grandchild_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_3DENTITY, "Owner", &owner_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Child", &child_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Grandchild", &grandchild_id);
    nmo_object_t *owner_obj =
        nmo_object_repository_find_by_id(fixture.repo, owner_id);
    nmo_object_t *root_obj =
        nmo_object_repository_find_by_id(fixture.repo, root_id);
    nmo_object_t *child_obj =
        nmo_object_repository_find_by_id(fixture.repo, child_id);
    nmo_object_t *grandchild_obj =
        nmo_object_repository_find_by_id(fixture.repo, grandchild_id);
    nmo_beobject_state_t *owner_state = owner_obj
        ? (nmo_beobject_state_t *)nmo_object_get_state(owner_obj)
        : NULL;
    nmo_behavior_state_t *root_state = root_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(root_obj)
        : NULL;
    nmo_behavior_state_t *child_state = child_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(child_obj)
        : NULL;
    nmo_behavior_state_t *grandchild_state = grandchild_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(grandchild_obj)
        : NULL;
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(root_state);
    ASSERT_NOT_NULL(child_state);
    ASSERT_NOT_NULL(grandchild_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &owner_state->scripts, root_id));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_state->sub_behaviors, child_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&child_state->sub_behaviors, grandchild_id, NULL));
    root_state->flags |= 0x00000002u;
    child_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(root_state, owner_id);
    nmo_behavior_set_owner_id(child_state, root_id);
    nmo_behavior_set_owner_id(grandchild_state, child_id);

    nmo_script_edit_tx_t *seed_tx = NULL;
    nmo_object_id_t out_io_id = 0;
    nmo_object_id_t in_io_id = 0;
    nmo_object_id_t link_id = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed nested link", &seed_tx));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_io(
                  seed_tx, grandchild_id, NMO_SCRIPT_EDIT_IO_OUTPUT, "Out", &out_io_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_io(
                  seed_tx, grandchild_id, NMO_SCRIPT_EDIT_IO_INPUT, "In", &in_io_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_behavior_link(
                  seed_tx, child_id, out_io_id, in_io_id, 0u, &link_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_remove_node(
                  plan,
                  root_id,
                  child_id,
                  0u));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, link_id));

    bool reported_link = false;
    for (size_t i = 0; i < report.deleted_object_count; ++i) {
        if (report.deleted_objects[i].id == link_id &&
            report.deleted_objects[i].role != NULL &&
            strcmp(report.deleted_objects[i].role, "owned_link") == 0) {
            reported_link = true;
        }
    }
    ASSERT_TRUE(reported_link);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_deletes_nested_removed_node_operations) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t owner_id = 0;
    nmo_object_id_t root_id = 0;
    nmo_object_id_t child_id = 0;
    nmo_object_id_t grandchild_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_3DENTITY, "Owner", &owner_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Child", &child_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Grandchild", &grandchild_id);
    nmo_object_t *owner_obj =
        nmo_object_repository_find_by_id(fixture.repo, owner_id);
    nmo_object_t *root_obj =
        nmo_object_repository_find_by_id(fixture.repo, root_id);
    nmo_object_t *child_obj =
        nmo_object_repository_find_by_id(fixture.repo, child_id);
    nmo_object_t *grandchild_obj =
        nmo_object_repository_find_by_id(fixture.repo, grandchild_id);
    nmo_beobject_state_t *owner_state = owner_obj
        ? (nmo_beobject_state_t *)nmo_object_get_state(owner_obj)
        : NULL;
    nmo_behavior_state_t *root_state = root_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(root_obj)
        : NULL;
    nmo_behavior_state_t *child_state = child_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(child_obj)
        : NULL;
    nmo_behavior_state_t *grandchild_state = grandchild_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(grandchild_obj)
        : NULL;
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(root_state);
    ASSERT_NOT_NULL(child_state);
    ASSERT_NOT_NULL(grandchild_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &owner_state->scripts, root_id));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_state->sub_behaviors, child_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&child_state->sub_behaviors, grandchild_id, NULL));
    root_state->flags |= 0x00000002u;
    child_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(root_state, owner_id);
    nmo_behavior_set_owner_id(child_state, root_id);
    nmo_behavior_set_owner_id(grandchild_state, child_id);

    nmo_script_edit_tx_t *seed_tx = NULL;
    nmo_object_id_t in1_id = 0;
    nmo_object_id_t in2_id = 0;
    nmo_object_id_t out_id = 0;
    nmo_object_id_t operation_id = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed nested op", &seed_tx));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, grandchild_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT, "A", &in1_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, grandchild_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT, "B", &in2_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, grandchild_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT, "Out", &out_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_operation(
                  seed_tx,
                  grandchild_id,
                  nmo_guid_parse("33CC6B49-3589282B"),
                  in1_id,
                  in2_id,
                  out_id,
                  &operation_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    nmo_object_t *operation_object =
        nmo_object_repository_find_by_id(fixture.repo, operation_id);
    nmo_parameteroperation_state_t *operation_state = operation_object
        ? (nmo_parameteroperation_state_t *)nmo_object_get_state(operation_object)
        : NULL;
    ASSERT_NOT_NULL(operation_state);
    const nmo_object_id_t in1_slot_id =
        nmo_parameteroperation_in1_id(operation_state);
    const nmo_object_id_t in2_slot_id =
        nmo_parameteroperation_in2_id(operation_state);
    const nmo_object_id_t out_slot_id =
        nmo_parameteroperation_out_id(operation_state);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_remove_node(
                  plan,
                  root_id,
                  child_id,
                  0u));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, operation_id));
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, in1_slot_id));
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, in2_slot_id));
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, out_slot_id));

    bool reported_operation = false;
    bool reported_in1_slot = false;
    bool reported_in2_slot = false;
    bool reported_out_slot = false;
    for (size_t i = 0; i < report.deleted_object_count; ++i) {
        if (report.deleted_objects[i].id == operation_id &&
            report.deleted_objects[i].role != NULL &&
            strcmp(report.deleted_objects[i].role, "owned_operation") == 0) {
            reported_operation = true;
        } else if (report.deleted_objects[i].role != NULL &&
                   strcmp(report.deleted_objects[i].role, "operation_slot") == 0) {
            if (report.deleted_objects[i].id == in1_slot_id) {
                reported_in1_slot = true;
            } else if (report.deleted_objects[i].id == in2_slot_id) {
                reported_in2_slot = true;
            } else if (report.deleted_objects[i].id == out_slot_id) {
                reported_out_slot = true;
            }
        }
    }
    ASSERT_TRUE(reported_operation);
    ASSERT_TRUE(reported_in1_slot);
    ASSERT_TRUE(reported_in2_slot);
    ASSERT_TRUE(reported_out_slot);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_detaches_nested_removed_node_control_links) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t owner_id = 0;
    nmo_object_id_t root_id = 0;
    nmo_object_id_t child_id = 0;
    nmo_object_id_t grandchild_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_3DENTITY, "Owner", &owner_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Child", &child_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Grandchild", &grandchild_id);
    nmo_object_t *owner_obj =
        nmo_object_repository_find_by_id(fixture.repo, owner_id);
    nmo_object_t *root_obj =
        nmo_object_repository_find_by_id(fixture.repo, root_id);
    nmo_object_t *child_obj =
        nmo_object_repository_find_by_id(fixture.repo, child_id);
    nmo_object_t *grandchild_obj =
        nmo_object_repository_find_by_id(fixture.repo, grandchild_id);
    nmo_beobject_state_t *owner_state = owner_obj
        ? (nmo_beobject_state_t *)nmo_object_get_state(owner_obj)
        : NULL;
    nmo_behavior_state_t *root_state = root_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(root_obj)
        : NULL;
    nmo_behavior_state_t *child_state = child_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(child_obj)
        : NULL;
    nmo_behavior_state_t *grandchild_state = grandchild_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(grandchild_obj)
        : NULL;
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(root_state);
    ASSERT_NOT_NULL(child_state);
    ASSERT_NOT_NULL(grandchild_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &owner_state->scripts, root_id));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_state->sub_behaviors, child_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&child_state->sub_behaviors, grandchild_id, NULL));
    root_state->flags |= 0x00000002u;
    child_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(root_state, owner_id);
    nmo_behavior_set_owner_id(child_state, root_id);
    nmo_behavior_set_owner_id(grandchild_state, child_id);

    nmo_script_edit_tx_t *seed_tx = NULL;
    nmo_object_id_t root_io_id = 0;
    nmo_object_id_t grandchild_io_id = 0;
    nmo_object_id_t link_id = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed nested external link", &seed_tx));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_io(
                  seed_tx, root_id, NMO_SCRIPT_EDIT_IO_INPUT, "Enter", &root_io_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_io(
                  seed_tx, grandchild_id, NMO_SCRIPT_EDIT_IO_INPUT, "Nested In", &grandchild_io_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    nmo_document_edit_t *raw_edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(fixture.document, "seed external nested link", &raw_edit));
    ASSERT_EQ(NMO_OK,
              nmo_behavior_edit_add_link(
                  raw_edit,
                  root_id,
                  root_io_id,
                  grandchild_io_id,
                  0,
                  &link_id));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(raw_edit));

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_remove_node(
                  plan,
                  root_id,
                  child_id,
                  0u));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);

    root_obj = nmo_object_repository_find_by_id(fixture.repo, root_id);
    root_state = root_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(root_obj)
        : NULL;
    ASSERT_NOT_NULL(root_state);
    for (size_t i = 0; i < root_state->sub_behavior_links.count; ++i) {
        ASSERT_NE(link_id, nmo_behavior_ref_array_get_id(
            &root_state->sub_behavior_links, i));
    }

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    nmo_script_edit_tx_t *follow_tx = NULL;
    nmo_object_id_t follow_in1 = 0;
    nmo_object_id_t follow_in2 = 0;
    nmo_object_id_t follow_out = 0;
    nmo_object_id_t follow_operation = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "followup create", &follow_tx));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  follow_tx,
                  root_id,
                  NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT,
                  "After Delete A",
                  &follow_in1));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  follow_tx,
                  root_id,
                  NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT,
                  "After Delete B",
                  &follow_in2));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  follow_tx,
                  root_id,
                  NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT,
                  "After Delete Out",
                  &follow_out));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_operation(
                  follow_tx,
                  root_id,
                  nmo_guid_parse("33CC6B49-3589282B"),
                  follow_in1,
                  follow_in2,
                  follow_out,
                  &follow_operation));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(follow_tx));
    ASSERT_TRUE(follow_operation != 0u);

    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_rewire_operation_slot_parameter_impact) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    nmo_object_id_t owner_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_3DENTITY, "Owner", &owner_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
    nmo_object_t *owner_obj =
        nmo_object_repository_find_by_id(fixture.repo, owner_id);
    nmo_object_t *root_obj =
        nmo_object_repository_find_by_id(fixture.repo, root_id);
    nmo_beobject_state_t *owner_state = owner_obj
        ? (nmo_beobject_state_t *)nmo_object_get_state(owner_obj)
        : NULL;
    nmo_behavior_state_t *root_state = root_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(root_obj)
        : NULL;
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(root_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &owner_state->scripts, root_id));
    root_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(root_state, owner_id);

    nmo_script_edit_tx_t *seed_tx = NULL;
    nmo_object_id_t in1_id = 0;
    nmo_object_id_t in2_id = 0;
    nmo_object_id_t out_id = 0;
    nmo_object_id_t operation_id = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed op", &seed_tx));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT, "A", &in1_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT, "B", &in2_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT, "Out", &out_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_operation(
                  seed_tx,
                  root_id,
                  nmo_guid_parse("33CC6B49-3589282B"),
                  in1_id,
                  in2_id,
                  out_id,
                  &operation_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_parameter(
                  plan,
                  root_id,
                  NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT,
                  "Replacement A"));
    nmo_edit_handle_ref_t in1_ref =
        edit_plan_test_handle_ref(0u, "parameter");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_rewire_operation(
                  plan,
                  operation_id,
                  NMO_SCRIPT_EDIT_OP_SLOT_IN1,
                  0u,
                  &in1_ref,
                  0u,
                  NULL,
                  0u,
                  NULL));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(NMO_OK, report.operations[1].status);
    ASSERT_TRUE(report.operations[0].result_id != 0u);

    bool reported_slot_parameter = false;
    for (size_t i = 0; i < report.changed_object_count; ++i) {
        if (report.changed_objects[i].id == report.operations[0].result_id &&
            report.changed_objects[i].role != NULL &&
            strcmp(report.changed_objects[i].role, "operation_slot_parameter") == 0) {
            reported_slot_parameter = true;
        }
    }
    ASSERT_TRUE(reported_slot_parameter);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_add_operation_slot_parameter_impact) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t owner_id = 0;
    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_3DENTITY, "Owner", &owner_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
    nmo_object_t *owner_obj =
        nmo_object_repository_find_by_id(fixture.repo, owner_id);
    nmo_object_t *root_obj =
        nmo_object_repository_find_by_id(fixture.repo, root_id);
    nmo_beobject_state_t *owner_state = owner_obj
        ? (nmo_beobject_state_t *)nmo_object_get_state(owner_obj)
        : NULL;
    nmo_behavior_state_t *root_state = root_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(root_obj)
        : NULL;
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(root_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &owner_state->scripts, root_id));
    root_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(root_state, owner_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_parameter(
                  plan, root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT, "A"));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_parameter(
                  plan, root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT, "B"));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_parameter(
                  plan, root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT, "Out"));
    nmo_edit_handle_ref_t in1_ref =
        edit_plan_test_handle_ref(0u, "parameter");
    nmo_edit_handle_ref_t in2_ref =
        edit_plan_test_handle_ref(1u, "parameter");
    nmo_edit_handle_ref_t out_ref =
        edit_plan_test_handle_ref(2u, "parameter");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_operation(
                  plan,
                  root_id,
                  nmo_guid_parse("33CC6B49-3589282B"),
                  0u,
                  &in1_ref,
                  0u,
                  &in2_ref,
                  0u,
                  &out_ref));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(NMO_OK, report.operations[3].status);

    bool reported_in1 = false;
    bool reported_in2 = false;
    bool reported_out = false;
    for (size_t i = 0; i < report.changed_object_count; ++i) {
        if (report.changed_objects[i].role == NULL ||
            strcmp(report.changed_objects[i].role, "operation_slot_parameter") != 0) {
            continue;
        }
        if (report.changed_objects[i].id == report.operations[0].result_id) {
            reported_in1 = true;
        } else if (report.changed_objects[i].id == report.operations[1].result_id) {
            reported_in2 = true;
        } else if (report.changed_objects[i].id == report.operations[2].result_id) {
            reported_out = true;
        }
    }
    ASSERT_TRUE(reported_in1);
    ASSERT_TRUE(reported_in2);
    ASSERT_TRUE(reported_out);

    const nmo_object_id_t in1_id = report.operations[0].result_id;
    const nmo_object_id_t in2_id = report.operations[1].result_id;
    const nmo_object_id_t out_id = report.operations[2].result_id;
    const nmo_object_id_t operation_id = report.operations[3].result_id;
    nmo_object_t *operation_object =
        nmo_object_repository_find_by_id(fixture.repo, operation_id);
    nmo_parameteroperation_state_t *operation_state = operation_object
        ? (nmo_parameteroperation_state_t *)nmo_object_get_state(operation_object)
        : NULL;
    ASSERT_NOT_NULL(operation_state);
    const nmo_object_id_t in1_slot_id =
        nmo_parameteroperation_in1_id(operation_state);
    const nmo_object_id_t in2_slot_id =
        nmo_parameteroperation_in2_id(operation_state);
    const nmo_object_id_t out_slot_id =
        nmo_parameteroperation_out_id(operation_state);
    ASSERT_NE(0u, in1_slot_id);
    ASSERT_NE(0u, in2_slot_id);
    ASSERT_NE(0u, out_slot_id);
    ASSERT_NE(in1_id, in1_slot_id);
    ASSERT_NE(in2_id, in2_slot_id);
    ASSERT_NE(out_id, out_slot_id);

    nmo_object_t *in1_slot_object =
        nmo_object_repository_find_by_id(fixture.repo, in1_slot_id);
    nmo_object_t *in2_slot_object =
        nmo_object_repository_find_by_id(fixture.repo, in2_slot_id);
    nmo_object_t *out_slot_object =
        nmo_object_repository_find_by_id(fixture.repo, out_slot_id);
    ASSERT_NOT_NULL(in1_slot_object);
    ASSERT_NOT_NULL(in2_slot_object);
    ASSERT_NOT_NULL(out_slot_object);
    ASSERT_EQ(NMO_CID_PARAMETERIN,
              nmo_object_get_class_id(in1_slot_object));
    ASSERT_EQ(NMO_CID_PARAMETERIN,
              nmo_object_get_class_id(in2_slot_object));
    ASSERT_EQ(NMO_CID_PARAMETEROUT,
              nmo_object_get_class_id(out_slot_object));
    const nmo_parameterin_state_t *in1_slot_state =
        (const nmo_parameterin_state_t *)nmo_object_get_state(in1_slot_object);
    const nmo_parameterin_state_t *in2_slot_state =
        (const nmo_parameterin_state_t *)nmo_object_get_state(in2_slot_object);
    const nmo_parameterout_state_t *out_slot_state =
        (const nmo_parameterout_state_t *)nmo_object_get_state(out_slot_object);
    ASSERT_NOT_NULL(in1_slot_state);
    ASSERT_NOT_NULL(in2_slot_state);
    ASSERT_NOT_NULL(out_slot_state);
    ASSERT_EQ(in1_id, nmo_parameterin_source_id(in1_slot_state));
    ASSERT_EQ(in2_id, nmo_parameterin_source_id(in2_slot_state));
    ASSERT_EQ(1u, out_slot_state->destination_count);
    ASSERT_EQ(out_id, nmo_parameterout_destination_id(out_slot_state, 0u));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_operation(plan, operation_id));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_REMOVE_OPERATION, report.operations[0].kind);
    bool reported_in1_slot = false;
    bool reported_in2_slot = false;
    bool reported_out_slot = false;
    for (size_t i = 0; i < report.deleted_object_count; ++i) {
        if (report.deleted_objects[i].role == NULL ||
            strcmp(report.deleted_objects[i].role, "operation_slot") != 0) {
            continue;
        }
        if (report.deleted_objects[i].id == in1_slot_id) {
            reported_in1_slot = true;
        } else if (report.deleted_objects[i].id == in2_slot_id) {
            reported_in2_slot = true;
        } else if (report.deleted_objects[i].id == out_slot_id) {
            reported_out_slot = true;
        }
    }
    ASSERT_TRUE(reported_in1_slot);
    ASSERT_TRUE(reported_in2_slot);
    ASSERT_TRUE(reported_out_slot);
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, in1_slot_id));
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, in2_slot_id));
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, out_slot_id));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_remove_parameter_operation_slot_impact) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t owner_id = 0;
    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_3DENTITY, "Owner", &owner_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
    nmo_object_t *owner_obj =
        nmo_object_repository_find_by_id(fixture.repo, owner_id);
    nmo_object_t *root_obj =
        nmo_object_repository_find_by_id(fixture.repo, root_id);
    nmo_beobject_state_t *owner_state = owner_obj
        ? (nmo_beobject_state_t *)nmo_object_get_state(owner_obj)
        : NULL;
    nmo_behavior_state_t *root_state = root_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(root_obj)
        : NULL;
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(root_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &owner_state->scripts, root_id));
    root_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(root_state, owner_id);

    nmo_script_edit_tx_t *seed_tx = NULL;
    nmo_object_id_t in1_id = 0;
    nmo_object_id_t in2_id = 0;
    nmo_object_id_t out_id = 0;
    nmo_object_id_t operation_id = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed op", &seed_tx));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT, "A", &in1_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT, "B", &in2_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT, "Out", &out_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_operation(
                  seed_tx,
                  root_id,
                  nmo_guid_parse("33CC6B49-3589282B"),
                  in1_id,
                  in2_id,
                  out_id,
                  &operation_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    nmo_object_t *operation_object =
        nmo_object_repository_find_by_id(fixture.repo, operation_id);
    nmo_parameteroperation_state_t *operation_state = operation_object
        ? (nmo_parameteroperation_state_t *)nmo_object_get_state(operation_object)
        : NULL;
    ASSERT_NOT_NULL(operation_state);
    const nmo_object_id_t in1_slot_id =
        nmo_parameteroperation_in1_id(operation_state);
    nmo_object_t *in1_slot_object =
        nmo_object_repository_find_by_id(fixture.repo, in1_slot_id);
    nmo_parameterin_state_t *in1_slot_state = in1_slot_object
        ? (nmo_parameterin_state_t *)nmo_object_get_state(in1_slot_object)
        : NULL;
    ASSERT_NOT_NULL(in1_slot_state);
    ASSERT_EQ(in1_id, nmo_parameterin_source_id(in1_slot_state));

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_parameter(plan, in1_id, true));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_REMOVE_PARAMETER, report.operations[0].kind);

    bool reported_operation_slot_target = false;
    for (size_t i = 0; i < report.changed_object_count; ++i) {
        if (report.changed_objects[i].id == in1_slot_id &&
            report.changed_objects[i].role != NULL &&
            strcmp(report.changed_objects[i].role, "parameter_edge_target") == 0) {
            reported_operation_slot_target = true;
        }
    }
    ASSERT_TRUE(reported_operation_slot_target);
    ASSERT_EQ(in1_slot_id, nmo_parameteroperation_in1_id(operation_state));
    ASSERT_EQ(0u, nmo_parameterin_source_id(in1_slot_state));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_remove_parameter_edge_impact) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t owner_id = 0;
    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_3DENTITY, "Owner", &owner_id);
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
    nmo_object_t *owner_obj =
        nmo_object_repository_find_by_id(fixture.repo, owner_id);
    nmo_object_t *root_obj =
        nmo_object_repository_find_by_id(fixture.repo, root_id);
    nmo_beobject_state_t *owner_state = owner_obj
        ? (nmo_beobject_state_t *)nmo_object_get_state(owner_obj)
        : NULL;
    nmo_behavior_state_t *root_state = root_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(root_obj)
        : NULL;
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(root_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &owner_state->scripts, root_id));
    root_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(root_state, owner_id);

    nmo_script_edit_tx_t *seed_tx = NULL;
    nmo_object_id_t source_id = 0;
    nmo_object_id_t target_id = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed edge", &seed_tx));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT, "Source", &source_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, root_id, NMO_SCRIPT_EDIT_PARAM_IN,
                  CKPGUID_INT, "Target", &target_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_connect_parameter(seed_tx, source_id, target_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_parameter(plan, source_id, true));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_REMOVE_PARAMETER, report.operations[0].kind);

    bool reported_target = false;
    for (size_t i = 0; i < report.changed_object_count; ++i) {
        if (report.changed_objects[i].id == target_id &&
            report.changed_objects[i].role != NULL &&
            strcmp(report.changed_objects[i].role, "parameter_edge_target") == 0) {
            reported_target = true;
        }
    }
    ASSERT_TRUE(reported_target);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    nmo_object_id_t source2_id = 0;
    nmo_object_id_t target2_id = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed target edge", &seed_tx));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_INT, "Source2", &source2_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_add_parameter(
                  seed_tx, root_id, NMO_SCRIPT_EDIT_PARAM_IN,
                  CKPGUID_INT, "Target2", &target2_id));
    ASSERT_EQ(NMO_OK,
              nmo_script_edit_connect_parameter(seed_tx, source2_id, target2_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_parameter(plan, target2_id, true));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_REMOVE_PARAMETER, report.operations[0].kind);

    bool reported_source = false;
    for (size_t i = 0; i < report.changed_object_count; ++i) {
        if (report.changed_objects[i].id == source2_id &&
            report.changed_objects[i].role != NULL &&
            strcmp(report.changed_objects[i].role, "parameter_edge_source") == 0) {
            reported_source = true;
        }
    }
    ASSERT_TRUE(reported_source);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_runs_script_ops_and_records_validation) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_io(
        plan, root_id, NMO_SCRIPT_EDIT_IO_INPUT, "In"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(
        plan, root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_STRING, "Local"));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(NMO_OK, report.validation.final_status);
    ASSERT_EQ(NMO_OK, report.validation.reference_status);
    ASSERT_EQ(NMO_OK, report.validation.behavior_index_status);
    ASSERT_EQ(NMO_OK, report.validation.interface_status);
    ASSERT_EQ(2u, report.operation_count);
    ASSERT_EQ(NMO_OK, report.operations[0].status);
    ASSERT_EQ(NMO_OK, report.operations[1].status);
    ASSERT_TRUE(report.operations[0].result_id != 0u);
    ASSERT_TRUE(report.operations[1].result_id != 0u);
    ASSERT_EQ(1u, report.operations[0].handle_count);
    ASSERT_STR_EQ("io", report.operations[0].handles[0].name);
    ASSERT_EQ(report.operations[0].result_id, report.operations[0].handles[0].id);
    ASSERT_EQ(1u, report.operations[1].handle_count);
    ASSERT_STR_EQ("parameter", report.operations[1].handles[0].name);
    ASSERT_EQ(report.operations[1].result_id, report.operations[1].handles[0].id);
    ASSERT_TRUE(report.created_object_count >= 2u);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_explicit_dataarray_cell_values) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t dataarray_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        fixture.document,
        0,
        "Typed data array",
        CKPGUID_DATAARRAY,
        &dataarray_id,
        NULL));

    nmo_object_t *object =
        nmo_object_repository_find_by_id(fixture.repo, dataarray_id);
    const nmo_type_registry_t *registry =
        nmo_context_get_type_registry(fixture.ctx);
    nmo_dataarray_state_t *state = (nmo_dataarray_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, object, CKPGUID_DATAARRAY);
    nmo_arena_t *arena = nmo_document_internal_arena(fixture.document);
    ASSERT_NOT_NULL(state);
    ASSERT_NOT_NULL(arena);

    state->column_count = 1u;
    state->row_count = 1u;
    state->column_formats = (nmo_dataarray_column_format_t *)nmo_arena_alloc(
        arena,
        sizeof(*state->column_formats),
        _Alignof(nmo_dataarray_column_format_t));
    state->rows = (nmo_dataarray_row_t *)nmo_arena_alloc(
        arena, sizeof(*state->rows), _Alignof(nmo_dataarray_row_t));
    ASSERT_NOT_NULL(state->column_formats);
    ASSERT_NOT_NULL(state->rows);
    memset(state->column_formats, 0, sizeof(*state->column_formats));
    memset(state->rows, 0, sizeof(*state->rows));
    state->column_formats[0].type = CKARRAYTYPE_INT;
    state->rows[0].column_count = 1u;
    state->rows[0].cells = (nmo_dataarray_cell_t *)nmo_arena_alloc(
        arena, sizeof(*state->rows[0].cells), _Alignof(nmo_dataarray_cell_t));
    ASSERT_NOT_NULL(state->rows[0].cells);
    memset(state->rows[0].cells, 0, sizeof(*state->rows[0].cells));
    state->rows[0].cells[0].int_value = 7;

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_data_cell(
        plan, dataarray_id, 0u, 0u, "11"));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(
        fixture.document,
        plan,
        &(nmo_edit_executor_options_t){0},
        &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(11, state->rows[0].cells[0].int_value);

    const nmo_edit_object_impact_t *impact = NULL;
    for (size_t i = 0u; i < report.changed_object_count; ++i) {
        if (report.changed_objects[i].id == dataarray_id &&
            report.changed_objects[i].role != NULL &&
            strcmp(report.changed_objects[i].role, "data_cell") == 0) {
            impact = &report.changed_objects[i];
            break;
        }
    }
    ASSERT_NOT_NULL(impact);
    ASSERT_TRUE(impact->has_data_cell_before);
    ASSERT_EQ(CKARRAYTYPE_INT, impact->before_data_cell_type);
    ASSERT_STR_EQ("7", impact->before_data_cell_value);
    ASSERT_TRUE(impact->has_data_cell_after);
    ASSERT_EQ(CKARRAYTYPE_INT, impact->after_data_cell_type);
    ASSERT_STR_EQ("11", impact->after_data_cell_value);
    ASSERT_EQ(0, nmo_object_get_class_id(object));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_rejects_truncated_manager_counts) {
    for (size_t attribute_manager = 0u; attribute_manager < 2u;
         ++attribute_manager) {
        edit_plan_fixture_t fixture;
        edit_plan_fixture_init(&fixture);
        install_truncated_manager_or_fail(
            fixture.document, attribute_manager != 0u);

        nmo_object_id_t param_id = 0u;
        nmo_parameter_state_t *state = NULL;
        create_string_parameter(&fixture, "old", &param_id, &state);

        nmo_edit_plan_t *plan = NULL;
        nmo_edit_report_t report;
        ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK,
                  nmo_edit_plan_add_set_parameter_value(
                      plan, param_id, NULL, "new value", NULL));

        ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK,
                  nmo_edit_executor_execute(
                      fixture.document, plan, NULL, &report));
        ASSERT_FALSE(report.ok);
        ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, report.status);
        ASSERT_EQ(0,
                  memcmp(state->buffer_data.data, "old", strlen("old") + 1u));

        nmo_edit_report_dispose(&report);
        nmo_edit_plan_destroy(plan);
        edit_plan_fixture_dispose(&fixture);
    }
}

TEST(edit_plan, executor_rejects_invalid_manager_identifier_links) {
    for (size_t attribute_manager = 0u; attribute_manager < 2u;
         ++attribute_manager) {
        edit_plan_fixture_t fixture;
        edit_plan_fixture_init(&fixture);
        install_invalid_identifier_manager_or_fail(
            fixture.document, attribute_manager != 0u);

        nmo_object_id_t param_id = 0u;
        nmo_parameter_state_t *state = NULL;
        create_string_parameter(&fixture, "old", &param_id, &state);

        nmo_edit_plan_t *plan = NULL;
        nmo_edit_report_t report;
        ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(
            plan, param_id, NULL, "new value", NULL));

        ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_edit_executor_execute(
            fixture.document, plan, NULL, &report));
        ASSERT_FALSE(report.ok);
        ASSERT_EQ(NMO_ERR_INVALID_FORMAT, report.status);
        ASSERT_EQ(0,
                  memcmp(state->buffer_data.data, "old", strlen("old") + 1u));

        nmo_edit_report_dispose(&report);
        nmo_edit_plan_destroy(plan);
        edit_plan_fixture_dispose(&fixture);
    }
}

TEST(edit_plan, executor_rejects_cross_section_manager_strings) {
    for (size_t attribute_manager = 0u; attribute_manager < 2u;
         ++attribute_manager) {
        edit_plan_fixture_t fixture;
        edit_plan_fixture_init(&fixture);
        install_cross_section_manager_or_fail(
            fixture.document, attribute_manager != 0u);

        nmo_object_id_t param_id = 0u;
        nmo_parameter_state_t *state = NULL;
        create_string_parameter(&fixture, "old", &param_id, &state);

        nmo_edit_plan_t *plan = NULL;
        nmo_edit_report_t report;
        ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(
            plan, param_id, NULL, "new value", NULL));

        ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_edit_executor_execute(
            fixture.document, plan, NULL, &report));
        ASSERT_FALSE(report.ok);
        ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, report.status);
        ASSERT_EQ(0,
                  memcmp(state->buffer_data.data, "old", strlen("old") + 1u));

        nmo_edit_report_dispose(&report);
        nmo_edit_plan_destroy(plan);
        edit_plan_fixture_dispose(&fixture);
    }
}

TEST(edit_plan, executor_reports_explicit_behavior_interface_policy) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t behavior_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        fixture.document,
        0,
        "Typed behavior",
        CKPGUID_BEHAVIOR,
        &behavior_id,
        NULL));
    nmo_object_t *object =
        nmo_object_repository_find_by_id(fixture.repo, behavior_id);
    nmo_behavior_state_t *state = (nmo_behavior_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            nmo_context_get_type_registry(fixture.ctx),
            object,
            CKPGUID_BEHAVIOR);
    ASSERT_NOT_NULL(state);
    state->has_interface = true;

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_interface_policy(
        plan, behavior_id, NMO_SCRIPT_EDIT_INTERFACE_REMOVE));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(
        fixture.document,
        plan,
        &(nmo_edit_executor_options_t){0},
        &report));
    ASSERT_TRUE(report.ok);
    ASSERT_FALSE(state->has_interface);

    const nmo_edit_object_impact_t *impact = NULL;
    for (size_t i = 0u; i < report.changed_object_count; ++i) {
        if (report.changed_objects[i].id == behavior_id &&
            report.changed_objects[i].role != NULL &&
            strcmp(report.changed_objects[i].role, "primary") == 0) {
            impact = &report.changed_objects[i];
            break;
        }
    }
    ASSERT_NOT_NULL(impact);
    ASSERT_TRUE(impact->has_interface_before);
    ASSERT_TRUE(impact->before_has_interface);
    ASSERT_TRUE(impact->has_interface_after);
    ASSERT_FALSE(impact->after_has_interface);
    ASSERT_EQ(0, nmo_object_get_class_id(object));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_explicit_behavior_link_delay) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t link_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        fixture.document,
        0,
        "Typed behavior link",
        CKPGUID_BEHAVIORLINK,
        &link_id,
        NULL));
    nmo_object_t *object =
        nmo_object_repository_find_by_id(fixture.repo, link_id);
    nmo_behaviorlink_state_t *state = (nmo_behaviorlink_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            nmo_context_get_type_registry(fixture.ctx),
            object,
            CKPGUID_BEHAVIORLINK);
    ASSERT_NOT_NULL(state);
    state->activation_delay = 2;
    state->initial_activation_delay = 2;

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_behavior_link_delay(
        plan, link_id, 5u));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(
        fixture.document,
        plan,
        &(nmo_edit_executor_options_t){0},
        &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(5, state->activation_delay);
    ASSERT_EQ(5, state->initial_activation_delay);

    const nmo_edit_object_impact_t *impact = NULL;
    for (size_t i = 0u; i < report.changed_object_count; ++i) {
        if (report.changed_objects[i].id == link_id &&
            report.changed_objects[i].role != NULL &&
            strcmp(report.changed_objects[i].role, "primary") == 0) {
            impact = &report.changed_objects[i];
            break;
        }
    }
    ASSERT_NOT_NULL(impact);
    ASSERT_TRUE(impact->has_control_link_before);
    ASSERT_EQ(2u, impact->before_activation_delay);
    ASSERT_TRUE(impact->has_control_link_after);
    ASSERT_EQ(5u, impact->after_activation_delay);
    ASSERT_EQ(0, nmo_object_get_class_id(object));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_explicit_parameter_operation_removal) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t owner_id = 0u;
    nmo_object_id_t behavior_id = 0u;
    nmo_object_id_t operation_id = 0u;
    create_object_or_fail(
        fixture.document, NMO_CID_3DENTITY, "Owner", &owner_id);
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        fixture.document,
        0,
        "Typed behavior",
        CKPGUID_BEHAVIOR,
        &behavior_id,
        NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        fixture.document,
        0,
        "Typed parameter operation",
        CKPGUID_PARAMETEROPERATION,
        &operation_id,
        NULL));

    const nmo_type_registry_t *registry =
        nmo_context_get_type_registry(fixture.ctx);
    nmo_object_t *owner_object =
        nmo_object_repository_find_by_id(fixture.repo, owner_id);
    nmo_object_t *behavior_object =
        nmo_object_repository_find_by_id(fixture.repo, behavior_id);
    nmo_object_t *operation_object =
        nmo_object_repository_find_by_id(fixture.repo, operation_id);
    nmo_behavior_state_t *behavior_state = (nmo_behavior_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, behavior_object, CKPGUID_BEHAVIOR);
    nmo_parameteroperation_state_t *operation_state =
        (nmo_parameteroperation_state_t *)
            nmo_type_query_object_get_ancestor_state_by_guid(
                registry, operation_object, CKPGUID_PARAMETEROPERATION);
    nmo_beobject_state_t *owner_state = owner_object
        ? (nmo_beobject_state_t *)nmo_object_get_state(owner_object)
        : NULL;
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(behavior_state);
    ASSERT_NOT_NULL(operation_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &owner_state->scripts, behavior_id));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(
        &behavior_state->operations, operation_id, NULL));
    const nmo_guid_t operation_guid =
        nmo_guid_parse("33CC6B49-3589282B");
    operation_state->operation_guid = operation_guid;
    behavior_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(behavior_state, owner_id);
    nmo_parameteroperation_set_owner_id(operation_state, behavior_id);
    operation_state->has_owner = 1u;
    ASSERT_EQ(0, nmo_object_get_class_id(behavior_object));
    ASSERT_EQ(0, nmo_object_get_class_id(operation_object));

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_operation(plan, operation_id));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(
        fixture.document,
        plan,
        &(nmo_edit_executor_options_t){0},
        &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(NULL,
              nmo_object_repository_find_by_id(fixture.repo, operation_id));

    const nmo_edit_object_impact_t *impact = NULL;
    for (size_t i = 0u; i < report.deleted_object_count; ++i) {
        if (report.deleted_objects[i].id == operation_id &&
            report.deleted_objects[i].role != NULL &&
            strcmp(report.deleted_objects[i].role, "primary") == 0) {
            impact = &report.deleted_objects[i];
            break;
        }
    }
    ASSERT_NOT_NULL(impact);
    ASSERT_TRUE(impact->has_operation_slot_before);
    ASSERT_TRUE(nmo_guid_equals(
        operation_guid, impact->before_operation_guid));
    ASSERT_FALSE(impact->before_has_in1_parameter);
    ASSERT_FALSE(impact->before_has_in2_parameter);
    ASSERT_FALSE(impact->before_has_out_parameter);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_detaches_explicit_parameter_connections) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t owner_id = 0u;
    nmo_object_id_t behavior_id = 0u;
    nmo_object_id_t source_id = 0u;
    nmo_object_id_t target_id = 0u;
    nmo_object_id_t operation_id = 0u;
    create_object_or_fail(
        fixture.document, NMO_CID_3DENTITY, "Owner", &owner_id);
    create_object_or_fail(
        fixture.document, NMO_CID_BEHAVIOR, "Behavior", &behavior_id);
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        fixture.document,
        0,
        "Typed output",
        CKPGUID_PARAMETEROUT,
        &source_id,
        NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        fixture.document,
        0,
        "Typed input",
        CKPGUID_PARAMETERIN,
        &target_id,
        NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        fixture.document,
        0,
        "Typed operation",
        CKPGUID_PARAMETEROPERATION,
        &operation_id,
        NULL));

    const nmo_type_registry_t *registry =
        nmo_context_get_type_registry(fixture.ctx);
    nmo_object_t *owner_object =
        nmo_object_repository_find_by_id(fixture.repo, owner_id);
    nmo_object_t *behavior_object =
        nmo_object_repository_find_by_id(fixture.repo, behavior_id);
    nmo_object_t *source_object =
        nmo_object_repository_find_by_id(fixture.repo, source_id);
    nmo_object_t *target_object =
        nmo_object_repository_find_by_id(fixture.repo, target_id);
    nmo_object_t *operation_object =
        nmo_object_repository_find_by_id(fixture.repo, operation_id);
    nmo_beobject_state_t *owner_state = owner_object
        ? (nmo_beobject_state_t *)nmo_object_get_state(owner_object)
        : NULL;
    nmo_behavior_state_t *behavior_state = behavior_object
        ? (nmo_behavior_state_t *)nmo_object_get_state(behavior_object)
        : NULL;
    nmo_parameterout_state_t *source_state = (nmo_parameterout_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, source_object, CKPGUID_PARAMETEROUT);
    nmo_parameterin_state_t *target_state = (nmo_parameterin_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, target_object, CKPGUID_PARAMETERIN);
    nmo_parameteroperation_state_t *operation_state =
        (nmo_parameteroperation_state_t *)
            nmo_type_query_object_get_ancestor_state_by_guid(
                registry, operation_object, CKPGUID_PARAMETEROPERATION);
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(behavior_state);
    ASSERT_NOT_NULL(source_state);
    ASSERT_NOT_NULL(target_state);
    ASSERT_NOT_NULL(operation_state);

    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &owner_state->scripts, behavior_id));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(
        &behavior_state->out_parameters, source_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(
        &behavior_state->in_parameters, target_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(
        &behavior_state->operations, operation_id, NULL));
    behavior_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(behavior_state, owner_id);
    source_state->base.type_guid = CKPGUID_INT;
    nmo_parameterout_set_owner_id(source_state, behavior_id);
    target_state->type_guid = CKPGUID_INT;
    nmo_parameterin_set_owner_id(target_state, behavior_id);
    operation_state->operation_guid =
        nmo_guid_parse("33CC6B49-3589282B");
    nmo_parameteroperation_set_owner_id(operation_state, behavior_id);
    operation_state->has_owner = 1u;
    nmo_parameteroperation_set_in1_id(operation_state, source_id);
    operation_state->has_in1 = 1u;
    ASSERT_EQ(0, nmo_object_get_class_id(source_object));
    ASSERT_EQ(0, nmo_object_get_class_id(target_object));
    ASSERT_EQ(0, nmo_object_get_class_id(operation_object));


    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_connect_parameter(
                  plan, source_id, target_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(
        fixture.document,
        plan,
        &(nmo_edit_executor_options_t){0},
        &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(source_id, nmo_parameterin_source_id(target_state));
    ASSERT_EQ(0u, source_state->destination_count);
    ASSERT_NULL(source_state->destination_ids);
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_remove_parameter(plan, source_id, false));
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_edit_executor_execute(
        fixture.document,
        plan,
        &(nmo_edit_executor_options_t){0},
        &report));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(fixture.repo, source_id));
    ASSERT_EQ(source_id, nmo_parameterin_source_id(target_state));
    ASSERT_TRUE(operation_state->has_in1);
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_remove_parameter(plan, source_id, true));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(
        fixture.document,
        plan,
        &(nmo_edit_executor_options_t){0},
        &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(NULL,
              nmo_object_repository_find_by_id(fixture.repo, source_id));
    ASSERT_EQ(0u, nmo_parameterin_source_id(target_state));
    ASSERT_FALSE(operation_state->has_in1);
    ASSERT_EQ(0u, nmo_parameteroperation_in1_id(operation_state));

    bool reported_target = false;
    bool reported_operation = false;
    for (size_t i = 0u; i < report.changed_object_count; ++i) {
        const nmo_edit_object_impact_t *impact = &report.changed_objects[i];
        if (impact->id == target_id && impact->role != NULL &&
            strcmp(impact->role, "parameter_edge_target") == 0) {
            reported_target = true;
        } else if (impact->id == operation_id && impact->role != NULL &&
                   strcmp(impact->role, "operation_slot_owner") == 0) {
            reported_operation = true;
        }
    }
    ASSERT_TRUE(reported_target);
    ASSERT_TRUE(reported_operation);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_replaces_leaf_bb_in_transaction) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_context_t *ctx = nmo_context_create(
        &(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document =
        nmo_document_internal_load(ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    ASSERT_NOT_NULL(document);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    nmo_guid_t replacement_guid = nmo_guid_parse("D0B7ADF3-D3FF3CF6");
    nmo_behavior_replace_bb_desc_t replace = {
        .behavior_id = 343u,
        .block_guid = replacement_guid,
        .name = "Plan Replaced BB",
        .block_version = 65536u,
        .preserve_links = true,
        .preserve_params = true,
    };

    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_replace_bb(plan, &replace));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_OK, report.operations[0].status);
    ASSERT_EQ(343u, report.operations[0].result_id);
    ASSERT_EQ(1u, report.changed_object_count);
    ASSERT_EQ(343u, report.changed_objects[0].id);

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_object_t *object = nmo_object_repository_find_by_id(repo, 343u);
    nmo_behavior_state_t *state = object
        ? (nmo_behavior_state_t *)nmo_object_get_state(object)
        : NULL;
    ASSERT_NOT_NULL(state);
    ASSERT_TRUE(nmo_guid_equals(replacement_guid, state->block_guid));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    nmo_document_internal_close_with_context(ctx, document);
}

TEST(edit_plan, executor_replace_bb_dry_run_rolls_back) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_context_t *ctx = nmo_context_create(
        &(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document =
        nmo_document_internal_load(ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    ASSERT_NOT_NULL(document);

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_object_t *object = nmo_object_repository_find_by_id(repo, 343u);
    nmo_behavior_state_t *state = object
        ? (nmo_behavior_state_t *)nmo_object_get_state(object)
        : NULL;
    ASSERT_NOT_NULL(state);
    nmo_guid_t original_guid = state->block_guid;

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    nmo_guid_t replacement_guid = nmo_guid_parse("D0B7ADF3-D3FF3CF6");
    nmo_behavior_replace_bb_desc_t replace = {
        .behavior_id = 343u,
        .block_guid = replacement_guid,
        .name = "Plan Dry Replace",
        .block_version = 65536u,
        .preserve_links = true,
        .preserve_params = true,
    };
    nmo_edit_executor_options_t options =
        nmo_edit_executor_options_default();
    options.dry_run = true;

    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_replace_bb(plan, &replace));

    ASSERT_EQ(NMO_OK,
              nmo_edit_executor_execute(document, plan, &options, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_TRUE(report.dry_run);
    ASSERT_EQ(NMO_OK, report.operations[0].status);
    ASSERT_EQ(343u, report.operations[0].result_id);
    ASSERT_TRUE(nmo_guid_equals(original_guid, state->block_guid));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    nmo_document_internal_close_with_context(ctx, document);
}

TEST(edit_plan, executor_folds_closed_graph_in_transaction) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_context_t *ctx = nmo_context_create(
        &(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document =
        nmo_document_internal_load(ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    ASSERT_NOT_NULL(document);

    nmo_object_id_t fold_nodes[] = {
        4166u, 4140u, 4147u, 4157u, 4165u,
        4153u, 4151u, 4155u, 4143u, 4145u,
    };
    nmo_guid_t fold_guid = nmo_guid_parse("42414C07-10000007");
    nmo_behavior_fold_desc_t fold = {
        .parent_id = 4692u,
        .node_ids = fold_nodes,
        .node_count = sizeof(fold_nodes) / sizeof(fold_nodes[0]),
        .anchor_id = 4166u,
        .block_guid = fold_guid,
        .name = "Plan Fold Small Graph",
        .block_version = 65536u,
        .preserve_boundary = true,
        .interface_mode = NMO_BEHAVIOR_FOLD_INTERFACE_PRESERVE,
    };

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_fold(plan, &fold));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_OK, report.operations[0].status);
    ASSERT_EQ(4166u, report.operations[0].result_id);

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_object_t *anchor = nmo_object_repository_find_by_id(repo, 4166u);
    nmo_behavior_state_t *state = anchor
        ? (nmo_behavior_state_t *)nmo_object_get_state(anchor)
        : NULL;
    ASSERT_NOT_NULL(state);
    ASSERT_TRUE(nmo_guid_equals(fold_guid, state->block_guid));
    ASSERT_NULL(nmo_object_repository_find_by_id(repo, 4140u));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    nmo_document_internal_close_with_context(ctx, document);
}

TEST(edit_plan, executor_fold_dry_run_rolls_back) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_context_t *ctx = nmo_context_create(
        &(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document =
        nmo_document_internal_load(ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    ASSERT_NOT_NULL(document);

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_object_t *anchor = nmo_object_repository_find_by_id(repo, 4166u);
    nmo_behavior_state_t *anchor_state = anchor
        ? (nmo_behavior_state_t *)nmo_object_get_state(anchor)
        : NULL;
    ASSERT_NOT_NULL(anchor_state);
    nmo_guid_t original_guid = anchor_state->block_guid;

    nmo_object_id_t fold_nodes[] = {
        4166u, 4140u, 4147u, 4157u, 4165u,
        4153u, 4151u, 4155u, 4143u, 4145u,
    };
    nmo_behavior_fold_desc_t fold = {
        .parent_id = 4692u,
        .node_ids = fold_nodes,
        .node_count = sizeof(fold_nodes) / sizeof(fold_nodes[0]),
        .anchor_id = 4166u,
        .block_guid = nmo_guid_parse("42414C07-10000007"),
        .name = "Plan Fold Dry Run",
        .block_version = 65536u,
        .preserve_boundary = true,
        .interface_mode = NMO_BEHAVIOR_FOLD_INTERFACE_PRESERVE,
    };
    nmo_edit_executor_options_t options =
        nmo_edit_executor_options_default();
    options.dry_run = true;

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_fold(plan, &fold));

    ASSERT_EQ(NMO_OK,
              nmo_edit_executor_execute(document, plan, &options, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_TRUE(report.dry_run);
    ASSERT_EQ(NMO_OK, report.operations[0].status);
    ASSERT_EQ(4166u, report.operations[0].result_id);
    ASSERT_TRUE(nmo_guid_equals(original_guid, anchor_state->block_guid));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, 4140u));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    nmo_document_internal_close_with_context(ctx, document);
}

TEST(edit_plan, executor_fold_dry_run_reports_semantic_risks) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_context_t *ctx = nmo_context_create(
        &(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document =
        nmo_document_internal_load(ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    ASSERT_NOT_NULL(document);

    nmo_object_id_t fold_nodes[] = {237u, 358u};
    nmo_behavior_fold_desc_t fold = {
        .parent_id = 363u,
        .node_ids = fold_nodes,
        .node_count = sizeof(fold_nodes) / sizeof(fold_nodes[0]),
        .anchor_id = 358u,
        .block_guid = nmo_guid_parse("42414C02-10000002"),
        .name = "Plan Risky Fold",
        .block_version = 65536u,
        .preserve_boundary = false,
        .interface_mode = NMO_BEHAVIOR_FOLD_INTERFACE_PRESERVE,
    };
    nmo_edit_executor_options_t options =
        nmo_edit_executor_options_default();
    options.dry_run = true;

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_fold(plan, &fold));

    ASSERT_EQ(NMO_OK,
              nmo_edit_executor_execute(document, plan, &options, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_TRUE(report.semantic_risk_count > 0u);
    bool found_shared = false;
    for (size_t i = 0; i < report.semantic_risk_count; ++i) {
        if (report.semantic_risks[i].code &&
            strcmp(report.semantic_risks[i].code, "shared_parameter") == 0) {
            found_shared = true;
        }
    }
    ASSERT_TRUE(found_shared);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    nmo_document_internal_close_with_context(ctx, document);
}

TEST(edit_plan, array_sizing_checks_counts_and_growth_before_allocation)
{
    const size_t width = sizeof(nmo_edit_op_t);
    const size_t limit = SIZE_MAX / width;
    size_t total;
    ASSERT_TRUE(nmo_array_checked_count(0, 0, width, &total));
    ASSERT_EQ(0u, total);
    ASSERT_TRUE(nmo_array_checked_count(limit - 1u, 1u, width, &total));
    ASSERT_EQ(limit, total);
    ASSERT_TRUE(!nmo_array_checked_count(limit, 1u, width, &total));
    ASSERT_TRUE(!nmo_array_checked_count(SIZE_MAX, 1u, width, &total));
    ASSERT_EQ(limit, total);
    ASSERT_EQ(8u, nmo_array_growth_capacity(0u, 1u, width));
    ASSERT_EQ(32u, nmo_array_growth_capacity(8u, 17u, width));
    ASSERT_EQ(limit, nmo_array_growth_capacity(limit - 1u, limit, width));
}

TEST(edit_plan, append_and_clone_preserve_plan_on_size_rejection)
{
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_operation(plan, 42u));
    nmo_edit_op_t *original = plan->ops;
    size_t capacity = plan->capacity;
    size_t limit = SIZE_MAX / sizeof(*original);

    /* Supply only the boundary count. Rejection must precede any array access. */
    plan->count = limit;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_edit_plan_add_remove_operation(plan, 43u));
    ASSERT_EQ(limit, plan->count);
    plan->count = limit + 1u;
    nmo_edit_plan_t *clone = NULL;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_edit_plan_clone(plan, &clone));
    ASSERT_NULL(clone);
    ASSERT_EQ(limit + 1u, plan->count);
    ASSERT_TRUE(original == plan->ops);
    ASSERT_EQ(capacity, plan->capacity);
    ASSERT_EQ(42u, original[0].primary_id);

    plan->count = 1u;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_operation(plan, 43u));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_clone(plan, &clone));
    ASSERT_EQ(43u, clone->ops[1].primary_id);
    nmo_edit_plan_destroy(clone);
    nmo_edit_plan_destroy(plan);
}

TEST(edit_plan, report_rejects_unrepresentable_operation_indices)
{
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_operation_handle(&report, 0, "first", 11u));
    nmo_edit_operation_result_t *original = report.operations;
    const size_t indices[] = {SIZE_MAX / sizeof(*original), SIZE_MAX};
    for (size_t i = 0; i < sizeof(indices) / sizeof(indices[0]); ++i) {
        ASSERT_EQ(NMO_ERR_NOMEM, nmo_edit_report_add_operation_handle(&report, indices[i],
                                                                      "later", 22u));
        ASSERT_TRUE(report.operations == original);
        ASSERT_EQ(1u, report.operation_count);
        ASSERT_EQ(1u, original->handle_count);
        ASSERT_STR_EQ("first", original->handles[0].name);
    }
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_operation_handle(&report, 1u, "later", 22u));
    ASSERT_EQ(22u, report.operations[1].handles[0].id);
    nmo_edit_report_dispose(&report);
}

static size_t merge_allocations_left;

static void *merge_alloc_until_failure(size_t size)
{
    if (merge_allocations_left == 0u) {
        return NULL;
    }
    --merge_allocations_left;
    return malloc(size);
}

static void fill_merge_report(nmo_edit_report_t *report, nmo_object_id_t id, const char *name)
{
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(report));
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_operation_handle(report, 0, name, id));
    ASSERT_EQ(NMO_OK, edit_report_set_operation_diagnostic(report, 0, "code", name));
    nmo_edit_op_kind_t kind = NMO_EDIT_OP_ADD_NODE;
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_changed_object(report, id, kind, "changed"));
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_created_object(report, id, kind, "created"));
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_deleted_object(report, id, kind, "deleted"));
    nmo_behavior_semantic_risk_t risk = {.object_id = id, .code = "risk"};
    ASSERT_EQ(NMO_OK, nmo_edit_report_merge_semantic_risks(report, &risk, 1));
    ASSERT_EQ(NMO_OK, nmo_edit_report_set_output_path(report, name));
}

static void check_merge_record(const nmo_edit_report_t *report, size_t index,
                               nmo_object_id_t id, const char *name)
{
    const nmo_edit_operation_result_t *op = &report->operations[index];
    ASSERT_EQ(1u, op->handle_count);
    ASSERT_EQ(id, op->handles[0].id);
    ASSERT_STR_EQ(name, op->handles[0].name);
    ASSERT_STR_EQ("code", op->diagnostic_code);
    ASSERT_STR_EQ(name, op->diagnostic_message);
    ASSERT_EQ(id, report->changed_objects[index].id);
    ASSERT_EQ(id, report->created_objects[index].id);
    ASSERT_EQ(id, report->deleted_objects[index].id);
    ASSERT_EQ(id, report->semantic_risks[index].object_id);
}

static void check_failed_merge(size_t failure_index, bool retry)
{
    nmo_edit_report_t into, from;
    fill_merge_report(&into, 11u, "first");
    fill_merge_report(&from, 22u, "second");
    into.ok = true;
    from.status = NMO_ERR_INVALID_ARGUMENT;
    from.validation.final_status = NMO_ERR_INVALID_STATE;
    from.dry_run = true;
    nmo_probe_selector_candidate_t candidate = {.node_id = 22u};
    ASSERT_EQ(NMO_OK, nmo_probe_selector_result_add_candidate(&from.probe_selector_analysis,
                                                              &candidate));
    from.has_probe_selector_analysis = true;

    unsigned char saved_into[sizeof(into)], saved_from[sizeof(from)];
    memcpy(saved_into, &into, sizeof(into));
    memcpy(saved_from, &from, sizeof(from));
    merge_allocations_left = failure_index;
    ASSERT_EQ(NMO_ERR_NOMEM, edit_report_merge_with_alloc(&into, &from, merge_alloc_until_failure));
    ASSERT_EQ(0u, merge_allocations_left);
    ASSERT_EQ(0, memcmp(saved_into, &into, sizeof(into)));
    ASSERT_EQ(0, memcmp(saved_from, &from, sizeof(from)));
    check_merge_record(&into, 0, 11u, "first");
    check_merge_record(&from, 0, 22u, "second");
    ASSERT_STR_EQ("second", from.output_path);
    ASSERT_EQ(22u, from.probe_selector_analysis.candidates[0].node_id);

    if (retry) {
        ASSERT_EQ(NMO_OK, nmo_edit_report_merge(&into, &from));
        nmo_edit_report_t empty;
        ASSERT_EQ(NMO_OK, nmo_edit_report_init(&empty));
        ASSERT_EQ(0, memcmp(&empty, &from, sizeof(from)));
    }
    /* The script runner disposes the later pass immediately, including on failure. */
    nmo_edit_report_dispose(&from);
    check_merge_record(&into, 0, 11u, "first");
    ASSERT_STR_EQ("first", into.output_path);
    if (retry) {
        ASSERT_EQ(2u, into.operation_count);
        ASSERT_EQ(2u, into.changed_object_count);
        ASSERT_EQ(2u, into.created_object_count);
        ASSERT_EQ(2u, into.deleted_object_count);
        ASSERT_EQ(2u, into.semantic_risk_count);
        check_merge_record(&into, 1, 22u, "second");
        ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, into.status);
        ASSERT_EQ(NMO_ERR_INVALID_STATE, into.validation.final_status);
        ASSERT_TRUE(!into.ok && into.dry_run);
        ASSERT_TRUE(into.has_probe_selector_analysis);
        ASSERT_EQ(22u, into.probe_selector_analysis.candidates[0].node_id);
    }
    nmo_edit_report_dispose(&into);
}

TEST(edit_plan, report_merge_is_atomic_at_each_allocation)
{
    for (size_t i = 0; i < 5u; ++i) {
        check_failed_merge(i, false);
        check_failed_merge(i, true);
    }
}

TEST(edit_plan, report_merge_rejects_alias_and_unrepresentable_sizes)
{
    nmo_edit_report_t into, from;
    fill_merge_report(&into, 1u, "first");
    fill_merge_report(&from, 2u, "second");
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_edit_report_merge(&into, &into));
    /* Synthetic counts exercise both byte and count overflow before the copy. */
    const size_t counts[] = {SIZE_MAX / sizeof(*from.semantic_risks), SIZE_MAX};
    for (size_t i = 0; i < sizeof(counts) / sizeof(counts[0]); ++i) {
        from.semantic_risk_count = counts[i];
        ASSERT_EQ(NMO_ERR_NOMEM, nmo_edit_report_merge(&into, &from));
        ASSERT_EQ(counts[i], from.semantic_risk_count);
        ASSERT_EQ(1u, into.semantic_risk_count);
        check_merge_record(&into, 0, 1u, "first");
        check_merge_record(&from, 0, 2u, "second");
    }
    from.semantic_risk_count = 1u;
    nmo_edit_report_dispose(&from);
    nmo_edit_report_dispose(&into);
}

TEST(edit_plan, report_semantic_risk_merge_deduplicates) {
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));

    nmo_behavior_semantic_risk_t risks[] = {
        {
            .severity = NMO_BEHAVIOR_SEMANTIC_RISK_WARN,
            .code = "message_flow",
            .message = "Selected behavior participates in message send/wait flow",
            .object_id = 2233u,
        },
        {
            .severity = NMO_BEHAVIOR_SEMANTIC_RISK_WARN,
            .code = "message_flow",
            .message = "Selected behavior participates in message send/wait flow",
            .object_id = 2233u,
        },
        {
            .severity = NMO_BEHAVIOR_SEMANTIC_RISK_WARN,
            .code = "activation_delay",
            .message = "Boundary control link preserves activation delay",
            .object_id = 1001u,
        },
    };

    ASSERT_EQ(NMO_OK, nmo_edit_report_merge_semantic_risks(
                          &report, risks, sizeof(risks) / sizeof(risks[0])));
    ASSERT_EQ(NMO_OK, nmo_edit_report_merge_semantic_risks(
                          &report, risks, sizeof(risks) / sizeof(risks[0])));

    ASSERT_EQ(2u, report.semantic_risk_count);
    ASSERT_STR_EQ("message_flow", report.semantic_risks[0].code);
    ASSERT_STR_EQ("activation_delay", report.semantic_risks[1].code);

    nmo_edit_report_dispose(&report);
}

TEST(edit_plan, executor_merges_edit_plan_semantic_validation) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_context_t *ctx = nmo_context_create(
        &(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document =
        nmo_document_internal_load(ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    ASSERT_NOT_NULL(document);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    nmo_behavior_replace_bb_desc_t replace = {
        .behavior_id = 2233u,
        .block_guid = nmo_guid_parse("42414C07-10000007"),
        .name = "Semantic Validator Replace",
        .block_version = 65536u,
        .preserve_links = true,
        .preserve_params = true,
    };
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_replace_bb(plan, &replace));

    nmo_edit_executor_options_t options = nmo_edit_executor_options_default();
    options.dry_run = true;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK,
              nmo_edit_executor_execute(document, plan, &options, &report));

    bool saw_message_risk = false;
    for (size_t i = 0; i < report.semantic_risk_count; ++i) {
        if (report.semantic_risks[i].code != NULL &&
            strcmp(report.semantic_risks[i].code, "message_flow") == 0 &&
            report.semantic_risks[i].object_id == 2233u) {
            saw_message_risk = true;
        }
    }
    ASSERT_TRUE(saw_message_risk);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    nmo_document_internal_close_with_context(ctx, document);
}

TEST(edit_plan, executor_reports_generic_activation_delay_risk) {
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document =
        nmo_document_internal_load(ctx, NMO_TEST_DATA_FILE("Nop.cmo"));
    ASSERT_NOT_NULL(document);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_behavior_link(
                  plan, 6u, 5u, NULL, 2u, NULL, 7u));

    nmo_edit_executor_options_t options = nmo_edit_executor_options_default();
    options.dry_run = true;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK,
              nmo_edit_executor_execute(document, plan, &options, &report));

    bool saw_delay_risk = false;
    for (size_t i = 0; i < report.semantic_risk_count; ++i) {
        if (report.semantic_risks[i].code != NULL &&
            strcmp(report.semantic_risks[i].code, "activation_delay") == 0) {
            saw_delay_risk = true;
        }
    }
    ASSERT_TRUE(saw_delay_risk);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    nmo_document_internal_close_with_context(ctx, document);
}

TEST(edit_plan, executor_fold_failure_reports_operation_diagnostic) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_context_t *ctx = nmo_context_create(
        &(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document =
        nmo_document_internal_load(ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    ASSERT_NOT_NULL(document);

    nmo_object_id_t fold_nodes[] = {2364u, 2208u};
    nmo_behavior_fold_map_t input_maps[] = {
        {
            .kind = NMO_BEHAVIOR_FOLD_MAP_INPUT,
            .old_index = 0u,
            .new_index = 0u,
        },
        {
            .kind = NMO_BEHAVIOR_FOLD_MAP_INPUT,
            .old_index = 1u,
            .new_index = 1u,
        },
    };
    nmo_behavior_fold_desc_t fold = {
        .parent_id = 4692u,
        .node_ids = fold_nodes,
        .node_count = sizeof(fold_nodes) / sizeof(fold_nodes[0]),
        .anchor_id = 2364u,
        .block_guid = nmo_guid_parse("42414C07-10000007"),
        .name = "Plan Unclosed Fold",
        .block_version = 65536u,
        .preserve_boundary = true,
        .input_maps = input_maps,
        .input_map_count = sizeof(input_maps) / sizeof(input_maps[0]),
        .interface_mode = NMO_BEHAVIOR_FOLD_INTERFACE_PRESERVE,
    };

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_fold(plan, &fold));

    ASSERT_NE(NMO_OK, nmo_edit_executor_execute(document, plan, NULL, &report));
    ASSERT_FALSE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_STR_EQ("selection_not_closed", report.operations[0].diagnostic_code);
    ASSERT_STR_CONTAINS(report.operations[0].diagnostic_message,
                        "must include child behavior");

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    nmo_document_internal_close_with_context(ctx, document);
}

TEST(edit_plan, stores_probe_selector_analysis_metadata) {
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));

    nmo_probe_selector_result_t analysis;
    nmo_probe_selector_result_init(&analysis);
    analysis.mode = NMO_PROBE_SELECTOR_MODE_EXPLICIT_OPERATION;
    analysis.status = NMO_PROBE_SELECTOR_STATUS_SELECTED;
    analysis.selected_operation_id = 3791u;
    analysis.selected_link_id = 3780u;
    analysis.safe_insertion.selected = true;
    analysis.safe_insertion.selected_operation_id = 3791u;
    analysis.safe_insertion.remove_link_id = 3780u;
    analysis.safe_insertion.insert_from_io_id = 3779u;
    analysis.safe_insertion.insert_to_io_id = 3781u;
    analysis.safe_insertion.has_preserved_delay = true;
    analysis.safe_insertion.preserved_delay = 3u;
    ASSERT_EQ(NMO_OK,
              nmo_probe_selector_result_add_candidate(
                  &analysis,
                  &(nmo_probe_selector_candidate_t){
                      .operation_id = 3791u,
                      .link_id = 3780u,
                      .boundary_behavior_id = 3798u,
                      .source_parameter_id = 3789u,
                      .value_parameter_id = 3790u,
                      .dataarray_id = 6067u,
                      .column_type_guid = CKPGUID_STRING,
                      .confidence = 0.85,
                      .role = NMO_PROBE_CANDIDATE_DATA_WRITE_OPERATION,
                  }));

    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_set_probe_selector_analysis(plan, &analysis));

    const nmo_probe_selector_result_t *stored =
        nmo_edit_plan_get_probe_selector_analysis(plan);
    ASSERT_NOT_NULL(stored);
    ASSERT_EQ(NMO_PROBE_SELECTOR_MODE_EXPLICIT_OPERATION, stored->mode);
    ASSERT_EQ(NMO_PROBE_SELECTOR_STATUS_SELECTED, stored->status);
    ASSERT_EQ(1u, stored->candidate_count);
    ASSERT_EQ(3791u, stored->candidates[0].operation_id);
    ASSERT_EQ(6067u, stored->candidates[0].dataarray_id);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_STRING,
                                stored->candidates[0].column_type_guid));
    ASSERT_TRUE(stored->safe_insertion.selected);
    ASSERT_EQ(3u, stored->safe_insertion.preserved_delay);

    nmo_edit_plan_t *clone = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_clone(plan, &clone));
    const nmo_probe_selector_result_t *cloned =
        nmo_edit_plan_get_probe_selector_analysis(clone);
    ASSERT_NOT_NULL(cloned);
    ASSERT_EQ(1u, cloned->candidate_count);
    ASSERT_EQ(3789u, cloned->candidates[0].source_parameter_id);
    ASSERT_EQ(3790u, cloned->candidates[0].value_parameter_id);

    nmo_edit_plan_destroy(clone);
    nmo_probe_analysis_dispose(&analysis);
    nmo_edit_plan_destroy(plan);
}

TEST(edit_plan, report_preserves_changed_object_capacity_across_appends_and_merges) {
    nmo_edit_report_t report;
    nmo_edit_report_t merged;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&merged));

    for (uint32_t i = 1u; i <= 2000u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_edit_report_add_changed_object(
                              &report, (nmo_object_id_t)i, NMO_EDIT_OP_SET_PARAMETER_VALUE,
                              "parameter"));
    }
    ASSERT_EQ(2000u, report.changed_object_count);
    ASSERT_TRUE(report.changed_object_capacity_shift >= 11u);
    ASSERT_EQ(2000u, report.changed_objects[1999].id);

    for (uint32_t i = 2001u; i <= 2010u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_edit_report_add_changed_object(
                              &merged, (nmo_object_id_t)i, NMO_EDIT_OP_SET_PARAMETER_VALUE,
                              "parameter"));
    }
    ASSERT_EQ(NMO_OK, nmo_edit_report_merge(&report, &merged));
    ASSERT_EQ(2010u, report.changed_object_count);
    ASSERT_EQ(0u, report.changed_object_capacity_shift);

    ASSERT_EQ(NMO_OK, nmo_edit_report_add_changed_object(
                          &report, 2011u, NMO_EDIT_OP_SET_PARAMETER_VALUE, "parameter"));
    ASSERT_EQ(2011u, report.changed_object_count);
    ASSERT_TRUE(report.changed_object_capacity_shift >= 11u);
    ASSERT_EQ(2011u, report.changed_objects[2010].id);

    nmo_edit_report_dispose(&report);
}

TEST(edit_plan, executor_exact_structure_custom_bb_target_and_object_array_json) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t host_id = 0u, target_obj_id = 0u, obj_a_id = 0u, obj_b_id = 0u;
    create_object_or_fail(fixture.document, NMO_CID_BEOBJECT, "Dispatcher", &host_id);
    create_object_or_fail(fixture.document, NMO_CID_3DOBJECT, "Platform", &target_obj_id);
    create_object_or_fail(fixture.document, NMO_CID_3DOBJECT, "ItemA", &obj_a_id);
    create_object_or_fail(fixture.document, NMO_CID_3DOBJECT, "ItemB", &obj_b_id);

    char json[4096];
    snprintf(
        json,
        sizeof(json),
        "{"
        "\"version\": 2,"
        "\"operations\": ["
        "  {\"op\": \"add_graph\", \"behavior_id\": %u, \"name\": \"CustomGraph\"},"
        "  {\"op\": \"add_node\", \"behavior_operation\": 1, \"behavior_handle\": \"node\","
        "   \"guid\": \"{11223344-55667788}\", \"name\": \"CustomPluginBB\", \"exact_structure\": true},"
        "  {\"op\": \"set_attributes\", \"target_operation\": 2, \"target_handle\": \"node\","
        "   \"kind\": \"behavior\", \"flags\": %u, \"compatible_class\": %u, \"block_version\": 131072},"
        "  {\"op\": \"add_io\", \"behavior_operation\": 2, \"behavior_handle\": \"node\","
        "   \"kind\": \"input\", \"name\": \"In\"},"
        "  {\"op\": \"add_parameter\", \"owner_operation\": 2, \"owner_handle\": \"node\","
        "   \"kind\": \"target\", \"type_guid\": \"{5B8A05D5-31EA28D4}\", \"name\": \"Target\"},"
        "  {\"op\": \"add_parameter\", \"owner_operation\": 1, \"owner_handle\": \"node\","
        "   \"kind\": \"local\", \"type_guid\": \"{5B8A05D5-31EA28D4}\", \"name\": \"TargetRef\"},"
        "  {\"op\": \"set_parameter_object\", \"parameter_operation\": 6, \"parameter_handle\": \"parameter\","
        "   \"object_id\": %u},"
        "  {\"op\": \"connect_parameter\", \"source_operation\": 6, \"source_handle\": \"parameter\","
        "   \"target_operation\": 5, \"target_handle\": \"parameter\"},"
        "  {\"op\": \"add_parameter\", \"owner_operation\": 1, \"owner_handle\": \"node\","
        "   \"kind\": \"local\", \"type_guid\": \"{71DF7142-C437133A}\", \"name\": \"Objects\"},"
        "  {\"op\": \"set_parameter_value\", \"parameter_operation\": 9, \"parameter_handle\": \"parameter\","
        "   \"value\": \"%u,%u\"}"
        "]"
        "}",
        (unsigned)host_id,
        (unsigned)(CKBEHAVIOR_BUILDINGBLOCK | CKBEHAVIOR_USEFUNCTION | CKBEHAVIOR_TARGETABLE),
        (unsigned)NMO_CID_3DOBJECT,
        (unsigned)target_obj_id,
        (unsigned)obj_a_id,
        (unsigned)obj_b_id);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_json_read(json, strlen(json), &plan));
    ASSERT_NOT_NULL(plan);

    /* Semantic validation must accept exact_structure unknown BB GUIDs and target inputs */
    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK, nmo_semantic_validate_edit_plan(fixture.document, plan, &risks, &risk_count));
    for (size_t i = 0u; i < risk_count; ++i) {
        ASSERT_NE(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, risks[i].severity);
    }
    nmo_semantic_risks_free(risks);

    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));

    /* Check custom BB node created with exact ports & target parameter */
    ASSERT_EQ(10u, report.operation_count);
    nmo_object_id_t bb_id = report.operations[1].result_id;
    nmo_object_id_t arr_param_id = report.operations[8].result_id;
    ASSERT_NE(0u, bb_id);
    ASSERT_NE(0u, arr_param_id);

    nmo_object_t *bb_obj = nmo_object_repository_find_by_id(fixture.repo, bb_id);
    ASSERT_NOT_NULL(bb_obj);
    const nmo_behavior_state_t *bb = (const nmo_behavior_state_t *)nmo_object_get_state(bb_obj);
    ASSERT_EQ(1u, bb->inputs.count);
    ASSERT_EQ(0u, bb->outputs.count);
    ASSERT_EQ(131072u, bb->block_version);
    ASSERT_NE(0u, nmo_behavior_target_parameter_id(bb));

    nmo_object_t *arr_obj = nmo_object_repository_find_by_id(fixture.repo, arr_param_id);
    ASSERT_NOT_NULL(arr_obj);
    const nmo_parameter_state_t *arr_param = nmo_parameter_get_state(arr_obj);
    ASSERT_EQ(CKPARAM_MODE_SUBCHUNK, arr_param->mode);
    ASSERT_NOT_NULL(arr_param->subchunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(arr_param->subchunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(arr_param->subchunk, CK_PARAM_OBJARRAY_ID));
    int32_t elem_count = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(arr_param->subchunk, &elem_count));
    ASSERT_EQ(2, elem_count);
    nmo_object_id_t first_id = 0u, second_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(arr_param->subchunk, &first_id));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(arr_param->subchunk, &second_id));
    ASSERT_EQ(obj_a_id, first_id);
    ASSERT_EQ(obj_b_id, second_id);

    /* Verify empty OBJECTARRAY, invalid token rejection, and full rollback restoration */
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(fixture.document, "objarray_rollback", &edit));
    const nmo_chunk_t *orig_subchunk = arr_param->subchunk;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_object_edit_set_parameter_value_ex(edit, arr_param_id, "not_an_id", NULL));
    ASSERT_EQ(orig_subchunk, arr_param->subchunk);
    ASSERT_EQ(NMO_OK, nmo_object_edit_set_parameter_value_ex(edit, arr_param_id, "", NULL));
    ASSERT_EQ(CKPARAM_MODE_SUBCHUNK, arr_param->mode);
    ASSERT_NE(orig_subchunk, arr_param->subchunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(arr_param->subchunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(arr_param->subchunk, CK_PARAM_OBJARRAY_ID));
    elem_count = -1;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(arr_param->subchunk, &elem_count));
    ASSERT_EQ(0, elem_count);
    nmo_document_edit_rollback(edit);
    ASSERT_EQ(orig_subchunk, arr_param->subchunk);
    ASSERT_EQ(CKPARAM_MODE_SUBCHUNK, arr_param->mode);

    /* Also verify semantic validator treats shared input params as CKParameterIn */
    const char *shared_json =
        "{"
        "\"version\": 2,"
        "\"operations\": ["
        "  {\"op\": \"add_graph\", \"name\": \"SharedRoot\"},"
        "  {\"op\": \"add_parameter\", \"owner_operation\": 1, \"owner_handle\": \"node\","
        "   \"kind\": \"in\", \"type_guid\": \"{47884C3F-432C2C20}\", \"name\": \"OuterIn\"},"
        "  {\"op\": \"add_node\", \"behavior_operation\": 1, \"behavior_handle\": \"node\","
        "   \"guid\": \"{99887766-55443322}\", \"name\": \"InnerBB\", \"exact_structure\": true},"
        "  {\"op\": \"add_parameter\", \"owner_operation\": 3, \"owner_handle\": \"node\","
        "   \"kind\": \"shared\", \"type_guid\": \"{47884C3F-432C2C20}\", \"name\": \"InnerIn\"},"
        "  {\"op\": \"connect_parameter\", \"source_operation\": 2, \"source_handle\": \"parameter\","
        "   \"target_operation\": 4, \"target_handle\": \"parameter\"}"
        "]"
        "}";
    nmo_edit_plan_t *shared_plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_json_read(shared_json, strlen(shared_json), &shared_plan));
    risks = NULL;
    risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(fixture.document, shared_plan, &risks, &risk_count));
    for (size_t i = 0u; i < risk_count; ++i) {
        ASSERT_NE(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, risks[i].severity);
    }
    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(shared_plan);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(edit_plan, stores_parameter_value_ops);
REGISTER_TEST(edit_plan, stores_full_script_edit_ops_and_clones_plan);
REGISTER_TEST(edit_plan, report_dispose_releases_schema_v2_arrays);
REGISTER_TEST(edit_plan, report_preserves_distinct_impact_roles);
REGISTER_TEST(edit_plan, report_owns_schema_v2_output_path);
REGISTER_TEST(edit_plan, executor_commits_parameter_value_plan);
REGISTER_TEST(edit_plan, executor_rejects_truncated_manager_counts);
REGISTER_TEST(edit_plan, executor_rejects_invalid_manager_identifier_links);
REGISTER_TEST(edit_plan, executor_rejects_cross_section_manager_strings);
REGISTER_TEST(edit_plan, executor_report_carries_probe_selector_analysis);
REGISTER_TEST(edit_plan, executor_rolls_back_failed_plan);
REGISTER_TEST(edit_plan, executor_rolls_back_created_handle_chain_failure);
REGISTER_TEST(edit_plan, executor_rolls_back_output_destination_and_grown_value);
REGISTER_TEST(edit_plan, executor_adds_moves_and_removes_scripts);
REGISTER_TEST(edit_plan, executor_dry_run_reports_without_persisting);
REGISTER_TEST(edit_plan, executor_writes_manager_parameter_values);
REGISTER_TEST(edit_plan, executor_writes_display_formatted_manager_parameter_values);
REGISTER_TEST(edit_plan, executor_resizes_typed_parameter_values_when_requested);
REGISTER_TEST(edit_plan, executor_rejects_truncated_typed_parameter_values_without_resize);
REGISTER_TEST(edit_plan, executor_writes_object_reference_display_values);
REGISTER_TEST(edit_plan, executor_adds_node_with_created_object_report);
REGISTER_TEST(edit_plan, executor_materializes_building_block_defaults);
REGISTER_TEST(edit_plan, executor_materializes_targetable_beobject_target);
REGISTER_TEST(edit_plan, executor_materializes_common_building_block_prototypes);
REGISTER_TEST(edit_plan, executor_matches_authored_2d_text_golden_shape);
REGISTER_TEST(edit_plan, executor_resolves_symbolic_message_default_from_manager_data);
REGISTER_TEST(edit_plan, executor_creates_missing_symbolic_message_default_when_opted_in);
REGISTER_TEST(edit_plan, executor_resolves_parameter_value_from_prior_handle);
REGISTER_TEST(edit_plan, executor_materializes_input_source_for_handle_value);
REGISTER_TEST(edit_plan, executor_materializes_input_source_for_handle_bytes);
REGISTER_TEST(edit_plan, executor_connects_parameter_to_prior_node_handle);
REGISTER_TEST(edit_plan, executor_wires_graph_through_handles_only);
REGISTER_TEST(edit_plan, executor_resolves_behavior_link_io_handles);
REGISTER_TEST(edit_plan, executor_reports_remove_node_detached_link_impact);
REGISTER_TEST(edit_plan, executor_reports_remove_node_parameter_edge_impact);
REGISTER_TEST(edit_plan, executor_detaches_removed_node_parameter_edges);
REGISTER_TEST(edit_plan, executor_reports_nested_removed_node_impact);
REGISTER_TEST(edit_plan, executor_reports_nested_removed_node_parameter_impact);
REGISTER_TEST(edit_plan, executor_reports_removed_node_operation_impact);
REGISTER_TEST(edit_plan, executor_reports_removed_node_control_link_impact);
REGISTER_TEST(edit_plan, executor_deletes_nested_removed_node_operations);
REGISTER_TEST(edit_plan, executor_detaches_nested_removed_node_control_links);
REGISTER_TEST(edit_plan, executor_reports_add_operation_slot_parameter_impact);
REGISTER_TEST(edit_plan, executor_reports_rewire_operation_slot_parameter_impact);
REGISTER_TEST(edit_plan, executor_reports_remove_parameter_operation_slot_impact);
REGISTER_TEST(edit_plan, executor_reports_remove_parameter_edge_impact);
REGISTER_TEST(edit_plan, executor_runs_script_ops_and_records_validation);
REGISTER_TEST(edit_plan, executor_reports_explicit_dataarray_cell_values);
REGISTER_TEST(edit_plan, executor_reports_explicit_behavior_interface_policy);
REGISTER_TEST(edit_plan, executor_reports_explicit_behavior_link_delay);
REGISTER_TEST(edit_plan, executor_reports_explicit_parameter_operation_removal);
REGISTER_TEST(edit_plan, executor_detaches_explicit_parameter_connections);
REGISTER_TEST(edit_plan, executor_replaces_leaf_bb_in_transaction);
REGISTER_TEST(edit_plan, executor_replace_bb_dry_run_rolls_back);
REGISTER_TEST(edit_plan, executor_folds_closed_graph_in_transaction);
REGISTER_TEST(edit_plan, executor_fold_dry_run_rolls_back);
REGISTER_TEST(edit_plan, executor_fold_dry_run_reports_semantic_risks);
REGISTER_TEST(edit_plan, array_sizing_checks_counts_and_growth_before_allocation);
REGISTER_TEST(edit_plan, append_and_clone_preserve_plan_on_size_rejection);
REGISTER_TEST(edit_plan, report_rejects_unrepresentable_operation_indices);
REGISTER_TEST(edit_plan, report_merge_is_atomic_at_each_allocation);
REGISTER_TEST(edit_plan, report_merge_rejects_alias_and_unrepresentable_sizes);
REGISTER_TEST(edit_plan, report_semantic_risk_merge_deduplicates);
REGISTER_TEST(edit_plan, executor_merges_edit_plan_semantic_validation);
REGISTER_TEST(edit_plan, executor_reports_generic_activation_delay_risk);
REGISTER_TEST(edit_plan, executor_fold_failure_reports_operation_diagnostic);
REGISTER_TEST(edit_plan, stores_probe_selector_analysis_metadata);
REGISTER_TEST(edit_plan, report_preserves_changed_object_capacity_across_appends_and_merges);
REGISTER_TEST(edit_plan, executor_exact_structure_custom_bb_target_and_object_array_json);
TEST_MAIN_END()

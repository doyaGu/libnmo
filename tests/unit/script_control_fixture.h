#ifndef NMO_TEST_SCRIPT_CONTROL_FIXTURE_H
#define NMO_TEST_SCRIPT_CONTROL_FIXTURE_H

#include "test_framework.h"
#include "../../src/document/document_internal.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_behaviorio_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_statesave_ids.h"

#include <string.h>

static void create_object_or_fail(nmo_document_t *document,
                                  nmo_class_id_t class_id,
                                  const char *name,
                                  nmo_object_id_t *out_id)
{
    ASSERT_EQ(NMO_OK,
              nmo_document_internal_create_object(
                  document, class_id, name, (nmo_guid_t){0, 0}, out_id, NULL));
    ASSERT_TRUE(*out_id != 0);
}

typedef struct script_control_fixture {
    nmo_object_id_t root_behavior_id;
    nmo_object_id_t source_behavior_id;
    nmo_object_id_t target_behavior_id;
    nmo_object_id_t root_input_id;
    nmo_object_id_t root_output_id;
    nmo_object_id_t source_output_id;
    nmo_object_id_t target_input_id;
} script_control_fixture_t;

static void set_io_direction_or_fail(nmo_document_t *document,
                                     nmo_object_id_t io_id,
                                     uint32_t flags)
{
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_object_t *io_obj = repo ? nmo_object_repository_find_by_id(repo, io_id) : NULL;
    nmo_behaviorio_state_t *io_state = io_obj
        ? (nmo_behaviorio_state_t *)nmo_object_get_state(io_obj)
        : NULL;

    ASSERT_NOT_NULL(io_state);
    io_state->old_flags = 0u;
    if ((flags & CK_BEHAVIORIO_IN) != 0u) {
        io_state->old_flags |= NMO_BEHAVIORIO_OLD_IN;
    }
    if ((flags & CK_BEHAVIORIO_OUT) != 0u) {
        io_state->old_flags |= NMO_BEHAVIORIO_OLD_OUT;
    }
    if ((flags & CK_BEHAVIORIO_ACTIVE) != 0u) {
        io_state->old_flags |= NMO_BEHAVIORIO_OLD_ACTIVE;
    }
    io_state->has_flags = true;
}

static void setup_script_control_fixture(nmo_document_t *document,
                                         script_control_fixture_t *fixture)
{
    nmo_object_repository_t *repo = NULL;
    nmo_object_t *owner_obj = NULL;
    nmo_object_t *root_obj = NULL;
    nmo_object_t *source_obj = NULL;
    nmo_object_t *target_obj = NULL;
    nmo_beobject_state_t *owner_state = NULL;
    nmo_behavior_state_t *root_state = NULL;
    nmo_behavior_state_t *source_state = NULL;
    nmo_behavior_state_t *target_state = NULL;

    ASSERT_NOT_NULL(document);
    ASSERT_NOT_NULL(fixture);
    memset(fixture, 0, sizeof(*fixture));

    nmo_object_id_t owner_id = 0;

    create_object_or_fail(document, NMO_CID_3DENTITY, "Owner", &owner_id);
    create_object_or_fail(document, NMO_CID_BEHAVIOR, "Graph", &fixture->root_behavior_id);
    create_object_or_fail(document, NMO_CID_BEHAVIOR, "Source", &fixture->source_behavior_id);
    create_object_or_fail(document, NMO_CID_BEHAVIOR, "Target", &fixture->target_behavior_id);
    create_object_or_fail(document, NMO_CID_BEHAVIORIO, "Graph In", &fixture->root_input_id);
    create_object_or_fail(document, NMO_CID_BEHAVIORIO, "Graph Out", &fixture->root_output_id);
    create_object_or_fail(document, NMO_CID_BEHAVIORIO, "Source Out", &fixture->source_output_id);
    create_object_or_fail(document, NMO_CID_BEHAVIORIO, "Target In", &fixture->target_input_id);

    repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);
    owner_obj = nmo_object_repository_find_by_id(repo, owner_id);
    root_obj = nmo_object_repository_find_by_id(repo, fixture->root_behavior_id);
    source_obj = nmo_object_repository_find_by_id(repo, fixture->source_behavior_id);
    target_obj = nmo_object_repository_find_by_id(repo, fixture->target_behavior_id);
    ASSERT_NOT_NULL(owner_obj);
    ASSERT_NOT_NULL(root_obj);
    ASSERT_NOT_NULL(source_obj);
    ASSERT_NOT_NULL(target_obj);

    owner_state = (nmo_beobject_state_t *)nmo_object_get_state(owner_obj);
    root_state = (nmo_behavior_state_t *)nmo_object_get_state(root_obj);
    source_state = (nmo_behavior_state_t *)nmo_object_get_state(source_obj);
    target_state = (nmo_behavior_state_t *)nmo_object_get_state(target_obj);
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(root_state);
    ASSERT_NOT_NULL(source_state);
    ASSERT_NOT_NULL(target_state);

    ASSERT_EQ(NMO_OK,
              nmo_beobject_script_array_append(
                  &owner_state->scripts, fixture->root_behavior_id));
    ASSERT_EQ(NMO_OK,
              nmo_behavior_ref_array_append(&root_state->sub_behaviors,
                                            fixture->source_behavior_id, NULL));
    ASSERT_EQ(NMO_OK,
              nmo_behavior_ref_array_append(&root_state->sub_behaviors,
                                            fixture->target_behavior_id, NULL));
    ASSERT_EQ(NMO_OK,
              nmo_behavior_ref_array_append(
                  &root_state->inputs, fixture->root_input_id, NULL));
    ASSERT_EQ(NMO_OK,
              nmo_behavior_ref_array_append(
                  &root_state->outputs, fixture->root_output_id, NULL));
    ASSERT_EQ(NMO_OK,
              nmo_behavior_ref_array_append(
                  &source_state->outputs, fixture->source_output_id, NULL));
    ASSERT_EQ(NMO_OK,
              nmo_behavior_ref_array_append(
                  &target_state->inputs, fixture->target_input_id, NULL));

    root_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(root_state, owner_id);
    root_state->has_save_flags = true;
    root_state->save_flags |= CK_STATESAVE_BEHAVIORSUBBEHAV |
                              CK_STATESAVE_BEHAVIORINPUTS |
                              CK_STATESAVE_BEHAVIOROUTPUTS;

    nmo_behavior_set_owner_id(source_state, fixture->root_behavior_id);
    source_state->has_save_flags = true;
    source_state->save_flags |= CK_STATESAVE_BEHAVIOROUTPUTS;

    nmo_behavior_set_owner_id(target_state, fixture->root_behavior_id);
    target_state->has_save_flags = true;
    target_state->save_flags |= CK_STATESAVE_BEHAVIORINPUTS;

    set_io_direction_or_fail(document, fixture->root_input_id, CK_BEHAVIORIO_IN);
    set_io_direction_or_fail(document, fixture->root_output_id, CK_BEHAVIORIO_OUT);
    set_io_direction_or_fail(document, fixture->source_output_id, CK_BEHAVIORIO_OUT);
    set_io_direction_or_fail(document, fixture->target_input_id, CK_BEHAVIORIO_IN);
}

#endif

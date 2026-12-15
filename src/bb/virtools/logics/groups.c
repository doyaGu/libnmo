/**
 * @file groups.c
 * @brief Ports of the Logics/Groups building blocks, on the engine's groups.
 *
 * Each function does what the block's function in Logics.dll does (the
 * reference is the Ballanced source of the blocks, or the DLL where they
 * differ).
 */

#include "../../block_util.h"
#include "logics.h"
#include "engine/sdk/nmo_engine_object.h"

#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"

/* ---- Logics/Groups ---- */

static int bb_is_in_group(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t object = nmo_engine_block_get_input_object(b, 0);
    bb_deactivate_input(b, 0);
    nmo_object_id_t group = nmo_engine_block_get_input_object(b, 1);
    bool member = false;
    if (nmo_engine_object_is_derived_from(engine, object, NMO_CID_BEOBJECT)) {
        int32_t count = nmo_engine_group_count(engine, group);
        for (int32_t i = 0; !member && i < count; i++) {
            member = nmo_engine_group_object(engine, group, i) == object;
        }
    }
    bb_activate_output(b, member ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

static int bb_group_iterator(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t group = nmo_engine_block_get_input_object(b, 0);
    int32_t count = nmo_engine_group_count(engine, group);
    if (count < 0) {
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    /* The index is the Index output, or a local in the version without it */
    bool index_output = !nmo_guid_is_null(nmo_engine_block_output_parameter_type(b, 1));
    int32_t index = index_output ? bb_output_int(b, 1) : bb_local_int(b, 0, 0);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        index = 0;
    } else {
        bb_deactivate_input(b, 1);
        ++index;
    }
    if (index >= count) {
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    uint32_t element = (uint32_t)nmo_engine_group_object(engine, group, index);
    nmo_engine_block_set_output_value(b, 0, &element, sizeof(element));
    if (index_output) {
        bb_set_output_int(b, 1, index);
    } else {
        bb_set_local_int(b, 0, index);
    }
    bb_activate_output(b, 1);
    return NMO_ENGINE_BR_OK;
}

/* Add To Group: the target into the group (CKGroup::AddObject). */
static int bb_add_to_group(nmo_engine_block_t *b)
{
    nmo_object_id_t group = nmo_engine_block_get_input_object(b, 0);
    if (nmo_engine_group_count(nmo_engine_block_engine(b), group) < 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_engine_group_add(nmo_engine_block_engine(b), group, nmo_engine_block_target(b));
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * Fill Group By Class: the target group gets each object of the class (and
 * of the class after it, when that one derives from it), or of every class
 * deriving from it with Derived Classes. Only In Current Scene limits the
 * enumeration to scene members. Private objects are always excluded.
 */
static int bb_fill_group_by_class(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t group = nmo_engine_block_target(b);
    if (group == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    int32_t class_id = bb_input_int(b, 0, 0);
    bool derived = bb_input_int(b, 1, 0) != 0, in_scene = bb_input_int(b, 2, 1) != 0;
    nmo_engine_group_fill_by_class(engine, group, class_id, derived, in_scene);
    return NMO_ENGINE_BR_OK;
}

/* ============================================================================
 * Positions
 * ============================================================================ */

/*
 * Get Nearest In Group: the group's 3D entity nearest a point (of the
 * referential's space), the referential itself left out, and its distance.
 */
static int bb_get_nearest_in_group(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t group = nmo_engine_block_get_input_object(b, 0);
    int32_t count = nmo_engine_group_count(engine, group);
    if (count < 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_vector_t point;
    float xyz[3];
    bb_input_vector(b, 1, 0.0f, 0.0f, 0.0f, xyz);
    point = (nmo_vector_t){xyz[0], xyz[1], xyz[2]};
    nmo_object_id_t ref_id = nmo_engine_block_get_input_object(b, 2);
    nmo_engine_entity_transform_point(engine, ref_id, &point, false, &point);
    nmo_object_id_t none = 0;
    nmo_engine_block_set_output_value(b, 0, &none, sizeof(none));
    float distance;
    nmo_object_id_t nearest = nmo_engine_group_nearest_except(engine, group, count, point, ref_id, &distance);
    nmo_engine_block_set_output_value(b, 0, &nearest, sizeof(nearest));
    nmo_engine_block_set_output_value(b, 1, &distance, sizeof(distance));
    return NMO_ENGINE_BR_OK;
}

/* Add Object To Group (AddObjectToGroup): a parameter error without a group */
static int bb_add_object_to_group(nmo_engine_block_t *b)
{
    nmo_object_id_t group = nmo_engine_block_get_input_object(b, 0);
    if (group == 0 || nmo_engine_group_count(nmo_engine_block_engine(b), group) < 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_engine_group_add(nmo_engine_block_engine(b), group, nmo_engine_block_get_input_object(b, 1));
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Remove Object From Group (RemoveObjectFromGroup) */
static int bb_remove_object_from_group(nmo_engine_block_t *b)
{
    nmo_object_id_t group = nmo_engine_block_get_input_object(b, 0);
    if (group == 0 || nmo_engine_group_count(nmo_engine_block_engine(b), group) < 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_engine_group_remove(nmo_engine_block_engine(b), group, nmo_engine_block_get_input_object(b, 1));
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Remove From Group (RemoveFromGroup): the target leaves the group, after Out */
static int bb_remove_from_group(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t group = nmo_engine_block_get_input_object(b, 0);
    if (group == 0 || nmo_engine_group_count(nmo_engine_block_engine(b), group) < 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_engine_group_remove(nmo_engine_block_engine(b), group, nmo_engine_block_target(b));
    return NMO_ENGINE_BR_OK;
}

/* Group Clear (GroupClear): the target group, after Out */
static int bb_group_clear(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t group = nmo_engine_block_target(b);
    if (group == 0 || nmo_engine_group_count(nmo_engine_block_engine(b), group) < 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_engine_group_clear(nmo_engine_block_engine(b), group);
    return NMO_ENGINE_BR_OK;
}

/*
 * Group Operator (GroupOperator): for each pair of inputs, an operator
 * (CKUNION 1, CKINTERSECTION 2, CKSUBTRACTION 3) and a set, a group or an
 * attribute's holders, applied to the target group in order.
 */
static int bb_group_operator(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t group = nmo_engine_block_target(b);
    if (group == 0 || nmo_engine_group_count(engine, group) < 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    for (int i = 0; i + 1 < nmo_engine_block_input_parameter_count(b); i += 2) {
        int32_t op = bb_input_int(b, i, 0);
        nmo_guid_t set_type = nmo_engine_block_input_parameter_type(b, i + 1);
        bool by_group = nmo_guid_equals(set_type, CKPGUID_GROUP);
        if (!by_group && !nmo_guid_equals(set_type, CKPGUID_ATTRIBUTE)) {
            continue;
        }
        nmo_object_id_t other = by_group ? nmo_engine_block_get_input_object(b, i + 1) : 0;
        int32_t attribute = by_group ? -1 : bb_input_int(b, i + 1, -1);
        nmo_engine_group_combine(engine, group, op, by_group, other, attribute);
    }
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t logics_groups_blocks[] = {
    {NMO_GUID_INIT(0x6050252f, 0x3aa82d40), "Group Iterator", bb_group_iterator, NULL, NULL},
    {NMO_GUID_INIT(0x00024125, 0x785420ab), "Add To Group", bb_add_to_group, NULL, NULL},
    {NMO_GUID_INIT(0x69aa320b, 0x023829c7), "Add Object To Group", bb_add_object_to_group, NULL,
     NULL},
    {NMO_GUID_INIT(0x3c94747a, 0x50882825), "Remove Object From Group",
     bb_remove_object_from_group, NULL, NULL},
    {NMO_GUID_INIT(0xd0147412, 0x0258520d), "Remove From Group", bb_remove_from_group, NULL, NULL},
    {NMO_GUID_INIT(0x1d12662e, 0x42687a3c), "Group Clear", bb_group_clear, NULL, NULL},
    {NMO_GUID_INIT(0x7b377625, 0x16da3bda), "Group Operator", bb_group_operator, NULL, NULL},
    {NMO_GUID_INIT(0x58a1210b, 0x14e5715c), "Is In Group", bb_is_in_group, NULL, NULL},
    {NMO_GUID_INIT(0x4445257b, 0x70016c57), "Fill Group By Class", bb_fill_group_by_class, NULL, NULL},
    {NMO_GUID_INIT(0x085207eb, 0x584950d8), "Get Nearest In Group", bb_get_nearest_in_group, NULL,
     NULL},
};

nmo_status_t bb_virtools_register_logics_groups(nmo_engine_t *engine)
{
    static const bb_intrinsic_t known[] = {
        {bb_group_iterator, NMO_ENGINE_INTRINSIC_GROUP_ITERATOR, 0},
        {bb_get_nearest_in_group, NMO_ENGINE_INTRINSIC_GROUP_NEAREST, 0},
    };
    return bb_register_intrinsics(engine, logics_groups_blocks,
        sizeof(logics_groups_blocks) / sizeof(logics_groups_blocks[0]), known, sizeof(known) / sizeof(known[0]));
}

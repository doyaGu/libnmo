/**
 * @file attribute.c
 * @brief Ports of the Logics/Attribute building blocks, on the attributes the
 *        engine keeps (core/attributes.c).
 *
 * Each function does what the block's function in Logics.dll does (the
 * reference is the Ballanced source of the blocks, or the DLL where they
 * differ).
 */

#include "../../block_util.h"
#include "logics.h"
#include "engine/sdk/nmo_engine_attribute.h"

/* ============================================================================
 * Logics/Attribute
 * ============================================================================ */

static int32_t attribute_input(nmo_engine_block_t *b)
{
    int32_t type = -1;
    nmo_engine_block_get_input_value(b, 0, &type, sizeof(type));
    return type;
}

/* Has Attribute: True with the attribute's value in the output, or False. */
static int bb_has_attribute(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t type = target != 0 ? attribute_input(b) : -1;
    bool found = nmo_engine_object_has_attribute(engine, target, type);
    bb_activate_output(b, found ? 0 : 1);
    if (found) nmo_engine_block_read_attribute(b, target, type, 0);
    return NMO_ENGINE_BR_OK;
}

/* Set Attribute: the attribute, its value from the input after Attribute. */
static int bb_set_attribute(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OK;
    }
    int32_t type = attribute_input(b);
    nmo_engine_block_write_attribute(b, target, type, 1);
    return NMO_ENGINE_BR_OK;
}

static int bb_remove_attribute(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target != 0) {
        nmo_engine_object_remove_attribute(nmo_engine_block_engine(b), target, attribute_input(b));
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * Objects With Attribute Iterator: each object with the attribute, Loop Out
 * with it and its attribute's value, then Out.
 */
static int bb_objects_with_attribute(nmo_engine_block_t *b)
{
    int32_t type = attribute_input(b);
    int32_t index = 0;
    nmo_engine_block_get_local_value(b, 0, &index, sizeof(index));
    if (bb_input_active(b, 0)) {
        index = 0;
        bb_deactivate_input(b, 0);
    } else {
        bb_deactivate_input(b, 1);
        index++;
    }
    nmo_object_id_t object = nmo_engine_attribute_holder(nmo_engine_block_engine(b), type, index);
    if (object == 0) {
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    uint32_t id = (uint32_t)object;
    nmo_engine_block_set_output_value(b, 0, &id, sizeof(id));
    nmo_engine_block_set_local_value(b, 0, &index, sizeof(index));
    nmo_engine_block_read_attribute(b, object, type, 1);
    bb_activate_output(b, 1);
    return NMO_ENGINE_BR_OK;
}

/*
 * The obsolete attribute blocks name their object in an input, the owner when
 * it holds none (Set Attribute Obsolete does nothing then), and the
 * attribute in the next.
 */
static nmo_object_id_t obsolete_object(nmo_engine_block_t *b, bool owner_fallback)
{
    nmo_object_id_t object = nmo_engine_block_get_input_object(b, 0);
    return object == 0 && owner_fallback ? nmo_engine_block_owner(b) : object;
}

/* Has Attribute Obsolete (HasAttribute_old) */
static int bb_has_attribute_old(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_object_id_t object = obsolete_object(b, true);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t type = object != 0 ? bb_input_int(b, 1, -1) : -1;
    bool found = nmo_engine_object_has_attribute(engine, object, type);
    bb_activate_output(b, found ? 0 : 1);
    if (found) nmo_engine_block_read_attribute(b, object, type, 0);
    return NMO_ENGINE_BR_OK;
}

/* Set Attribute Obsolete (SetAttribute_old): its value from the third input */
static int bb_set_attribute_old(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t object = obsolete_object(b, false);
    if (object == 0) {
        return NMO_ENGINE_BR_OK;
    }
    int32_t type = bb_input_int(b, 1, -1);
    nmo_engine_block_write_attribute(b, object, type, 2);
    return NMO_ENGINE_BR_OK;
}

/* Remove Attribute Obsolete (RemoveAttribute_old) */
static int bb_remove_attribute_old(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t object = obsolete_object(b, true);
    if (object != 0) {
        nmo_engine_object_remove_attribute(nmo_engine_block_engine(b), object, bb_input_int(b, 1, -1));
    }
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t logics_attribute_blocks[] = {
    {NMO_GUID_INIT(0x25b54079, 0x6ff90545), "Has Attribute", bb_has_attribute, NULL, NULL},
    {NMO_GUID_INIT(0x373040f2, 0x05e01b34), "Set Attribute", bb_set_attribute, NULL, NULL},
    {NMO_GUID_INIT(0x6b6340c4, 0x61e94a41), "Remove Attribute", bb_remove_attribute, NULL, NULL},
    {NMO_GUID_INIT(0x6bc1494c, 0x0c816ad3), "Objects With Attribute Iterator", bb_objects_with_attribute,
     NULL, NULL},
    {NMO_GUID_INIT(0x321e41c4, 0x006e41d5), "Has Attribute Obsolete", bb_has_attribute_old, NULL,
     NULL},
    {NMO_GUID_INIT(0x321f32c4, 0x006f32d5), "Set Attribute Obsolete", bb_set_attribute_old, NULL,
     NULL},
    {NMO_GUID_INIT(0x321d56c4, 0x006d56d5), "Remove Attribute Obsolete", bb_remove_attribute_old,
     NULL, NULL},
};

nmo_status_t bb_virtools_register_logics_attribute(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, logics_attribute_blocks, sizeof(logics_attribute_blocks) / sizeof(logics_attribute_blocks[0]));
}

/**
 * @file test_engine_logics.c
 * @brief Logics.dll blocks of the streaming, loop, interpolator and message
 *        families, run in graphs: which outputs open (each feeds a Nop whose
 *        runs are counted) and what the outputs hold.
 */

#include "engine_entity_fixture.h"
#include "engine/sdk/nmo_engine_collision.h"
#include "../../src/engine/engine_internal.h"

#include "core/nmo_array.h"
#include "object/nmo_ref.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/builtin/nmo_synchro_schemas.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_operations.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

#include <math.h>

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)
#define GUID_WHILE NMO_GUID(0x010015a6, 0xef597665)
#define GUID_BOOL_EVENT NMO_GUID(0xfefefefe, 0xfefefefe)
#define GUID_SPECIFIC_BOOL_EVENT NMO_GUID(0xe5f22514, 0x12dfffee)
#define GUID_TRIGGER_EVENT NMO_GUID(0x3c3f7044, 0x0e917d1a)
#define GUID_PRIORITY NMO_GUID(0xffb40d68, 0x45455444)
#define GUID_FIFO NMO_GUID(0x7242794c, 0x98c2b340)
#define GUID_LIFO NMO_GUID(0x7d037385, 0x12d62259)
#define GUID_STOP_AND_GO NMO_GUID(0x78a667f0, 0x5a3c0323)
#define GUID_CHRONO NMO_GUID(0x5e2f1788, 0x4f965a44)
#define GUID_HIERARCHY_PARSER NMO_GUID(0x5f4a214b, 0x6817452c)
#define GUID_INTERPOLATOR_MATRIX NMO_GUID(0x03184d55, 0x7d7a0509)
#define GUID_INTERPOLATOR_ORIENTATION NMO_GUID(0x17171704, 0x17171704)
#define GUID_INTERPOLATOR_INT NMO_GUID(0x17171701, 0x17171701)
#define GUID_WAIT_MESSAGE NMO_GUID(0x4587ffee, 0x4587ffdd)
#define GUID_SEND_MESSAGE NMO_GUID(0xa20e8d5b, 0xdf002150)
#define GUID_GET_MESSAGE_DATA NMO_GUID(0x45875fee, 0x45875fdd)
#define GUID_CHECK_FOR_MESSAGE NMO_GUID(0x61226639, 0x6d390cb7)
#define GUID_ADD_OBJECT_TO_GROUP NMO_GUID(0x69aa320b, 0x023829c7)
#define GUID_REMOVE_OBJECT_FROM_GROUP NMO_GUID(0x3c94747a, 0x50882825)
#define GUID_REMOVE_FROM_GROUP NMO_GUID(0xd0147412, 0x0258520d)
#define GUID_GROUP_CLEAR NMO_GUID(0x1d12662e, 0x42687a3c)
#define GUID_GROUP_OPERATOR NMO_GUID(0x7b377625, 0x16da3bda)
#define GUID_RENDEZVOUS NMO_GUID(0x3a1a16c7, 0x20095c45)
#define GUID_ENTER_CRITICAL_SECTION NMO_GUID(0x3c442002, 0x5988257c)
#define GUID_LEAVE_CRITICAL_SECTION NMO_GUID(0x45db3138, 0x4db80f47)
#define GUID_PROXIMITY NMO_GUID(0x5321cacb, 0xdcdc5213)
#define GUID_MODIFY_COMPONENT NMO_GUID(0xe5b234f3, 0x35fbacf7)
#define GUID_RAY_BOX_INTERSECTION NMO_GUID(0x671e5a87, 0x383b2372)
#define GUID_OBJECT_BETWEEN NMO_GUID(0x45484b53, 0x08eb1fab)
#define GUID_IS_IN_VIEW_FRUSTUM NMO_GUID(0x45542a7f, 0x4c2f01a6)

#define STEP_MS 10.0f

static nmo_object_id_t block(engine_fixture_t *f, nmo_guid_t guid, const char *name)
{
    return fixture_block(f, guid, name); /* 0 fails the caller's next check */
}

/* A Nop fed by output `pos` of `from` (an IO when `from` is one) after `delay` frames */
static nmo_object_id_t nop_after(engine_fixture_t *f, nmo_object_id_t from_io, uint32_t delay)
{
    nmo_object_id_t nop = block(f, GUID_NOP, "Nop");
    fixture_link(f, from_io, BLOCK_IN(f, nop, 0), delay);
    return nop;
}

/* A targetable block acting on the fixture's owner */
static void target_owner(engine_fixture_t *f, nmo_object_id_t behavior)
{
    nmo_object_id_t target = fixture_target(f, behavior);
    ASSERT_TRUE(target != 0);
    fixture_input_int(f, target, (int32_t)f->owner_id);
}

static void start(engine_fixture_t *f)
{
    fixture_commit(f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f->engine, NMO_ENGINE_START_ALL));
}

static void step(engine_fixture_t *f, int frames)
{
    for (int i = 0; i < frames; i++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f->engine, STEP_MS));
    }
}

typedef struct logics_inventory {
    nmo_engine_t *engine;
    size_t prototypes;
    size_t registered;
} logics_inventory_t;

static int count_logics(const nmo_behavior_proto_t *prototype, void *user_data)
{
    logics_inventory_t *inventory = user_data;
    if (prototype->dll != NULL && strcmp(prototype->dll, "Logics.dll") == 0) {
        ++inventory->prototypes;
        inventory->registered += nmo_engine_has_block(inventory->engine, prototype->guid);
    }
    return 0;
}

TEST(engine_logics, the_virtools_pack_registers_the_entire_dll)
{
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit_bare(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_bb_virtools_register(f.engine));
    logics_inventory_t inventory = {.engine = f.engine};
    nmo_behavior_registry_foreach(nmo_context_get_bb_registry(f.ctx), count_logics, &inventory);
    ASSERT_EQ(128u, inventory.prototypes);
    ASSERT_EQ(inventory.prototypes, inventory.registered);
    fixture_end(&f);
}

#ifdef NMO_HAS_CHECKPOINTS
static nmo_region_image_t *capture_logics(engine_fixture_t *fixture)
{
    if (!nmo_engine_at_checkpoint_boundary(fixture->engine)) return NULL;
    return nmo_region_image_create(fixture->engine->runtime_region);
}

static void restore_logics(engine_fixture_t *fixture, const nmo_region_image_t *image)
{
    ASSERT_TRUE(nmo_engine_at_checkpoint_boundary(fixture->engine));
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(fixture->engine->runtime_region, image));
}
#endif

TEST(engine_logics, per_second_scales_all_components_of_wide_parameters)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    const nmo_guid_t type = NMO_GUID(0x406be5b3, 0x3da2524e);
    float input[20], output[20];
    nmo_type_registry_t *types = nmo_context_get_type_registry(f.ctx);
    const nmo_type_descriptor_t desc = {.guid = type, .name = "20 floats", .size = sizeof(input),
        .alignment = _Alignof(float), .category = NMO_TYPE_CATEGORY_SCALAR, .valid = true};
    ASSERT_EQ(NMO_OK, nmo_type_registry_begin_update(types));
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(types, &desc));
    ASSERT_EQ(NMO_OK, nmo_type_registry_finalize(types));
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t per_second = block(&f, NMO_GUID(0x448e54ce, 0x75a655c5), "Per Second");
    nmo_object_id_t pin = BLOCK_PIN(&f, per_second, 0);
    nmo_object_id_t source = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, pin, type));
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, pin, &source));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, source, type));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, BLOCK_POUT(&f, per_second, 0), type));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, per_second, 0), 0);
    start(&f);
    for (size_t i = 0; i < 20; ++i) input[i] = (float)(i + 1);
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, source, input, sizeof(input)));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 250));
    read_value(&f, BLOCK_POUT(&f, per_second, 0), output, sizeof(output));
    for (size_t i = 0; i < 20; ++i) ASSERT_FLOAT_EQ(input[i] * 0.25f, output[i], 0.0f);
    fixture_end(&f);
}

TEST(engine_logics, while_and_bool_events_follow_their_conditions)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t loop = block(&f, GUID_WHILE, "While");
    fixture_input_int(&f, BLOCK_PIN(&f, loop, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, loop, 0), 0);
    nmo_object_id_t done = nop_after(&f, BLOCK_OUT(&f, loop, 0), 0);
    nmo_object_id_t looped = nop_after(&f, BLOCK_OUT(&f, loop, 1), 0);
    /* Bool Event and Specific Bool Event see TRUE after their FALSE start */
    nmo_object_id_t event = block(&f, GUID_BOOL_EVENT, "Bool Event");
    fixture_input_int(&f, BLOCK_PIN(&f, event, 0), 1);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, event, 0), 0);
    nmo_object_id_t changed = nop_after(&f, BLOCK_OUT(&f, event, 0), 0);
    nmo_object_id_t same = nop_after(&f, BLOCK_OUT(&f, event, 1), 0);
    fixture_link(&f, BLOCK_OUT(&f, event, 0), BLOCK_IN(&f, event, 0), 1);
    nmo_object_id_t specific = block(&f, GUID_SPECIFIC_BOOL_EVENT, "Specific Bool Event");
    fixture_input_int(&f, BLOCK_PIN(&f, specific, 0), 1);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, specific, 0), 0);
    nmo_object_id_t rose = nop_after(&f, BLOCK_OUT(&f, specific, 1), 0);
    nmo_object_id_t still_true = nop_after(&f, BLOCK_OUT(&f, specific, 2), 0);
    fixture_link(&f, BLOCK_OUT(&f, specific, 1), BLOCK_IN(&f, specific, 0), 1);
    start(&f);

    step(&f, 3);
    ASSERT_EQ(1u, runs(&f, done));
    ASSERT_EQ(0u, runs(&f, looped));
    /* The first In changes FALSE to TRUE; the second sees TRUE again */
    ASSERT_EQ(1u, runs(&f, changed));
    ASSERT_EQ(1u, runs(&f, same));
    ASSERT_EQ(1u, runs(&f, rose));
    ASSERT_EQ(1u, runs(&f, still_true));
    fixture_end(&f);
}

TEST(engine_logics, fifo_and_lifo_release_their_inputs_in_order)
{
    engine_fixture_t f;
    fixture_begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 4u * 1024u * 1024u;
#endif
    nmo_object_id_t queues[2] = {block(&f, GUID_FIFO, "FIFO"), block(&f, GUID_LIFO, "LIFO")};
    nmo_object_id_t first[2], second[2], unstacked[2];
    /* In 1 and In 2 on the first frame, Unstack on the third and the fifth */
    nmo_object_id_t later = nop_after(&f, f.script_in, 2);
    nmo_object_id_t later2 = nop_after(&f, BLOCK_OUT(&f, later, 0), 2);
    for (int q = 0; q < 2; q++) {
        fixture_link(&f, f.script_in, BLOCK_IN(&f, queues[q], 1), 0);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, queues[q], 2), 0);
        fixture_link(&f, BLOCK_OUT(&f, later, 0), BLOCK_IN(&f, queues[q], 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, later2, 0), BLOCK_IN(&f, queues[q], 0), 0);
        unstacked[q] = nop_after(&f, BLOCK_OUT(&f, queues[q], 0), 0);
        first[q] = nop_after(&f, BLOCK_OUT(&f, queues[q], 1), 0);
        second[q] = nop_after(&f, BLOCK_OUT(&f, queues[q], 2), 0);
    }
    start(&f);

    step(&f, 1);
    for (int q = 0; q < 2; q++) {
        ASSERT_EQ(0u, runs(&f, first[q]) + runs(&f, second[q]));
    }
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_t *image = capture_logics(&f);
    ASSERT_NOT_NULL(image);
    const int passes = 2;
#else
    const int passes = 1;
#endif
    for (int pass = 0; pass < passes; pass++) {
#ifdef NMO_HAS_CHECKPOINTS
        if (pass != 0) restore_logics(&f, image);
#endif
        step(&f, 2);
        ASSERT_EQ(1u, runs(&f, unstacked[0]));
        ASSERT_EQ(1u, runs(&f, first[0]));  /* FIFO: In 1 came first */
        ASSERT_EQ(0u, runs(&f, second[0]));
        ASSERT_EQ(0u, runs(&f, first[1]));
        ASSERT_EQ(1u, runs(&f, second[1])); /* LIFO: In 2 came last */
        step(&f, 3);
        for (int q = 0; q < 2; q++) {
            ASSERT_EQ(2u, runs(&f, unstacked[q]));
            ASSERT_EQ(1u, runs(&f, first[q]));
            ASSERT_EQ(1u, runs(&f, second[q]));
        }
    }
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_destroy(image);
#endif
    fixture_end(&f);
}

TEST(engine_logics, priority_locks_lower_inputs_until_reset)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t priority = block(&f, GUID_PRIORITY, "Priority");
    /* In 2 on frame 1, In 1 on frame 2 (locked out), Reset on frame 3, In 1 on frame 4 */
    fixture_link(&f, f.script_in, BLOCK_IN(&f, priority, 2), 0);
    nmo_object_id_t f2 = nop_after(&f, f.script_in, 1);
    nmo_object_id_t f3 = nop_after(&f, BLOCK_OUT(&f, f2, 0), 1);
    nmo_object_id_t f4 = nop_after(&f, BLOCK_OUT(&f, f3, 0), 1);
    fixture_link(&f, BLOCK_OUT(&f, f2, 0), BLOCK_IN(&f, priority, 1), 0);
    fixture_link(&f, BLOCK_OUT(&f, f3, 0), BLOCK_IN(&f, priority, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, f4, 0), BLOCK_IN(&f, priority, 1), 0);
    nmo_object_id_t reset = nop_after(&f, BLOCK_OUT(&f, priority, 0), 0);
    nmo_object_id_t out1 = nop_after(&f, BLOCK_OUT(&f, priority, 1), 0);
    nmo_object_id_t out2 = nop_after(&f, BLOCK_OUT(&f, priority, 2), 0);
    start(&f);

    step(&f, 2);
    ASSERT_EQ(1u, runs(&f, out2));
    ASSERT_EQ(0u, runs(&f, out1));
    step(&f, 3);
    ASSERT_EQ(1u, runs(&f, reset));
    ASSERT_EQ(1u, runs(&f, out1));
    ASSERT_EQ(1u, runs(&f, out2));
    fixture_end(&f);
}

TEST(engine_logics, trigger_event_stop_and_go_and_chrono_follow_activity)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t trigger = block(&f, GUID_TRIGGER_EVENT, "Trigger Event");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, trigger, 0), 0);
    nmo_object_id_t activated = nop_after(&f, BLOCK_OUT(&f, trigger, 0), 0);
    nmo_object_id_t deactivated = nop_after(&f, BLOCK_OUT(&f, trigger, 1), 0);
    nmo_object_id_t stop_go = block(&f, GUID_STOP_AND_GO, "Stop & Go");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, stop_go, 0), 0);
    nmo_object_id_t went = nop_after(&f, BLOCK_OUT(&f, stop_go, 0), 0);
    nmo_object_id_t chrono = block(&f, GUID_CHRONO, "Chrono");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, chrono, 0), 0);
    nmo_object_id_t off = nop_after(&f, f.script_in, 3);
    fixture_link(&f, BLOCK_OUT(&f, off, 0), BLOCK_IN(&f, chrono, 1), 0);
    nmo_object_id_t stopped = nop_after(&f, BLOCK_OUT(&f, chrono, 1), 0);
    start(&f);

    step(&f, 1);
    ASSERT_EQ(1u, runs(&f, activated));
    ASSERT_EQ(0u, runs(&f, deactivated));
    ASSERT_EQ(0u, runs(&f, went));
    step(&f, 1);
    ASSERT_EQ(1u, runs(&f, activated));
    ASSERT_EQ(1u, runs(&f, deactivated));
    ASSERT_EQ(1u, runs(&f, went));
    step(&f, 4);
    ASSERT_EQ(1u, runs(&f, stopped));
    /* Each frame Chrono ran added the frame time, the first from 0 */
    float elapsed = 0.0f;
    read_value(&f, BLOCK_POUT(&f, chrono, 0), &elapsed, sizeof(elapsed));
    ASSERT_FLOAT_EQ(STEP_MS * (float)runs(&f, chrono), elapsed, 0.0f);
    ASSERT_TRUE(runs(&f, chrono) >= 3u);
    fixture_end(&f);
}

static nmo_object_id_t child_entity(engine_fixture_t *f, const char *name, nmo_object_id_t parent)
{
    nmo_object_id_t id = fixture_create(f, NMO_CID_3DENTITY, name);
    nmo_3dentity_state_t *state = (nmo_3dentity_state_t *)fixture_state(f, id);
    if (state == NULL) {
        return 0;
    }
    state->parent = nmo_ref_from_id(parent);
    state->has_entityndata_chunk = 1;
    return id;
}

TEST(engine_logics, hierarchy_parser_walks_the_target_depth_first)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = child_entity(&f, "A", f.owner_id);
    nmo_object_id_t b = child_entity(&f, "B", f.owner_id);
    nmo_object_id_t c = child_entity(&f, "C", a);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t parser = block(&f, GUID_HIERARCHY_PARSER, "Hierarchy Parser");
    target_owner(&f, parser);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, parser, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, parser, 1), BLOCK_IN(&f, parser, 1), 1);
    nmo_object_id_t done = nop_after(&f, BLOCK_OUT(&f, parser, 0), 0);
    start(&f);

    ASSERT_EQ(a, nmo_engine_entity_first_child(f.engine, f.owner_id));
    ASSERT_EQ(b, nmo_engine_entity_next_sibling(f.engine, a));
    ASSERT_EQ(c, nmo_engine_entity_first_child(f.engine, a));
    ASSERT_EQ(0u, nmo_engine_entity_next_sibling(f.engine, b));
    ASSERT_EQ(0u, nmo_engine_entity_first_child(f.engine, c));

    const nmo_object_id_t order[] = {f.owner_id, a, c, b};
    const int32_t depths[] = {0, 1, 2, 1};
    for (int i = 0; i < 4; i++) {
        step(&f, 1);
        uint32_t current = 0;
        int32_t depth = -1;
        read_value(&f, BLOCK_POUT(&f, parser, 0), &current, sizeof(current));
        read_value(&f, BLOCK_POUT(&f, parser, 1), &depth, sizeof(depth));
        ASSERT_EQ((uint32_t)order[i], current);
        ASSERT_EQ(depths[i], depth);
        ASSERT_EQ(0u, runs(&f, done));
    }
    step(&f, 1);
    ASSERT_EQ(1u, runs(&f, done));
    fixture_end(&f);
}

/* A row vector rotation of `angle` around Y, then a translation */
static void rotation_y(float m[4][4], float angle, float scale, float tx)
{
    memset(m, 0, 16 * sizeof(float));
    m[0][0] = cosf(angle) * scale;
    m[0][2] = -sinf(angle) * scale;
    m[1][1] = scale;
    m[2][0] = sinf(angle) * scale;
    m[2][2] = cosf(angle) * scale;
    m[3][0] = tx;
    m[3][3] = 1.0f;
}

TEST(engine_logics, interpolators_blend_matrices_orientations_and_integers)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t from = fixture_create(&f, NMO_CID_3DENTITY, "From");
    nmo_object_id_t to = fixture_create(&f, NMO_CID_3DENTITY, "To");
    float m[4][4];
    rotation_y(m, 0.0f, 1.0f, 0.0f);
    nmo_3dentity_state_t *from_state = (nmo_3dentity_state_t *)fixture_state(&f, from);
    memcpy(from_state->world_matrix, m, sizeof(m));
    from_state->has_entityndata_chunk = 1;
    rotation_y(m, 1.5707963f, 3.0f, 7.0f);
    nmo_3dentity_state_t *to_state = (nmo_3dentity_state_t *)fixture_state(&f, to);
    memcpy(to_state->world_matrix, m, sizeof(m));
    to_state->has_entityndata_chunk = 1;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);

    nmo_object_id_t matrix = block(&f, GUID_INTERPOLATOR_MATRIX, "Interpolator Matrix");
    float a[4][4], c[4][4];
    rotation_y(a, 0.0f, 1.0f, 0.0f);
    rotation_y(c, 1.5707963f, 2.0f, 10.0f);
    const float half = 0.5f;
    nmo_object_id_t a_param = 0, c_param = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, BLOCK_PIN(&f, matrix, 0), &a_param));
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, BLOCK_PIN(&f, matrix, 1), &c_param));
    fixture_input_value(&f, BLOCK_PIN(&f, matrix, 2), &half, sizeof(half));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, matrix, 0), 0);

    nmo_object_id_t orientation = block(&f, GUID_INTERPOLATOR_ORIENTATION, "Interpolator Object Orientation");
    fixture_input_int(&f, BLOCK_PIN(&f, orientation, 0), (int32_t)from);
    fixture_input_int(&f, BLOCK_PIN(&f, orientation, 1), (int32_t)to);
    fixture_input_value(&f, BLOCK_PIN(&f, orientation, 2), &half, sizeof(half));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, orientation, 0), 0);

    nmo_object_id_t integer = block(&f, GUID_INTERPOLATOR_INT, "Interpolator Int");
    fixture_input_int(&f, BLOCK_PIN(&f, integer, 0), 10);
    fixture_input_int(&f, BLOCK_PIN(&f, integer, 1), 21);
    fixture_input_value(&f, BLOCK_PIN(&f, integer, 2), &half, sizeof(half));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, integer, 0), 0);
    start(&f);
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, a_param, a, sizeof(a)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, c_param, c, sizeof(c)));

    step(&f, 1);
    float r[4][4];
    read_value(&f, BLOCK_POUT(&f, matrix, 0), r, sizeof(r));
    /* Half way: 45 degrees, scale 1.5, at x 5 */
    const float c45 = 0.70710678f;
    ASSERT_FLOAT_EQ(c45 * 1.5f, r[0][0], 1e-5f);
    ASSERT_FLOAT_EQ(-c45 * 1.5f, r[0][2], 1e-5f);
    ASSERT_FLOAT_EQ(1.5f, r[1][1], 1e-5f);
    ASSERT_FLOAT_EQ(5.0f, r[3][0], 0.0f);
    ASSERT_FLOAT_EQ(1.0f, r[3][3], 0.0f);
    /* Orientations only: unit rows, no translation */
    read_value(&f, BLOCK_POUT(&f, orientation, 0), r, sizeof(r));
    ASSERT_FLOAT_EQ(c45, r[0][0], 1e-5f);
    ASSERT_FLOAT_EQ(-c45, r[0][2], 1e-5f);
    ASSERT_FLOAT_EQ(1.0f, r[1][1], 1e-5f);
    ASSERT_FLOAT_EQ(0.0f, r[3][0], 0.0f);
    int32_t value = 0;
    read_value(&f, BLOCK_POUT(&f, integer, 0), &value, sizeof(value));
    ASSERT_EQ(15, value); /* truncated */
    fixture_end(&f);
}

TEST(engine_logics, parameter_type_queries_follow_registered_derivation)
{
    engine_fixture_t f;
    fixture_begin(&f);
    start(&f);
    ASSERT_TRUE(nmo_engine_parameter_type_is_derived_from(f.engine, CKPGUID_ANGLE,
                                                          CKPGUID_FLOAT));
    ASSERT_TRUE(nmo_engine_parameter_type_is_derived_from(f.engine, CKPGUID_FLOAT,
                                                          CKPGUID_FLOAT));
    ASSERT_FALSE(nmo_engine_parameter_type_is_derived_from(f.engine, CKPGUID_FLOAT,
                                                           CKPGUID_ANGLE));
    ASSERT_FALSE(nmo_engine_parameter_type_is_derived_from(
        f.engine, NMO_GUID(0xfeedfaceu, 0x01234567u), CKPGUID_FLOAT));
    fixture_end(&f);
}

TEST(engine_logics, message_data_carries_the_senders_parameters)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 4u * 1024u * 1024u;
#endif
    const char *const names[] = {"OnClick"};
    fixture_install_messages(&f, names, 1);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t wait = block(&f, GUID_WAIT_MESSAGE, "Wait Message");
    target_owner(&f, wait);
    fixture_input_int(&f, BLOCK_PIN(&f, wait, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, wait, 0), 0);
    nmo_object_id_t send = block(&f, GUID_SEND_MESSAGE, "Send Message");
    target_owner(&f, send);
    fixture_input_int(&f, BLOCK_PIN(&f, send, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, send, 1), (int32_t)f.owner_id);
    nmo_object_id_t data_in = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, send, NMO_SCRIPT_EDIT_PARAM_IN,
                                                    CKPGUID_INT, "Data", &data_in));
    fixture_input_int(&f, data_in, 42);
    nmo_object_id_t source = nmo_parameterin_source_id(fixture_state(&f, data_in));
    ASSERT_TRUE(source != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, send, 0), 0);
    nmo_object_id_t data = block(&f, GUID_GET_MESSAGE_DATA, "Get Message Data");
    target_owner(&f, data);
    fixture_input_int(&f, BLOCK_PIN(&f, data, 0), 0);
    nmo_object_id_t data_out = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, data, NMO_SCRIPT_EDIT_PARAM_OUT,
                                                    CKPGUID_INT, "Data", &data_out));
    fixture_link(&f, BLOCK_OUT(&f, wait, 0), BLOCK_IN(&f, data, 0), 0);
    nmo_object_id_t check = block(&f, GUID_CHECK_FOR_MESSAGE, "Check For Message");
    fixture_input_int(&f, BLOCK_PIN(&f, check, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, wait, 0), BLOCK_IN(&f, check, 0), 0);
    nmo_object_id_t arrived = nop_after(&f, BLOCK_OUT(&f, check, 1), 0);
    start(&f);

    step(&f, 1);
    ASSERT_EQ(0u, runs(&f, data));
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_t *image = capture_logics(&f);
    ASSERT_NOT_NULL(image);
    const int32_t values[] = {19, 42, 19};
#else
    const int32_t values[] = {19};
#endif
    for (size_t pass = 0; pass < sizeof(values) / sizeof(values[0]); pass++) {
#ifdef NMO_HAS_CHECKPOINTS
        if (pass != 0) restore_logics(&f, image);
#endif
        ASSERT_EQ(0u, runs(&f, data));
        int32_t expected = values[pass];
        if (expected != 42) {
            ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, source, &expected, sizeof(expected)));
        }
        step(&f, 2);
        ASSERT_EQ(1u, runs(&f, data));
        uint32_t sender = 0;
        int32_t value = 0, count = 0;
        read_value(&f, BLOCK_POUT(&f, data, 0), &sender, sizeof(sender));
        read_value(&f, data_out, &value, sizeof(value));
        ASSERT_EQ((uint32_t)f.owner_id, sender);
        ASSERT_EQ(expected, value);
        ASSERT_EQ(1u, runs(&f, arrived));
        read_value(&f, BLOCK_POUT(&f, check, 0), &count, sizeof(count));
        ASSERT_EQ(1, count);
    }
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_destroy(image);
#endif
    fixture_end(&f);
}

TEST(engine_logics, received_message_resolves_live_objects_and_keeps_its_type_id)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    const char *const names[] = {"OnClick"};
    fixture_install_messages(&f, names, 1);
    nmo_object_id_t sender = fixture_create(&f, NMO_CID_3DENTITY, "Sender");
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t data = block(&f, GUID_GET_MESSAGE_DATA, "Get Message Data");
    target_owner(&f, data);
    fixture_input_int(&f, BLOCK_PIN(&f, data, 0), 0);
    nmo_object_id_t value = 0, output = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id,
                NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_INT, "Payload", &value));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, data,
                NMO_SCRIPT_EDIT_PARAM_OUT, CKPGUID_INT, "Data", &output));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, data, 0), 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    ASSERT_EQ(1, nmo_engine_register_message_type(f.engine, "Custom"));
    ASSERT_EQ(1, nmo_engine_register_message_type(f.engine, "Custom"));
    ASSERT_EQ(-1, nmo_engine_register_message_type(f.engine, ""));
    ASSERT_EQ(NMO_OK, nmo_engine_rename_message_type(f.engine, 0, NULL));
    ASSERT_STR_EQ("", nmo_engine_message_type_name(f.engine, 0));

    nmo_engine_block_t receiver = {f.engine, eng_map_get(&f.engine->node_map, data)};
    nmo_engine_block_set_waiting_for_messages(&receiver, f.owner_id, true);
    nmo_engine_message_t *message = NULL;
    const int32_t original = 42, sentinel = 17;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, value, &original, sizeof(original)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, output, &sentinel, sizeof(sentinel)));
    ASSERT_EQ(NMO_OK, nmo_engine_message_create(f.engine, 0, NMO_ENGINE_MESSAGE_SINGLE,
                                                f.owner_id, sender, &message));
    ASSERT_EQ(NMO_OK, nmo_engine_message_add_parameter(message, value, false));
    ASSERT_EQ(NMO_OK, nmo_engine_message_send(message));
    nmo_engine_message_release(message);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
    ASSERT_EQ(1, nmo_engine_block_last_frame_message_count(&receiver, f.owner_id));

    ASSERT_EQ(NMO_OK, nmo_engine_rename_message_type(f.engine, 0, "Renamed"));
    ASSERT_EQ(0, nmo_engine_message_type(f.engine, "Renamed"));
    nmo_engine_destroy_object(f.engine, sender);
    nmo_engine_destroy_object(f.engine, value);
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
    ASSERT_EQ(1u, runs(&f, data));
    nmo_object_id_t actual_sender = sender;
    int32_t actual = 0;
    read_value(&f, BLOCK_POUT(&f, data, 0), &actual_sender, sizeof(actual_sender));
    read_value(&f, output, &actual, sizeof(actual));
    ASSERT_EQ(0u, actual_sender);
    ASSERT_EQ(sentinel, actual);
    fixture_end(&f);
}

/* A group of `count` objects */
static nmo_object_id_t make_group(engine_fixture_t *f, const char *name, const nmo_object_id_t *objects,
                                  size_t count)
{
    nmo_object_id_t group = fixture_create(f, NMO_CID_GROUP, name);
    nmo_group_state_t *state = (nmo_group_state_t *)fixture_state(f, group);
    nmo_ref_t *members = NULL;
    if (state == NULL || (count > 0 && nmo_array_extend(&state->object_ids, count, (void **)&members) != NMO_OK)) {
        return 0;
    }
    for (size_t i = 0; i < count; i++) {
        members[i] = nmo_ref_from_id(objects[i]);
    }
    return group;
}

/* A block's target set to `object` */
static void target_of(engine_fixture_t *f, nmo_object_id_t behavior, nmo_object_id_t object)
{
    nmo_object_id_t target = fixture_target(f, behavior);
    ASSERT_TRUE(target != 0);
    fixture_input_int(f, target, (int32_t)object);
}

static bool in_group(engine_fixture_t *f, nmo_object_id_t group, nmo_object_id_t object)
{
    for (int32_t i = 0; i < nmo_engine_group_count(f->engine, group); i++) {
        if (nmo_engine_group_object(f->engine, group, i) == object) {
            return true;
        }
    }
    return false;
}

TEST(engine_logics, group_blocks_add_remove_combine_and_clear)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t other = fixture_create(&f, NMO_CID_3DENTITY, "Other");
    nmo_object_id_t third = fixture_create(&f, NMO_CID_3DENTITY, "Third");
    const nmo_object_id_t both[2] = {f.owner_id, third};
    nmo_object_id_t g = make_group(&f, "G", NULL, 0);
    nmo_object_id_t h = make_group(&f, "H", both, 2);
    nmo_object_id_t k = make_group(&f, "K", both, 1);
    ASSERT_TRUE(other != 0 && third != 0 && g != 0 && h != 0 && k != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t add = block(&f, GUID_ADD_OBJECT_TO_GROUP, "Add Object To Group");
    nmo_object_id_t unite = block(&f, GUID_GROUP_OPERATOR, "Union");
    nmo_object_id_t remove = block(&f, GUID_REMOVE_FROM_GROUP, "Remove From Group");
    nmo_object_id_t remove_object = block(&f, GUID_REMOVE_OBJECT_FROM_GROUP, "Remove Object");
    nmo_object_id_t clear = block(&f, GUID_GROUP_CLEAR, "Group Clear");
    ASSERT_TRUE(add != 0 && unite != 0 && remove != 0 && remove_object != 0 && clear != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, add, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, add, 0), BLOCK_IN(&f, unite, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, unite, 0), BLOCK_IN(&f, remove, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, remove, 0), BLOCK_IN(&f, remove_object, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, remove_object, 0), BLOCK_IN(&f, clear, 0), 0);
    /* G gets Other; G union H: Other, Owner, Third; the owner leaves; then Third */
    fixture_input_int(&f, BLOCK_PIN(&f, add, 0), (int32_t)g);
    fixture_input_int(&f, BLOCK_PIN(&f, add, 1), (int32_t)other);
    target_of(&f, unite, g);
    fixture_input_int(&f, BLOCK_PIN(&f, unite, 0), 1); /* CKUNION */
    nmo_parameterin_state_t *set = (nmo_parameterin_state_t *)fixture_state(&f, BLOCK_PIN(&f, unite, 1));
    ASSERT_TRUE(set != NULL);
    set->type_guid = CKPGUID_GROUP;
    fixture_input_int(&f, BLOCK_PIN(&f, unite, 1), (int32_t)h);
    fixture_input_int(&f, BLOCK_PIN(&f, remove, 0), (int32_t)g);
    target_of(&f, remove, f.owner_id);
    fixture_input_int(&f, BLOCK_PIN(&f, remove_object, 0), (int32_t)g);
    fixture_input_int(&f, BLOCK_PIN(&f, remove_object, 1), (int32_t)third);
    target_of(&f, clear, k);
    start(&f);

    step(&f, 1);
    ASSERT_EQ(1, nmo_engine_group_count(f.engine, g));
    ASSERT_TRUE(in_group(&f, g, other));
    ASSERT_EQ(2, nmo_engine_group_count(f.engine, h));
    ASSERT_EQ(0, nmo_engine_group_count(f.engine, k));
    fixture_end(&f);
}

TEST(engine_logics, rendezvous_and_critical_sections_hold_objects_back)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 4u * 1024u * 1024u;
#endif
    nmo_object_id_t other = fixture_create(&f, NMO_CID_3DENTITY, "Other");
    nmo_object_id_t meeting = fixture_create(&f, NMO_CID_SYNCHRO, "Meeting");
    nmo_object_id_t alone = fixture_create(&f, NMO_CID_SYNCHRO, "Alone");
    nmo_object_id_t section = fixture_create(&f, NMO_CID_CRITICALSECTION, "Section");
    nmo_synchro_state_t *meeting_state = (nmo_synchro_state_t *)fixture_state(&f, meeting);
    nmo_synchro_state_t *alone_state = (nmo_synchro_state_t *)fixture_state(&f, alone);
    ASSERT_TRUE(other != 0 && section != 0 && meeting_state != NULL && alone_state != NULL);
    meeting_state->max_waiters = 2;
    alone_state->max_waiters = 1;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    /* A rendezvous of one passes at once; of two, the owner waits for Other a frame later */
    nmo_object_id_t solo = block(&f, GUID_RENDEZVOUS, "Solo");
    target_of(&f, solo, f.owner_id);
    fixture_input_int(&f, BLOCK_PIN(&f, solo, 0), (int32_t)alone);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, solo, 0), 0);
    nmo_object_id_t solo_out = nop_after(&f, BLOCK_OUT(&f, solo, 0), 0);
    nmo_object_id_t first = block(&f, GUID_RENDEZVOUS, "First");
    nmo_object_id_t second = block(&f, GUID_RENDEZVOUS, "Second");
    target_of(&f, first, f.owner_id);
    target_of(&f, second, other);
    fixture_input_int(&f, BLOCK_PIN(&f, first, 0), (int32_t)meeting);
    fixture_input_int(&f, BLOCK_PIN(&f, second, 0), (int32_t)meeting);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, first, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, second, 0), 2);
    nmo_object_id_t first_out = nop_after(&f, BLOCK_OUT(&f, first, 0), 0);
    nmo_object_id_t second_out = nop_after(&f, BLOCK_OUT(&f, second, 0), 0);
    /* The owner holds the section frames 1 to 3; Other asks from frame 2 */
    nmo_object_id_t enter = block(&f, GUID_ENTER_CRITICAL_SECTION, "Enter");
    nmo_object_id_t leave = block(&f, GUID_LEAVE_CRITICAL_SECTION, "Leave");
    nmo_object_id_t wait = block(&f, GUID_ENTER_CRITICAL_SECTION, "Enter Other");
    target_of(&f, enter, f.owner_id);
    target_of(&f, leave, f.owner_id);
    target_of(&f, wait, other);
    fixture_input_int(&f, BLOCK_PIN(&f, enter, 0), (int32_t)section);
    fixture_input_int(&f, BLOCK_PIN(&f, leave, 0), (int32_t)section);
    fixture_input_int(&f, BLOCK_PIN(&f, wait, 0), (int32_t)section);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, enter, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, enter, 0), BLOCK_IN(&f, leave, 0), 2);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, wait, 0), 1);
    nmo_object_id_t entered = nop_after(&f, BLOCK_OUT(&f, enter, 0), 0);
    nmo_object_id_t waited = nop_after(&f, BLOCK_OUT(&f, wait, 0), 0);
    start(&f);

    step(&f, 2);
    ASSERT_EQ(1u, runs(&f, solo_out));
    ASSERT_EQ(0u, runs(&f, first_out));
    ASSERT_EQ(1u, runs(&f, entered));
    ASSERT_EQ(0u, runs(&f, waited));
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_t *image = capture_logics(&f);
    ASSERT_NOT_NULL(image);
    const int passes = 2;
#else
    const int passes = 1;
#endif
    for (int pass = 0; pass < passes; pass++) {
#ifdef NMO_HAS_CHECKPOINTS
        if (pass != 0) restore_logics(&f, image);
#endif
        ASSERT_EQ(0u, runs(&f, first_out));
        ASSERT_EQ(0u, runs(&f, waited));
        step(&f, 3);
        ASSERT_EQ(1u, runs(&f, first_out));
        ASSERT_EQ(1u, runs(&f, second_out));
        ASSERT_EQ(1u, runs(&f, waited));
    }
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_destroy(image);
#endif
    fixture_end(&f);
}

/* A 3D object at `x`, `z` with a unit cube mesh (vertices only: boxes, no faces) */
static nmo_object_id_t cube_at(engine_fixture_t *f, const char *name, float x, float z)
{
    nmo_object_id_t object = fixture_create(f, NMO_CID_3DOBJECT, name);
    nmo_object_id_t mesh = fixture_create(f, NMO_CID_MESH, name);
    nmo_3dentity_state_t *entity = (nmo_3dentity_state_t *)fixture_state(f, object);
    nmo_mesh_state_t *state = (nmo_mesh_state_t *)fixture_state(f, mesh);
    if (entity == NULL || state == NULL) {
        return 0;
    }
    memset(entity->world_matrix, 0, sizeof(entity->world_matrix));
    entity->world_matrix[0] = entity->world_matrix[5] = entity->world_matrix[10] = 1.0f;
    entity->world_matrix[15] = 1.0f;
    entity->world_matrix[12] = x;
    entity->world_matrix[14] = z;
    entity->has_entityndata_chunk = 1;
    state->vertices = (nmo_vertex_t *)nmo_arena_alloc(nmo_document_internal_arena(f->document),
                                                      8u * sizeof(nmo_vertex_t), _Alignof(nmo_vertex_t));
    if (state->vertices == NULL) {
        return 0;
    }
    memset(state->vertices, 0, 8u * sizeof(nmo_vertex_t));
    for (int i = 0; i < 8; i++) {
        state->vertices[i].position =
            (nmo_vector_t){(i & 1) ? 0.5f : -0.5f, (i & 2) ? 0.5f : -0.5f, (i & 4) ? 0.5f : -0.5f};
    }
    state->vertex_count = 8;
    entity->current_mesh = nmo_ref_from_id(mesh);
    return object;
}

/* A local parameter of a block, by position */
static nmo_object_id_t local_of(engine_fixture_t *f, nmo_object_id_t behavior, size_t pos)
{
    const nmo_behavior_state_t *state = (const nmo_behavior_state_t *)fixture_state(f, behavior);
    return state != NULL && pos < state->local_parameters.count
               ? nmo_behavior_ref_array_get_id(&state->local_parameters, pos)
               : 0;
}

TEST(engine_logics, box_raycast_skips_singular_transforms_in_either_order)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t flat = cube_at(&f, "Flat", 5, 0);
    nmo_object_id_t skew = cube_at(&f, "Dependent axes", 5, 10);
    nmo_object_id_t front = cube_at(&f, "Front", 100, 0);
    nmo_object_id_t back = cube_at(&f, "Back", -100, 0);
    nmo_3dentity_state_t *entity = fixture_state(&f, flat);
    ASSERT_NOT_NULL(entity);
    entity->world_matrix[0] = 0;
    entity = fixture_state(&f, skew);
    ASSERT_NOT_NULL(entity);
    entity->world_matrix[0] = entity->world_matrix[4] = 1.1f;
    entity->world_matrix[1] = entity->world_matrix[5] = 1.2f;
    nmo_object_id_t groups[] = {
        make_group(&f, "Front first", (nmo_object_id_t[]){front, flat, skew, back}, 4),
        make_group(&f, "Back first", (nmo_object_id_t[]){back, skew, flat, front}, 4),
    };
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int i = 0; i < 2; i++) {
        nmo_engine_ray_point_t hit;
        ASSERT_EQ(NMO_OK, nmo_engine_box_raycast(f.engine, (nmo_vector_t){0},
                      (nmo_vector_t){1, 0, 0}, 200, groups[i], f.owner_id, &hit));
        ASSERT_EQ(front, hit.object);
        ASSERT_FLOAT_EQ(99.5f, hit.distance, 0);
    }
    fixture_end(&f);
}

TEST(engine_logics, box_raycast_uses_the_requested_depth)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t far_cube = cube_at(&f, "Far", 400, 0);
    nmo_object_id_t group = make_group(&f, "Boxes", &far_cube, 1);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_ray_point_t hit;
    const nmo_vector_t origin = {0}, direction = {1, 0, 0};
    ASSERT_EQ(NMO_OK, nmo_engine_box_raycast(f.engine, origin, direction, 399.5f, group, 0, &hit));
    ASSERT_EQ(0u, hit.object);
    ASSERT_EQ(NMO_OK, nmo_engine_box_raycast(f.engine, origin, direction, 500, group, 0, &hit));
    ASSERT_EQ(far_cube, hit.object);
    ASSERT_FLOAT_EQ(399.5f, hit.distance, 0);
    fixture_end(&f);
}

TEST(engine_logics, proximity_and_modify_component)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t near_cube = cube_at(&f, "Near", 3.0f, 0.0f);
    ASSERT_TRUE(near_cube != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    /* The owner (at the origin) and Near, 3 apart: within 5, not within 2 */
    nmo_object_id_t within = block(&f, GUID_PROXIMITY, "Within 5");
    nmo_object_id_t beyond = block(&f, GUID_PROXIMITY, "Within 2");
    const float five = 5.0f, two = 2.0f;
    fixture_input_value(&f, BLOCK_PIN(&f, within, 0), &five, sizeof(five));
    fixture_input_value(&f, BLOCK_PIN(&f, beyond, 0), &two, sizeof(two));
    for (int i = 0; i < 2; i++) {
        nmo_object_id_t p = i == 0 ? within : beyond;
        fixture_input_int(&f, BLOCK_PIN(&f, p, 1), (int32_t)f.owner_id);
        fixture_input_int(&f, BLOCK_PIN(&f, p, 2), (int32_t)near_cube);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, p, 0), 0);
    }
    nmo_object_id_t in_range = nop_after(&f, BLOCK_OUT(&f, within, 0), 0);
    nmo_object_id_t out_range = nop_after(&f, BLOCK_OUT(&f, beyond, 1), 0);
    /* Modify Component of a vector: Y only */
    nmo_object_id_t modify = block(&f, GUID_MODIFY_COMPONENT, "Modify Component");
    const float vin[3] = {1.0f, 2.0f, 3.0f}, nine = 9.0f;
    fixture_input_value(&f, BLOCK_PIN(&f, modify, 0), vin, sizeof(vin));
    nmo_object_id_t y = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, modify, NMO_SCRIPT_EDIT_PARAM_IN,
                                                    CKPGUID_FLOAT, "Y", &y));
    fixture_input_value(&f, y, &nine, sizeof(nine));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, modify, 0), 0);
    nmo_object_id_t settings = local_of(&f, modify, 0);
    ASSERT_TRUE(settings != 0);
    start(&f);
    const uint32_t flags = 0x70000004u; /* a vector, Modify Y */
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, settings, &flags, sizeof(flags)));

    step(&f, 1);
    ASSERT_EQ(1u, runs(&f, in_range));
    ASSERT_EQ(1u, runs(&f, out_range));
    float distance = 0.0f;
    read_value(&f, BLOCK_POUT(&f, within, 0), &distance, sizeof(distance));
    ASSERT_FLOAT_EQ(3.0f, distance, 1e-6f);
    float v[3] = {0, 0, 0};
    read_value(&f, BLOCK_POUT(&f, modify, 0), v, sizeof(v));
    ASSERT_FLOAT_EQ(1.0f, v[0], 0.0f);
    ASSERT_FLOAT_EQ(9.0f, v[1], 0.0f);
    ASSERT_FLOAT_EQ(3.0f, v[2], 0.0f);
    fixture_end(&f);
}

TEST(engine_logics, ray_boxes_obstacles_and_the_view_frustum)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t cube = cube_at(&f, "Cube", 10.0f, 0.0f);
    nmo_object_id_t far_end = cube_at(&f, "Far End", 20.0f, 0.0f);
    nmo_object_id_t ahead = cube_at(&f, "Ahead", 0.0f, 10.0f);
    nmo_object_id_t camera = fixture_create(&f, NMO_CID_CAMERA, "Camera");
    nmo_camera_state_t *lens = (nmo_camera_state_t *)fixture_state(&f, camera);
    ASSERT_TRUE(cube != 0 && far_end != 0 && ahead != 0 && lens != NULL);
    memset(lens->entity.world_matrix, 0, sizeof(lens->entity.world_matrix));
    lens->entity.world_matrix[0] = lens->entity.world_matrix[5] = lens->entity.world_matrix[10] = 1.0f;
    lens->entity.world_matrix[15] = 1.0f;
    lens->entity.has_entityndata_chunk = 1;
    lens->projection_type = 1; /* perspective */
    lens->fov = 1.0f;
    lens->aspect_width = 4;
    lens->aspect_height = 3;
    lens->near_plane = 1.0f;
    lens->far_plane = 100.0f;
    const nmo_object_id_t members[1] = {cube};
    nmo_object_id_t group = make_group(&f, "Boxes", members, 1);
    ASSERT_TRUE(group != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t ray = block(&f, GUID_RAY_BOX_INTERSECTION, "Ray Box");
    target_of(&f, ray, f.owner_id);
    const float origin[3] = {0, 0, 0}, along_x[3] = {1, 0, 0};
    fixture_input_value(&f, BLOCK_PIN(&f, ray, 0), origin, sizeof(origin));
    fixture_input_value(&f, BLOCK_PIN(&f, ray, 1), along_x, sizeof(along_x));
    fixture_input_int(&f, BLOCK_PIN(&f, ray, 4), (int32_t)group);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, ray, 0), 0);
    nmo_object_id_t hit = nop_after(&f, BLOCK_OUT(&f, ray, 0), 0);
    nmo_object_id_t between = block(&f, GUID_OBJECT_BETWEEN, "Object Between");
    fixture_input_int(&f, BLOCK_PIN(&f, between, 0), (int32_t)f.owner_id);
    fixture_input_int(&f, BLOCK_PIN(&f, between, 1), (int32_t)far_end);
    fixture_input_int(&f, BLOCK_PIN(&f, between, 2), 1); /* boxes only */
    fixture_input_int(&f, BLOCK_PIN(&f, between, 3), 0); /* every 3D object */
    fixture_link(&f, f.script_in, BLOCK_IN(&f, between, 0), 0);
    nmo_object_id_t blocked = nop_after(&f, BLOCK_OUT(&f, between, 0), 0);
    nmo_object_id_t seen = block(&f, GUID_IS_IN_VIEW_FRUSTUM, "Ahead In View");
    nmo_object_id_t unseen = block(&f, GUID_IS_IN_VIEW_FRUSTUM, "Side In View");
    fixture_input_int(&f, BLOCK_PIN(&f, seen, 0), (int32_t)ahead);
    fixture_input_int(&f, BLOCK_PIN(&f, unseen, 0), (int32_t)cube);
    fixture_input_int(&f, BLOCK_PIN(&f, seen, 1), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, unseen, 1), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, seen, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, unseen, 0), 0);
    nmo_object_id_t inside = nop_after(&f, BLOCK_OUT(&f, seen, 0), 0);
    nmo_object_id_t outside = nop_after(&f, BLOCK_OUT(&f, unseen, 1), 0);
    start(&f);
    eng_render_attach_camera(f.engine, camera);
    /* the extents are the last render's (GetRenderExtents): render once before the blocks run */
    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));

    step(&f, 1);
    ASSERT_EQ(1u, runs(&f, hit));
    uint32_t object = 0;
    float point[3] = {0, 0, 0}, normal[3] = {0, 0, 0}, distance = 0.0f;
    read_value(&f, BLOCK_POUT(&f, ray, 0), &object, sizeof(object));
    read_value(&f, BLOCK_POUT(&f, ray, 1), point, sizeof(point));
    read_value(&f, BLOCK_POUT(&f, ray, 2), normal, sizeof(normal));
    read_value(&f, BLOCK_POUT(&f, ray, 3), &distance, sizeof(distance));
    ASSERT_EQ((uint32_t)cube, object);
    ASSERT_FLOAT_EQ(9.5f, point[0], 1e-5f);
    ASSERT_FLOAT_EQ(-1.0f, normal[0], 0.0f);
    ASSERT_FLOAT_EQ(9.5f, distance, 1e-5f);
    ASSERT_EQ(1u, runs(&f, blocked));
    read_value(&f, BLOCK_POUT(&f, between, 0), &object, sizeof(object));
    ASSERT_EQ((uint32_t)cube, object);
    ASSERT_EQ(1u, runs(&f, inside));
    ASSERT_EQ(1u, runs(&f, outside));
    float extents[4] = {0, 0, 0, 0};
    read_value(&f, BLOCK_POUT(&f, seen, 0), extents, sizeof(extents));
    /* A unit cube 10 ahead sits around the middle of the 640 by 480 view */
    ASSERT_TRUE(extents[0] < 320.0f && extents[2] > 320.0f);
    ASSERT_TRUE(extents[1] < 240.0f && extents[3] > 240.0f);
    fixture_end(&f);
}

TEST(engine_logics, timer_demands_duration_after_reset_and_before_publishing_the_new_elapsed_time)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t timer = block(&f, NMO_GUID(0xa2a5a63a, 0xe4e7e8e5), "Timer");
    nmo_object_id_t done = nop_after(&f, BLOCK_OUT(&f, timer, 0), 0);
    nmo_object_id_t late = nop_after(&f, BLOCK_OUT(&f, timer, 1), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, timer, 0), 0);
    nmo_object_id_t offset = 0, operation = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_TIME, "Offset", &offset));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, offset, "0m 0s 3ms"));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, NMO_OP_GUID_ADD,
                  BLOCK_POUT(&f, timer, 0), offset, 0, &operation));
    const nmo_parameteroperation_state_t *state = fixture_state(&f, operation);
    ASSERT_NOT_NULL(state);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, nmo_parameteroperation_out_id(state),
                                                        BLOCK_PIN(&f, timer, 0)));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    float previous = 9.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, BLOCK_POUT(&f, timer, 0),
                                                &previous, sizeof(previous)));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 5));
    ASSERT_EQ(1u, runs(&f, done));
    ASSERT_EQ(0u, runs(&f, late));
    float elapsed = 0.0f;
    read_value(&f, BLOCK_POUT(&f, timer, 0), &elapsed, sizeof(elapsed));
    ASSERT_FLOAT_EQ(5.0f, elapsed, 0.0f);
    fixture_end(&f);
}

TEST(engine_logics, collision_queries_use_positions_for_missing_geometry)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t camera = fixture_create(&f, NMO_CID_CAMERA, "Camera");
    nmo_object_id_t empty = fixture_create(&f, NMO_CID_3DENTITY, "Empty mesh");
    nmo_object_id_t point = fixture_create(&f, NMO_CID_3DENTITY, "No mesh");
    nmo_object_id_t parent = fixture_create(&f, NMO_CID_3DENTITY, "Behind camera");
    nmo_object_id_t mesh = fixture_create(&f, NMO_CID_MESH, "Empty");
    ASSERT_TRUE(place_entity(&f, camera, 0, 0, 0, 0));
    ASSERT_TRUE(place_entity(&f, point, 0, 1, 20, 0));
    ASSERT_TRUE(place_entity(&f, parent, 0, 0, -20, 0));
    ASSERT_TRUE(place_entity(&f, empty, 0, 0, 20, parent));
    ((nmo_3dentity_state_t *)fixture_state(&f, empty))->current_mesh = nmo_ref_from_id(mesh);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_ENGINE_FIRST_ABOVE, nmo_engine_collision_vertical_overlap(f.engine, point, empty));
    ASSERT_EQ(NMO_ENGINE_SECOND_ABOVE, nmo_engine_collision_vertical_overlap(f.engine, empty, point));
    ASSERT_FALSE(nmo_engine_collision_faces(f.engine, point, empty));
    for (int local = 0; local < 2; ++local) {
        ASSERT_TRUE(nmo_engine_collision_frustum(f.engine, camera, point, local, false));
        ASSERT_TRUE(nmo_engine_collision_frustum(f.engine, camera, point, local, true));
        ASSERT_FALSE(nmo_engine_collision_frustum(f.engine, camera, parent, local, false));
        ASSERT_TRUE(nmo_engine_collision_frustum(f.engine, camera, parent, local, true));
    }
    eng_entity_set_user_box(f.engine, eng_entity_index(f.engine, point),
                            &(nmo_vector_t){-1, -3, -1}, &(nmo_vector_t){1, 1, 1}, true);
    ASSERT_EQ(NMO_ENGINE_HEIGHT_CONTAINED, nmo_engine_collision_vertical_overlap(f.engine, point, empty));
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_logics, the_virtools_pack_registers_the_entire_dll);
    REGISTER_TEST(engine_logics, per_second_scales_all_components_of_wide_parameters);
    REGISTER_TEST(engine_logics, timer_demands_duration_after_reset_and_before_publishing_the_new_elapsed_time);
    REGISTER_TEST(engine_logics, while_and_bool_events_follow_their_conditions);
    REGISTER_TEST(engine_logics, fifo_and_lifo_release_their_inputs_in_order);
    REGISTER_TEST(engine_logics, priority_locks_lower_inputs_until_reset);
    REGISTER_TEST(engine_logics, trigger_event_stop_and_go_and_chrono_follow_activity);
    REGISTER_TEST(engine_logics, hierarchy_parser_walks_the_target_depth_first);
    REGISTER_TEST(engine_logics, interpolators_blend_matrices_orientations_and_integers);
    REGISTER_TEST(engine_logics, parameter_type_queries_follow_registered_derivation);
    REGISTER_TEST(engine_logics, message_data_carries_the_senders_parameters);
    REGISTER_TEST(engine_logics, received_message_resolves_live_objects_and_keeps_its_type_id);
    REGISTER_TEST(engine_logics, group_blocks_add_remove_combine_and_clear);
    REGISTER_TEST(engine_logics, rendezvous_and_critical_sections_hold_objects_back);
    REGISTER_TEST(engine_logics, box_raycast_skips_singular_transforms_in_either_order);
    REGISTER_TEST(engine_logics, box_raycast_uses_the_requested_depth);
    REGISTER_TEST(engine_logics, proximity_and_modify_component);
    REGISTER_TEST(engine_logics, ray_boxes_obstacles_and_the_view_frustum);
    REGISTER_TEST(engine_logics, collision_queries_use_positions_for_missing_geometry);
TEST_MAIN_END()

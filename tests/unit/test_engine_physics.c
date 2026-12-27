#include "engine_fixture.h"
#include "../../src/engine/engine_internal.h"
#include "../../src/engine/motion/physics/physics_internal.h"

#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/nmo_object_edit.h"
#include "type/nmo_operations.h"
#include "type/nmo_type_guids.h"
#include "object/nmo_ref.h"

#include <math.h>

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)
#define GUID_PHYSICALIZE NMO_GUID(0x7522370e, 0x37ec15ec)
#define GUID_IMPULSE NMO_GUID(0x0c7e39bb, 0x16db20d5)
#define GUID_GLOBALS NMO_GUID(0x72af347c, 0x03da71e1)
#define GUID_HINGE NMO_GUID(0x41cd3653, 0x0de60c1d)
#define GUID_SLIDER NMO_GUID(0x2973360e, 0x23d31aa7)
#define GUID_SPRING NMO_GUID(0x24a06a3a, 0x07100fce)
#define GUID_BALL_JOINT NMO_GUID(0x5e624f0a, 0x35160450)
#define GUID_FORCE NMO_GUID(0x56e20c57, 0x0b926068)
#define GUID_COLL_DETECTION NMO_GUID(0x7435488d, 0x201d1188)
#define GUID_CONTINUOUS_CONTACT NMO_GUID(0x199e4cf1, 0x545a78fe)
#define GUID_DELETE_SURFACES NMO_GUID(0x53bf75aa, 0x770c7021)
#define GUID_PROFILER_VALUES NMO_GUID(0x1c8e61d1, 0x32723c6f)
#define GUID_BUOYANCY NMO_GUID(0x2c015f2b, 0x5b147512)
#define GUID_RESET NMO_GUID(0x5714345e, 0x792262ae)

/* An entity saved at `x, y, z` with unit axes */
static nmo_object_id_t place(engine_fixture_t *f, const char *name, float x, float y, float z)
{
    nmo_object_id_t id = fixture_create(f, NMO_CID_3DOBJECT, name);
    nmo_3dentity_state_t *state = (nmo_3dentity_state_t *)fixture_state(f, id);
    if (state == NULL) {
        return 0;
    }
    memset(state->world_matrix, 0, sizeof(state->world_matrix));
    state->world_matrix[0] = state->world_matrix[5] = state->world_matrix[10] = 1.0f;
    state->world_matrix[15] = 1.0f;
    state->world_matrix[12] = x;
    state->world_matrix[13] = y;
    state->world_matrix[14] = z;
    return id;
}

/* A block of `target`, run `delay` frames after the script starts */
static nmo_object_id_t block_of(engine_fixture_t *f, nmo_guid_t guid, const char *name,
                                nmo_object_id_t target, int input, uint32_t delay)
{
    nmo_object_id_t block = fixture_block(f, guid, name);
    if (block == 0 || fixture_target(f, block) == 0) {
        return 0;
    }
    fixture_input_int(f, fixture_target(f, block), (int32_t)target);
    fixture_link(f, f->script_in, BLOCK_IN(f, block, (size_t)input), delay);
    return block;
}

static void input_vector(engine_fixture_t *f, nmo_object_id_t pin, float x, float y, float z)
{
    const float v[3] = {x, y, z};
    fixture_input_value(f, pin, v, sizeof(v));
}

static void input_float(engine_fixture_t *f, nmo_object_id_t pin, float value)
{
    fixture_input_value(f, pin, &value, sizeof(value));
}

/* A provider recording what the engine gives it */
typedef struct recorder {
    nmo_engine_t *engine;
    int objects, destroyed, constraints, constraints_destroyed, pushes, core_pushes, wakes, surfaces_deleted;
    int destroyed_before_last_create, constraints_released_before_body;
    int listens, unlistens;
    nmo_engine_physics_constraint_t last_constraint;
    void *last_object1, *last_object2;
    float gravity[3], push_at[3], push[3];
    float core_push_at[3], core_push_local[3], core_push_world[3];
    float steps[8];
    int step_count;
    nmo_object_id_t mover; /* moved 1 along X each step */
    nmo_object_id_t delete_during_step;
    int bodies_released_during_step, constraints_released_during_step;
    bool replace_during_step;
    nmo_status_t replace_result;
    int handles[16];
    int buoyancies, resets;
    int opened, closed, unlistens_before_close, releases_before_close;
    void *buoyant;
    nmo_engine_physics_buoyancy_t last_buoyancy;
    nmo_status_t buoyancy_status;
    bool reject_objects, reject_constraints;
    nmo_object_id_t observed_contact_off, observed_unphysicalized;
    bool constraint_saw_contact_off, constraint_saw_unphysicalized;
    bool body_saw_contact_off, body_saw_unphysicalized;
} recorder_t;

static nmo_status_t rec_create_object(void *user_data, const nmo_engine_physics_object_t *object,
                                      void **out_handle)
{
    recorder_t *r = (recorder_t *)user_data;
    (void)object;
    *out_handle = &r->handles[r->objects++ % 16];
    return r->reject_objects ? NMO_ERR_INVALID_ARGUMENT : NMO_OK;
}

static void rec_destroy_object(void *user_data, void *handle)
{
    (void)handle;
    recorder_t *recorder = user_data;
    recorder->constraints_released_before_body = recorder->constraints_destroyed;
    if (recorder->engine != NULL && recorder->observed_contact_off != 0) {
        recorder->body_saw_contact_off =
            nmo_engine_io_is_active(recorder->engine, recorder->observed_contact_off);
    }
    if (recorder->engine != NULL && recorder->observed_unphysicalized != 0) {
        recorder->body_saw_unphysicalized =
            nmo_engine_io_is_active(recorder->engine, recorder->observed_unphysicalized);
    }
    recorder->destroyed++;
}

static nmo_status_t rec_create_constraint(void *user_data, const nmo_engine_physics_constraint_t *c,
                                          void *object1, void *object2, void **out_handle)
{
    recorder_t *r = (recorder_t *)user_data;
    r->constraints++;
    r->destroyed_before_last_create = r->constraints_destroyed;
    r->last_constraint = *c;
    r->last_object1 = object1;
    r->last_object2 = object2;
    *out_handle = r;
    return r->reject_constraints ? NMO_ERR_INVALID_ARGUMENT : NMO_OK;
}

static void rec_destroy_constraint(void *user_data, void *handle)
{
    (void)handle;
    recorder_t *recorder = user_data;
    if (recorder->engine != NULL && recorder->observed_contact_off != 0) {
        recorder->constraint_saw_contact_off =
            nmo_engine_io_is_active(recorder->engine, recorder->observed_contact_off);
    }
    if (recorder->engine != NULL && recorder->observed_unphysicalized != 0) {
        recorder->constraint_saw_unphysicalized =
            nmo_engine_io_is_active(recorder->engine, recorder->observed_unphysicalized);
    }
    recorder->constraints_destroyed++;
}

static void rec_push(void *user_data, void *object, const float position[3], const float impulse[3])
{
    recorder_t *r = (recorder_t *)user_data;
    (void)object;
    r->pushes++;
    memcpy(r->push_at, position, sizeof(r->push_at));
    memcpy(r->push, impulse, sizeof(r->push));
}

static void rec_push_core(void *user_data, void *object, const float position[3],
                          const float impulse_local[3], const float impulse_world[3])
{
    recorder_t *r = user_data;
    (void)object;
    r->core_pushes++;
    memcpy(r->core_push_at, position, sizeof(r->core_push_at));
    memcpy(r->core_push_local, impulse_local, sizeof(r->core_push_local));
    memcpy(r->core_push_world, impulse_world, sizeof(r->core_push_world));
}

static void rec_wake_up(void *user_data, void *object)
{
    (void)object;
    ((recorder_t *)user_data)->wakes++;
}

static void rec_delete_surfaces(void *user_data)
{
    ((recorder_t *)user_data)->surfaces_deleted++;
}

static nmo_status_t rec_add_buoyancy(void *user_data, void *object,
                                     const nmo_engine_physics_buoyancy_t *buoyancy)
{
    recorder_t *r = (recorder_t *)user_data;
    r->buoyancies++;
    r->buoyant = object;
    r->last_buoyancy = *buoyancy;
    return r->buoyancy_status;
}

static void rec_reset(void *user_data)
{
    ((recorder_t *)user_data)->resets++;
}

static void rec_open_world(void *user_data)
{
    ((recorder_t *)user_data)->opened++;
}

static void rec_close_world(void *user_data)
{
    recorder_t *recorder = user_data;
    recorder->closed++;
    recorder->unlistens_before_close = recorder->unlistens;
    recorder->releases_before_close = recorder->destroyed + recorder->constraints_destroyed;
}

static void rec_listen(void *user_data, void *object, bool listen)
{
    recorder_t *recorder = user_data;
    ASSERT_NOT_NULL(object);
    if (listen) recorder->listens++;
    else recorder->unlistens++;
}

static void rec_set_gravity(void *user_data, const float gravity[3])
{
    memcpy(((recorder_t *)user_data)->gravity, gravity, 3u * sizeof(float));
}

static void rec_simulate(void *user_data, nmo_engine_t *engine, float seconds)
{
    recorder_t *r = (recorder_t *)user_data;
    if (r->step_count < 8) {
        r->steps[r->step_count] = seconds;
    }
    r->step_count++;
    if (r->replace_during_step) {
        r->replace_during_step = false;
        r->replace_result = nmo_engine_replace_physics_provider(engine, NULL, NULL);
    }
    if (r->delete_during_step != 0) {
        nmo_engine_destroy_object(engine, r->delete_during_step);
        r->delete_during_step = 0;
        r->bodies_released_during_step = r->destroyed;
        r->constraints_released_during_step = r->constraints_destroyed;
    }
    float m[16];
    if (nmo_engine_physics_object(engine, r->mover, NULL) &&
        nmo_engine_entity_world_matrix(engine, r->mover, m)) {
        m[12] += 1.0f;
        nmo_engine_set_entity_world_matrix(engine, r->mover, m, false);
    }
}

typedef struct profiler_clock {
    uint64_t now;
} profiler_clock_t;

static bool read_profiler_clock(void *user, uint64_t *out_ns)
{
    profiler_clock_t *clock = user;
    clock->now += 1000000u;
    *out_ns = clock->now;
    return true;
}

TEST(engine_physics, blocks_feed_the_provider)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = place(&f, "A", 0.0f, 0.0f, 0.0f);
    nmo_object_id_t b = place(&f, "B", 5.0f, 0.0f, 0.0f);
    nmo_object_id_t joint = place(&f, "Joint", 1.0f, 2.0f, 3.0f);
    ASSERT_TRUE(a != 0 && b != 0 && joint != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    /* Frame 0: gravity and time factor, A physical (a ball), a force on it, a hinge to B */
    nmo_object_id_t globals = fixture_block(&f, GUID_GLOBALS, "Globals");
    ASSERT_TRUE(globals != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, globals, 0), 0);
    input_vector(&f, BLOCK_PIN(&f, globals, 0), 0.0f, -20.0f, 0.0f);
    input_float(&f, BLOCK_PIN(&f, globals, 1), 2.0f);
    nmo_object_id_t physicalize_a = block_of(&f, GUID_PHYSICALIZE, "Physicalize A", a, 0, 0);
    nmo_object_id_t again = block_of(&f, GUID_PHYSICALIZE, "Again", a, 0, 0);
    nmo_object_id_t force = block_of(&f, GUID_FORCE, "Force", a, 0, 0);
    nmo_object_id_t hinge = block_of(&f, GUID_HINGE, "Hinge", a, 0, 0);
    /* Frame 1: B physical, then a push on A; frame 2: A not physical, the hinge shut down */
    nmo_object_id_t physicalize_b = block_of(&f, GUID_PHYSICALIZE, "Physicalize B", b, 0, 1);
    nmo_object_id_t impulse = block_of(&f, GUID_IMPULSE, "Impulse", a, 0, 1);
    nmo_object_id_t unphysicalize = block_of(&f, GUID_PHYSICALIZE, "Unphysicalize", a, 1, 2);
    ASSERT_TRUE(physicalize_a != 0 && again != 0 && force != 0 && hinge != 0 && physicalize_b != 0 &&
                impulse != 0 && unphysicalize != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, hinge, 1), 2); /* its Shutdown */
    nmo_object_id_t out1 = fixture_block(&f, GUID_NOP, "Out1");
    nmo_object_id_t out2 = fixture_block(&f, GUID_NOP, "Out2");
    ASSERT_TRUE(out1 != 0 && out2 != 0);
    fixture_link(&f, BLOCK_OUT(&f, again, 0), BLOCK_IN(&f, out1, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, unphysicalize, 1), BLOCK_IN(&f, out2, 0), 0);
    input_float(&f, BLOCK_PIN(&f, physicalize_a, 1), 0.6f); /* Friction */
    input_float(&f, BLOCK_PIN(&f, physicalize_a, 3), 2.0f); /* Mass */
    input_vector(&f, BLOCK_PIN(&f, force, 0), 1.0f, 0.0f, 0.0f);
    fixture_input_int(&f, BLOCK_PIN(&f, force, 1), (int32_t)a); /* A's own space */
    input_vector(&f, BLOCK_PIN(&f, force, 2), 0.0f, 3.0f, 0.0f);
    input_float(&f, BLOCK_PIN(&f, force, 4), 5.0f);
    fixture_input_int(&f, BLOCK_PIN(&f, hinge, 0), (int32_t)b);
    fixture_input_int(&f, BLOCK_PIN(&f, hinge, 1), (int32_t)joint);
    fixture_input_int(&f, BLOCK_PIN(&f, hinge, 2), 1);
    input_float(&f, BLOCK_PIN(&f, hinge, 3), -90.0f);
    input_float(&f, BLOCK_PIN(&f, hinge, 4), 90.0f);
    input_vector(&f, BLOCK_PIN(&f, impulse, 0), 0.0f, 1.0f, 0.0f);
    input_vector(&f, BLOCK_PIN(&f, impulse, 2), 0.0f, 0.0f, 2.0f);
    fixture_commit(&f, NULL);
    recorder_t r;
    memset(&r, 0, sizeof(r));
    r.mover = a;
    nmo_engine_physics_provider_t provider = {
        .user_data = &r,
        .create_object = rec_create_object,
        .destroy_object = rec_destroy_object,
        .create_constraint = rec_create_constraint,
        .destroy_constraint = rec_destroy_constraint,
        .push = rec_push,
        .wake_up = rec_wake_up,
        .set_gravity = rec_set_gravity,
        .simulate = rec_simulate,
    };
    nmo_engine_set_physics_provider(f.engine, &provider);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    /* A physical once (again: Out1 only); a ball, its surface name empty, so no collision */
    nmo_engine_physics_object_t object;
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, a, &object));
    ASSERT_EQ(1, r.objects);
    ASSERT_EQ(1u, runs(&f, out1));
    ASSERT_EQ(NMO_ENGINE_PHYSICS_BALL, object.shape);
    ASSERT_FALSE(object.enable_collision);
    ASSERT_FLOAT_EQ(0.6f, object.friction, 0.0001f);
    ASSERT_FLOAT_EQ(2.0f, object.mass, 0.0001f);
    float gravity[3];
    nmo_engine_physics_gravity(f.engine, gravity);
    ASSERT_FLOAT_EQ(-20.0f, gravity[1], 0.0001f);
    ASSERT_FLOAT_EQ(-20.0f, r.gravity[1], 0.0001f);
    /* The force now (A is physical), the hinge waits for B */
    ASSERT_EQ(1, nmo_engine_physics_constraint_count(f.engine));
    nmo_engine_physics_constraint_t c;
    ASSERT_TRUE(nmo_engine_physics_constraint(f.engine, 0, &c));
    ASSERT_EQ(NMO_ENGINE_PHYSICS_FORCE, c.kind);
    ASSERT_FLOAT_EQ(1.0f, c.anchor[0], 0.0001f);
    ASSERT_FLOAT_EQ(5.0f, c.axis[1], 0.0001f);
    /* The step: the frame time smoothed (20 / 4) times the time factor (2 / 1000), then A moved */
    ASSERT_EQ(1, r.step_count);
    ASSERT_FLOAT_EQ(0.01f, r.steps[0], 0.00001f);
    float m[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, a, m));
    ASSERT_FLOAT_EQ(1.0f, m[12], 0.0001f);

    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    /* B physical: the hinge at the joint's place, about its Z axis, limited in radians */
    ASSERT_EQ(2, nmo_engine_physics_constraint_count(f.engine));
    ASSERT_TRUE(nmo_engine_physics_constraint(f.engine, 1, &c));
    ASSERT_EQ(NMO_ENGINE_PHYSICS_HINGE, c.kind);
    ASSERT_EQ(a, c.object1);
    ASSERT_EQ(b, c.object2);
    ASSERT_FLOAT_EQ(2.0f, c.anchor[1], 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, c.axis[2], 0.0001f);
    ASSERT_TRUE(c.limited);
    ASSERT_FLOAT_EQ(1.5707963f, c.upper, 0.0001f);
    ASSERT_TRUE(r.last_object1 != NULL && r.last_object2 != NULL && r.last_object1 != r.last_object2);
    /* The push: 10 along Z (Direction normalized), at the point, A woken first */
    ASSERT_EQ(1, r.pushes);
    ASSERT_EQ(1, r.wakes);
    ASSERT_FLOAT_EQ(1.0f, r.push_at[1], 0.0001f);
    ASSERT_FLOAT_EQ(10.0f, r.push[2], 0.0001f);
    ASSERT_FLOAT_EQ(0.0175f, r.steps[1], 0.00001f); /* (20 + 3 * 5) / 4 * 0.002 */

    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_FALSE(nmo_engine_physics_object(f.engine, a, NULL));
    ASSERT_EQ(1, r.destroyed);
    ASSERT_EQ(1u, runs(&f, out2));
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, b, NULL));
    ASSERT_EQ(2, r.constraints_destroyed); /* the hinge and force went with A */
    fixture_end(&f);
}

typedef struct operation_trace {
    nmo_object_id_t ids[24];
    size_t count;
} operation_trace_t;

static void trace_operations(const nmo_engine_event_t *event, void *user)
{
    if (event->kind != NMO_ENGINE_EVENT_OPERATION) return;
    operation_trace_t *trace = user;
    if (trace->count < sizeof(trace->ids) / sizeof(trace->ids[0])) {
        trace->ids[trace->count] = event->object_id;
    }
    trace->count++;
}

TEST(engine_physics, force_samples_its_parameters_on_every_creation_attempt)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t body = place(&f, "Body", 0, 0, 0);
    ASSERT_TRUE(body != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize", body, 0, 2) != 0);
    nmo_object_id_t force = block_of(&f, GUID_FORCE, "Force", body, 0, 0);
    ASSERT_TRUE(force != 0);
    const int pins[] = {0, 2, 4};
    const nmo_guid_t types[] = {CKPGUID_VECTOR, CKPGUID_VECTOR, CKPGUID_FLOAT};
    const char *const values[] = {"2,0,0", "0,3,0", "4"};
    nmo_object_id_t operations[3] = {0};
    for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); i++) {
        nmo_object_id_t operand = 0;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                        types[i], "Operand", &operand));
        ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, operand, values[i]));
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, NMO_OP_GUID_ADD,
                                                        operand, operand, 0, &operations[i]));
        const nmo_parameteroperation_state_t *op = fixture_state(&f, operations[i]);
        ASSERT_NOT_NULL(op);
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, nmo_parameteroperation_out_id(op),
                                                            BLOCK_PIN(&f, force, pins[i])));
    }
    fixture_commit(&f, NULL);
    operation_trace_t trace = {0};
    nmo_engine_set_trace(f.engine, trace_operations, &trace);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (size_t frame = 0; frame < 3; frame++) {
        const size_t before = trace.count;
        const size_t attempts = frame == 0 ? 2 : 1; /* initial call and pre-simulation retries */
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(before + attempts * 3, trace.count);
        for (size_t i = 0; i < attempts * 3; i++) {
            ASSERT_EQ(operations[i % 3], trace.ids[before + i]);
        }
        ASSERT_EQ(frame == 2 ? 1u : 0u, nmo_engine_physics_constraint_count(f.engine));
    }
    nmo_engine_physics_constraint_t constraint;
    ASSERT_TRUE(nmo_engine_physics_constraint(f.engine, 0, &constraint));
    ASSERT_FLOAT_EQ(4.0f, constraint.anchor[0], 0.0f);
    ASSERT_FLOAT_EQ(8.0f, constraint.axis[1], 0.0f);
    fixture_end(&f);
}

TEST(engine_physics, force_replaces_a_near_zero_direction_with_positive_x)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = place(&f, "A", 0, 0, 0);
    ASSERT_TRUE(a != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize", a, 0, 0) != 0);
    nmo_object_id_t force = block_of(&f, GUID_FORCE, "Force", a, 0, 1);
    ASSERT_TRUE(force != 0);
    input_vector(&f, BLOCK_PIN(&f, force, 0), 1.0f, 2.0f, 3.0f);
    fixture_input_int(&f, BLOCK_PIN(&f, force, 1), (int32_t)a);
    input_vector(&f, BLOCK_PIN(&f, force, 2), 0.0f, 0.001f, 0.0f);
    input_float(&f, BLOCK_PIN(&f, force, 4), 5.0f);
    fixture_commit(&f, NULL);
    recorder_t recorder = {0};
    const nmo_engine_physics_provider_t provider = {
        .user_data = &recorder, .create_object = rec_create_object,
        .create_constraint = rec_create_constraint, .destroy_constraint = rec_destroy_constraint,
    };
    nmo_engine_set_physics_provider(f.engine, &provider);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, recorder.constraints);
    ASSERT_EQ(NMO_ENGINE_PHYSICS_FORCE, recorder.last_constraint.kind);
    ASSERT_TRUE(recorder.last_constraint.anchor_is_core_space);
    ASSERT_FLOAT_EQ(2.0f, recorder.last_constraint.anchor[1], 0.0f);
    ASSERT_FLOAT_EQ(5.0f, recorder.last_constraint.axis[0], 0.0f);
    ASSERT_FLOAT_EQ(0.0f, recorder.last_constraint.axis[1], 0.0f);
    ASSERT_FLOAT_EQ(0.0f, recorder.last_constraint.axis[2], 0.0f);
    fixture_end(&f);
}

TEST(engine_physics, impulse_settings_rename_pins_and_their_real_sources)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t impulse = fixture_block(&f, GUID_IMPULSE, "Impulse");
    ASSERT_TRUE(impulse != 0);
    nmo_object_id_t pins[5];
    for (size_t i = 0; i < 5; i++) {
        pins[i] = BLOCK_PIN(&f, impulse, i);
        ASSERT_TRUE(pins[i] != 0);
    }
    const nmo_behavior_state_t *state = fixture_state(&f, impulse);
    ASSERT_NOT_NULL(state);
    nmo_object_id_t setting = nmo_behavior_ref_array_get_id(&state->local_parameters, 0);
    nmo_object_id_t sources[3] = {0};
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_VECTOR, "Application point", &sources[0]));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, sources[0], "1,2,3"));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, sources[0], pins[0]));
    nmo_object_id_t shared = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_IN,
                                                    CKPGUID_3DENTITY, "Shared input", &shared));
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, shared, &sources[1]));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, shared, pins[1]));
    nmo_object_id_t operation = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, NMO_OP_GUID_ADD,
                                                    sources[0], sources[0], 0, &operation));
    const nmo_parameteroperation_state_t *op = fixture_state(&f, operation);
    ASSERT_NOT_NULL(op);
    sources[2] = nmo_parameteroperation_out_id(op);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, sources[2], pins[2]));
    ASSERT_EQ(NMO_OK, nmo_script_edit_disconnect_parameter(f.tx, pins[3]));
    fixture_commit(&f, NULL);
    ASSERT_STR_EQ("Direction", nmo_engine_object_name(f.engine, pins[2]));
    ASSERT_STR_EQ("Application point", nmo_engine_object_name(f.engine, sources[0]));
    operation_trace_t trace = {0};
    nmo_engine_set_trace(f.engine, trace_operations, &trace);
    const char *const names[2][4] = {
        {"Position", "Referential", "Direction", "Direction Ref"},
        {"Position 1", "Referential 1", "Position 2", "Referential 2"},
    };
    for (int32_t two_points = 1; two_points >= 0; two_points--) {
        int32_t result = -1;
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, setting, &two_points, sizeof(two_points)));
        ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, impulse, &result));
        ASSERT_EQ(NMO_ENGINE_BR_OK, result);
        for (size_t i = 0; i < 4; i++) {
            ASSERT_STR_EQ(names[two_points][i], nmo_engine_object_name(f.engine, pins[i]));
            ASSERT_EQ(pins[i], nmo_engine_object_named(f.engine, names[two_points][i], NMO_CID_PARAMETERIN));
            if (i < 3) ASSERT_STR_EQ(names[two_points][i], nmo_engine_object_name(f.engine, sources[i]));
        }
        ASSERT_EQ(sources[0], nmo_engine_object_named(f.engine, names[two_points][0], NMO_CID_PARAMETERLOCAL));
        ASSERT_EQ(0, nmo_engine_object_named(f.engine, names[!two_points][0], NMO_CID_PARAMETERIN));
        ASSERT_STR_EQ("Shared input", nmo_engine_object_name(f.engine, shared));
        ASSERT_STR_EQ("Impulse", nmo_engine_object_name(f.engine, pins[4]));
    }
    float position[3];
    read_value(&f, sources[0], position, sizeof(position));
    ASSERT_FLOAT_EQ(2.0f, position[1], 0.0f);
    ASSERT_EQ(0u, trace.count);
    fixture_end(&f);
}

TEST(engine_physics, impulse_core_projection_uses_rotation_without_entity_scale)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t piece = place(&f, "Piece", 3.0f, 4.0f, 0.0f);
    ASSERT_TRUE(piece != 0);
    /* Turn halfway about Z and scale each axis differently. */
    nmo_3dentity_state_t *state = (nmo_3dentity_state_t *)fixture_state(&f, piece);
    ASSERT_NOT_NULL(state);
    state->world_matrix[0] = -2.0f;
    state->world_matrix[5] = -3.0f;
    state->world_matrix[10] = 4.0f;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t physicalize = block_of(&f, GUID_PHYSICALIZE, "Physicalize", piece, 0, 0);
    nmo_object_id_t impulse = block_of(&f, GUID_IMPULSE, "Impulse", piece, 0, 1);
    ASSERT_TRUE(physicalize != 0 && impulse != 0);
    input_vector(&f, BLOCK_PIN(&f, impulse, 0), 0.0f, 1.0f, 0.0f);
    fixture_input_int(&f, BLOCK_PIN(&f, impulse, 1), (int32_t)piece);
    input_vector(&f, BLOCK_PIN(&f, impulse, 2), 0.0f, 1.0f, 0.0f);
    fixture_input_int(&f, BLOCK_PIN(&f, impulse, 3), (int32_t)piece);
    input_float(&f, BLOCK_PIN(&f, impulse, 4), 5.0f);
    fixture_commit(&f, NULL);
    recorder_t r;
    memset(&r, 0, sizeof(r));
    nmo_engine_physics_provider_t provider = {
        .user_data = &r,
        .create_object = rec_create_object,
        .destroy_object = rec_destroy_object,
        .push = rec_push,
        .wake_up = rec_wake_up,
    };
    const nmo_engine_physics_provider_extensions_t extensions = {
        .struct_size = sizeof(extensions), .push_core = rec_push_core,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_replace_physics_provider_ex(f.engine, &provider, NULL, &extensions));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(0, r.pushes);
    ASSERT_EQ(1, r.core_pushes);
    ASSERT_FLOAT_EQ(0.0f, r.core_push_at[0], 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, r.core_push_at[1], 0.0001f);
    ASSERT_FLOAT_EQ(5.0f, r.core_push_local[1], 0.0001f);
    ASSERT_FLOAT_EQ(-5.0f, r.core_push_world[1], 0.0001f);
    fixture_end(&f);
}

static void move_referential_on_wake(void *user, void *handle)
{
    recorder_t *recorder = user;
    rec_wake_up(user, handle);
    const float pose[] = {0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 4, 7, 0, 1};
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(recorder->engine, recorder->mover, pose, false));
}

TEST(engine_physics, impulse_samples_referentials_after_waking_the_body)
{
    for (int32_t two_points = 0; two_points < 2; two_points++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        const nmo_object_id_t body = place(&f, "Body", 0, 0, 0);
        const nmo_object_id_t reference = place(&f, "Referential", 0, 0, 0);
        ASSERT_TRUE(body != 0 && reference != 0);
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        const nmo_object_id_t create = block_of(&f, GUID_PHYSICALIZE, "Physicalize", body, 0, 0);
        const nmo_object_id_t impulse = block_of(&f, GUID_IMPULSE, "Impulse", body, 0, 1);
        ASSERT_TRUE(create != 0 && impulse != 0);
        input_vector(&f, BLOCK_PIN(&f, impulse, 0), 1, 0, 0);
        input_vector(&f, BLOCK_PIN(&f, impulse, 2), 3, 0, 0);
        fixture_input_int(&f, BLOCK_PIN(&f, impulse, 1), (int32_t)reference);
        fixture_input_int(&f, BLOCK_PIN(&f, impulse, 3), (int32_t)reference);
        input_float(&f, BLOCK_PIN(&f, impulse, 4), 5);
        const nmo_behavior_state_t *state = fixture_state(&f, impulse);
        ASSERT_NOT_NULL(state);
        const nmo_object_id_t mode = nmo_behavior_ref_array_get_id(&state->local_parameters, 0);
        fixture_commit(&f, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, mode, &two_points, sizeof(two_points)));

        recorder_t recorder = {.engine = f.engine, .mover = reference};
        const nmo_engine_physics_provider_t provider = {
            .user_data = &recorder, .create_object = rec_create_object, .destroy_object = rec_destroy_object,
            .push = rec_push, .wake_up = move_referential_on_wake,
        };
        nmo_engine_set_physics_provider(f.engine, &provider);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1, recorder.wakes);
        ASSERT_EQ(1, recorder.pushes);
        ASSERT_FLOAT_EQ(4.0f, recorder.push_at[0], 0.0f);
        ASSERT_FLOAT_EQ(8.0f, recorder.push_at[1], 0.0f);
        ASSERT_FLOAT_EQ(0.0f, recorder.push[0], 0.0f);
        ASSERT_FLOAT_EQ(5.0f, recorder.push[1], 0.0f);
        fixture_end(&f);
    }
}

TEST(engine_physics, impulse_separates_world_points_from_known_core_points)
{
    for (int mode = 0; mode < 3; mode++) {
        const int with_core = mode == 1;
        const bool automatic = mode == 2;
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t body = place(&f, "Body", 3, 4, 0);
        nmo_object_id_t reference = place(&f, "External reference", 20, 30, 0);
        ASSERT_TRUE(body != 0 && reference != 0);
        nmo_3dentity_state_t *entity = fixture_state(&f, body);
        ASSERT_NOT_NULL(entity);
        /* NeMo2's quarter-turn probe with scale applied to the published entity. */
        entity->world_matrix[0] = entity->world_matrix[5] = 0.0f;
        entity->world_matrix[1] = 2.0f;
        entity->world_matrix[4] = -3.0f;
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        nmo_object_id_t physicalize = block_of(&f, GUID_PHYSICALIZE, "Physicalize", body, 0, 0);
        nmo_object_id_t relative = block_of(&f, GUID_IMPULSE, "Self", body, 0, 1);
        nmo_object_id_t external = block_of(&f, GUID_IMPULSE, "External", body, 0, 2);
        ASSERT_TRUE(physicalize != 0 && relative != 0 && external != 0);
        const nmo_behavior_state_t *state = fixture_state(&f, physicalize);
        ASSERT_NOT_NULL(state);
        const nmo_object_id_t shift = nmo_behavior_ref_array_get_id(&state->local_parameters, 3);
        fixture_input_int(&f, BLOCK_PIN(&f, physicalize, 7), automatic);
        fixture_input_int(&f, BLOCK_PIN(&f, relative, 1), (int32_t)body);
        fixture_input_int(&f, BLOCK_PIN(&f, external, 1), (int32_t)reference);
        const nmo_object_id_t impulses[] = {relative, external};
        for (size_t i = 0; i < 2; i++) {
            input_vector(&f, BLOCK_PIN(&f, impulses[i], 0), 1, 0, 0);
            input_vector(&f, BLOCK_PIN(&f, impulses[i], 2), 1, 0, 0);
            fixture_input_int(&f, BLOCK_PIN(&f, impulses[i], 3), (int32_t)body);
            input_float(&f, BLOCK_PIN(&f, impulses[i], 4), 5.0f);
        }
        fixture_commit(&f, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, shift, (float[3]){0, 1, 0},
                                                     3u * sizeof(float)));
        recorder_t recorder = {0};
        const nmo_engine_physics_provider_t provider = {
            .user_data = &recorder, .create_object = rec_create_object, .destroy_object = rec_destroy_object,
            .push = rec_push, .wake_up = rec_wake_up,
        };
        const nmo_engine_physics_provider_extensions_t extensions = {
            .struct_size = sizeof(extensions), .push_core = rec_push_core,
        };
        ASSERT_EQ(NMO_OK, nmo_engine_replace_physics_provider_ex(f.engine, &provider, NULL,
                                                                with_core ? &extensions : NULL));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        nmo_engine_physics_object_t object;
        ASSERT_TRUE(nmo_engine_physics_object(f.engine, body, &object));
        ASSERT_EQ(automatic, object.automatic_mass_center);
        ASSERT_EQ(NMO_ENGINE_PHYSICS_BALL, object.shape);
        ASSERT_FLOAT_EQ(automatic ? 0.0f : 1.0f, object.shift_mass_center[1], 0.0f);

        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1, recorder.wakes);
        ASSERT_EQ(with_core, recorder.core_pushes);
        ASSERT_EQ(1 - with_core, recorder.pushes);
        if (with_core) {
            ASSERT_FLOAT_EQ(1.0f, recorder.core_push_at[0], 0.0f);
            ASSERT_FLOAT_EQ(0.0f, recorder.core_push_at[1], 0.0f);
            ASSERT_FLOAT_EQ(5.0f, recorder.core_push_world[1], 0.0f);
        } else {
            ASSERT_FLOAT_EQ(automatic ? 3.0f : 2.0f, recorder.push_at[0], 0.0f);
            ASSERT_FLOAT_EQ(5.0f, recorder.push_at[1], 0.0f);
            ASSERT_FLOAT_EQ(5.0f, recorder.push[1], 0.0f);
        }
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(2, recorder.wakes);
        ASSERT_EQ(with_core, recorder.core_pushes);
        ASSERT_EQ(2 - with_core, recorder.pushes);
        ASSERT_FLOAT_EQ(21.0f, recorder.push_at[0], 0.0f);
        ASSERT_FLOAT_EQ(30.0f, recorder.push_at[1], 0.0f);
        ASSERT_FLOAT_EQ(5.0f, recorder.push[1], 0.0f);
        fixture_end(&f);
    }
}

static void publish_first_simulated_pose(void *user, nmo_engine_t *engine, float seconds)
{
    recorder_t *r = user;
    (void)seconds;
    if (r->step_count++ == 0) {
        const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(engine, r->mover, identity, false));
    }
}

TEST(engine_physics, world_push_uses_only_fresh_provider_published_poses)
{
    const struct {
        bool automatic, unresolved_center;
        uint32_t delay;
        float point[2];
    } cases[] = {
        {true, false, 1, {1, 0}},  /* centered sphere, fresh publication */
        {false, false, 1, {1, 1}}, /* explicit offset, fresh publication */
        {true, false, 2, {4, 8}},  /* centered sphere, missing publication */
        {false, false, 2, {3, 8}}, /* explicit offset, missing publication */
        {true, true, 1, {4, 8}},   /* automatic hull center, fresh publication */
    };
    for (size_t mode = 0; mode < sizeof(cases) / sizeof(cases[0]); mode++) {
        const bool automatic = cases[mode].automatic;
        const bool unresolved_center = cases[mode].unresolved_center;
        engine_fixture_t f;
        fixture_begin_document(&f);
        const nmo_object_id_t body = place(&f, "Body", 0, 0, 0);
        ASSERT_TRUE(body != 0);
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        const nmo_object_id_t physicalize = block_of(&f, GUID_PHYSICALIZE, "Physicalize", body, 0, 0);
        const nmo_object_id_t impulse = block_of(&f, GUID_IMPULSE, "Impulse", body, 0,
                                                 cases[mode].delay);
        ASSERT_TRUE(physicalize != 0 && impulse != 0);
        fixture_input_int(&f, BLOCK_PIN(&f, physicalize, 7), automatic);
        const nmo_behavior_state_t *state = fixture_state(&f, physicalize);
        ASSERT_NOT_NULL(state);
        const nmo_object_id_t shift = nmo_behavior_ref_array_get_id(&state->local_parameters, 3);
        const nmo_object_id_t ball_count = nmo_behavior_ref_array_get_id(&state->local_parameters, 1);
        if (unresolved_center) {
            nmo_object_id_t center = 0, radius = 0;
            ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, physicalize, NMO_SCRIPT_EDIT_PARAM_IN,
                                                            CKPGUID_VECTOR, "Ball Position", &center));
            ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, physicalize, NMO_SCRIPT_EDIT_PARAM_IN,
                                                            CKPGUID_FLOAT, "Ball Radius", &radius));
            input_vector(&f, center, 0, 1, 0);
            input_float(&f, radius, 0.5f);
        }
        input_vector(&f, BLOCK_PIN(&f, impulse, 0), 1, 0, 0);
        fixture_input_int(&f, BLOCK_PIN(&f, impulse, 1), (int32_t)body);
        input_vector(&f, BLOCK_PIN(&f, impulse, 2), 6, 8, 0);
        input_float(&f, BLOCK_PIN(&f, impulse, 4), 5);
        const nmo_behavior_state_t *impulse_state = fixture_state(&f, impulse);
        ASSERT_NOT_NULL(impulse_state);
        const nmo_object_id_t two_points = nmo_behavior_ref_array_get_id(&impulse_state->local_parameters, 0);
        fixture_commit(&f, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, shift, (float[3]){0, 1, 0}, 3u * sizeof(float)));
        if (unresolved_center) {
            ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, ball_count, &(int32_t){1}, sizeof(int32_t)));
        }
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, two_points, &(int32_t){1}, sizeof(int32_t)));

        recorder_t r = {.mover = body};
        const nmo_engine_physics_provider_t provider = {
            .user_data = &r, .create_object = rec_create_object, .destroy_object = rec_destroy_object,
            .push = rec_push, .simulate = publish_first_simulated_pose,
        };
        nmo_engine_set_physics_provider(f.engine, &provider);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        nmo_engine_physics_object_t object;
        ASSERT_TRUE(nmo_engine_physics_object(f.engine, body, &object));
        ASSERT_EQ(unresolved_center ? NMO_ENGINE_PHYSICS_COMPOUND_BALLS : NMO_ENGINE_PHYSICS_BALL,
                  object.shape);
        /* Matches the native probe: after physics publishes, only the entity moves. */
        const float entity_pose[16] = {0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 4, 7, 0, 1};
        ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, body, entity_pose, false));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        if (cases[mode].delay == 2) {
            ASSERT_EQ(0, r.pushes);
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        }
        ASSERT_EQ(1, r.pushes);
        ASSERT_FLOAT_EQ(cases[mode].point[0], r.push_at[0], 0.0f);
        ASSERT_FLOAT_EQ(cases[mode].point[1], r.push_at[1], 0.0f);
        ASSERT_FLOAT_EQ(5.0f, r.push[0], 0.0f);
        ASSERT_FLOAT_EQ(0.0f, r.push[1], 0.0f);
        fixture_end(&f);
    }
}

TEST(engine_physics, impulse_uses_the_float_squared_direction_threshold)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t body = place(&f, "Body", 0, 0, 0);
    ASSERT_TRUE(body != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize", body, 0, 0) != 0);
    nmo_object_id_t below = block_of(&f, GUID_IMPULSE, "Below cutoff", body, 0, 1);
    nmo_object_id_t above = block_of(&f, GUID_IMPULSE, "Above cutoff", body, 0, 2);
    ASSERT_TRUE(below != 0 && above != 0);
    input_vector(&f, BLOCK_PIN(&f, below, 2), 0.01f, 0.000001f, 0.0f);
    /* This squared length falls strictly between 0.0001f and 0.0001. */
    input_vector(&f, BLOCK_PIN(&f, above, 2), 0.01f, 0.000002f, 0.0f);
    fixture_commit(&f, NULL);
    recorder_t recorder = {0};
    const nmo_engine_physics_provider_t provider = {
        .user_data = &recorder, .create_object = rec_create_object, .destroy_object = rec_destroy_object,
        .push = rec_push,
    };
    nmo_engine_set_physics_provider(f.engine, &provider);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, recorder.pushes);
    ASSERT_FLOAT_EQ(10.0f, recorder.push[0], 0.0f);
    ASSERT_FLOAT_EQ(0.0f, recorder.push[1], 0.0f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2, recorder.pushes);
    ASSERT_FLOAT_EQ(0.002f, recorder.push[1], 0.000001f);
    fixture_end(&f);
}

TEST(engine_physics, negative_time_factor_stops_simulation_time)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t globals = fixture_block(&f, GUID_GLOBALS, "Stop physics time");
    ASSERT_TRUE(globals != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, globals, 0), 0);
    input_float(&f, BLOCK_PIN(&f, globals, 1), -1.0f);
    fixture_commit(&f, NULL);

    recorder_t recorder = {0};
    const nmo_engine_physics_provider_t provider = {
        .user_data = &recorder, .simulate = rec_simulate,
    };
    nmo_engine_set_physics_provider(f.engine, &provider);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, recorder.step_count);
    ASSERT_FLOAT_EQ(0.0f, recorder.steps[0], 0.0f);
    fixture_end(&f);
}

static uint32_t float_bits(float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

TEST(engine_physics, physics_step_and_constant_force_use_the_stored_frame_times)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t body = place(&f, "Body", 0, 0, 0);
    ASSERT_TRUE(body != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t globals = fixture_block(&f, GUID_GLOBALS, "Time Factor");
    ASSERT_TRUE(globals != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, globals, 0), 0);
    input_float(&f, BLOCK_PIN(&f, globals, 1), 1.37f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize", body, 0, 0) != 0);
    nmo_object_id_t impulse = block_of(&f, GUID_IMPULSE, "Constant Force", body, 0, 1);
    ASSERT_TRUE(impulse != 0);
    const nmo_behavior_state_t *state = fixture_state(&f, impulse);
    ASSERT_NOT_NULL(state);
    nmo_object_id_t constant_force = nmo_behavior_ref_array_get_id(&state->local_parameters, 1);
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, constant_force, "TRUE"));
    input_vector(&f, BLOCK_PIN(&f, impulse, 2), 1.0f, 0.0f, 0.0f);
    input_float(&f, BLOCK_PIN(&f, impulse, 4), 10.0f);
    fixture_commit(&f, NULL);

    recorder_t recorder = {0};
    const nmo_engine_physics_provider_t provider = {
        .user_data = &recorder, .create_object = rec_create_object, .destroy_object = rec_destroy_object,
        .simulate = rec_simulate, .push = rec_push,
    };
    nmo_engine_set_physics_provider(f.engine, &provider);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 53.096f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.582f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(3, recorder.step_count);
    /* Second step multiplies the unrounded smoothing result. Third step
     * reads the rounded smoothing result saved by the second step. */
    ASSERT_EQ(0x3c94f982u, float_bits(recorder.steps[0]));
    ASSERT_EQ(0x3c9e4190u, float_bits(recorder.steps[1]));
    ASSERT_EQ(0x3caecea9u, float_bits(recorder.steps[2]));
    ASSERT_EQ(1, recorder.pushes);
    ASSERT_EQ(0x3e3a37e2u, float_bits(recorder.push[0])); /* 10 times the first stored step */
    fixture_end(&f);
}

/* A mesh with a vertex, for a polygon shape */
static nmo_object_id_t small_mesh(engine_fixture_t *f)
{
    nmo_object_id_t mesh = fixture_create(f, NMO_CID_MESH, "Mesh");
    nmo_mesh_state_t *state = (nmo_mesh_state_t *)fixture_state(f, mesh);
    if (state == NULL) {
        return 0;
    }
    state->vertices = (nmo_vertex_t *)nmo_arena_alloc(nmo_document_internal_arena(f->document),
                                                      sizeof(nmo_vertex_t), _Alignof(nmo_vertex_t));
    if (state->vertices == NULL) {
        return 0;
    }
    memset(state->vertices, 0, sizeof(nmo_vertex_t));
    state->vertex_count = 1;
    return mesh;
}

TEST(engine_physics, a_recreated_body_does_not_inherit_the_previous_world_push_pose)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    const nmo_object_id_t body = place(&f, "Body", 0, 0, 0);
    const nmo_object_id_t mesh = small_mesh(&f);
    ASSERT_TRUE(body != 0 && mesh != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    const nmo_object_id_t first = block_of(&f, GUID_PHYSICALIZE, "Create body", body, 0, 0);
    const nmo_object_id_t remove = block_of(&f, GUID_PHYSICALIZE, "Unphysicalize", body, 1, 1);
    const nmo_object_id_t recreate = fixture_block(&f, GUID_PHYSICALIZE, "Recreate body");
    const nmo_object_id_t impulse = fixture_block(&f, GUID_IMPULSE, "Core impulse");
    ASSERT_TRUE(first != 0 && remove != 0 && recreate != 0 && impulse != 0);
    fixture_input_int(&f, fixture_target(&f, recreate), (int32_t)body);
    fixture_input_int(&f, fixture_target(&f, impulse), (int32_t)body);
    fixture_link(&f, BLOCK_OUT(&f, remove, 1), BLOCK_IN(&f, recreate, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, recreate, 0), BLOCK_IN(&f, impulse, 0), 0);
    const nmo_object_id_t physicalize[] = {first, recreate};
    nmo_object_id_t shifts[2];
    for (size_t i = 0; i < 2; i++) {
        fixture_input_value(&f, BLOCK_PIN(&f, physicalize[i], 10), "Shared", sizeof("Shared"));
        fixture_input_int(&f, BLOCK_PIN(&f, physicalize[i], 11), (int32_t)mesh);
        fixture_input_int(&f, BLOCK_PIN(&f, physicalize[i], 7), 0);
        const nmo_behavior_state_t *state = fixture_state(&f, physicalize[i]);
        ASSERT_NOT_NULL(state);
        shifts[i] = nmo_behavior_ref_array_get_id(&state->local_parameters, 3);
    }
    fixture_input_int(&f, BLOCK_PIN(&f, recreate, 5), 1);
    input_vector(&f, BLOCK_PIN(&f, impulse, 0), 1, 0, 0);
    fixture_input_int(&f, BLOCK_PIN(&f, impulse, 1), (int32_t)body);
    input_vector(&f, BLOCK_PIN(&f, impulse, 2), 1, 0, 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, shifts[0], (float[3]){0, 1, 0}, 3 * sizeof(float)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, shifts[1], (float[3]){0, 5, 0}, 3 * sizeof(float)));

    recorder_t recorder = {.mover = body};
    const nmo_engine_physics_provider_t provider = {
        .user_data = &recorder, .create_object = rec_create_object, .destroy_object = rec_destroy_object,
        .push = rec_push, .wake_up = rec_wake_up, .simulate = publish_first_simulated_pose,
    };
    nmo_engine_set_physics_provider(f.engine, &provider);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    const float new_pose[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 4, 7, 0, 1};
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, body, new_pose, false));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2, recorder.objects);
    ASSERT_EQ(1, recorder.destroyed);
    ASSERT_EQ(1, recorder.wakes);
    ASSERT_EQ(1, recorder.pushes);
    /* The old pose was published one step ago, but the rebuilt body was
       initialized at (4, 7, 0) with its own explicit center offset. */
    ASSERT_FLOAT_EQ(5.0f, recorder.push_at[0], 0.0f);
    ASSERT_FLOAT_EQ(12.0f, recorder.push_at[1], 0.0f);
    fixture_end(&f);
}

TEST(engine_physics, polygon_shapes_need_a_mesh_or_their_name)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t floor = place(&f, "Floor", 0.0f, 0.0f, 0.0f);
    nmo_object_id_t bare = place(&f, "Bare", 0.0f, 0.0f, 0.0f);
    nmo_object_id_t named = place(&f, "Named", 0.0f, 0.0f, 0.0f);
    nmo_object_id_t mesh = small_mesh(&f);
    ASSERT_TRUE(floor != 0 && bare != 0 && named != 0 && mesh != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    /* With a mesh: a polygon shape kept by its name; without: none ("incorrect mesh"),
     * unless the name was made before */
    nmo_object_id_t with_mesh = block_of(&f, GUID_PHYSICALIZE, "With Mesh", floor, 0, 0);
    nmo_object_id_t without = block_of(&f, GUID_PHYSICALIZE, "Without", bare, 0, 0);
    nmo_object_id_t by_name = block_of(&f, GUID_PHYSICALIZE, "By Name", named, 0, 1);
    ASSERT_TRUE(with_mesh != 0 && without != 0 && by_name != 0);
    fixture_input_int(&f, BLOCK_PIN(&f, with_mesh, 0), 1); /* Fixed */
    fixture_input_value(&f, BLOCK_PIN(&f, with_mesh, 10), "Floors", sizeof("Floors"));
    fixture_input_int(&f, BLOCK_PIN(&f, with_mesh, 11), (int32_t)mesh);
    fixture_input_value(&f, BLOCK_PIN(&f, without, 10), "Other", sizeof("Other"));
    fixture_input_value(&f, BLOCK_PIN(&f, by_name, 10), "Floors", sizeof("Floors"));
    nmo_object_id_t out = fixture_block(&f, GUID_NOP, "Out");
    ASSERT_TRUE(out != 0);
    fixture_link(&f, BLOCK_OUT(&f, without, 0), BLOCK_IN(&f, out, 0), 0);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    nmo_engine_physics_object_t object;
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, floor, &object));
    ASSERT_EQ(NMO_ENGINE_PHYSICS_POLYGON, object.shape);
    ASSERT_TRUE(object.fixed);
    ASSERT_TRUE(object.enable_collision);
    ASSERT_STR_EQ("Floors", object.collision_surface);
    ASSERT_EQ(1, object.convex_count);
    ASSERT_EQ(mesh, object.convex[0]);
    ASSERT_FALSE(nmo_engine_physics_object(f.engine, bare, NULL));
    ASSERT_EQ(1u, runs(&f, out)); /* Out1 all the same */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, named, &object));
    ASSERT_EQ(NMO_ENGINE_PHYSICS_POLYGON, object.shape);
    fixture_end(&f);
}

TEST(engine_physics, physicalize_attach_initializes_the_new_owners_mesh)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t receiver = place(&f, "New owner", 0, 0, 0);
    nmo_object_id_t mesh = fixture_create(&f, NMO_CID_MESH, "New owner's mesh");
    nmo_3dentity_state_t *entity = fixture_state(&f, receiver);
    ASSERT_TRUE(entity != NULL && mesh != 0);
    entity->current_mesh = nmo_ref_from_id(mesh);
    nmo_object_id_t block = fixture_block(&f, GUID_PHYSICALIZE, "Physicalize");
    ASSERT_TRUE(block != 0);
    nmo_object_id_t convex = BLOCK_PIN(&f, block, 11);
    nmo_object_id_t surface = BLOCK_PIN(&f, block, 10);
    fixture_input_int(&f, convex, 0);
    const char original[] = "Old surface";
    fixture_input_value(&f, surface, original, sizeof(original));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_TRUE(eng_attach_script(f.engine, f.script_id, receiver));
    const void *data = NULL;
    size_t size = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, convex, &data, &size, NULL));
    ASSERT_EQ(sizeof(mesh), size);
    ASSERT_EQ(mesh, *(const nmo_object_id_t *)data);
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, surface, &data, &size, NULL));
    ASSERT_STR_EQ("New owner's mesh", (const char *)data);
    fixture_end(&f);
}

TEST(engine_physics, editing_physicalize_recreates_the_shape_inputs)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t block = fixture_block(&f, GUID_PHYSICALIZE, "Physicalize");
    ASSERT_TRUE(block != 0);
    const nmo_behavior_state_t *state = fixture_state(&f, block);
    nmo_object_id_t previous = BLOCK_PIN(&f, block, 11);
    nmo_object_id_t surface = BLOCK_PIN(&f, block, 10);
    nmo_object_id_t settings[3];
    for (size_t i = 0; i < 3; i++) settings[i] = nmo_behavior_ref_array_get_id(&state->local_parameters, i);
    const char original[] = "Existing surface";
    nmo_object_id_t source = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, surface, &source));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, source, original, sizeof(original)));
    const int32_t counts[] = {2, 1, 1};
    for (size_t i = 0; i < 3; i++) {
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, settings[i], &counts[i], sizeof(counts[i])));
    }
    const char *names[] = {"convex 1", "convex 2", "ball position 1", "ball radius 1", "concave 1"};
    nmo_object_id_t pins[5] = {0};
    for (int edit = 0; edit < 2; edit++) {
        int32_t result = -1;
        ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, block, &result));
        ASSERT_EQ(NMO_ENGINE_BR_OK, result);
        ASSERT_EQ(0, nmo_engine_object_class(f.engine, previous));
        for (size_t i = 0; i < 5; i++) {
            ASSERT_EQ(0, nmo_engine_object_class(f.engine, pins[i]));
            pins[i] = nmo_engine_object_named(f.engine, names[i], NMO_CID_PARAMETERIN);
            ASSERT_TRUE(pins[i] != 0);
            const void *value = NULL;
            ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_engine_param_value(f.engine, pins[i], &value, NULL, NULL));
        }
    }
    const int32_t negative = -1;
    for (size_t i = 0; i < 3; i++) {
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, settings[i], &negative, sizeof(negative)));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, block, NULL));
    for (size_t i = 0; i < 5; i++) ASSERT_EQ(0, nmo_engine_object_class(f.engine, pins[i]));
    const void *data = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, surface, &data, NULL, NULL));
    ASSERT_STR_EQ("Existing surface", (const char *)data);
    fixture_end(&f);
}

TEST(engine_physics, physicalize_reports_failed_creation_and_leaves_out_active)
{
    for (int rejection = 0; rejection < 3; rejection++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t target = place(&f, "Target", 0.0f, 0.0f, 0.0f);
        ASSERT_TRUE(target != 0);
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        nmo_object_id_t block = block_of(&f, GUID_PHYSICALIZE, "Physicalize", target, 0, 0);
        nmo_object_id_t output = BLOCK_OUT(&f, block, 0);
        ASSERT_TRUE(block && output);
        if (rejection == 0)
            fixture_input_value(&f, BLOCK_PIN(&f, block, 10), "No geometry", sizeof("No geometry"));
        if (rejection == 2)
            fixture_input_value(&f, BLOCK_PIN(&f, block, 4), "12345678", sizeof("12345678"));
        nmo_engine_options_t options = nmo_engine_options_default();
        options.fail_on = NMO_ENGINE_FAIL_BLOCK_ERROR;
        fixture_commit(&f, &options);
        recorder_t recorder = {.reject_objects = true};
        if (rejection == 1) {
            const nmo_engine_physics_provider_t provider = {
                .user_data = &recorder, .create_object = rec_create_object, .destroy_object = rec_destroy_object,
            };
            nmo_engine_set_physics_provider(f.engine, &provider);
        }
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_engine_step(f.engine, 20.0f));
        nmo_engine_event_t failure;
        ASSERT_TRUE(nmo_engine_failure(f.engine, &failure));
        ASSERT_EQ(block, failure.behavior_id);
        ASSERT_EQ(-1, failure.result); /* CKERR_INVALIDPARAMETER */
        ASSERT_TRUE(nmo_engine_io_is_active(f.engine, output));
        ASSERT_EQ(rejection == 1, recorder.objects);
        ASSERT_EQ(recorder.objects, recorder.destroyed);
        const nmo_array_t *objects = &eng_physics_of(f.engine)->objects;
        if (rejection == 1) ASSERT_NULL(NMO_ARRAY_DATA(eng_physics_object_t, objects)[0].handle);
        ASSERT_FALSE(nmo_engine_physics_object(f.engine, target, NULL));
        fixture_end(&f);
    }
}

TEST(engine_physics, hinge_create_replaces_the_constraint_using_the_current_referential)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = place(&f, "A", 0, 0, 0), b = place(&f, "B", 1, 0, 0);
    nmo_object_id_t ref = place(&f, "Joint", 2, 0, 0);
    ASSERT_TRUE(a != 0 && b != 0 && ref != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize A", a, 0, 0) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize B", b, 0, 0) != 0);
    nmo_object_id_t hinge = block_of(&f, GUID_HINGE, "Hinge", a, 0, 1);
    ASSERT_TRUE(hinge != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, hinge, 0), 2);
    fixture_input_int(&f, BLOCK_PIN(&f, hinge, 0), (int32_t)b);
    fixture_input_int(&f, BLOCK_PIN(&f, hinge, 1), (int32_t)ref);
    fixture_commit(&f, NULL);
    recorder_t recorder = {0};
    const nmo_engine_physics_provider_t provider = {
        .user_data = &recorder, .create_object = rec_create_object,
        .create_constraint = rec_create_constraint, .destroy_constraint = rec_destroy_constraint,
    };
    nmo_engine_set_physics_provider(f.engine, &provider);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, recorder.constraints);
    ASSERT_FLOAT_EQ(2.0f, recorder.last_constraint.anchor[0], 0.0f);

    float matrix[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, ref, matrix));
    matrix[12] = 4.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, ref, matrix, false));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2, recorder.constraints);
    ASSERT_EQ(1, recorder.destroyed_before_last_create);
    ASSERT_EQ(1, recorder.constraints_destroyed);
    ASSERT_FLOAT_EQ(4.0f, recorder.last_constraint.anchor[0], 0.0f);
    fixture_end(&f);
}

TEST(engine_physics, hinges_and_sliders_reject_invalid_axes)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = place(&f, "A", 0, 0, 0), b = place(&f, "B", 1, 0, 0);
    nmo_object_id_t collapsed = place(&f, "No heading", 0, 0, 0);
    nmo_object_id_t near_point = place(&f, "Near axis end", 0.005f, 0, 0);
    ASSERT_TRUE(a != 0 && b != 0 && collapsed != 0 && near_point != 0);
    nmo_3dentity_state_t *state = fixture_state(&f, collapsed);
    state->world_matrix[10] = 0.0f;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize A", a, 0, 0) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize B", b, 0, 0) != 0);
    const nmo_guid_t kinds[] = {GUID_HINGE, GUID_HINGE, GUID_SLIDER, GUID_SLIDER, GUID_SLIDER};
    const nmo_object_id_t references[] = {0, collapsed, 0, a, a};
    const nmo_object_id_t endpoints[] = {0, 0, b, near_point, b};
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        nmo_object_id_t joint = block_of(&f, kinds[i], "Joint", a, 0, 1);
        ASSERT_TRUE(joint != 0);
        fixture_input_int(&f, BLOCK_PIN(&f, joint, 0), (int32_t)b);
        fixture_input_int(&f, BLOCK_PIN(&f, joint, 1), (int32_t)references[i]);
        if (nmo_guid_equals(kinds[i], GUID_SLIDER)) {
            fixture_input_int(&f, BLOCK_PIN(&f, joint, 2), (int32_t)endpoints[i]);
        }
    }
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, nmo_engine_physics_constraint_count(f.engine));
    nmo_engine_physics_constraint_t constraint;
    ASSERT_TRUE(nmo_engine_physics_constraint(f.engine, 0, &constraint));
    ASSERT_EQ(NMO_ENGINE_PHYSICS_SLIDER, constraint.kind);
    ASSERT_FLOAT_EQ(1.0f, constraint.axis[0], 0.0f);
    fixture_end(&f);
}

TEST(engine_physics, rejected_constraints_can_be_retried)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t target = place(&f, "Target", 0.0f, 0.0f, 0.0f);
    ASSERT_TRUE(target != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize", target, 0, 0) != 0);
    nmo_object_id_t force = block_of(&f, GUID_FORCE, "Force", target, 0, 1);
    ASSERT_TRUE(force != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, force, 0), 2);
    fixture_commit(&f, NULL);
    recorder_t recorder = {.reject_constraints = true};
    const nmo_engine_physics_provider_t provider = {
        .user_data = &recorder, .create_object = rec_create_object, .create_constraint = rec_create_constraint,
        .destroy_constraint = rec_destroy_constraint,
    };
    nmo_engine_set_physics_provider(f.engine, &provider);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, recorder.constraints);
    ASSERT_EQ(1, recorder.constraints_destroyed);
    ASSERT_EQ(0, nmo_engine_physics_constraint_count(f.engine));
    recorder.reject_constraints = false;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2, recorder.constraints);
    ASSERT_EQ(1, nmo_engine_physics_constraint_count(f.engine));
    fixture_end(&f);
}

TEST(engine_physics, pending_constraints_retry_newest_first_after_multiple_frames)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t target = place(&f, "Target", 0, 0, 0);
    ASSERT_TRUE(target != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t older = block_of(&f, GUID_FORCE, "Older", target, 0, 0);
    nmo_object_id_t newer = block_of(&f, GUID_FORCE, "Newer", target, 0, 1);
    ASSERT_TRUE(older != 0 && newer != 0);
    input_vector(&f, BLOCK_PIN(&f, older, 2), 1.0f, 0.0f, 0.0f);
    input_vector(&f, BLOCK_PIN(&f, newer, 2), 1.0f, 0.0f, 0.0f);
    input_float(&f, BLOCK_PIN(&f, older, 4), 2.0f);
    input_float(&f, BLOCK_PIN(&f, newer, 4), 3.0f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize", target, 0, 4) != 0);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 4; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(0, nmo_engine_physics_constraint_count(f.engine));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2, nmo_engine_physics_constraint_count(f.engine));
    nmo_engine_physics_constraint_t constraint;
    ASSERT_TRUE(nmo_engine_physics_constraint(f.engine, 0, &constraint));
    ASSERT_FLOAT_EQ(3.0f, constraint.axis[0], 0.0f);
    ASSERT_TRUE(nmo_engine_physics_constraint(f.engine, 1, &constraint));
    ASSERT_FLOAT_EQ(2.0f, constraint.axis[0], 0.0f);
    fixture_end(&f);
}

TEST(engine_physics, editing_ball_joint_settings_recreates_the_optional_inputs)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t joint = fixture_block(&f, GUID_BALL_JOINT, "Ball Joint");
    ASSERT_TRUE(joint != 0);
    const nmo_behavior_state_t *behavior = fixture_state(&f, joint);
    nmo_object_id_t setting = nmo_behavior_ref_array_get_id(&behavior->local_parameters, 1);
    nmo_object_id_t first_position = BLOCK_PIN(&f, joint, 1);
    ASSERT_TRUE(setting != 0 && first_position != 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    nmo_object_id_t old_position = 0, old_referential = 0;
    const int32_t on = 0x100;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, setting, &on, sizeof(on)));
    for (int edit = 0; edit < 2; edit++) {
        int32_t result = -1;
        ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, joint, &result));
        ASSERT_EQ(NMO_ENGINE_BR_OK, result);
        nmo_object_id_t position = nmo_engine_object_named(f.engine, "Position 2", NMO_CID_PARAMETERIN);
        nmo_object_id_t referential = nmo_engine_object_named(f.engine, "Referential 2", NMO_CID_PARAMETERIN);
        ASSERT_TRUE(position != 0 && position != old_position);
        ASSERT_TRUE(referential != 0 && referential != old_referential);
        ASSERT_EQ(0, nmo_engine_object_class(f.engine, old_position));
        ASSERT_EQ(0, nmo_engine_object_class(f.engine, old_referential));
        old_position = position;
        old_referential = referential;
    }
    const int32_t off = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, setting, &off, sizeof(off)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, joint, NULL));
    ASSERT_EQ(0, nmo_engine_object_class(f.engine, old_position));
    ASSERT_EQ(0, nmo_engine_object_class(f.engine, old_referential));
    ASSERT_STR_EQ("Position 1", nmo_engine_object_name(f.engine, first_position));
    fixture_end(&f);
}

TEST(engine_physics, shutdown_and_deletion_cancel_pending_constraints)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t target = place(&f, "Target", 0, 0, 0);
    ASSERT_TRUE(target != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t stopped = block_of(&f, GUID_FORCE, "Stopped", target, 0, 0);
    nmo_object_id_t deleted = block_of(&f, GUID_FORCE, "Deleted", target, 0, 0);
    ASSERT_TRUE(stopped != 0 && deleted != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, stopped, 1), 1);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize", target, 0, 2) != 0);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(0, nmo_engine_physics_constraint_count(f.engine));
    nmo_engine_destroy_object(f.engine, deleted);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, target, NULL));
    ASSERT_EQ(0, nmo_engine_physics_constraint_count(f.engine));
    fixture_end(&f);
}

/* A provider with a clock the test sets, recording what listens */
typedef struct listening {
    double now;
    int listens, unlistens;
    nmo_engine_t *engine;
    nmo_object_id_t delete_on_clock;
} listening_t;

static void lis_listen(void *user_data, void *object, bool on)
{
    listening_t *l = (listening_t *)user_data;
    (void)object;
    if (on) {
        l->listens++;
    } else {
        l->unlistens++;
    }
}

static double lis_time(void *user_data)
{
    listening_t *l = user_data;
    if (l->delete_on_clock != 0) {
        nmo_object_id_t id = l->delete_on_clock;
        l->delete_on_clock = 0;
        nmo_engine_destroy_object(l->engine, id);
    }
    return l->now;
}

static nmo_status_t lis_create(void *user_data, const nmo_engine_physics_object_t *object, void **out)
{
    (void)object;
    *out = user_data;
    return NMO_OK;
}

static void set_listening(engine_fixture_t *f, listening_t *l)
{
    l->engine = f->engine;
    nmo_engine_physics_provider_t provider = {
        .user_data = l, .create_object = lis_create, .listen = lis_listen, .time = lis_time};
    nmo_engine_set_physics_provider(f->engine, &provider);
}

static nmo_engine_physics_collision_t collision(nmo_object_id_t object, nmo_object_id_t other,
                                                float speed)
{
    nmo_engine_physics_collision_t c = {
        .object = object, .other = other, .object_first = false,
        .speed = {0.0f, speed, 0.0f}, .normal = {0.0f, 1.0f, 0.0f}, .point = {1.0f, 2.0f, 3.0f}};
    return c;
}

TEST(engine_physics, stop_cancels_pending_collision_and_contact_listeners)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t target = place(&f, "Target", 0, 0, 0);
    ASSERT_TRUE(target != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t collision = block_of(&f, GUID_COLL_DETECTION, "Collision", target, 0, 0);
    nmo_object_id_t contact = block_of(&f, GUID_CONTINUOUS_CONTACT, "Contact", target, 0, 0);
    ASSERT_TRUE(collision != 0 && contact != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, collision, 1), 1);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, contact, 1), 1);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize", target, 0, 2) != 0);
    fixture_commit(&f, NULL);
    listening_t listener = {0};
    set_listening(&f, &listener);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 4; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(0, listener.listens);
    }
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, target, NULL));
    fixture_end(&f);
}

TEST(engine_physics, coll_detection_reports_collisions)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t ball = place(&f, "Ball", 0.0f, 0.0f, 0.0f);
    nmo_object_id_t floor = place(&f, "Floor", 0.0f, -1.0f, 0.0f);
    ASSERT_TRUE(ball != 0 && floor != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize", ball, 0, 0) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize floor", floor, 0, 0) != 0);
    nmo_object_id_t detect = block_of(&f, GUID_COLL_DETECTION, "Detect", ball, 0, 0);
    nmo_object_id_t hit = fixture_block(&f, GUID_NOP, "Hit");
    ASSERT_TRUE(detect != 0 && hit != 0);
    fixture_link(&f, BLOCK_OUT(&f, detect, 0), BLOCK_IN(&f, hit, 0), 0);
    input_float(&f, BLOCK_PIN(&f, detect, 0), 1.0f);  /* Min Speed */
    input_float(&f, BLOCK_PIN(&f, detect, 1), 10.0f); /* Max Speed */
    input_float(&f, BLOCK_PIN(&f, detect, 2), 0.5f);  /* Sleep afterwards */
    fixture_commit(&f, NULL);
    listening_t l = {0};
    set_listening(&f, &l);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, l.listens);
    /* Too slow, then 5 m/s: the floor, half the speed range, the normal from the ball, z 0 */
    l.now = 1.0;
    nmo_engine_physics_collision_t c = collision(ball, floor, 0.5f);
    nmo_engine_physics_collision(f.engine, &c);
    c = collision(ball, floor, 5.0f);
    nmo_engine_physics_collision(f.engine, &c);
    uint32_t other = 0;
    float speed = 0.0f, normal[3], position[3];
    read_value(&f, BLOCK_POUT(&f, detect, 0), &other, sizeof(other));
    read_value(&f, BLOCK_POUT(&f, detect, 1), &speed, sizeof(speed));
    read_value(&f, BLOCK_POUT(&f, detect, 2), normal, sizeof(normal));
    read_value(&f, BLOCK_POUT(&f, detect, 3), position, sizeof(position));
    ASSERT_EQ(floor, other);
    ASSERT_FLOAT_EQ(0.5f, speed, 0.0001f);
    ASSERT_FLOAT_EQ(-1.0f, normal[1], 0.0001f);
    ASSERT_FLOAT_EQ(2.0f, position[1], 0.0001f);
    ASSERT_FLOAT_EQ(3.0f, position[2], 0.0001f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, hit));
    /* Within Sleep afterwards: not heard; after it: heard again */
    l.now = 1.3;
    c = collision(ball, floor, 20.0f);
    nmo_engine_physics_collision(f.engine, &c);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, hit));
    l.now = 1.6;
    nmo_engine_physics_collision(f.engine, &c);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2u, runs(&f, hit));
    read_value(&f, BLOCK_POUT(&f, detect, 1), &speed, sizeof(speed));
    ASSERT_FLOAT_EQ(1.0f, speed, 0.0001f); /* above Max Speed */
    fixture_end(&f);
}

TEST(engine_physics, collision_speed_uses_distinct_threshold_and_output_precision)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = place(&f, "A", 0, 0, 0), b = place(&f, "B", 1, 0, 0);
    ASSERT_TRUE(a != 0 && b != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize A", a, 0, 0) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize B", b, 0, 0) != 0);
    nmo_object_id_t detect = block_of(&f, GUID_COLL_DETECTION, "Detect", a, 0, 0);
    nmo_object_id_t hit = fixture_block(&f, GUID_NOP, "Hit");
    ASSERT_TRUE(detect != 0 && hit != 0);
    fixture_link(&f, BLOCK_OUT(&f, detect, 0), BLOCK_IN(&f, hit, 0), 0);
    input_float(&f, BLOCK_PIN(&f, detect, 0), 1.0f);
    input_float(&f, BLOCK_PIN(&f, detect, 1), 10.0f);
    input_float(&f, BLOCK_PIN(&f, detect, 2), 0.0f);
    fixture_commit(&f, NULL);
    listening_t listener = {.now = 1.0};
    set_listening(&f, &listener);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));

    nmo_engine_physics_collision_t event = collision(a, b, 0.0f);
    event.speed[0] = 1.0f;
    event.speed[1] = 0.0001f;
    nmo_engine_physics_collision(f.engine, &event);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, hit));

    event.speed[1] = 1.0f;
    nmo_engine_physics_collision(f.engine, &event);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2u, runs(&f, hit));
    float speed = 0.0f;
    read_value(&f, BLOCK_POUT(&f, detect, 1), &speed, sizeof(speed));
    ASSERT_EQ(0x3e10d0c2u, float_bits(speed)); /* float(sqrt(2)) divided by Max Speed */
    fixture_end(&f);
}

TEST(engine_physics, collisions_ignore_a_retired_endpoint)
{
    for (int mode = 0; mode < 3; mode++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t a = place(&f, "A", 0, 0, 0), b = place(&f, "B", 1, 0, 0);
        ASSERT_TRUE(a != 0 && b != 0);
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize A", a, 0, 0) != 0);
        ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize B", b, 0, 0) != 0);
        if (mode == 0) {
            ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Unphysicalize B", b, 1, 2) != 0);
        }
        nmo_object_id_t detect = block_of(&f, GUID_COLL_DETECTION, "Detect", a, 0, 1);
        nmo_object_id_t hit = fixture_block(&f, GUID_NOP, "Hit");
        ASSERT_TRUE(detect != 0 && hit != 0);
        fixture_link(&f, BLOCK_OUT(&f, detect, 0), BLOCK_IN(&f, hit, 0), 0);
        input_float(&f, BLOCK_PIN(&f, detect, 1), 10.0f);
        input_float(&f, BLOCK_PIN(&f, detect, 2), 0.0f);
        fixture_commit(&f, NULL);
        listening_t listener = {.now = 1.0};
        set_listening(&f, &listener);

        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        nmo_engine_physics_collision_t event = collision(a, b, 3.0f);
        nmo_engine_physics_collision(f.engine, &event);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1u, runs(&f, hit));
        float last_speed = 0.0f;
        read_value(&f, BLOCK_POUT(&f, detect, 1), &last_speed, sizeof(last_speed));
        ASSERT_TRUE(last_speed > 0.0f && last_speed < 1.0f);
        if (mode == 0) {
            ASSERT_FALSE(nmo_engine_physics_object(f.engine, b, NULL));
        } else {
            listener.delete_on_clock = mode == 1 ? b : a;
        }
        listener.now = 2.0;
        event.speed[1] = 20.0f;
        nmo_engine_physics_collision(f.engine, &event);
        ASSERT_EQ(0, listener.delete_on_clock);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1u, runs(&f, hit));
        float speed = 0.0f;
        read_value(&f, BLOCK_POUT(&f, detect, 1), &speed, sizeof(speed));
        ASSERT_FLOAT_EQ(last_speed, speed, 0.0001f);
        fixture_end(&f);
    }
}

TEST(engine_physics, collision_registration_resolves_target_once_per_lookup)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t ball = place(&f, "Ball", 0, 0, 0);
    ASSERT_TRUE(ball != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize", ball, 0, 0) != 0);
    nmo_object_id_t detect = fixture_block(&f, GUID_COLL_DETECTION, "Detect");
    ASSERT_TRUE(detect != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, detect, 0), 1);
    nmo_object_id_t text = 0, convert = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_STRING, "Target Name", &text));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, text, "Ball"));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id,
        NMO_GUID(0x428009b4, 0x1caa5c78), text, 0, 0, &convert));
    nmo_object_id_t source = nmo_parameteroperation_out_id(fixture_state(&f, convert));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, source, CKPGUID_3DENTITY));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, source, fixture_target(&f, detect)));
    fixture_commit(&f, NULL);
    operation_trace_t trace = {0};
    nmo_engine_set_trace(f.engine, trace_operations, &trace);
    listening_t listener = {0};
    set_listening(&f, &listener);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    trace.count = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, listener.listens);
    ASSERT_EQ(2u, trace.count); /* the initial lookup followed by the registration callback */
    ASSERT_EQ(convert, trace.ids[0]);
    ASSERT_EQ(convert, trace.ids[1]);
    fixture_end(&f);
}

/* "BallNav deactivate" then "activate": Stop drops the listener, the next Create makes a new one */
TEST(engine_physics, coll_detection_listens_again_after_stop)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t ball = place(&f, "Ball", 0.0f, 0.0f, 0.0f);
    nmo_object_id_t floor = place(&f, "Floor", 0.0f, -1.0f, 0.0f);
    ASSERT_TRUE(ball != 0 && floor != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize", ball, 0, 0) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize floor", floor, 0, 0) != 0);
    nmo_object_id_t detect = block_of(&f, GUID_COLL_DETECTION, "Detect", ball, 0, 0);
    nmo_object_id_t hit = fixture_block(&f, GUID_NOP, "Hit");
    ASSERT_TRUE(detect != 0 && hit != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, detect, 1), 2); /* Stop */
    fixture_link(&f, f.script_in, BLOCK_IN(&f, detect, 0), 4); /* Create again */
    fixture_link(&f, BLOCK_OUT(&f, detect, 0), BLOCK_IN(&f, hit, 0), 0);
    input_float(&f, BLOCK_PIN(&f, detect, 0), 1.0f);  /* Min Speed */
    input_float(&f, BLOCK_PIN(&f, detect, 1), 10.0f); /* Max Speed */
    input_float(&f, BLOCK_PIN(&f, detect, 2), 0.5f);  /* Sleep afterwards */
    fixture_commit(&f, NULL);
    listening_t l = {0};
    set_listening(&f, &l);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 3; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    }
    ASSERT_EQ(1, l.listens);
    ASSERT_EQ(1, l.unlistens);
    l.now = 1.0;
    nmo_engine_physics_collision_t c = collision(ball, floor, 5.0f);
    nmo_engine_physics_collision(f.engine, &c);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(0u, runs(&f, hit));
    for (int frame = 0; frame < 2; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    }
    ASSERT_EQ(2, l.listens);
    l.now = 2.0;
    nmo_engine_physics_collision(f.engine, &c);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, hit));
    fixture_end(&f);
}

/* An integer attribute type named `name` given to `object` with `value` */
static bool int_attribute(engine_fixture_t *f, const char *name, nmo_object_id_t object, int32_t value)
{
    nmo_manager_entry_create_options_t create = {
        .enabled = true, .attribute_type_guid = CKPGUID_INT, .category = "Test",
        .has_compatible_class_id = true, .compatible_class_id = NMO_CID_BEOBJECT,
        .has_flags = true, .flags = 0u};
    uint32_t type = UINT32_MAX;
    if (nmo_object_edit_ensure_attribute_manager_entry(nmo_script_edit_document_edit(f->tx), name,
                                                       &create, &type) != NMO_OK) {
        return false;
    }
    nmo_object_id_t param = fixture_create(f, NMO_CID_PARAMETEROUT, "Attribute Value");
    nmo_parameter_state_t *state = (nmo_parameter_state_t *)fixture_state(f, param);
    nmo_beobject_state_t *owner = (nmo_beobject_state_t *)fixture_state(f, object);
    if (state == NULL || owner == NULL ||
        nmo_array_alloc(&state->buffer_data, 1u, sizeof(value), NULL) != NMO_OK) {
        return false;
    }
    state->type_guid = CKPGUID_INT;
    state->mode = CKPARAM_MODE_BUFFER;
    state->has_state = true;
    memcpy(state->buffer_data.data, &value, sizeof(value));
    return nmo_beobject_attribute_array_append(&owner->attributes, param, type, NULL) == NMO_OK;
}

typedef struct physics_phase_probe {
    nmo_object_id_t body, other, contact_on;
    double time;
    unsigned steps, publications;
    bool contact_during_step, contact_during_publication;
    float position_during_step, position_after_publication;
} physics_phase_probe_t;

static double phase_time(void *user)
{
    return ((physics_phase_probe_t *)user)->time;
}

static void step_physics_phase(void *user, nmo_engine_t *engine, float seconds)
{
    physics_phase_probe_t *probe = user;
    if (probe->steps++ == 0) {
        float matrix[16] = {0};
        nmo_engine_entity_world_matrix(engine, probe->body, matrix);
        probe->position_during_step = matrix[12];
        nmo_engine_physics_contact(engine, probe->body, probe->other, true);
        probe->contact_during_step = nmo_engine_io_is_active(engine, probe->contact_on);
    }
    probe->time += seconds;
}

static void publish_physics_phase(void *user, nmo_engine_t *engine)
{
    physics_phase_probe_t *probe = user;
    if (probe->publications++ == 0) {
        probe->contact_during_publication = nmo_engine_io_is_active(engine, probe->contact_on);
        float matrix[16] = {0};
        if (nmo_engine_entity_world_matrix(engine, probe->body, matrix)) {
            matrix[12] = 7.0f;
            nmo_engine_set_entity_world_matrix(engine, probe->body, matrix, false);
            nmo_engine_entity_world_matrix(engine, probe->body, matrix);
            probe->position_after_publication = matrix[12];
        }
    }
}

TEST(engine_physics, provider_pose_publication_follows_contact_processing)
{
    for (int separate_publication = 0; separate_publication <= 1; separate_publication++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t body = place(&f, "Body", 2, 0, 0), other = place(&f, "Other", 0, 0, 0);
        ASSERT_TRUE(body != 0 && other != 0);
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        ASSERT_TRUE(int_attribute(&f, "Continuous Contact ID", other, 1));
        ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize", body, 0, 0) != 0);
        nmo_object_id_t contacts = block_of(&f, GUID_CONTINUOUS_CONTACT, "Contacts", body, 0, 0);
        nmo_object_id_t on = fixture_block(&f, GUID_NOP, "On");
        ASSERT_TRUE(contacts != 0 && on != 0);
        nmo_object_id_t output = BLOCK_OUT(&f, contacts, 0);
        input_float(&f, BLOCK_PIN(&f, contacts, 0), 0.0f);
        fixture_link(&f, output, BLOCK_IN(&f, on, 0), 0);
        fixture_commit(&f, NULL);
        physics_phase_probe_t probe = {.body = body, .other = other, .contact_on = output};
        const nmo_engine_physics_provider_t provider = {
            .user_data = &probe, .simulate = step_physics_phase, .time = phase_time,
        };
        const nmo_engine_physics_provider_extensions_t extensions = {
            .struct_size = separate_publication ? sizeof(extensions) :
                offsetof(nmo_engine_physics_provider_extensions_t, publish_poses),
            .publish_poses = publish_physics_phase,
        };
        ASSERT_EQ(NMO_OK, nmo_engine_replace_physics_provider_ex(f.engine, &provider, NULL, &extensions));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_FLOAT_EQ(2.0f, probe.position_during_step, 0.0f);
        ASSERT_FALSE(probe.contact_during_step);
        ASSERT_EQ(1u, probe.steps);
        ASSERT_EQ((unsigned)separate_publication, probe.publications);
        ASSERT_TRUE(nmo_engine_io_is_active(f.engine, output));
        if (separate_publication) {
            ASSERT_TRUE(probe.contact_during_publication);
            ASSERT_FLOAT_EQ(7.0f, probe.position_after_publication, 0.0f);
        }
        ASSERT_EQ(0u, runs(&f, on));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1u, runs(&f, on));
        fixture_end(&f);
    }
}

TEST(engine_physics, continuous_contact_waits_its_delays)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t ball = place(&f, "Ball", 0.0f, 0.0f, 0.0f);
    nmo_object_id_t rail = place(&f, "Rail", 0.0f, -1.0f, 0.0f);
    ASSERT_TRUE(ball != 0 && rail != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(int_attribute(&f, "Continuous Contact ID", rail, 2)); /* group 2 */
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize", ball, 0, 0) != 0);
    nmo_object_id_t contact = block_of(&f, GUID_CONTINUOUS_CONTACT, "Contact", ball, 0, 0);
    nmo_object_id_t on = fixture_block(&f, GUID_NOP, "On 2");
    nmo_object_id_t off = fixture_block(&f, GUID_NOP, "Off 2");
    ASSERT_TRUE(contact != 0 && on != 0 && off != 0);
    fixture_link(&f, BLOCK_OUT(&f, contact, 2), BLOCK_IN(&f, on, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, contact, 3), BLOCK_IN(&f, off, 0), 0);
    fixture_commit(&f, NULL);
    /* Local 0 is "Number Group Output" in the DLL and the files (the prototype data lists the
     * setting after the handle) */
    const nmo_behavior_state_t *state = (const nmo_behavior_state_t *)fixture_state(&f, contact);
    ASSERT_TRUE(state != NULL && state->local_parameters.count > 0);
    const int32_t groups = 5;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(
                          f.engine, nmo_behavior_ref_array_get_id(&state->local_parameters, 0),
                          &groups, sizeof(groups)));
    listening_t l = {0};
    set_listening(&f, &l);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, l.listens);
    /* On once Time Delay Start (0.1 s) has passed since the contact started */
    l.now = 1.0;
    nmo_engine_physics_contact(f.engine, ball, rail, true);
    l.now = 1.05;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(0u, runs(&f, on));
    l.now = 1.2;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, on));
    /* Off once Time Delay End has passed since it ended; a contact without the ID counts not */
    nmo_engine_physics_contact(f.engine, ball, ball, true);
    l.now = 2.0;
    nmo_engine_physics_contact(f.engine, ball, rail, false);
    l.now = 2.05;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(0u, runs(&f, off));
    l.now = 2.2;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, off));
    ASSERT_EQ(1u, runs(&f, on));
    fixture_end(&f);
}

TEST(engine_physics, contact_start_delay_deduplicates_pending_group_records)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = place(&f, "A", 0, 0, 0), b = place(&f, "B", 1, 0, 0);
    ASSERT_TRUE(a != 0 && b != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(int_attribute(&f, "Continuous Contact ID", b, 1));
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize A", a, 0, 0) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize B", b, 0, 0) != 0);
    nmo_object_id_t contact = block_of(&f, GUID_CONTINUOUS_CONTACT, "Contact", a, 0, 0);
    nmo_object_id_t on = fixture_block(&f, GUID_NOP, "On");
    ASSERT_TRUE(contact != 0 && on != 0);
    input_float(&f, BLOCK_PIN(&f, contact, 0), 1.0f);
    fixture_link(&f, BLOCK_OUT(&f, contact, 0), BLOCK_IN(&f, on, 0), 0);
    fixture_commit(&f, NULL);
    listening_t listener = {0};
    set_listening(&f, &listener);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));

    nmo_engine_physics_contact(f.engine, a, b, true);
    nmo_engine_physics_contact(f.engine, a, b, false);
    listener.now = 0.9;
    nmo_engine_physics_contact(f.engine, a, b, true);
    nmo_engine_physics_contact(f.engine, a, b, false);
    listener.now = 2.1;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    listener.now = 2.2;
    nmo_engine_physics_contact(f.engine, a, b, true);
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, BLOCK_OUT(&f, contact, 0)));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(0u, runs(&f, on));
    listener.now = 3.3;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, BLOCK_OUT(&f, contact, 0)));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, on));
    fixture_end(&f);
}

TEST(engine_physics, retiring_a_contact_during_a_report_ends_only_active_groups)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = place(&f, "A", 0, 0, 0), b = place(&f, "B", 1, 0, 0);
    nmo_object_id_t c = place(&f, "C", 2, 0, 0);
    ASSERT_TRUE(a != 0 && b != 0 && c != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(int_attribute(&f, "Continuous Contact ID", b, 1));
    ASSERT_TRUE(int_attribute(&f, "Continuous Contact ID", c, 2));
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize A", a, 0, 0) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize B", b, 0, 0) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize C", c, 0, 0) != 0);
    nmo_object_id_t contact = block_of(&f, GUID_CONTINUOUS_CONTACT, "Contact", a, 0, 1);
    nmo_object_id_t off = fixture_block(&f, GUID_NOP, "Off");
    ASSERT_TRUE(contact != 0 && off != 0);
    fixture_link(&f, BLOCK_OUT(&f, contact, 1), BLOCK_IN(&f, off, 0), 0);
    fixture_commit(&f, NULL);

    listening_t listener = {.now = 1.0};
    set_listening(&f, &listener);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, listener.listens);
    nmo_engine_physics_contact(f.engine, a, b, true);
    listener.now = 1.2;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, BLOCK_OUT(&f, contact, 0)));
    nmo_engine_physics_contact(f.engine, a, c, true);
    listener.delete_on_clock = a;
    nmo_engine_physics_contact(f.engine, a, b, false);
    ASSERT_EQ(0, listener.delete_on_clock);
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, BLOCK_OUT(&f, contact, 1)));
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, BLOCK_OUT(&f, contact, 2)));
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, BLOCK_OUT(&f, contact, 3)));
    listener.now = 2.0;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, off));
    ASSERT_EQ(1, listener.unlistens);
    ASSERT_FALSE(nmo_engine_physics_object(f.engine, a, NULL));
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, BLOCK_OUT(&f, contact, 2)));
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, BLOCK_OUT(&f, contact, 3)));
    fixture_end(&f);
}

TEST(engine_physics, editing_contact_groups_rebuilds_outputs_and_clears_the_old_listener)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = place(&f, "A", 0, 0, 0), b = place(&f, "B", 1, 0, 0);
    ASSERT_TRUE(a != 0 && b != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(int_attribute(&f, "Continuous Contact ID", b, 1));
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize", a, 0, 0) != 0);
    nmo_object_id_t contact = block_of(&f, GUID_CONTINUOUS_CONTACT, "Contact", a, 0, 0);
    nmo_object_id_t old_destination = fixture_block(&f, GUID_NOP, "Old destination");
    ASSERT_TRUE(contact != 0 && old_destination != 0);
    const nmo_behavior_state_t *behavior = fixture_state(&f, contact);
    nmo_object_id_t setting = nmo_behavior_ref_array_get_id(&behavior->local_parameters, 0);
    nmo_object_id_t old_on = BLOCK_OUT(&f, contact, 0), old_off = BLOCK_OUT(&f, contact, 1);
    ASSERT_TRUE(setting != 0 && old_on != 0 && old_off != 0);
    input_float(&f, BLOCK_PIN(&f, contact, 0), 0.0f);
    fixture_link(&f, BLOCK_OUT(&f, contact, 0), BLOCK_IN(&f, old_destination, 0), 5);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, contact, 0), 4);
    fixture_commit(&f, NULL);
    listening_t listener = {0};
    set_listening(&f, &listener);
    const int32_t original = 5;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, setting, &original, sizeof(original)));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, listener.listens);
    nmo_engine_physics_contact(f.engine, a, b, true);
    listener.now = 1.0;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, old_on));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f)); /* old link is now delayed */

    const int32_t groups = 2;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, setting, &groups, sizeof(groups)));
    for (int edit = 0; edit < 2; edit++) {
        int32_t result = -1;
        ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, contact, &result));
        ASSERT_EQ(NMO_ENGINE_BR_OK, result);
        ASSERT_EQ(0, nmo_engine_object_class(f.engine, old_on));
        ASSERT_EQ(0, nmo_engine_object_class(f.engine, old_off));
        old_on = nmo_engine_object_named(f.engine, "contact on 1", NMO_CID_BEHAVIORIO);
        old_off = nmo_engine_object_named(f.engine, "contact off 1", NMO_CID_BEHAVIORIO);
        ASSERT_TRUE(old_on != 0 && old_off != 0);
        ASSERT_TRUE(nmo_engine_object_named(f.engine, "contact off 2", NMO_CID_BEHAVIORIO) != 0);
        ASSERT_EQ(0, nmo_engine_object_named(f.engine, "contact on 3", NMO_CID_BEHAVIORIO));
        ASSERT_FALSE(nmo_engine_io_is_active(f.engine, old_off));
        ASSERT_EQ(1, listener.unlistens);
    }

    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2, listener.listens);
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, old_on));
    nmo_engine_physics_contact(f.engine, a, b, true);
    listener.now = 2.0;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, old_on));
    for (int step = 0; step < 5; step++) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(0u, runs(&f, old_destination));

    const int32_t no_groups = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, setting, &no_groups, sizeof(no_groups)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, contact, NULL));
    ASSERT_EQ(0, nmo_engine_object_named(f.engine, "contact on 1", NMO_CID_BEHAVIORIO));
    ASSERT_EQ(2, listener.unlistens);
    fixture_end(&f);
}

typedef struct port_edit_allocator {
    nmo_allocator_t system;
    int before_failure;
    int failures;
    bool persistent;
} port_edit_allocator_t;

static void *allocate_contact_port(void *user, size_t size, size_t alignment)
{
    port_edit_allocator_t *heap = user;
    if (heap->before_failure == 0) {
        if (!heap->persistent) heap->before_failure = -1;
        heap->failures++;
        return NULL;
    }
    if (heap->before_failure > 0) heap->before_failure--;
    return nmo_alloc(&heap->system, size, alignment);
}

static void free_contact_port(void *user, void *ptr)
{
    port_edit_allocator_t *heap = user;
    nmo_free(&heap->system, ptr);
}

TEST(engine_physics, physicalize_retries_after_context_allocator_failures)
{
    for (int fail = 0; fail < 4; fail++) {
        port_edit_allocator_t heap = {.system = nmo_allocator_default(), .before_failure = -1};
        const nmo_allocator_t allocator = {allocate_contact_port, free_contact_port, &heap};
        engine_fixture_t f;
        fixture_begin_document_with_allocator(&f, &allocator);
        nmo_object_id_t body = place(&f, "Body", 0, 0, 0);
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        nmo_object_id_t block = block_of(&f, GUID_PHYSICALIZE, "Physicalize", body, 0, 0);
        ASSERT_TRUE(block != 0);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), 1);
        fixture_commit(&f, NULL);
        recorder_t r = {0};
        const nmo_engine_physics_provider_t provider = {
            .user_data = &r, .create_object = rec_create_object, .destroy_object = rec_destroy_object,
        };
        nmo_engine_set_physics_provider(f.engine, &provider);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        heap.before_failure = fail;
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1, heap.failures);
        ASSERT_EQ(0, r.objects);
        ASSERT_FALSE(nmo_engine_physics_object(f.engine, body, NULL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1, r.objects);
        ASSERT_TRUE(nmo_engine_physics_object(f.engine, body, NULL));
        fixture_end(&f);
        ASSERT_EQ(1, r.destroyed);
    }
}

TEST(engine_physics, contact_output_rebuild_recovers_after_an_allocation_failure)
{
    const char *names[] = {"contact on 1", "contact off 1", "contact on 2", "contact off 2"};
    const int failure_points[] = {-1, 0, 1, 2, 3, 7};
    for (size_t i = 0; i < sizeof(failure_points) / sizeof(failure_points[0]); i++) {
        const int fail = failure_points[i];
        port_edit_allocator_t heap = {.system = nmo_allocator_default(), .before_failure = -1,
                                      .persistent = fail == 7};
        const nmo_allocator_t allocator = {allocate_contact_port, free_contact_port, &heap};
        engine_fixture_t f;
        fixture_begin_document_with_allocator(&f, &allocator);
        nmo_object_id_t other = place(&f, "Other", 1, 0, 0);
        ASSERT_TRUE(other != 0);
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize", f.owner_id, 0, 0) != 0);
        nmo_object_id_t contact = block_of(&f, GUID_CONTINUOUS_CONTACT, "Contact", f.owner_id, 0, 0);
        nmo_object_id_t linked = fixture_block(&f, GUID_NOP, "Old Contact On");
        ASSERT_TRUE(contact != 0 && linked != 0);
        ASSERT_TRUE(int_attribute(&f, "Continuous Contact ID", other, 1));
        nmo_object_id_t old = BLOCK_OUT(&f, contact, 0);
        ASSERT_TRUE(old != 0);
        fixture_link(&f, old, BLOCK_IN(&f, linked, 0), 3);
        input_float(&f, BLOCK_PIN(&f, contact, 0), 0.0f);
        const nmo_behavior_state_t *state = fixture_state(&f, contact);
        nmo_object_id_t setting = nmo_behavior_ref_array_get_id(&state->local_parameters, 0);
        fixture_commit(&f, NULL);
        listening_t listener = {0};
        set_listening(&f, &listener);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1, listener.listens);
        nmo_engine_physics_contact(f.engine, f.owner_id, other, true);
        listener.now = 1.0;
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_TRUE(nmo_engine_io_is_active(f.engine, old));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(0u, runs(&f, linked));
        nmo_object_id_t warm = eng_create_runtime_object(f.engine, NMO_CID_OBJECT, "Runtime object");
        ASSERT_TRUE(warm != 0);
        nmo_object_repository_t *repo = eng_module_of(f.engine, warm, NULL)->repo;
        const size_t old_objects = nmo_object_repository_get_count(repo);
        nmo_engine_block_t block = {f.engine, eng_map_get(&f.engine->node_map, contact)};
        const int old_outputs = nmo_engine_block_output_count(&block);
        const int32_t groups = 2;
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, setting, &groups, sizeof(groups)));
        const size_t old_indexes = f.engine->indexes.count;
        heap.before_failure = fail < 0 ? 0 : fail;
        int32_t result = -1;
        ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, contact, &result));
        ASSERT_TRUE(heap.failures > 0);
        ASSERT_EQ(NMO_ENGINE_BR_GENERICERROR, result);
        ASSERT_EQ(NMO_CID_BEHAVIORIO, nmo_engine_object_class(f.engine, old));
        ASSERT_EQ(old_outputs, nmo_engine_block_output_count(&block));
        ASSERT_EQ(old_indexes, f.engine->indexes.count);
        ASSERT_EQ(old_objects, nmo_object_repository_get_count(repo));
        ASSERT_EQ(0, listener.unlistens);
        heap.before_failure = -1;
        for (int step = 0; step < 3; step++) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1u, runs(&f, linked));
        ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, contact, &result));
        ASSERT_EQ(NMO_ENGINE_BR_OK, result);
        ASSERT_EQ(4, nmo_engine_block_output_count(&block));
        ASSERT_EQ(1, listener.unlistens);
        for (int port = 0; port < 4; port++) {
            ASSERT_TRUE(nmo_engine_object_named(f.engine, names[port], NMO_CID_BEHAVIORIO) != 0);
        }
        fixture_end(&f);
    }
}

TEST(engine_physics, collision_surfaces_go_once_nothing_is_physical)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = place(&f, "A", 0.0f, 0.0f, 0.0f);
    ASSERT_TRUE(a != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    /* Frame 0: A physical, the surfaces asked to go, the count; frame 2: A not physical */
    nmo_object_id_t physicalize = block_of(&f, GUID_PHYSICALIZE, "Physicalize", a, 0, 0);
    nmo_object_id_t unphysicalize = block_of(&f, GUID_PHYSICALIZE, "Unphysicalize", a, 1, 2);
    nmo_object_id_t delete_surfaces = fixture_block(&f, GUID_DELETE_SURFACES, "Delete");
    nmo_object_id_t during = fixture_block(&f, GUID_PROFILER_VALUES, "During");
    nmo_object_id_t after = fixture_block(&f, GUID_PROFILER_VALUES, "After");
    nmo_object_id_t done = fixture_block(&f, GUID_NOP, "Done");
    ASSERT_TRUE(physicalize != 0 && unphysicalize != 0 && delete_surfaces != 0 && during != 0 &&
                after != 0 && done != 0);
    fixture_link(&f, BLOCK_OUT(&f, physicalize, 0), BLOCK_IN(&f, delete_surfaces, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, delete_surfaces, 0), BLOCK_IN(&f, during, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, after, 0), 3);
    fixture_link(&f, BLOCK_OUT(&f, after, 0), BLOCK_IN(&f, done, 0), 0);
    fixture_commit(&f, NULL);
    recorder_t r;
    memset(&r, 0, sizeof(r));
    nmo_engine_physics_provider_t provider = {
        .user_data = &r,
        .create_object = rec_create_object,
        .destroy_object = rec_destroy_object,
        .delete_surfaces = rec_delete_surfaces,
    };
    nmo_engine_set_physics_provider(f.engine, &provider);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    /* Out at once; the call waits while A is physical */
    int32_t count = -1;
    read_value(&f, BLOCK_POUT(&f, during, 0), &count, sizeof(count));
    ASSERT_EQ(1, count);
    ASSERT_EQ(0, r.surfaces_deleted);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(0, r.surfaces_deleted);
    /* Unphysicalized in frame 2's behaviors: the call goes through before its step */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, r.destroyed);
    ASSERT_EQ(1, r.surfaces_deleted);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, r.surfaces_deleted);
    ASSERT_EQ(1u, runs(&f, done));
    read_value(&f, BLOCK_POUT(&f, after, 0), &count, sizeof(count));
    ASSERT_EQ(2, count);
    fixture_end(&f);
}

TEST(engine_physics, profiler_reports_and_resets_physics_calls)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = place(&f, "A", 0, 0, 0);
    ASSERT_TRUE(a != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize", a, 0, 0) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize again", a, 0, 1) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Unphysicalize", a, 1, 2) != 0);
    nmo_object_id_t profiler = fixture_block(&f, GUID_PROFILER_VALUES, "Profiler");
    nmo_object_id_t reset = fixture_block(&f, GUID_NOP, "Reset done");
    ASSERT_TRUE(profiler != 0 && reset != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, profiler, 0), 3);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, profiler, 1), 4);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, profiler, 0), 5);
    fixture_link(&f, BLOCK_OUT(&f, profiler, 1), BLOCK_IN(&f, reset, 0), 0);
    fixture_commit(&f, NULL);
    profiler_clock_t clock = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_set_monotonic_clock(f.engine, read_profiler_clock, &clock));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 4; frame++) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));

    int32_t calls[3] = {0};
    float times[2] = {0};
    for (int i = 0; i < 3; i++) {
        read_value(&f, BLOCK_POUT(&f, profiler, (size_t)i), &calls[i], sizeof(calls[i]));
    }
    for (int i = 0; i < 2; i++) {
        read_value(&f, BLOCK_POUT(&f, profiler, (size_t)i + 3u), &times[i], sizeof(times[i]));
    }
    ASSERT_EQ(3, calls[0]);
    ASSERT_EQ(2, calls[1]);
    ASSERT_EQ(1, calls[2]);
    ASSERT_FLOAT_EQ(1.0f, times[0], 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, times[1], 0.0001f);

    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, reset));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    for (int i = 0; i < 3; i++) {
        read_value(&f, BLOCK_POUT(&f, profiler, (size_t)i), &calls[i], sizeof(calls[i]));
        ASSERT_EQ(0, calls[i]);
    }
    for (int i = 0; i < 2; i++) {
        read_value(&f, BLOCK_POUT(&f, profiler, (size_t)i + 3u), &times[i], sizeof(times[i]));
        ASSERT_FLOAT_EQ(0.0f, times[i], 0.0f);
    }
    fixture_end(&f);
}

TEST(engine_physics, profiler_counts_contact_cleanup_lookup)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = place(&f, "A", 0, 0, 0);
    ASSERT_TRUE(a != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize", a, 0, 0) != 0);
    nmo_object_id_t contact = block_of(&f, GUID_CONTINUOUS_CONTACT, "Contact", a, 0, 0);
    nmo_object_id_t profiler = fixture_block(&f, GUID_PROFILER_VALUES, "Profiler");
    ASSERT_TRUE(contact != 0 && profiler != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, profiler, 1), 1);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, contact, 1), 2);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, profiler, 0), 3);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 4; frame++) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    int32_t lookups = 0;
    read_value(&f, BLOCK_POUT(&f, profiler, 0), &lookups, sizeof(lookups));
    ASSERT_EQ(1, lookups);
    fixture_end(&f);
}

TEST(engine_physics, both_reset_inputs_clear_the_world_and_allow_reinstallation)
{
    for (int clean_world = 0; clean_world <= 1; clean_world++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t a = place(&f, "A", 0, 0, 0);
        nmo_object_id_t missing = place(&f, "No mesh", 0, 0, 0);
        nmo_object_id_t late = place(&f, "Late", 0, 0, 0);
        nmo_object_id_t mesh = small_mesh(&f);
        ASSERT_TRUE(a != 0 && missing != 0 && late != 0 && mesh != 0);
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        nmo_object_id_t globals = fixture_block(&f, GUID_GLOBALS, "Set Physics Globals");
        nmo_object_id_t physicalize = block_of(&f, GUID_PHYSICALIZE, "Physicalize", a, 0, 0);
        nmo_object_id_t bad_shape = block_of(&f, GUID_PHYSICALIZE, "Reuse without mesh", missing, 0, 3);
        nmo_object_id_t force = block_of(&f, GUID_FORCE, "Force", a, 0, 1);
        nmo_object_id_t listener = block_of(&f, GUID_COLL_DETECTION, "Listen", a, 0, 1);
        ASSERT_TRUE(globals != 0 && physicalize != 0 && bad_shape != 0 && force != 0 && listener != 0);
        ASSERT_TRUE(block_of(&f, GUID_FORCE, "Pending force", late, 0, 0) != 0);
        ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize late", late, 0, 4) != 0);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, globals, 0), 0);
        input_vector(&f, BLOCK_PIN(&f, globals, 0), 0.0f, -20.0f, 0.0f);
        input_float(&f, BLOCK_PIN(&f, globals, 1), 2.0f);
        const char surface[] = "Shared";
        fixture_input_value(&f, BLOCK_PIN(&f, physicalize, 10), surface, sizeof(surface));
        fixture_input_value(&f, BLOCK_PIN(&f, bad_shape, 10), surface, sizeof(surface));
        fixture_input_int(&f, BLOCK_PIN(&f, physicalize, 11), (int32_t)mesh);
        nmo_object_id_t reset = clean_world ? globals : fixture_block(&f, GUID_RESET, "Physics Reset");
        ASSERT_TRUE(reset != 0);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, reset, clean_world ? 1 : 0), 2);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, physicalize, 0), 4);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, force, 0), 5);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, listener, 0), 5);
        fixture_commit(&f, NULL);
        recorder_t recorder = {0};
        const nmo_engine_physics_provider_t provider = {
            .user_data = &recorder, .create_object = rec_create_object, .destroy_object = rec_destroy_object,
            .create_constraint = rec_create_constraint, .destroy_constraint = rec_destroy_constraint,
            .set_gravity = rec_set_gravity, .reset = rec_reset, .simulate = rec_simulate,
            .listen = rec_listen, .delete_surfaces = rec_delete_surfaces,
        };
        nmo_engine_set_physics_provider(f.engine, &provider);

        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1, recorder.constraints);
        ASSERT_EQ(1, recorder.listens);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1, recorder.resets);
        ASSERT_EQ(1, recorder.destroyed);
        ASSERT_EQ(1, recorder.constraints_destroyed);
        ASSERT_EQ(1, recorder.unlistens);
        ASSERT_EQ(1, recorder.surfaces_deleted);
        ASSERT_EQ(0, nmo_engine_physics_object_count(f.engine));
        ASSERT_EQ(0, nmo_engine_physics_constraint_count(f.engine));
        float gravity[3];
        nmo_engine_physics_gravity(f.engine, gravity);
        ASSERT_FLOAT_EQ(-9.81f, gravity[1], 0.00001f);
        ASSERT_FLOAT_EQ(0.005f, recorder.steps[2], 0.00001f);

        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_FALSE(nmo_engine_physics_object(f.engine, missing, NULL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1, recorder.constraints); /* the pre-reset pending force stayed cancelled */
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_TRUE(nmo_engine_physics_object(f.engine, a, NULL));
        ASSERT_EQ(2, recorder.constraints);
        ASSERT_EQ(2, recorder.listens);
        ASSERT_EQ(1, nmo_engine_physics_constraint_count(f.engine));
        fixture_end(&f);
    }
}

TEST(engine_physics, resetting_an_active_contact_emits_its_off_output)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = place(&f, "A", 0, 0, 0), b = place(&f, "B", 1, 0, 0);
    ASSERT_TRUE(a != 0 && b != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(int_attribute(&f, "Continuous Contact ID", b, 1));
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize A", a, 0, 0) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize B", b, 0, 0) != 0);
    nmo_object_id_t contact = block_of(&f, GUID_CONTINUOUS_CONTACT, "Contact", a, 0, 0);
    nmo_object_id_t on = fixture_block(&f, GUID_NOP, "On");
    nmo_object_id_t off = fixture_block(&f, GUID_NOP, "Off");
    nmo_object_id_t reset = fixture_block(&f, GUID_RESET, "Reset");
    ASSERT_TRUE(contact != 0 && on != 0 && off != 0 && reset != 0);
    input_float(&f, BLOCK_PIN(&f, contact, 0), 0.0f);
    fixture_link(&f, BLOCK_OUT(&f, contact, 0), BLOCK_IN(&f, on, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, contact, 1), BLOCK_IN(&f, off, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, reset, 0), 3);
    fixture_commit(&f, NULL);
    const nmo_behavior_state_t *behavior = fixture_state(&f, contact);
    const int32_t groups = 5;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine,
        nmo_behavior_ref_array_get_id(&behavior->local_parameters, 0), &groups, sizeof(groups)));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    nmo_engine_physics_contact(f.engine, a, b, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, on));
    ASSERT_EQ(0u, runs(&f, off));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, off));
    fixture_end(&f);
}

TEST(engine_physics, detaching_a_script_releases_its_constraints_and_listeners)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = place(&f, "A", 0, 0, 0), b = place(&f, "B", 1, 0, 0);
    ASSERT_TRUE(a != 0 && b != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize A", a, 0, 0) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize B", b, 0, 0) != 0);
    ASSERT_TRUE(int_attribute(&f, "Continuous Contact ID", b, 1));
    const nmo_guid_t kinds[] = {GUID_FORCE, GUID_HINGE, GUID_SLIDER, GUID_SPRING, GUID_BALL_JOINT};
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        nmo_object_id_t joint = block_of(&f, kinds[i], "Joint", a, 0, 1);
        ASSERT_TRUE(joint != 0);
        if (i != 0) fixture_input_int(&f, BLOCK_PIN(&f, joint, 0), (int32_t)b);
        if (i == 1 || i == 2) fixture_input_int(&f, BLOCK_PIN(&f, joint, 1), (int32_t)a);
        if (i == 2) fixture_input_int(&f, BLOCK_PIN(&f, joint, 2), (int32_t)b);
    }
    nmo_object_id_t detect = block_of(&f, GUID_COLL_DETECTION, "Detect", a, 0, 1);
    nmo_object_id_t contact = block_of(&f, GUID_CONTINUOUS_CONTACT, "Contact", a, 0, 1);
    ASSERT_TRUE(detect != 0 && contact != 0);
    nmo_object_id_t contact_on = BLOCK_OUT(&f, contact, 0), contact_off = BLOCK_OUT(&f, contact, 1);
    input_float(&f, BLOCK_PIN(&f, contact, 0), 0.0f);
    fixture_commit(&f, NULL);
    recorder_t recorder = {0};
    const nmo_engine_physics_provider_t provider = {
        .user_data = &recorder, .create_object = rec_create_object,
        .create_constraint = rec_create_constraint, .destroy_constraint = rec_destroy_constraint,
        .listen = rec_listen,
    };
    nmo_engine_set_physics_provider(f.engine, &provider);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(5, recorder.constraints);
    ASSERT_EQ(1, recorder.listens);
    nmo_engine_physics_contact(f.engine, a, b, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, contact_on));

    ASSERT_TRUE(eng_attach_script(f.engine, f.script_id, b));
    ASSERT_EQ(5, recorder.constraints_destroyed);
    ASSERT_EQ(1, recorder.unlistens);
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, contact_off));
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, a, NULL));
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, b, NULL));

    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(10, recorder.constraints);
    ASSERT_EQ(2, recorder.listens);

    nmo_engine_destroy_object(f.engine, detect);
    ASSERT_EQ(1, recorder.unlistens); /* the contact still listens */
    nmo_engine_destroy_object(f.engine, contact);
    ASSERT_EQ(2, recorder.unlistens);
    nmo_engine_destroy_object(f.engine, f.script_id);
    ASSERT_EQ(10, recorder.constraints_destroyed);
    fixture_end(&f);
}

TEST(engine_physics, removing_a_body_retires_its_dependents)
{
    for (int mode = 0; mode < 3; mode++) {
        bool deleting = mode != 0;
        bool during_simulation = mode == 2;
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t a = place(&f, "A", 0, 0, 0), b = place(&f, "B", 1, 0, 0);
        nmo_object_id_t c = place(&f, "C", 2, 0, 0);
        ASSERT_TRUE(a != 0 && b != 0 && c != 0);
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        ASSERT_TRUE(int_attribute(&f, "Continuous Contact ID", a, 1));
        ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize A", a, 0, 0) != 0);
        ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize B", b, 0, 0) != 0);
        ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize C", c, 0, 4) != 0);
        if (!deleting) {
            ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Unphysicalize B", b, 1, 3) != 0);
            ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Rephysicalize B", b, 0, 4) != 0);
        }
        nmo_object_id_t spring = block_of(&f, GUID_SPRING, "Spring from A to B", a, 0, 1);
        nmo_object_id_t waiting = block_of(&f, GUID_BALL_JOINT, "Joint waiting for C", c, 0, 1);
        nmo_object_id_t contact = block_of(&f, GUID_CONTINUOUS_CONTACT, "Contact", b, 0, 1);
        ASSERT_TRUE(spring != 0 && waiting != 0 && contact != 0);
        ASSERT_TRUE(block_of(&f, GUID_FORCE, "Force on A", a, 0, 1) != 0);
        ASSERT_TRUE(block_of(&f, GUID_FORCE, "Force on B", b, 0, 1) != 0);
        fixture_input_int(&f, BLOCK_PIN(&f, spring, 0), (int32_t)b);
        fixture_input_int(&f, BLOCK_PIN(&f, waiting, 0), (int32_t)b);
        input_float(&f, BLOCK_PIN(&f, contact, 0), 0.0f);
        nmo_object_id_t on = fixture_block(&f, GUID_NOP, "On"), off = fixture_block(&f, GUID_NOP, "Off");
        ASSERT_TRUE(on != 0 && off != 0);
        fixture_link(&f, BLOCK_OUT(&f, contact, 0), BLOCK_IN(&f, on, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, contact, 1), BLOCK_IN(&f, off, 0), 0);
        if (!deleting) {
            fixture_link(&f, f.script_in, BLOCK_IN(&f, spring, 0), 5);
            fixture_link(&f, f.script_in, BLOCK_IN(&f, contact, 0), 5);
        }
        fixture_commit(&f, NULL);
        recorder_t recorder = {0};
        const nmo_engine_physics_provider_t provider = {
            .user_data = &recorder, .create_object = rec_create_object, .destroy_object = rec_destroy_object,
            .create_constraint = rec_create_constraint, .destroy_constraint = rec_destroy_constraint,
            .listen = rec_listen, .simulate = rec_simulate,
        };
        nmo_engine_set_physics_provider(f.engine, &provider);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(3, recorder.constraints);
        nmo_engine_physics_contact(f.engine, b, a, true);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        if (during_simulation) recorder.delete_during_step = b;
        else if (deleting) nmo_engine_destroy_object(f.engine, b);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(0, recorder.bodies_released_during_step);
        ASSERT_EQ(0, recorder.constraints_released_during_step);
        if (!deleting || during_simulation) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1u, runs(&f, on));
        ASSERT_EQ(1u, runs(&f, off));
        ASSERT_EQ(1, recorder.destroyed);
        ASSERT_EQ(2, recorder.constraints_destroyed);
        ASSERT_EQ(2, recorder.constraints_released_before_body);
        ASSERT_EQ(1, recorder.unlistens);
        ASSERT_EQ(!deleting, nmo_engine_physics_object(f.engine, b, NULL));
        ASSERT_EQ(3, recorder.constraints); /* the deferred joint stayed cancelled */
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(deleting ? 3 : 4, recorder.constraints);
        ASSERT_EQ(deleting ? 1 : 2, recorder.listens);
        fixture_end(&f);
    }
}

TEST(engine_physics, spring_samples_referential_one_before_position_two)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = place(&f, "A", 5, 0, 0), b = place(&f, "B", 10, 0, 0);
    ASSERT_TRUE(a != 0 && b != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize A", a, 0, 0) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize B", b, 0, 0) != 0);
    nmo_object_id_t spring = block_of(&f, GUID_SPRING, "Spring", a, 0, 1);
    ASSERT_TRUE(spring != 0);
    fixture_input_int(&f, BLOCK_PIN(&f, spring, 0), (int32_t)b);
    input_vector(&f, BLOCK_PIN(&f, spring, 1), 1.0f, 0.0f, 0.0f);
    nmo_object_id_t reference_text = 0, position = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_STRING, "Reference", &reference_text));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, reference_text, "A"));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_VECTOR, "Position", &position));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, position, "4,0,0"));
    nmo_object_id_t reference_op = 0, position_op = 0;
    const nmo_guid_t convert = NMO_GUID(0x428009b4, 0x1caa5c78);
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, convert,
                                                    reference_text, 0, 0, &reference_op));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, NMO_OP_GUID_ADD,
                                                    position, position, 0, &position_op));
    const nmo_parameteroperation_state_t *ref = fixture_state(&f, reference_op);
    const nmo_parameteroperation_state_t *pos = fixture_state(&f, position_op);
    ASSERT_TRUE(ref != NULL && pos != NULL);
    const nmo_object_id_t ref_out = nmo_parameteroperation_out_id(ref);
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, ref_out, CKPGUID_3DENTITY));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, ref_out, BLOCK_PIN(&f, spring, 2)));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, nmo_parameteroperation_out_id(pos),
                                                        BLOCK_PIN(&f, spring, 3)));
    fixture_commit(&f, NULL);
    operation_trace_t trace = {0};
    nmo_engine_set_trace(f.engine, trace_operations, &trace);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2u, trace.count);
    ASSERT_EQ(reference_op, trace.ids[0]);
    ASSERT_EQ(position_op, trace.ids[1]);
    nmo_engine_physics_constraint_t constraint;
    ASSERT_TRUE(nmo_engine_physics_constraint(f.engine, 0, &constraint));
    ASSERT_FLOAT_EQ(6.0f, constraint.anchor[0], 0.0f);
    ASSERT_FLOAT_EQ(8.0f, constraint.anchor2[0], 0.0f);
    fixture_end(&f);
}

TEST(engine_physics, spring_waits_for_an_initially_unbound_second_object)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = place(&f, "A", 0, 0, 0), b = place(&f, "B", 1, 0, 0);
    ASSERT_TRUE(a != 0 && b != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize A", a, 0, 0) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize B", b, 0, 0) != 0);
    const nmo_guid_t kinds[] = {GUID_SPRING, GUID_HINGE, GUID_SLIDER, GUID_BALL_JOINT};
    nmo_object_id_t sources[4] = {0};
    nmo_object_id_t created = fixture_block(&f, GUID_NOP, "Spring Out1");
    ASSERT_TRUE(created != 0);
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        nmo_object_id_t joint = block_of(&f, kinds[i], "Joint", a, 0, 1);
        ASSERT_TRUE(joint != 0);
        nmo_object_id_t pin = BLOCK_PIN(&f, joint, 0);
        fixture_input_int(&f, pin, 0);
        ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, pin, &sources[i]));
        if (i == 0) fixture_link(&f, BLOCK_OUT(&f, joint, 0), BLOCK_IN(&f, created, 0), 0);
        if (i == 1 || i == 2) fixture_input_int(&f, BLOCK_PIN(&f, joint, 1), (int32_t)a);
        if (i == 2) fixture_input_int(&f, BLOCK_PIN(&f, joint, 2), (int32_t)b);
    }
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 3; frame++) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, created));
    ASSERT_EQ(0u, nmo_engine_physics_constraint_count(f.engine));

    for (size_t i = 0; i < sizeof(sources) / sizeof(sources[0]); i++) {
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, sources[i], &b, sizeof(b)));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, nmo_engine_physics_constraint_count(f.engine));
    nmo_engine_physics_constraint_t constraint;
    ASSERT_TRUE(nmo_engine_physics_constraint(f.engine, 0, &constraint));
    ASSERT_EQ(NMO_ENGINE_PHYSICS_SPRING, constraint.kind);
    ASSERT_EQ(a, constraint.object1);
    ASSERT_EQ(b, constraint.object2);
    ASSERT_EQ(1u, runs(&f, created));
    fixture_end(&f);
}

TEST(engine_physics, pending_joints_follow_rebound_endpoints_when_a_body_is_removed)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t old = place(&f, "Old", 0, 0, 0), other = place(&f, "Other", 1, 0, 0);
    nmo_object_id_t waiting = place(&f, "Waiting", 2, 0, 0);
    ASSERT_TRUE(old != 0 && other != 0 && waiting != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize old", old, 0, 0) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize other", other, 0, 0) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Remove old", old, 1, 2) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Restore old", old, 0, 3) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize waiting", waiting, 0, 3) != 0);
    nmo_object_id_t leaves = block_of(&f, GUID_BALL_JOINT, "Rebind away from old", old, 0, 0);
    nmo_object_id_t joins = block_of(&f, GUID_SPRING, "Rebind to old", waiting, 0, 0);
    ASSERT_TRUE(leaves != 0 && joins != 0);
    fixture_input_int(&f, BLOCK_PIN(&f, leaves, 0), (int32_t)waiting);
    fixture_input_int(&f, BLOCK_PIN(&f, joins, 0), (int32_t)other);
    nmo_object_id_t target_source = 0, object2_source = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, fixture_target(&f, leaves),
                                                                    &target_source));
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, BLOCK_PIN(&f, joins, 0),
                                                                    &object2_source));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(0, nmo_engine_physics_constraint_count(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, target_source, &other, sizeof(other)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, object2_source, &old, sizeof(old)));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_FALSE(nmo_engine_physics_object(f.engine, old, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, nmo_engine_physics_constraint_count(f.engine));
    nmo_engine_physics_constraint_t joint;
    ASSERT_TRUE(nmo_engine_physics_constraint(f.engine, 0, &joint));
    ASSERT_EQ(NMO_ENGINE_PHYSICS_BALL_JOINT, joint.kind);
    ASSERT_EQ(other, joint.object1);
    ASSERT_EQ(waiting, joint.object2);
    fixture_end(&f);
}

static void step_on_constraint_release(void *user, void *handle)
{
    recorder_t *r = user;
    rec_destroy_constraint(user, handle);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_step(r->engine, 16));
}

static void step_on_unlisten(void *user, void *object, bool listen)
{
    recorder_t *r = user;
    rec_listen(user, object, listen);
    if (!listen) ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_step_elapsed(r->engine, 16));
}

TEST(engine_physics, stopping_bindings_between_frames_excludes_reentrant_steps)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = place(&f, "A", 0, 0, 0), b = place(&f, "B", 1, 0, 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "A", a, 0, 0));
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "B", b, 0, 0));
    nmo_object_id_t joint = block_of(&f, GUID_BALL_JOINT, "Joint", b, 0, 1);
    fixture_input_int(&f, BLOCK_PIN(&f, joint, 0), (int32_t)a);
    nmo_object_id_t collision = block_of(&f, GUID_COLL_DETECTION, "Collision", a, 0, 1);
    nmo_object_id_t contact = block_of(&f, GUID_CONTINUOUS_CONTACT, "Contact", b, 0, 1);
    fixture_commit(&f, NULL);
    recorder_t r = {.engine = f.engine};
    const nmo_engine_physics_provider_t provider = {
        .user_data = &r, .create_object = rec_create_object, .destroy_object = rec_destroy_object,
        .create_constraint = rec_create_constraint, .destroy_constraint = step_on_constraint_release,
        .listen = step_on_unlisten,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_replace_physics_provider(f.engine, &provider, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20));
    ASSERT_EQ(1, r.constraints);
    ASSERT_EQ(2, r.listens);
    nmo_engine_block_t constraint = {f.engine, eng_map_get(&f.engine->node_map, joint)};
    nmo_engine_block_t listener = {f.engine, eng_map_get(&f.engine->node_map, collision)};
    nmo_engine_physics_stop_constraint(&constraint);
    nmo_engine_physics_stop_listener(&listener);
    nmo_engine_physics_stop_contact(f.engine, contact, false);
    ASSERT_EQ(1, r.constraints_destroyed);
    ASSERT_EQ(2, r.unlistens);
    ASSERT_EQ(2u, nmo_engine_frame(f.engine));
    ASSERT_FLOAT_EQ(40, nmo_engine_time(f.engine), 0);
    fixture_end(&f);
}

TEST(engine_physics, dephysicalize_retires_installed_and_current_bindings)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = place(&f, "A", 0, 0, 0), b = place(&f, "B", 1, 0, 0);
    nmo_object_id_t c = place(&f, "C", 2, 0, 0);
    ASSERT_TRUE(a != 0 && b != 0 && c != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize A", a, 0, 0) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize B", b, 0, 0) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize C", c, 0, 0) != 0);
    nmo_object_id_t remove = block_of(&f, GUID_PHYSICALIZE, "Unphysicalize A", a, 1, 2);
    nmo_object_id_t check = fixture_block(&f, GUID_NOP, "Removed");
    ASSERT_TRUE(remove != 0 && check != 0);
    fixture_link(&f, BLOCK_OUT(&f, remove, 1), BLOCK_IN(&f, check, 0), 0);

    nmo_object_id_t joints[] = {
        block_of(&f, GUID_BALL_JOINT, "Installed on A", b, 0, 1),
        block_of(&f, GUID_BALL_JOINT, "Rebound to A", b, 0, 1),
        block_of(&f, GUID_BALL_JOINT, "Unrelated", b, 0, 1),
    };
    const nmo_object_id_t original[] = {a, c, c};
    nmo_object_id_t source[2] = {0};
    for (size_t i = 0; i < 3; i++) {
        ASSERT_TRUE(joints[i] != 0);
        nmo_object_id_t pin = BLOCK_PIN(&f, joints[i], 0);
        fixture_input_int(&f, pin, (int32_t)original[i]);
        if (i < 2) {
            ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, pin, &source[i]));
        }
    }
    nmo_object_id_t collision = block_of(&f, GUID_COLL_DETECTION, "Rebound listener", b, 0, 1);
    ASSERT_TRUE(collision != 0);
    nmo_object_id_t target = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, fixture_target(&f, collision), &target));
    fixture_commit(&f, NULL);

    recorder_t recorder = {0};
    const nmo_engine_physics_provider_t provider = {
        .user_data = &recorder, .create_object = rec_create_object, .destroy_object = rec_destroy_object,
        .create_constraint = rec_create_constraint, .destroy_constraint = rec_destroy_constraint, .listen = rec_listen,
    };
    nmo_engine_set_physics_provider(f.engine, &provider);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(3, recorder.constraints);
    ASSERT_EQ(1, recorder.listens);
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, source[0], &c, sizeof(c)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, source[1], &a, sizeof(a)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, target, &a, sizeof(a)));

    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, check));
    ASSERT_FALSE(nmo_engine_physics_object(f.engine, a, NULL));
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, b, NULL));
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, c, NULL));
    ASSERT_EQ(2, recorder.constraints_destroyed);
    ASSERT_EQ(2, recorder.constraints_released_before_body);
    ASSERT_EQ(1, recorder.unlistens);
    for (size_t i = 0; i < 3; i++) {
        ASSERT_FALSE(nmo_engine_io_is_active(f.engine, BLOCK_OUT(&f, joints[i], 1)));
    }
    fixture_end(&f);
}

TEST(engine_physics, dephysicalize_ends_contacts_before_releasing_handles_and_activating_out2)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = place(&f, "A", 0, 0, 0), b = place(&f, "B", 1, 0, 0);
    ASSERT_TRUE(a != 0 && b != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(int_attribute(&f, "Continuous Contact ID", b, 1));
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize A", a, 0, 0) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize B", b, 0, 0) != 0);
    nmo_object_id_t contact = block_of(&f, GUID_CONTINUOUS_CONTACT, "Contact", a, 0, 1);
    nmo_object_id_t joint = block_of(&f, GUID_BALL_JOINT, "Joint", a, 0, 1);
    nmo_object_id_t remove = block_of(&f, GUID_PHYSICALIZE, "Unphysicalize A", a, 1, 3);
    nmo_object_id_t removed = fixture_block(&f, GUID_NOP, "Removed");
    ASSERT_TRUE(contact != 0 && joint != 0 && remove != 0 && removed != 0);
    fixture_input_int(&f, BLOCK_PIN(&f, joint, 0), (int32_t)b);
    input_float(&f, BLOCK_PIN(&f, contact, 0), 0.0f);
    fixture_link(&f, BLOCK_OUT(&f, remove, 1), BLOCK_IN(&f, removed, 0), 0);
    fixture_commit(&f, NULL);

    recorder_t recorder = {
        .engine = f.engine,
        .observed_contact_off = BLOCK_OUT(&f, contact, 1),
        .observed_unphysicalized = BLOCK_OUT(&f, remove, 1),
    };
    const nmo_engine_physics_provider_t provider = {
        .user_data = &recorder, .create_object = rec_create_object, .destroy_object = rec_destroy_object,
        .create_constraint = rec_create_constraint, .destroy_constraint = rec_destroy_constraint,
        .listen = rec_listen,
    };
    nmo_engine_set_physics_provider(f.engine, &provider);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    nmo_engine_physics_contact(f.engine, a, b, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, BLOCK_OUT(&f, contact, 0)));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));

    ASSERT_TRUE(recorder.constraint_saw_contact_off);
    ASSERT_FALSE(recorder.constraint_saw_unphysicalized);
    ASSERT_TRUE(recorder.body_saw_contact_off);
    ASSERT_FALSE(recorder.body_saw_unphysicalized);
    ASSERT_EQ(1u, runs(&f, removed));
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, BLOCK_OUT(&f, joint, 1)));
    ASSERT_EQ(1, recorder.constraints_destroyed);
    ASSERT_EQ(1, recorder.destroyed);
    fixture_end(&f);
}

TEST(engine_physics, buoyancy_waits_for_its_object_and_reset_forgets_it)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = place(&f, "A", 0.0f, 5.0f, 0.0f);
    nmo_object_id_t water = place(&f, "Water", 0.0f, 0.0f, 0.0f);
    nmo_object_id_t p1 = place(&f, "P1", 0.0f, 1.0f, 0.0f);
    nmo_object_id_t p2 = place(&f, "P2", 1.0f, 1.0f, 0.0f);
    nmo_object_id_t p3 = place(&f, "P3", 0.0f, 1.0f, 1.0f);
    nmo_object_id_t start = place(&f, "Start", 0.0f, 0.0f, 0.0f);
    nmo_object_id_t end = place(&f, "End", 2.0f, 0.0f, 0.0f);
    ASSERT_TRUE(a != 0 && water != 0 && p1 != 0 && p2 != 0 && p3 != 0 && start != 0 && end != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    /* Frame 0: globals, A physical with a force, the water's buoyancy (it is not physical yet)
       and one without a current end; frame 1: the water physical; frame 2: Physics Reset */
    nmo_object_id_t globals = fixture_block(&f, GUID_GLOBALS, "Globals");
    ASSERT_TRUE(globals != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, globals, 0), 0);
    input_vector(&f, BLOCK_PIN(&f, globals, 0), 0.0f, -20.0f, 0.0f);
    input_float(&f, BLOCK_PIN(&f, globals, 1), 2.0f);
    nmo_object_id_t physicalize_a = block_of(&f, GUID_PHYSICALIZE, "Physicalize A", a, 0, 0);
    nmo_object_id_t force = block_of(&f, GUID_FORCE, "Force", a, 0, 0);
    nmo_object_id_t buoyancy = block_of(&f, GUID_BUOYANCY, "Buoyancy", water, 0, 0);
    nmo_object_id_t partial = block_of(&f, GUID_BUOYANCY, "Partial", a, 0, 0);
    nmo_object_id_t physicalize_w = block_of(&f, GUID_PHYSICALIZE, "Physicalize Water", water, 0, 1);
    nmo_object_id_t reset = fixture_block(&f, GUID_RESET, "Reset");
    nmo_object_id_t done = fixture_block(&f, GUID_NOP, "Done");
    nmo_object_id_t floated = fixture_block(&f, GUID_NOP, "Floated");
    ASSERT_TRUE(physicalize_a != 0 && force != 0 && buoyancy != 0 && partial != 0 &&
                physicalize_w != 0 && reset != 0 && done != 0 && floated != 0);
    nmo_object_id_t installed = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, buoyancy, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_BOOL, "IVP_Handle", &installed));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, reset, 0), 2);
    fixture_link(&f, BLOCK_OUT(&f, reset, 0), BLOCK_IN(&f, done, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, buoyancy, 0), BLOCK_IN(&f, floated, 0), 0);
    input_vector(&f, BLOCK_PIN(&f, force, 2), 0.0f, 3.0f, 0.0f);
    const nmo_object_id_t points[5] = {p1, p2, p3, start, end};
    for (size_t i = 0; i < 5; i++) {
        fixture_input_int(&f, BLOCK_PIN(&f, buoyancy, i), (int32_t)points[i]);
        if (i < 4) {
            fixture_input_int(&f, BLOCK_PIN(&f, partial, i), (int32_t)points[i]);
        }
    }
    input_float(&f, BLOCK_PIN(&f, buoyancy, 5), 3.0f);  /* current strength */
    input_float(&f, BLOCK_PIN(&f, buoyancy, 6), 500.0f); /* density */
    input_float(&f, BLOCK_PIN(&f, buoyancy, 10), 0.5f); /* airplane like factor */
    fixture_commit(&f, NULL);
    recorder_t r;
    memset(&r, 0, sizeof(r));
    nmo_engine_physics_provider_t provider = {
        .user_data = &r,
        .create_object = rec_create_object,
        .destroy_object = rec_destroy_object,
        .create_constraint = rec_create_constraint,
        .destroy_constraint = rec_destroy_constraint,
        .set_gravity = rec_set_gravity,
        .reset = rec_reset,
        .simulate = rec_simulate,
        .add_buoyancy = rec_add_buoyancy,
    };
    nmo_engine_set_physics_provider(f.engine, &provider);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    /* Out at once; the call waits for the water, the partial one is over */
    ASSERT_EQ(1u, runs(&f, floated));
    ASSERT_EQ(0, r.buoyancies);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, r.buoyancies);
    int32_t installed_value = 0;
    read_value(&f, installed, &installed_value, sizeof(installed_value));
    ASSERT_EQ(1, installed_value);
    ASSERT_EQ(2, r.objects);
    ASSERT_TRUE(r.buoyant == &r.handles[1]);
    ASSERT_EQ(water, r.last_buoyancy.object);
    ASSERT_FLOAT_EQ(1.0f, r.last_buoyancy.surface[1][0], 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, r.last_buoyancy.surface[2][2], 0.0001f);
    ASSERT_FLOAT_EQ(3.0f, r.last_buoyancy.current[0], 0.0001f); /* toward End, at its strength */
    ASSERT_FLOAT_EQ(500.0f, r.last_buoyancy.density, 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, r.last_buoyancy.damp_factor, 0.0001f);
    ASSERT_FLOAT_EQ(0.05f, r.last_buoyancy.friction_factor, 0.0001f);
    ASSERT_FLOAT_EQ(0.5f, r.last_buoyancy.torque_factor, 0.0001f);
    ASSERT_FLOAT_EQ(0.1f, r.last_buoyancy.suction_factor, 0.0001f);
    ASSERT_FLOAT_EQ(0.0175f, r.steps[1], 0.00001f); /* (20 + 3 * 5) / 4 * 0.002 */

    /* The reset: nothing physical, the force gone, gravity and time factor back */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, done));
    ASSERT_EQ(1, r.resets);
    ASSERT_EQ(0, nmo_engine_physics_object_count(f.engine));
    ASSERT_FALSE(nmo_engine_physics_object(f.engine, a, NULL));
    ASSERT_EQ(2, r.destroyed);
    ASSERT_EQ(1, r.constraints_destroyed);
    float gravity[3];
    nmo_engine_physics_gravity(f.engine, gravity);
    ASSERT_FLOAT_EQ(-9.81f, gravity[1], 0.0001f);
    ASSERT_FLOAT_EQ(0.005f, r.steps[2], 0.00001f); /* (20 + 3 * 0) / 4 * 0.001 */
    ASSERT_EQ(1, r.buoyancies);
    read_value(&f, installed, &installed_value, sizeof(installed_value));
    ASSERT_EQ(0, installed_value);
    fixture_end(&f);
}

TEST(engine_physics, buoyancy_preserves_the_current_at_large_coordinates)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t water = place(&f, "Water", 0, 0, 0);
    nmo_object_id_t origin = place(&f, "Origin", 0, 0, 0);
    const nmo_object_id_t points[] = {origin, place(&f, "Surface Z", 0, 0, 1),
        place(&f, "Surface X", 1, 0, 0), origin, place(&f, "End", 1e20f, 1e20f, 0)};
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize water", water, 0, 0) != 0);
    nmo_object_id_t block = block_of(&f, GUID_BUOYANCY, "Buoyancy", water, 0, 1);
    ASSERT_TRUE(block != 0);
    for (size_t i = 0; i < 5; i++) {
        ASSERT_TRUE(points[i] != 0);
        fixture_input_int(&f, BLOCK_PIN(&f, block, i), (int32_t)points[i]);
    }
    input_float(&f, BLOCK_PIN(&f, block, 5), 0.25f);
    fixture_commit(&f, NULL);
    recorder_t r = {0};
    const nmo_engine_physics_provider_t provider = {
        .user_data = &r, .create_object = rec_create_object, .add_buoyancy = rec_add_buoyancy,
    };
    nmo_engine_set_physics_provider(f.engine, &provider);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, r.buoyancies);
    ASSERT_FLOAT_EQ(0x1.6a09e6p-3f, r.last_buoyancy.current[0], 0.0f);
    ASSERT_FLOAT_EQ(0x1.6a09e6p-3f, r.last_buoyancy.current[1], 0.0f);
    ASSERT_FLOAT_EQ(0.0f, r.last_buoyancy.current[2], 0.0f);
    fixture_end(&f);
}

TEST(engine_physics, buoyancy_retries_a_flat_plane_and_installs_once)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t water = place(&f, "Water", 0, 0, 0);
    nmo_object_id_t p0 = place(&f, "Origin", 0, 0, 0), p1 = place(&f, "Right", 1, 0, 0);
    nmo_object_id_t p2 = place(&f, "Plane point", 2, 0, 0), end = place(&f, "Current end", 0.001f, 0, 0);
    ASSERT_TRUE(water != 0 && p0 != 0 && p1 != 0 && p2 != 0 && end != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize", water, 0, 0) != 0);
    nmo_object_id_t buoyancy = block_of(&f, GUID_BUOYANCY, "Buoyancy", water, 0, 1);
    nmo_object_id_t reset = fixture_block(&f, GUID_RESET, "Reset");
    nmo_object_id_t out = fixture_block(&f, GUID_NOP, "Out");
    ASSERT_TRUE(buoyancy != 0 && reset != 0 && out != 0);
    nmo_object_id_t rephysicalize = block_of(&f, GUID_PHYSICALIZE, "Rephysicalize", water, 0, 6);
    ASSERT_TRUE(rephysicalize != 0);
    const nmo_object_id_t points[] = {p0, p1, p2, p0, end};
    for (size_t i = 0; i < sizeof(points) / sizeof(points[0]); i++) {
        fixture_input_int(&f, BLOCK_PIN(&f, buoyancy, i), (int32_t)points[i]);
    }
    const nmo_object_id_t in = BLOCK_IN(&f, buoyancy, 0);
    fixture_link(&f, BLOCK_OUT(&f, buoyancy, 0), BLOCK_IN(&f, out, 0), 0);
    fixture_link(&f, f.script_in, in, 4);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, reset, 0), 5);
    fixture_link(&f, f.script_in, in, 7);
    fixture_commit(&f, NULL);
    recorder_t recorder = {0};
    const nmo_engine_physics_provider_t provider = {
        .user_data = &recorder, .create_object = rec_create_object, .destroy_object = rec_destroy_object,
        .add_buoyancy = rec_add_buoyancy,
    };
    nmo_engine_set_physics_provider(f.engine, &provider);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(0, recorder.buoyancies);
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, in));
    ASSERT_EQ(1u, runs(&f, out));

    float matrix[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, p2, matrix));
    matrix[14] = 1.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, p2, matrix, false));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, recorder.buoyancies); /* the original request retried */
    ASSERT_FLOAT_EQ(0.0f, recorder.last_buoyancy.current[0], 0.0f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, recorder.buoyancies);
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, in));
    ASSERT_EQ(2u, runs(&f, out));

    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2, recorder.buoyancies);
    fixture_end(&f);
}

TEST(engine_physics, replacing_a_live_provider_retires_its_world_and_opens_an_empty_one)
{
    for (int mode = 0; mode < 3; mode++) {
        const bool paused = mode == 1, paired_hooks = mode != 2;
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t body = place(&f, "Body", 0, 0, 0);
        nmo_object_id_t late = place(&f, "Late body", 1, 0, 0);
        ASSERT_TRUE(body != 0 && late != 0);
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        ASSERT_TRUE(int_attribute(&f, "Continuous Contact ID", late, 1));
        ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize", body, 0, 0) != 0);
        ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize late", late, 0, 4) != 0);
        ASSERT_TRUE(block_of(&f, GUID_FORCE, "Force", body, 0, 1) != 0);
        ASSERT_TRUE(block_of(&f, GUID_FORCE, "Pending force", late, 0, 1) != 0);
        nmo_object_id_t contact = block_of(&f, GUID_CONTINUOUS_CONTACT, "Contact", body, 0, 1);
        ASSERT_TRUE(contact != 0);
        nmo_object_id_t on = BLOCK_OUT(&f, contact, 0), off = BLOCK_OUT(&f, contact, 1);
        input_float(&f, BLOCK_PIN(&f, contact, 0), 0.0f);
        fixture_commit(&f, NULL);

        recorder_t old = {.replace_during_step = true}, next = {0};
        const nmo_engine_physics_world_lifecycle_t lifecycle = {rec_close_world, rec_open_world};
        nmo_engine_physics_provider_t provider = {
            .user_data = &old, .create_object = rec_create_object, .destroy_object = rec_destroy_object,
            .create_constraint = rec_create_constraint, .destroy_constraint = rec_destroy_constraint,
            .listen = rec_listen, .simulate = rec_simulate, .delete_surfaces = rec_delete_surfaces,
            .reset = rec_reset,
        };
        nmo_engine_set_physics_provider_with_lifecycle(f.engine, &provider, paired_hooks ? &lifecycle : NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(NMO_ERR_INVALID_STATE, old.replace_result);
        ASSERT_TRUE(nmo_engine_physics_object(f.engine, body, NULL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        nmo_engine_physics_contact(f.engine, body, late, true);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_TRUE(nmo_engine_io_is_active(f.engine, on));
        if (paused) ASSERT_EQ(NMO_OK, nmo_engine_pause(f.engine));
        provider.user_data = &next;
        nmo_engine_set_physics_provider_with_lifecycle(f.engine, &provider, &lifecycle);
        ASSERT_EQ(paired_hooks ? 1 : 0, old.opened);
        ASSERT_EQ(paired_hooks ? 1 : 0, old.closed);
        ASSERT_EQ(paired_hooks ? 1 : 0, old.unlistens_before_close);
        ASSERT_EQ(1, old.unlistens);
        ASSERT_EQ(0, old.resets);
        ASSERT_EQ(0, old.releases_before_close);
        ASSERT_EQ(1, old.destroyed);
        ASSERT_EQ(1, old.constraints_destroyed);
        ASSERT_EQ(1, old.surfaces_deleted);
        ASSERT_EQ(1, next.opened);
        ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_engine_release_physics_provider(f.engine, &old));
        ASSERT_EQ(0, next.objects);
        ASSERT_EQ(0, nmo_engine_physics_object_count(f.engine));
        ASSERT_EQ(0, nmo_engine_physics_constraint_count(f.engine));
        ASSERT_TRUE(nmo_engine_io_is_active(f.engine, off));

        if (paused) {
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
            ASSERT_EQ(0, next.step_count);
            ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
        }
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(3, old.step_count);
        ASSERT_EQ(1, next.objects); /* the late body's original graph link still fires */
        ASSERT_EQ(0, next.constraints); /* the old world's waiting request was cancelled */

        nmo_engine_set_physics_provider(f.engine, NULL);
        ASSERT_EQ(1, next.closed);
        ASSERT_EQ(1, next.destroyed);
        ASSERT_EQ(0, nmo_engine_physics_object_count(f.engine));
        fixture_end(&f);
    }
}

typedef enum provider_shutdown_point {
    SHUTDOWN_FROM_OPEN, SHUTDOWN_FROM_CREATE, SHUTDOWN_FROM_PENDING_CONSTRAINT,
    SHUTDOWN_FROM_SIMULATE, SHUTDOWN_FROM_CLOCK, SHUTDOWN_FROM_UNLISTEN, SHUTDOWN_FROM_CLOSE,
} provider_shutdown_point_t;

typedef struct provider_shutdown {
    nmo_engine_t *engine;
    provider_shutdown_point_t point;
    bool armed, requested, premature;
    unsigned opened, closed, created, destroyed, constraints, released, simulated;
} provider_shutdown_t;

static void request_provider_shutdown(provider_shutdown_t *state, provider_shutdown_point_t point)
{
    if (!state->armed || state->requested || state->point != point) return;
    state->requested = true;
    unsigned closed = state->closed, destroyed = state->destroyed, released = state->released;
    nmo_engine_destroy(state->engine);
    state->premature = state->closed != closed || state->destroyed != destroyed || state->released != released;
}

static void shutdown_open(void *user)
{
    provider_shutdown_t *state = user;
    state->opened++;
    request_provider_shutdown(state, SHUTDOWN_FROM_OPEN);
}

static void shutdown_close(void *user)
{
    provider_shutdown_t *state = user;
    request_provider_shutdown(state, SHUTDOWN_FROM_CLOSE);
    state->closed++;
    /* The engine may already be executing OnCKEnd when the provider asks. */
    nmo_engine_destroy(state->engine);
}

static nmo_status_t shutdown_create_body(void *user, const nmo_engine_physics_object_t *desc, void **out)
{
    (void)desc;
    provider_shutdown_t *state = user;
    state->created++;
    request_provider_shutdown(state, SHUTDOWN_FROM_CREATE);
    *out = state;
    return NMO_OK;
}

static void shutdown_destroy_body(void *user, void *handle)
{
    provider_shutdown_t *state = user;
    if (handle != state) state->premature = true;
    state->destroyed++;
}

static nmo_status_t shutdown_create_constraint(void *user, const nmo_engine_physics_constraint_t *desc,
                                               void *first, void *second, void **out)
{
    (void)desc;
    (void)second;
    provider_shutdown_t *state = user;
    if (first != state) return NMO_ERR_INVALID_ARGUMENT;
    state->constraints++;
    request_provider_shutdown(state, SHUTDOWN_FROM_PENDING_CONSTRAINT);
    *out = state;
    return NMO_OK;
}

static void shutdown_destroy_constraint(void *user, void *handle)
{
    provider_shutdown_t *state = user;
    if (handle != state) state->premature = true;
    state->released++;
}

static void shutdown_simulate(void *user, nmo_engine_t *engine, float seconds)
{
    (void)engine;
    (void)seconds;
    provider_shutdown_t *state = user;
    state->simulated++;
    request_provider_shutdown(state, SHUTDOWN_FROM_SIMULATE);
}

static double shutdown_clock(void *user)
{
    request_provider_shutdown(user, SHUTDOWN_FROM_CLOCK);
    return 1.0;
}

static void shutdown_listen(void *user, void *body, bool listen)
{
    (void)body;
    if (!listen) request_provider_shutdown(user, SHUTDOWN_FROM_UNLISTEN);
}

TEST(engine_physics, destroy_from_provider_callbacks_ends_after_the_callback_returns)
{
    for (provider_shutdown_point_t point = SHUTDOWN_FROM_OPEN; point <= SHUTDOWN_FROM_CLOSE; point++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t a = place(&f, "Target", 0, 0, 0), b = place(&f, "Contact ID", 1, 0, 0);
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        ASSERT_TRUE(int_attribute(&f, "Continuous Contact ID", b, 1));
        nmo_object_id_t body = block_of(&f, GUID_PHYSICALIZE, "Physicalize", a, 0,
                                        point == SHUTDOWN_FROM_PENDING_CONSTRAINT ? 1 : 0);
        nmo_object_id_t listener = block_of(&f, GUID_CONTINUOUS_CONTACT, "Contact", a, 0, 0);
        nmo_object_id_t later = fixture_block(&f, GUID_NOP, "After Physicalize");
        ASSERT_TRUE(body != 0 && listener != 0 && later != 0);
        fixture_link(&f, BLOCK_OUT(&f, body, 0), BLOCK_IN(&f, later, 0), 0);
        if (point == SHUTDOWN_FROM_PENDING_CONSTRAINT) {
            ASSERT_TRUE(block_of(&f, GUID_FORCE, "Wait for body", a, 0, 0) != 0);
        }
        const nmo_behavior_state_t *contact_state = fixture_state(&f, listener);
        nmo_object_id_t groups_id = nmo_behavior_ref_array_get_id(&contact_state->local_parameters, 0);
        fixture_commit(&f, NULL);
        const int32_t groups = 5;
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, groups_id, &groups, sizeof(groups)));

        provider_shutdown_t state = {.engine = f.engine, .point = point, .armed = point <= SHUTDOWN_FROM_SIMULATE};
        const nmo_engine_physics_provider_t provider = {
            .user_data = &state, .create_object = shutdown_create_body, .destroy_object = shutdown_destroy_body,
            .create_constraint = shutdown_create_constraint, .destroy_constraint = shutdown_destroy_constraint,
            .simulate = shutdown_simulate, .time = shutdown_clock, .listen = shutdown_listen,
        };
        const nmo_engine_physics_world_lifecycle_t hooks = {shutdown_close, shutdown_open};
        ASSERT_EQ(NMO_OK, nmo_engine_replace_physics_provider(f.engine, &provider, &hooks));
        nmo_status_t status = nmo_engine_start(f.engine, NMO_ENGINE_START_ALL);
        if (point != SHUTDOWN_FROM_OPEN) {
            ASSERT_EQ(NMO_OK, status);
            status = nmo_engine_step(f.engine, 20.0f);
            if (point == SHUTDOWN_FROM_PENDING_CONSTRAINT) {
                ASSERT_EQ(NMO_OK, status);
                status = nmo_engine_step(f.engine, 20.0f);
                ASSERT_EQ(1u, state.simulated);
                ASSERT_EQ(1u, state.constraints);
            } else if (point >= SHUTDOWN_FROM_CLOCK) {
                ASSERT_EQ(NMO_OK, status);
                state.armed = true;
                if (point == SHUTDOWN_FROM_CLOCK) {
                    nmo_engine_physics_contact(f.engine, a, b, true);
                    status = NMO_ERR_INVALID_STATE; /* the report is a void API */
                } else if (point == SHUTDOWN_FROM_UNLISTEN) {
                    status = nmo_engine_notify_behavior_settings_edited(f.engine, listener, NULL);
                } else {
                    provider_shutdown_t next = {.engine = f.engine};
                    nmo_engine_physics_provider_t incoming = {.user_data = &next};
                    status = nmo_engine_replace_physics_provider(f.engine, &incoming, &hooks);
                    ASSERT_EQ(0u, next.opened);
                }
            }
        }
        ASSERT_EQ(NMO_ERR_INVALID_STATE, status);
        ASSERT_TRUE(state.requested);
        ASSERT_FALSE(state.premature);
        ASSERT_EQ(1u, state.closed);
        ASSERT_EQ(state.created, state.destroyed);
        ASSERT_EQ(state.constraints, state.released);
        ASSERT_EQ(0, nmo_engine_physics_object_count(f.engine));
        ASSERT_TRUE(nmo_engine_exit_requested(f.engine));
        ASSERT_FALSE(nmo_engine_is_playing(f.engine));
        ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_play(f.engine));
        ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_step(f.engine, 20.0f));
        if (point == SHUTDOWN_FROM_CREATE) {
            ASSERT_EQ(0u, runs(&f, later));
            ASSERT_EQ(0u, state.simulated);
        }
        fixture_end(&f);
        ASSERT_EQ(1u, state.closed);
    }
}

TEST(engine_physics, buoyancy_failure_preserves_body_or_retires_on_corrupt)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t water = place(&f, "Water", 0.0f, 0.0f, 0.0f);
    nmo_object_id_t water2 = place(&f, "Water2", 10.0f, 0.0f, 0.0f);
    nmo_object_id_t p1 = place(&f, "P1", 0.0f, 1.0f, 0.0f);
    nmo_object_id_t p2 = place(&f, "P2", 1.0f, 1.0f, 0.0f);
    nmo_object_id_t p3 = place(&f, "P3", 0.0f, 1.0f, 1.0f);
    ASSERT_TRUE(water != 0 && water2 != 0 && p1 != 0 && p2 != 0 && p3 != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize Water", water, 0, 0) != 0);
    nmo_object_id_t force1 = block_of(&f, GUID_FORCE, "Force1", water, 0, 0);
    nmo_object_id_t listen1 = block_of(&f, GUID_COLL_DETECTION, "Listen1", water, 0, 0);
    nmo_object_id_t buoyancy1 = block_of(&f, GUID_BUOYANCY, "Buoyancy1", water, 0, 1);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, buoyancy1, 0), 2);

    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Physicalize Water2", water2, 0, 3) != 0);
    nmo_object_id_t force2 = block_of(&f, GUID_FORCE, "Force2", water2, 0, 3);
    nmo_object_id_t listen2 = block_of(&f, GUID_COLL_DETECTION, "Listen2", water2, 0, 3);
    nmo_object_id_t buoyancy2 = block_of(&f, GUID_BUOYANCY, "Buoyancy2", water2, 0, 4);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, buoyancy2, 0), 5);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Rephysicalize Water2", water2, 0, 6) != 0);
    ASSERT_TRUE(block_of(&f, GUID_PHYSICALIZE, "Rephysicalize Water2 Again", water2, 0, 7) != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, buoyancy2, 0), 8);

    ASSERT_TRUE(force1 != 0 && listen1 != 0 && buoyancy1 != 0 &&
                force2 != 0 && listen2 != 0 && buoyancy2 != 0);
    input_vector(&f, BLOCK_PIN(&f, force1, 2), 0.0f, 3.0f, 0.0f);
    input_vector(&f, BLOCK_PIN(&f, force2, 2), 0.0f, 3.0f, 0.0f);
    const nmo_object_id_t points[5] = {p1, p2, p3, p1, p2};
    for (size_t i = 0; i < 5; i++) {
        fixture_input_int(&f, BLOCK_PIN(&f, buoyancy1, i), (int32_t)points[i]);
        fixture_input_int(&f, BLOCK_PIN(&f, buoyancy2, i), (int32_t)points[i]);
    }
    nmo_object_id_t installed1 = 0, installed2 = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, buoyancy1, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_BOOL, "Installed", &installed1));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, buoyancy2, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_BOOL, "Installed", &installed2));
    fixture_commit(&f, NULL);

    recorder_t r = {0};
    const nmo_engine_physics_provider_t provider = {
        .user_data = &r,
        .create_object = rec_create_object,
        .destroy_object = rec_destroy_object,
        .create_constraint = rec_create_constraint,
        .destroy_constraint = rec_destroy_constraint,
        .listen = rec_listen,
        .simulate = rec_simulate,
        .add_buoyancy = rec_add_buoyancy,
    };
    nmo_engine_set_physics_provider(f.engine, &provider);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    /* Frame 0: water is physicalized with a force and a collision listener. */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, r.objects);
    ASSERT_EQ(1, r.constraints);
    ASSERT_EQ(1, r.listens);

    /* Frame 1: recoverable NMO_ERR_NOMEM keeps water and its bindings intact. */
    r.buoyancy_status = NMO_ERR_NOMEM;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, r.buoyancies);
    int32_t value = 0;
    read_value(&f, installed1, &value, sizeof(value));
    ASSERT_EQ(0, value);
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, water, NULL));
    ASSERT_EQ(0, r.destroyed);
    ASSERT_EQ(0, r.constraints_destroyed);
    ASSERT_EQ(0, r.unlistens);

    /* Frame 2: retrying after recovery installs buoyancy cleanly. */
    r.buoyancy_status = NMO_OK;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2, r.buoyancies);
    read_value(&f, installed1, &value, sizeof(value));
    ASSERT_EQ(1, value);
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, water, NULL));

    /* Frame 3: physicalize water2 with its own force and listener. */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2, r.objects);
    ASSERT_EQ(2, r.constraints);
    ASSERT_EQ(2, r.listens);

    /* Frame 4: immediate NMO_ERR_CORRUPT retires water2 and its bindings. */
    r.buoyancy_status = NMO_ERR_CORRUPT;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(3, r.buoyancies);
    read_value(&f, installed2, &value, sizeof(value));
    ASSERT_EQ(0, value);
    ASSERT_FALSE(nmo_engine_physics_object(f.engine, water2, NULL));
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, water, NULL));
    ASSERT_EQ(1, r.destroyed);
    ASSERT_EQ(1, r.constraints_destroyed);
    ASSERT_EQ(1, r.unlistens);

    /* Frame 5: water2 is not physical yet, so buoyancy2 is queued for retry. */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(3, r.buoyancies);

    /* Frame 6: water2 is re-physicalized, retry_physics_calls hits NMO_ERR_CORRUPT and retires it. */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(4, r.buoyancies);
    read_value(&f, installed2, &value, sizeof(value));
    ASSERT_EQ(0, value);
    ASSERT_FALSE(nmo_engine_physics_object(f.engine, water2, NULL));
    ASSERT_EQ(2, r.destroyed);

    /* Frame 7-8: re-physicalize water2 and install buoyancy2 successfully. */
    r.buoyancy_status = NMO_OK;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, water2, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(5, r.buoyancies);
    read_value(&f, installed2, &value, sizeof(value));
    ASSERT_EQ(1, value);
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, water2, NULL));
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_physics, blocks_feed_the_provider);
REGISTER_TEST(engine_physics, force_samples_its_parameters_on_every_creation_attempt);
REGISTER_TEST(engine_physics, force_replaces_a_near_zero_direction_with_positive_x);
REGISTER_TEST(engine_physics, negative_time_factor_stops_simulation_time);
REGISTER_TEST(engine_physics, physics_step_and_constant_force_use_the_stored_frame_times);
REGISTER_TEST(engine_physics, polygon_shapes_need_a_mesh_or_their_name);
REGISTER_TEST(engine_physics, a_recreated_body_does_not_inherit_the_previous_world_push_pose);
REGISTER_TEST(engine_physics, physicalize_reports_failed_creation_and_leaves_out_active);
REGISTER_TEST(engine_physics, physicalize_attach_initializes_the_new_owners_mesh);
REGISTER_TEST(engine_physics, editing_physicalize_recreates_the_shape_inputs);
REGISTER_TEST(engine_physics, hinge_create_replaces_the_constraint_using_the_current_referential);
REGISTER_TEST(engine_physics, hinges_and_sliders_reject_invalid_axes);
REGISTER_TEST(engine_physics, rejected_constraints_can_be_retried);
REGISTER_TEST(engine_physics, pending_constraints_retry_newest_first_after_multiple_frames);
REGISTER_TEST(engine_physics, editing_ball_joint_settings_recreates_the_optional_inputs);
REGISTER_TEST(engine_physics, shutdown_and_deletion_cancel_pending_constraints);
REGISTER_TEST(engine_physics, stop_cancels_pending_collision_and_contact_listeners);
REGISTER_TEST(engine_physics, coll_detection_reports_collisions);
REGISTER_TEST(engine_physics, collision_speed_uses_distinct_threshold_and_output_precision);
REGISTER_TEST(engine_physics, collisions_ignore_a_retired_endpoint);
REGISTER_TEST(engine_physics, coll_detection_listens_again_after_stop);
REGISTER_TEST(engine_physics, collision_registration_resolves_target_once_per_lookup);
REGISTER_TEST(engine_physics, continuous_contact_waits_its_delays);
REGISTER_TEST(engine_physics, provider_pose_publication_follows_contact_processing);
REGISTER_TEST(engine_physics, contact_start_delay_deduplicates_pending_group_records);
REGISTER_TEST(engine_physics, retiring_a_contact_during_a_report_ends_only_active_groups);
REGISTER_TEST(engine_physics, editing_contact_groups_rebuilds_outputs_and_clears_the_old_listener);
REGISTER_TEST(engine_physics, contact_output_rebuild_recovers_after_an_allocation_failure);
REGISTER_TEST(engine_physics, physicalize_retries_after_context_allocator_failures);
REGISTER_TEST(engine_physics, collision_surfaces_go_once_nothing_is_physical);
REGISTER_TEST(engine_physics, profiler_reports_and_resets_physics_calls);
REGISTER_TEST(engine_physics, profiler_counts_contact_cleanup_lookup);
REGISTER_TEST(engine_physics, buoyancy_waits_for_its_object_and_reset_forgets_it);
REGISTER_TEST(engine_physics, buoyancy_retries_a_flat_plane_and_installs_once);
REGISTER_TEST(engine_physics, buoyancy_failure_preserves_body_or_retires_on_corrupt);
REGISTER_TEST(engine_physics, buoyancy_preserves_the_current_at_large_coordinates);
REGISTER_TEST(engine_physics, replacing_a_live_provider_retires_its_world_and_opens_an_empty_one);
REGISTER_TEST(engine_physics, both_reset_inputs_clear_the_world_and_allow_reinstallation);
REGISTER_TEST(engine_physics, resetting_an_active_contact_emits_its_off_output);
REGISTER_TEST(engine_physics, detaching_a_script_releases_its_constraints_and_listeners);
REGISTER_TEST(engine_physics, removing_a_body_retires_its_dependents);
REGISTER_TEST(engine_physics, spring_samples_referential_one_before_position_two);
REGISTER_TEST(engine_physics, spring_waits_for_an_initially_unbound_second_object);
REGISTER_TEST(engine_physics, pending_joints_follow_rebound_endpoints_when_a_body_is_removed);
REGISTER_TEST(engine_physics, dephysicalize_retires_installed_and_current_bindings);
REGISTER_TEST(engine_physics, stopping_bindings_between_frames_excludes_reentrant_steps);
REGISTER_TEST(engine_physics, dephysicalize_ends_contacts_before_releasing_handles_and_activating_out2);
REGISTER_TEST(engine_physics, impulse_core_projection_uses_rotation_without_entity_scale);
REGISTER_TEST(engine_physics, impulse_samples_referentials_after_waking_the_body);
REGISTER_TEST(engine_physics, impulse_separates_world_points_from_known_core_points);
REGISTER_TEST(engine_physics, world_push_uses_only_fresh_provider_published_poses);
REGISTER_TEST(engine_physics, impulse_settings_rename_pins_and_their_real_sources);
REGISTER_TEST(engine_physics, impulse_uses_the_float_squared_direction_threshold);
REGISTER_TEST(engine_physics, destroy_from_provider_callbacks_ends_after_the_callback_returns);
TEST_MAIN_END()

#include "engine_fixture.h"
#include "../../src/engine/engine_internal.h"

#include "object/builtin/nmo_group_schemas.h"
#include "object/nmo_ref.h"
#include "type/nmo_type_guids.h"

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)
#define GUID_OBJECT_COPY NMO_GUID(0x3f6b0ac7, 0x47d20f78)
#define GUID_DELAYER NMO_GUID(0x15d472a5, 0x3bea409f)
#define GUID_WAIT_MESSAGE NMO_GUID(0x4587ffee, 0x4587ffdd)
#define GUID_SEND_MESSAGE NMO_GUID(0xa20e8d5b, 0xdf002150)
#define GUID_BROADCAST_MESSAGE NMO_GUID(0x3d6c4ae1, 0x72ae2cd6)
#define GUID_SWITCH_ON_MESSAGE NMO_GUID(0x1bb23f1d, 0x17ff14b9)
#define GUID_EXECUTE_SCRIPT NMO_GUID(0x706c5a40, 0x5bb31a0b)
#define GUID_DEACTIVATE_SCRIPT NMO_GUID(0x14367c05, 0x635b24f9)
#define GUID_ACTIVATE_OBJECT NMO_GUID(0x5f003fba, 0x5e574f60)
#define GUID_DEACTIVATE_OBJECT NMO_GUID(0x160f4b7d, 0x67de224e)
#define GUID_CALL_SCRIPT NMO_GUID(0x1a7d5b17, 0x70630fed)
#define GUID_ACTIVATE_SCRIPT NMO_GUID(0x4c7e7bc3, 0x0b693155)
#define GUID_OBJECT_DELETE NMO_GUID(0x74120ded, 0x76524673)
#define GUID_SEND_MESSAGE_TO_GROUP NMO_GUID(0x5f906952, 0x6df11649)

/* The message types the fixture document declares; a type is its position. */
static const char *const message_names[] = {"OnClick", "Message A", "Message B"};
#define MSG_A 1
#define MSG_B 2

/* One script on the owner, with the message types declared. */
static void begin(engine_fixture_t *f)
{
    fixture_begin_document(f);
    fixture_install_messages(f, message_names, 3);
    f->script_id = fixture_add_script(f, "Script", &f->script_in);
    ASSERT_TRUE(f->script_id != 0);
    fixture_begin_edit(f);
}

typedef struct message_log {
    size_t sent;
    size_t received;
    int32_t last_type;
} message_log_t;

static void log_messages(const nmo_engine_event_t *event, void *user_data)
{
    message_log_t *log = (message_log_t *)user_data;
    if (event->kind == NMO_ENGINE_EVENT_MESSAGE_SENT) {
        log->sent++;
    } else if (event->kind == NMO_ENGINE_EVENT_MESSAGE_RECEIVED) {
        log->received++;
        log->last_type = event->result;
    }
}

/* A Wait Message on the owner for `type`; its output goes to a new Nop, returned in `out_after`. */
static nmo_object_id_t add_wait(engine_fixture_t *f, int32_t type, nmo_object_id_t *out_after)
{
    nmo_object_id_t wait = fixture_block(f, GUID_WAIT_MESSAGE, "Wait");
    nmo_object_id_t after = fixture_block(f, GUID_NOP, "After Wait");
    fixture_link(f, f->script_in, BLOCK_IN(f, wait, 0), 0);
    fixture_link(f, BLOCK_OUT(f, wait, 0), BLOCK_IN(f, after, 0), 0);
    fixture_input_int(f, BLOCK_PIN(f, wait, 0), type);
    if (fixture_target(f, wait) != 0) {
        fixture_input_int(f, fixture_target(f, wait), (int32_t)f->owner_id);
    }
    *out_after = after;
    return wait;
}

TEST(engine_messages, sent_message_ends_the_wait_in_the_next_frame)
{
    engine_fixture_t f;
    begin(&f);
    nmo_object_id_t after = 0;
    nmo_object_id_t wait = add_wait(&f, MSG_A, &after);
    nmo_object_id_t send = fixture_block(&f, GUID_SEND_MESSAGE, "Send");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, send, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, send, 0), MSG_A);
    fixture_input_int(&f, BLOCK_PIN(&f, send, 1), (int32_t)f.owner_id);
    if (fixture_target(&f, send) != 0) {
        fixture_input_int(&f, fixture_target(&f, send), (int32_t)f.owner_id);
    }
    fixture_commit(&f, NULL);

    ASSERT_EQ(3, nmo_engine_message_type_count(f.engine));
    ASSERT_EQ(MSG_A, nmo_engine_message_type(f.engine, "Message A"));
    ASSERT_STR_EQ("Message B", nmo_engine_message_type_name(f.engine, MSG_B));
    ASSERT_EQ(-1, nmo_engine_message_type(f.engine, "Missing"));
    message_log_t log = {0};
    nmo_engine_set_trace(f.engine, log_messages, &log);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    /* Delivered at the end of frame 0; the graph follows the output in frame 1 */
    ASSERT_EQ(1u, runs(&f, wait));
    ASSERT_EQ(1u, runs(&f, send));
    ASSERT_EQ(1u, log.sent);
    ASSERT_EQ(1u, log.received);
    ASSERT_EQ(MSG_A, log.last_type);
    ASSERT_EQ(0u, runs(&f, after));
    ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, f.script_id));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, after));
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, f.script_id));
    fixture_end(&f);
}

TEST(engine_messages, waiting_keeps_the_script_active_until_the_message_comes)
{
    engine_fixture_t f;
    begin(&f);
    nmo_object_id_t after = 0;
    nmo_object_id_t wait = add_wait(&f, MSG_A, &after);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 3; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
        ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, f.script_id));
        ASSERT_TRUE((nmo_engine_behavior_flags(f.engine, wait) & CKBEHAVIOR_WAITSFORMESSAGE) != 0);
    }
    ASSERT_EQ(1u, runs(&f, wait));

    /* Another type, or another object, does not end the wait */
    ASSERT_EQ(NMO_OK, nmo_engine_send_message(f.engine, MSG_B, f.owner_id, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_send_message(f.engine, MSG_A, f.script_id, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_TRUE((nmo_engine_behavior_flags(f.engine, wait) & CKBEHAVIOR_WAITSFORMESSAGE) != 0);

    ASSERT_EQ(NMO_OK, nmo_engine_send_message(f.engine, MSG_A, f.owner_id, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(0u, runs(&f, after));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, after));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_engine_send_message(f.engine, -1, f.owner_id, 0));
    fixture_end(&f);
}

TEST(engine_messages, broadcast_reaches_waiters_of_the_class)
{
    for (int matching = 0; matching < 2; matching++) {
        engine_fixture_t f;
        begin(&f);
        nmo_object_id_t after = 0;
        nmo_object_id_t wait = add_wait(&f, MSG_A, &after);
        nmo_object_id_t broadcast = fixture_block(&f, GUID_BROADCAST_MESSAGE, "Broadcast");
        ASSERT_TRUE(broadcast != 0);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, broadcast, 0), 0);
        fixture_input_int(&f, BLOCK_PIN(&f, broadcast, 0), MSG_A);
        /*
         * "Type" keeps its default, "Behavioral Object", which the owner (a 3D
         * entity) derives from; a broadcast to cameras misses it.
         */
        if (!matching) {
            fixture_input_int(&f, BLOCK_PIN(&f, broadcast, 1), NMO_CID_CAMERA);
        }
        if (fixture_target(&f, broadcast) != 0) {
            fixture_input_int(&f, fixture_target(&f, broadcast), (int32_t)f.owner_id);
        }
        fixture_commit(&f, NULL);

        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
        ASSERT_EQ(1u, runs(&f, broadcast));
        ASSERT_EQ(matching ? 0 : 1,
                  (nmo_engine_behavior_flags(f.engine, wait) & CKBEHAVIOR_WAITSFORMESSAGE) != 0);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
        ASSERT_EQ(matching ? 1u : 0u, runs(&f, after));
        fixture_end(&f);
    }
}

TEST(engine_messages, switch_on_message_sees_last_frame_messages)
{
    engine_fixture_t f;
    begin(&f);
    nmo_object_id_t sw = fixture_block(&f, GUID_SWITCH_ON_MESSAGE, "Switch");
    nmo_object_id_t on_a = fixture_block(&f, GUID_NOP, "On A");
    nmo_object_id_t on_b = fixture_block(&f, GUID_NOP, "On B");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, sw, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, sw, 0), BLOCK_IN(&f, on_a, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, sw, 1), BLOCK_IN(&f, on_b, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, sw, 0), MSG_A);
    fixture_input_int(&f, BLOCK_PIN(&f, sw, 1), MSG_B);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_send_message(f.engine, MSG_B, f.owner_id, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(0u, runs(&f, on_b)); /* delivered at the end of frame 0 */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(0u, runs(&f, on_a));
    ASSERT_EQ(1u, runs(&f, on_b));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, on_b)); /* only the frame after delivery sees it */
    ASSERT_EQ(3u, runs(&f, sw));
    ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, sw));
    fixture_end(&f);
}

TEST(engine_messages, execute_script_waits_for_the_script_to_finish)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    fixture_install_messages(&f, message_names, 3);
    nmo_object_id_t main_in = 0, worker_in = 0;
    f.script_id = fixture_add_script(&f, "Main", &main_in);
    f.script_in = main_in;
    nmo_object_id_t worker = fixture_add_script(&f, "Worker", &worker_in);
    ASSERT_TRUE(f.script_id != 0 && worker != 0);
    fixture_begin_edit(&f);

    nmo_object_id_t exec = fixture_block(&f, GUID_EXECUTE_SCRIPT, "Execute");
    nmo_object_id_t done = fixture_block(&f, GUID_NOP, "Done");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, exec, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, exec, 0), BLOCK_IN(&f, done, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, exec, 1), (int32_t)worker);

    nmo_object_id_t delayer = fixture_block_in(&f, worker, GUID_DELAYER, "Delayer");
    nmo_object_id_t work_done = fixture_block_in(&f, worker, GUID_NOP, "Work Done");
    fixture_link_in(&f, worker, worker_in, BLOCK_IN(&f, delayer, 0), 0);
    fixture_link_in(&f, worker, BLOCK_OUT(&f, delayer, 0), BLOCK_IN(&f, work_done, 0), 0);
    float wait = 50.0f;
    fixture_input_value(&f, BLOCK_PIN(&f, delayer, 0), &wait, sizeof(wait));
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f)); /* frame 0: Execute starts Worker */
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, worker));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f)); /* frame 1: Delayer at 25 ms */
    ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, worker));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f)); /* frame 2: Delayer done, Worker ends */
    ASSERT_EQ(1u, runs(&f, work_done));
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, worker));
    ASSERT_EQ(0u, runs(&f, done));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f)); /* frame 3: Execute sees it */
    ASSERT_EQ(1u, runs(&f, done));
    ASSERT_EQ(4u, runs(&f, exec));
    fixture_end(&f);
}

TEST(engine_messages, deactivate_script_stops_another_script)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    fixture_install_messages(&f, message_names, 3);
    nmo_object_id_t main_in = 0, other_in = 0;
    f.script_id = fixture_add_script(&f, "Main", &main_in);
    f.script_in = main_in;
    nmo_object_id_t other = fixture_add_script(&f, "Other", &other_in);
    ASSERT_TRUE(f.script_id != 0 && other != 0);
    fixture_begin_edit(&f);

    nmo_object_id_t deactivate = fixture_block(&f, GUID_DEACTIVATE_SCRIPT, "Deactivate");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, deactivate, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, deactivate, 0), (int32_t)other);
    /* Switch On Message stays active every frame */
    nmo_object_id_t sw = fixture_block_in(&f, other, GUID_SWITCH_ON_MESSAGE, "Switch");
    fixture_link_in(&f, other, other_in, BLOCK_IN(&f, sw, 0), 0);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, other));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, other));
    ASSERT_EQ(1u, runs(&f, other));
    fixture_end(&f);
}

/* A script on another object; its blocks go in with fixture_block_in(). */
static nmo_object_id_t add_script_on(engine_fixture_t *f, nmo_object_id_t object, const char *name,
                                     nmo_object_id_t *out_input)
{
    nmo_object_id_t owner = f->owner_id;
    f->owner_id = object;
    nmo_object_id_t script = fixture_add_script(f, name, out_input);
    f->owner_id = owner;
    return script;
}

/* A script whose Switch On Message stays active, so it runs every frame. */
static void make_looper(engine_fixture_t *f, nmo_object_id_t script, nmo_object_id_t input)
{
    nmo_object_id_t sw = fixture_block_in(f, script, GUID_SWITCH_ON_MESSAGE, "Switch");
    fixture_link_in(f, script, input, BLOCK_IN(f, sw, 0), 0);
}

TEST(engine_messages, deactivated_object_skips_its_scripts)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    fixture_install_messages(&f, message_names, 3);
    nmo_object_id_t other = fixture_create(&f, NMO_CID_3DENTITY, "Other");
    nmo_object_id_t main_in = 0, loop_in = 0;
    f.script_id = fixture_add_script(&f, "Main", &main_in);
    f.script_in = main_in;
    nmo_object_id_t looper = add_script_on(&f, other, "Looper", &loop_in);
    ASSERT_TRUE(f.script_id != 0 && looper != 0);
    fixture_begin_edit(&f);
    make_looper(&f, looper, loop_in);
    nmo_object_id_t off = fixture_block(&f, GUID_DEACTIVATE_OBJECT, "Off");
    nmo_object_id_t on = fixture_block(&f, GUID_ACTIVATE_OBJECT, "On");
    ASSERT_TRUE(off != 0 && on != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, off, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, off, 0), BLOCK_IN(&f, on, 0), 3);
    fixture_input_int(&f, BLOCK_PIN(&f, off, 0), (int32_t)other);
    fixture_input_int(&f, BLOCK_PIN(&f, on, 0), (int32_t)other);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    /* Off in frame 0 takes effect from frame 1; On in frame 3 from frame 4 */
    const uint64_t loops[5] = {1u, 1u, 1u, 1u, 2u};
    for (int frame = 0; frame < 5; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
        ASSERT_EQ(loops[frame], runs(&f, looper));
        ASSERT_EQ(frame < 3 ? false : true, nmo_engine_object_is_active(f.engine, other));
    }
    /* The script kept being active through it */
    ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, looper));
    fixture_end(&f);
}

TEST(engine_messages, activate_object_can_start_all_its_scripts)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    fixture_install_messages(&f, message_names, 3);
    nmo_object_id_t other = fixture_create(&f, NMO_CID_3DENTITY, "Other");
    nmo_object_id_t main_in = 0, loop_in = 0;
    f.script_id = fixture_add_script(&f, "Main", &main_in);
    f.script_in = main_in;
    nmo_object_id_t looper = add_script_on(&f, other, "Looper", &loop_in);
    ASSERT_TRUE(f.script_id != 0 && looper != 0);
    fixture_begin_edit(&f);
    make_looper(&f, looper, loop_in);
    nmo_object_id_t on = fixture_block(&f, GUID_ACTIVATE_OBJECT, "On");
    ASSERT_TRUE(on != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, on, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, on, 0), (int32_t)other);
    fixture_input_int(&f, BLOCK_PIN(&f, on, 2), 1); /* Activate All Scripts */
    fixture_input_int(&f, BLOCK_PIN(&f, on, 3), 1); /* Reset Scripts */
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(0u, runs(&f, looper));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, looper));
    fixture_end(&f);
}

TEST(engine_messages, call_script_runs_the_script_now)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    fixture_install_messages(&f, message_names, 3);
    nmo_object_id_t main_in = 0, wait_in = 0, once_in = 0;
    f.script_id = fixture_add_script(&f, "Main", &main_in);
    f.script_in = main_in;
    nmo_object_id_t waited = fixture_add_script(&f, "Waited", &wait_in);
    nmo_object_id_t once = fixture_add_script(&f, "Once", &once_in);
    ASSERT_TRUE(f.script_id != 0 && waited != 0 && once != 0);
    fixture_begin_edit(&f);
    /* Both scripts wait 50 ms with a Delayer, then reach "Done" */
    nmo_object_id_t done[2];
    nmo_object_id_t scripts[2] = {waited, once}, inputs[2] = {wait_in, once_in};
    for (int i = 0; i < 2; i++) {
        nmo_object_id_t delayer = fixture_block_in(&f, scripts[i], GUID_DELAYER, "Delayer");
        done[i] = fixture_block_in(&f, scripts[i], GUID_NOP, "Done");
        ASSERT_TRUE(delayer != 0 && done[i] != 0);
        fixture_link_in(&f, scripts[i], inputs[i], BLOCK_IN(&f, delayer, 0), 0);
        fixture_link_in(&f, scripts[i], BLOCK_OUT(&f, delayer, 0), BLOCK_IN(&f, done[i], 0), 0);
        const float wait = 50.0f;
        fixture_input_value(&f, BLOCK_PIN(&f, delayer, 0), &wait, sizeof(wait));
    }
    nmo_object_id_t call_waiting = fixture_block(&f, GUID_CALL_SCRIPT, "Call Waiting");
    nmo_object_id_t call_once = fixture_block(&f, GUID_CALL_SCRIPT, "Call Once");
    nmo_object_id_t after = fixture_block(&f, GUID_NOP, "After");
    ASSERT_TRUE(call_waiting != 0 && call_once != 0 && after != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, call_waiting, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, call_waiting, 0), BLOCK_IN(&f, call_once, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, call_once, 0), BLOCK_IN(&f, after, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, call_waiting, 0), 1); /* Reset */
    fixture_input_int(&f, BLOCK_PIN(&f, call_waiting, 1), (int32_t)waited);
    fixture_input_int(&f, BLOCK_PIN(&f, call_waiting, 2), 1); /* Wait For Completion */
    fixture_input_int(&f, BLOCK_PIN(&f, call_once, 0), 1);
    fixture_input_int(&f, BLOCK_PIN(&f, call_once, 1), (int32_t)once);
    fixture_input_int(&f, BLOCK_PIN(&f, call_once, 2), 0);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
    /* Waiting: run until done within the frame, each run a frame's time */
    ASSERT_EQ(1u, runs(&f, done[0]));
    ASSERT_TRUE(runs(&f, waited) > 1u);
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, waited));
    /* Not waiting: one run, then the script is stopped */
    ASSERT_EQ(1u, runs(&f, once));
    ASSERT_EQ(0u, runs(&f, done[1]));
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, once));
    ASSERT_EQ(1u, runs(&f, after));
    fixture_end(&f);
}

/* An Activate Script of `script`, its Awake Object setting to be set to `awake` */
static nmo_object_id_t activate_script_block(engine_fixture_t *f, const char *name,
                                             nmo_object_id_t script, nmo_object_id_t *out_awake)
{
    nmo_object_id_t block = fixture_block(f, GUID_ACTIVATE_SCRIPT, name);
    const nmo_behavior_state_t *state = (const nmo_behavior_state_t *)fixture_state(f, block);
    if (state == NULL || state->local_parameters.count == 0) {
        return 0;
    }
    *out_awake = nmo_behavior_ref_array_get_id(&state->local_parameters, 0);
    fixture_input_int(f, BLOCK_PIN(f, block, 0), 1);
    fixture_input_int(f, BLOCK_PIN(f, block, 1), (int32_t)script);
    return block;
}

TEST(engine_messages, activate_script_can_awake_an_inactive_owner)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    fixture_install_messages(&f, message_names, 3);
    nmo_object_id_t woken = fixture_create(&f, NMO_CID_3DENTITY, "Woken");
    nmo_object_id_t asleep = fixture_create(&f, NMO_CID_3DENTITY, "Asleep");
    nmo_object_id_t main_in = 0, woken_in = 0, asleep_in = 0;
    f.script_id = fixture_add_script(&f, "Main", &main_in);
    f.script_in = main_in;
    nmo_object_id_t woken_looper = add_script_on(&f, woken, "Woken Looper", &woken_in);
    nmo_object_id_t asleep_looper = add_script_on(&f, asleep, "Asleep Looper", &asleep_in);
    ASSERT_TRUE(f.script_id != 0 && woken_looper != 0 && asleep_looper != 0);
    fixture_begin_edit(&f);
    make_looper(&f, woken_looper, woken_in);
    make_looper(&f, asleep_looper, asleep_in);
    nmo_object_id_t off_woken = fixture_block(&f, GUID_DEACTIVATE_OBJECT, "Off Woken");
    nmo_object_id_t off_asleep = fixture_block(&f, GUID_DEACTIVATE_OBJECT, "Off Asleep");
    nmo_object_id_t awake = 0, not_awake = 0;
    nmo_object_id_t wake = activate_script_block(&f, "Wake", woken_looper, &awake);
    nmo_object_id_t start = activate_script_block(&f, "Start", asleep_looper, &not_awake);
    ASSERT_TRUE(off_woken != 0 && off_asleep != 0 && wake != 0 && start != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, off_woken, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, off_woken, 0), BLOCK_IN(&f, off_asleep, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, off_asleep, 0), BLOCK_IN(&f, wake, 0), 2);
    fixture_link(&f, BLOCK_OUT(&f, wake, 0), BLOCK_IN(&f, start, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, off_woken, 0), (int32_t)woken);
    fixture_input_int(&f, BLOCK_PIN(&f, off_asleep, 0), (int32_t)asleep);
    fixture_commit(&f, NULL);
    const int32_t yes = 1, no = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, awake, &yes, sizeof(yes)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, not_awake, &no, sizeof(no)));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    for (int frame = 0; frame < 5; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    }
    /* Awake Object activates the owner as CKScene::Activate does; without it the script waits */
    ASSERT_TRUE(nmo_engine_object_is_active(f.engine, woken));
    ASSERT_TRUE(runs(&f, woken_looper) > 0u);
    ASSERT_FALSE(nmo_engine_object_is_active(f.engine, asleep));
    ASSERT_EQ(0u, runs(&f, asleep_looper));
    fixture_end(&f);
}

TEST(engine_messages, object_deactivated_in_the_frame_it_awakes_still_runs)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    fixture_install_messages(&f, message_names, 3);
    nmo_object_id_t other = fixture_create(&f, NMO_CID_3DENTITY, "Other");
    nmo_object_id_t main_in = 0, loop_in = 0;
    f.script_id = fixture_add_script(&f, "Main", &main_in);
    f.script_in = main_in;
    nmo_object_id_t looper = add_script_on(&f, other, "Looper", &loop_in);
    ASSERT_TRUE(f.script_id != 0 && looper != 0);
    fixture_begin_edit(&f);
    make_looper(&f, looper, loop_in);
    nmo_object_id_t off = fixture_block(&f, GUID_DEACTIVATE_OBJECT, "Off");
    nmo_object_id_t awake = 0;
    nmo_object_id_t wake = activate_script_block(&f, "Wake", looper, &awake);
    nmo_object_id_t off_again = fixture_block(&f, GUID_DEACTIVATE_OBJECT, "Off Again");
    ASSERT_TRUE(off != 0 && wake != 0 && off_again != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, off, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, off, 0), BLOCK_IN(&f, wake, 0), 2);
    fixture_link(&f, BLOCK_OUT(&f, wake, 0), BLOCK_IN(&f, off_again, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, off, 0), (int32_t)other);
    fixture_input_int(&f, BLOCK_PIN(&f, off_again, 0), (int32_t)other);
    fixture_commit(&f, NULL);
    const int32_t yes = 1;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, awake, &yes, sizeof(yes)));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    for (int frame = 0; frame < 3; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    }
    ASSERT_EQ(0u, runs(&f, looper));
    /*
     * Awoken and deactivated in frame 2: ManageObjectsActivity removes only
     * an object asked to leave more than to come, so it enters the list.
     */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, looper));
    fixture_end(&f);
}

TEST(engine_messages, object_delete_stops_the_object_for_good)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    fixture_install_messages(&f, message_names, 3);
    nmo_object_id_t other = fixture_create(&f, NMO_CID_3DENTITY, "Other");
    nmo_object_id_t main_in = 0, loop_in = 0;
    f.script_id = fixture_add_script(&f, "Main", &main_in);
    f.script_in = main_in;
    nmo_object_id_t looper = add_script_on(&f, other, "Looper", &loop_in);
    ASSERT_TRUE(f.script_id != 0 && looper != 0);
    fixture_begin_edit(&f);
    make_looper(&f, looper, loop_in);
    nmo_object_id_t delete = fixture_block(&f, GUID_OBJECT_DELETE, "Delete");
    nmo_object_id_t on = fixture_block(&f, GUID_ACTIVATE_OBJECT, "On");
    ASSERT_TRUE(delete != 0 && on != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, delete, 0), 1);
    fixture_link(&f, BLOCK_OUT(&f, delete, 0), BLOCK_IN(&f, on, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, delete, 0), (int32_t)other);
    fixture_input_int(&f, BLOCK_PIN(&f, on, 0), (int32_t)other);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 3; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    }
    /* Deleted in frame 1, activating it again changes nothing */
    uint64_t before = runs(&f, looper);
    ASSERT_TRUE(before <= 2u);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(before, runs(&f, looper));
    ASSERT_FALSE(nmo_engine_object_is_active(f.engine, other));
    fixture_end(&f);
}

TEST(engine_messages, send_message_to_group_reaches_the_members)
{
    for (int member = 0; member < 2; member++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        fixture_install_messages(&f, message_names, 3);
        nmo_object_id_t group = fixture_create(&f, NMO_CID_GROUP, "Members");
        ASSERT_TRUE(group != 0);
        if (member) {
            nmo_group_state_t *members = (nmo_group_state_t *)fixture_state(&f, group);
            ASSERT_NOT_NULL(members);
            nmo_ref_t *refs = NULL;
            ASSERT_EQ(NMO_OK, nmo_array_extend(&members->object_ids, 1u, (void **)&refs));
            refs[0] = nmo_ref_from_id(f.owner_id);
        }
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        nmo_object_id_t after = 0;
        add_wait(&f, MSG_A, &after);
        nmo_object_id_t send = fixture_block(&f, GUID_SEND_MESSAGE_TO_GROUP, "Send");
        ASSERT_TRUE(send != 0);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, send, 0), 0);
        fixture_input_int(&f, BLOCK_PIN(&f, send, 0), MSG_A);
        fixture_input_int(&f, BLOCK_PIN(&f, send, 1), (int32_t)group);
        if (fixture_target(&f, send) != 0) {
            fixture_input_int(&f, fixture_target(&f, send), (int32_t)f.owner_id);
        }
        fixture_commit(&f, NULL);

        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
        ASSERT_EQ(1u, runs(&f, send));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
        /* The owner waits for it: it arrives only when the owner is in the group */
        ASSERT_EQ(member ? 1u : 0u, runs(&f, after));
        fixture_end(&f);
    }
}

TEST(engine_messages, nested_groups_deliver_once_to_a_shared_deep_member)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    fixture_install_messages(&f, message_names, 3);
    nmo_object_id_t leaf = f.owner_id;
    nmo_object_id_t root = leaf, shared = 0;
    for (unsigned i = 0; i < 40; i++) {
        nmo_object_id_t group = fixture_create(&f, NMO_CID_GROUP, "Nested Group");
        nmo_group_state_t *state = fixture_state(&f, group);
        ASSERT_NOT_NULL(state);
        nmo_ref_t *members = NULL;
        ASSERT_EQ(NMO_OK, nmo_array_extend(&state->object_ids, 1, (void **)&members));
        members[0] = nmo_ref_from_id(root);
        root = group;
        if (i == 38) shared = group;
    }
    nmo_object_id_t sibling = fixture_create(&f, NMO_CID_GROUP, "Second Route");
    nmo_group_state_t *state = fixture_state(&f, sibling);
    nmo_ref_t *member = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&state->object_ids, 1, (void **)&member));
    *member = nmo_ref_from_id(shared);
    state = fixture_state(&f, root);
    ASSERT_EQ(NMO_OK, nmo_array_extend(&state->object_ids, 1, (void **)&member));
    *member = nmo_ref_from_id(sibling);

    f.script_id = fixture_add_script(&f, "Receiver", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t after = 0;
    add_wait(&f, MSG_A, &after);
    nmo_object_id_t send = fixture_block(&f, GUID_SEND_MESSAGE_TO_GROUP, "Send");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, send, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, send, 0), MSG_A);
    fixture_input_int(&f, BLOCK_PIN(&f, send, 1), (int32_t)root);
    if (fixture_target(&f, send) != 0) {
        fixture_input_int(&f, fixture_target(&f, send), (int32_t)leaf);
    }
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_block_t observer = {.engine = f.engine};
    nmo_engine_block_set_waiting_for_messages(&observer, leaf, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1, nmo_engine_block_last_frame_message_count(&observer, leaf));
    ASSERT_EQ(MSG_A, nmo_engine_block_last_frame_message_type(&observer, leaf, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(0u, runs(&f, after)); /* one-shot group waits still match direct members */
    fixture_end(&f);
}

TEST(engine_messages, wait_cannot_mark_a_behavior_waiting_on_an_unregistered_type)
{
    engine_fixture_t f;
    begin(&f);
    nmo_object_id_t after = 0;
    nmo_object_id_t wait = add_wait(&f, 3, &after);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
    ASSERT_EQ(0u, f.engine->messages.waits.count);
    int32_t node = eng_map_get(&f.engine->node_map, wait);
    ASSERT_TRUE(node >= 0);
    ASSERT_FALSE(NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[node].flags & CKBEHAVIOR_WAITSFORMESSAGE);
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, BLOCK_IN(&f, wait, 0)));

    ASSERT_EQ(3, nmo_engine_register_message_type(f.engine, "New Type"));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
    ASSERT_EQ(1u, f.engine->messages.waits.count);
    ASSERT_TRUE(NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[node].flags & CKBEHAVIOR_WAITSFORMESSAGE);
    fixture_end(&f);
}

TEST(engine_messages, resending_the_same_message_keeps_one_recipient_reference)
{
    engine_fixture_t f;
    begin(&f);
    nmo_object_id_t value = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Owned", &value));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_engine_block_t observer = {.engine = f.engine};
    nmo_engine_block_set_waiting_for_messages(&observer, f.owner_id, true);
    nmo_engine_message_t *message = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_message_create(f.engine, MSG_A, NMO_ENGINE_MESSAGE_SINGLE,
                                                f.owner_id, 0, &message));
    ASSERT_EQ(NMO_OK, nmo_engine_message_add_parameter(message, value, true));
    ASSERT_EQ(NMO_OK, nmo_engine_message_send(message));
    ASSERT_EQ(NMO_OK, nmo_engine_message_send(message));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));

    ASSERT_TRUE(message == nmo_engine_last_frame_message(f.engine, f.owner_id, 0));
    ASSERT_EQ(1, nmo_engine_block_last_frame_message_count(&observer, f.owner_id));
    ASSERT_EQ(value, nmo_engine_message_parameter(message, 0));
    nmo_engine_message_release(message);
    ASSERT_TRUE(eng_live_value_parameter(f.engine, value) != NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
    ASSERT_TRUE(eng_live_value_parameter(f.engine, value) == NULL);
    fixture_end(&f);
}

TEST(engine_messages, scriptless_beobjects_own_their_listener_counts_and_messages)
{
    engine_fixture_t f;
    begin(&f);
    nmo_object_id_t table = fixture_create(&f, NMO_CID_DATAARRAY, "Listener");
    nmo_object_id_t value = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Owned", &value));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_NULL(eng_beobject_find(f.engine, table));
    nmo_engine_block_t observer = {.engine = f.engine};
    nmo_engine_block_set_waiting_for_messages(&observer, table, true);
    nmo_engine_block_set_waiting_for_messages(&observer, table, true);
    nmo_engine_block_set_waiting_for_messages(&observer, table, false);
    ASSERT_EQ(NMO_OK, nmo_engine_send_message(f.engine, MSG_A, table, 0));
    nmo_engine_message_t *broadcast = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_message_create(f.engine, MSG_B, NMO_ENGINE_MESSAGE_BROADCAST,
                                               NMO_CID_DATAARRAY, 0, &broadcast));
    ASSERT_EQ(NMO_OK, nmo_engine_message_add_parameter(broadcast, value, true));
    ASSERT_EQ(NMO_OK, nmo_engine_message_send(broadcast));
    nmo_engine_message_release(broadcast);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1.0f));
    ASSERT_EQ(2, nmo_engine_block_last_frame_message_count(&observer, table));
    ASSERT_EQ(MSG_A, nmo_engine_block_last_frame_message_type(&observer, table, 0));
    ASSERT_EQ(MSG_B, nmo_engine_block_last_frame_message_type(&observer, table, 1));
    ASSERT_TRUE(eng_live_value_parameter(f.engine, value) != NULL);
    nmo_engine_block_set_waiting_for_messages(&observer, table, false);
    nmo_engine_block_set_waiting_for_messages(&observer, table, false);
    ASSERT_EQ(0u, f.engine->messages.listeners.count);
    nmo_engine_destroy_object(f.engine, table);
    ASSERT_EQ(0, nmo_engine_block_last_frame_message_count(&observer, table));
    ASSERT_TRUE(eng_live_value_parameter(f.engine, value) == NULL);
    fixture_end(&f);
}

TEST(engine_messages, final_release_uses_live_delete_policy_and_only_attached_slots)
{
    engine_fixture_t f;
    begin(&f);
    nmo_object_id_t shared = 0, removed = 0, duplicate = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Shared", &shared));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Removed", &removed));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Duplicate", &duplicate));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_engine_message_t *first = NULL, *second = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_message_create(f.engine, -1, NMO_ENGINE_MESSAGE_SINGLE,
                                                f.owner_id, 0, &first));
    ASSERT_EQ(NMO_OK, nmo_engine_message_create(f.engine, MSG_A, NMO_ENGINE_MESSAGE_SINGLE,
                                                f.owner_id, 0, &second));
    ASSERT_EQ(NMO_OK, nmo_engine_message_add_parameter(first, shared, true));
    ASSERT_EQ(NMO_OK, nmo_engine_message_add_parameter(second, shared, false));
    ASSERT_EQ(NMO_OK, nmo_engine_message_add_parameter(first, removed, true));
    ASSERT_EQ(NMO_OK, nmo_engine_message_remove_parameter(first, removed));
    ASSERT_EQ(NMO_OK, nmo_engine_message_add_parameter(first, duplicate, true));
    ASSERT_EQ(NMO_OK, nmo_engine_message_add_parameter(first, duplicate, true));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_engine_message_send(first));
    ASSERT_EQ(3u, nmo_engine_message_parameter_count(first));
    nmo_engine_message_release(first);
    ASSERT_TRUE(eng_live_value_parameter(f.engine, shared) != NULL);
    ASSERT_TRUE(eng_live_value_parameter(f.engine, removed) != NULL);
    ASSERT_TRUE(eng_live_value_parameter(f.engine, duplicate) == NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_message_add_parameter(second, shared, true));
    ASSERT_EQ(NMO_OK, nmo_engine_message_send(second));
    nmo_engine_message_release(second);
    ASSERT_TRUE(eng_live_value_parameter(f.engine, shared) != NULL);
    /* Reset runs the Message Manager even without a Level's initial state. */
    ASSERT_EQ(NMO_ERR_NOT_SUPPORTED, nmo_engine_reset(f.engine));
    ASSERT_TRUE(eng_live_value_parameter(f.engine, shared) == NULL);
    fixture_end(&f);
}

typedef struct gate_messages {
    int32_t type[4];
    size_t count;
} gate_messages_t;

static void gate_received(const nmo_engine_event_t *event, void *user_data)
{
    gate_messages_t *log = user_data;
    if (event->kind == NMO_ENGINE_EVENT_MESSAGE_RECEIVED) {
        if (log->count < 4) log->type[log->count] = event->result;
        log->count++;
    }
}

/* A queued switch message releases a waiting graph. The graph copies the gate
 * on the following frame. Both the delivery order and the new identity matter
 * when continuing this sequence from a checkpoint. */
static void replay_gate(bool restore, nmo_object_id_t *expected_copy)
{
    engine_fixture_t f;
    begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
    if (restore) f.region_capacity = 8u * 1024u * 1024u;
#else
    (void)restore;
#endif
    nmo_object_id_t gate = fixture_create(&f, NMO_CID_3DENTITY, "Gate");
    nmo_object_id_t after_a, after_b;
    add_wait(&f, MSG_A, &after_a);
    add_wait(&f, MSG_B, &after_b);
    nmo_object_id_t copy = fixture_block(&f, GUID_OBJECT_COPY, "Open Gate");
    fixture_link(&f, BLOCK_OUT(&f, after_a, 0), BLOCK_IN(&f, copy, 0), 0);
    fixture_input_value(&f, BLOCK_PIN(&f, copy, 1), &gate, sizeof(gate));
    fixture_commit(&f, NULL);
    gate_messages_t log = {0};
    nmo_engine_set_trace(f.engine, gate_received, &log);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(NMO_OK, nmo_engine_send_message(f.engine, MSG_B, f.owner_id, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_send_message(f.engine, MSG_A, f.owner_id, 0));
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_t *root = NULL;
    if (restore) {
        root = nmo_region_image_create(f.engine->runtime_region);
        ASSERT_NOT_NULL(root);
    }
#endif
    for (int attempt = 0; attempt < (restore ? 3 : 1); ++attempt) {
        log.count = 0;
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_EQ(2u, log.count);
        ASSERT_EQ(MSG_B, log.type[0]);
        ASSERT_EQ(MSG_A, log.type[1]);
        ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, f.script_id));
        ASSERT_EQ(0u, runs(&f, copy));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_EQ(1u, runs(&f, copy));
        ASSERT_EQ(1u, runs(&f, after_b));
        ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, f.script_id));
        nmo_object_id_t id = 0;
        read_value(&f, BLOCK_POUT(&f, copy, 0), &id, sizeof(id));
        ASSERT_TRUE(id != 0 && id != gate);
        ASSERT_STR_EQ("Gate", nmo_engine_object_name(f.engine, id));
        if (*expected_copy == 0) *expected_copy = id;
        ASSERT_EQ(*expected_copy, id);
#ifdef NMO_HAS_CHECKPOINTS
        if (restore) {
            ASSERT_EQ(NMO_OK, eng_destroy_objects(f.engine, &id, 1, NULL));
            ASSERT_EQ(0u, nmo_engine_object_class(f.engine, id));
            ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, root));
            ASSERT_EQ(0u, nmo_engine_object_class(f.engine, id));
            ASSERT_EQ(0u, runs(&f, copy));
            ASSERT_STR_EQ("Gate", nmo_engine_object_name(f.engine, gate));
        }
#endif
    }
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_destroy(root);
#endif
    fixture_end(&f);
}

TEST(engine_messages, gate_replay_preserves_delivery_order_and_copy_identity)
{
    nmo_object_id_t expected_copy = 0;
    replay_gate(false, &expected_copy);
    replay_gate(false, &expected_copy);
}

#ifdef NMO_HAS_CHECKPOINTS
TEST(engine_messages, restored_gate_graph_clones_and_deletes_with_the_same_id)
{
    nmo_object_id_t expected_copy = 0;
    replay_gate(false, &expected_copy);
    replay_gate(true, &expected_copy);
}
#endif

#ifdef NMO_HAS_CHECKPOINTS
TEST(engine_messages, created_object_document_and_next_id_follow_the_branch)
{
    engine_fixture_t f;
    begin(&f);
    f.region_capacity = 8u * 1024u * 1024u;
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_memory_region_t *region = f.engine->runtime_region;
    nmo_region_image_t *root = nmo_region_image_create(region);
    ASSERT_NOT_NULL(root);
    nmo_object_id_t expected_id = 0, expected_next = 0;
    for (int branch = 0; branch < 2; ++branch) {
        nmo_object_id_t gate = eng_create_object(f.engine, NMO_CID_3DENTITY, "Gate");
        ASSERT_TRUE(gate != 0);
        ASSERT_STR_EQ("Gate", nmo_engine_object_name(f.engine, gate));
        if (branch == 0) expected_id = gate;
        ASSERT_EQ(expected_id, gate);
        nmo_region_image_t *created = nmo_region_image_create(region);
        ASSERT_NOT_NULL(created);
        ASSERT_EQ(NMO_OK, eng_destroy_objects(f.engine, &gate, 1, NULL));
        ASSERT_EQ(0u, nmo_engine_object_class(f.engine, gate));
        nmo_object_id_t next = eng_create_object(f.engine, NMO_CID_GROUP, "Following");
        ASSERT_TRUE(next != gate && next != 0);
        if (branch == 0) expected_next = next;
        ASSERT_EQ(expected_next, next);
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, created));
        ASSERT_STR_EQ("Gate", nmo_engine_object_name(f.engine, gate));
        ASSERT_EQ(0u, nmo_engine_object_class(f.engine, next));
        ASSERT_EQ(next, eng_create_object(f.engine, NMO_CID_GROUP, "Sibling"));
        ASSERT_STR_EQ("Sibling", nmo_engine_object_name(f.engine, next));
        nmo_region_image_destroy(created);
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, root));
        ASSERT_EQ(0u, nmo_engine_object_class(f.engine, gate));
        ASSERT_EQ(0u, nmo_engine_object_class(f.engine, next));
    }
    nmo_region_image_destroy(root);
    fixture_end(&f);
}

TEST(engine_messages, restore_resumes_waits_with_the_captured_queue)
{
    engine_fixture_t f;
    begin(&f);
    f.region_capacity = 1024u * 1024u;
    nmo_object_id_t after_a, after_b;
    add_wait(&f, MSG_A, &after_a);
    add_wait(&f, MSG_B, &after_b);
    fixture_commit(&f, NULL);
    gate_messages_t log = {0};
    nmo_engine_set_trace(f.engine, gate_received, &log);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(NMO_OK, nmo_engine_send_message(f.engine, MSG_B, f.owner_id, 0));
    nmo_region_image_t *root = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(root);
    uint64_t frame = nmo_engine_frame(f.engine);
    for (int branch = 0; branch < 3; ++branch) {
        if (branch > 0) ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, root));
        ASSERT_EQ(frame, nmo_engine_frame(f.engine));
        ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, f.script_id));
        ASSERT_EQ(0u, runs(&f, after_a));
        ASSERT_EQ(0u, runs(&f, after_b));
        ASSERT_EQ(-1, nmo_engine_message_type(f.engine, "Branch message"));
        ASSERT_EQ(3, nmo_engine_register_message_type(f.engine, "Branch message"));
        log.count = 0;
        if (branch != 1) {
            ASSERT_EQ(NMO_OK, nmo_engine_send_message(f.engine, MSG_A, f.owner_id, 0));
        }
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_EQ(branch == 1 ? 1u : 2u, log.count);
        ASSERT_EQ(MSG_B, log.type[0]);
        if (branch != 1) ASSERT_EQ(MSG_A, log.type[1]);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_EQ(branch == 1 ? 0u : 1u, runs(&f, after_a));
        ASSERT_EQ(1u, runs(&f, after_b));
    }
    nmo_region_image_destroy(root);
    fixture_end(&f);
}
#endif

TEST_MAIN_BEGIN()
#ifdef NMO_HAS_CHECKPOINTS
REGISTER_TEST(engine_messages, restored_gate_graph_clones_and_deletes_with_the_same_id);
REGISTER_TEST(engine_messages, created_object_document_and_next_id_follow_the_branch);
REGISTER_TEST(engine_messages, restore_resumes_waits_with_the_captured_queue);
#endif
REGISTER_TEST(engine_messages, gate_replay_preserves_delivery_order_and_copy_identity);
REGISTER_TEST(engine_messages, resending_the_same_message_keeps_one_recipient_reference);
REGISTER_TEST(engine_messages, scriptless_beobjects_own_their_listener_counts_and_messages);
REGISTER_TEST(engine_messages, final_release_uses_live_delete_policy_and_only_attached_slots);
REGISTER_TEST(engine_messages, wait_cannot_mark_a_behavior_waiting_on_an_unregistered_type);
REGISTER_TEST(engine_messages, nested_groups_deliver_once_to_a_shared_deep_member);
REGISTER_TEST(engine_messages, sent_message_ends_the_wait_in_the_next_frame);
REGISTER_TEST(engine_messages, waiting_keeps_the_script_active_until_the_message_comes);
REGISTER_TEST(engine_messages, broadcast_reaches_waiters_of_the_class);
REGISTER_TEST(engine_messages, switch_on_message_sees_last_frame_messages);
REGISTER_TEST(engine_messages, execute_script_waits_for_the_script_to_finish);
REGISTER_TEST(engine_messages, deactivate_script_stops_another_script);
REGISTER_TEST(engine_messages, deactivated_object_skips_its_scripts);
REGISTER_TEST(engine_messages, activate_object_can_start_all_its_scripts);
REGISTER_TEST(engine_messages, call_script_runs_the_script_now);
REGISTER_TEST(engine_messages, activate_script_can_awake_an_inactive_owner);
REGISTER_TEST(engine_messages, object_deactivated_in_the_frame_it_awakes_still_runs);
REGISTER_TEST(engine_messages, object_delete_stops_the_object_for_good);
REGISTER_TEST(engine_messages, send_message_to_group_reaches_the_members);
TEST_MAIN_END()

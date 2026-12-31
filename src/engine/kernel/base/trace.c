/* The engine's owner thread and its trace of events (nmo_engine_set_trace()) */
#include "platform/nmo_platform.h"
#include "../../engine_internal.h"

/* Each live thread has its own address. The engine never dereferences it. */
static NMO_THREAD_LOCAL unsigned char engine_thread_token;

bool eng_engine_on_owner_thread(const nmo_engine_t *engine)
{
    return engine->owner_thread == (uintptr_t)&engine_thread_token;
}

void eng_engine_take_thread(nmo_engine_t *engine)
{
    engine->owner_thread = (uintptr_t)&engine_thread_token;
}

/* Full-frame operations share one boundary. Play/pause may also run inside
 * callbacks. Destruction uses the narrower busy check while shutting down. */
bool eng_engine_busy(const nmo_engine_t *engine)
{
    return engine->callback_depth || engine->stepping || engine->resetting ||
           engine->owner_change_depth || engine->dynamic.preparing_delete;
}

bool eng_engine_live(const nmo_engine_t *engine)
{
    return eng_engine_on_owner_thread(engine) && !engine->ending && !engine->shutdown_requested;
}

bool eng_engine_idle(const nmo_engine_t *engine)
{
    return eng_engine_live(engine) && !eng_engine_busy(engine) &&
           !engine->saving && !engine->manager_changing;
}

void nmo_engine_set_trace_events(nmo_engine_t *engine, uint64_t events)
{
    if (engine && eng_engine_on_owner_thread(engine)) engine->trace_events = events;
}

uint64_t nmo_engine_block_executions(const nmo_engine_t *engine)
{
    return engine ? engine->block_executions : 0;
}

void eng_emit(nmo_engine_t *engine, nmo_engine_event_kind_t kind, int32_t node,
              nmo_object_id_t object_id, int32_t result)
{
    bool trace = engine->trace && (unsigned)kind < 64 &&
                 (engine->trace_events & (UINT64_C(1) << (unsigned)kind));
    bool observe = engine->activity_observer && (kind == NMO_ENGINE_EVENT_MESSAGE_SENT ||
                                                  kind == NMO_ENGINE_EVENT_UNKNOWN_BLOCK);
    if (!trace && !observe && engine->options.fail_on == 0) {
        return;
    }
    nmo_engine_event_t event = {
        .kind = kind,
        .frame = engine->frame,
        .time = engine->frame_start_time,
        .behavior_id = node >= 0 ? NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].id : 0,
        .object_id = object_id,
        .result = result,
        .depth = node >= 0 ? NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].depth : 0,
    };
    uint64_t fail_on = 0;
    switch (kind) {
    case NMO_ENGINE_EVENT_UNKNOWN_BLOCK:
        fail_on = NMO_ENGINE_FAIL_UNKNOWN_BLOCK;
        break;
    case NMO_ENGINE_EVENT_INFINITE_LOOP:
        fail_on = NMO_ENGINE_FAIL_INFINITE_LOOP;
        break;
    case NMO_ENGINE_EVENT_OPERATION:
        fail_on = result != NMO_OK ? NMO_ENGINE_FAIL_OPERATION_ERROR : 0;
        break;
    case NMO_ENGINE_EVENT_EXECUTE:
        if (result == NMO_ENGINE_BR_INFINITELOOP) {
            fail_on = NMO_ENGINE_FAIL_INFINITE_LOOP;
        } else if (result != NMO_ENGINE_BR_OK && result != NMO_ENGINE_BR_ACTIVATENEXTFRAME) {
            fail_on = NMO_ENGINE_FAIL_BLOCK_ERROR;
        }
        break;
    default:
        break;
    }
    if (!engine->failed && (engine->options.fail_on & fail_on) != 0) {
        engine->failed = true;
        engine->failure = event;
    }
    if (trace || observe) {
        eng_enter_callback_scope(engine);
        (trace ? engine->trace : engine->activity_observer)(&event, engine->trace_user_data);
        eng_leave_callback_scope(engine);
    }
}

/**
 * @file streaming.c
 * @brief Ports of the Logics/Streaming and Logics/Synchro building blocks.
 *
 * Each function does what the block's function in Logics.dll does (the
 * reference is the Ballanced source of the blocks, or the DLL where they
 * differ).
 */

#include "../../block_util.h"
#include "logics.h"

#include "core/nmo_allocator.h"
#include "core/nmo_allocator_util.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "engine/sdk/nmo_engine_object.h"
#include "type/nmo_type_guids.h"

#include <stdio.h>
#include <string.h>

/* ---- Logics/Streaming ---- */

static int bb_binary_switch(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    int32_t condition = bb_input_int(b, 0, 1);
    bb_activate_output(b, condition ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

static int bb_nop(nmo_engine_block_t *b)
{
    for (int i = 0; i < nmo_engine_block_input_count(b); i++) {
        bb_deactivate_input(b, i);
    }
    for (int i = 0; i < nmo_engine_block_output_count(b); i++) {
        bb_activate_output(b, i);
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_parameter_selector(nmo_engine_block_t *b)
{
    for (int i = 0; i < nmo_engine_block_input_count(b); i++) {
        if (bb_input_active(b, i)) {
            bb_deactivate_input(b, i);
            nmo_engine_block_copy_input_to_output(b, i, 0);
            break;
        }
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_switch_on_parameter(nmo_engine_block_t *b)
{
    size_t tester_size = 0;
    nmo_guid_t tester_type = nmo_engine_block_input_parameter_type(b, 0);
    const void *tester = nmo_engine_block_input_data(b, 0, &tester_size);
    float epsilon = 0.0f;
    nmo_engine_block_get_local_value(b, 0, &epsilon, sizeof(epsilon));
    bool from_float = nmo_engine_parameter_type_is_derived_from(nmo_engine_block_engine(b), tester_type, CKPGUID_FLOAT);

    for (int i = 1; tester != NULL && i < nmo_engine_block_input_parameter_count(b); i++) {
        if (!nmo_guid_equals(nmo_engine_block_input_parameter_type(b, i), tester_type)) {
            continue;
        }
        size_t size = 0;
        const void *value = nmo_engine_block_input_data(b, i, &size);
        if (value == NULL) {
            continue;
        }
        bool match;
        if (from_float && epsilon != 0.0f && size >= sizeof(float) &&
            tester_size >= sizeof(float)) {
            float t, p;
            memcpy(&t, tester, sizeof(t));
            memcpy(&p, value, sizeof(p));
            match = p >= t - epsilon && p < t + epsilon;
        } else if (nmo_guid_equals(tester_type, CKPGUID_STRING)) {
            match = memchr(value, '\0', size) != NULL && memchr(tester, '\0', tester_size) != NULL &&
                    strcmp((const char *)value, (const char *)tester) == 0;
        } else if (nmo_guid_equals(tester_type, CKPGUID_BOOL)) {
            int32_t t = 0, p = 0;
            memcpy(&t, tester, tester_size < sizeof(t) ? tester_size : sizeof(t));
            memcpy(&p, value, size < sizeof(p) ? size : sizeof(p));
            match = (t != 0) == (p != 0);
        } else {
            match = size >= tester_size && memcmp(value, tester, tester_size) == 0;
        }
        if (match) {
            bb_deactivate_input(b, 0);
            bb_activate_output(b, i);
            return NMO_ENGINE_BR_OK;
        }
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Sequencer2 (version > 1.0): Reset, In; Exit Reset, Out 1.. */
static int bb_sequencer(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        int32_t current = bb_output_int(b, 0) + 1;
        if (current >= nmo_engine_block_output_count(b) - 1) {
            current = 0;
        }
        bb_set_output_int(b, 0, current);
        bb_activate_output(b, current + 1);
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_set_output_int(b, 0, -1);
        bb_activate_output(b, 0);
    }
    return NMO_ENGINE_BR_OK;
}

/* Sequencer (version 1.0): In, Reset; the count is a local. */
static int bb_sequencer_v1(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        int32_t current = bb_local_int(b, 0, 0);
        bb_activate_output(b, current);
        if (++current >= nmo_engine_block_output_count(b)) {
            current = 0;
        }
        bb_set_local_int(b, 0, current);
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_set_local_int(b, 0, 1);
        bb_activate_output(b, 0);
    }
    return NMO_ENGINE_BR_OK;
}

static int cb_sequencer(nmo_engine_block_t *b, uint32_t message)
{
    bool v2 = nmo_engine_block_version(b) > 0x00010000u;
    if (message == NMO_ENGINE_MSG_RESET) {
        if (v2) {
            bb_set_output_int(b, 0, -1);
        } else {
            bb_set_local_int(b, 0, 0);
        }
    } else if (message == NMO_ENGINE_MSG_LOAD) {
        nmo_engine_block_set_function_intrinsic(b, v2 ? bb_sequencer : bb_sequencer_v1,
            NMO_ENGINE_BLOCK_NO_GRAPH_STATE_READ,
            v2 ? NMO_ENGINE_INTRINSIC_SEQUENCER_V2 : NMO_ENGINE_INTRINSIC_SEQUENCER_V1);
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_binary_memory(nmo_engine_block_t *b)
{
    int32_t k;
    if (bb_input_active(b, 0)) {
        k = 1;
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    } else {
        k = 0;
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
    }
    bb_set_output_int(b, 0, k);
    return NMO_ENGINE_BR_OK;
}

static int bb_wait_for_all(nmo_engine_block_t *b)
{
    int count = nmo_engine_block_input_count(b);
    for (int a = 0; a < count; a++) {
        if (!bb_input_active(b, a)) {
            return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
        }
    }
    for (int a = 0; a < count; a++) {
        bb_deactivate_input(b, a);
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* StreamingEventV2: an input fires its output once until it is seen inactive. */
static int bb_streaming_event(nmo_engine_block_t *b)
{
    int32_t lao = bb_local_int(b, 0, 0);
    int count = nmo_engine_block_input_count(b);
    for (int i = 0; i < count && i < 32; i++) {
        if (bb_input_active(b, i)) {
            bb_deactivate_input(b, i);
            if (!(lao & (1 << i))) {
                lao |= 1 << i;
                bb_set_output_int(b, 0, i);
                bb_activate_output(b, i);
            }
        } else {
            lao &= ~(1 << i);
        }
    }
    bb_set_local_int(b, 0, lao);
    return NMO_ENGINE_BR_OK;
}

static int bb_streaming_event_v1(nmo_engine_block_t *b)
{
    int32_t lao = bb_output_int(b, 0);
    for (int i = 0; i < nmo_engine_block_input_count(b); i++) {
        if (bb_input_active(b, i)) {
            bb_deactivate_input(b, i);
            if (lao != i) {
                bb_set_output_int(b, 0, i);
                bb_activate_output(b, i);
                break;
            }
        }
    }
    return NMO_ENGINE_BR_OK;
}

static int cb_streaming_event(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD && nmo_engine_block_version(b) < 0x00020000u) {
        nmo_engine_block_set_function_intrinsic(b, bb_streaming_event_v1, 0, NMO_ENGINE_INTRINSIC_STREAM_V1);
    }
    if (message == NMO_ENGINE_MSG_LOAD || message == NMO_ENGINE_MSG_RESET) {
        bb_set_output_int(b, 0, -1);
        bb_set_local_int(b, 0, 0);
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_keep_active(nmo_engine_block_t *b)
{
    int count = nmo_engine_block_input_count(b);
    if (bb_input_active(b, 0)) {
        bb_set_local_int(b, 1, 0);
        for (int a = 0; a < count; a++) {
            bb_deactivate_input(b, a);
        }
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    if (!bb_local_int(b, 0, 0)) {
        for (int a = 1; a < count; a++) {
            if (bb_input_active(b, a)) {
                bb_activate_output(b, a);
            }
        }
    } else {
        int32_t last = bb_local_int(b, 1, 0);
        for (int a = 1; a < count; a++) {
            if (bb_input_active(b, a) && a != last) {
                bb_deactivate_input(b, last);
                last = a;
                bb_set_local_int(b, 1, last);
                break;
            }
        }
        bb_activate_output(b, last);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static int bb_one_at_a_time(nmo_engine_block_t *b)
{
    int a = 1, count = nmo_engine_block_input_count(b);
    for (; a < count; a++) {
        if (bb_input_active(b, a)) {
            bb_set_local_int(b, 0, a);
            break;
        }
    }
    for (; a < count; a++) {
        bb_deactivate_input(b, a);
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        bb_activate_output(b, bb_local_int(b, 0, 0));
    }
    return NMO_ENGINE_BR_OK;
}

static int cb_one_at_a_time(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_RESET) {
        bb_set_local_int(b, 0, 0);
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_all_but_one(nmo_engine_block_t *b)
{
    int count = nmo_engine_block_input_count(b);
    for (int a = 0; a < count; a++) {
        if (!bb_input_active(b, a)) {
            continue;
        }
        bb_deactivate_input(b, a);
        for (int o = 0; o < count; o++) {
            if (o != a) {
                bb_activate_output(b, o);
            }
        }
    }
    return NMO_ENGINE_BR_OK;
}

static int cb_match_outputs(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_EDITED) return NMO_ENGINE_BR_OK;
    int count = nmo_engine_block_input_count(b);
    int outputs = nmo_engine_block_output_count(b);
    const int original = outputs;
    while (outputs < count) {
        char name[32];
        snprintf(name, sizeof(name), "Out %d", outputs);
        if (!nmo_engine_block_append_output(b, name)) {
            while (outputs > original) nmo_engine_block_remove_output(b, (uint32_t)--outputs);
            return NMO_ENGINE_BR_GENERICERROR;
        }
        outputs++;
    }
    while (outputs > count) nmo_engine_block_remove_output(b, (uint32_t)--outputs);
    return NMO_ENGINE_BR_OK;
}

static int bb_random_switch(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bool forbid_twice = bb_local_int(b, 0, 0) != 0;
    int32_t old_out = forbid_twice ? bb_local_int(b, 1, 0) : -1;
    int count = nmo_engine_block_input_parameter_count(b);
    float local[8];
    nmo_allocator_t *allocator = nmo_engine_get_allocator(nmo_engine_block_engine(b));
    float *coefficients = count <= (int)(sizeof(local) / sizeof(*local)) ? local
        : nmo_alloc(allocator, (size_t)count * sizeof(*coefficients), _Alignof(float));
    if (coefficients == NULL) return NMO_ENGINE_BR_GENERICERROR;
    float sum = 0.0f;
    for (int c = 0; c < count; c++) {
        if (c != old_out) {
            coefficients[c] = bb_input_float(b, c, 1.0f);
            sum += coefficients[c];
        }
    }
    float res = sum * (float)(nmo_engine_block_random(b) * 32768.0) / 32767.0f;
    sum = 0.0f;
    for (int c = 0; c < count; c++) {
        if (c == old_out) {
            continue;
        }
        sum += coefficients[c];
        if (res <= sum) {
            bb_activate_output(b, c);
            if (forbid_twice) {
                bb_set_local_int(b, 1, c);
            }
            break;
        }
    }
    if (coefficients != local) nmo_free(allocator, coefficients);
    return NMO_ENGINE_BR_OK;
}

static int cb_random_switch(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_EDITED) return NMO_ENGINE_BR_OK;
    int outputs = nmo_engine_block_output_count(b);
    int pins = nmo_engine_block_input_parameter_count(b);
    while (pins < outputs) {
        char name[32];
        snprintf(name, sizeof(name), "Coef %d", pins);
        if (!nmo_engine_block_insert_parameter(b, NMO_ENGINE_PARAMETER_INPUT, (uint32_t)pins, CKPGUID_FLOAT, name, false)) {
            return NMO_ENGINE_BR_GENERICERROR;
        }
        pins++;
    }
    while (pins > outputs) nmo_engine_block_remove_parameter(b, NMO_ENGINE_PARAMETER_INPUT, (uint32_t)--pins);
    return NMO_ENGINE_BR_OK;
}

/* While: Loop Out while Condition holds, else Out */
static int bb_while(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
    } else if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
    }
    bb_activate_output(b, bb_input_int(b, 0, 1) != 0 ? 1 : 0);
    return NMO_ENGINE_BR_OK;
}

/* Bool Event: Change Detected when Value differs from the one In saw last; Reset forgets it */
static int bb_bool_event(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_set_local_int(b, 0, 0);
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        int32_t value = bb_input_int(b, 0, 0);
        bb_activate_output(b, value != bb_local_int(b, 0, 0) ? 0 : 1);
        bb_set_local_int(b, 0, value);
    }
    return NMO_ENGINE_BR_OK;
}

/* Specific Bool Event: which way Value went since In saw it last */
static int bb_specific_bool_event(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_set_local_int(b, 0, 0);
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        int32_t value = bb_input_int(b, 0, 0), old = bb_local_int(b, 0, 0);
        if (old && !value) {
            bb_activate_output(b, 0);
        } else if (!old && value) {
            bb_activate_output(b, 1);
        } else if (old && value) {
            bb_activate_output(b, 2);
        } else {
            bb_activate_output(b, 3);
        }
        bb_set_local_int(b, 0, value);
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * Trigger Event: Activate the first frame In is active, then stay active while
 * it is; Deactivate the frame it is not.
 */
static int bb_trigger_event(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 0)) {
        if (!bb_local_int(b, 0, 0)) {
            bb_activate_output(b, 0);
            bb_set_local_int(b, 0, 1);
        }
        bb_deactivate_input(b, 0);
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    bb_activate_output(b, 1);
    bb_set_local_int(b, 0, 0);
    return NMO_ENGINE_BR_OK;
}

/* TriggerEventCallBack, Specific Bool Event's too: the state is false again */
static int cb_trigger_event(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD || message == NMO_ENGINE_MSG_RESET) {
        bb_set_local_int(b, 0, 0);
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * Priority: the lowest active input at or below the priority reached opens its
 * output and becomes the priority; the inputs up to it are consumed. Reset
 * (input 0) lowers the priority to 0.
 */
static int bb_priority(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 0)) {
        bb_set_local_int(b, 0, 0);
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    int32_t stop = bb_local_int(b, 0, 0);
    int a = nmo_engine_block_input_count(b) - 1;
    for (; a >= stop; --a) {
        if (bb_input_active(b, a)) {
            bb_activate_output(b, a);
            break;
        }
    }
    if (a < stop) {
        a = stop;
    }
    for (int i = 0; i <= a; i++) {
        bb_deactivate_input(b, i);
    }
    bb_set_local_int(b, 0, a);
    return NMO_ENGINE_BR_OK;
}

static int cb_priority(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD || message == NMO_ENGINE_MSG_RESET) {
        bb_set_local_int(b, 0, 0);
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * FIFO and LIFO: the inputs past Unstack are stored, up to the Stack Size
 * setting (local 2), in the buffer of local 0, the count in local 1; Unstack
 * opens its output and the output of the first stored (FIFO) or the last
 * (LIFO), which leaves the store.
 */
static int stack_step(nmo_engine_block_t *b, bool fifo)
{
    int count = nmo_engine_block_input_count(b);
    if (count != nmo_engine_block_output_count(b)) {
        return NMO_ENGINE_BR_GENERICERROR; /* throw "Wrong number of Input/Output" */
    }
    int32_t max_size = bb_local_int(b, 2, 256);
    size_t bytes = 0;
    const void *buffer = nmo_engine_block_local_data(b, 0, &bytes, NULL);
    size_t buffer_size = buffer != NULL ? bytes / sizeof(int32_t) : 0;
    if (max_size < 0 || (size_t)max_size > buffer_size) {
        max_size = buffer_size <= INT32_MAX ? (int32_t)buffer_size : INT32_MAX;
    }
    int32_t sp = bb_local_int(b, 1, 0);
    for (int a = 1; a < count; a++) {
        if (bb_input_active(b, a)) {
            bb_deactivate_input(b, a);
            if (sp >= 0 && sp < max_size) {
                int32_t input = a;
                nmo_engine_block_set_local_bytes(b, 0, (size_t)sp * sizeof(input), &input, sizeof(input));
                sp++;
                bb_set_local_int(b, 1, sp);
            }
        }
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        if (sp > 0) {
            sp--;
            bb_set_local_int(b, 1, sp);
            const int32_t *stack = nmo_engine_block_local_data(b, 0, &bytes, NULL);
            if (stack == NULL || (size_t)sp >= bytes / sizeof(*stack)) return NMO_ENGINE_BR_OK;
            if (fifo) {
                bb_activate_output(b, stack[0]);
                nmo_engine_block_set_local_bytes(b, 0, 0, stack + 1, (size_t)sp * sizeof(*stack));
            } else {
                bb_activate_output(b, stack[sp]);
            }
        }
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_fifo(nmo_engine_block_t *b) { return stack_step(b, true); }

static int bb_lifo(nmo_engine_block_t *b) { return stack_step(b, false); }

/* FIFOCallBack, LIFOCallBack: an empty buffer of Stack Size entries */
static int cb_stack(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_EDITED) return cb_match_outputs(b, message);
    if (message != NMO_ENGINE_MSG_LOAD && message != NMO_ENGINE_MSG_CREATE &&
        message != NMO_ENGINE_MSG_SETTINGSEDITED) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_allocator_t *alloc = nmo_engine_host_allocator(nmo_engine_block_engine(b));
    int32_t max_size = bb_local_int(b, 2, 8);
    if (max_size < 0 || (uint32_t)max_size > UINT32_MAX / sizeof(int32_t))
        return NMO_ENGINE_BR_PARAMETERERROR;
    size_t size = (size_t)max_size * sizeof(int32_t);
    void *zeros = size > 0 ? nmo_alloc_zeroed_array(alloc, 1u, size, 0u) : NULL;
    if (size && !zeros) return NMO_ENGINE_BR_GENERICERROR;
    nmo_status_t rc = size ? nmo_engine_block_set_local_value(b, 0, zeros, size)
                           : nmo_engine_block_clear_local(b, 0);
    nmo_free(alloc, zeros);
    if (rc != NMO_OK) return NMO_ENGINE_BR_GENERICERROR;
    return bb_set_local_int(b, 1, 0) == NMO_OK
        ? NMO_ENGINE_BR_OK : NMO_ENGINE_BR_GENERICERROR;
}

/* Stop & Go (StreamingNOT): Out the first frame In is no longer active */
static int bb_stop_and_go(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* ---- Logics/Synchro ---- */

/*
 * Rendezvous: the target waits until all the rendezvous' waiters arrived;
 * Number already arrived is the count before its own arrival. The original
 * throws without a rendezvous.
 */
static int bb_rendezvous(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OK;
    }
    bb_deactivate_input(b, 0);
    nmo_object_id_t rendezvous = nmo_engine_block_get_input_object(b, 0);
    bool passed = false;
    if (nmo_engine_block_rendezvous(b, rendezvous, target, 0, &passed) != NMO_OK) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    if (passed) {
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* Enter Critical Section: the target waits until it is alone in the section */
static int bb_enter_critical_section(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OK;
    }
    bb_deactivate_input(b, 0);
    nmo_object_id_t section = nmo_engine_block_get_input_object(b, 0);
    bool passed = false;
    if (nmo_engine_critical_section(nmo_engine_block_engine(b), section, target, true, &passed) != NMO_OK) {
        return NMO_ENGINE_BR_OK;
    }
    if (passed) {
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* Leave Critical Section: the target leaves it (the original throws without a section) */
static int bb_leave_critical_section(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OK;
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t section = nmo_engine_block_get_input_object(b, 0);
    bool passed = false;
    if (nmo_engine_critical_section(nmo_engine_block_engine(b), section, target, false, &passed) != NMO_OK) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t logics_streaming_blocks[] = {
    {NMO_GUID_INIT(0xeb506901, 0x984afccc), "Binary Switch", bb_binary_switch, NULL, NULL},
    {NMO_GUID_INIT(0x302561c4, 0x0d282980), "Nop", bb_nop, NULL, NULL},
    {NMO_GUID_INIT(0x63eb2b0c, 0x27e2767e), "Parameter Selector", bb_parameter_selector, NULL, NULL},
    {NMO_GUID_INIT(0x4c42aace, 0x1da45635), "Switch On Parameter", bb_switch_on_parameter, NULL, NULL},
    {NMO_GUID_INIT(0x42530844, 0x257b6053), "Sequencer", bb_sequencer, cb_sequencer, NULL},
    {NMO_GUID_INIT(0xd02d67dd, 0x10211fdd), "Binary Memory", bb_binary_memory, NULL, NULL},
    {NMO_GUID_INIT(0xc044a999, 0xfdfefaf7), "Wait For All", bb_wait_for_all, NULL, NULL},
    {NMO_GUID_INIT(0x1f0b52bf, 0x4c3342dd), "Streaming Event", bb_streaming_event, cb_streaming_event,
     NULL},
    {NMO_GUID_INIT(0x7160133a, 0x1f2532fe), "Keep Active", bb_keep_active, cb_match_outputs, NULL},
    {NMO_GUID_INIT(0x271b61af, 0x41b44d43), "One At A Time", bb_one_at_a_time, cb_one_at_a_time, NULL},
    {NMO_GUID_INIT(0x7ebc16ce, 0x75ba1301), "All But One", bb_all_but_one, cb_match_outputs, NULL},
    {NMO_GUID_INIT(0x79d72fde, 0x2e9d0912), "Random Switch", bb_random_switch, cb_random_switch, NULL},
    {NMO_GUID_INIT(0x010015a6, 0xef597665), "While", bb_while, NULL, NULL},
    {NMO_GUID_INIT(0xfefefefe, 0xfefefefe), "Bool Event", bb_bool_event, NULL, NULL},
    {NMO_GUID_INIT(0xe5f22514, 0x12dfffee), "Specific Bool Event", bb_specific_bool_event,
     cb_trigger_event, NULL},
    {NMO_GUID_INIT(0x3c3f7044, 0x0e917d1a), "Trigger Event", bb_trigger_event, cb_trigger_event,
     NULL},
    {NMO_GUID_INIT(0xffb40d68, 0x45455444), "Priority", bb_priority, cb_priority, NULL},
    {NMO_GUID_INIT(0x7242794c, 0x98c2b340), "FIFO", bb_fifo, cb_stack, NULL},
    {NMO_GUID_INIT(0x7d037385, 0x12d62259), "LIFO", bb_lifo, cb_stack, NULL},
    {NMO_GUID_INIT(0x78a667f0, 0x5a3c0323), "Stop & Go", bb_stop_and_go, NULL, NULL},
    {NMO_GUID_INIT(0x3a1a16c7, 0x20095c45), "Rendezvous", bb_rendezvous, NULL, NULL},
    {NMO_GUID_INIT(0x3c442002, 0x5988257c), "Enter Critical Section", bb_enter_critical_section,
     NULL, NULL},
    {NMO_GUID_INIT(0x45db3138, 0x4db80f47), "Leave Critical Section", bb_leave_critical_section,
     NULL, NULL},
};

nmo_status_t bb_virtools_register_logics_streaming(nmo_engine_t *engine)
{
    static const bb_intrinsic_t known[] = {
        {bb_binary_switch, NMO_ENGINE_INTRINSIC_BINARY_SWITCH, NMO_ENGINE_BLOCK_NO_GRAPH_STATE_READ},
        {bb_streaming_event, NMO_ENGINE_INTRINSIC_STREAM_V2, 0},
        {bb_nop, NMO_ENGINE_INTRINSIC_NOP, BB_LEAF_CAPS},
        {bb_parameter_selector, NMO_ENGINE_INTRINSIC_PARAMETER_SELECTOR, NMO_ENGINE_BLOCK_NO_GRAPH_STATE_READ},
        {bb_switch_on_parameter, NMO_ENGINE_INTRINSIC_SWITCH_ON_PARAMETER, NMO_ENGINE_BLOCK_NO_GRAPH_STATE_READ},
        {bb_sequencer, NMO_ENGINE_INTRINSIC_SEQUENCER_V2, NMO_ENGINE_BLOCK_NO_GRAPH_STATE_READ},
        {bb_keep_active, NMO_ENGINE_INTRINSIC_KEEP_ACTIVE, NMO_ENGINE_BLOCK_NO_GRAPH_STATE_READ},
    };
    return bb_register_intrinsics(engine, logics_streaming_blocks, sizeof(logics_streaming_blocks) / sizeof(logics_streaming_blocks[0]),
                                  known, sizeof(known) / sizeof(known[0]));
}

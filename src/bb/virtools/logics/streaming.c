/**
 * @file streaming.c
 * @brief Ports of the Logics/Streaming and Logics/Synchro building blocks.
 *
 * Each function does what the block's function in Logics.dll does (the
 * reference is the Ballanced source of the blocks, or the DLL where they
 * differ).
 */

#include "../virtools.h"

#include "type/nmo_type_guids.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Logics/Streaming ---- */

static int bb_binary_switch(blk_t *b)
{
    IN_OFF(b, 0);
    int32_t condition = get_in_int(b, 0, 1);
    OUT_ON(b, condition ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

static int bb_nop(blk_t *b)
{
    for (int i = 0; i < nmo_engine_block_input_count(b); i++) {
        IN_OFF(b, i);
    }
    for (int i = 0; i < nmo_engine_block_output_count(b); i++) {
        OUT_ON(b, i);
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_parameter_selector(blk_t *b)
{
    for (int i = 0; i < nmo_engine_block_input_count(b); i++) {
        if (IN_ACTIVE(b, i)) {
            IN_OFF(b, i);
            nmo_engine_block_copy_input_to_output(b, i, 0);
            break;
        }
    }
    OUT_ON(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_switch_on_parameter(blk_t *b)
{
    size_t tester_size = 0;
    nmo_guid_t tester_type = nmo_engine_block_input_parameter_type(b, 0);
    const void *tester = nmo_engine_block_input_data(b, 0, &tester_size);
    float epsilon = 0.0f;
    nmo_engine_block_get_local_value(b, 0, &epsilon, sizeof(epsilon));
    bool from_float = type_derives(b, tester_type, CKPGUID_FLOAT);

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
            IN_OFF(b, 0);
            OUT_ON(b, i);
            return NMO_ENGINE_BR_OK;
        }
    }
    IN_OFF(b, 0);
    OUT_ON(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Sequencer2 (version > 1.0): Reset, In; Exit Reset, Out 1.. */
static int bb_sequencer(blk_t *b)
{
    if (IN_ACTIVE(b, 1)) {
        IN_OFF(b, 1);
        int32_t current = get_out_int(b, 0) + 1;
        if (current >= nmo_engine_block_output_count(b) - 1) {
            current = 0;
        }
        set_out_int(b, 0, current);
        OUT_ON(b, current + 1);
    }
    if (IN_ACTIVE(b, 0)) {
        IN_OFF(b, 0);
        set_out_int(b, 0, -1);
        OUT_ON(b, 0);
    }
    return NMO_ENGINE_BR_OK;
}

/* Sequencer (version 1.0): In, Reset; the count is a local. */
static int bb_sequencer_v1(blk_t *b)
{
    if (IN_ACTIVE(b, 0)) {
        IN_OFF(b, 0);
        int32_t current = get_local_int(b, 0, 0);
        OUT_ON(b, current);
        if (++current >= nmo_engine_block_output_count(b)) {
            current = 0;
        }
        set_local_int(b, 0, current);
    }
    if (IN_ACTIVE(b, 1)) {
        IN_OFF(b, 1);
        set_local_int(b, 0, 1);
        OUT_ON(b, 0);
    }
    return NMO_ENGINE_BR_OK;
}

static int cb_sequencer(blk_t *b, uint32_t message)
{
    bool v2 = nmo_engine_block_version(b) > 0x00010000u;
    if (message == NMO_ENGINE_MSG_RESET) {
        if (v2) {
            set_out_int(b, 0, -1);
        } else {
            set_local_int(b, 0, 0);
        }
    } else if (message == NMO_ENGINE_MSG_LOAD) {
        nmo_engine_block_set_function(b, v2 ? bb_sequencer : bb_sequencer_v1);
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_binary_memory(blk_t *b)
{
    int32_t k;
    if (IN_ACTIVE(b, 0)) {
        k = 1;
        IN_OFF(b, 0);
        OUT_ON(b, 0);
    } else {
        k = 0;
        IN_OFF(b, 1);
        OUT_ON(b, 1);
    }
    set_out_int(b, 0, k);
    return NMO_ENGINE_BR_OK;
}

static int bb_wait_for_all(blk_t *b)
{
    int count = nmo_engine_block_input_count(b);
    for (int a = 0; a < count; a++) {
        if (!IN_ACTIVE(b, a)) {
            return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
        }
    }
    for (int a = 0; a < count; a++) {
        IN_OFF(b, a);
    }
    OUT_ON(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* StreamingEventV2: an input fires its output once until it is seen inactive. */
static int bb_streaming_event(blk_t *b)
{
    int32_t lao = get_local_int(b, 0, 0);
    int count = nmo_engine_block_input_count(b);
    for (int i = 0; i < count && i < 32; i++) {
        if (IN_ACTIVE(b, i)) {
            IN_OFF(b, i);
            if (!(lao & (1 << i))) {
                lao |= 1 << i;
                set_out_int(b, 0, i);
                OUT_ON(b, i);
            }
        } else {
            lao &= ~(1 << i);
        }
    }
    set_local_int(b, 0, lao);
    return NMO_ENGINE_BR_OK;
}

static int bb_streaming_event_v1(blk_t *b)
{
    int32_t lao = get_out_int(b, 0);
    for (int i = 0; i < nmo_engine_block_input_count(b); i++) {
        if (IN_ACTIVE(b, i)) {
            IN_OFF(b, i);
            if (lao != i) {
                set_out_int(b, 0, i);
                OUT_ON(b, i);
                break;
            }
        }
    }
    return NMO_ENGINE_BR_OK;
}

static int cb_streaming_event(blk_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD && nmo_engine_block_version(b) < 0x00020000u) {
        nmo_engine_block_set_function(b, bb_streaming_event_v1);
    }
    if (message == NMO_ENGINE_MSG_LOAD || message == NMO_ENGINE_MSG_RESET) {
        set_out_int(b, 0, -1);
        set_local_int(b, 0, 0);
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_keep_active(blk_t *b)
{
    int count = nmo_engine_block_input_count(b);
    if (IN_ACTIVE(b, 0)) {
        set_local_int(b, 1, 0);
        for (int a = 0; a < count; a++) {
            IN_OFF(b, a);
        }
        OUT_ON(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    if (!get_local_int(b, 0, 0)) {
        for (int a = 1; a < count; a++) {
            if (IN_ACTIVE(b, a)) {
                OUT_ON(b, a);
            }
        }
    } else {
        int32_t last = get_local_int(b, 1, 0);
        for (int a = 1; a < count; a++) {
            if (IN_ACTIVE(b, a) && a != last) {
                IN_OFF(b, last);
                last = a;
                set_local_int(b, 1, last);
                break;
            }
        }
        OUT_ON(b, last);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static int bb_one_at_a_time(blk_t *b)
{
    int a = 1, count = nmo_engine_block_input_count(b);
    for (; a < count; a++) {
        if (IN_ACTIVE(b, a)) {
            set_local_int(b, 0, a);
            break;
        }
    }
    for (; a < count; a++) {
        IN_OFF(b, a);
    }
    if (IN_ACTIVE(b, 0)) {
        IN_OFF(b, 0);
        OUT_ON(b, 0);
        OUT_ON(b, get_local_int(b, 0, 0));
    }
    return NMO_ENGINE_BR_OK;
}

static int cb_one_at_a_time(blk_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_RESET) {
        set_local_int(b, 0, 0);
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_all_but_one(blk_t *b)
{
    int count = nmo_engine_block_input_count(b);
    for (int a = 0; a < count; a++) {
        if (!IN_ACTIVE(b, a)) {
            continue;
        }
        IN_OFF(b, a);
        for (int o = 0; o < count; o++) {
            if (o != a) {
                OUT_ON(b, o);
            }
        }
    }
    return NMO_ENGINE_BR_OK;
}

static int cb_all_but_one(blk_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_EDITED) return NMO_ENGINE_BR_OK;
    int count = nmo_engine_block_input_count(b);
    int outputs = nmo_engine_block_output_count(b);
    while (outputs < count) {
        char name[32];
        snprintf(name, sizeof(name), "Out %d", outputs);
        if (!eng_block_append_io(b, true, name)) return NMO_ENGINE_BR_GENERICERROR;
        outputs++;
    }
    while (outputs > count) eng_block_remove_io(b, true, (uint32_t)--outputs, true);
    return NMO_ENGINE_BR_OK;
}

static int bb_random_switch(blk_t *b)
{
    IN_OFF(b, 0);
    bool forbid_twice = get_local_int(b, 0, 0) != 0;
    int32_t old_out = forbid_twice ? get_local_int(b, 1, 0) : -1;
    int count = nmo_engine_block_input_parameter_count(b);
    float local[8];
    nmo_allocator_t *allocator = nmo_engine_get_allocator(b->engine);
    float *coefficients = count <= (int)(sizeof(local) / sizeof(*local)) ? local
        : nmo_alloc(allocator, (size_t)count * sizeof(*coefficients), _Alignof(float));
    if (coefficients == NULL) return NMO_ENGINE_BR_GENERICERROR;
    float sum = 0.0f;
    for (int c = 0; c < count; c++) {
        if (c != old_out) {
            coefficients[c] = get_in_float(b, c, 1.0f);
            sum += coefficients[c];
        }
    }
    float res = sum * (float)eng_random_u15(b->engine) / 32767.0f;
    sum = 0.0f;
    for (int c = 0; c < count; c++) {
        if (c == old_out) {
            continue;
        }
        sum += coefficients[c];
        if (res <= sum) {
            OUT_ON(b, c);
            if (forbid_twice) {
                set_local_int(b, 1, c);
            }
            break;
        }
    }
    if (coefficients != local) nmo_free(allocator, coefficients);
    return NMO_ENGINE_BR_OK;
}

static int cb_random_switch(blk_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_EDITED) return NMO_ENGINE_BR_OK;
    int outputs = nmo_engine_block_output_count(b);
    int pins = nmo_engine_block_input_parameter_count(b);
    while (pins < outputs) {
        char name[32];
        snprintf(name, sizeof(name), "Coef %d", pins);
        if (!eng_block_append_parameter(b, ENG_PARAM_INPUT, CKPGUID_FLOAT, name)) {
            return NMO_ENGINE_BR_GENERICERROR;
        }
        pins++;
    }
    while (pins > outputs) eng_block_remove_parameter(b, ENG_PARAM_INPUT, (uint32_t)--pins);
    return NMO_ENGINE_BR_OK;
}

/* While: Loop Out while Condition holds, else Out */
static int bb_while(blk_t *b)
{
    if (IN_ACTIVE(b, 0)) {
        IN_OFF(b, 0);
    } else if (IN_ACTIVE(b, 1)) {
        IN_OFF(b, 1);
    }
    OUT_ON(b, get_in_int(b, 0, 1) != 0 ? 1 : 0);
    return NMO_ENGINE_BR_OK;
}

/* Bool Event: Change Detected when Value differs from the one In saw last; Reset forgets it */
static int bb_bool_event(blk_t *b)
{
    if (IN_ACTIVE(b, 1)) {
        IN_OFF(b, 1);
        set_local_int(b, 0, 0);
    }
    if (IN_ACTIVE(b, 0)) {
        IN_OFF(b, 0);
        int32_t value = get_in_int(b, 0, 0);
        OUT_ON(b, value != get_local_int(b, 0, 0) ? 0 : 1);
        set_local_int(b, 0, value);
    }
    return NMO_ENGINE_BR_OK;
}

/* Specific Bool Event: which way Value went since In saw it last */
static int bb_specific_bool_event(blk_t *b)
{
    if (IN_ACTIVE(b, 1)) {
        IN_OFF(b, 1);
        set_local_int(b, 0, 0);
    }
    if (IN_ACTIVE(b, 0)) {
        IN_OFF(b, 0);
        int32_t value = get_in_int(b, 0, 0), old = get_local_int(b, 0, 0);
        if (old && !value) {
            OUT_ON(b, 0);
        } else if (!old && value) {
            OUT_ON(b, 1);
        } else if (old && value) {
            OUT_ON(b, 2);
        } else {
            OUT_ON(b, 3);
        }
        set_local_int(b, 0, value);
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * Trigger Event: Activate the first frame In is active, then stay active while
 * it is; Deactivate the frame it is not.
 */
static int bb_trigger_event(blk_t *b)
{
    if (IN_ACTIVE(b, 0)) {
        if (!get_local_int(b, 0, 0)) {
            OUT_ON(b, 0);
            set_local_int(b, 0, 1);
        }
        IN_OFF(b, 0);
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    OUT_ON(b, 1);
    set_local_int(b, 0, 0);
    return NMO_ENGINE_BR_OK;
}

/* TriggerEventCallBack, Specific Bool Event's too: the state is false again */
static int cb_trigger_event(blk_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD || message == NMO_ENGINE_MSG_RESET) {
        set_local_int(b, 0, 0);
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * Priority: the lowest active input at or below the priority reached opens its
 * output and becomes the priority; the inputs up to it are consumed. Reset
 * (input 0) lowers the priority to 0.
 */
static int bb_priority(blk_t *b)
{
    if (IN_ACTIVE(b, 0)) {
        set_local_int(b, 0, 0);
        IN_OFF(b, 0);
        OUT_ON(b, 0);
    }
    int32_t stop = get_local_int(b, 0, 0);
    int a = nmo_engine_block_input_count(b) - 1;
    for (; a >= stop; --a) {
        if (IN_ACTIVE(b, a)) {
            OUT_ON(b, a);
            break;
        }
    }
    if (a < stop) {
        a = stop;
    }
    for (int i = 0; i <= a; i++) {
        IN_OFF(b, i);
    }
    set_local_int(b, 0, a);
    return NMO_ENGINE_BR_OK;
}

static int cb_priority(blk_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD || message == NMO_ENGINE_MSG_RESET) {
        set_local_int(b, 0, 0);
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * FIFO and LIFO: the inputs past Unstack are stored, up to the Stack Size
 * setting (local 2), in the buffer of local 0, the count in local 1; Unstack
 * opens its output and the output of the first stored (FIFO) or the last
 * (LIFO), which leaves the store.
 */
static int stack_step(blk_t *b, bool fifo)
{
    int count = nmo_engine_block_input_count(b);
    if (count != nmo_engine_block_output_count(b)) {
        return NMO_ENGINE_BR_GENERICERROR; /* throw "Wrong number of Input/Output" */
    }
    int32_t max_size = get_local_int(b, 2, 256);
    size_t buffer_size = 0;
    eng_param_t *buffer = block_local(b, 0);
    if (buffer != NULL) {
        buffer_size = buffer->size / sizeof(int32_t);
    }
    if (max_size < 0 || (size_t)max_size > buffer_size) {
        max_size = (int32_t)buffer_size; /* the buffer the load callback made */
    }
    int32_t *stack = buffer != NULL ? (int32_t *)buffer->data : NULL;
    int32_t sp = get_local_int(b, 1, 0);
    for (int a = 1; a < count; a++) {
        if (IN_ACTIVE(b, a)) {
            IN_OFF(b, a);
            if (sp >= 0 && sp < max_size) {
                stack[sp++] = a;
                set_local_int(b, 1, sp);
            }
        }
    }
    if (IN_ACTIVE(b, 0)) {
        IN_OFF(b, 0);
        OUT_ON(b, 0);
        if (sp > 0) {
            sp--;
            set_local_int(b, 1, sp);
            if (fifo) {
                OUT_ON(b, stack[0]);
                memmove(stack, stack + 1, (size_t)sp * sizeof(int32_t));
            } else {
                OUT_ON(b, stack[sp]);
            }
        }
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_fifo(blk_t *b) { return stack_step(b, true); }

static int bb_lifo(blk_t *b) { return stack_step(b, false); }

/* FIFOCallBack, LIFOCallBack: an empty buffer of Stack Size entries */
static int cb_stack(blk_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_LOAD) {
        return NMO_ENGINE_BR_OK;
    }
    set_local_int(b, 1, 0);
    int32_t max_size = get_local_int(b, 2, 8);
    size_t size = max_size > 0 ? (size_t)max_size * sizeof(int32_t) : 0u;
    int32_t *zeros = size > 0 ? (int32_t *)calloc(1, size) : NULL;
    if (size == 0 || zeros != NULL) {
        nmo_engine_block_set_local_value(b, 0, zeros, size);
    }
    free(zeros);
    return NMO_ENGINE_BR_OK;
}

/* Stop & Go (StreamingNOT): Out the first frame In is no longer active */
static int bb_stop_and_go(blk_t *b)
{
    if (IN_ACTIVE(b, 0)) {
        IN_OFF(b, 0);
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    OUT_ON(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* ---- Logics/Synchro ---- */

/*
 * Rendezvous: the target waits until all the rendezvous' waiters arrived;
 * Number already arrived is the count before its own arrival. The original
 * throws without a rendezvous.
 */
static int bb_rendezvous(blk_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OK;
    }
    IN_OFF(b, 0);
    eng_synchro_t *rendezvous = eng_synchro(b->engine, nmo_engine_block_get_input_object(b, 0));
    if (rendezvous == NULL) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    set_out_int(b, 0, (int32_t)rendezvous->arrived.count);
    if (eng_rendezvous_pass(b->engine, rendezvous, target)) {
        OUT_ON(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* Enter Critical Section: the target waits until it is alone in the section */
static int bb_enter_critical_section(blk_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OK;
    }
    IN_OFF(b, 0);
    eng_synchro_t *section = eng_synchro(b->engine, nmo_engine_block_get_input_object(b, 0));
    if (section == NULL) {
        return NMO_ENGINE_BR_OK;
    }
    if (eng_critical_enter(section, target)) {
        OUT_ON(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* Leave Critical Section: the target leaves it (the original throws without a section) */
static int bb_leave_critical_section(blk_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OK;
    }
    IN_OFF(b, 0);
    OUT_ON(b, 0);
    eng_synchro_t *section = eng_synchro(b->engine, nmo_engine_block_get_input_object(b, 0));
    if (section == NULL) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    eng_critical_leave(section, target);
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t eng_logics_streaming_blocks[] = {
    {NMO_GUID_INIT(0xeb506901, 0x984afccc), "Binary Switch", bb_binary_switch, NULL, NULL},
    {NMO_GUID_INIT(0x302561c4, 0x0d282980), "Nop", bb_nop, NULL, NULL},
    {NMO_GUID_INIT(0x63eb2b0c, 0x27e2767e), "Parameter Selector", bb_parameter_selector, NULL, NULL},
    {NMO_GUID_INIT(0x4c42aace, 0x1da45635), "Switch On Parameter", bb_switch_on_parameter, NULL, NULL},
    {NMO_GUID_INIT(0x42530844, 0x257b6053), "Sequencer", bb_sequencer, cb_sequencer, NULL},
    {NMO_GUID_INIT(0xd02d67dd, 0x10211fdd), "Binary Memory", bb_binary_memory, NULL, NULL},
    {NMO_GUID_INIT(0xc044a999, 0xfdfefaf7), "Wait For All", bb_wait_for_all, NULL, NULL},
    {NMO_GUID_INIT(0x1f0b52bf, 0x4c3342dd), "Streaming Event", bb_streaming_event, cb_streaming_event,
     NULL},
    {NMO_GUID_INIT(0x7160133a, 0x1f2532fe), "Keep Active", bb_keep_active, NULL, NULL},
    {NMO_GUID_INIT(0x271b61af, 0x41b44d43), "One At A Time", bb_one_at_a_time, cb_one_at_a_time, NULL},
    {NMO_GUID_INIT(0x7ebc16ce, 0x75ba1301), "All But One", bb_all_but_one, cb_all_but_one, NULL},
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

nmo_status_t eng_register_logics_streaming(nmo_engine_t *engine)
{
    return ENG_REGISTER_BLOCKS(engine, eng_logics_streaming_blocks);
}

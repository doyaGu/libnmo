/** @file keyboard.c TT Toolbox key waiting and text input. */

#include "blocks.h"
#include "../../text_input.h"
#include "type/nmo_param_guids.h"

#include <limits.h>

/* Wait on a held key, or the first buffered event when configured for any key. */
static int wait_key(nmo_engine_block_t *block, bool any)
{
    if (bb_input_active(block, 1)) {
        bb_deactivate_input(block, 1);
        return NMO_ENGINE_BR_OK;
    }

    nmo_engine_t *engine = nmo_engine_block_engine(block);
    uint32_t key = 0;
    if (any) {
        bool pressed = false;
        if (!nmo_engine_key_buffer_get(engine, 0, &key, &pressed) || !pressed) {
            return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
        }
    } else {
        key = (uint32_t)bb_input_int(block, 0, 0);
        if (!nmo_engine_is_key_down(engine, key)) return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    if (any) nmo_engine_block_set_output_value(block, 0, &key, sizeof(key));
    return NMO_ENGINE_BR_OK;
}

int tt_toolbox_key_waiter(nmo_engine_block_t *block)
{
    return wait_key(block, false);
}

static int read_key(nmo_engine_block_t *block)
{
    return wait_key(block, true);
}

int tt_toolbox_key_waiter_callback(nmo_engine_block_t *block, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_LOAD && message != NMO_ENGINE_MSG_SETTINGSEDITED) {
        return NMO_ENGINE_BR_OK;
    }
    bool any = bb_local_int(block, 0, 0) != 0;
    bool has_input = nmo_engine_block_input_parameter_count(block) != 0;
    if (any == has_input &&
        !nmo_engine_block_replace_parameter_direction(block, any, CKPGUID_KEY, "Key")) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    nmo_engine_block_set_function(block, any ? read_key : tt_toolbox_key_waiter);
    return NMO_ENGINE_BR_OK;
}

enum {
    TEXT_MAX_SIZE = 0,
    TEXT_REPETITION = 1,
    TEXT_MULTILINE = 2,
    TEXT_USE_CARET = 4,
    TEXT_CARET = 5,
    TEXT_BUFFER = 6,
};

static int text_limit(nmo_engine_block_t *block)
{
    int size = bb_local_int(block, TEXT_MAX_SIZE, 32);
    if (size < 1) return 1;
    return size > INT_MAX - 2 ? INT_MAX - 2 : size;
}

/* The On pulse publishes the untruncated reset value before the editable string. */
static bool reset_text(nmo_engine_block_t *block, char *text, int size, int *caret)
{
    nmo_allocator_t *alloc = nmo_engine_host_allocator(nmo_engine_block_engine(block));
    const char *reset = bb_input_c_string(block, 0);
    size_t len = reset != NULL ? strlen(reset) : 0;
    char *copy = bb_copy_input_text(alloc, reset, len);
    if (copy == NULL) return false;
    nmo_engine_block_set_output_value(block, 1, copy, len + 1u);
    if (len >= (size_t)size) {
        memcpy(text, copy, (size_t)size);
        text[size] = text[size - 1];
        *caret = size - 1;
        text[size + 1] = '\0';
    } else {
        memcpy(text, copy, len);
        *caret = (int)len;
        text[len + 1] = '\0';
    }
    text[*caret] = '\b';
    nmo_free(alloc, copy);
    return true;
}

int tt_toolbox_input_string(nmo_engine_block_t *block)
{
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_allocator_t *alloc = nmo_engine_host_allocator(engine);
    int size = text_limit(block);
    int caret = bb_local_int(block, TEXT_CARET, 0);
    char *text = (char *)nmo_alloc_zeroed_array(alloc, (size_t)size + 3u, 1u, 0u);
    if (text == NULL) return NMO_ENGINE_BR_GENERICERROR;
    nmo_engine_block_get_local_value(block, TEXT_BUFFER, text, (size_t)size + 2u);
    text[size + 1] = '\0';
    int length = (int)strlen(text);
    caret = caret < 0 ? 0 : caret > length ? length : caret;

    int result = NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    bool off = bb_input_active(block, 1);
    bool ended = off;
    if (off) {
        if (bb_local_int(block, TEXT_REPETITION, 0) != 0) {
            nmo_engine_set_keyboard_repetition(engine, false);
        }
        ended = true;
    } else if (bb_input_active(block, 0)) {
        nmo_engine_set_keyboard_repetition(engine, bb_local_int(block, TEXT_REPETITION, 0) != 0);
        bb_deactivate_input(block, 0);
        if (!reset_text(block, text, size, &caret)) {
            nmo_free(alloc, text);
            return NMO_ENGINE_BR_GENERICERROR;
        }
        nmo_engine_block_set_local_value(block, TEXT_BUFFER, text, (size_t)size + 2u);
        nmo_engine_block_set_local_value(block, TEXT_CARET, &caret, sizeof(caret));
        bb_set_input_text(block, text, caret, bb_local_int(block, TEXT_USE_CARET, 0) != 0);
        bb_activate_output(block, 0);
    } else {
        nmo_engine_text_edit_result_t edit = bb_edit_text(block, text, &caret, &length, size, 2, false);
        ended = edit == NMO_ENGINE_TEXT_ENDED;
        if (!ended) {
            nmo_engine_block_set_local_value(block, TEXT_BUFFER, text, (size_t)size + 2u);
        }
        if (edit == NMO_ENGINE_TEXT_CHANGED) {
            nmo_engine_block_set_local_value(block, TEXT_CARET, &caret, sizeof(caret));
            bb_set_input_text(block, text, caret, bb_local_int(block, TEXT_USE_CARET, 0) != 0);
            nmo_engine_remove_text_caret(text, &caret, length);
            nmo_engine_block_set_output_value(block, 1, text, strlen(text) + 1u);
            bb_activate_output(block, 2);
        }
    }
    if (ended) {
        nmo_engine_remove_text_caret(text, &caret, length);
        nmo_engine_block_set_local_value(block, TEXT_BUFFER, text, (size_t)size + 2u);
        nmo_engine_block_set_local_value(block, TEXT_CARET, &caret, sizeof(caret));
        nmo_engine_block_set_output_value(block, 0, text, strlen(text) + 1u);
        if (off) bb_deactivate_input(block, 1);
        bb_activate_output(block, 1);
        result = NMO_ENGINE_BR_OK;
    }
    nmo_free(alloc, text);
    return result;
}

int tt_toolbox_input_string_callback(nmo_engine_block_t *block, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_ATTACH && message != NMO_ENGINE_MSG_LOAD &&
        message != NMO_ENGINE_MSG_SETTINGSEDITED) {
        return NMO_ENGINE_BR_OK;
    }

    nmo_engine_block_enable_input_parameter(block, 1, bb_local_int(block, TEXT_MULTILINE, 0) != 0);
    nmo_allocator_t *alloc = nmo_engine_host_allocator(nmo_engine_block_engine(block));
    size_t bytes = (size_t)text_limit(block) + 2u;
    char *text = (char *)nmo_alloc_zeroed_array(alloc, bytes, 1u, 0u);
    if (text == NULL) return NMO_ENGINE_BR_GENERICERROR;
    nmo_engine_block_set_output_value(block, 0, text, bytes);
    nmo_free(alloc, text);
    int32_t zero = 0;
    nmo_engine_block_set_local_value(block, TEXT_CARET, &zero, sizeof(zero));
    return NMO_ENGINE_BR_OK;
}

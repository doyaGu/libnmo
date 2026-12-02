/** @file text_input.h Publishing the text output for the input-string blocks. */

#ifndef NMO_BB_TEXT_INPUT_H
#define NMO_BB_TEXT_INPUT_H

#include "block_util.h"
#include "core/nmo_allocator_util.h"
#include "engine/sdk/nmo_engine_input_text.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include <string.h>

static inline char *bb_copy_input_text(
    nmo_allocator_t *alloc,
    const char *text,
    size_t length)
{
    char *copy = (char *)nmo_alloc(alloc, length + 1u, 0u);
    if (copy != NULL) {
        if (length > 0) {
            memcpy(copy, text, length);
        }
        copy[length] = '\0';
    }
    return copy;
}

/* The String output: the text, without its caret unless Use Caret */
static inline void bb_set_input_text(nmo_engine_block_t *b, const char *str, int caret, bool with_caret)
{
    nmo_allocator_t *alloc = nmo_engine_host_allocator(nmo_engine_block_engine(b));
    size_t length = strlen(str);
    char *text = (char *)nmo_alloc(alloc, length + 1u, 0u);
    if (text == NULL) {
        return;
    }
    memcpy(text, str, length + 1u);
    if (!with_caret) {
        nmo_engine_remove_text_caret(text, &caret, (int)length);
    }
    nmo_engine_block_set_output_value(b, 0, text, strlen(text) + 1u);
    nmo_free(alloc, text);
}

static inline nmo_engine_text_edit_result_t bb_edit_text(nmo_engine_block_t *b,
    char *str, int *caret, int *length, int size, int key_pos, bool enter_ends)
{
    if (b == NULL || str == NULL || caret == NULL || length == NULL || size < 1 ||
        *length < 0 || *length - 1 > size || *caret < 0 || *caret > *length ||
        (*length > size && *caret == *length)) {
        return NMO_ENGINE_TEXT_UNCHANGED;
    }
    bool multi = bb_local_int(b, 2, 0) != 0;
    nmo_engine_text_edit_options_t options = {
        .multiline = multi,
        .end_key = multi ? (uint32_t)bb_input_int(b, 1, 0) : 0u,
        .disabled = bb_local_int(b, 3, 0),
        .enter_ends = enter_ends,
    };
    uint32_t key = 0;
    nmo_engine_text_edit_result_t edit = nmo_engine_edit_text(
        nmo_engine_block_engine(b), str, caret, length, size, &options, &key);
    if (key != 0) {
        nmo_engine_block_set_output_value(b, key_pos, &key, sizeof(key));
    }
    return edit;
}

#endif /* NMO_BB_TEXT_INPUT_H */

/** @file text_input.h Publishing the text output for the input-string blocks. */

#ifndef NMO_BB_TEXT_INPUT_H
#define NMO_BB_TEXT_INPUT_H

#include "engine/sdk/nmo_engine_input_text.h"
#include <stdlib.h>
#include <string.h>

static inline char *bb_copy_input_text(const char *text, size_t length)
{
    char *copy = (char *)malloc(length + 1u);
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
    size_t length = strlen(str);
    char *text = (char *)malloc(length + 1u);
    if (text == NULL) {
        return;
    }
    memcpy(text, str, length + 1u);
    if (!with_caret) {
        nmo_engine_remove_text_caret(text, &caret, (int)length);
    }
    nmo_engine_block_set_output_value(b, 0, text, strlen(text) + 1u);
    free(text);
}

#endif /* NMO_BB_TEXT_INPUT_H */

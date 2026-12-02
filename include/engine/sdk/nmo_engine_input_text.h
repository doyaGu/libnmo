/** @file nmo_engine_input_text.h Editing text at a caret with buffered keyboard input. */

#ifndef NMO_ENGINE_INPUT_TEXT_H
#define NMO_ENGINE_INPUT_TEXT_H

#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_INPUT_TEXT_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_INPUT_TEXT_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef enum nmo_engine_text_edit_result {
    NMO_ENGINE_TEXT_UNCHANGED,
    NMO_ENGINE_TEXT_CHANGED,
    NMO_ENGINE_TEXT_ENDED
} nmo_engine_text_edit_result_t;

/** Edit the string buffer, with room for max_size + 2 bytes including the caret and terminator. */
NMO_API nmo_engine_text_edit_result_t nmo_engine_block_edit_text(nmo_engine_block_t *block,
    char *text, int *caret, int *length, int max_size, int key_output, bool enter_ends);
NMO_API void nmo_engine_remove_text_caret(char *text, int *caret, int length);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_INPUT_TEXT_H */

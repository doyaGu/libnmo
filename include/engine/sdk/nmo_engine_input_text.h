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

typedef struct nmo_engine_text_edit_options {
    bool multiline;
    uint32_t end_key;
    int32_t disabled;
    bool enter_ends;
} nmo_engine_text_edit_options_t;

/** Edit the string buffer, with room for max_size + 2 bytes including the caret and terminator. */
NMO_API nmo_engine_text_edit_result_t nmo_engine_edit_text(nmo_engine_t *engine,
    char *text, int *caret, int *length, int max_size,
    const nmo_engine_text_edit_options_t *options, uint32_t *out_key);
NMO_API void nmo_engine_remove_text_caret(char *text, int *caret, int length);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_INPUT_TEXT_H */

/**
 * @file io/input/input.h
 * @brief The input manager: keys, mouse, joysticks, and the host's picking.
 */

#ifndef ENG_IO_INPUT_INPUT_H
#define ENG_IO_INPUT_INPUT_H

#include "../../kernel/base/base.h"

#define ENG_KEY_COUNT 256

/* A key that went down or up since the previous frame (the input manager's key buffer). */
typedef struct eng_key_event {
    uint32_t key;
    bool pressed;
} eng_key_event_t;

/* The input module's state is managed via ENG_MANAGER_SLOT_INPUT in input.c. */

nmo_status_t eng_register_input_lifecycle(nmo_engine_t *engine);
/* CKInputManager::IsMouseClicked: down this frame and not the last */
bool eng_mouse_clicked(const nmo_engine_t *engine, int32_t button);

/* The module's manager, which src/engine/modules.c adds to every engine */
extern const eng_manager_desc_t eng_input_desc;

#endif /* ENG_IO_INPUT_INPUT_H */

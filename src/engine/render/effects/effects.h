/** @file render/effects/effects.h Render effects' hooks into the kernel (render_effects/). */

#ifndef ENG_RENDER_EFFECTS_EFFECTS_H
#define ENG_RENDER_EFFECTS_EFFECTS_H

#include "../../kernel/base/base.h"

/* Register the render callbacks of the toolbox's render effects */
nmo_status_t eng_toolbox_register_render(nmo_engine_t *engine);

#endif /* ENG_RENDER_EFFECTS_EFFECTS_H */

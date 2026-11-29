/** @file engine_render_effects.h Render effects' hooks into the kernel (render_effects/). */

#ifndef ENG_RENDER_EFFECTS_H
#define ENG_RENDER_EFFECTS_H

#include "engine_base.h"

/* Register the render callbacks of the toolbox's render effects */
nmo_status_t eng_toolbox_register_render(nmo_engine_t *engine);

#endif /* ENG_RENDER_EFFECTS_H */

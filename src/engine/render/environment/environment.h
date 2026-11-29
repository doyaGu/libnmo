/** @file render/environment/environment.h What the level scene sets in the render context (scene_effects/). */

#ifndef ENG_RENDER_ENVIRONMENT_ENVIRONMENT_H
#define ENG_RENDER_ENVIRONMENT_ENVIRONMENT_H

#include "../../kernel/base/base.h"

/* The render context as the level scene sets it up (CKScene::ApplyEnvironmentSettings) */
void eng_render_apply_scene(nmo_engine_t *engine, uint32_t background_color,
                            nmo_object_id_t background_texture, uint32_t ambient_light,
                            int32_t fog_mode, uint32_t fog_color, float fog_start,
                            float fog_end, float fog_density, nmo_object_id_t camera);

/* The module's manager, which src/engine/modules.c adds to every engine */
extern const eng_manager_desc_t eng_environment_desc;

#endif /* ENG_RENDER_ENVIRONMENT_ENVIRONMENT_H */

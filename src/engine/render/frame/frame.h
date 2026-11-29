/** @file render/frame/frame.h Render passes of the frame being made into textures (frame/). */

#ifndef ENG_RENDER_FRAME_FRAME_H
#define ENG_RENDER_FRAME_FRAME_H

#include "../context/context.h"

/* What a render pass of the scene looks through (Texture Render): `camera`'s projection and
   aspect ratio (none: the defaults, 4:3), the eye at `eye`, the fov `fov` when `has_fov` (a cube
   face's), the background (Clear's background material) and the render options */
typedef struct eng_scene_view {
    nmo_object_id_t camera;
    float eye[16];           /* VxMatrix rows */
    bool has_fov;
    float fov;
    uint32_t background_color;
    nmo_object_id_t background_texture;
    uint32_t render_options;
} eng_scene_view_t;
/* At ENG_RENDER_PASSES: SetRenderTarget(texture, slot) then Render: a pass drawing the scene
   from `view` (a viewport of the camera's ratio with CK_RENDER_USECAMERARATIO); nothing for a
   texture without an image. */
nmo_status_t eng_render_scene_pass(nmo_engine_t *engine, nmo_object_id_t texture, int32_t slot,
                                   const eng_scene_view_t *view);
/* At ENG_RENDER_PASSES: a pass of the caller's own draws into the texture's slot, the whole
   texture its viewport: the frame to set the view of (the main frame's fog, lights and settings
   are there), then the draws made until eng_render_end_pass(); NULL for a texture without an
   image */
nmo_engine_frame_t *eng_render_begin_pass(nmo_engine_t *engine, nmo_object_id_t texture, int32_t slot);
void eng_render_end_pass(nmo_engine_t *engine);

#endif /* ENG_RENDER_FRAME_FRAME_H */

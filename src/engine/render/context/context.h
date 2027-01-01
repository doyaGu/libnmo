/**
 * @file render/context/context.h
 * @brief The render context as the blocks change it: the attached camera, the
 *        settings, the background, ambient light and fog, the viewport and
 *        screen mode, the stencil, and the frame's vertices and draws. The host
 *        draws (nmo_engine_render.h).
 *
 *        The classes it draws keep their own types and state: textures,
 *        materials, meshes, 3D sprites and 2D entities (objects/), cameras
 *        (render/view/view.h), lights (render/lighting/lighting.h); render
 *        passes are the frame's (render/frame/frame.h).
 */

#ifndef ENG_RENDER_CONTEXT_CONTEXT_H
#define ENG_RENDER_CONTEXT_CONTEXT_H

#include "../../kernel/base/base.h"
#include "../../kernel/entity3d/transform.h"
#include "../../kernel/object/manager.h"

#include "core/nmo_math.h"
#include "engine/nmo_engine_render.h"
#include "engine/sdk/nmo_engine_block.h"
#include "object/builtin/nmo_mesh_schemas.h"

/* A screen mode of the engine's one render driver (4:3, in 16 and 32 bits) */
typedef struct eng_screen_mode {
    int32_t width, height, bpp;
} eng_screen_mode_t;

#define ENG_SCREEN_MODE_COUNT 6
NMO_ENGINE_DATA_API extern const eng_screen_mode_t eng_screen_modes[ENG_SCREEN_MODE_COUNT];

typedef struct eng_render_size {
    int32_t width, height;
} eng_render_size_t;

/*
 * An Environment Mapping block's pre-render callback (temporary: the next
 * frame's render runs it once): its inputs when the block ran.
 */
typedef struct eng_env_map {
    nmo_object_id_t entity;
    nmo_object_id_t behavior;
    int32_t channel;
    uint32_t options;              /* 1 invert U, 2 invert V, 4 use the referential's orientation, 8 reflect */
    nmo_object_id_t referential;   /* 0: the render context's camera */
    bool old_version;              /* before 1.5, always the referential's orientation */
} eng_env_map_t;

/*
 * A render callback a block gives a 3D entity: CK3dEntity::AddPreRenderCallBack,
 * SetRenderCallBack (in place of its mesh's draw; one an entity) or
 * AddPostRenderCallBack. The scene traversal runs it as it renders the
 * entity (shown, in the scene, with a mesh or callbacks), with whether the
 * entity is rendered last (its draws then go with the transparent ones,
 * sorted at the entity); a temporary one is removed after the frame. `node`
 * is the block, passed back.
 */
typedef enum eng_entity_callback_kind {
    ENG_ENTITY_PRE_RENDER = 0,
    ENG_ENTITY_RENDER = 1,
    ENG_ENTITY_POST_RENDER = 2
} eng_entity_callback_kind_t;

typedef void (*eng_entity_callback_fn)(nmo_engine_t *engine, nmo_object_id_t entity, int32_t node,
                                       bool transparent);

typedef struct eng_entity_callback {
    nmo_object_id_t entity;
    eng_entity_callback_kind_t kind;
    eng_entity_callback_fn fn;
    int32_t node;
    bool temporary;
    nmo_engine_entity_draw_fn draw;
} eng_entity_callback_t;

/* A render of the scene into part of the screen this frame (Additional View's temporary render
   callback): from `camera`, into `rect`, with `options`, after the 3D or after everything */
typedef struct eng_view_request {
    int32_t node; /* the block asking: its newer request replaces an older one not drawn yet */
    nmo_object_id_t camera;
    nmo_rect_t rect;
    uint32_t options;
    bool over_2d;
} eng_view_request_t;

/* CKSceneGraphRootNode's transparent object, kept from frame to frame in the order the last
   sort left */
typedef struct eng_transparent {
    nmo_object_id_t entity;
    float zmin, zmax; /* VxProjectBoxZExtents of its box this frame */
    uint32_t frame;   /* the frame that last added it (m_TimeFpsCalc) */
} eng_transparent_t;

typedef struct eng_render {
    int32_t screen_mode;      /* the render context's mode, of the engine's driver's list */
    eng_render_size_t player_size; /* explicitly supplied by a host */
    size_t player_views;          /* open SDL player views using the logical frame */
    /* The eye's world matrix of the scene being drawn, for render callbacks that turn things to it;
       NULL outside eng_draw_scene */
    const float *scene_view;
    /* The transparent objects of the main frame, and the frames drawn so far */
    nmo_array_t /* eng_transparent_t */ transparents;
    uint32_t transparent_frame;
    nmo_array_t /* eng_env_map_t */ env_maps;
    nmo_array_t /* eng_entity_callback_t */ entity_callbacks;
    /* The render context's stencil states as callbacks set them, given to each draw made, and
       the stencil bits used since the last stencil clear (m_StencilFreeMask) */
    nmo_engine_stencil_t stencil;
    uint32_t stencil_used;
    /* The frame's render passes, each with the draws from its first; the pass being made (-1:
       none) and the eye a pass draws from (eng_render_viewpoint's while it draws) */
    nmo_array_t /* nmo_engine_pass_t */ passes;
    nmo_array_t /* size_t */ pass_firsts;
    int32_t open_pass;
    bool pass_eye_set;
    float pass_eye[16];

    /* The render context (CKRenderContext / CKRenderedScene) */
    nmo_object_id_t camera; /* AttachViewpointToCamera */
    /* Its render options and global render mode once a block set them (eng_render_settings) */
    bool settings_set;
    uint32_t render_options;  /* CK_RENDER_FLAGS */
    int32_t shading;          /* VxShadeType: 0 wireframe, 1 flat, 2 Gouraud, ... 4 material default */
    bool use_textures, wireframe_layer;
    bool antialias;           /* VXRENDERSTATE_ANTIALIAS as blocks set it (TT_SetFSAA); off by default */
    uint32_t background_color; /* the background material's diffuse and texture */
    nmo_object_id_t background_texture;
    int32_t fog_mode;
    uint32_t fog_color;
    float fog_start, fog_end, fog_density;
    uint32_t ambient_light;

    nmo_array_t /* nmo_engine_vertex_t */ vertices; /* the frame's triangles */

    /* The render context's viewport (m_ViewportData: left, top, width, height): SetViewRect's,
       made the attached camera's ratio at each frame while CK_RENDER_USECAMERARATIO is on; the
       whole render context until either */
    bool viewport_set;
    int32_t viewport[4];
    /* The views asked for this frame, and those made, each with the draws from its first */
    nmo_array_t /* eng_view_request_t */ view_requests;
    /* The buffer copies asked for since the frame before, and the frame's */
    nmo_array_t /* nmo_engine_buffer_copy_t */ copy_requests;
    nmo_array_t /* nmo_engine_buffer_copy_t */ copies;
    nmo_array_t /* nmo_engine_view_t */ views;
    nmo_array_t /* size_t */ view_firsts;
    bool making_views;

    /* What nmo_engine_render_frame() handed out last */
    nmo_array_t /* nmo_engine_draw_t */ draws;
} eng_render_t;

static inline eng_render_t *eng_render_state(const nmo_engine_t *engine)
{
    return (eng_render_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_RENDER);
}

/* The render context's render options and global render mode, CK's defaults the first time
   (CK_RENDER_DEFAULTSETTINGS, Gouraud shading, textures, no wireframe) */
eng_render_t *eng_render_settings(nmo_engine_t *engine);
eng_render_size_t eng_render_player_size(const nmo_engine_t *engine);

/* CKRenderContext::GetViewRect: the viewport now (left, top, width, height) */
void eng_render_viewport(nmo_engine_t *engine, int32_t out[4]);
/* CKRenderContext::SetViewRect: the viewport from now on (its corners truncated to pixels) */
void eng_render_set_view_rect(nmo_engine_t *engine, const nmo_rect_t *rect);
/* A render of the scene into part of the screen once, in the next frame drawn (a temporary
   render callback); none asked while views are being made */
void eng_render_request_view(nmo_engine_t *engine, const eng_view_request_t *request);
/* CKTexture::CopyContext into `face`: the next frame's buffer copies get it */
bool eng_render_copy_buffer(nmo_engine_t *engine, nmo_object_id_t texture, int32_t face, const float src[4],
                            const float dest[4]);

/* CK3dEntity::AddPreRenderCallBack of Environment Mapping, once per block and entity */
bool eng_add_env_map(nmo_engine_t *engine, const eng_env_map_t *map);
/* Add an entity's render callback: a render one takes the place of the entity's other, a pre
   or post one is added once (entity, kind, function and block). False out of memory. */
bool eng_add_entity_callback(nmo_engine_t *engine, const eng_entity_callback_t *callback);
/* Remove the entity's callbacks of `kind` by `fn` for the block `node` */
void eng_remove_entity_callback(nmo_engine_t *engine, nmo_object_id_t entity, eng_entity_callback_kind_t kind,
                                eng_entity_callback_fn fn, int32_t node);
/* CKMesh::Render of the entity's `mesh` at `world` (rows, as VxMatrix), with the entity's
   moveable flags; drawn with the transparent ones when `transparent`. NULL out of memory. */
nmo_engine_draw_t *eng_render_entity_mesh(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t mesh,
                                          const eng_matrix_t *world, bool transparent);
/* CK3dEntity::IsHiddenByParent: a parent hides its children (CKHIERARCHICALHIDE) */
bool eng_render_hidden_by_parent(const nmo_engine_t *engine, int32_t index);
/* Add a draw to the frame being made; NULL out of memory */
nmo_engine_draw_t *eng_render_push(nmo_engine_t *engine);
/* Whether the scene traversal renders the 3D entity: in the scene, shown, and no parent hiding
   its children (its render callbacks run) */
bool eng_render_entity_drawn(nmo_engine_t *engine, nmo_object_id_t id);

/* The render state (render/) as the frame (render/frame/frame.c) reads it */
eng_render_size_t eng_render_frame_size(const nmo_engine_t *engine);
/* An entity's scene graph priority: 10000 rendered first, else its Z order */
int32_t eng_render_priority(const eng_entity_t *entity);
/* The entity's render callbacks of `kind` (all of them for a negative kind), in the order they
   were added; whether it has any. `run` runs them. */
bool eng_run_entity_callbacks(nmo_engine_t *engine, nmo_object_id_t entity,
                              eng_entity_callback_kind_t kind, bool transparent, bool run);
/* Remove the temporary callbacks after the frame */
void eng_drop_temporary_callbacks(nmo_engine_t *engine);
/* Whether a 3D entity or one of its parents is hidden with its children */
bool eng_hidden_by_parent(const nmo_engine_t *engine, const eng_entity_t *entity);

/* The module's manager, which src/engine/modules.c adds to every engine */
extern const eng_manager_desc_t eng_render_desc;

/* A draw added to the frame being made, in `*out`; false out of memory */
bool eng_push_draw(nmo_engine_t *engine, nmo_engine_draw_t **out);

/* The render context's state as the other modules read and change it: the attached camera
   (AttachViewpointToCamera), the frame's vertices and draws (a raw draw: no stencil taken), the
   stencil state, the screen mode, the view a scene pass draws from (NULL outside one), the eye a
   pass draws from (false outside one), the ambient light and the background */
nmo_object_id_t eng_render_camera(const nmo_engine_t *engine);
void eng_render_attach_camera(nmo_engine_t *engine, nmo_object_id_t camera);
size_t eng_render_vertex_count(const nmo_engine_t *engine);
nmo_engine_vertex_t *eng_render_push_vertex(nmo_engine_t *engine);
nmo_engine_draw_t *eng_render_draws(nmo_engine_t *engine, size_t *count);
nmo_engine_draw_t *eng_render_add_draw(nmo_engine_t *engine);
nmo_engine_stencil_t *eng_render_stencil(nmo_engine_t *engine);
int32_t eng_render_screen_mode(const nmo_engine_t *engine);
const float *eng_render_scene_view(const nmo_engine_t *engine);
bool eng_render_pass_eye(const nmo_engine_t *engine, eng_matrix_t *out);
uint32_t eng_render_ambient_light(const nmo_engine_t *engine);
void eng_render_background(const nmo_engine_t *engine, uint32_t *argb, nmo_object_id_t *texture);

/* CKRenderContext::GetFirstFreeStencilBits: the first of the 8 stencil bits unused since the
   last stencil clear; with none left the blocks clear the stencil (Clear(CK_RENDER_CLEARSTENCIL)):
   the engine starts over at bit 0 */
int32_t eng_render_first_free_stencil_bit(nmo_engine_t *engine);
/* CKRenderContext::UsedStencilBits */
void eng_render_use_stencil_bits(nmo_engine_t *engine, uint32_t bits);
/* Quads in world space (four corners, UVs each, a color each) as one transparent triangle
   draw of `object`: `texture`, blended source_blend/dest_blend, without the depth test or write */
void eng_render_push_quads(nmo_engine_t *engine, nmo_object_id_t object, const nmo_vector_t *corners,
                           const float (*uvs)[2], const uint32_t *colors, int32_t quads,
                           nmo_object_id_t texture, int32_t source_blend, int32_t dest_blend);

/* The render context's CK_RENDER_FLAGS */
uint32_t eng_render_options(const nmo_engine_t *engine);

#endif /* ENG_RENDER_CONTEXT_CONTEXT_H */

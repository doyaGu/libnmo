/**
 * @file render/context/context.h
 * @brief The render manager and render context as the blocks change them:
 *        what is shown, the attached camera, materials, 2D entities and
 *        lights in their run time state, the background, the fog, the
 *        screen mode. The host draws (nmo_engine_render.h).
 *
 *        Textures, materials, meshes, 3D sprites and 2D entities are their
 *        own modules (objects/texture/texture.h, objects/material/material.h, objects/mesh/mesh.h,
 *        objects/sprite3d/sprite3d.h, objects/entity2d/entity2d.h); cameras and projection the
 *        view's (render/view/view.h), lights the lighting's (render/lighting/lighting.h),
 *        render passes the frame's (render/frame/frame.h). Their run time state still
 *        sits in eng_render_t.
 */

#ifndef ENG_RENDER_CONTEXT_CONTEXT_H
#define ENG_RENDER_CONTEXT_CONTEXT_H

#include "../../kernel/base/base.h"
#include "../../kernel/entity3d/transform.h"

#include "core/nmo_math.h"
#include "engine/nmo_engine_render.h"
#include "engine/nmo_engine_block.h"
#include "object/builtin/nmo_mesh_schemas.h"

/* A mesh made at run time (TT Sky's), with what CKMesh would hold */
typedef struct eng_mesh {
    nmo_object_id_t id;
    int32_t vertex_count;
    nmo_vertex_t *vertices;
    uint32_t *colors;
    uint32_t *speculars; /* the prelit vertices' specular colors; NULL for black */
    uint32_t version;    /* eng_mesh_next_version() when a block changes its colors */
    int32_t face_count;
    uint16_t *indices;
    nmo_face_t *faces;
    int32_t material_count;
    nmo_object_id_t *materials;
    bool prelit;
} eng_mesh_t;

/*
 * A file mesh as it is at run time: its vertices (with the normals CK
 * rebuilds on load when the file stored none) and colors, once a block
 * changed them or the normals had to be built.
 */
typedef struct eng_mesh_copy {
    nmo_allocator_t *storage;
    nmo_object_id_t mesh;
    nmo_vertex_t *vertices;
    uint32_t *colors;   /* NULL: the file's */
    uint32_t *speculars; /* the vertices' specular colors; NULL: the file's */
    bool prelit;
    uint32_t version;   /* bumped by each change */
    bool geometry_changed;
    nmo_vector_t bary_center;
    float radius;
    /* Its material channels: the file's, then the ones blocks added; each channel's
       uvs (owned) are NULL when it uses the mesh's own */
    ENG_VEC(nmo_engine_channel_t) channels;
    /* Its faces and material groups once a block changed them (ApplyGlobalMaterial,
       ReplaceMaterial); NULL: the file's. Each group is its material, 0 for none. */
    nmo_face_t *faces;
    nmo_object_id_t *groups;
    int32_t group_count;
    uint32_t flags; /* VXMESH_FLAGS as blocks set them (wrap, forced transparency) */
} eng_mesh_copy_t;

/* A screen mode of the engine's one render driver (4:3, in 16 and 32 bits) */
typedef struct eng_screen_mode {
    int32_t width, height, bpp;
} eng_screen_mode_t;

#define ENG_SCREEN_MODE_COUNT 6
extern const eng_screen_mode_t eng_screen_modes[ENG_SCREEN_MODE_COUNT];

typedef struct eng_render_size {
    int32_t width, height;
} eng_render_size_t;

typedef struct eng_camera_target {
    nmo_object_id_t id, target;
} eng_camera_target_t;

/* A camera's runtime projection members, initialized from the file on first write. */
typedef struct eng_camera_state {
    nmo_object_id_t id;
    float fov, orthographic_zoom, near_plane, far_plane;
    uint32_t projection_type;
} eng_camera_state_t;

/* A CKMaterial once a block changed it or the host asked for it: the file's, then the changes */
typedef struct eng_material {
    nmo_object_id_t id;
    nmo_engine_material_t desc;
} eng_material_t;

/* A CK2dEntity as CK2_3D keeps it (RCK2dEntity's members) */
typedef struct eng_2d {
    nmo_object_id_t id;
    uint32_t flags;          /* CK_2DENTITY_FLAGS */
    nmo_rect_t rect;         /* m_Rect, in render context pixels */
    nmo_rect_t homogeneous;  /* m_HomogeneousRect, with CK_2DENTITY_USEHOMOGENEOUSCOORD */
    nmo_rect_t source;       /* m_SourceRect */
    int32_t z_order;
    nmo_object_id_t material;
    nmo_object_id_t parent;  /* 0: a child of the background or foreground root */
    nmo_rect_t extents;      /* m_VtxPos, as UpdateExtents left it */
    nmo_rect_t source_extents; /* m_SrcRect */
    bool destroyed;
} eng_2d_t;

/* A CKLight's state the blocks change: its color, activity and VxLight data, and a target light's target */
typedef struct eng_light {
    nmo_object_id_t id;
    float color[4];
    bool active;
    int32_t type;          /* VXLIGHT_TYPE */
    float range;
    float attenuation[3];  /* constant, linear, quadratic */
    float hot_spot;        /* the inner cone (InnerSpotCone) */
    float fall_off;        /* the outer cone (OuterSpotCone) */
    float fall_off_shape;  /* Falloff */
    bool specular;
    nmo_object_id_t target; /* CKTargetLight's; 0 for none */
} eng_light_t;

/* CKSprite3D keeps size in its local box; signed extents are preserved. */
typedef struct eng_sprite3d {
    nmo_object_id_t id, material;
    uint32_t mode;
    nmo_vector2_t min, max, offset;
    nmo_rect_t uv_rect;
} eng_sprite3d_t;

/* An image of a texture's slot, decoded the first time the host asks for it */
typedef struct eng_image {
    nmo_object_id_t texture;
    int32_t slot;
    int32_t width, height;
    uint8_t *rgba;
    uint32_t version;
} eng_image_t;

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

typedef struct eng_sprite_text_owned {
    nmo_object_id_t id;
    char *text;
} eng_sprite_text_owned_t;

typedef struct eng_effect_port {
    nmo_guid_t type;
    const char *name;
} eng_effect_port_t;

typedef struct eng_render {
    int32_t screen_mode;      /* the render context's mode, of the engine's driver's list */
    eng_render_size_t player_size; /* explicitly supplied by a host */
    size_t player_views;          /* open SDL player views using the logical frame */
    /* The eye's world matrix of the scene being drawn, for render callbacks that turn things to it;
       NULL outside eng_draw_scene */
    const float *scene_view;
    /* The transparent objects of the main frame, and the frames drawn so far */
    ENG_VEC(eng_transparent_t) transparents;
    uint32_t transparent_frame;
    ENG_VEC(eng_env_map_t) env_maps;
    ENG_VEC(eng_entity_callback_t) entity_callbacks;
    /* The render context's stencil states as callbacks set them, given to each draw made, and
       the stencil bits used since the last stencil clear (m_StencilFreeMask) */
    nmo_engine_stencil_t stencil;
    uint32_t stencil_used;
    /* The frame's render passes, each with the draws from its first; the pass being made (-1:
       none) and the eye a pass draws from (eng_render_viewpoint's while it draws) */
    ENG_VEC(nmo_engine_pass_t) passes;
    ENG_VEC(size_t) pass_firsts;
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

    ENG_VEC(nmo_engine_vertex_t) vertices; /* the frame's triangles */

    /* The render context's viewport (m_ViewportData: left, top, width, height): SetViewRect's,
       made the attached camera's ratio at each frame while CK_RENDER_USECAMERARATIO is on; the
       whole render context until either */
    bool viewport_set;
    int32_t viewport[4];
    /* The views asked for this frame, and those made, each with the draws from its first */
    ENG_VEC(eng_view_request_t) view_requests;
    /* The buffer copies asked for since the frame before, and the frame's */
    ENG_VEC(nmo_engine_buffer_copy_t) copy_requests;
    ENG_VEC(nmo_engine_buffer_copy_t) copies;
    ENG_VEC(nmo_engine_view_t) views;
    ENG_VEC(size_t) view_firsts;
    bool making_views;

    /* What nmo_engine_render_frame() handed out last */
    ENG_VEC(nmo_engine_draw_t) draws;
} eng_render_t;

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
void eng_render_copy_buffer(nmo_engine_t *engine, nmo_object_id_t texture, int32_t face, const float src[4],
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
bool eng_render_pass_eye(const nmo_engine_t *engine, float out[16]);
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

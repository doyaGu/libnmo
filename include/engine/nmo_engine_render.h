/**
 * @file nmo_engine_render.h
 * @brief What the engine's render context would draw, for a host to draw it.
 */

#ifndef NMO_ENGINE_RENDER_H
#define NMO_ENGINE_RENDER_H

#include "core/nmo_color.h"
#include "engine/nmo_engine.h"
#include "object/nmo_object_struct_defs.h"

#define NMO_ENGINE_RENDER_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_RENDER_API_TIER NMO_API_TIER_ADVANCED_C

/*
 * The engine keeps the render state the blocks change, as CK2_3D keeps it:
 * what is shown (CKObject::Show), the camera the render context looks
 * through, materials, 2D entities, lights, the background and the fog. A
 * host draws it: nmo_engine_render_frame() walks the scene the way
 * CKRenderedScene::Draw does and lists what to draw in order, and the
 * meshes, materials and textures it names are read with the functions
 * below. Nothing here rasterizes.
 *
 * The render context is the size of the screen mode (640x480 until TT
 * Change ScreenMode changes it); 2D positions are in its pixels, and a host
 * scales the whole frame to its window. Colors are ARGB, as VxColor packs
 * them. Matrices are 16 floats, VxMatrix's rows.
 */

#ifdef __cplusplus
extern "C" {
#endif

/** Append a material-effect parameter description and return its selector index.
 * Built-in indices precede custom registrations. A null type removes the
 * effect-specific input. The engine owns a copy of the parameter name.
 * Registers port metadata for Set Material Effect. */
NMO_API nmo_status_t nmo_engine_register_material_effect_port(nmo_engine_t *engine, nmo_guid_t type,
                                                              const char *name, int32_t *index);

typedef enum nmo_engine_draw_kind {
    NMO_ENGINE_DRAW_MESH = 0,     /* a 3D entity's current mesh, at its world matrix */
    NMO_ENGINE_DRAW_QUAD = 1,     /* a 2D entity, or a character of text */
    NMO_ENGINE_DRAW_TRIANGLES = 2, /* world space triangles a particle system draws */
    NMO_ENGINE_DRAW_SPRITE_TEXT = 3, /* a CKSpriteText: text a host draws with a system font */
    NMO_ENGINE_DRAW_SPRITE3D = 4,  /* a CKSprite3D: a world space quad with its material, unlit */
    NMO_ENGINE_DRAW_LINES = 5,     /* world space lines a particle system draws */
    NMO_ENGINE_DRAW_PRIMITIVE = 6  /* world space triangles or lines a render callback draws */
} nmo_engine_draw_kind_t;

/* A vertex of NMO_ENGINE_DRAW_TRIANGLES, _LINES and _PRIMITIVE: world position, texture
   coordinates, ARGB color, and the world normal a lit primitive has */
typedef struct nmo_engine_vertex {
    float x, y, z;
    float u, v;
    uint32_t color;
    float nx, ny, nz;
} nmo_engine_vertex_t;

/* The stencil test a draw renders with, as the render context's VXRENDERSTATE_STENCIL* states
   were when it was made: VXCMP `func`, VXSTENCILOP `fail`, `zfail` and `pass` */
typedef struct nmo_engine_stencil {
    bool enabled;
    int32_t func, fail, zfail, pass;
    uint32_t ref, mask, write_mask;
} nmo_engine_stencil_t;

/*
 * Something to draw. A mesh uses its materials; a quad uses `material`
 * (CKMaterial::SetAsCurrent, vertex color its diffuse), or when it has
 * none, `texture` alpha blended (srcalpha, invsrcalpha), clamped and
 * modulated by `color` at its top and `color2` at its bottom: a character
 * of text, whose top edge leans by `skew` pixels (the font's italic).
 */
typedef struct nmo_engine_draw {
    nmo_engine_draw_kind_t kind;
    nmo_object_id_t object; /* the 3D or 2D entity; 0 for text */
    nmo_object_id_t mesh;
    float world[16];
    float rect[4];          /* quad: left, top, right, bottom in render context pixels */
    float uv[4];            /* quad: its texture coordinates, the same way */
    nmo_object_id_t material;
    nmo_object_id_t texture;
    uint32_t color, color2;
    uint32_t specular;      /* quad: a specular color added after texturing (Planar Filter's
                               Additional Color); black adds nothing */
    float skew;
    bool nearest;           /* text of a font with Disable Filter */
    bool background;        /* a background 2D entity: no depth test or write */
    bool transparent;       /* blended: the draws come in the order to draw them (CK's scene
                               graph: the transparent objects after the opaque ones, sorted) */
    bool no_z_test, no_z_write; /* VX_MOVEABLE_NOZBUFFERTEST / NOZBUFFERWRITE */
    bool wireframe;             /* a mesh drawn with the global render mode set to wireframe */
    bool z_only;            /* VX_MOVEABLE_ZBUFONLY: depth written, no color */
    /* A mesh drawn with a projection of its own (TT Sky's): fov > 0 */
    float fov, near_plane, far_plane;
    /* Triangles: the frame's vertices from first_vertex, textured with `texture`
       (modulated, clamped), blended source_blend/dest_blend (VXBLEND_MODE)
       unless `blend` is false, no lighting, no culling, alpha tested (alpha > 0)
       when `alpha_test`; world[12..14] is their emitter's position.
       Lines: pairs of the frame's vertices from first_vertex, untextured, blended
       the same way, no z write */
    int32_t first_vertex, vertex_count;
    bool alpha_test;
    /* A 3D sprite: two triangles of the frame's vertices from first_vertex, colored with its
       material's diffuse, drawn with `material` and no lighting */
    /* Triangles, and a quad with no material that sets `blend` (Planar Filter, a sprite): its
       blending; such a quad is alpha tested (alpha > 0) too when `alpha_test` (a transparent
       sprite). A sprite's quad textures `texture`, the sprite itself, with nearest filtering. */
    int32_t source_blend, dest_blend;
    bool blend;
    /* A primitive (a block's DrawPrimitive in a render callback): triangles of the frame's
       vertices from first_vertex, or pairs of them when `lines`, drawn with `material` set as
       current (none: opaque, textured with `texture` modulated, clamped and linear when it is
       not 0, else untextured) in the vertices' colors without lighting, or lit
       with their normals when `lit`; lines are untextured. No culling when `two_sided`. A
       render context's post render callback's are `post`: drawn after the transparent draws,
       in order. A primitive with `projection_z_scale` (not 0) is drawn with the projection's
       depth translation (VxMatrix [3][2]) scaled by it: a block's trick against z fighting
       (Mark System's 1.001). One with `no_fog` is drawn without the fog
       (VXRENDERSTATE_FOGENABLE off). */
    bool lines, lit, two_sided, post;
    float projection_z_scale;
    bool no_fog;
    /* A primitive with `screen` has its vertices transformed already: x and y in render
       context pixels, z the depth from 0 to 1, each with an rhw of 1, so their texture
       coordinates go across the screen without perspective (Screen Mapping's), no fog */
    bool screen;
    /* A mesh with `fade` (a trail Motion Blur draws in its render callback) draws its
       materials alpha blended (srcalpha, invsrcalpha) at `fade_alpha` times their diffuse
       alpha. */
    bool fade;
    float fade_alpha;
    /* A mesh whose material group of `replaced_material` (non zero) draws with
       `replacing_material` instead (0: the default material): Replace Rendering. */
    nmo_object_id_t replaced_material, replacing_material;
    /* A mesh with `texgen` (non zero) draws its materials generating that VX_EFFECTTEXGEN,
       with the scene's root for referential, over their own effect (Sky Around (CubeMap)'s
       pre-render, which sets VXEFFECT_TEXGEN to VXTEXGEN_SKYMAP and restores it after). */
    int32_t texgen;
    /* A 3D draw renders with `stencil` (Planar Reflection's and Planar Shadow's plane masks).
       A mesh with `stencil_only` (VX_MOVEABLE_STENCILONLY) writes 1 to every stencil bit where
       it passes a less-or-equal depth test, and no color or depth. One `mirrored` has its
       winding inverted (VX_MOVEABLE_INDIRECTMATRIX: a reflection). A primitive with no
       material is blended source_blend/dest_blend when `blend`, without z write when
       `no_z_write`. */
    nmo_engine_stencil_t stencil;
    bool stencil_only;
    bool mirrored;
    /* A post primitive with `clears_stencil` draws nothing: the stencil is cleared to
       `stencil_clear` where it comes (CKRenderContext::Clear(CK_RENDER_CLEARSTENCIL, value)). */
    bool clears_stencil;
    uint32_t stencil_clear;
    /* A mesh `blackened` draws its materials with black diffuse, emissive and ambient
       (ShadowCaster's shadow) */
    bool blackened;
    /* Sprite text: `text` in `rect`, in `color` on nothing (the sprite's transparent
       color), with the font `font_name` of `font_size` (points; pixels when negative,
       as CreateFont takes it), `font_weight` and `italic`, placed by `text_align`
       (CKSPRITETEXT_ALIGNMENT); valid until the next frame */
    const char *text;
    const char *font_name;
    int32_t font_size, font_weight;
    bool italic;
    uint32_t text_align;
    /* A Place's viewport clipping: normalized left, top, right, bottom.
       Hosts clip this draw to that part of the render viewport when clipped. */
    bool clipped;
    float clip_rect[4];
} nmo_engine_draw_t;

typedef struct nmo_engine_light {
    nmo_object_id_t id;
    int32_t type;          /* VXLIGHT_TYPE: 1 point, 2 spot, 3 directional */
    float color[4];        /* r, g, b, a: the color times the power */
    float position[3];
    float direction[3];    /* the light's Z axis */
    float range;
    float attenuation[3];  /* constant, linear, quadratic */
    float inner_cone, outer_cone, falloff;
    bool specular;
} nmo_engine_light_t;

typedef struct nmo_engine_pass nmo_engine_pass_t;
typedef struct nmo_engine_view nmo_engine_view_t;

/* A frame: the view, then what to draw (the engine's until the next call). */
/*
 * CKTexture::CopyContext (Copy Buffer to Texture): the frame's `src` rectangle (left, top,
 * right, bottom in render context pixels) into slot `face` of `texture` at `dest` (texels,
 * the same size). CK copies the back buffer as the block runs, so what the frame before
 * drew: a host copies from the frame it drew last, before drawing this one. The copy goes to the texture as the device
 * holds it: the texture shows it, the engine's image unchanged, until that image changes.
 */
typedef struct nmo_engine_buffer_copy {
    nmo_object_id_t texture;
    int32_t face;
    float src[4], dest[4];
} nmo_engine_buffer_copy_t;

typedef struct nmo_engine_frame {
    int32_t width, height;   /* the render context */
    nmo_object_id_t camera;  /* the attached camera; 0 for none */
    float view[16];          /* the eye's world matrix */
    bool orthographic;
    float fov;               /* horizontal, radians */
    float zoom;
    float near_plane, far_plane;
    uint32_t background_color;
    nmo_object_id_t background_texture;
    int32_t fog_mode;        /* VXFOG_MODE: 0 none, 1 exp, 2 exp2, 3 linear */
    uint32_t fog_color;
    float fog_start, fog_end, fog_density;
    uint32_t ambient_light;
    const nmo_engine_light_t *lights;
    int32_t light_count;
    const nmo_engine_draw_t *draws;
    int32_t draw_count;
    const nmo_engine_vertex_t *vertices; /* what triangle draws use */
    /* The render context's options (CK_RENDER_FLAGS: CK_RENDER_CLEARBACK clears the color
       buffer, the sprite flags are applied already) and global render mode: shading 0 draws
       wireframe, 1 flat, others as the materials say; no textures unless use_textures; a
       wireframe layer over the meshes when wireframe_layer */
    uint32_t render_options;
    int32_t shading;
    bool use_textures, wireframe_layer;
    /* VXRENDERSTATE_ANTIALIAS as blocks set it (TT_SetFSAA): full-scene antialiasing on */
    bool antialias;
    /* The render passes to draw first, in order (a pass has none of its own) */
    const nmo_engine_pass_t *passes;
    int32_t pass_count;
    /* The viewport the 3D draws go to, in render context pixels: left, top, width, height
       (CKRenderContext::GetViewRect); the projection's aspect is its width over its height.
       The 2D draws use the whole render context. */
    int32_t viewport[4];
    /* The scene drawn again into parts of the screen (Additional View), in order: each its
       frame, into its viewport, cleared there as its render options say (CK_RENDER_CLEARVIEWPORT
       limits the clear to the viewport); after the 3D draws, or after everything when
       `over_2d`. A view has none of its own. */
    const nmo_engine_view_t *views;
    int32_t view_count;
    /* The copies of the frame buffer blocks asked for since the frame before (the main frame's
       alone) */
    const nmo_engine_buffer_copy_t *copies;
    int32_t copy_count;
} nmo_engine_frame_t;

struct nmo_engine_view {
    bool over_2d;
    nmo_engine_frame_t frame;
};

/*
 * A render pass (CKRenderContext::SetRenderTarget): `frame` drawn as a frame
 * is, into `viewport` (left, top, width, height in pixels; the frame is its
 * size) of the texture's slot `slot` (a cube map's face, else 0), width x
 * height: Texture Render's view of the scene, ShadowCaster's shadow. The
 * texture then shows what was drawn, until a pass draws it again. The
 * texture's image the engine keeps does not change (CK leaves the system
 * memory copy as it was).
 */
struct nmo_engine_pass {
    nmo_object_id_t texture;
    int32_t slot;
    int32_t width, height;
    int32_t viewport[4];
    nmo_engine_frame_t frame;
};

/**
 * The frame as the render context draws it now, after the render passes the
 * blocks asked for this frame: background 2D entities,
 * then the visible meshes of the level scene and the particle systems'
 * triangles, then the foreground 2D entities with the text drawn on them,
 * each 2D tree in Z order. A target camera turns to its target first
 * (PrepareCameras).
 */
NMO_API nmo_status_t nmo_engine_render_frame(nmo_engine_t *engine, nmo_engine_frame_t *out);

/**
 * The world matrix of the camera the render context draws from now, as
 * nmo_engine_render_frame() gives it in its view, without building the frame:
 * a target camera turns to its target first (as PrepareCameras turns each).
 * The identity when there is no camera.
 */
NMO_API nmo_status_t nmo_engine_camera_view(nmo_engine_t *engine, float out_view[16]);

/** Read the viewpoint used for projection, including a render pass's viewpoint. */
NMO_API bool nmo_engine_render_viewpoint(nmo_engine_t *engine, nmo_matrix_t *out);
/** Project world points into the current render context's pixels and depth. */
NMO_API bool nmo_engine_render_project(nmo_engine_t *engine, const nmo_vector_t *world,
                                      nmo_vector_t *screen, size_t count);
/** Calculate a camera-facing world matrix for the given local normal and up axes. */
NMO_API bool nmo_engine_entity_billboard_matrix(nmo_engine_t *engine, nmo_object_id_t entity,
    const nmo_vector_t *normal, const nmo_vector_t *up, nmo_matrix_t *out);

/** Test the current view and read the cached extents of a 2D or 3D entity. */
NMO_API bool nmo_engine_render_test_view(nmo_engine_t *engine, nmo_object_id_t object, bool hierarchy,
    bool *inside, bool *all_inside, nmo_rect_t *out);

/** CKObject::IsVisible as the blocks left it. */
NMO_API bool nmo_engine_object_is_visible(const nmo_engine_t *engine, nmo_object_id_t id);

/*
 * The screen modes of the engine's one render driver, as TT List
 * ScreenModes lists them: the sizes (and depths) a render context can
 * have. A player picks one before the game starts, and TT Change
 * ScreenMode picks another while it runs.
 */
NMO_API int32_t nmo_engine_screen_mode_count(void);
/** Mode `mode`'s width, height and bits per pixel (each optional); false past the list. */
NMO_API bool nmo_engine_screen_mode_info(int32_t mode, int32_t *out_width, int32_t *out_height,
                                         int32_t *out_bpp);
/** Retain a player view whose logical frame follows the selected screen mode.
 * Pair each successful view creation with a release when the view closes. */
NMO_API void nmo_engine_retain_player_view(nmo_engine_t *engine);
NMO_API void nmo_engine_release_player_view(nmo_engine_t *engine);
/** Set the logical player render context supplied by an embedding host, in pixels.
 * Pass (0, 0) to release it. A retained player view then uses the selected
 * screen mode. With no retained view, Get Width and Get Height return zero. */
NMO_API nmo_status_t nmo_engine_set_player_render_size(nmo_engine_t *engine, int32_t width, int32_t height);

/** The render context's mode now (0, 640 x 480, until changed). */
NMO_API int32_t nmo_engine_screen_mode(const nmo_engine_t *engine);
/** Change the render context's mode; NMO_ERR_INVALID_ARGUMENT for one past the list. */
NMO_API nmo_status_t nmo_engine_set_screen_mode(nmo_engine_t *engine, int32_t mode);

/*
 * A material channel of a mesh (CKMesh::AddChannel): drawn over the mesh's
 * faces with its own material, blended source_blend/dest_blend.
 */
typedef struct nmo_engine_channel {
    nmo_object_id_t material;
    int32_t source_blend, dest_blend; /* VXBLEND_MODE */
    bool active;
    bool lit;          /* not VXCHANNEL_NOTLIT */
    const float *uvs;  /* two a vertex; NULL: the mesh's own */
    uint16_t mask;     /* the faces whose channel_mask has it; 0: every face */
} nmo_engine_channel_t;

typedef struct nmo_engine_mesh {
    int32_t vertex_count;
    const nmo_vertex_t *vertices; /* position, normal, uv */
    const uint32_t *colors;       /* prelit vertex colors (ARGB); NULL for none */
    /* prelit vertex specular colors (ARGB), added after texturing (RCKMesh::DefaultRender turns
       VXRENDERSTATE_SPECULARENABLE on for a prelit mesh); NULL for black */
    const uint32_t *speculars;
    int32_t face_count;
    const uint16_t *indices;      /* three a face */
    const nmo_face_t *faces;      /* each face's material group */
    int32_t material_count;       /* the material groups */
    bool prelit;                  /* VXMESH_PRELITMODE: colors, not lighting */
    bool wrap_u, wrap_v;
    uint32_t version;             /* changes when blocks change the vertices or colors */
    int32_t channel_count;
    const nmo_engine_channel_t *channels;
} nmo_engine_mesh_t;

/**
 * A mesh as it is now: the file's, with the normals CK rebuilds from the
 * faces when the file saved none, and the UVs and colors blocks changed
 * (Texture Scroller, Set Prelit Color); false when `mesh` is none.
 */
NMO_API bool nmo_engine_mesh(const nmo_engine_t *engine, nmo_object_id_t mesh,
                             nmo_engine_mesh_t *out);
/** The material of a mesh's material group; 0 for none. */
NMO_API nmo_object_id_t nmo_engine_mesh_material(const nmo_engine_t *engine,
                                                 nmo_object_id_t mesh, int32_t group);
/** Read an entity's current mesh ID. */
NMO_API nmo_object_id_t nmo_engine_entity_mesh_id(const nmo_engine_t *engine,
                                                  nmo_object_id_t entity);
/** Read a material's live texture ID. */
NMO_API nmo_object_id_t nmo_engine_material_texture(nmo_engine_t *engine,
                                                     nmo_object_id_t material);
/** Read a 3D sprite's current size and material, either output may be NULL. */
NMO_API bool nmo_engine_sprite3d_get(nmo_engine_t *engine, nmo_object_id_t sprite,
                                   nmo_vector2_t *out_size, nmo_object_id_t *out_material);
NMO_API bool nmo_engine_sprite3d_set_size(nmo_engine_t *engine, nmo_object_id_t sprite,
                                        nmo_vector2_t size);
/** Create a 3D sprite in the active runtime scene. Return 0 on failure. */
NMO_API nmo_object_id_t nmo_engine_sprite3d_create(nmo_engine_t *engine, const char *name);
/** Bind a runtime material to a 3D sprite. Pass 0 to clear it. */
NMO_API bool nmo_engine_sprite3d_set_material(nmo_engine_t *engine, nmo_object_id_t sprite,
    nmo_object_id_t material);

/* A material as it is now (CKMaterial's members); enums are VX* values. */
typedef struct nmo_engine_material {
    float diffuse[4], ambient[4], specular[4], emissive[4]; /* r, g, b, a */
    float power;
    nmo_object_id_t texture;
    int32_t texture_blend;  /* VXTEXTURE_BLENDMODE */
    int32_t min_filter, mag_filter;
    int32_t address_mode;
    uint32_t border_color;
    int32_t source_blend, dest_blend;
    int32_t shade_mode, fill_mode;
    bool two_sided;
    bool z_write;
    int32_t z_func;
    bool alpha_blend;
    bool alpha_test;
    int32_t alpha_func;
    uint8_t alpha_ref;
    /* VX_EFFECTTEXGEN the texture coordinates come from (VXEFFECT_TEXGEN, VXEFFECT_TEXGENREF):
       0 the mesh's, 1 transform, 2 reflect, 3 chrome, 4 planar; on a cube map 31 reflect,
       32 sky (the camera space position), 33 normals, 34 positions */
    int32_t texgen;
    nmo_object_id_t texgen_referential; /* VXEFFECT_TEXGENREF's 3D entity; 0 for the scene's root */
} nmo_engine_material_t;

/** False when `material` is no CKMaterial. */
NMO_API bool nmo_engine_material(const nmo_engine_t *engine, nmo_object_id_t material,
                                 nmo_engine_material_t *out);
/** Create a runtime material with default settings. Return 0 on failure. */
NMO_API nmo_object_id_t nmo_engine_material_create(nmo_engine_t *engine, const char *name);
/** Set diffuse or specular color. A null color leaves that channel group unchanged. */
NMO_API bool nmo_engine_material_set_colors(nmo_engine_t *engine, nmo_object_id_t material,
    const nmo_color_t *diffuse, const nmo_color_t *specular);
/** Set the blend factors, blending enable and depth-write flag together. */
NMO_API bool nmo_engine_material_set_blending(nmo_engine_t *engine, nmo_object_id_t material,
    bool enabled, int32_t source, int32_t destination, bool depth_write);

typedef struct nmo_engine_image {
    int32_t width, height;
    const uint8_t *rgba;  /* the engine's until the texture changes */
    uint32_t version;     /* changes when the image does */
    bool mipmapped;       /* CKTexture::GetMipmapCount() != 0: the device builds its mipmaps */
} nmo_engine_image_t;

/** The texture eviction generation observed by a renderer before drawing. */
NMO_API uint32_t nmo_engine_texture_flush_generation(const nmo_engine_t *engine);

/**
 * The image of the texture's current slot, RGBA, from the file's own data
 * or the file it names (read through the host's resolver), with its
 * transparent color made transparent. False when there is none to read.
 */
NMO_API bool nmo_engine_texture_image(nmo_engine_t *engine, nmo_object_id_t texture,
                                      nmo_engine_image_t *out);
/** Read the current texture dimensions, falling back to stored bitmap metadata. */
NMO_API bool nmo_engine_texture_dimensions(nmo_engine_t *engine, nmo_object_id_t texture,
                                          int32_t *out_width, int32_t *out_height);
/** True when the texture is a cube map: its slots 0 to 5 are the faces +X, -X, +Y, -Y, +Z, -Z. */
NMO_API bool nmo_engine_texture_cube_map(const nmo_engine_t *engine, nmo_object_id_t texture);
/** A cube map's face `face` (0 to 5) as nmo_engine_texture_image() gives the current slot. */
NMO_API bool nmo_engine_texture_face_image(nmo_engine_t *engine, nmo_object_id_t texture,
                                           int32_t face, nmo_engine_image_t *out);
/** The mipmap levels the texture's file saves (CKTexture's user mipmaps); 0 for none. */
NMO_API int32_t nmo_engine_texture_user_mipmap_count(const nmo_engine_t *engine,
                                                     nmo_object_id_t texture);
/**
 * A saved mipmap level (1 is half the image), RGBA with the transparent
 * color made transparent; false when the texture saves no such level.
 */
NMO_API bool nmo_engine_texture_user_mipmap(nmo_engine_t *engine, nmo_object_id_t texture,
                                            int32_t level, nmo_engine_image_t *out);

NMO_API void nmo_engine_sprite3d_set_mode(nmo_engine_t *engine, nmo_object_id_t id, uint32_t mode);
NMO_API bool nmo_engine_sprite3d_exists(nmo_engine_t *engine, nmo_object_id_t id);
NMO_API bool nmo_engine_entity_render_flags(nmo_engine_t *engine, nmo_object_id_t id, uint32_t *flags);
NMO_API void nmo_engine_entity_set_render_flags(nmo_engine_t *engine, nmo_object_id_t id, uint32_t flags);
NMO_API void nmo_engine_entity_set_render_priority(nmo_engine_t *engine, nmo_object_id_t id, int32_t priority);
NMO_API void nmo_engine_render_set_options(nmo_engine_t *engine, uint32_t value);
NMO_API void nmo_engine_render_set_shading(nmo_engine_t *engine, int32_t value);
NMO_API void nmo_engine_render_enable_textures(nmo_engine_t *engine, bool value);
NMO_API void nmo_engine_render_enable_wireframe(nmo_engine_t *engine, bool value);
NMO_API void nmo_engine_render_clear_background(nmo_engine_t *engine, bool clear);
NMO_API void nmo_engine_render_set_depth_only(nmo_engine_t *engine, const char *attribute_name);
NMO_API void nmo_engine_material_assign_texture(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t texture);

typedef struct nmo_engine_behavior_statistics {
    float frame_time;
    int32_t active_objects_executed;
    int32_t behaviors_executed;
    int32_t building_blocks_executed;
    int32_t links_parsed;
    int32_t links_delayed;
} nmo_engine_behavior_statistics_t;

NMO_API void nmo_engine_render_profile(nmo_engine_t *engine, bool enable);
NMO_API nmo_engine_behavior_statistics_t nmo_engine_behavior_statistics(const nmo_engine_t *engine);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_RENDER_H */

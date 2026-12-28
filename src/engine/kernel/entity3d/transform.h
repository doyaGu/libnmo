/**
 * @file kernel/entity3d/transform.h
 * @brief 3D entities' matrices and hierarchy (VxMath's row convention), and
 *        the geometry the blocks ask of them.
 */

#ifndef ENG_KERNEL_ENTITY3D_TRANSFORM_H
#define ENG_KERNEL_ENTITY3D_TRANSFORM_H

#include "../base/base.h"
#include "core/nmo_math.h"

/* A VxMatrix: rows 0 to 2 the X, Y and Z axes, row 3 the position. */
typedef nmo_matrix_t eng_matrix_t;

/* A scoped observer of direct host writes to entity world matrices. */
typedef struct eng_host_world_write_observer {
    void (*write)(void *user, nmo_object_id_t entity, const eng_matrix_t *world);
    void *user;
} eng_host_world_write_observer_t;

typedef nmo_vector_t eng_vector_t;

/* Dense execution order. Offsets are relative to the owning engine in its
 * region. Zero selects an ID lookup (heap worlds and oversized regions).
 * The creation generation lives in eng_entity_t::instance. */
typedef struct eng_entity_slot {
    nmo_object_id_t id;
    uint32_t transform_offset, render_offset, state_offset;
} eng_entity_slot_t;

/*
 * A CK3dEntity's matrices and place in the hierarchy: its parent and its
 * children, in order (indexes into the engine's entities, -1 for none).
 */
typedef struct eng_entity {
    nmo_object_id_t id;
    nmo_class_id_t class_id; /* immutable object class ID set at eng_entity_add */
    uint32_t slot;     /* 1-based execution slot index; 0 if unbound */
    uint32_t instance; /* monotonic non-zero handle/creation instance */
    eng_matrix_t world;
    eng_matrix_t local;
    uint32_t moveable_flags;
    int32_t render_priority; /* CK3dEntity::SetZOrder: the saved Z order, then the run time's */
    uint32_t entity_flags; /* CK3dEntity::GetFlags, including PORTAL */
    float animation_lod; /* CKCharacter's runtime animation LOD; initially one */
    nmo_object_id_t exclusive_animation; /* BodyPart's secondary animation gate */
    int32_t parent;
    int32_t first_child, last_child;
    int32_t next_sibling, prev_sibling;
    bool scene_active; /* Scene activity also exists on entities without scripts. */
    bool destroyed;
    bool hidden; /* mirrored from eng_set_hidden / eng_entities_sync */
    bool in_last_frame_list; /* registered in engine->last_frame_entities */
    /* CK3dEntity::SetBoundingBox (VX_MOVEABLE_USERBOX): the box set, in the entity's space */
    bool user_box;
    eng_vector_t user_min, user_max;
} eng_entity_t;

/* Derived render / frame-boundary state separated from authoritative transform columns. */
typedef struct eng_entity_render {
    /* CKSceneGraphNode's frustum flags (ENG_FRUSTUM_*), as the last render or test left them */
    uint8_t frustum;
    /* CK3dEntity::GetRenderExtents: its rectangle in the render context's pixels, as the last
       render (or test that updates it) left it */
    nmo_rect_t render_extents;
    /* The world matrix at the start of the frame, saved while CK_3DENTITY_UPDATELASTFRAME is set */
    bool has_last_frame;
    eng_matrix_t last_frame;
} eng_entity_render_t;

/* CKSGN_INSIDEFRUSTUM: all of it was inside; CKSGN_OUTSIDEFRUSTUM: none of it was */
#define ENG_FRUSTUM_INSIDE 1u
#define ENG_FRUSTUM_OUTSIDE 2u

/* A ray's hit on an entity's mesh, in the entity's space */
typedef struct eng_ray_hit {
    eng_vector_t point;
    eng_vector_t normal;     /* the vertex normals interpolated, not normalized */
    int32_t face;
    int32_t vertices[3];     /* the face's vertex indices */
    eng_vector_t corners[3]; /* and their positions */
    float distance;          /* VxIntersectionDesc::Distance: along pos1 -> pos2, 1 at pos2 */
    float u, v;              /* the texture coordinates there (TexU, TexV) */
} eng_ray_hit_t;

void eng_matrix_identity(eng_matrix_t *m);
void eng_matrix_multiply(eng_matrix_t *result, const eng_matrix_t *a, const eng_matrix_t *b);
/* Vx3DMultiplyMatrix4, including the projection column; b is applied first. */
void eng_matrix_multiply4(eng_matrix_t *result, const eng_matrix_t *a, const eng_matrix_t *b);
/* On singular inputs write identity and report that no inverse exists. */
bool eng_matrix_inverse(eng_matrix_t *result, const eng_matrix_t *a);
/* Recover missing animation channels. Principal axes use polar/spectral
 * decomposition; otherwise use CK's normalized-row decomposition. Outputs
 * may be NULL and are left unchanged if no finite decomposition is found. */
bool eng_matrix_decompose(const eng_matrix_t *matrix, bool principal_axes,
                            eng_matrix_t *rotation, eng_vector_t *scale);
/* CK's non-unit matrix conversion normalizes X and Y and rebuilds Z.
 * Failed conversions leave outputs unchanged. */
bool eng_quaternion_from_matrix(const eng_matrix_t *matrix, nmo_quaternion_t *out);
bool eng_matrix_from_quaternion(eng_matrix_t *matrix, const nmo_quaternion_t *quaternion);
/* VxQuaternion::FromMatrix(MatIsUnit): no normalizing (FromEulerAngles's conversion) */
void eng_quaternion_from_unit_matrix(const eng_matrix_t *matrix, nmo_quaternion_t *out);
/* VxQuaternion::ToMatrix also computes zero and nonfinite inputs directly. */
void eng_matrix_from_quaternion_unchecked(eng_matrix_t *matrix, const nmo_quaternion_t *quaternion);
/* Shortest-arc Slerp; close inputs use the native unnormalized linear blend. */
nmo_quaternion_t eng_quaternion_slerp(float step, nmo_quaternion_t a, nmo_quaternion_t b);
void eng_vector_transform(eng_vector_t *result, const eng_matrix_t *m, const eng_vector_t *v);
void eng_vector_rotate(eng_vector_t *result, const eng_matrix_t *m, const eng_vector_t *v);
/* VxBbox::TransformFrom; the results can be the inputs */
void eng_box_transform(const eng_matrix_t *m, const eng_vector_t *min, const eng_vector_t *max,
                       eng_vector_t *out_min, eng_vector_t *out_max);
void eng_vector_normalize(eng_vector_t *v);
eng_vector_t eng_vector_cross(const eng_vector_t *a, const eng_vector_t *b);
void eng_matrix_from_rotation(eng_matrix_t *result, const eng_vector_t *axis, float angle);
void eng_matrix_from_euler(eng_matrix_t *result, float ax, float ay, float az);
void eng_matrix_to_euler(const eng_matrix_t *m, float *ax, float *ay, float *az);
nmo_status_t eng_load_entities(nmo_engine_t *engine, const eng_range_t *range);
nmo_status_t eng_add_entity(nmo_engine_t *engine, nmo_object_id_t id);
int32_t eng_entity_index(const nmo_engine_t *engine, nmo_object_id_t id);
void eng_entity_set_world_matrix(nmo_engine_t *engine, int32_t index, const eng_matrix_t *m,
                                 bool keep_children);
void eng_entity_set_local_matrix(nmo_engine_t *engine, int32_t index, const eng_matrix_t *m,
                                 bool keep_children);
void eng_entity_transform(nmo_engine_t *engine, int32_t index, eng_vector_t *dest,
                          const eng_vector_t *src, int32_t ref);
void eng_entity_inverse_transform(nmo_engine_t *engine, int32_t index, eng_vector_t *dest,
                                  const eng_vector_t *src, int32_t ref);
void eng_entity_transform_vector(nmo_engine_t *engine, int32_t index, eng_vector_t *dest,
                                 const eng_vector_t *src, int32_t ref, bool inverse_transform);
void eng_entity_set_position(nmo_engine_t *engine, int32_t index, const eng_vector_t *position,
                             int32_t ref, bool keep_children);
eng_vector_t eng_entity_position(nmo_engine_t *engine, int32_t index, int32_t ref);
void eng_entity_translate(nmo_engine_t *engine, int32_t index, const eng_vector_t *vector,
                          int32_t ref, bool keep_children);
void eng_entity_rotate(nmo_engine_t *engine, int32_t index, const eng_vector_t *axis, float angle,
                       int32_t ref, bool keep_children);
/* CKRenderManager::PreProcess: the world matrices of the entities with CK_3DENTITY_UPDATELASTFRAME,
   saved for the frame (an entity without the flag drops its saved one) */
void eng_entity_note_last_frame(nmo_engine_t *engine, int32_t index);
void eng_entities_save_last_frame(nmo_engine_t *engine);
/* CK3dEntity::GetLastFrameMatrix: the matrix saved this frame, else the world matrix */
const eng_matrix_t *eng_entity_last_frame_matrix(nmo_engine_t *engine, int32_t index);
bool eng_entity_quaternion(nmo_engine_t *engine, int32_t index, nmo_quaternion_t *out, int32_t ref);
/* KeepScale restores local scale after propagating the new world rotation;
 * that restoration follows children even when KeepChildren was requested. */
bool eng_entity_set_quaternion(nmo_engine_t *engine, int32_t index, const nmo_quaternion_t *quaternion,
    int32_t ref, bool keep_children, bool keep_scale);
void eng_entity_set_quaternion_unchecked(nmo_engine_t *engine, int32_t index,
    const nmo_quaternion_t *quaternion, int32_t ref, bool keep_children, bool keep_scale);
eng_vector_t eng_entity_scale(nmo_engine_t *engine, int32_t index, bool local);
void eng_entity_set_scale(nmo_engine_t *engine, int32_t index, const eng_vector_t *scale,
                          bool keep_children, bool local);
void eng_entity_add_scale(nmo_engine_t *engine, int32_t index, const eng_vector_t *scale,
                          bool keep_children, bool local);
void eng_entity_set_orientation(nmo_engine_t *engine, int32_t index, const eng_vector_t *dir,
                                const eng_vector_t *up, const eng_vector_t *right, int32_t ref,
                                bool keep_children);
void eng_entity_orientation(nmo_engine_t *engine, int32_t index, eng_vector_t *dir,
                            eng_vector_t *up, eng_vector_t *right, int32_t ref);
void eng_entity_look_at(nmo_engine_t *engine, int32_t index, const eng_vector_t *position,
                        int32_t ref, bool keep_children);
bool eng_entity_set_parent(nmo_engine_t *engine, int32_t index, int32_t parent,
                           bool keep_world_position);
bool eng_entity_bary_center(nmo_engine_t *engine, int32_t index, eng_vector_t *out);
bool eng_entity_has_mesh(nmo_engine_t *engine, int32_t index);
float eng_entity_radius(nmo_engine_t *engine, int32_t index);
bool eng_entity_local_box(nmo_engine_t *engine, int32_t index, eng_vector_t *min,
                          eng_vector_t *max);
bool eng_entity_world_box(nmo_engine_t *engine, int32_t index, eng_vector_t *min,
                          eng_vector_t *max);
/* World bounds of the entity and its descendants, excluding empty geometry. */
bool eng_entity_hierarchical_box(nmo_engine_t *engine, int32_t root, eng_vector_t *min,
    eng_vector_t *max);
/* CK3dEntity::SetBoundingBox: the entity's box from now on, given in its own space (`local`) or
 * the world's (kept in its own as VxBbox::TransformFrom the inverse world matrix has it); `min`
 * NULL takes it away. The box queries, the frustum tests and a meshless entity's radius use it;
 * a new current mesh takes it away. */
void eng_entity_set_user_box(nmo_engine_t *engine, int32_t index, const eng_vector_t *min,
    const eng_vector_t *max, bool local);
/* RCK3dEntity::IsInViewFrustrum through a camera's `view_projection`
 * (eng_camera_view_projection): its box set (SetBoundingBox), else its current mesh's box (a
 * sprite's rectangle), or its origin when it has no mesh; marks it inside when all of it is, outside when none of it is, never clearing a
 * mark. False, unmarked, for a mesh without vertices. With `update` (a render's test, flags with
 * a low byte) its render extents start empty and take the box's rectangle in `viewport` (x, y,
 * width, height) when any of it is in view; a meshless entity's are always its origin's pixel. */
bool eng_entity_in_view_frustum(nmo_engine_t *engine, int32_t index,
    const eng_matrix_t *view_projection, const int32_t viewport[4], bool update);
/* RCK3dEntity::IsInViewFrustrumHierarchic: the marks cleared, then its hierarchy's world box
 * tested (in view, unmarked, when no entity of it has a box) */
bool eng_entity_in_view_frustum_hierarchic(nmo_engine_t *engine, int32_t index,
    const eng_matrix_t *view_projection);
/* CK3dEntity::IsAllInsideFrustrum / IsAllOutsideFrustrum: the marks the last render (or test)
 * left; false for no entity */
bool eng_entity_all_inside_frustum(const nmo_engine_t *engine, int32_t index);
bool eng_entity_all_outside_frustum(const nmo_engine_t *engine, int32_t index);
bool eng_ray_box(const eng_vector_t *origin, const eng_vector_t *dir, const eng_vector_t *min,
                 const eng_vector_t *max);
int eng_entity_ray_intersection(nmo_engine_t *engine, int32_t index, const eng_vector_t *pos1,
                                const eng_vector_t *pos2, eng_ray_hit_t *hit);
/* VxIntersect::PointInFace: the projection axes of the face's dominant normal in `i1`, `i2`;
   0 outside. */
int eng_point_in_face(const float *p, const float *a, const float *b, const float *c,
                      const nmo_vector_t *n, int *i1, int *i2);
/* FloorManager's vertical line query, using upward faces within its 80-degree limit. */
bool eng_entity_floor_height(nmo_engine_t *engine, int32_t index, const eng_vector_t *position,
    bool box, bool first, float *height);

void eng_entity_ignore_animations(nmo_engine_t *engine, int32_t entity, bool ignore, bool hierarchy);

/* CKCurve::GetPos: the world position at `step` (0..1) of the curve's length */
bool eng_curve_position(nmo_engine_t *engine, nmo_object_id_t curve, float step, eng_vector_t *out);
/* CKCurve::GetPos with Dir: also the world direction along the curve there, normalized */
bool eng_curve_position_dir(nmo_engine_t *engine, nmo_object_id_t curve, float step, eng_vector_t *out,
                            eng_vector_t *dir);
/* CKCurve::GetLocalPos: the same in the curve's space */
bool eng_curve_local_position(nmo_engine_t *engine, nmo_object_id_t curve, float step, eng_vector_t *out);
/* CKCurve::UpdateMesh: its line mesh's vertices in the curve's space, malloc'ed; false for a
   curve of fewer than two points */
bool eng_curve_mesh_points(nmo_engine_t *engine, nmo_object_id_t curve, eng_vector_t **out,
                           int32_t *count);
/* CKCurve::GetLength, in the curve's local space after fitting and tangents. */
bool eng_curve_length(nmo_engine_t *engine, nmo_object_id_t curve, float *out);
/* CKCurvePoint::GetTangents: the point's in and out tangents in its curve's space; false when it is on no curve */
bool eng_curve_point_tangents(nmo_engine_t *engine, nmo_object_id_t point, eng_vector_t *in,
                              eng_vector_t *out);
/* CKCurvePoint::GetLength: the curve's length up to the point, in its curve's space; false when it
   is on no curve */
bool eng_curve_point_length(nmo_engine_t *engine, nmo_object_id_t point, float *out);

/* A destroyed 3D entity leaves the hierarchy (its children keep where they are); the kernel
   lets go of it last, after the modules' pre-delete (kernel/lifecycle/run.c) */
void eng_entities_sync(nmo_engine_t *engine);
void eng_entity_pre_delete(nmo_engine_t *engine, nmo_object_id_t id);

bool eng_entity_set_current_mesh(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t mesh);

/* kernel/entity3d/frustum.c */
/* CKRasterizerContext::ComputeBoxVisibility through VxTransformBox2D: 0 when all of the box is
   out of one plane (or it is not a box), 2 when no corner is out of any, else 1; when not 0, its
   normalized screen bounds in `out` (may be NULL). */
int eng_box_visibility(const nmo_matrix_t *matrix, const nmo_vector_t *min,
    const nmo_vector_t *max, nmo_rect_t *out);
/* The same for up to eight points (a box's corners, a sprite's quad) */
int eng_points_visibility(const nmo_matrix_t *matrix, const double (*points)[3], int count, nmo_rect_t *out);
/* VxTransformBox2D: normalized screen bounds, including native near-plane expansion. */
bool eng_project_box(const nmo_matrix_t *matrix, const nmo_vector_t *min,
    const nmo_vector_t *max, nmo_rect_t *out);

/* The module's manager, which src/engine/modules.c adds to every engine */
extern const eng_manager_desc_t eng_entities_desc;

#endif /* ENG_KERNEL_ENTITY3D_TRANSFORM_H */

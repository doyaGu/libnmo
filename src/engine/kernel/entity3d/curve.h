/* CKCurve's and CKCurvePoint's properties and a curve's control points, the world's. */
#ifndef ENG_KERNEL_ENTITY3D_CURVE_H
#define ENG_KERNEL_ENTITY3D_CURVE_H

#include "../base/base.h"

enum { ENG_CURVE_OPEN=1, ENG_CURVE_STEPS=2, ENG_CURVE_FITTING=4, ENG_CURVE_PROPERTIES_ALL=7 };
enum { ENG_CURVEPOINT_TCB=1, ENG_CURVEPOINT_LINEAR=2, ENG_CURVEPOINT_PROPERTIES_ALL=3 };

typedef struct eng_curvepoint_properties {
    float bias, tension, continuity;
    int32_t linear;
} eng_curvepoint_properties_t;

typedef struct eng_curve_properties {
    int32_t opened, step_count;
    float fitting_coeff;
} eng_curve_properties_t;

typedef struct eng_curve_points {
    nmo_object_id_t *ids; /* engine IDs, in curve order */
    size_t count;
} eng_curve_points_t;

/* The curve module's state (the engine's curves): the view eng_curve_points() hands out. A
   curve's properties and control points are the world's CKCurve layer, a point's the world's
   CKCurvePoint layer. */
typedef struct eng_curves {
    nmo_object_id_t *view;
    size_t view_capacity;
    eng_curve_points_t points;
} eng_curves_t;

bool eng_curve_get_properties(const nmo_engine_t *engine, nmo_object_id_t curve, eng_curve_properties_t *out);
bool eng_curve_set_properties(nmo_engine_t *engine, nmo_object_id_t curve, const eng_curve_properties_t *properties);
bool eng_curvepoint_get_properties(const nmo_engine_t *engine, nmo_object_id_t point, eng_curvepoint_properties_t *out);
bool eng_curvepoint_set_properties(nmo_engine_t *engine, nmo_object_id_t point, const eng_curvepoint_properties_t *properties);
/* The curve's control points that are live curve points, in its order. The view lasts until the
   next read or change of any curve's control points. */
const eng_curve_points_t *eng_curve_points(nmo_engine_t *engine, nmo_object_id_t curve);
bool eng_curve_clone_points(nmo_allocator_t *storage, eng_curve_points_t *out, const eng_curve_points_t *points);
bool eng_curve_set_points(nmo_engine_t *engine, nmo_object_id_t curve, const eng_curve_points_t *points);
bool eng_curve_remove_point(nmo_engine_t *engine, nmo_object_id_t curve, nmo_object_id_t point);
/* CKCurve::InsertControlPoint inserts before a present precursor, or appends. */
bool eng_curve_insert_point(nmo_engine_t *engine, nmo_object_id_t curve, nmo_object_id_t precursor, nmo_object_id_t point);
/* The curve a point is on: the first live curve listing it, else the one it names; 0 for none */
nmo_object_id_t eng_curve_of_point(nmo_engine_t *engine, nmo_object_id_t point);

/* CK2dCurve::GetLength and GetPos on a 2D curve parameter value (curve.c); false for no curve */
bool eng_curve2d_length(const void *curve, size_t size, float *out_length);
bool eng_curve2d_pos(const void *curve, size_t size, float step, float out[2]);

/* The module's manager, which src/engine/modules.c adds to every engine */
extern const eng_manager_desc_t eng_curves_desc;

#endif /* ENG_KERNEL_ENTITY3D_CURVE_H */

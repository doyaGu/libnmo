#include "../../engine_internal.h"
#include "engine/nmo_engine_overlay.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

#include <math.h>

bool eng_camera_view_projection(nmo_engine_t *engine, nmo_object_id_t camera,
    eng_matrix_t *out, eng_vector_t *near_origin)
{
    int32_t entity = eng_entity_index(engine,camera);
    const nmo_camera_state_t *state = entity >= 0 ? nmo_type_query_object_get_ancestor_state_by_guid(engine->types,eng_find_object(engine,camera),CKPGUID_CAMERA) : NULL;
    if (state == NULL) return false;
    float front, back, fov = state->fov, zoom = state->orthographic_zoom;
    eng_camera_planes(engine,camera,&front,&back); eng_camera_fov(engine,camera,&fov);
    eng_camera_orthographic_zoom(engine,camera,&zoom);
    double aspect = state->aspect_width > 0 && state->aspect_height > 0 ? (double)state->aspect_width/state->aspect_height : 1;
    double depth = (double)back-front;
    eng_matrix_t projection = {{{0}}}, inverse; eng_matrix_identity(&inverse);
    uint32_t projection_type = state->projection_type; eng_camera_projection_type(engine,camera,&projection_type);
    if (projection_type & 1u) {
        double scale = cos((double)fov*.5)/sin((double)fov*.5);
        projection.m[0][0] = (float)scale; projection.m[1][1] = (float)(scale*aspect);
        projection.m[2][2] = (float)(back/depth); projection.m[3][2] = (float)(-(double)front*back/depth); projection.m[2][3] = 1;
    } else {
        projection.m[0][0] = zoom; projection.m[1][1] = (float)(zoom*aspect);
        projection.m[2][2] = (float)(1/depth); projection.m[3][2] = (float)(-front/depth); projection.m[3][3] = 1;
    }
    eng_matrix_inverse(&inverse,&engine->entities.data[entity].world);
    eng_matrix_multiply4(out,&projection,&inverse);
    if (near_origin != NULL) eng_entity_transform(engine,entity,near_origin,&(eng_vector_t){0,0,front},-1);
    return true;
}

bool nmo_engine_curve_project(nmo_engine_t *engine, nmo_object_id_t curve, float step,
    nmo_vector_t *screen, float *camera_depth)
{
    if (engine == NULL || screen == NULL || camera_depth == NULL) return false;
    int32_t entity = eng_entity_index(engine, curve);
    if (entity < 0) return false;
    int32_t camera = eng_entity_index(engine, eng_render_camera(engine));
    nmo_vector_t local = {0}, world, in_camera;
    eng_curve_local_position(engine, curve, step, &local);
    eng_entity_transform(engine, entity, &world, &local, -1);
    eng_render_project(engine, &world, screen);
    eng_entity_transform(engine, entity, &in_camera, &local, camera);
    *camera_depth = in_camera.z;
    return true;
}

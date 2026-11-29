#include "../../engine_internal.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

#include <math.h>

static eng_vector_t row(const eng_matrix_t *matrix, int index)
{
    return (eng_vector_t){matrix->m[index][0],matrix->m[index][1],matrix->m[index][2]};
}

static const nmo_camera_state_t *camera_state(nmo_engine_t *engine)
{
    nmo_object_t *object = eng_entity_index(engine,eng_render_camera(engine)) >= 0 ? eng_find_object(engine,eng_render_camera(engine)) : NULL;
    return object != NULL ? nmo_type_query_object_get_ancestor_state_by_guid(engine->types,object,CKPGUID_CAMERA) : NULL;
}

void eng_render_viewpoint(nmo_engine_t *engine, eng_matrix_t *out)
{
    eng_matrix_identity(out);
    /* a pass's eye, else the attached camera's */
    if (!eng_render_pass_eye(engine, &out->m[0][0]) && camera_state(engine) != NULL) {
        *out = engine->entities.data[eng_entity_index(engine, eng_render_camera(engine))].world;
    }
}

void eng_render_project(nmo_engine_t *engine, const eng_vector_t *world, eng_vector_t *screen)
{
    eng_matrix_t eye, inverse;
    eng_render_viewpoint(engine,&eye); eng_matrix_identity(&inverse); eng_matrix_inverse(&inverse,&eye);
    eng_vector_t point; eng_vector_transform(&point,&inverse,world);
    const nmo_camera_state_t *camera = camera_state(engine);
    uint32_t projection_type = camera != NULL ? camera->projection_type : 1;
    float fov = camera != NULL ? camera->fov : .5f, zoom = camera != NULL ? camera->orthographic_zoom : 1;
    float near_plane = 1, far_plane = 4000;
    if (camera != NULL) {
        eng_camera_projection_type(engine,eng_render_camera(engine),&projection_type);
        eng_camera_fov(engine,eng_render_camera(engine),&fov);
        eng_camera_orthographic_zoom(engine,eng_render_camera(engine),&zoom);
        eng_camera_planes(engine,eng_render_camera(engine),&near_plane,&far_plane);
    }
    bool perspective = (projection_type & 1u) != 0;
    int32_t viewport[4];
    eng_render_viewport(engine,viewport); /* the projection's aspect and where it maps to */
    float aspect = viewport[3] != 0 ? (float)viewport[2]/(float)viewport[3] : 1.0f, depth = far_plane-near_plane;
    float w = perspective ? point.z : 1;
    if (w == 0) { *screen = (eng_vector_t){0}; return; }
    double half = (double)fov*.5;
    float scale = perspective ? (float)(cos(half)/sin(half)) : zoom;
    *screen = (eng_vector_t){
        (float)viewport[0]+(point.x*scale/w*.5f+.5f)*(float)viewport[2],
        (float)viewport[1]+(.5f-point.y*scale*aspect/w*.5f)*(float)viewport[3],
        (perspective ? (point.z*far_plane-near_plane*far_plane)/depth : (point.z-near_plane)/depth)/w};
}

void eng_entity_billboard_matrix(nmo_engine_t *engine, int32_t entity,
    const eng_vector_t *normal, const eng_vector_t *up, eng_matrix_t *out)
{
    eng_matrix_t eye, local, view;
    eng_render_viewpoint(engine,&eye); eng_matrix_identity(&local); eng_matrix_identity(&view);
    eng_vector_t dir = row(&eye,2), vu = row(&eye,1), right = row(&eye,0);
    eng_vector_normalize(&dir); eng_vector_normalize(&vu); eng_vector_normalize(&right);
    eng_vector_t cross = eng_vector_cross(up,normal);
    const eng_vector_t columns[] = {*normal,*up,cross};
    for (int i = 0; i < 3; i++) {
        local.m[0][i] = columns[i].x; local.m[1][i] = columns[i].y; local.m[2][i] = columns[i].z;
    }
    dir = (eng_vector_t){-dir.x,-dir.y,-dir.z}; right = (eng_vector_t){-right.x,-right.y,-right.z};
    memcpy(view.m[0],&dir,sizeof(dir)); memcpy(view.m[1],&vu,sizeof(vu)); memcpy(view.m[2],&right,sizeof(right));
    eng_matrix_multiply(out,&view,&local);
    memcpy(out->m[3],engine->entities.data[entity].world.m[3],3*sizeof(float));
    /* Ballance's 3DTransfo.dll applies this matrix without restoring mesh scale. */
}

bool nmo_engine_render_viewpoint(nmo_engine_t *engine, nmo_matrix_t *out)
{
    if (engine == NULL || out == NULL) return false;
    eng_render_viewpoint(engine, out);
    return true;
}

bool nmo_engine_render_project(nmo_engine_t *engine, const nmo_vector_t *world,
                                nmo_vector_t *screen, size_t count)
{
    if (engine == NULL || world == NULL || screen == NULL) return false;
    for (size_t i = 0; i < count; ++i) eng_render_project(engine, &world[i], &screen[i]);
    return true;
}

bool nmo_engine_entity_billboard_matrix(nmo_engine_t *engine, nmo_object_id_t entity,
    const nmo_vector_t *normal, const nmo_vector_t *up, nmo_matrix_t *out)
{
    if (engine == NULL || normal == NULL || up == NULL || out == NULL) return false;
    int32_t index = eng_entity_index(engine, entity);
    if (index < 0) return false;
    eng_entity_billboard_matrix(engine, index, normal, up, out);
    return true;
}

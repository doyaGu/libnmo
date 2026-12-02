/** @file query_scene.c Parameter operations for cameras, lights, materials, textures, 2D entities, objects, groups and collections. */

#include "query_internal.h"

/* ============================================================================
 * Cameras, lights, materials, textures, 2D entities
 * ============================================================================ */

/* CKFloatGetFovCamera */
nmo_status_t eng_qop_get_fov(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                               eng_param_t *out)
{
    (void)src2;
    float fov;
    nmo_object_id_t camera = param_object_of_class(engine, src1, NMO_CID_CAMERA);
    return camera != 0 && eng_camera_fov(engine, camera, &fov) ? write_float(engine, out, fov) : NMO_OK;
}

/* CKFloatGetZoomCamera */
nmo_status_t eng_qop_get_orthographic_zoom(nmo_engine_t *engine, eng_param_t *src1,
                                             eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    float zoom;
    nmo_object_id_t camera = param_object_of_class(engine, src1, NMO_CID_CAMERA);
    return camera != 0 && eng_camera_orthographic_zoom(engine, camera, &zoom)
               ? write_float(engine, out, zoom)
               : NMO_OK;
}

/* CKFloatGetLengthCurve, as the plugin names it: the camera's front plane */
nmo_status_t eng_qop_get_near_clip(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                     eng_param_t *out)
{
    (void)src2;
    float near_plane, far_plane;
    nmo_object_id_t camera = param_object_of_class(engine, src1, NMO_CID_CAMERA);
    return camera != 0 && eng_camera_planes(engine, camera, &near_plane, &far_plane)
               ? write_float(engine, out, near_plane)
               : NMO_OK;
}

/* CKFloatGetBackPlaneCamera */
nmo_status_t eng_qop_get_far_clip(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    (void)src2;
    float near_plane, far_plane;
    nmo_object_id_t camera = param_object_of_class(engine, src1, NMO_CID_CAMERA);
    return camera != 0 && eng_camera_planes(engine, camera, &near_plane, &far_plane)
               ? write_float(engine, out, far_plane)
               : NMO_OK;
}

/* CK2dVectorGetAspectRatioCamera: the saved width and height */
nmo_status_t eng_qop_get_aspect_ratio(nmo_engine_t *engine, eng_param_t *src1,
                                        eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    const nmo_camera_state_t *camera =
        (const nmo_camera_state_t *)param_state(engine, src1, NMO_CID_CAMERA);
    if (camera == NULL) {
        return NMO_OK;
    }
    const float aspect[2] = {(float)camera->aspect_width, (float)camera->aspect_height};
    return write_floats(engine, out, aspect, 2u);
}

/* CK3dEntityGetTargetTargetCamera: the live target, 0 for none */
nmo_status_t eng_qop_get_camera_target(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t camera = param_object_of_class(engine, src1, NMO_CID_TARGETCAMERA);
    return camera != 0 ? write_u32(engine, out, (uint32_t)eng_camera_target(engine, camera)) : NMO_OK;
}

/* CK3dEntityGetTargetTargetLight: the target as it is now */
nmo_status_t eng_qop_get_light_target(nmo_engine_t *engine, eng_param_t *src1,
                                        eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    const nmo_targetlight_state_t *light =
        (const nmo_targetlight_state_t *)param_state(engine, src1, NMO_CID_TARGETLIGHT);
    if (light == NULL) {
        return NMO_OK;
    }
    nmo_object_id_t target =
        light->has_target ? nmo_world_ref(engine->world, (nmo_object_id_t)param_u32(engine, src1), &light->target) : 0;
    return write_u32(engine, out, target != 0 && nmo_world_has(engine->world, target) ? (uint32_t)target : 0u);
}

/* CKFloatGetRangeLight: the range as it is now */
nmo_status_t eng_qop_get_light_range(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                       eng_param_t *out)
{
    (void)src2;
    const nmo_light_state_t *light = (const nmo_light_state_t *)param_state(engine, src1, NMO_CID_LIGHT);
    return light != NULL ? write_float(engine, out, light->light_data.range) : NMO_OK;
}

/* CKColorGetColorLight: the color as it is now */
nmo_status_t eng_qop_get_light_color(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                       eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t id = param_object_of_class(engine, src1, NMO_CID_LIGHT);
    const nmo_light_state_t *light = id != 0 ? eng_light(engine, id) : NULL;
    if (light == NULL) return NMO_OK;
    const nmo_color_t *diffuse = &light->light_data.diffuse;
    const float color[4] = {diffuse->r, diffuse->g, diffuse->b, diffuse->a};
    return write_floats(engine, out, color, 4u);
}

/* CKTextureGetTextureMaterial: the material's texture as it is now */
nmo_status_t eng_qop_get_texture(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                   eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t id = param_object_of_class(engine, src1, NMO_CID_MATERIAL);
    return eng_material(engine, id) != NULL
        ? write_u32(engine, out, (uint32_t)eng_material_texture(engine, id)) : NMO_OK;
}

/* CKIntGetWidthTexture, CKIntGetHeightTexture: the image's, decoded the first time */
static nmo_status_t op_texture_size(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *out,
                                    bool height)
{
    nmo_object_id_t id = param_object_of_class(engine, src1, NMO_CID_TEXTURE);
    nmo_engine_image_t image;
    if (id == 0 || !nmo_engine_texture_image(engine, id, &image)) {
        return NMO_OK;
    }
    return write_u32(engine, out, (uint32_t)(height ? image.height : image.width));
}

nmo_status_t eng_qop_get_texture_width(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    return op_texture_size(engine, src1, out, false);
}

nmo_status_t eng_qop_get_texture_height(nmo_engine_t *engine, eng_param_t *src1,
                                          eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    return op_texture_size(engine, src1, out, true);
}

/* CKIntGetSlotCountTexture: the slots as they are now (a loaded movie's frames) */
nmo_status_t eng_qop_get_texture_slot_count(nmo_engine_t *engine, eng_param_t *src1,
                                              eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t id = param_object_of_class(engine, src1, NMO_CID_TEXTURE);
    const eng_texture_t *texture = id != 0 ? eng_texture(engine, id) : NULL;
    return texture != NULL ? write_u32(engine, out, (uint32_t)texture->slot_count) : NMO_OK;
}

/* CKIntGetSlotCountSprite: the saved slots */
nmo_status_t eng_qop_get_sprite_slot_count(nmo_engine_t *engine, eng_param_t *src1,
                                             eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    const nmo_sprite_state_t *sprite = (const nmo_sprite_state_t *)param_state(engine, src1, NMO_CID_SPRITE);
    return sprite != NULL ? write_u32(engine, out, sprite->bitmap.slot_count) : NMO_OK;
}

/* CK2dEntity::GetSize of the entity's rectangle, in render context pixels */
static bool param_2d_size(nmo_engine_t *engine, const eng_param_t *param, float *width, float *height)
{
    nmo_object_id_t id = (nmo_object_id_t)param_u32(engine, param);
    const nmo_2dentity_state_t *entity = eng_2d(engine, id);
    if (entity == NULL) {
        return false;
    }
    *width = entity->rect.right - entity->rect.left;
    *height = entity->rect.bottom - entity->rect.top;
    return true;
}

/* CKIntGetWidth2dEntity, CKIntGetHeight2dEntity: truncated */
nmo_status_t eng_qop_get_2d_width(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    (void)src2;
    float width, height;
    return param_2d_size(engine, src1, &width, &height) ? write_u32(engine, out, (uint32_t)(int32_t)width)
                                                        : NMO_OK;
}

nmo_status_t eng_qop_get_2d_height(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                     eng_param_t *out)
{
    (void)src2;
    float width, height;
    return param_2d_size(engine, src1, &width, &height) ? write_u32(engine, out, (uint32_t)(int32_t)height)
                                                        : NMO_OK;
}

/* CK2dVectorGetSize2dEntity */
nmo_status_t eng_qop_get_2d_size(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                   eng_param_t *out)
{
    (void)src2;
    float size[2];
    return param_2d_size(engine, src1, &size[0], &size[1]) ? write_floats(engine, out, size, 2u) : NMO_OK;
}

/* CK2dVectorGetSizeRect */
nmo_status_t eng_qop_get_rect_size(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                     eng_param_t *out)
{
    (void)src2;
    const float size[2] = {param_component(engine, src1, 2) - param_component(engine, src1, 0),
                           param_component(engine, src1, 3) - param_component(engine, src1, 1)};
    return write_floats(engine, out, size, 2u);
}

/* CK2dVectorGetCenterRect */
nmo_status_t eng_qop_get_rect_center(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                       eng_param_t *out)
{
    (void)src2;
    const float left = param_component(engine, src1, 0), top = param_component(engine, src1, 1);
    const float center[2] = {(param_component(engine, src1, 2) - left) * 0.5f + left,
                             (param_component(engine, src1, 3) - top) * 0.5f + top};
    return write_floats(engine, out, center, 2u);
}

/* CKStringGetTextSpriteText: the saved text */
nmo_status_t eng_qop_get_text(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t id = (nmo_object_id_t)param_u32(engine, src1);
    const char *text = id != 0 ? eng_sprite_text_get(engine, id) : NULL;
    if (text == NULL) {
        return NMO_OK;
    }
    return eng_param_write(engine, out, text, strlen(text) + 1u);
}

/* IntGetWidthNoneNone, IntGetHeightNoneNone: the render context's */
nmo_status_t eng_qop_get_view_width(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                      eng_param_t *out)
{
    (void)src1;
    (void)src2;
    return write_u32(engine, out, (uint32_t)eng_render_player_size(engine).width);
}

nmo_status_t eng_qop_get_view_height(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                       eng_param_t *out)
{
    (void)src1;
    (void)src2;
    return write_u32(engine, out, (uint32_t)eng_render_player_size(engine).height);
}

/* CKRectGetViewRect: the whole render context */
nmo_status_t eng_qop_get_view_rect(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                     eng_param_t *out)
{
    (void)src1;
    (void)src2;
    const eng_screen_mode_t *mode = screen_mode(engine);
    const float rect[4] = {0.0f, 0.0f, (float)mode->width, (float)mode->height};
    return write_floats(engine, out, rect, 4u);
}

/* CK2dVectorGetScreenOrigin: the window is at the screen's origin */
nmo_status_t eng_qop_get_screen_origin(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    (void)src1;
    (void)src2;
    const float origin[2] = {0.0f, 0.0f};
    return write_floats(engine, out, origin, 2u);
}

/* ============================================================================
 * Objects, classes, groups and collections
 * ============================================================================ */

/* CKBoolDerivedFromIdId: the first object is of the second's class */
nmo_status_t eng_qop_is_derived_from(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                       eng_param_t *out)
{
    nmo_object_id_t a = (nmo_object_id_t)param_u32(engine, src1), b = (nmo_object_id_t)param_u32(engine, src2);
    if (a == 0 || b == 0 || !nmo_world_has(engine->world, a) || !nmo_world_has(engine->world, b)) {
        return NMO_OK;
    }
    return write_u32(engine, out, object_is_of_class(engine, a, nmo_world_class(engine->world, b)) ? 1u : 0u);
}

/* CKBeObjectCastCKBeObject: the object when it is of the result's class, else 0 */
nmo_status_t eng_qop_dynamic_cast(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t id = (nmo_object_id_t)param_u32(engine, src1);
    const int32_t wanted = result_class(out);
    const bool is = id != 0 && nmo_world_has(engine->world, id) &&
                    (wanted == 0 || object_is_of_class(engine, id, wanted));
    return write_u32(engine, out, is ? (uint32_t)id : 0u);
}

/* CKIdGetGroupTypeGroup: CKGroup::GetCommonClassID, the closest class all the objects are of */
nmo_status_t eng_qop_get_group_type(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                      eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t group = (nmo_object_id_t)param_u32(engine, src1);
    int32_t count = group != 0 ? nmo_engine_group_count(engine, group) : -1;
    if (count < 0) {
        return write_u32(engine, out, 0u);
    }
    nmo_object_id_t first = count > 0 ? nmo_engine_group_object(engine, group, 0) : 0;
    nmo_class_id_t common = first != 0 ? nmo_world_class(engine->world, first) : NMO_CID_BEOBJECT;
    for (int32_t i = 1; i < count; i++) {
        nmo_object_id_t object = nmo_engine_group_object(engine, group, i);
        if (object == 0 || object_is_of_class(engine, object, common)) {
            continue;
        }
        /* CKGetCommonParent: up from the common class until the object is of it */
        uint32_t parent = (uint32_t)common;
        while (parent != 0 && !object_is_of_class(engine, object, (int32_t)parent)) {
            parent = nmo_type_registry_get_class_parent(engine->types, parent);
        }
        common = parent != 0 ? (int32_t)parent : NMO_CID_OBJECT;
    }
    return write_u32(engine, out, (uint32_t)common);
}

/* CKBoolEqualGroupGroup: the same objects */
nmo_status_t eng_qop_groups_equal(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    nmo_object_id_t a = (nmo_object_id_t)param_u32(engine, src1), b = (nmo_object_id_t)param_u32(engine, src2);
    int32_t count_a = a != 0 ? nmo_engine_group_count(engine, a) : -1;
    int32_t count_b = b != 0 ? nmo_engine_group_count(engine, b) : -1;
    if (count_a < 0) {
        return write_u32(engine, out, count_b < 0 ? 1u : 0u);
    }
    if (count_b < 0 || count_a != count_b) {
        return write_u32(engine, out, 0u);
    }
    for (int32_t i = 0; i < count_a; i++) {
        nmo_object_id_t object = nmo_engine_group_object(engine, a, i);
        bool found = object == 0;
        for (int32_t j = 0; j < count_b && !found; j++) {
            found = nmo_engine_group_object(engine, b, j) == object;
        }
        if (!found) {
            return write_u32(engine, out, 0u);
        }
    }
    return write_u32(engine, out, 1u);
}

/* CKBoolEqualDataArrayDataArray: the same columns and values */
nmo_status_t eng_qop_arrays_equal(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    nmo_object_id_t a = (nmo_object_id_t)param_u32(engine, src1), b = (nmo_object_id_t)param_u32(engine, src2);
    int32_t rows_a = a != 0 ? nmo_engine_array_row_count(engine, a) : -1;
    int32_t rows_b = b != 0 ? nmo_engine_array_row_count(engine, b) : -1;
    if (rows_a < 0 || rows_b < 0) {
        return write_u32(engine, out, rows_a < 0 && rows_b < 0 ? 1u : 0u);
    }
    int32_t columns = nmo_engine_array_column_count(engine, a);
    if (rows_a != rows_b || columns != nmo_engine_array_column_count(engine, b)) {
        return write_u32(engine, out, 0u);
    }
    for (int32_t c = 0; c < columns; c++) {
        if (nmo_engine_array_column_type(engine, a, c) != nmo_engine_array_column_type(engine, b, c)) {
            return write_u32(engine, out, 0u);
        }
    }
    for (int32_t c = 0; c < columns; c++) {
        for (int32_t r = 0; r < rows_a; r++) {
            nmo_engine_cell_t cell_a, cell_b;
            if (nmo_engine_array_get_cell(engine, a, r, c, &cell_a) != NMO_OK ||
                nmo_engine_array_get_cell(engine, b, r, c, &cell_b) != NMO_OK) {
                return write_u32(engine, out, 0u);
            }
            bool same;
            if (cell_a.text != NULL || cell_b.text != NULL) {
                same = cell_a.text != NULL && cell_b.text != NULL && strcmp(cell_a.text, cell_b.text) == 0;
            } else if (cell_a.data != NULL || cell_b.data != NULL) {
                same = cell_a.data != NULL && cell_b.data != NULL && cell_a.size == cell_b.size &&
                       nmo_guid_equals(cell_a.parameter_type, cell_b.parameter_type) &&
                       memcmp(cell_a.data, cell_b.data, cell_a.size) == 0;
            } else {
                same = cell_a.value == cell_b.value;
            }
            if (!same) {
                return write_u32(engine, out, 0u);
            }
        }
    }
    return write_u32(engine, out, 1u);
}


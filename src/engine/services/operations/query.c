/**
 * @file query.c
 * @brief The parameter operations that read the objects' state: the getters
 *        of the Parameter Operations plugin on 3D entities, meshes, cameras,
 *        lights, textures, 2D entities, curves, characters, places, groups,
 *        sounds, the render context and the mouse, by the functions the
 *        plugin registers for them (CKFloatGetRadius3dEntity,
 *        CKBoolIsVisible2dEntity, CKIntGetVertexCountMesh, ... and the
 *        input manager's CK2dVectorGetMousePos).
 *
 * As the plugin's functions, a getter of an object that is not there leaves
 * its output as it was. operations.c looks these up after its own table
 * (eng_operation_builtin_query()).
 */

#include "query_internal.h"

/* ============================================================================
 * 3D entities
 * ============================================================================ */

/* CKFloatGetRadius3dEntity */
static nmo_status_t op_get_radius(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                  eng_param_t *out)
{
    (void)src2;
    int32_t entity = param_entity(engine, src1);
    return entity >= 0 ? write_float(engine, out, eng_entity_radius(engine, entity)) : NMO_OK;
}

/* CKVectorGetCenter3dEntity: the middle of the world bounding box */
static nmo_status_t op_get_center_entity(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    int32_t entity = param_entity(engine, src1);
    if (entity < 0) {
        return NMO_OK;
    }
    eng_vector_t min = {0, 0, 0}, max = {0, 0, 0};
    eng_entity_world_box(engine, entity, &min, &max);
    const eng_vector_t center = {(max.x + min.x) * 0.5f, (max.y + min.y) * 0.5f,
                                 (max.z + min.z) * 0.5f};
    return write_vector(engine, out, &center);
}

/* CKVectorGetCenterBox */
static nmo_status_t op_get_center_box(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                      eng_param_t *out)
{
    (void)src2;
    const eng_vector_t center = {(param_component(engine, src1, 0) + param_component(engine, src1, 3)) * 0.5f,
                                 (param_component(engine, src1, 1) + param_component(engine, src1, 4)) * 0.5f,
                                 (param_component(engine, src1, 2) + param_component(engine, src1, 5)) * 0.5f};
    return write_vector(engine, out, &center);
}

/* CKBoxGetHBox3dEntity */
static nmo_status_t op_get_hierarchical_box(nmo_engine_t *engine, eng_param_t *src1,
                                            eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    int32_t entity = param_entity(engine, src1);
    if (entity < 0) {
        return NMO_OK;
    }
    eng_vector_t min = {0, 0, 0}, max = {0, 0, 0};
    eng_entity_hierarchical_box(engine, entity, &min, &max);
    return write_box(engine, out, &min, &max);
}

/* CKBoolIsVisible2dEntity (3D entities too): CKObject::IsVisible */
static nmo_status_t op_is_visible(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                  eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t id = (nmo_object_id_t)param_u32(engine, src1);
    if (id == 0 || !nmo_world_has(engine->world, id)) {
        return NMO_OK;
    }
    return write_u32(engine, out,
                     (eng_object_visibility(engine, id) & CK_OBJECT_VISIBLE) != 0 ? 1u : 0u);
}

/* CKBoolIsActiveBeObject: CKSceneObject::IsActiveInCurrentScene */
static nmo_status_t op_is_active_object(nmo_engine_t *engine, eng_param_t *src1,
                                        eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t id = (nmo_object_id_t)param_u32(engine, src1);
    if (id == 0 || !nmo_world_has(engine->world, id)) {
        return NMO_OK;
    }
    return write_u32(engine, out, nmo_engine_object_is_active(engine, id) ? 1u : 0u);
}

/* CKBoolIsActiveScript: CKBehavior::IsActive */
static nmo_status_t op_is_active_script(nmo_engine_t *engine, eng_param_t *src1,
                                        eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t id = (nmo_object_id_t)param_u32(engine, src1);
    if (id == 0 || !nmo_world_has(engine->world, id)) {
        return NMO_OK;
    }
    return write_u32(engine, out, nmo_engine_behavior_is_active(engine, id) ? 1u : 0u);
}

/* CKBoolIsVectorInBboxVector3dEntity: the world point inside the mesh's local box */
static nmo_status_t op_is_in_entity(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    int32_t entity = param_entity(engine, src2);
    eng_vector_t min, max;
    if (entity < 0 || !eng_entity_has_mesh(engine, entity) ||
        !eng_entity_local_box(engine, entity, &min, &max)) {
        return NMO_OK;
    }
    const eng_vector_t world = {param_component(engine, src1, 0), param_component(engine, src1, 1),
                                param_component(engine, src1, 2)};
    eng_vector_t local;
    eng_entity_inverse_transform(engine, entity, &local, &world, -1);
    const bool inside = local.x >= min.x && local.x <= max.x && local.y >= min.y &&
                        local.y <= max.y && local.z >= min.z && local.z <= max.z;
    return write_u32(engine, out, inside ? 1u : 0u);
}

/* CKBoolIsInObjectArrayObject: the object is in the collection */
static nmo_status_t op_is_in_collection(nmo_engine_t *engine, eng_param_t *src1,
                                        eng_param_t *src2, eng_param_t *out)
{
    nmo_object_id_t id = (nmo_object_id_t)param_u32(engine, src2);
    if (id == 0 || !nmo_world_has(engine->world, id)) {
        return write_u32(engine, out, 0u);
    }
    size_t count = src1 != NULL ? eng_param_value(engine, src1)->size / sizeof(uint32_t) : 0u;
    for (size_t i = 0; i < count; i++) {
        uint32_t element;
        memcpy(&element, eng_param_value(engine, src1)->data + i * sizeof(uint32_t), sizeof(element));
        if (element == (uint32_t)id) {
            return write_u32(engine, out, 1u);
        }
    }
    return write_u32(engine, out, 0u);
}

/* CKBoolCollisionBoxVector: the point inside the box */
static nmo_status_t op_collision_box_vector(nmo_engine_t *engine, eng_param_t *src1,
                                            eng_param_t *src2, eng_param_t *out)
{
    bool inside = true;
    for (size_t i = 0; i < 3; i++) {
        const float v = param_component(engine, src2, i);
        inside = inside && v >= param_component(engine, src1, i + 3) && v <= param_component(engine, src1, i);
    }
    return write_u32(engine, out, inside ? 1u : 0u);
}

/* CKBoolCollisionBoxBox: the boxes overlap */
static nmo_status_t op_collision_box_box(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    bool overlap = true;
    for (size_t i = 0; i < 3; i++) {
        overlap = overlap && param_component(engine, src2, i + 3) <= param_component(engine, src1, i) &&
                  param_component(engine, src2, i) >= param_component(engine, src1, i + 3);
    }
    return write_u32(engine, out, overlap ? 1u : 0u);
}

/*
 * CKBoolCollisionBox3dEntity: a vertex of the entity's mesh in the box. The
 * plugin compares the first three floats as the minimum and the next three
 * as the maximum, the reverse of VxBbox's layout; so does this.
 */
static nmo_status_t op_collision_box_entity(nmo_engine_t *engine, eng_param_t *src1,
                                            eng_param_t *src2, eng_param_t *out)
{
    const nmo_3dentity_state_t *entity = param_state(engine, src2, NMO_CID_3DENTITY);
    nmo_object_id_t mesh_id =
        entity != NULL ? nmo_world_ref(engine->world, (nmo_object_id_t)param_u32(engine, src2), &entity->current_mesh) : 0;
    nmo_engine_mesh_t mesh;
    if (mesh_id == 0 || !nmo_engine_mesh(engine, mesh_id, &mesh)) {
        return NMO_OK;
    }
    for (int32_t i = 0; i < mesh.vertex_count; i++) {
        const nmo_vector_t p = mesh.vertices[i].position;
        if (p.x >= param_component(engine, src1, 0) && p.x <= param_component(engine, src1, 3) &&
            p.y >= param_component(engine, src1, 1) && p.y <= param_component(engine, src1, 4) &&
            p.z >= param_component(engine, src1, 2) && p.z <= param_component(engine, src1, 5)) {
            return write_u32(engine, out, 1u);
        }
    }
    return write_u32(engine, out, 0u);
}

/* CKBoolCollision3dEntity3dEntity: the world boxes overlap */
static nmo_status_t op_collision_entities(nmo_engine_t *engine, eng_param_t *src1,
                                          eng_param_t *src2, eng_param_t *out)
{
    int32_t a = param_entity(engine, src1), b = param_entity(engine, src2);
    if (a < 0 || b < 0) {
        return NMO_OK;
    }
    eng_vector_t min1 = {0, 0, 0}, max1 = {0, 0, 0}, min2 = {0, 0, 0}, max2 = {0, 0, 0};
    eng_entity_world_box(engine, a, &min1, &max1);
    eng_entity_world_box(engine, b, &min2, &max2);
    const bool overlap = min2.x <= max1.x && max2.x >= min1.x && min2.y <= max1.y &&
                         max2.y >= min1.y && min2.z <= max1.z && max2.z >= min1.z;
    return write_u32(engine, out, overlap ? 1u : 0u);
}

/* CKObjectArrayGetMeshList3dEntity: the entity's meshes */
static nmo_status_t op_get_mesh_list(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                     eng_param_t *out)
{
    (void)src2;
    const nmo_3dentity_state_t *entity =
        (const nmo_3dentity_state_t *)param_state(engine, src1, NMO_CID_3DENTITY);
    if (entity == NULL) {
        return NMO_OK;
    }
    nmo_object_id_t owner = (nmo_object_id_t)param_u32(engine, src1);
    uint32_t *ids =
        entity->mesh_count > 0
            ? (uint32_t *)eng_storage_alloc(engine->host_allocator, entity->mesh_count * sizeof(uint32_t))
            : NULL;
    if (entity->mesh_count > 0 && ids == NULL) {
        return NMO_ERR_NOMEM;
    }
    for (uint32_t i = 0; i < entity->mesh_count; i++) {
        ids[i] = (uint32_t)nmo_world_ref(engine->world, owner, &entity->mesh_ids[i]);
    }
    nmo_status_t status = write_ids(engine, out, ids, entity->mesh_count);
    eng_storage_free(engine->host_allocator, ids);
    return status;
}

/* CKPlaceGetRefPlace3DEntity */
static nmo_status_t op_get_reference_place(nmo_engine_t *engine, eng_param_t *src1,
                                           eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    const nmo_3dentity_state_t *entity =
        (const nmo_3dentity_state_t *)param_state(engine, src1, NMO_CID_3DENTITY);
    nmo_object_id_t place =
        entity != NULL ? nmo_world_ref(engine->world, (nmo_object_id_t)param_u32(engine, src1), &entity->place) : 0;
    return write_u32(engine, out, place != 0 && nmo_world_has(engine->world, place) ? (uint32_t)place : 0u);
}

/* CKIntGetAnimationCount3dEntity */
static nmo_status_t op_get_animation_count(nmo_engine_t *engine, eng_param_t *src1,
                                           eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    const nmo_3dentity_state_t *entity =
        (const nmo_3dentity_state_t *)param_state(engine, src1, NMO_CID_3DENTITY);
    return entity != NULL ? write_u32(engine, out, entity->animation_count) : NMO_OK;
}

/* CKObjectAnimationGetAnimation3dEntityInt: the entity's object animation at the index */
static nmo_status_t op_get_object_animation_at(nmo_engine_t *engine, eng_param_t *src1,
                                               eng_param_t *src2, eng_param_t *out)
{
    const nmo_3dentity_state_t *entity =
        (const nmo_3dentity_state_t *)param_state(engine, src1, NMO_CID_3DENTITY);
    if (entity == NULL) {
        return write_u32(engine, out, 0u);
    }
    int32_t index = (int32_t)param_u32(engine, src2);
    nmo_object_id_t animation =
        index >= 0 && (uint32_t)index < entity->animation_count
            ? nmo_world_ref(engine->world, (nmo_object_id_t)param_u32(engine, src1), &entity->animation_ids[index])
            : 0;
    return write_u32(engine, out, (uint32_t)animation);
}

/* CKObjectAnimationGetAnimation3dEntityString: the first whose name contains the string */
static nmo_status_t op_get_object_animation_named(nmo_engine_t *engine, eng_param_t *src1,
                                                  eng_param_t *src2, eng_param_t *out)
{
    const nmo_3dentity_state_t *entity =
        (const nmo_3dentity_state_t *)param_state(engine, src1, NMO_CID_3DENTITY);
    const char *wanted = param_string(engine, src2);
    if (entity == NULL || wanted == NULL) {
        return NMO_OK;
    }
    for (uint32_t i = 0; i < entity->animation_count; i++) {
        nmo_object_id_t animation =
            nmo_world_ref(engine->world, (nmo_object_id_t)param_u32(engine, src1), &entity->animation_ids[i]);
        const char *name = animation != 0 ? nmo_engine_object_name(engine, animation) : NULL;
        if (name != NULL && strstr(name, wanted) != NULL) {
            return write_u32(engine, out, (uint32_t)animation);
        }
    }
    return NMO_OK;
}

/* ============================================================================
 * Meshes
 * ============================================================================ */

static bool param_mesh(nmo_engine_t *engine, const eng_param_t *param, nmo_engine_mesh_t *mesh)
{
    nmo_object_id_t id = (nmo_object_id_t)param_u32(engine, param);
    return id != 0 && nmo_engine_mesh(engine, id, mesh);
}

/* CKIntGetVertexCountMesh */
static nmo_status_t op_get_vertex_count(nmo_engine_t *engine, eng_param_t *src1,
                                        eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    nmo_engine_mesh_t mesh;
    return param_mesh(engine, src1, &mesh) ? write_u32(engine, out, (uint32_t)mesh.vertex_count)
                                           : NMO_OK;
}

/* CKIntGetFaceCountMesh */
static nmo_status_t op_get_face_count(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                      eng_param_t *out)
{
    (void)src2;
    nmo_engine_mesh_t mesh;
    return param_mesh(engine, src1, &mesh) ? write_u32(engine, out, (uint32_t)mesh.face_count)
                                           : NMO_OK;
}

/* CKIntGetRenderedProgressiveMeshVerticesCount: a progressive mesh renders all its vertices here */
static nmo_status_t op_get_pm_vertices(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                       eng_param_t *out)
{
    (void)src2;
    const nmo_mesh_state_t *state = (const nmo_mesh_state_t *)param_state(engine, src1, NMO_CID_MESH);
    return state != NULL && state->has_progressive_mesh ? write_u32(engine, out, state->vertex_count)
                                                        : NMO_OK;
}

/* CKIntGetMaterialCountMesh: the material groups past the mesh's no-material group 0 */
static nmo_status_t op_get_material_count(nmo_engine_t *engine, eng_param_t *src1,
                                          eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    nmo_engine_mesh_t mesh;
    if (!param_mesh(engine, src1, &mesh)) {
        return NMO_OK;
    }
    return write_u32(engine, out, mesh.material_count > 0 ? (uint32_t)mesh.material_count - 1u : 0u);
}

/* CKIntGetChannelCountMesh */
static nmo_status_t op_get_channel_count(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    nmo_engine_mesh_t mesh;
    return param_mesh(engine, src1, &mesh) ? write_u32(engine, out, (uint32_t)mesh.channel_count)
                                           : NMO_OK;
}

/* CKIntGetChannelByMaterialMeshMaterial: -1 for none */
static nmo_status_t op_get_channel_by_material(nmo_engine_t *engine, eng_param_t *src1,
                                               eng_param_t *src2, eng_param_t *out)
{
    nmo_object_id_t mesh_id = (nmo_object_id_t)param_u32(engine, src1);
    eng_mesh_handle_t *copy = mesh_id != 0 ? eng_mesh_handle(engine, mesh_id) : NULL;
    if (copy == NULL) {
        return NMO_OK;
    }
    return write_u32(engine, out,
                     (uint32_t)eng_mesh_channel(copy, (nmo_object_id_t)param_u32(engine, src2)));
}

/* The mesh and the vertex the operands name; false past the vertices */
static bool param_mesh_vertex(nmo_engine_t *engine, const eng_param_t *src1,
                              const eng_param_t *src2, nmo_engine_mesh_t *mesh, int32_t *index)
{
    *index = (int32_t)param_u32(engine, src2);
    return param_mesh(engine, src1, mesh) && *index >= 0 && *index < mesh->vertex_count;
}

/* CKVectorGetVertexPositionMeshInt */
static nmo_status_t op_get_vertex_position(nmo_engine_t *engine, eng_param_t *src1,
                                           eng_param_t *src2, eng_param_t *out)
{
    nmo_engine_mesh_t mesh;
    int32_t index;
    if (!param_mesh_vertex(engine, src1, src2, &mesh, &index)) {
        return NMO_OK;
    }
    return write_floats(engine, out, &mesh.vertices[index].position.x, 3u);
}

/* CKVectorGetVertexNormalMeshInt */
static nmo_status_t op_get_vertex_normal(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    nmo_engine_mesh_t mesh;
    int32_t index;
    if (!param_mesh_vertex(engine, src1, src2, &mesh, &index)) {
        return NMO_OK;
    }
    return write_floats(engine, out, &mesh.vertices[index].normal.x, 3u);
}

/* CK2dVectorGetVertexUvsMeshInt */
static nmo_status_t op_get_vertex_uvs(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                      eng_param_t *out)
{
    nmo_engine_mesh_t mesh;
    int32_t index;
    if (!param_mesh_vertex(engine, src1, src2, &mesh, &index)) {
        return NMO_OK;
    }
    return write_floats(engine, out, &mesh.vertices[index].uv.x, 2u);
}

/* An ARGB dword as a VxColor */
static nmo_status_t write_argb(nmo_engine_t *engine, eng_param_t *out, uint32_t argb)
{
    const float scale = 1.0f / 255.0f;
    const float color[4] = {(float)((argb >> 16) & 0xFFu) * scale, (float)((argb >> 8) & 0xFFu) * scale,
                            (float)(argb & 0xFFu) * scale, (float)((argb >> 24) & 0xFFu) * scale};
    return write_floats(engine, out, color, 4u);
}

/* CKColorGetVertexColorMeshInt: the prelit color; white without any */
static nmo_status_t op_get_vertex_color(nmo_engine_t *engine, eng_param_t *src1,
                                        eng_param_t *src2, eng_param_t *out)
{
    nmo_engine_mesh_t mesh;
    int32_t index;
    if (!param_mesh_vertex(engine, src1, src2, &mesh, &index)) {
        return NMO_OK;
    }
    return write_argb(engine, out, mesh.colors != NULL ? mesh.colors[index] : 0xFFFFFFFFu);
}

/* CKColorGetVertexSpecularColorMeshInt: black without any */
static nmo_status_t op_get_vertex_specular(nmo_engine_t *engine, eng_param_t *src1,
                                           eng_param_t *src2, eng_param_t *out)
{
    nmo_engine_mesh_t mesh;
    int32_t index;
    if (!param_mesh_vertex(engine, src1, src2, &mesh, &index)) {
        return NMO_OK;
    }
    return write_argb(engine, out, mesh.speculars != NULL ? mesh.speculars[index] : 0u);
}

/* CKFloatGetVertexWeightMeshInt: 0 for a mesh without weights */
static nmo_status_t op_get_vertex_weight(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    const nmo_mesh_state_t *state = (const nmo_mesh_state_t *)param_state(engine, src1, NMO_CID_MESH);
    int32_t index = (int32_t)param_u32(engine, src2);
    if (state == NULL || index < 0 || (uint32_t)index >= state->vertex_count) {
        return NMO_OK;
    }
    const bool weighted = state->vertex_weights != NULL && (uint32_t)index < state->vertex_weight_count;
    return write_float(engine, out, weighted ? state->vertex_weights[index] : 0.0f);
}

/* CKVectorGetFaceNormalMeshInt: the face's normal, built from its vertices as CK builds them */
static nmo_status_t op_get_face_normal(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                       eng_param_t *out)
{
    nmo_engine_mesh_t mesh;
    int32_t face = (int32_t)param_u32(engine, src2);
    if (!param_mesh(engine, src1, &mesh) || face < 0 || face >= mesh.face_count) {
        return NMO_OK;
    }
    const nmo_vector_t *a = &mesh.vertices[mesh.indices[3 * face]].position;
    const nmo_vector_t *b = &mesh.vertices[mesh.indices[3 * face + 1]].position;
    const nmo_vector_t *c = &mesh.vertices[mesh.indices[3 * face + 2]].position;
    const eng_vector_t ab = {b->x - a->x, b->y - a->y, b->z - a->z};
    const eng_vector_t ac = {c->x - a->x, c->y - a->y, c->z - a->z};
    eng_vector_t normal = eng_vector_cross(&ab, &ac);
    eng_vector_normalize(&normal);
    return write_vector(engine, out, &normal);
}

/* CKVectorGetFaceVertexIndexPositionMeshInt: the position of corner index % 3 of face index / 3 */
static nmo_status_t op_get_face_vertex(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                       eng_param_t *out)
{
    nmo_engine_mesh_t mesh;
    int32_t index = (int32_t)param_u32(engine, src2);
    if (!param_mesh(engine, src1, &mesh) || index < 0 || index / 3 >= mesh.face_count) {
        return NMO_OK;
    }
    return write_floats(engine, out, &mesh.vertices[mesh.indices[index]].position.x, 3u);
}

/* CKMaterialGetFaceMaterialMeshInt: 0 for no mesh or no material */
static nmo_status_t op_get_face_material(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    nmo_engine_mesh_t mesh;
    int32_t face = (int32_t)param_u32(engine, src2);
    if (!param_mesh(engine, src1, &mesh)) {
        return write_u32(engine, out, 0u);
    }
    if (face < 0 || face >= mesh.face_count) {
        return NMO_OK;
    }
    return write_u32(engine, out,
                     (uint32_t)nmo_engine_mesh_material(engine, (nmo_object_id_t)param_u32(engine, src1),
                                                        (int32_t)mesh.faces[face].material_group_idx));
}


/* ============================================================================
 * The table
 * ============================================================================ */

typedef struct query_op {
    nmo_guid_t operation;
    nmo_guid_t result, input1, input2; /* a null input is none */
    eng_builtin_op_fn fn;
} query_op_t;

static const query_op_t query_ops[] = {
    {OP_IS_NOTE_ACTIVE, CKPGUID_BOOL_INIT, CKPGUID_INT_INIT, CKPGUID_INT_INIT, eng_qop_is_note_active},
    {OP_GET_LAYER_BY_NAME, CKPGUID_LAYERTYPE_INIT, CKPGUID_STRING_INIT, {0, 0}, eng_qop_get_layer_by_name},
    {OP_GET_PARENT_Q, CKPGUID_2DENTITY_INIT, CKPGUID_2DENTITY_INIT, {0, 0}, eng_qop_get_parent_2d},
    {OP_GET_DISTANCE_Q, CKPGUID_FLOAT_INIT, CKPGUID_2DENTITY_INIT, CKPGUID_2DENTITY_INIT, eng_qop_get_distance_2d},
    {OP_GET_LENGTH_Q, CKPGUID_FLOAT_INIT, CKPGUID_CURVE_INIT, {0, 0}, eng_qop_get_curve_length},
    {OP_GET_LENGTH_Q, CKPGUID_FLOAT_INIT, CKPGUID_CURVE_INIT, CKPGUID_CURVEPOINT_INIT, eng_qop_get_curve_point_length},
    {OP_GET_LENGTH_Q, CKPGUID_FLOAT_INIT, CKPGUID_ANIMATION_INIT, {0, 0}, eng_qop_get_animation_length},
    {OP_GET_LENGTH_Q, CKPGUID_FLOAT_INIT, CKPGUID_WAVESOUND_INIT, {0, 0}, eng_qop_get_sound_length},
    {OP_GET_DISTANCE_Q, CKPGUID_FLOAT_INIT, CKPGUID_WAVESOUND_INIT, {0, 0}, eng_qop_get_sound_distance},
    {OP_GET_COUNT_Q, CKPGUID_INT_INIT, CKPGUID_CURVE_INIT, {0, 0}, eng_qop_get_curve_count},
    {OP_GET_CURRENT_Q, CKPGUID_INT_INIT, CKPGUID_TEXTURE_INIT, {0, 0}, eng_qop_get_current_texture},
    {OP_GET_CURRENT_Q, CKPGUID_INT_INIT, CKPGUID_SPRITE_INIT, {0, 0}, eng_qop_get_current_sprite},
    {OP_GET_CURRENT_Q, CKPGUID_SCENE_INIT, {0, 0}, {0, 0}, eng_qop_get_current_scene},
    {OP_GET_CURRENT_Q, CKPGUID_LEVEL_INIT, {0, 0}, {0, 0}, eng_qop_get_current_level},
    {OP_GET_TYPE_Q, CKPGUID_CLASSID_INIT, CKPGUID_BEOBJECT_INIT, {0, 0}, eng_qop_get_type_beobject},
    {OP_GET_MATERIAL_Q, CKPGUID_MATERIAL_INIT, CKPGUID_SPRITE3D_INIT, {0, 0}, eng_qop_get_material_sprite3d},
    {OP_GET_PLACE_Q, CKPGUID_PLACE_INIT, CKPGUID_3DENTITY_INIT, CKPGUID_PLACE_INIT, eng_qop_get_place_portal},
    {OP_GET_BOUNDING_BOX_Q, CKPGUID_RECT_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, eng_qop_get_render_extents},
    {OP_TRANSFORM_Q, CKPGUID_2DVECTOR_INIT, CKPGUID_VECTOR_INIT, CKPGUID_3DENTITY_INIT, eng_qop_transform_to_screen},
    {OP_TRANSFORM_Q, CKPGUID_VECTOR_INIT, CKPGUID_2DVECTOR_INIT, CKPGUID_FLOAT_INIT, eng_qop_transform_from_screen},
    {OP_TRANSFORM_Q, CKPGUID_RECT_INIT, CKPGUID_RECT_INIT, CKPGUID_2DVECTOR_INIT, eng_qop_transform_rect_size},
    {OP_TRANSFORM_Q, CKPGUID_RECT_INIT, CKPGUID_RECT_INIT, CKPGUID_RECT_INIT, eng_qop_transform_rect_rect},
    {OP_GET_RADIUS, CKPGUID_FLOAT_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_radius},
    {OP_GET_GEOMETRIC_CENTER, CKPGUID_VECTOR_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_center_entity},
    {OP_GET_GEOMETRIC_CENTER, CKPGUID_VECTOR_INIT, CKPGUID_BOX_INIT, {0, 0}, op_get_center_box},
    {OP_GET_GEOMETRIC_CENTER, CKPGUID_2DVECTOR_INIT, CKPGUID_RECT_INIT, {0, 0}, eng_qop_get_rect_center},
    {OP_GET_HIERARCHICAL_BOX, CKPGUID_BOX_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_hierarchical_box},
    {OP_IS_VISIBLE, CKPGUID_BOOL_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_is_visible},
    {OP_IS_VISIBLE, CKPGUID_BOOL_INIT, CKPGUID_2DENTITY_INIT, {0, 0}, op_is_visible},
    {OP_IS_ACTIVE, CKPGUID_BOOL_INIT, CKPGUID_BEOBJECT_INIT, {0, 0}, op_is_active_object},
    {OP_IS_ACTIVE, CKPGUID_BOOL_INIT, CKPGUID_SCRIPT_INIT, {0, 0}, op_is_active_script},
    {OP_IS_IN, CKPGUID_BOOL_INIT, CKPGUID_VECTOR_INIT, CKPGUID_3DENTITY_INIT, op_is_in_entity},
    {OP_IS_IN, CKPGUID_BOOL_INIT, CKPGUID_OBJECTARRAY_INIT, CKPGUID_OBJECT_INIT, op_is_in_collection},
    {OP_IS_COLLISION, CKPGUID_BOOL_INIT, CKPGUID_BOX_INIT, CKPGUID_VECTOR_INIT, op_collision_box_vector},
    {OP_IS_COLLISION, CKPGUID_BOOL_INIT, CKPGUID_BOX_INIT, CKPGUID_BOX_INIT, op_collision_box_box},
    {OP_IS_COLLISION, CKPGUID_BOOL_INIT, CKPGUID_BOX_INIT, CKPGUID_3DENTITY_INIT, op_collision_box_entity},
    {OP_IS_COLLISION, CKPGUID_BOOL_INIT, CKPGUID_3DENTITY_INIT, CKPGUID_3DENTITY_INIT, op_collision_entities},
    {OP_GET_MESH_LIST, CKPGUID_OBJECTARRAY_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_mesh_list},
    {OP_GET_REFERENCE_PLACE, CKPGUID_PLACE_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_reference_place},
    {OP_GET_ANIMATION_COUNT, CKPGUID_INT_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_animation_count},
    {OP_GET_ANIMATION, CKPGUID_OBJECTANIMATION_INIT, CKPGUID_3DENTITY_INIT, CKPGUID_INT_INIT, op_get_object_animation_at},
    {OP_GET_ANIMATION, CKPGUID_OBJECTANIMATION_INIT, CKPGUID_3DENTITY_INIT, CKPGUID_STRING_INIT, op_get_object_animation_named},

    {OP_GET_VERTEX_COUNT, CKPGUID_INT_INIT, CKPGUID_MESH_INIT, {0, 0}, op_get_vertex_count},
    {OP_GET_FACE_COUNT, CKPGUID_INT_INIT, CKPGUID_MESH_INIT, {0, 0}, op_get_face_count},
    {OP_GET_PM_VERTICES, CKPGUID_INT_INIT, CKPGUID_MESH_INIT, {0, 0}, op_get_pm_vertices},
    {OP_GET_MATERIAL_COUNT, CKPGUID_INT_INIT, CKPGUID_MESH_INIT, {0, 0}, op_get_material_count},
    {OP_GET_CHANNEL_COUNT, CKPGUID_INT_INIT, CKPGUID_MESH_INIT, {0, 0}, op_get_channel_count},
    {OP_GET_CHANNEL_BY_MATERIAL, CKPGUID_INT_INIT, CKPGUID_MESH_INIT, CKPGUID_MATERIAL_INIT, op_get_channel_by_material},
    {OP_GET_VERTEX_POSITION, CKPGUID_VECTOR_INIT, CKPGUID_MESH_INIT, CKPGUID_INT_INIT, op_get_vertex_position},
    {OP_GET_VERTEX_NORMAL, CKPGUID_VECTOR_INIT, CKPGUID_MESH_INIT, CKPGUID_INT_INIT, op_get_vertex_normal},
    {OP_GET_VERTEX_UVS, CKPGUID_2DVECTOR_INIT, CKPGUID_MESH_INIT, CKPGUID_INT_INIT, op_get_vertex_uvs},
    {OP_GET_VERTEX_COLOR, CKPGUID_COLOR_INIT, CKPGUID_MESH_INIT, CKPGUID_INT_INIT, op_get_vertex_color},
    {OP_GET_VERTEX_SPECULAR, CKPGUID_COLOR_INIT, CKPGUID_MESH_INIT, CKPGUID_INT_INIT, op_get_vertex_specular},
    {OP_GET_VERTEX_WEIGHT, CKPGUID_FLOAT_INIT, CKPGUID_MESH_INIT, CKPGUID_INT_INIT, op_get_vertex_weight},
    {OP_GET_FACE_NORMAL, CKPGUID_VECTOR_INIT, CKPGUID_MESH_INIT, CKPGUID_INT_INIT, op_get_face_normal},
    {OP_GET_FACE_VERTEX, CKPGUID_VECTOR_INIT, CKPGUID_MESH_INIT, CKPGUID_INT_INIT, op_get_face_vertex},
    {OP_GET_FACE_MATERIAL, CKPGUID_MATERIAL_INIT, CKPGUID_MESH_INIT, CKPGUID_INT_INIT, op_get_face_material},

    {OP_GET_FOV, CKPGUID_FLOAT_INIT, CKPGUID_CAMERA_INIT, {0, 0}, eng_qop_get_fov},
    {OP_GET_NEAR_CLIP, CKPGUID_FLOAT_INIT, CKPGUID_CAMERA_INIT, {0, 0}, eng_qop_get_near_clip},
    {OP_GET_FAR_CLIP, CKPGUID_FLOAT_INIT, CKPGUID_CAMERA_INIT, {0, 0}, eng_qop_get_far_clip},
    {OP_GET_ORTHOGRAPHIC_ZOOM, CKPGUID_FLOAT_INIT, CKPGUID_CAMERA_INIT, {0, 0}, eng_qop_get_orthographic_zoom},
    {OP_GET_ASPECT_RATIO, CKPGUID_2DVECTOR_INIT, CKPGUID_CAMERA_INIT, {0, 0}, eng_qop_get_aspect_ratio},
    {OP_GET_TARGET, CKPGUID_3DENTITY_INIT, CKPGUID_TARGETCAMERA_INIT, {0, 0}, eng_qop_get_camera_target},
    {OP_GET_TARGET, CKPGUID_3DENTITY_INIT, CKPGUID_TARGETLIGHT_INIT, {0, 0}, eng_qop_get_light_target},
    {OP_GET_RANGE, CKPGUID_FLOAT_INIT, CKPGUID_LIGHT_INIT, {0, 0}, eng_qop_get_light_range},
    {OP_GET_COLOR, CKPGUID_COLOR_INIT, CKPGUID_LIGHT_INIT, {0, 0}, eng_qop_get_light_color},
    {OP_GET_TEXTURE, CKPGUID_TEXTURE_INIT, CKPGUID_MATERIAL_INIT, {0, 0}, eng_qop_get_texture},
    {OP_GET_WIDTH, CKPGUID_INT_INIT, CKPGUID_TEXTURE_INIT, {0, 0}, eng_qop_get_texture_width},
    {OP_GET_HEIGHT, CKPGUID_INT_INIT, CKPGUID_TEXTURE_INIT, {0, 0}, eng_qop_get_texture_height},
    {OP_GET_SLOT_COUNT, CKPGUID_INT_INIT, CKPGUID_TEXTURE_INIT, {0, 0}, eng_qop_get_texture_slot_count},
    {OP_GET_SLOT_COUNT, CKPGUID_INT_INIT, CKPGUID_SPRITE_INIT, {0, 0}, eng_qop_get_sprite_slot_count},
    {OP_GET_WIDTH, CKPGUID_INT_INIT, CKPGUID_2DENTITY_INIT, {0, 0}, eng_qop_get_2d_width},
    {OP_GET_HEIGHT, CKPGUID_INT_INIT, CKPGUID_2DENTITY_INIT, {0, 0}, eng_qop_get_2d_height},
    {OP_GET_SIZE, CKPGUID_2DVECTOR_INIT, CKPGUID_2DENTITY_INIT, {0, 0}, eng_qop_get_2d_size},
    {OP_GET_SIZE, CKPGUID_2DVECTOR_INIT, CKPGUID_RECT_INIT, {0, 0}, eng_qop_get_rect_size},
    {OP_GET_TEXT, CKPGUID_STRING_INIT, CKPGUID_SPRITETEXT_INIT, {0, 0}, eng_qop_get_text},
    {OP_GET_WIDTH, CKPGUID_INT_INIT, {0, 0}, {0, 0}, eng_qop_get_view_width},
    {OP_GET_HEIGHT, CKPGUID_INT_INIT, {0, 0}, {0, 0}, eng_qop_get_view_height},
    {OP_GET_VIEW_RECT, CKPGUID_RECT_INIT, {0, 0}, {0, 0}, eng_qop_get_view_rect},
    {OP_GET_SCREEN_ORIGIN, CKPGUID_2DVECTOR_INIT, {0, 0}, {0, 0}, eng_qop_get_screen_origin},

    {OP_IS_DERIVED_FROM, CKPGUID_BOOL_INIT, CKPGUID_OBJECT_INIT, CKPGUID_OBJECT_INIT, eng_qop_is_derived_from},
    {OP_DYNAMIC_CAST, CKPGUID_OBJECT_INIT, CKPGUID_OBJECT_INIT, {0, 0}, eng_qop_dynamic_cast},
    {OP_GET_GROUP_TYPE, CKPGUID_CLASSID_INIT, CKPGUID_GROUP_INIT, {0, 0}, eng_qop_get_group_type},
    {OP_IS_CONTENT_EQUAL, CKPGUID_BOOL_INIT, CKPGUID_GROUP_INIT, CKPGUID_GROUP_INIT, eng_qop_groups_equal},
    {OP_IS_CONTENT_EQUAL, CKPGUID_BOOL_INIT, CKPGUID_DATAARRAY_INIT, CKPGUID_DATAARRAY_INIT, eng_qop_arrays_equal},

    {OP_GET_CURVE_POSITION, CKPGUID_VECTOR_INIT, CKPGUID_FLOAT_INIT, CKPGUID_CURVE_INIT, eng_qop_get_curve_position},
    {OP_GET_CURVE_TANGENT, CKPGUID_VECTOR_INIT, CKPGUID_FLOAT_INIT, CKPGUID_CURVE_INIT, eng_qop_get_curve_tangent},
    {OP_GET_IN_TANGENT, CKPGUID_VECTOR_INIT, CKPGUID_CURVEPOINT_INIT, {0, 0}, eng_qop_get_in_tangent},
    {OP_GET_OUT_TANGENT, CKPGUID_VECTOR_INIT, CKPGUID_CURVEPOINT_INIT, {0, 0}, eng_qop_get_out_tangent},
    {OP_GET_CURVE_POINT, CKPGUID_CURVEPOINT_INIT, CKPGUID_CURVE_INIT, CKPGUID_INT_INIT, eng_qop_get_curve_point},

    {OP_GET_CHARACTER, CKPGUID_CHARACTER_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, eng_qop_get_character},
    {OP_GET_ROOT, CKPGUID_3DENTITY_INIT, CKPGUID_CHARACTER_INIT, {0, 0}, eng_qop_get_root},
    {OP_GET_BODYPARTS, CKPGUID_OBJECTARRAY_INIT, CKPGUID_CHARACTER_INIT, {0, 0}, eng_qop_get_bodyparts},
    {OP_GET_BODYPART, CKPGUID_BODYPART_INIT, CKPGUID_CHARACTER_INIT, CKPGUID_STRING_INIT, eng_qop_get_bodypart_named},
    {OP_IS_BODY_PART_OF, CKPGUID_BOOL_INIT, CKPGUID_BODYPART_INIT, CKPGUID_CHARACTER_INIT, eng_qop_is_bodypart_of},
    {OP_GET_ANIMATION, CKPGUID_OBJECTARRAY_INIT, CKPGUID_CHARACTER_INIT, {0, 0}, eng_qop_get_character_animations},
    {OP_GET_ANIMATION, CKPGUID_ANIMATION_INIT, CKPGUID_CHARACTER_INIT, CKPGUID_STRING_INIT, eng_qop_get_character_animation_named},
    {OP_GET_PORTALS, CKPGUID_OBJECTARRAY_INIT, CKPGUID_PLACE_INIT, {0, 0}, eng_qop_get_portals},
    {OP_GET_PORTALS, CKPGUID_OBJECTARRAY_INIT, CKPGUID_PLACE_INIT, CKPGUID_PLACE_INIT, eng_qop_get_portals_between},

    {OP_PICK_OBJECT, CKPGUID_RENDEROBJECT_INIT, CKPGUID_INT_INIT, CKPGUID_INT_INIT, eng_qop_pick_ints},
    {OP_PICK_OBJECT, CKPGUID_RENDEROBJECT_INIT, CKPGUID_2DVECTOR_INIT, {0, 0}, eng_qop_pick_2dvector},
    {OP_GET_MOUSE_POSITION, CKPGUID_2DVECTOR_INIT, {0, 0}, {0, 0}, eng_qop_get_mouse_position},
    {OP_GET_MOUSE_POSITION, CKPGUID_2DVECTOR_INIT, CKPGUID_BOOL_INIT, {0, 0}, eng_qop_get_mouse_position},
    {OP_GET_MOUSE_X, CKPGUID_INT_INIT, {0, 0}, {0, 0}, eng_qop_get_mouse_x},
    {OP_GET_MOUSE_Y, CKPGUID_INT_INIT, {0, 0}, {0, 0}, eng_qop_get_mouse_y},

    {OP_GET_GAIN, CKPGUID_FLOAT_INIT, CKPGUID_WAVESOUND_INIT, {0, 0}, eng_qop_get_gain},
    {OP_GET_PITCH, CKPGUID_FLOAT_INIT, CKPGUID_WAVESOUND_INIT, {0, 0}, eng_qop_get_pitch},
    {OP_GET_PAN, CKPGUID_FLOAT_INIT, CKPGUID_WAVESOUND_INIT, {0, 0}, eng_qop_get_pan},
    {OP_GET_PLAYED_TIME, CKPGUID_TIME_INIT, CKPGUID_WAVESOUND_INIT, {0, 0}, eng_qop_get_played_time},
    {OP_IS_PLAYING, CKPGUID_BOOL_INIT, CKPGUID_WAVESOUND_INIT, {0, 0}, eng_qop_is_playing},
    {OP_IS_PAUSED, CKPGUID_BOOL_INIT, CKPGUID_WAVESOUND_INIT, {0, 0}, eng_qop_is_paused},
    {OP_IS_LOOPING, CKPGUID_BOOL_INIT, CKPGUID_WAVESOUND_INIT, {0, 0}, eng_qop_is_looping},
    {OP_IS_STREAMING, CKPGUID_BOOL_INIT, CKPGUID_WAVESOUND_INIT, {0, 0}, eng_qop_is_streaming},
    {OP_GET_SOUND_FILE_NAME, CKPGUID_STRING_INIT, CKPGUID_WAVESOUND_INIT, {0, 0}, eng_qop_get_sound_file_name},
    {OP_GET_SAMPLING_RATE, CKPGUID_INT_INIT, CKPGUID_WAVESOUND_INIT, {0, 0}, eng_qop_get_sampling_rate},
    {OP_GET_RELATIVE_POSITION, CKPGUID_VECTOR_INIT, CKPGUID_WAVESOUND_INIT, {0, 0}, eng_qop_get_relative_position},
    {OP_GET_RELATIVE_DIRECTION, CKPGUID_VECTOR_INIT, CKPGUID_WAVESOUND_INIT, {0, 0}, eng_qop_get_relative_direction},
    {OP_GET_CONE, CKPGUID_VECTOR_INIT, CKPGUID_WAVESOUND_INIT, {0, 0}, eng_qop_get_cone},
    {OP_GET_MIN_MAX, CKPGUID_2DVECTOR_INIT, CKPGUID_WAVESOUND_INIT, {0, 0}, eng_qop_get_min_max},
    {OP_GET_VELOCITY, CKPGUID_VECTOR_INIT, CKPGUID_WAVESOUND_INIT, {0, 0}, eng_qop_get_velocity},
};

eng_builtin_op_fn eng_operation_builtin_query(nmo_guid_t operation, nmo_guid_t result,
                                              nmo_guid_t input1, nmo_guid_t input2)
{
    for (size_t i = 0; i < sizeof(query_ops) / sizeof(query_ops[0]); i++) {
        const query_op_t *op = &query_ops[i];
        if (nmo_guid_equals(op->operation, operation) && nmo_guid_equals(op->result, result) &&
            nmo_guid_equals(op->input1, input1) && nmo_guid_equals(op->input2, input2)) {
            return op->fn;
        }
    }
    return eng_operation_builtin_values(operation, result, input1, input2);
}

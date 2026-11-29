/** @file mesh_effects.c Floor shadows, trails, vertex sprites and motion blur. */

#include "render_effects_internal.h"

#include "object/builtin/nmo_mesh_schemas.h"

static visuals_shadow_t *simple_shadow(nmo_engine_t *engine, int32_t node)
{
    visuals_t *visuals = eng_visuals_state(engine);
    for (size_t i = 0; i < visuals->shadows.count; i++) {
        if (visuals->shadows.data[i].node == node) {
            return &visuals->shadows.data[i];
        }
    }
    visuals_shadow_t *shadow = NULL;
    nmo_object_id_t material = eng_floor_shadow_material(engine, "SimpleShadow Material");
    if (material == 0 || !ENG_RUNTIME_PUSH(engine, visuals->shadows, shadow)) {
        return NULL;
    }
    memset(shadow, 0, sizeof(*shadow));
    shadow->node = node;
    shadow->texture = (nmo_object_id_t)-1;
    shadow->floor.material = material;
    return shadow;
}

bool nmo_engine_block_prepare_floor_shadow(nmo_engine_block_t *block)
{
    return simple_shadow(block->engine, block->node) != NULL;
}

void nmo_engine_block_remove_floor_shadow(nmo_engine_block_t *block)
{
    visuals_shadow_t *shadow = simple_shadow(block->engine, block->node);
    if (shadow != NULL) {
        eng_floor_shadow_remove(block->engine, &shadow->floor);
    }
}

void nmo_engine_block_floor_shadow_texture(nmo_engine_block_t *block, nmo_object_id_t texture)
{
    visuals_shadow_t *shadow = simple_shadow(block->engine, block->node);
    if (shadow != NULL && texture != shadow->texture) {
        eng_material_t *material = eng_material(block->engine, shadow->floor.material);
        shadow->texture = texture;
        if (material != NULL) {
            material->desc.texture = texture;
        }
    }
}

void nmo_engine_block_place_floor_shadow(nmo_engine_block_t *block, nmo_object_id_t owner, float depth, float distance)
{
    visuals_shadow_t *shadow = simple_shadow(block->engine, block->node);
    if (shadow != NULL) {
        eng_floor_shadow_place(block->engine, &shadow->floor, owner, depth, distance);
    }
}

#define TRAIL_TRACKS 40

static eng_mesh_copy_t *trail_mesh(nmo_engine_t *engine, blk_t *b)
{
    const nmo_engine_trail_ports_t *ports = &eng_visuals_state(engine)->ports.trail;
    nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, (nmo_object_id_t)get_local_int(b, ports->trail_entity, 0));
    eng_mesh_copy_t *copy = mesh != 0 ? eng_mesh_copy(engine, mesh) : NULL;
    nmo_engine_mesh_t desc;
    if (copy == NULL || !nmo_engine_mesh(engine, mesh, &desc) || desc.vertex_count != 2 + TRAIL_TRACKS * 2) {
        return NULL;
    }
    if (eng_mesh_copy_colors(engine, copy) == NULL) return NULL;
    return copy;
}

static bool trail_ends(nmo_engine_t *engine, blk_t *b, eng_vector_t *a, eng_vector_t *c)
{
    const nmo_engine_trail_ports_t *ports = &eng_visuals_state(engine)->ports.trail;
    nmo_object_id_t owner = nmo_engine_block_owner(b);
    int32_t index = eng_entity_index(engine, owner);
    nmo_engine_mesh_t mesh;
    int32_t li = get_local_int(b, ports->first_vertex, 0), lj = get_local_int(b, ports->second_vertex, 0);
    if (index < 0 || !nmo_engine_mesh(engine, nmo_engine_entity_mesh_id(engine, owner), &mesh) || li < 0 ||
        lj < 0 || li >= mesh.vertex_count || lj >= mesh.vertex_count) {
        return false;
    }
    const nmo_vector_t *p = &mesh.vertices[li].position, *q = &mesh.vertices[lj].position;
    eng_vector_t local_a = {p->x, p->y, p->z}, local_c = {q->x, q->y, q->z};
    eng_vector_transform(a, &engine->entities.data[index].world, &local_a);
    eng_vector_transform(c, &engine->entities.data[index].world, &local_c);
    return true;
}

void nmo_engine_block_trail_reset(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = b->engine;
    eng_mesh_copy_t *copy = trail_mesh(engine, b);
    eng_vector_t a, c;
    if (copy == NULL || !trail_ends(engine, b, &a, &c)) {
        return;
    }
    for (int i = 0; i < TRAIL_TRACKS + 1; i++) {
        copy->vertices[i * 2].position = (nmo_vector_t){a.x, a.y, a.z};
        copy->vertices[i * 2 + 1].position = (nmo_vector_t){c.x, c.y, c.z};
    }
    copy->version = eng_mesh_next_version(engine);
}

void nmo_engine_block_trail_create(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = b->engine;
    const nmo_engine_trail_ports_t *ports = &eng_visuals_state(engine)->ports.trail;
    nmo_object_id_t owner = nmo_engine_block_owner(b);
    int32_t index = eng_entity_index(engine, owner);
    nmo_engine_mesh_t source;
    if (index < 0 || !nmo_engine_mesh(engine, nmo_engine_entity_mesh_id(engine, owner), &source)) {
        return;
    }
    /* The two vertices farthest apart */
    float max = 0.0f;
    int32_t li = 0, lj = 0;
    for (int32_t i = 0; i < source.vertex_count - 1; i++) {
        for (int32_t j = i; j < source.vertex_count; j++) {
            const nmo_vector_t *p = &source.vertices[i].position, *q = &source.vertices[j].position;
            float dx = p->x - q->x, dy = p->y - q->y, dz = p->z - q->z;
            float mag = dx * dx + dy * dy + dz * dz;
            if (mag > max) {
                max = mag;
                li = i;
                lj = j;
            }
        }
    }
    const eng_matrix_t *world = &engine->entities.data[index].world;
    eng_vector_t first = {0.0f, 0.0f, 0.0f}, second = {0.0f, 0.0f, 0.0f};
    if (source.vertex_count > 0) {
        const nmo_vector_t *p = &source.vertices[li].position, *q = &source.vertices[lj].position;
        eng_vector_t a = {p->x, p->y, p->z}, c = {q->x, q->y, q->z};
        eng_vector_transform(&first, world, &a);
        eng_vector_transform(&second, world, &c);
    }
    nmo_mesh_state_t *mesh = NULL;
    nmo_object_id_t mesh_id = eng_create_mesh(engine, "STMesh", 2 + TRAIL_TRACKS * 2, TRAIL_TRACKS * 2, &mesh);
    if (mesh_id == 0) {
        return;
    }
    float color[4] = {1.0f, 0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, ports->color, color, sizeof(color));
    uint32_t argb = 0xFF000000u | ((uint32_t)((int)(255.0f * color[0]) & 0xFF) << 16) |
                    ((uint32_t)((int)(255.0f * color[1]) & 0xFF) << 8) | (uint32_t)((int)(255.0f * color[2]) & 0xFF);
    mesh->flags |= VXMESH_PRELITMODE | VXMESH_FORCETRANSPARENCY;
    for (int32_t v = 0; v < 2 + TRAIL_TRACKS * 2; v++) {
        const eng_vector_t *at = (v & 1) ? &second : &first;
        mesh->vertices[v].position = (nmo_vector_t){at->x, at->y, at->z};
        mesh->vertex_colors[v] = argb;
        mesh->vertex_specular[v] = 0;
        mesh->vertices[v].uv.x = (float)(v & 1);
        mesh->vertices[v].uv.y = v < 2 ? 0.0f : (float)(((v - 2) / 2 / 2) % 2);
    }
    for (int32_t i = 0; i < TRAIL_TRACKS; i++) {
        const uint16_t faces[2][3] = {{(uint16_t)(i * 2), (uint16_t)((i + 1) * 2), (uint16_t)(i * 2 + 1)},
                                      {(uint16_t)((i + 1) * 2), (uint16_t)((i + 1) * 2 + 1), (uint16_t)(i * 2 + 1)}};
        memcpy(&mesh->face_vertex_indices[i * 6], faces, sizeof(faces));
    }
    /* BuildFaceNormals */
    for (int32_t f = 0; f < TRAIL_TRACKS * 2; f++) {
        const uint16_t *k = &mesh->face_vertex_indices[f * 3];
        eng_vector_t p0 = {mesh->vertices[k[0]].position.x, mesh->vertices[k[0]].position.y, mesh->vertices[k[0]].position.z};
        eng_vector_t p1 = {mesh->vertices[k[1]].position.x, mesh->vertices[k[1]].position.y, mesh->vertices[k[1]].position.z};
        eng_vector_t p2 = {mesh->vertices[k[2]].position.x, mesh->vertices[k[2]].position.y, mesh->vertices[k[2]].position.z};
        eng_vector_t n = vec_cross_normalized(vec_sub(p1, p0), vec_sub(p2, p0));
        mesh->faces[f].normal = (nmo_vector_t){n.x, n.y, n.z};
    }
    nmo_object_id_t material_id = eng_create_object(engine, NMO_CID_MATERIAL, "STMaterial");
    eng_material_t *material = material_id != 0 ? eng_material(engine, material_id) : NULL;
    if (material == NULL && material_id != 0) {
        material = eng_material_new(engine, material_id);
    }
    if (material != NULL) {
        const float diffuse[4] = {1.0f, 1.0f, 1.0f, 0.1f};
        memcpy(material->desc.diffuse, diffuse, sizeof(diffuse));
        material->desc.source_blend = VXBLEND_ONE;
        material->desc.dest_blend = VXBLEND_ONE;
        material->desc.alpha_blend = true;
        material->desc.z_write = false;
        material->desc.two_sided = true;
        material->desc.texture = 0;
        eng_mesh_apply_material(engine, mesh_id, material_id);
    }
    nmo_object_id_t entity = eng_create_object(engine, NMO_CID_3DENTITY, "STEntity");
    if (entity == 0) {
        return;
    }
    eng_entity_set_current_mesh(engine, entity, mesh_id);
    set_local_int(b, ports->trail_entity, (int32_t)entity);
    set_local_int(b, ports->first_vertex, li);
    set_local_int(b, ports->second_vertex, lj);
    set_local_int(b, ports->active, 0);
}

void nmo_engine_block_trail_update(nmo_engine_block_t *b, float width, float length, const float color[4])
{
    nmo_engine_t *engine = b->engine;
    const nmo_engine_trail_ports_t *ports = &eng_visuals_state(engine)->ports.trail;
    eng_mesh_copy_t *copy = trail_mesh(engine, b);
    eng_vector_t a, c;
    if (copy == NULL || !trail_ends(engine, b, &a, &c)) {
        return;
    }
    nmo_object_id_t material = nmo_engine_mesh_material(engine, copy->mesh, 0);
    eng_material_t *trail_material = material != 0 ? eng_material(engine, material) : NULL;
    if (trail_material != NULL) {
        trail_material->desc.texture = nmo_engine_block_get_input_object(b, ports->texture);
    }
    float la = 0.0f;
    for (int i = TRAIL_TRACKS; i > 0; i--) {
        nmo_vector_t *second = &copy->vertices[(i - 1) * 2 + 1].position;
        nmo_vector_t *first = &copy->vertices[(i - 1) * 2].position;
        nmo_vector_t fts = {(second->x - first->x) * width, (second->y - first->y) * width,
                            (second->z - first->z) * width};
        copy->vertices[i * 2].position = (nmo_vector_t){first->x + fts.x, first->y + fts.y, first->z + fts.z};
        copy->vertices[i * 2 + 1].position =
            (nmo_vector_t){second->x - fts.x, second->y - fts.y, second->z - fts.z};
        const float faded[4] = {color[0] * la, color[1] * la, color[2] * la, 1.0f};
        copy->colors[i * 2] = copy->colors[i * 2 + 1] = rgbaf_to_color(faded);
        if ((float)i < (float)TRAIL_TRACKS * length) {
            la += 1.0f / ((float)TRAIL_TRACKS * length);
        }
    }
    const float front[4] = {color[0], color[1], color[2], 1.0f};
    copy->vertices[0].position = (nmo_vector_t){a.x, a.y, a.z};
    copy->vertices[1].position = (nmo_vector_t){c.x, c.y, c.z};
    copy->colors[0] = copy->colors[1] = rgbaf_to_color(front);
    copy->version = eng_mesh_next_version(engine);
}

static void vertex_render_draw(nmo_engine_t *engine, nmo_object_id_t entity, int32_t node, bool transparent)
{
    nmo_engine_block_t handle = {engine, node};
    blk_t *b = &handle;
    const nmo_engine_vertex_sprites_ports_t *ports = &eng_visuals_state(engine)->ports.vertex_sprites;
    int32_t index = eng_entity_index(engine, entity);
    nmo_object_id_t mesh_id = nmo_engine_entity_mesh_id(engine, entity);
    nmo_engine_mesh_t mesh;
    nmo_object_id_t material_id = (nmo_object_id_t)get_local_int(b, ports->material, 0);
    eng_material_t *material = material_id != 0 ? eng_material(engine, material_id) : NULL;
    if (index < 0 || !nmo_engine_mesh(engine, mesh_id, &mesh) || mesh.vertex_count == 0 || material == NULL) {
        return;
    }
    bool use_color = get_local_int(b, ports->vertex_color, 0) != 0, use_weight = get_local_int(b, ports->vertex_weight, 0) != 0;
    material->desc.texture_blend = use_color ? VXTEXTUREBLEND_MODULATEALPHA : VXTEXTUREBLEND_DECAL;
    /* The camera's up and right in the entity's space */
    eng_matrix_t eye;
    eng_render_viewpoint(engine, &eye);
    eng_vector_t up_world = {eye.m[1][0], eye.m[1][1], eye.m[1][2]};
    eng_vector_t right_world = {eye.m[0][0], eye.m[0][1], eye.m[0][2]};
    eng_vector_t up, right;
    eng_entity_transform_vector(engine, index, &up, &up_world, -1, true);
    eng_entity_transform_vector(engine, index, &right, &right_world, -1, true);
    float half = get_in_float(b, ports->size, 1.0f) * 0.5f;
    up = vec_scale(vec_normalized(up), half);
    right = vec_scale(vec_normalized(right), half);
    const eng_vector_t offsets[4] = {vec_add(vec_scale(right, -1.0f), up), vec_add(right, up),
                                     vec_sub(right, up), vec_sub(vec_scale(right, -1.0f), up)};
    const float uvs[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
    const float *weights = NULL;
    if (use_weight) {
        nmo_object_t *object = eng_find_object(engine, mesh_id);
        const nmo_mesh_state_t *state =
            object != NULL ? (const nmo_mesh_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(
                                 engine->types, object, CKPGUID_MESH)
                           : NULL;
        if (state != NULL && state->vertex_weights != NULL && state->vertex_weight_count >= (uint32_t)mesh.vertex_count) {
            weights = state->vertex_weights;
        }
    }
    const eng_matrix_t *world = &engine->entities.data[index].world;
    int32_t first = (int32_t)eng_render_vertex_count(engine);
    for (int32_t v = 0; v < mesh.vertex_count; v++) {
        const nmo_vector_t *p = &mesh.vertices[v].position;
        uint32_t color = use_color && mesh.colors != NULL ? mesh.colors[v] : 0xFFFFFFFFu;
        prim_vertex_t corners[4];
        for (int k = 0; k < 4; k++) {
            eng_vector_t offset = weights != NULL ? vec_scale(offsets[k], weights[v]) : offsets[k];
            corners[k].p = vec_add(vec_xyz(p->x, p->y, p->z), offset);
            corners[k].n = vec_xyz(0.0f, 0.0f, 0.0f);
            corners[k].u = uvs[k][0];
            corners[k].v = uvs[k][1];
        }
        const int quad[6] = {0, 1, 2, 0, 2, 3};
        for (int k = 0; k < 6; k++) {
            eng_visuals_push_prim_vertex(engine, world, &corners[quad[k]], color);
        }
    }
    nmo_engine_draw_t *draw =
        eng_visuals_push_primitive(engine, entity, first, vec_xyz(world->m[3][0], world->m[3][1], world->m[3][2]));
    if (draw != NULL) {
        draw->material = material_id;
        draw->transparent = transparent;
        draw->no_fog = get_in_int(b, ports->fog, 1) == 0;
    }
}

static void vertex_render_transparent(nmo_engine_t *engine, nmo_object_id_t target, bool transparent)
{
    eng_mesh_copy_t *copy = eng_mesh_copy(engine, nmo_engine_entity_mesh_id(engine, target));
    if (copy != NULL) {
        copy->flags = transparent ? copy->flags | VXMESH_FORCETRANSPARENCY : copy->flags & ~(uint32_t)VXMESH_FORCETRANSPARENCY;
        copy->version = eng_mesh_next_version(engine);
    }
}

void nmo_engine_block_draw_vertex_sprites(nmo_engine_block_t *block, nmo_object_id_t target, bool draw)
{
    nmo_engine_t *engine = block->engine;
    if (draw) {
        eng_entity_callback_t callback = {target, ENG_ENTITY_RENDER, vertex_render_draw, block->node, false, NULL};
        eng_add_entity_callback(engine, &callback);
    } else {
        eng_remove_entity_callback(engine, target, ENG_ENTITY_RENDER, vertex_render_draw, block->node);
    }
    vertex_render_transparent(engine, target, draw);
}

nmo_object_id_t nmo_engine_vertex_sprite_material_create(nmo_engine_t *engine)
{
    nmo_object_id_t id = eng_create_object(engine, NMO_CID_MATERIAL, "MLMaterial");
    eng_material_t *material = id != 0 ? eng_material(engine, id) : NULL;
    if (material == NULL && id != 0) {
        material = eng_material_new(engine, id);
    }
    if (material == NULL) {
        return 0;
    }
    material->desc.alpha_blend = true;
    material->desc.source_blend = VXBLEND_ONE;
    material->desc.dest_blend = VXBLEND_ONE;
    material->desc.z_write = false;
    material->desc.address_mode = VXTEXTURE_ADDRESSCLAMP;
    material->desc.texture_blend = VXTEXTUREBLEND_MODULATEALPHA;
    return id;
}

static visuals_blur_t *motion_blur(nmo_engine_t *engine, int32_t node)
{
    visuals_t *visuals = eng_visuals_state(engine);
    for (size_t i = 0; i < visuals->blurs.count; i++) {
        if (visuals->blurs.data[i].node == node) {
            return &visuals->blurs.data[i];
        }
    }
    visuals_blur_t *blur = NULL;
    if (!ENG_RUNTIME_PUSH(engine, visuals->blurs, blur)) {
        return NULL;
    }
    memset(blur, 0, sizeof(*blur));
    blur->node = node;
    blur->n = 1;
    return blur;
}

static void blur_trail(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t mesh, const eng_matrix_t *world,
                       float alpha, bool transparent)
{
    nmo_engine_draw_t *draw = eng_render_entity_mesh(engine, entity, mesh, world, transparent);
    if (draw != NULL) {
        draw->fade = true;
        draw->fade_alpha = alpha;
    }
}

static void motion_blur_draw(nmo_engine_t *engine, nmo_object_id_t entity, int32_t node, bool transparent)
{
    visuals_blur_t *blur = motion_blur(engine, node);
    int32_t index = eng_entity_index(engine, entity);
    nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, entity);
    if (blur == NULL || index < 0 || mesh == 0) {
        return;
    }
    const eng_matrix_t *at = &engine->entities.data[index].world;
    int32_t n = blur->n;
    if (memcmp(&blur->tab[0], &blur->tab[n - 1], sizeof(eng_matrix_t)) == 0) {
        eng_render_entity_mesh(engine, entity, mesh, at, transparent);
        return;
    }
    int32_t mid = (int32_t)((float)n * 0.33333334f);
    for (int32_t a = mid; a < n; a++) {
        blur_trail(engine, entity, mesh, &blur->tab[a], (float)(n - a) / (float)(n - mid), transparent);
    }
    for (int32_t a = mid - 1; a >= 0; a--) {
        blur_trail(engine, entity, mesh, &blur->tab[a], (float)(a + 1) / (float)(mid + 1), transparent);
    }
}

bool nmo_engine_block_prepare_motion_trail(nmo_engine_block_t *block, nmo_object_id_t target)
{
    const int32_t index = eng_entity_index(block->engine, target);
    return motion_blur(block->engine, block->node) != NULL && index >= 0;
}

void nmo_engine_block_draw_motion_trail(nmo_engine_block_t *block, nmo_object_id_t target, bool draw)
{
    nmo_engine_t *engine = block->engine;
    int32_t index = eng_entity_index(engine, target);
    if (!draw) {
        eng_remove_entity_callback(engine, target, ENG_ENTITY_RENDER, motion_blur_draw, block->node);
        if (index >= 0) {
            engine->entities.data[index].moveable_flags &= ~(uint32_t)VX_MOVEABLE_RENDERLAST;
        }
        return;
    }
    visuals_blur_t *blur = motion_blur(engine, block->node);
    if (index < 0 || blur == NULL) {
        return;
    }
    blur->n = 10;
    for (int a = 0; a < BLUR_TRACKS; a++) {
        blur->tab[a] = engine->entities.data[index].world;
    }
    engine->entities.data[index].moveable_flags |= VX_MOVEABLE_RENDERLAST;
    eng_entity_callback_t callback = {target, ENG_ENTITY_RENDER, motion_blur_draw, block->node, false, NULL};
    eng_add_entity_callback(engine, &callback);
}

void nmo_engine_block_sample_motion_trail(nmo_engine_block_t *block, nmo_object_id_t target, int32_t n)
{
    nmo_engine_t *engine = block->engine;
    int32_t index = eng_entity_index(engine, target);
    visuals_blur_t *blur = motion_blur(engine, block->node);
    if (index < 0 || blur == NULL) {
        return;
    }
    n = n > BLUR_TRACKS ? BLUR_TRACKS : n < 1 ? 1 : n;
    blur->n = n;
    for (int32_t a = n - 1; a > 0; a--) {
        blur->tab[a] = blur->tab[a - 1];
    }
    blur->tab[0] = engine->entities.data[index].world;
}

int nmo_engine_block_apply_volumetric_fog(nmo_engine_block_t *b, nmo_object_id_t target)
{
    nmo_engine_t *engine = b->engine;
    int32_t fog = eng_entity_index(engine, target);
    if (fog < 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_object_id_t material = nmo_engine_block_get_input_object(b, 0);
    float density = get_in_float(b, 1, 0.0099999998f);
    nmo_object_id_t group = nmo_engine_block_get_input_object(b, 2);
    int32_t count = group != 0 ? nmo_engine_group_count(engine, group) : 0;
    if (group == 0) {
        return NMO_ENGINE_BR_OK;
    }
    int32_t camera = eng_entity_index(engine, eng_render_camera(engine));
    for (int32_t g = 0; g < count; g++) {
        nmo_object_id_t id = nmo_engine_group_object(engine, group, g);
        int32_t index = eng_entity_index(engine, id);
        nmo_object_t *object = index >= 0 ? eng_find_object(engine, id) : NULL;
        const nmo_3dentity_state_t *state = object != NULL
            ? (const nmo_3dentity_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(engine->types, object,
                                                                                              CKPGUID_3DENTITY)
            : NULL;
        nmo_object_id_t mesh = state != NULL ? eng_object_ref(engine, id, &state->current_mesh) : 0;
        eng_mesh_copy_t *copy = mesh != 0 ? eng_mesh_copy(engine, mesh) : NULL;
        if (copy == NULL || camera < 0 || !(eng_object_visibility(engine, id) & CK_OBJECT_VISIBLE) ||
            eng_entity_all_outside_frustum(engine, index)) {
            continue;
        }
        int32_t channel = eng_mesh_channel(copy, material);
        if (channel < 0) {
            channel = eng_mesh_add_channel(copy, material);
            if (channel < 0) {
                continue;
            }
            copy->channels.data[channel].source_blend = VXBLEND_ONE;
            copy->channels.data[channel].dest_blend = VXBLEND_INVSRCCOLOR;
        }
        size_t stride = 0;
        int32_t vertices = 0;
        float *uvs = eng_mesh_uvs(engine, copy, channel, &stride, &vertices);
        if (uvs == NULL) {
            continue;
        }
        const eng_vector_t axis_y = {0.0f, 1.0f, 0.0f}, axis_z = {0.0f, 0.0f, 1.0f};
        eng_vector_t up, eye_z;
        eng_entity_transform_vector(engine, index, &up, &axis_y, fog, true);
        eng_vector_t eye = eng_entity_position(engine, camera, index), base = eng_entity_position(engine, fog, index);
        float height = (eye.x - base.x) * up.x + (eye.y - base.y) * up.y + (eye.z - base.z) * up.z;
        float height_density = height * density;
        eng_entity_transform_vector(engine, index, &eye_z, &axis_z, camera, true);
        eng_vector_t scale = eng_entity_scale(engine, index, true);
        eye_z = (eng_vector_t){-eye_z.x * scale.x * scale.x, -eye_z.y * scale.y * scale.y, -eye_z.z * scale.z * scale.z};
        for (int32_t v = 0; v < vertices; v++) {
            const nmo_vector_t *p = &copy->vertices[v].position;
            eng_vector_t apart = {eye.x - p->x, eye.y - p->y, eye.z - p->z};
            float depth = apart.x * up.x + apart.y * up.y + apart.z * up.z;
            float along = apart.x * eye_z.x + apart.y * eye_z.y + apart.z * eye_z.z;
            float *uv = (float *)((uint8_t *)uvs + (size_t)v * stride);
            if (!(depth + 0.001f > height)) {
                uv[1] = 0.0f;
            } else if (height < 0.0f) {
                uv[1] = along * density;
            } else {
                uv[1] = along * (density - height_density / depth);
            }
        }
        copy->version = eng_mesh_next_version(engine);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

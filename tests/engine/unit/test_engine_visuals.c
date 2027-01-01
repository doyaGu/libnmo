/**
 * @file test_engine_visuals.c
 * @brief Visuals.dll blocks that set render state: visibility cycles, Z
 *        buffer use, render order, transparency and the render options.
 */

#include "engine_fixture.h"
#include <math.h>
#include "engine/engine_internal.h"
#include "engine/kernel/entity3d/transform.h"
#include "engine/kernel/object/array.h"
#include "engine/objects/texture/texture.h"
#include "engine/kernel/object/manager.h"

#include "core/nmo_arena.h"
#include "engine/sdk/nmo_engine_overlay.h"
#include "engine/nmo_engine_render.h"
#include "object/builtin/nmo_2dentity_schemas.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_curve_schemas.h"
#include "object/builtin/nmo_light_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/nmo_object_edit.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"
#include "object/nmo_ref.h"

/* A 3D object at the origin with a one-face mesh of `material`, the mesh its only one */
static nmo_object_id_t face_object(engine_fixture_t *f, const char *name, nmo_object_id_t material,
                                   nmo_object_id_t *out_mesh)
{
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    nmo_object_id_t object = fixture_create(f, NMO_CID_3DOBJECT, name);
    nmo_object_id_t mesh = fixture_create(f, NMO_CID_MESH, name);
    nmo_3dentity_state_t *entity = (nmo_3dentity_state_t *)fixture_state(f, object);
    nmo_mesh_state_t *state = (nmo_mesh_state_t *)fixture_state(f, mesh);
    if (entity == NULL || state == NULL) {
        return 0;
    }
    state->vertices = (nmo_vertex_t *)nmo_arena_alloc(arena, 3u * sizeof(nmo_vertex_t), _Alignof(nmo_vertex_t));
    state->faces = (nmo_face_t *)nmo_arena_alloc(arena, sizeof(nmo_face_t), _Alignof(nmo_face_t));
    state->face_vertex_indices = (uint16_t *)nmo_arena_alloc(arena, 3u * sizeof(uint16_t), _Alignof(uint16_t));
    state->material_groups = (nmo_material_group_t *)nmo_arena_alloc(arena, sizeof(nmo_material_group_t),
                                                                      _Alignof(nmo_material_group_t));
    entity->mesh_ids = (nmo_ref_t *)nmo_arena_alloc(arena, sizeof(nmo_ref_t), _Alignof(nmo_ref_t));
    if (state->vertices == NULL || state->faces == NULL || state->face_vertex_indices == NULL ||
        state->material_groups == NULL || entity->mesh_ids == NULL) {
        return 0;
    }
    memset(state->vertices, 0, 3u * sizeof(nmo_vertex_t));
    for (int i = 0; i < 3; i++) {
        state->vertices[i].position = (nmo_vector_t){(float)(i & 1), (float)(i >> 1), 0.0f};
        state->face_vertex_indices[i] = (uint16_t)i;
    }
    memset(state->faces, 0, sizeof(nmo_face_t));
    memset(state->material_groups, 0, sizeof(nmo_material_group_t));
    state->material_groups[0].material = nmo_ref_from_id(material);
    state->vertex_count = 3;
    state->face_count = 1;
    state->material_group_count = 1;
    state->has_material_groups = 1;
    entity->current_mesh = nmo_ref_from_id(mesh);
    entity->mesh_ids[0] = nmo_ref_from_id(mesh);
    entity->mesh_count = 1;
    const float world[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    memcpy(entity->world_matrix, world, sizeof(world));
    entity->has_entityndata_chunk = 1;
    *out_mesh = mesh;
    return object;
}

/* The frame's index of the mesh draw of `object`; -1 for none */
static int mesh_draw(const nmo_engine_frame_t *frame, nmo_object_id_t object)
{
    for (int32_t i = 0; i < frame->draw_count; i++) {
        if (frame->draws[i].kind == NMO_ENGINE_DRAW_MESH && frame->draws[i].object == object) {
            return i;
        }
    }
    return -1;
}

TEST(engine_visuals, the_scene_graph_orders_children_priorities_and_transparent_objects)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t material = fixture_create(&f, NMO_CID_MATERIAL, "Material");
    ASSERT_TRUE(material != 0);
    const char *names[6] = {"A", "B", "C", "Near", "Middle", "Far"};
    const float depth[6] = {5, 5, 5, 10, 20, 30};
    nmo_object_id_t objects[6], meshes[6];
    for (int i = 0; i < 6; i++) {
        objects[i] = face_object(&f, names[i], material, &meshes[i]);
        ASSERT_TRUE(objects[i] != 0);
        ((nmo_3dentity_state_t *)fixture_state(&f, objects[i]))->world_matrix[14] = depth[i];
    }
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    int32_t index[6];
    for (int i = 0; i < 6; i++) {
        eng_show(f.engine, objects[i], 1);
        eng_show(f.engine, meshes[i], 1);
        index[i] = eng_entity_index(f.engine, objects[i]);
    }
    for (int i = 3; i < 6; i++) {
        eng_entity_at(f.engine, index[i])->moveable_flags |= VX_MOVEABLE_RENDERLAST;
    }
    /* C becomes A's child: the parent, its child, then the next root */
    ASSERT_TRUE(eng_entity_set_parent(f.engine, index[2], index[0], true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f));

    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    int at[6];
    for (int i = 0; i < 6; i++) {
        at[i] = mesh_draw(&frame, objects[i]);
        ASSERT_TRUE(at[i] >= 0);
    }
    ASSERT_TRUE(at[0] < at[2] && at[2] < at[1]);
    /* the transparent ones after every opaque one, back to front: the eye looks down Z */
    ASSERT_TRUE(at[1] < at[5] && at[5] < at[4] && at[4] < at[3]);
    ASSERT_TRUE(frame.draws[at[3]].transparent && !frame.draws[at[1]].transparent);

    /* B's higher Z order puts it before A; the nearest transparent one's puts it first of those */
    eng_entity_at(f.engine, index[1])->render_priority = 5;
    eng_entity_at(f.engine, index[3])->render_priority = 5;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    for (int i = 0; i < 6; i++) {
        at[i] = mesh_draw(&frame, objects[i]);
    }
    ASSERT_TRUE(at[1] < at[0] && at[0] < at[2]);
    ASSERT_TRUE(at[2] < at[3] && at[3] < at[5] && at[5] < at[4]);

    /* Equal Z orders: a root whose child has a higher one goes first, here B before A */
    eng_entity_at(f.engine, index[1])->render_priority = 0;
    eng_entity_at(f.engine, index[2])->render_priority = 7;
    ASSERT_TRUE(eng_entity_set_parent(f.engine, index[2], index[1], true));
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    for (int i = 0; i < 3; i++) {
        at[i] = mesh_draw(&frame, objects[i]);
    }
    ASSERT_TRUE(at[1] < at[2] && at[2] < at[0]);
    fixture_end(&f);
}

TEST(engine_visuals, the_camera_culls_what_is_out_of_view_as_the_scene_graph_is_traversed)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t material = fixture_create(&f, NMO_CID_MATERIAL, "Material");
    nmo_object_id_t camera = fixture_create(&f, NMO_CID_CAMERA, "Camera");
    nmo_camera_state_t *lens = (nmo_camera_state_t *)fixture_state(&f, camera);
    ASSERT_TRUE(material != 0 && lens != NULL);
    lens->entity.has_entityndata_chunk = 1;
    lens->projection_type = 1; /* perspective, at the origin looking down Z */
    lens->fov = 1.0f;
    lens->aspect_width = 4;
    lens->aspect_height = 3;
    lens->near_plane = 1.0f;
    lens->far_plane = 100.0f;
    /* Ahead in view, Behind the eye, a Parent behind with a Child ahead, a Group behind with its Member */
    const char *names[6] = {"Ahead", "Behind", "Parent", "Child", "Group", "Member"};
    const float depth[6] = {10, -10, -10, 10, -10, -12};
    nmo_object_id_t objects[6], meshes[6];
    for (int i = 0; i < 6; i++) {
        objects[i] = face_object(&f, names[i], material, &meshes[i]);
        ASSERT_TRUE(objects[i] != 0);
        ((nmo_3dentity_state_t *)fixture_state(&f, objects[i]))->world_matrix[14] = depth[i];
    }
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    int32_t index[6];
    for (int i = 0; i < 6; i++) {
        eng_show(f.engine, objects[i], 1);
        eng_show(f.engine, meshes[i], 1);
        index[i] = eng_entity_index(f.engine, objects[i]);
    }
    ASSERT_TRUE(eng_entity_set_parent(f.engine, index[3], index[2], true));
    ASSERT_TRUE(eng_entity_set_parent(f.engine, index[5], index[4], true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f));

    /* Without a camera the engine's stand-in eye culls nothing */
    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    for (int i = 0; i < 6; i++) {
        ASSERT_TRUE(mesh_draw(&frame, objects[i]) >= 0);
    }

    eng_render_attach_camera(f.engine, camera);
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_TRUE(mesh_draw(&frame, objects[0]) >= 0);
    ASSERT_TRUE(mesh_draw(&frame, objects[1]) < 0);
    ASSERT_TRUE(eng_entity_all_outside_frustum(f.engine, index[1]));
    /* the parent's hierarchy reaches into the view: the parent alone is skipped */
    ASSERT_TRUE(mesh_draw(&frame, objects[2]) < 0);
    ASSERT_TRUE(mesh_draw(&frame, objects[3]) >= 0);
    ASSERT_TRUE(eng_entity_all_inside_frustum(f.engine, index[3]));
    /* the whole group is behind: both skipped, both outside */
    ASSERT_TRUE(mesh_draw(&frame, objects[4]) < 0 && mesh_draw(&frame, objects[5]) < 0);
    ASSERT_TRUE(eng_entity_all_outside_frustum(f.engine, index[4]) && eng_entity_all_outside_frustum(f.engine, index[5]));

    /* Render extents (GetRenderExtents): the face ahead, a little right of and above the middle
       of the 640 by 480 view; the one behind tested and left empty; the member never tested */
    const nmo_rect_t *ahead = &eng_entity_render_const_at(f.engine, index[0])->render_extents;
    ASSERT_TRUE(ahead->left >= 320.0f && ahead->right > ahead->left && ahead->right < 640.0f);
    ASSERT_TRUE(ahead->bottom <= 240.0f && ahead->top < ahead->bottom && ahead->top > 0.0f);
    const nmo_rect_t *behind = &eng_entity_render_const_at(f.engine, index[1])->render_extents;
    ASSERT_FLOAT_EQ(1e8f, behind->left, 0.0f);
    ASSERT_FLOAT_EQ(-1e8f, behind->right, 0.0f);
    const nmo_rect_t *member = &eng_entity_render_const_at(f.engine, index[5])->render_extents;
    ASSERT_TRUE(member->left == 0.0f && member->right == 0.0f);
    fixture_end(&f);
}

TEST(engine_visuals, a_box_set_follows_the_entity_until_another_mesh_takes_it_away)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t material = fixture_create(&f, NMO_CID_MATERIAL, "Material");
    nmo_object_id_t mesh = 0, other = 0;
    nmo_object_id_t object = face_object(&f, "Face", material, &mesh);
    nmo_object_id_t spare = face_object(&f, "Spare", material, &other);
    ASSERT_TRUE(object != 0 && spare != 0);
    ((nmo_3dentity_state_t *)fixture_state(&f, object))->world_matrix[12] = 5.0f;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    int32_t index = eng_entity_index(f.engine, object);

    /* set in the world: kept in the entity's space, so it moves with the entity */
    const eng_vector_t low = {4, -1, -1}, high = {6, 1, 1};
    eng_entity_set_user_box(f.engine, index, &low, &high, false);
    eng_vector_t min, max;
    ASSERT_TRUE(eng_entity_local_box(f.engine, index, &min, &max));
    ASSERT_FLOAT_EQ(-1.0f, min.x, 1e-6f);
    ASSERT_FLOAT_EQ(1.0f, max.x, 1e-6f);
    const eng_vector_t step = {10, 0, 0};
    eng_entity_translate(f.engine, index, &step, -1, false);
    ASSERT_TRUE(eng_entity_world_box(f.engine, index, &min, &max));
    ASSERT_FLOAT_EQ(14.0f, min.x, 1e-5f);
    ASSERT_FLOAT_EQ(16.0f, max.x, 1e-5f);

    /* the same mesh keeps it, another takes it away: the mesh's box again (0..1) */
    ASSERT_TRUE(eng_entity_set_current_mesh(f.engine, object, mesh));
    ASSERT_TRUE(eng_entity_local_box(f.engine, index, &min, &max));
    ASSERT_FLOAT_EQ(-1.0f, min.x, 1e-6f);
    ASSERT_TRUE(eng_entity_set_current_mesh(f.engine, object, other));
    ASSERT_TRUE(eng_entity_local_box(f.engine, index, &min, &max));
    ASSERT_FLOAT_EQ(0.0f, min.x, 1e-6f);
    ASSERT_FLOAT_EQ(1.0f, max.x, 1e-6f);
    fixture_end(&f);
}

/* A pass like Texture Render's, asked for straight from a manager: the engine's side of it,
   without the block */
static nmo_object_id_t pass_texture;

static void pass_render(nmo_engine_t *engine, void *state, eng_render_stage_t stage, const eng_render_args_t *args)
{
    (void)state;
    (void)args;
    if (stage == ENG_RENDER_PASSES && pass_texture != 0) {
        eng_scene_view_t view;
        memset(&view, 0, sizeof(view));
        view.eye[0] = view.eye[5] = view.eye[10] = view.eye[15] = 1.0f;
        view.background_color = 0xFF808080u;
        view.render_options = CK_RENDER_USECAMERARATIO | CK_RENDER_CLEARBACK | CK_RENDER_CLEARZ;
        eng_render_scene_pass(engine, pass_texture, 0, &view);
        pass_texture = 0; /* once */
    }
}

static const eng_manager_desc_t pass_manager = {.name = "Test Pass", .render = pass_render};

TEST(engine_visuals, a_scene_pass_draws_the_scene_into_a_texture_before_the_frame)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t material = fixture_create(&f, NMO_CID_MATERIAL, "Material");
    nmo_object_id_t texture = fixture_create(&f, NMO_CID_TEXTURE, "Target");
    nmo_object_id_t mesh = 0;
    nmo_object_id_t object = face_object(&f, "Face", material, &mesh);
    ASSERT_TRUE(material != 0 && texture != 0 && object != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &pass_manager, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_TRUE(eng_texture_create(f.engine, eng_texture(f.engine, texture), 64, 32, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f));
    pass_texture = texture;
    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));

    /* One pass into the 64x32 texture, the 4:3 camera ratio centered in it, its background,
       drawing the scene as the frame does, its draws before the frame's */
    ASSERT_EQ(1, frame.pass_count);
    const nmo_engine_pass_t *pass = &frame.passes[0];
    ASSERT_EQ(texture, pass->texture);
    ASSERT_EQ(0, pass->slot);
    ASSERT_EQ(64, pass->width);
    ASSERT_EQ(32, pass->height);
    ASSERT_EQ(11, pass->viewport[0]);
    ASSERT_EQ(0, pass->viewport[1]);
    ASSERT_EQ(42, pass->viewport[2]);
    ASSERT_EQ(32, pass->viewport[3]);
    ASSERT_EQ(42, pass->frame.width);
    ASSERT_EQ(32, pass->frame.height);
    ASSERT_EQ(0xFF808080u, pass->frame.background_color);
    ASSERT_TRUE(mesh_draw(&pass->frame, object) >= 0);
    ASSERT_TRUE(mesh_draw(&frame, object) >= 0);
    ASSERT_TRUE(pass->frame.draws + pass->frame.draw_count <= frame.draws);
    ASSERT_TRUE(pass->frame.lights == frame.lights && pass->frame.vertices == frame.vertices);

    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_EQ(0, frame.pass_count);
    fixture_end(&f);
}

static void *fail_shown_alloc(void *user, size_t size, size_t alignment)
{
    (void)user;
    (void)size;
    (void)alignment;
    return NULL;
}

static void fail_shown_free(void *user, void *ptr)
{
    (void)user;
    (void)ptr;
}

TEST(engine_visuals, cyclic_group_visibility_avoids_recursion_and_propagates_oom)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t group_a = fixture_create(&f, NMO_CID_GROUP, "GroupA");
    nmo_object_id_t group_b = fixture_create(&f, NMO_CID_GROUP, "GroupB");
    nmo_object_id_t group_c = fixture_create(&f, NMO_CID_GROUP, "GroupC");
    nmo_object_id_t entity_a = fixture_create(&f, NMO_CID_3DENTITY, "EntityA");
    nmo_object_id_t entity_b = fixture_create(&f, NMO_CID_3DENTITY, "EntityB");
    nmo_object_id_t entity_c = fixture_create(&f, NMO_CID_3DENTITY, "EntityC");
    ASSERT_TRUE(group_a != 0 && group_b != 0 && group_c != 0);
    ASSERT_TRUE(entity_a != 0 && entity_b != 0 && entity_c != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_TRUE(eng_group_add(f.engine, group_a, entity_a));
    ASSERT_TRUE(eng_group_add(f.engine, group_a, group_b));
    ASSERT_TRUE(eng_group_add(f.engine, group_b, entity_b));
    ASSERT_TRUE(eng_group_add(f.engine, group_b, group_c));
    ASSERT_TRUE(eng_group_add(f.engine, group_c, entity_c));
    ASSERT_TRUE(eng_group_add(f.engine, group_c, group_a));

    nmo_allocator_t fail_allocator = {.alloc = fail_shown_alloc, .free = fail_shown_free};
    nmo_allocator_t *saved_allocator = f.engine->world->allocator;
    f.engine->world->allocator = &fail_allocator;
    /* Stateful objects store visibility inline on their world NMO_CID_OBJECT row without allocating,
     * whereas stateless loaded graph objects allocate a sparse override from world->allocator. */
    ASSERT_FALSE(eng_show(f.engine, f.script_id, 0));
    ASSERT_FALSE(eng_set_object_visibility(f.engine, f.script_id, 0));
    ASSERT_TRUE(nmo_engine_object_is_visible(f.engine, f.script_id));
    ASSERT_TRUE(nmo_engine_object_is_visible(f.engine, group_a));
    ASSERT_TRUE(nmo_engine_object_is_visible(f.engine, entity_a));
    ASSERT_TRUE(nmo_engine_object_is_visible(f.engine, entity_b));
    ASSERT_TRUE(nmo_engine_object_is_visible(f.engine, entity_c));

    f.engine->world->allocator = saved_allocator;
    ASSERT_TRUE(eng_show(f.engine, f.script_id, 0));
    ASSERT_FALSE(nmo_engine_object_is_visible(f.engine, f.script_id));
    ASSERT_TRUE(eng_show(f.engine, group_a, 0));
    ASSERT_FALSE(nmo_engine_object_is_visible(f.engine, group_a));
    ASSERT_FALSE(nmo_engine_object_is_visible(f.engine, group_b));
    ASSERT_FALSE(nmo_engine_object_is_visible(f.engine, group_c));
    ASSERT_FALSE(nmo_engine_object_is_visible(f.engine, entity_a));
    ASSERT_FALSE(nmo_engine_object_is_visible(f.engine, entity_b));
    ASSERT_FALSE(nmo_engine_object_is_visible(f.engine, entity_c));

    nmo_engine_object_set_visible(f.engine, group_a, true);
    ASSERT_TRUE(nmo_engine_object_is_visible(f.engine, group_a));
    ASSERT_TRUE(nmo_engine_object_is_visible(f.engine, group_b));
    ASSERT_TRUE(nmo_engine_object_is_visible(f.engine, group_c));
    ASSERT_TRUE(nmo_engine_object_is_visible(f.engine, entity_a));
    ASSERT_TRUE(nmo_engine_object_is_visible(f.engine, entity_b));
    ASSERT_TRUE(nmo_engine_object_is_visible(f.engine, entity_c));
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_visuals, cyclic_group_visibility_avoids_recursion_and_propagates_oom);
    REGISTER_TEST(engine_visuals, the_scene_graph_orders_children_priorities_and_transparent_objects);
    REGISTER_TEST(engine_visuals, the_camera_culls_what_is_out_of_view_as_the_scene_graph_is_traversed);
    REGISTER_TEST(engine_visuals, a_box_set_follows_the_entity_until_another_mesh_takes_it_away);
    REGISTER_TEST(engine_visuals, a_scene_pass_draws_the_scene_into_a_texture_before_the_frame);
TEST_MAIN_END()

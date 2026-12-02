/** @file intersections.c Bounding volume and mesh intersection blocks. */

#include "collisions.h"
#include "engine/sdk/nmo_engine_collision.h"

static int bb_box_box_intersection(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_object_id_t first = collision_input_entity(b, 0), second = collision_input_entity(b, 1);
    bb_activate_output(b, nmo_engine_collision_boxes(nmo_engine_block_engine(b), first, second) ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

static int bb_sphere_sphere_intersection(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_object_id_t first = collision_input_entity(b, 0), second = collision_input_entity(b, 1);
    if (first == 0 || second == 0) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_collision_sphere_t a, c;
    bool first_ok =
        nmo_engine_collision_sphere(nmo_engine_block_engine(b), first, bb_input_int(b, 2, 0) != 0, &a);
    bool second_ok =
        nmo_engine_collision_sphere(nmo_engine_block_engine(b), second, bb_input_int(b, 3, 0) != 0, &c);
    bb_activate_output(b, first_ok && second_ok && nmo_engine_collision_spheres(&a, &c) ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

static int bb_test_bounding_box_y_overlapping(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_object_id_t a = collision_input_entity(b, 0);
    if (a == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_object_id_t c = collision_input_entity(b, 1);
    if (c == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bb_activate_output(b, nmo_engine_collision_vertical_overlap(nmo_engine_block_engine(b), a, c));
    return NMO_ENGINE_BR_OK;
}

static int bb_frustum_object_intersection(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_object_id_t camera = collision_target_entity(b), entity = collision_input_entity(b, 0);
    if (camera == 0 || entity == 0) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    bool local = bb_input_int(b, 1, 0) != 0, hierarchy = bb_input_int(b, 2, 0) != 0;
    bb_activate_output(
        b,
        nmo_engine_collision_frustum(nmo_engine_block_engine(b), camera, entity, local, hierarchy) ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

static int bb_box_face_intersection(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_object_id_t first = collision_input_entity(b, 0), second = collision_input_entity(b, 1);
    bool hit =
        first != 0 && second != 0 &&
        nmo_engine_collision_box_faces(nmo_engine_block_engine(b), first, second, bb_input_int(b, 2, 0) != 0);
    bb_activate_output(b, hit ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

static int bb_face_face_intersection(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_object_id_t first = collision_input_entity(b, 0), second = collision_input_entity(b, 1);
    if (first == 0 || second == 0) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    bool hit = nmo_engine_collision_faces(nmo_engine_block_engine(b), first, second);
    nmo_engine_block_activate_output(b, 0, hit);
    nmo_engine_block_activate_output(b, 1, !hit);
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t intersections_blocks[] = {
    {NMO_GUID_INIT(0x64154401, 0x76cf37af), "Box Box Intersection", bb_box_box_intersection, NULL, NULL},
    {NMO_GUID_INIT(0x198531f9, 0x60f66c57), "Sphere Sphere Intersection", bb_sphere_sphere_intersection, NULL,
     NULL},
    {NMO_GUID_INIT(0x01ad010b, 0x01bd010b), "Test Bounding Box Y Overlapping",
     bb_test_bounding_box_y_overlapping, NULL, NULL},
    {NMO_GUID_INIT(0x4d6075e1, 0x2dda272e), "Frustum Object Intersection", bb_frustum_object_intersection,
     NULL, NULL},
    {NMO_GUID_INIT(0x0f1c5480, 0x04a811cb), "Box Face Intersection", bb_box_face_intersection, NULL, NULL},
    {NMO_GUID_INIT(0x11426a61, 0x1a815584), "Face Face Intersection", bb_face_face_intersection, NULL, NULL},
};

nmo_status_t bb_virtools_register_collision_intersections(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, intersections_blocks,
                              sizeof(intersections_blocks) / sizeof(intersections_blocks[0]));
}

/**
 * @file test.c
 * @brief Ports of the Logics/Test building blocks.
 *
 * Each function does what the block's function in Logics.dll does (the
 * reference is the Ballanced source of the blocks, or the DLL where they
 * differ). Ray Intersection tests against the engine's 3D entities and their
 * meshes.
 */

#include "../../block_util.h"
#include "logics.h"
#include "engine/sdk/nmo_engine_collision.h"
#include "engine/sdk/nmo_engine_entity_queries.h"

#include "engine/nmo_engine_render.h"
#include "type/nmo_type_guids.h"

#include <string.h>

static int test_compare(int op, float a, float c)
{
    switch (op) {
    case 1: return a == c;
    case 2: return a != c;
    case 3: return a < c;
    case 4: return a <= c;
    case 5: return a > c;
    case 6: return a >= c;
    default: return 0;
    }
}

static int bb_test(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    int32_t op = bb_input_int(b, 0, 1); /* CKEQUAL */
    float val[2] = {0.0f, 0.0f};
    const char *str[2] = {NULL, NULL};
    bool is_string = false;
    for (int a = 0; a < 2; a++) {
        nmo_guid_t guid = nmo_engine_block_input_parameter_type(b, a + 1);
        if (nmo_engine_parameter_type_is_derived_from(nmo_engine_block_engine(b), guid, CKPGUID_FLOAT)) {
            val[a] = bb_input_float(b, a + 1, 0.0f);
        } else if (nmo_guid_equals(guid, CKPGUID_STRING)) {
            size_t size = 0;
            const char *text = (const char *)nmo_engine_block_input_data(b, a + 1, &size);
            str[a] = (text != NULL && size > 0 && memchr(text, '\0', size) != NULL) ? text : NULL;
            is_string = true;
        } else {
            int32_t value = bb_input_int(b, a + 1, 0);
            val[a] = nmo_guid_equals(guid, CKPGUID_BOOL) ? (value ? 1.0f : 0.0f) : (float)value;
        }
    }
    if (op <= 0) {
        return NMO_ENGINE_BR_OK;
    }
    int k;
    if (is_string) {
        /* ICompare: a null string sorts first */
        int cmp = str[0] == NULL ? (str[1] == NULL ? 0 : -1)
                  : str[1] == NULL ? 1 : strcmp(str[0], str[1]);
        k = test_compare(op, (float)cmp, 0.0f);
    } else {
        k = test_compare(op, val[0], val[1]);
    }
    bb_activate_output(b, k ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

/*
 * Ray Intersection (Logics/Test, Logics.dll): the nearest 3D object within
 * Depth on the ray (in the Referential's space given one), among the
 * Filter group's objects or all 3D objects, characters and 3D sprites in the
 * level scene, the owner skipped unless "Skip Owner" is off. Each object is
 * first tested by its bounding sphere and world box, then its mesh. True
 * with what it hit (with "Output Param Update": its face, the face's vertex
 * nearest the hit, the point and normal in world space, the distance),
 * False otherwise. Characters' body parts and 3D sprites are not hit, and
 * every object counts as visible for "Skip Transparent".
 */
static int bb_ray_intersection(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t owner = nmo_engine_block_target(b);
    if (owner == 0) return NMO_ENGINE_BR_OWNERERROR;

    bb_deactivate_input(b, 0);
    if (bb_local_int(b, 1, 1) == 0) owner = 0;
    nmo_vector_t origin = {0}, direction = {0};
    nmo_engine_block_get_input_value(b, 0, &origin, sizeof(origin));
    nmo_engine_block_get_input_value(b, 1, &direction, sizeof(direction));
    nmo_object_id_t reference = nmo_engine_block_get_input_object(b, 2);
    nmo_engine_transform_ray(engine, reference, &origin, &direction);
    nmo_vector_normalize(&direction);
    float depth = bb_input_float(b, 3, 100.0f);
    nmo_object_id_t filter = nmo_engine_block_get_input_object(b, 4);

    nmo_engine_ray_point_t hit;
    if (!nmo_engine_mesh_raycast(engine, origin, direction, depth, filter, owner, &hit)) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_set_output_value(b, 0, &hit.object, sizeof(hit.object));
    nmo_engine_entity_handle_t entity;
    if (nmo_engine_entity_handle(engine, hit.object, &entity) && bb_local_int(b, 0, 1) != 0) {
        nmo_engine_transform_ray(engine, hit.object, &hit.point, &hit.normal);
        nmo_vector_normalize(&hit.normal);
        nmo_engine_block_set_output_value(b, 1, &hit.face, sizeof(hit.face));
        nmo_engine_block_set_output_value(b, 2, &hit.vertex, sizeof(hit.vertex));
        nmo_engine_block_set_output_value(b, 3, &hit.point, sizeof(hit.point));
        nmo_engine_block_set_output_value(b, 4, &hit.normal, sizeof(hit.normal));
        bb_set_output_float(b, 5, hit.distance);
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * Proximity: the distance between A and B (their positions, or barycenters,
 * a character's bounding box center) against Distance. The settings flags
 * (local 1) pick which of In Range, Out Range, Enter Range and Exit Range are
 * outputs; Enter and Exit are the frames the state (local 0) changes.
 */
#define PROXIMITY_WASOUT 0
#define PROXIMITY_WASIN 1

static int cb_proximity(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_SETTINGSEDITED) return NMO_ENGINE_BR_OK;
    static const char *const names[] = {"In Range", "Out Range", "Enter Range", "Exit Range"};
    const char *outputs[4];
    uint32_t mask = (uint32_t)bb_local_int(b, 1, 15);
    uint32_t old = (uint32_t)nmo_engine_block_output_count(b), count = 0;
    bool same = true;
    for (unsigned bit = 0; bit < 4; ++bit) {
        if (!(mask & (1u << bit))) continue;
        const char *name = nmo_engine_block_io_name(b, true, (int)count);
        if (!name || strcmp(name, names[bit]) != 0) same = false;
        outputs[count++] = names[bit];
    }
    if ((mask & 3u) != 3u) {
        const char *last = nmo_engine_block_io_name(b, true, (int)count);
        if (!last || strcmp(last, "Else") != 0) same = false;
        outputs[count++] = "Else";
    }
    if (same && old == count) return NMO_ENGINE_BR_OK;
    return nmo_engine_block_replace_ports(b, NULL, 0, 0, outputs, count, old, NULL, 0, 0)
        ? NMO_ENGINE_BR_OK : NMO_ENGINE_BR_GENERICERROR;
}

static int bb_proximity(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    float distance = bb_input_float(b, 0, 1.0f);
    bool barycenter = bb_input_int(b, 3, 0) != 0;
    nmo_object_id_t id_a = nmo_engine_block_get_input_object(b, 1);
    nmo_object_id_t id_b = nmo_engine_block_get_input_object(b, 2);
    float current = 0.0f;
    if (!nmo_engine_entity_distance(nmo_engine_block_engine(b), id_a, id_b, barycenter, &current)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    bb_set_output_float(b, 0, current);
    int32_t flag = bb_local_int(b, 1, 15);
    int32_t was_in = bb_local_int(b, 0, 2);
    int32_t activation;
    if (current < distance) {
        activation = was_in == PROXIMITY_WASOUT && (flag & 4) ? 4 : 1; /* Enter Range, In Range */
        was_in = PROXIMITY_WASIN;
    } else {
        activation = was_in == PROXIMITY_WASIN && (flag & 8) ? 8 : 2; /* Exit Range, Out Range */
        was_in = PROXIMITY_WASOUT;
    }
    bb_set_local_int(b, 0, was_in);
    int output = 0;
    for (int bit = 0; bit < 4; bit++) {
        if (flag & (1 << bit)) {
            if (activation & (1 << bit)) {
                bb_activate_output(b, output);
                return NMO_ENGINE_BR_OK;
            }
            ++output;
        }
    }
    bb_activate_output(b, output);
    return NMO_ENGINE_BR_OK;
}

/* Ray Box Intersection: the nearest eligible box, or the first one containing the origin. */
static int bb_ray_box_intersection(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t owner = nmo_engine_block_target(b);
    if (owner == 0) return NMO_ENGINE_BR_OWNERERROR;

    bb_deactivate_input(b, 0);
    nmo_vector_t origin = {0}, direction = {0};
    nmo_engine_block_get_input_value(b, 0, &origin, sizeof(origin));
    nmo_engine_block_get_input_value(b, 1, &direction, sizeof(direction));
    nmo_object_id_t reference = nmo_engine_block_get_input_object(b, 2);
    nmo_engine_transform_ray(engine, reference, &origin, &direction);
    float depth = bb_input_float(b, 3, 100.0f);
    nmo_object_id_t group = nmo_engine_block_get_input_object(b, 4);

    nmo_engine_ray_point_t hit = {0};
    if (nmo_engine_box_raycast(engine, origin, direction, depth, group, owner, &hit) != NMO_OK) {
        return NMO_ENGINE_BR_OK;
    }
    if (hit.object == 0) {
        bb_activate_output(b, 1);
    } else if (hit.inside) {
        nmo_engine_block_set_output_value(b, 0, &hit.object, sizeof(hit.object));
        bb_activate_output(b, 2);
    } else {
        nmo_engine_block_set_output_value(b, 1, &hit.point, sizeof(hit.point));
        nmo_engine_block_set_output_value(b, 0, &hit.object, sizeof(hit.object));
        nmo_engine_transform_ray(engine, hit.object, NULL, &hit.normal);
        nmo_vector_normalize(&hit.normal);
        nmo_engine_block_set_output_value(b, 2, &hit.normal, sizeof(hit.normal));
        bb_set_output_float(b, 3, hit.distance);
        bb_activate_output(b, 0);
    }
    return NMO_ENGINE_BR_OK;
}

/* Object Between: the first obstacle along the segment between the two input objects. */
static int bb_object_between(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_object_id_t first = nmo_engine_block_get_input_object(b, 0);
    nmo_object_id_t second = nmo_engine_block_get_input_object(b, 1);
    int32_t precision = bb_input_int(b, 2, 2);
    bool only_obstacles = bb_input_int(b, 3, 1) != 0;
    nmo_object_id_t blocker = nmo_engine_object_between(nmo_engine_block_engine(b),
        first, second, precision, only_obstacles);
    if (blocker != 0) nmo_engine_block_set_output_value(b, 0, &blocker, sizeof(blocker));
    bb_activate_output(b, blocker != 0 ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

/*
 * Is In View Frustum: a 3D entity tested against the attached camera's
 * frustum (CK3dEntity::IsInViewFrustrum, or IsInViewFrustrumHierarchic with
 * Test Hierarchy), all inside as the test's mark says (IsAllInsideFrustrum),
 * its extents the ones the last render left (GetRenderExtents: the test here
 * does not update them, except a meshless entity's pixel); a 2D entity's
 * rectangle against the view. Version 3 also says whether it is all inside.
 * Other objects do nothing.
 */
static int bb_is_in_view_frustum(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    nmo_object_id_t object = nmo_engine_block_get_input_object(b, 0);
    bool hierarchy = bb_input_int(b, 1, 1) != 0;
    bool inside = false, all_inside = false;
    nmo_rect_t extents;
    if (!nmo_engine_render_test_view(engine, object, hierarchy, &inside, &all_inside, &extents)) {
        return NMO_ENGINE_BR_OK;
    }
    if (nmo_engine_block_version(b) == 0x00030000u) {
        bb_set_output_int(b, 1, all_inside ? 1 : 0);
    }
    if (inside) {
        if (nmo_guid_equals(nmo_engine_block_output_parameter_type(b, 0), CKPGUID_RECT)) {
            nmo_engine_block_set_output_value(b, 0, &extents, sizeof(extents));
        } else {
            const float top_left[2] = {extents.left, extents.top};
            const float bottom_right[2] = {extents.right, extents.bottom};
            nmo_engine_block_set_output_value(b, 0, top_left, sizeof(top_left));
            nmo_engine_block_set_output_value(b, 1, bottom_right, sizeof(bottom_right));
        }
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    bb_activate_output(b, 1);
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t logics_test_blocks[] = {
    {NMO_GUID_INIT(0x17d66d26, 0x726b7dec), "Test", bb_test, NULL, NULL},
    {NMO_GUID_INIT(0x671e4a87, 0x383b2912), "Ray Intersection", bb_ray_intersection, NULL, NULL},
    {NMO_GUID_INIT(0x5321cacb, 0xdcdc5213), "Proximity", bb_proximity, cb_proximity, NULL},
    {NMO_GUID_INIT(0x671e5a87, 0x383b2372), "Ray Box Intersection", bb_ray_box_intersection, NULL,
     NULL},
    {NMO_GUID_INIT(0x45484b53, 0x08eb1fab), "Object Between", bb_object_between, NULL, NULL},
    {NMO_GUID_INIT(0x45542a7f, 0x4c2f01a6), "Is In View Frustum", bb_is_in_view_frustum, NULL,
     NULL},
};

nmo_status_t bb_virtools_register_logics_test(nmo_engine_t *engine)
{
    static const bb_intrinsic_t known[] = {
        {bb_test, NMO_ENGINE_INTRINSIC_TEST, NMO_ENGINE_BLOCK_NO_GRAPH_STATE_READ},
    };
    return bb_register_intrinsics(engine, logics_test_blocks, sizeof(logics_test_blocks) / sizeof(logics_test_blocks[0]),
                                  known, sizeof(known) / sizeof(known[0]));
}

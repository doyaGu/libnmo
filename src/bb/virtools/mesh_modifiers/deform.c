/** @file deform.c Mesh deformation blocks. */

#include "mesh_modifiers.h"

#include "engine/sdk/nmo_engine_bitmap.h"
#include "type/nmo_type_guids.h"

#include <math.h>

#define MM_PI 3.1415926535897932f
#define MM_HALFPI 1.5707963267948966f

/* The saved box stores its maximum before its minimum. */
typedef struct saved_box {
    nmo_vector_t max, min;
} saved_box_t;

static nmo_box_t read_local_box(nmo_engine_block_t *b)
{
    saved_box_t stored = {0};
    nmo_engine_block_get_local_value(b, 1, &stored, sizeof(stored));
    return (nmo_box_t){.min = stored.min, .max = stored.max};
}

/* Older blocks store their reset positions in a local. Newer ones use the scene's vertices. */
static void reset_mesh_positions(nmo_engine_block_t *b, nmo_object_id_t mesh, int saved)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (nmo_engine_block_version(b) < 0x00020000u) {
        size_t size = 0;
        const void *positions = nmo_engine_block_local_data(b, saved, &size, NULL);
        nmo_engine_mesh_restore_positions(engine, mesh, positions, size);
    } else {
        nmo_engine_mesh_reset_positions(engine, mesh);
    }
}

static int bb_sine_deform(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!is_3d_entity(engine, nmo_engine_block_target(b))) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_object_id_t mesh = entity_target_mesh(b);
    if (mesh == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    float time = bb_local_float(b, 0, 0.0f);
    nmo_vector_t axis = input_vector(b, 0, 1.0f, 1.0f, 1.0f);
    float magnitude = bb_input_float(b, 1, 1.0f), length = bb_input_float(b, 2, 1.0f);
    if (bb_input_int(b, 3, 1) != 0) {
        reset_mesh_positions(b, mesh, 1);
    }
    nmo_engine_mesh_sine(engine, mesh, &axis, magnitude, length, time);
    time += nmo_engine_block_delta_time(b) * 0.001f;
    if (length * time > 2.0f * MM_PI) {
        time -= 2.0f * MM_PI / length;
    }
    nmo_engine_block_set_local_value(b, 0, &time, sizeof(time));
    nmo_engine_mesh_positions_changed(engine, mesh, true);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_noise(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!is_3d_entity(engine, nmo_engine_block_target(b))) {
        return NMO_ENGINE_BR_OK;
    }
    float seed = 0.1f;
    if (nmo_guid_equals(nmo_engine_block_input_parameter_type(b, 0), CKPGUID_INT)) {
        seed = (float)bb_input_int(b, 0, 0);
    } else {
        seed = bb_input_float(b, 0, 0.1f);
    }
    seed *= 0.01f;
    float scale = bb_input_float(b, 1, 50.0f);
    nmo_vector_t axis = input_vector(b, 2, 0.1f, 0.0f, 0.0f);
    nmo_object_id_t mesh = entity_target_mesh(b);
    if (mesh == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    if (bb_input_int(b, 3, 1) != 0) {
        reset_mesh_positions(b, mesh, 0);
    }
    nmo_engine_mesh_noise(engine, mesh, &axis, scale, seed);
    nmo_engine_mesh_positions_changed(engine, mesh, true);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_taper(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!is_3d_entity(engine, nmo_engine_block_target(b))) {
        return NMO_ENGINE_BR_OK;
    }
    float amount = bb_input_float(b, 0, 0.1f), curve = bb_input_float(b, 1, 0.0f);
    nmo_vector_t axis = input_vector(b, 2, 0.0f, 0.0f, 1.0f);
    bool symmetry = bb_input_int(b, 3, 0) != 0, first = bb_input_int(b, 4, 1) != 0,
         second = bb_input_int(b, 5, 1) != 0;
    nmo_object_id_t mesh = entity_target_mesh(b);
    if (mesh == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    if (bb_input_int(b, 6, 1) != 0) {
        reset_mesh_positions(b, mesh, 0);
    }
    nmo_box_t box = read_local_box(b);
    if (!nmo_engine_mesh_taper(engine, mesh, &box, &axis, amount, curve, symmetry, first, second)) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_mesh_positions_changed(engine, mesh, bb_input_int(b, 7, 1) != 0);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_twist(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!is_3d_entity(engine, nmo_engine_block_target(b))) {
        return NMO_ENGINE_BR_OK;
    }
    float angle = bb_input_float(b, 0, MM_HALFPI), bias = bb_input_float(b, 1, 0.0f);
    nmo_vector_t axis = input_vector(b, 2, 0.0f, 1.0f, 0.0f);
    nmo_object_id_t mesh = entity_target_mesh(b);
    if (mesh == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    if (bb_input_int(b, 3, 1) != 0) {
        reset_mesh_positions(b, mesh, 0);
    }
    nmo_box_t box = read_local_box(b);
    nmo_engine_mesh_twist(engine, mesh, &box, &axis, angle, bias);
    nmo_engine_mesh_positions_changed(engine, mesh, bb_input_int(b, 4, 1) != 0);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_bend(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!is_3d_entity(engine, nmo_engine_block_target(b))) {
        return NMO_ENGINE_BR_OWNERERROR; /* the DLL calls through no target */
    }
    float angle = bb_input_float(b, 0, MM_HALFPI) * 0.5f, direction = bb_input_float(b, 1, 0.0f);
    nmo_vector_t axis = input_vector(b, 2, 0.0f, 0.0f, 1.0f);
    nmo_object_id_t mesh = entity_target_mesh(b);
    if (mesh == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    if (bb_input_int(b, 3, 1) != 0) {
        reset_mesh_positions(b, mesh, 0);
        if (nmo_engine_block_version(b) >= 0x00020000u) {
            nmo_box_t box = {0};
            nmo_engine_mesh_position_box(engine, mesh, &box);
            saved_box_t initial = {box.max, box.min};
            nmo_engine_block_set_local_value(b, 1, &initial, sizeof(initial));
        }
    }
    nmo_box_t box = read_local_box(b);
    if (!(fabs((double)angle) < 0.0001)) {
        bool normals = bb_input_int(b, 4, 1) != 0;
        nmo_engine_mesh_bend(engine, mesh, &box, &axis, angle, direction, normals);
    }
    nmo_engine_mesh_positions_changed(engine, mesh, false);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_stretch(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!is_3d_entity(engine, nmo_engine_block_target(b))) {
        return NMO_ENGINE_BR_OK;
    }
    float stretch = bb_input_float(b, 0, 0.1f), amplify = bb_input_float(b, 1, 0.0f);
    nmo_vector_t axis = input_vector(b, 2, 0.0f, 0.0f, 1.0f);
    nmo_object_id_t mesh = entity_target_mesh(b);
    if (mesh == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    if (bb_input_int(b, 3, 1) != 0) {
        reset_mesh_positions(b, mesh, 0);
    }
    nmo_box_t box = read_local_box(b);
    nmo_engine_mesh_stretch(engine, mesh, &box, &axis, stretch, amplify);
    nmo_engine_mesh_positions_changed(engine, mesh, true);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_texture_displace(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!is_3d_entity(engine, nmo_engine_block_target(b))) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_object_id_t mesh = entity_target_mesh(b);
    if (mesh == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_object_id_t texture = nmo_engine_block_get_input_object(b, 0);
    if (!nmo_engine_bitmap_exists(engine, texture)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_engine_displacement_image_t image;
    if (!nmo_engine_mesh_displacement_image(engine, texture, &image) ||
        !nmo_engine_mesh_has_positions(engine, mesh)) {
        return NMO_ENGINE_BR_OK;
    }
    float red = 0.0f, green = 0.0f, blue = 0.0f, alpha = 0.0f;
    nmo_vector2_t tmin = {0.0f, 0.0f}, tmax = {-1.0f, -1.0f};
    bool reset = false, rebuild = true, displace_3d = false;
    uint32_t version = nmo_engine_block_version(b);
    if (version == 0x00010000u) {
        float effect = bb_input_float(b, 1, 0.0f);
        int32_t channel = bb_input_int(b, 2, 0);
        red = channel == 0 ? effect : 0.0f;
        green = channel == 1 ? effect : 0.0f;
        blue = channel == 2 ? effect : 0.0f;
        nmo_engine_block_get_input_value(b, 3, &tmin, sizeof(tmin));
        nmo_engine_block_get_input_value(b, 4, &tmax, sizeof(tmax));
    } else if (version == 0x00020000u || version == 0x00030000u) {
        red = bb_input_float(b, 1, 0.0f);
        green = bb_input_float(b, 2, 0.0f);
        blue = bb_input_float(b, 3, 0.0f);
        alpha = bb_input_float(b, 4, 0.0f);
        nmo_engine_block_get_input_value(b, 5, &tmin, sizeof(tmin));
        nmo_engine_block_get_input_value(b, 6, &tmax, sizeof(tmax));
        if (version == 0x00030000u) {
            reset = bb_input_int(b, 7, 0) != 0;
            rebuild = bb_input_int(b, 8, 1) != 0;
            displace_3d = bb_local_int(b, 0, 0) != 0;
        }
    }
    nmo_color_t scale = {red, green, blue, alpha};
    if (!nmo_engine_mesh_displace(engine, mesh, texture, &image, &scale, &tmin, &tmax, reset, rebuild,
                                  displace_3d)) {
        return NMO_ENGINE_BR_OK;
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_vertex_translate(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    nmo_engine_entity_handle_t handle;
    if (!nmo_engine_entity_handle(engine, target, &handle)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_object_id_t mesh = entity_target_mesh(b);
    if (mesh == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    if (bb_input_active(b, 1)) {
        reset_mesh_positions(b, mesh, 0);
        bb_deactivate_input(b, 1);
    } else {
        nmo_vector_t move = input_vector(b, 2, 0.0f, 0.0f, 0.0f);
        int32_t start = bb_input_int(b, 0, 0), count = bb_input_int(b, 1, 1);
        nmo_object_id_t ref = nmo_engine_block_get_input_object(b, 3);
        if (!nmo_engine_mesh_translate_vertices(engine, mesh, start, count, &move, target, ref)) {
            return NMO_ENGINE_BR_PARAMETERERROR;
        }
        bb_deactivate_input(b, 0);
    }
    nmo_engine_mesh_positions_changed(engine, mesh, true);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t mesh_deformers_blocks[] = {
    {NMO_GUID_INIT(0x45123704, 0x72f25769), "Sine Deform", bb_sine_deform, NULL, NULL},
    {NMO_GUID_INIT(0x3918083f, 0x77d70f5c), "Noise", bb_noise, NULL, NULL},
    {NMO_GUID_INIT(0x0e971a6b, 0x210f703a), "Taper", bb_taper, NULL, NULL},
    {NMO_GUID_INIT(0x75b066af, 0x70371b90), "Twist", bb_twist, NULL, NULL},
    {NMO_GUID_INIT(0x7c9a7008, 0x6b0f1d1f), "Bend", bb_bend, NULL, NULL},
    {NMO_GUID_INIT(0x22d774f6, 0x4ac542c3), "Stretch", bb_stretch, NULL, NULL},
    {NMO_GUID_INIT(0x32145678, 0x32145678), "Texture Displace", bb_texture_displace, NULL, NULL},
    {NMO_GUID_INIT(0x08032ebc, 0x791960c9), "Vertex Translate", bb_vertex_translate, NULL, NULL},
};

nmo_status_t bb_virtools_register_mesh_deformers(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, mesh_deformers_blocks,
                              sizeof(mesh_deformers_blocks) / sizeof(mesh_deformers_blocks[0]));
}

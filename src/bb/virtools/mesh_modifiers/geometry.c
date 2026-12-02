/** @file geometry.c Mesh topology, Explode, Skin Join and lighting blocks. */

#include "mesh_modifiers.h"

#include "engine/sdk/nmo_engine_curve.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"

static int bb_set_vertex_count(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t mesh = nmo_engine_block_target(b);
    if (!mesh_exists(nmo_engine_block_engine(b), mesh)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_mesh_set_vertex_count(nmo_engine_block_engine(b), mesh, bb_input_int(b, 0, 100));
    return NMO_ENGINE_BR_OK;
}

static int bb_set_face_count(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t mesh = nmo_engine_block_target(b);
    if (!mesh_exists(nmo_engine_block_engine(b), mesh)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_mesh_set_face_count(nmo_engine_block_engine(b), mesh, bb_input_int(b, 0, 100));
    return NMO_ENGINE_BR_OK;
}

static int cb_explode(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD) {
        nmo_object_id_t none = 0;
        nmo_engine_block_set_local_value(b, 6, &none, sizeof(none));
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_explode(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t entity = nmo_engine_block_target(b);
    if (!is_3d_entity(engine, entity)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t duration = bb_input_int(b, 0, 1000);
    float max_distance = bb_input_float(b, 2, 2.0f);
    size_t curve_size = 0;
    const void *curve = nmo_engine_block_input_data(b, 1, &curve_size);
    if (curve == NULL || curve_size == 0) {
        return NMO_ENGINE_BR_OK;
    }
    int32_t elapsed = 0;
    if (bb_input_active(b, 0)) {
        nmo_object_id_t made = mesh_local_object(b, 6);
        if (made != 0 && mesh_exists(engine, made)) {
            nmo_engine_destroy_object(engine, made);
        }
        nmo_object_id_t original = nmo_engine_entity_mesh_id(engine, entity);
        nmo_engine_block_set_local_value(b, 5, &original, sizeof(original));
        made = 0;
        if (original != 0) {
            bb_duplicate_mesh_with_suffix(engine, entity, original, "Explode", &made);
        }
        if (made != 0) {
            nmo_engine_mesh_dissociate_faces(engine, made);
        }
        nmo_engine_block_set_local_value(b, 6, &made, sizeof(made));
        nmo_engine_entity_select_mesh(engine, entity, made, true);
        nmo_vector_t center = {0.0f, 0.0f, 0.0f};
        float radius = 0.0f;
        nmo_engine_mesh_sphere(engine, made, &center, &radius);
        nmo_engine_block_set_local_value(b, 3, &center, sizeof(center));
        nmo_engine_block_set_local_value(b, 0, &elapsed, sizeof(elapsed));
        float last = max_distance * nmo_engine_curve_y(curve, curve_size, 0.0f);
        nmo_engine_block_set_local_value(b, 1, &last, sizeof(last));
        bb_deactivate_input(b, 0);
    } else {
        bb_deactivate_input(b, 1);
        elapsed = bb_local_int(b, 0, 0);
    }
    nmo_object_id_t shown = nmo_engine_entity_mesh_id(engine, entity);
    if (!nmo_engine_mesh_prepare(engine, shown)) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    nmo_vector_t direction = input_vector(b, 3, 0.0f, 0.0f, 0.0f);
    bool rotate = bb_input_int(b, 4, 1) != 0, deform = bb_input_int(b, 5, 0) != 0;
    elapsed += (int32_t)nmo_engine_block_delta_time(b);
    nmo_engine_block_set_local_value(b, 0, &elapsed, sizeof(elapsed));
    float value = max_distance * nmo_engine_curve_y(curve, curve_size, (float)elapsed / (float)duration);
    float delta = value - bb_local_float(b, 1, 0.0f);
    nmo_engine_block_set_local_value(b, 1, &value, sizeof(value));
    nmo_vector_t center = {0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_local_value(b, 3, &center, sizeof(center));
    nmo_engine_mesh_spread_faces(engine, shown, &center, &direction, max_distance, delta, rotate, deform);
    if (elapsed < duration) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t original = mesh_local_object(b, 5), made = mesh_local_object(b, 6);
    nmo_engine_entity_select_mesh(engine, entity, original, true);
    nmo_engine_entity_remove_mesh(engine, entity, made);
    if (made != 0 && mesh_exists(engine, made)) {
        nmo_engine_destroy_object(engine, made);
    }
    nmo_engine_entity_hide(engine, entity);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Update the owner's mesh from the saved correspondence before it is rendered. */
static void skin_join_render(nmo_engine_block_t *b, nmo_object_id_t entity)
{
    size_t objects_size = 0, table_size = 0;
    const void *objects = nmo_engine_block_local_data(b, 0, &objects_size, NULL);
    const void *table = nmo_engine_block_local_data(b, 1, &table_size, NULL);
    nmo_engine_mesh_follow_vertices(nmo_engine_block_engine(b), entity, objects, objects_size, table,
                                    table_size);
}

static void skin_join_attach(nmo_engine_block_t *b, bool on)
{
    nmo_engine_block_set_entity_pre_draw(b, nmo_engine_block_owner(b), on ? skin_join_render : NULL);
}

static float skin_join_threshold(void *user)
{
    return bb_input_float(user, 0, 0.2f);
}

static void skin_join_edited(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_allocator_t *alloc = nmo_engine_host_allocator(engine);
    int pins = nmo_engine_block_input_parameter_count(b);
    nmo_object_id_t *objects = pins > 1 ? (nmo_object_id_t *)nmo_alloc(alloc, (size_t)pins * sizeof(*objects), 0u) : NULL;
    size_t count = 0, source_capacity = 0;
    for (int pin = 1; objects != NULL && pin < pins; pin++) {
        nmo_object_id_t object = nmo_engine_block_get_input_object(b, pin);
        if (is_3d_entity(engine, object)) {
            objects[count++] = object;
            nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, object);
            int32_t vertices = nmo_engine_mesh_vertex_count(engine, mesh);
            if (vertices > 0) {
                source_capacity += (size_t)vertices;
            }
        }
    }
    nmo_engine_block_set_local_value(b, 0, objects, count * sizeof(*objects));
    size_t table_size = 0;
    void *table = nmo_engine_mesh_match_vertices(engine, nmo_engine_block_owner(b), objects, count,
                                                 source_capacity, skin_join_threshold, b, &table_size);
    if (table != NULL) {
        nmo_engine_block_set_local_value(b, 1, table, table_size);
    }
    nmo_free(alloc, table);
    nmo_free(alloc, objects);
}

static int cb_skin_join(nmo_engine_block_t *b, uint32_t message)
{
    bool joining = bb_local_int(b, 2, 0) != 0;
    if (message == NMO_ENGINE_MSG_EDITED) {
        skin_join_edited(b);
    } else if (message == NMO_ENGINE_MSG_RESET && joining) {
        const int32_t off = 0;
        nmo_engine_block_set_local_value(b, 2, &off, sizeof(off));
        skin_join_attach(b, false);
    } else if ((message == NMO_ENGINE_MSG_PAUSE || message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) && joining) {
        skin_join_attach(b, false);
    } else if ((message == NMO_ENGINE_MSG_RESUME || message == NMO_ENGINE_MSG_ACTIVATESCRIPT) && joining) {
        skin_join_attach(b, true);
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_skin_join(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        const int32_t on = 1;
        nmo_engine_block_set_local_value(b, 2, &on, sizeof(on));
        skin_join_attach(b, true);
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        skin_join_attach(b, false);
        const int32_t off = 0;
        nmo_engine_block_set_local_value(b, 2, &off, sizeof(off));
        return NMO_ENGINE_BR_OK;
    }
    size_t size = 0;
    const void *objects = nmo_engine_block_local_data(b, 0, &size, NULL);
    nmo_engine_entity_follow_visible_bounds(nmo_engine_block_engine(b), nmo_engine_block_owner(b), objects,
                                            size);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static int bb_precompute_lighting(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t entity = nmo_engine_block_target(b);
    nmo_engine_entity_handle_t handle;
    if (!nmo_engine_entity_handle(engine, entity, &handle)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, entity);
    if (!nmo_engine_mesh_prepare(engine, mesh)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bool specular = bb_input_int(b, 0, 0) != 0;
    if (nmo_engine_entity_resolve(engine, handle) != 0) {
        nmo_engine_mesh_bake_lighting(engine, entity, mesh, specular);
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_set_patch_mesh_steps(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (is_3d_entity(engine, target)) {
        target = nmo_engine_entity_mesh_id(engine, target);
    }
    if (nmo_engine_patch_mesh_has_steps(engine, target)) {
        nmo_engine_patch_mesh_set_steps(engine, target, bb_input_int(b, 0, 1));
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_set_progressive_mesh_options(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t mesh = nmo_engine_block_target(b);
    if (!mesh_exists(engine, mesh)) {
        return NMO_ENGINE_BR_OK;
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_mesh_set_progressive_option(engine, mesh, NMO_ENGINE_PROGRESSIVE_MESH_ENABLED,
                                           bb_input_int(b, 0, 1));
    nmo_engine_mesh_set_progressive_option(engine, mesh, NMO_ENGINE_PROGRESSIVE_MESH_MORPH,
                                           bb_input_int(b, 1, 0));
    nmo_engine_mesh_set_progressive_option(engine, mesh, NMO_ENGINE_PROGRESSIVE_MESH_STEP,
                                           bb_input_int(b, 2, 0));
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t mesh_geometry_blocks[] = {
    {NMO_GUID_INIT(0x4bf4352e, 0x6c786db2), "Set Vertex Count", bb_set_vertex_count, NULL, NULL},
    {NMO_GUID_INIT(0x15a14196, 0x69530840), "Set Face Count", bb_set_face_count, NULL, NULL},
    {NMO_GUID_INIT(0x002d010a, 0x003d010a), "Explode", bb_explode, cb_explode, NULL},
    {NMO_GUID_INIT(0x38677c72, 0x4f4715cb), "Skin Join", bb_skin_join, cb_skin_join, NULL},
    {NMO_GUID_INIT(0x053a5be9, 0x78cc3e15), "Precompute Lighting", bb_precompute_lighting, NULL, NULL},
    {NMO_GUID_INIT(0x50c12830, 0x18033a52), "Set PatchMesh Steps", bb_set_patch_mesh_steps, NULL, NULL},
    {NMO_GUID_INIT(0x10357830, 0x18099a52), "Set Progressive Mesh Options", bb_set_progressive_mesh_options,
     NULL, NULL},
};

nmo_status_t bb_virtools_register_mesh_geometry(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, mesh_geometry_blocks,
                              sizeof(mesh_geometry_blocks) / sizeof(mesh_geometry_blocks[0]));
}

/** @file morph.c Mesh morphing blocks. */

#include "mesh_modifiers.h"

static int cb_mesh_morpher(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD) {
        nmo_object_id_t initial =
                            nmo_engine_entity_mesh_id(nmo_engine_block_engine(b), nmo_engine_block_owner(b)),
                        none = 0;
        nmo_engine_block_set_local_value(b, 0, &initial, sizeof(initial));
        nmo_engine_block_set_local_value(b, 1, &none, sizeof(none));
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_mesh_morpher(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t entity = nmo_engine_block_target(b);
    nmo_object_id_t start = nmo_engine_block_get_input_object(b, 0),
                    end = nmo_engine_block_get_input_object(b, 1);
    if (!mesh_exists(engine, start) || !mesh_exists(engine, end)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    if (nmo_engine_object_class(engine, start) != nmo_engine_object_class(engine, end) ||
        nmo_engine_mesh_vertex_count(engine, start) != nmo_engine_mesh_vertex_count(engine, end)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    if (!is_3d_entity(engine, entity)) {
        return NMO_ENGINE_BR_OWNERERROR; /* the DLL calls through no target */
    }
    nmo_object_id_t made = mesh_local_object(b, 1);
    if (!mesh_exists(engine, made)) {
        made = 0;
    }
    if (nmo_engine_entity_mesh_id(engine, entity) != made) {
        nmo_object_id_t old = nmo_engine_entity_mesh_id(engine, entity);
        nmo_engine_block_set_local_value(b, 0, &old, sizeof(old));
    }
    if (made == 0 ||
        nmo_engine_mesh_vertex_count(engine, made) != nmo_engine_mesh_vertex_count(engine, start)) {
        if (made != 0) {
            nmo_engine_destroy_object(engine, made);
        }
        if (!bb_duplicate_mesh_with_suffix(engine, entity, start, "_Morpher", &made)) {
            return NMO_ENGINE_BR_OK;
        }
        nmo_engine_block_set_local_value(b, 1, &made, sizeof(made));
        if (made == 0) {
            return NMO_ENGINE_BR_OK;
        }
    }
    nmo_engine_entity_select_mesh(engine, entity, made, false);
    bool vertex_normals = bb_input_int(b, 3, 0) != 0;
    float effect = bb_input_float(b, 2, 0.5f);
    if (!nmo_engine_mesh_interpolate(engine, made, start, end, effect, vertex_normals)) {
        return NMO_ENGINE_BR_OK;
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Snapshot the neutral mesh before reading any weight. Each source can alias the live mesh. */
static int bb_multi_mesh_morpher(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!is_3d_entity(engine, nmo_engine_block_target(b))) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_object_id_t mesh = entity_target_mesh(b);
    if (!nmo_engine_mesh_has_positions(engine, mesh)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    int32_t count = nmo_engine_mesh_vertex_count(engine, mesh);
    nmo_object_id_t first = nmo_engine_block_get_input_object(b, 0);
    if (!nmo_engine_mesh_has_positions(engine, first) ||
        nmo_engine_mesh_vertex_count(engine, first) != count) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_allocator_t *alloc = nmo_engine_host_allocator(engine);
    size_t bytes = (size_t)count * sizeof(nmo_vector_t);
    nmo_vector_t *base = count > 0 ? (nmo_vector_t *)nmo_alloc(alloc, bytes, 0u) : NULL;
    if (base == NULL) {
        return NMO_ENGINE_BR_OK;
    }
    if (!nmo_engine_mesh_read_positions(engine, first, base, (size_t)count)) {
        nmo_free(alloc, base);
        return NMO_ENGINE_BR_PARAMETERERROR;
    }

    int pins = nmo_engine_block_input_parameter_count(b);
    bool relative = bb_local_int(b, 2, 0) != 0;
    float inverse = 1.0f;
    if (relative) {
        nmo_engine_mesh_restore_positions(engine, mesh, base, bytes);
    } else {
        float sum = 0.0f;
        for (int pin = 1; pin < pins; pin += 2) {
            sum += bb_input_float(b, pin, 1.0f);
        }
        inverse = sum == 0.0f ? 1.0f : 1.0f / sum;
        float weight = bb_input_float(b, 1, 1.0f) * inverse;
        nmo_engine_mesh_scale_positions(engine, mesh, base, (size_t)count, weight);
    }
    for (int pin = 2; pin < pins; pin += 2) {
        nmo_object_id_t source = nmo_engine_block_get_input_object(b, pin);
        bool matches = nmo_engine_mesh_has_positions(engine, source) &&
                       nmo_engine_mesh_vertex_count(engine, source) == count;
        float weight = bb_input_float(b, pin + 1, 1.0f);
        if (matches && weight != 0.0f) {
            nmo_engine_mesh_accumulate_positions(engine, mesh, source, relative ? base : NULL, (size_t)count,
                                                 relative ? weight : weight * inverse);
        }
    }
    nmo_free(alloc, base);
    nmo_engine_mesh_positions_changed(engine, mesh, bb_local_int(b, 1, 1) != 0);
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t mesh_morphers_blocks[] = {
    {NMO_GUID_INIT(0xff0d010a, 0x001d010a), "Mesh Morpher", bb_mesh_morpher, cb_mesh_morpher, NULL},
    {NMO_GUID_INIT(0x53da65c4, 0x6f0f194a), "Multi Mesh Morpher", bb_multi_mesh_morpher, NULL, NULL},
};

nmo_status_t bb_virtools_register_mesh_morphers(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, mesh_morphers_blocks,
                              sizeof(mesh_morphers_blocks) / sizeof(mesh_morphers_blocks[0]));
}

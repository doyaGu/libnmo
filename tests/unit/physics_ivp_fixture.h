#ifndef NMO_TEST_PHYSICS_IVP_FIXTURE_H
#define NMO_TEST_PHYSICS_IVP_FIXTURE_H

#include "engine_fixture.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_ref.h"
#include "type/nmo_type_guids.h"

#define GUID_PHYSICALIZE NMO_GUID(0x7522370e, 0x37ec15ec)

/* A 3D object at (x, y, z) whose mesh is a box of half sizes `hx, hy, hz` */
static nmo_object_id_t box(engine_fixture_t *f, const char *name, float x, float y, float z,
                           float hx, float hy, float hz)
{
    nmo_object_id_t id = fixture_create(f, NMO_CID_3DOBJECT, name);
    nmo_object_id_t mesh = fixture_create(f, NMO_CID_MESH, name);
    nmo_3dentity_state_t *entity = (nmo_3dentity_state_t *)fixture_state(f, id);
    nmo_mesh_state_t *state = (nmo_mesh_state_t *)fixture_state(f, mesh);
    if (entity == NULL || state == NULL) {
        return 0;
    }
    memset(entity->world_matrix, 0, sizeof(entity->world_matrix));
    entity->world_matrix[0] = entity->world_matrix[5] = entity->world_matrix[10] = 1.0f;
    entity->world_matrix[15] = 1.0f;
    entity->world_matrix[12] = x;
    entity->world_matrix[13] = y;
    entity->world_matrix[14] = z;
    entity->current_mesh = nmo_ref_from_id(mesh);
    state->vertices = (nmo_vertex_t *)nmo_arena_alloc(nmo_document_internal_arena(f->document),
                                                      8u * sizeof(nmo_vertex_t), _Alignof(nmo_vertex_t));
    if (state->vertices == NULL) {
        return 0;
    }
    memset(state->vertices, 0, 8u * sizeof(nmo_vertex_t));
    for (int i = 0; i < 8; i++) {
        state->vertices[i].position = (nmo_vector_t){(i & 1) ? hx : -hx, (i & 2) ? hy : -hy,
                                                     (i & 4) ? hz : -hz};
    }
    state->vertex_count = 8;
    return id;
}

/* Physicalize `target` with its own mesh as its convex shape, kept as `surface` */
static nmo_object_id_t physicalize_after(engine_fixture_t *f, nmo_object_id_t target, bool fixed,
                                         const char *surface, uint32_t delay)
{
    nmo_object_id_t block = fixture_block(f, GUID_PHYSICALIZE, "Physicalize");
    if (block == 0 || fixture_target(f, block) == 0) {
        return 0;
    }
    fixture_input_int(f, fixture_target(f, block), (int32_t)target);
    fixture_link(f, f->script_in, BLOCK_IN(f, block, 0), delay);
    fixture_input_int(f, BLOCK_PIN(f, block, 0), fixed ? 1 : 0);
    fixture_input_value(f, BLOCK_PIN(f, block, 10), surface, strlen(surface) + 1u);
    const nmo_3dentity_state_t *entity = (const nmo_3dentity_state_t *)fixture_state(f, target);
    fixture_input_int(f, BLOCK_PIN(f, block, 11), (int32_t)nmo_ref_runtime_id(&entity->current_mesh));
    return block;
}

static nmo_object_id_t physicalize(engine_fixture_t *f, nmo_object_id_t target, bool fixed,
                                   const char *surface)
{
    return physicalize_after(f, target, fixed, surface, 0);
}

static float position(engine_fixture_t *f, nmo_object_id_t id, int axis)
{
    float m[16];
    return nmo_engine_entity_world_matrix(f->engine, id, m) ? m[12 + axis] : -1000.0f;
}

static bool int_attribute(engine_fixture_t *f, const char *name, nmo_object_id_t object, int32_t value)
{
    nmo_manager_entry_create_options_t create = {
        .enabled = true, .attribute_type_guid = CKPGUID_INT, .category = "Test",
        .has_compatible_class_id = true, .compatible_class_id = NMO_CID_BEOBJECT,
        .has_flags = true, .flags = 0u};
    uint32_t type = UINT32_MAX;
    if (nmo_object_edit_ensure_attribute_manager_entry(nmo_script_edit_document_edit(f->tx), name,
                                                       &create, &type) != NMO_OK) {
        return false;
    }
    nmo_object_id_t param = fixture_create(f, NMO_CID_PARAMETEROUT, "Attribute Value");
    nmo_parameter_state_t *state = (nmo_parameter_state_t *)fixture_state(f, param);
    nmo_beobject_state_t *owner = (nmo_beobject_state_t *)fixture_state(f, object);
    if (state == NULL || owner == NULL ||
        nmo_array_alloc(&state->buffer_data, 1u, sizeof(value), NULL) != NMO_OK) {
        return false;
    }
    state->type_guid = CKPGUID_INT;
    state->mode = CKPARAM_MODE_BUFFER;
    state->has_state = true;
    memcpy(state->buffer_data.data, &value, sizeof(value));
    return nmo_beobject_attribute_array_append(&owner->attributes, param, type, NULL) == NMO_OK;
}

#endif /* NMO_TEST_PHYSICS_IVP_FIXTURE_H */

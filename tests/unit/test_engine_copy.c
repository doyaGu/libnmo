#include "engine_fixture.h"
#include "engine/sdk/nmo_engine_material.h"
#include "engine/sdk/nmo_engine_mesh_edit.h"
#include "../../src/engine/engine_internal.h"
#include "../../src/engine/kernel/world/world.h"

#ifdef NMO_TEST_PARAM_PLUGIN
#include "../fixtures/behavior_parameter_plugin.h"
#include "core/nmo_shared_library.h"
#include "extension/nmo_extension_registry.h"
#endif
#include "document/nmo_document_save.h"
#include "engine/nmo_engine_render.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_ref.h"
#include "type/nmo_object_guids.h"

#include <math.h>
#include <stdio.h>

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)
#define GUID_OBJECT_COPY NMO_GUID(0x3f6b0ac7, 0x47d20f78)
#define GUID_OBJECT_DELETE NMO_GUID(0x74120ded, 0x76524673)
#define GUID_OBJECT_CREATE NMO_GUID(0x271538e6, 0x2fae49ac)
#define GUID_DELETE_DYNAMIC_OBJECTS NMO_GUID(0x0cba3195, 0x53440e4c)
#define GUID_RESTORE_IC NMO_GUID(0x766e4e44, 0x4fac6d52)
#define GUID_TT_RESTORE_IC NMO_GUID(0x7e0f2f58, 0x232d3109)
#define GUID_SET_PARENT NMO_GUID(0x9d9d9d98, 0x7e7a7f75)
#define GUID_TT_SAVE_IC NMO_GUID(0x30362f34, 0x1935316f)
#define GUID_SET_AS_ACTIVE_CAMERA NMO_GUID(0x368f0ab1, 0x2d8957e4)
#define GUID_SET_CLIPPING_PLANES NMO_GUID(0x652316a2, 0x01aa09a9)

#define DEPENDENCIES_CHUNK_CUSTOM 0x12248768u

/* The files the engine loads, from the scratch directory */
static const char *resolve_scratch(void *user_data, const char *name)
{
    static char path[512];
    (void)user_data;
    int length = snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, name);
    return length > 0 && (size_t)length < sizeof(path) ? path : NULL;
}

/* An entity saved at `x` on the X axis with unit axes, under `parent` (0 for none) */
static void place_entity(engine_fixture_t *f, nmo_object_id_t id, float x, nmo_object_id_t parent)
{
    nmo_3dentity_state_t *state = (nmo_3dentity_state_t *)fixture_state(f, id);
    ASSERT_NOT_NULL(state);
    memset(state->world_matrix, 0, sizeof(state->world_matrix));
    state->world_matrix[0] = state->world_matrix[5] = state->world_matrix[10] = 1.0f;
    state->world_matrix[15] = 1.0f;
    state->world_matrix[12] = x;
    if (parent != 0) {
        state->parent = nmo_ref_from_id(parent);
    }
}

/*
 * Save "template.nmo": an entity "Template" at x 3, saved to start active
 * and with an initial value, with a script "Template Script" (one block) saved to start active; its
 * child "Child" at x 4; and a group "Members" holding the template.
 */
static void save_template_file(void)
{
    engine_fixture_t g;
    fixture_begin_document(&g);
    nmo_object_t *owner = nmo_object_repository_find_by_id(g.repo, g.owner_id);
    ASSERT_NOT_NULL(owner);
    ASSERT_EQ(NMO_OK, nmo_object_set_name(owner, "Template"));
    nmo_object_id_t child = fixture_create(&g, NMO_CID_3DENTITY, "Child");
    nmo_object_id_t group = fixture_create(&g, NMO_CID_GROUP, "Members");
    ASSERT_TRUE(child != 0 && group != 0);
    place_entity(&g, g.owner_id, 3.0f, 0);
    place_entity(&g, child, 4.0f, g.owner_id);
    nmo_group_state_t *members = (nmo_group_state_t *)fixture_state(&g, group);
    ASSERT_NOT_NULL(members);
    nmo_ref_t *refs = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&members->object_ids, 1u, (void **)&refs));
    refs[0] = nmo_ref_from_id(g.owner_id);
    g.script_id = fixture_add_script(&g, "Template Script", &g.script_in);
    ASSERT_TRUE(g.script_id != 0);
    nmo_beobject_state_t *be = (nmo_beobject_state_t *)fixture_state(&g, g.owner_id);
    nmo_behavior_state_t *script = (nmo_behavior_state_t *)fixture_state(&g, g.script_id);
    ASSERT_TRUE(be != NULL && script != NULL);
    be->has_single_activity = 1;
    be->single_activity_flags = CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_INTERNAL_IC;
    script->has_single_activity = true;
    script->single_activity_flags = CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET;
    fixture_begin_edit(&g);
    nmo_object_id_t nop = fixture_block(&g, GUID_NOP, "Nop");
    ASSERT_TRUE(nop != 0);
    fixture_link(&g, g.script_in, BLOCK_IN(&g, nop, 0), 0);
    fixture_commit(&g, NULL);
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, "template.nmo");
    ASSERT_EQ(NMO_OK, nmo_document_save_file(g.document, path, NULL));
    fixture_end(&g);
}

/* The loaded file's object named `name`; 0 when there is none. */
static nmo_object_id_t loaded_named(engine_fixture_t *f, int32_t file, const char *name)
{
    for (int32_t i = 0; i < nmo_engine_loaded_object_count(f->engine, file); i++) {
        nmo_object_id_t id = nmo_engine_loaded_object(f->engine, file, i);
        const char *object_name = nmo_engine_object_name(f->engine, id);
        if (object_name != NULL && strcmp(object_name, name) == 0) {
            return id;
        }
    }
    return 0;
}

/* The script named `name` other than `other`; 0 when there is none. */
static nmo_object_id_t script_named(engine_fixture_t *f, const char *name, nmo_object_id_t other)
{
    for (int32_t i = 0; i < nmo_engine_script_count(f->engine); i++) {
        nmo_object_id_t id = nmo_engine_script_id(f->engine, i);
        const char *script_name = nmo_engine_object_name(f->engine, id);
        if (id != other && script_name != NULL && strcmp(script_name, name) == 0) {
            return id;
        }
    }
    return 0;
}

/* The copy of the template's child: the copies take the IDs after the template's copy. */
static nmo_object_id_t copied_child(engine_fixture_t *f, nmo_object_id_t copy)
{
    for (nmo_object_id_t id = copy + 1u; id < copy + 16u; id++) {
        const char *name = nmo_engine_object_name(f->engine, id);
        if (name != NULL && strcmp(name, "Child") == 0) {
            return id;
        }
    }
    return 0;
}

/* The X of the entity's world position; NaN for no entity */
static float position_x(engine_fixture_t *f, nmo_object_id_t id)
{
    float m[16];
    return nmo_engine_entity_world_matrix(f->engine, id, m) ? m[12] : NAN;
}

TEST(engine_copy, copies_take_scripts_children_and_the_original_state)
{
    save_template_file();
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);
    int32_t file = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_load(f.engine, "template.nmo", true, &file));
    nmo_object_id_t original = loaded_named(&f, file, "Template");
    nmo_object_id_t child = loaded_named(&f, file, "Child");
    nmo_object_id_t group = loaded_named(&f, file, "Members");
    nmo_object_id_t script = script_named(&f, "Template Script", 0);
    ASSERT_TRUE(original != 0 && child != 0 && group != 0 && script != 0);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    /* Moved at run time: the copies are where the originals are now */
    float m[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, original, m));
    m[12] = 10.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, original, m, false));

    nmo_object_id_t ids[2] = {original, f.owner_id};
    nmo_object_id_t copies[2] = {0, 0};
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, ids, 2, false, copies));
    nmo_object_id_t copy = copies[0];
    ASSERT_TRUE(copy != 0 && copy != original);
    ASSERT_TRUE(copies[1] != 0 && copies[1] != f.owner_id);
    ASSERT_STR_EQ("Template", nmo_engine_object_name(f.engine, copy));
    ASSERT_FLOAT_EQ(10.0f, position_x(&f, copy), 0.0001f);
    /* The child is copied under the copy (3D entity children), the original keeps its own */
    nmo_object_id_t child_copy = copied_child(&f, copy);
    ASSERT_TRUE(child_copy != 0 && child_copy != child);
    ASSERT_EQ(copy, nmo_engine_entity_parent(f.engine, child_copy));
    ASSERT_EQ(original, nmo_engine_entity_parent(f.engine, child));
    ASSERT_FLOAT_EQ(11.0f, position_x(&f, child_copy), 0.0001f);
    /* Not in the original's group: the default options leave groups out */
    ASSERT_EQ(1, nmo_engine_group_count(f.engine, group));

    /* The copied script is active as its original is (to run this frame), and runs as its own */
    nmo_object_id_t script_copy = script_named(&f, "Template Script", script);
    ASSERT_TRUE(script_copy != 0);
    ASSERT_TRUE(nmo_engine_object_is_active(f.engine, copy));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, script_copy));
    ASSERT_EQ(1u, runs(&f, script));
    fixture_end(&f);
}

TEST(engine_copy, primary_document_copies_keep_runtime_state_and_leave_the_document_unchanged)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t gap = fixture_create(&f, NMO_CID_OBJECT, "Removed");
    nmo_object_id_t child = fixture_create(&f, NMO_CID_3DENTITY, "Child");
    ASSERT_TRUE(gap != 0 && child != 0);
    ASSERT_EQ(NMO_OK, nmo_object_repository_remove(f.repo, gap));
    place_entity(&f, f.owner_id, 3, 0);
    place_entity(&f, child, 4, f.owner_id);
    f.script_id = fixture_add_script(&f, "Primary Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t nop = fixture_block(&f, GUID_NOP, "Nop");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, nop, 0), 0);
    nmo_object_id_t reference = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_3DENTITY, "Child Reference", &reference));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, reference, &child, sizeof(child)));
    float matrix[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, f.owner_id, matrix));
    matrix[12] = 10;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, matrix, false));
    size_t count = nmo_object_repository_get_count(f.repo);
    nmo_object_id_t originals[] = {f.owner_id, child, reference};
    nmo_object_id_t copies[3] = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, originals, 3, false, copies));
    ASSERT_TRUE(copies[0] != 0 && copies[1] != 0 && copies[2] != 0);
    ASSERT_NE(copies[0], copies[1]);
    ASSERT_EQ(copies[0], nmo_engine_entity_parent(f.engine, copies[1]));
    ASSERT_FLOAT_EQ(10, position_x(&f, copies[0]), 0.0001f);
    ASSERT_FLOAT_EQ(11, position_x(&f, copies[1]), 0.0001f);
    nmo_object_id_t remapped = 0;
    read_value(&f, copies[2], &remapped, sizeof(remapped));
    ASSERT_EQ(copies[1], remapped);
    nmo_object_id_t script_copy = script_named(&f, "Primary Script", f.script_id);
    ASSERT_TRUE(script_copy != 0);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20));
    ASSERT_EQ(1u, runs(&f, script_copy));
    ASSERT_EQ(1u, runs(&f, f.script_id));
    nmo_object_id_t again = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &f.owner_id, 1, false, &again));
    ASSERT_TRUE(again != 0 && again != copies[0]);
    ASSERT_EQ(count, nmo_object_repository_get_count(f.repo));
    ASSERT_NULL(nmo_object_repository_find_by_id(f.repo, copies[0]));
    ASSERT_FLOAT_EQ(3, ((const nmo_3dentity_state_t *)fixture_state(&f, f.owner_id))->world_matrix[12], 0.0001f);
    ASSERT_FLOAT_EQ(4, ((const nmo_3dentity_state_t *)fixture_state(&f, child))->world_matrix[12], 0.0001f);
    fixture_end(&f);
}

TEST(engine_copy, copies_of_primary_copies_keep_shared_dependencies)
{
    save_template_file();
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t texture = fixture_create(&f, NMO_CID_TEXTURE, "Shared Texture");
    nmo_object_id_t material = fixture_create(&f, NMO_CID_MATERIAL, "Material");
    ASSERT_TRUE(texture != 0 && material != 0);
    nmo_material_state_t *state = fixture_state(&f, material);
    ASSERT_NOT_NULL(state);
    state->textures[0] = nmo_ref_from_id(texture);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);
    int32_t file = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_load(f.engine, "template.nmo", true, &file));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_object_id_t first = 0, second = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &material, 1, false, &first));
    ASSERT_TRUE(first != 0);
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &first, 1, false, &second));
    ASSERT_TRUE(second != 0 && second != first);
    nmo_engine_material_t desc;
    ASSERT_TRUE(nmo_engine_material(f.engine, first, &desc));
    ASSERT_EQ(texture, desc.texture);
    ASSERT_TRUE(nmo_engine_material(f.engine, second, &desc));
    ASSERT_EQ(texture, desc.texture);
    fixture_end(&f);
}


TEST(engine_copy, material_writes_live_in_the_world_and_copies_keep_a_blocks_texgen)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t material = fixture_create(&f, NMO_CID_MATERIAL, "Material");
    ASSERT_TRUE(material != 0);
    nmo_material_state_t *state = fixture_state(&f, material);
    ASSERT_NOT_NULL(state);
    state->has_material_data = 0; /* CK's defaults: a file leaves the data out */
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    /* The writes are the world's CKMaterial, which saves its data now; the file keeps its own */
    const nmo_color_t red = {1.0f, 0.0f, 0.0f, 0.5f};
    nmo_engine_material_set_color(f.engine, material, NMO_ENGINE_MATERIAL_DIFFUSE, &red, true);
    nmo_engine_material_set_power(f.engine, material, 12.0f);
    const nmo_material_state_t *live = nmo_world_get(f.engine->world, material, NMO_CID_MATERIAL);
    ASSERT_NOT_NULL(live);
    ASSERT_FLOAT_EQ(1.0f, live->diffuse.r, 0);
    ASSERT_FLOAT_EQ(1.0f, live->diffuse.a, 0);
    ASSERT_FLOAT_EQ(12.0f, live->power, 0);
    ASSERT_EQ(1, live->has_material_data);
    const nmo_material_state_t *file = fixture_file_state(f.engine, material);
    ASSERT_NOT_NULL(file);
    ASSERT_FLOAT_EQ(0.7f, file->diffuse.r, 0);
    ASSERT_EQ(0, file->has_material_data);

    /* A copy takes the world's members and the texture generation a block set */
    ASSERT_TRUE(eng_material_set_texgen(f.engine, material, 2, 0));
    nmo_object_id_t copy = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &material, 1, false, &copy));
    ASSERT_TRUE(copy != 0 && copy != material);
    nmo_engine_material_t desc;
    ASSERT_TRUE(nmo_engine_material(f.engine, copy, &desc));
    ASSERT_FLOAT_EQ(1.0f, desc.diffuse[0], 0);
    ASSERT_FLOAT_EQ(12.0f, desc.power, 0);
    ASSERT_EQ(2, desc.texgen);
    fixture_end(&f);
}

#ifdef NMO_HAS_CHECKPOINTS
TEST(engine_copy, rollback_restores_mesh_channels_materials_and_topology)
{
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 4u * 1024u * 1024u;
    nmo_object_id_t material = fixture_create(&f, NMO_CID_MATERIAL, "Surface");
    fixture_commit(&f, NULL);
    nmo_mesh_state_t *state = NULL;
    nmo_object_id_t mesh = eng_create_mesh(f.engine, "Mesh", 3, 1, &state);
    eng_mesh_handle_t *copy = eng_mesh_handle(f.engine, mesh);
    ASSERT_NOT_NULL(copy);
    ASSERT_EQ(0, eng_mesh_add_channel(f.engine, copy, material));
    float *uvs = eng_mesh_channel_uvs_mut(f.engine, copy, 0);
    ASSERT_NOT_NULL(uvs);
    uvs[0] = 0.25f;
    nmo_material_state_t *surface = eng_material_mut(f.engine, material);
    ASSERT_NOT_NULL(surface);
    surface->emissive.r = 0.5f;
    nmo_region_image_t *root = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(root);
    for (int pass = 0; pass < 3; ++pass) {
        eng_mesh_remove_channel(f.engine, copy, 0);
        ASSERT_TRUE(eng_mesh_set_vertex_count(f.engine, mesh, 12));
        eng_material_mut(f.engine, material)->emissive.r = 1.0f;
        for (int i = 0; i < 20; ++i) {
            nmo_object_id_t other = eng_create_mesh(f.engine, "Branch", 1, 0, &state);
            ASSERT_NOT_NULL(eng_mesh_handle(f.engine, other));
        }
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, root));
        copy = eng_mesh_handle_find(f.engine, mesh);
        ASSERT_NOT_NULL(copy);
        nmo_engine_mesh_t desc;
        ASSERT_TRUE(nmo_engine_mesh(f.engine, mesh, &desc));
        ASSERT_EQ(3, desc.vertex_count);
        ASSERT_EQ(1u, copy->channels.count);
        ASSERT_EQ(material, NMO_ARRAY_DATA(nmo_engine_channel_t, &copy->channels)[0].material);
        ASSERT_FLOAT_EQ(0.25f, NMO_ARRAY_DATA(nmo_engine_channel_t, &copy->channels)[0].uvs[0], 0);
        ASSERT_FLOAT_EQ(0.5f, eng_material(f.engine, material)->emissive.r, 0);
    }
    nmo_region_image_destroy(root);
    fixture_end(&f);
}
#endif

TEST(engine_copy, copy_remaps_live_mesh_material_channels_when_requested)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t material = fixture_create(&f, NMO_CID_MATERIAL, "Channel Material");
    fixture_commit(&f, NULL);
    nmo_mesh_state_t *state = NULL;
    nmo_object_id_t mesh = eng_create_mesh(f.engine, "Mesh", 1, 0, &state);
    ASSERT_TRUE(mesh != 0);
    eng_mesh_handle_t *live = eng_mesh_handle(f.engine, mesh);
    ASSERT_NOT_NULL(live);
    ASSERT_EQ(0, eng_mesh_add_channel(f.engine, live, material));

    eng_dependencies_t dependencies = {0};
    dependencies.classes[NMO_CID_MESH] = 1u;
    nmo_object_id_t copy = 0;
    ASSERT_EQ(NMO_OK, eng_copy_objects(f.engine, &mesh, 1, &dependencies, false, false, &copy));
    nmo_engine_mesh_t copied_mesh;
    ASSERT_TRUE(nmo_engine_mesh(f.engine, copy, &copied_mesh));
    ASSERT_EQ(1, copied_mesh.channel_count);
    nmo_object_id_t copied_material = copied_mesh.channels[0].material;
    ASSERT_TRUE(copied_material != 0 && copied_material != material);
    ASSERT_EQ(NMO_CID_MATERIAL, nmo_engine_object_class(f.engine, copied_material));
    ASSERT_TRUE(nmo_engine_mesh(f.engine, mesh, &copied_mesh));
    ASSERT_EQ(material, copied_mesh.channels[0].material);
    fixture_end(&f);
}

/* Write CK's custom CKDependencies sub-chunk (class, mask pairs) as `param`'s saved value. */
static void save_dependencies(engine_fixture_t *f, nmo_object_id_t param, const uint32_t *pairs,
                              size_t count)
{
    /* A saved state, in the document: before the engine borrows it */
    ASSERT_NULL(f->engine);
    nmo_parameter_state_t *state = (nmo_parameter_state_t *)fixture_state(f, param);
    ASSERT_NOT_NULL(state);
    nmo_chunk_t *chunk = nmo_chunk_create(nmo_document_internal_arena(f->document));
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, DEPENDENCIES_CHUNK_CUSTOM));
    for (size_t i = 0; i < count * 2u; i++) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, pairs[i]));
    }
    nmo_chunk_close(chunk);
    state->subchunk = chunk;
}

TEST(engine_copy, object_copy_joins_groups_and_delete_leaves_them)
{
    save_template_file();
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t copier = fixture_block(&f, GUID_OBJECT_COPY, "Copy");
    nmo_object_id_t deleter = fixture_block(&f, GUID_OBJECT_DELETE, "Delete");
    ASSERT_TRUE(copier != 0 && deleter != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, copier, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, copier, 0), BLOCK_IN(&f, deleter, 0), 0);
    nmo_object_id_t options = 0, original_pin = 0, deleted_pin = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, BLOCK_PIN(&f, copier, 0),
                                                                   &options));
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(
                          f.tx, BLOCK_PIN(&f, copier, 1), &original_pin));
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(
                          f.tx, BLOCK_PIN(&f, deleter, 0), &deleted_pin));
    /* Ballance's options: a behavioral object copies its groups too */
    const uint32_t pairs[] = {NMO_CID_BEOBJECT, 7u};
    save_dependencies(&f, options, pairs, 1u);
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);
    int32_t file = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_load(f.engine, "template.nmo", true, &file));
    nmo_object_id_t original = loaded_named(&f, file, "Template");
    nmo_object_id_t group = loaded_named(&f, file, "Members");
    ASSERT_TRUE(original != 0 && group != 0);
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, original_pin, &original, sizeof(original)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, deleted_pin, &original, sizeof(original)));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    uint32_t copy = 0;
    read_value(&f, BLOCK_POUT(&f, copier, 0), &copy, sizeof(copy));
    ASSERT_TRUE(copy != 0 && copy != original);
    /* The copy joined the original's group; deleting the original took it out */
    ASSERT_EQ(1, nmo_engine_group_count(f.engine, group));
    ASSERT_EQ(copy, nmo_engine_group_object(f.engine, group, 0));
    ASSERT_TRUE(nmo_engine_object_is_active(f.engine, copy));
    fixture_end(&f);
}

TEST(engine_copy, primary_object_copy_runs_inside_a_script)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t original = fixture_create(&f, NMO_CID_3DENTITY, "Primary Template");
    ASSERT_TRUE(original != 0);
    place_entity(&f, original, 3, 0);
    f.script_id = fixture_add_script(&f, "Copier", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t first = fixture_block(&f, GUID_OBJECT_COPY, "First Copy");
    nmo_object_id_t second = fixture_block(&f, GUID_OBJECT_COPY, "Second Copy");
    nmo_object_id_t after = fixture_block(&f, GUID_NOP, "After Copies");
    ASSERT_TRUE(first != 0 && second != 0 && after != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, first, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, first, 0), BLOCK_IN(&f, second, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, second, 0), BLOCK_IN(&f, after, 0), 0);
    fixture_input_value(&f, BLOCK_PIN(&f, first, 1), &original, sizeof(original));
    fixture_input_value(&f, BLOCK_PIN(&f, second, 1), &original, sizeof(original));
    fixture_commit(&f, NULL);
    size_t count = nmo_object_repository_get_count(f.repo);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20));
    nmo_object_id_t copies[2] = {0};
    read_value(&f, BLOCK_POUT(&f, first, 0), &copies[0], sizeof(copies[0]));
    read_value(&f, BLOCK_POUT(&f, second, 0), &copies[1], sizeof(copies[1]));
    ASSERT_TRUE(copies[0] != 0 && copies[1] != 0);
    ASSERT_NE(copies[0], copies[1]);
    ASSERT_NE(original, copies[0]);
    ASSERT_NE(original, copies[1]);
    ASSERT_FLOAT_EQ(3, position_x(&f, copies[0]), 0.0001f);
    ASSERT_FLOAT_EQ(3, position_x(&f, copies[1]), 0.0001f);
    ASSERT_EQ(1u, runs(&f, after));
    ASSERT_EQ(count, nmo_object_repository_get_count(f.repo));
    fixture_end(&f);
}

TEST(engine_copy, unique_name_copies_take_the_next_number)
{
    save_template_file();
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t first = fixture_block(&f, GUID_OBJECT_COPY, "Copy");
    nmo_object_id_t second = fixture_block(&f, GUID_OBJECT_COPY, "Copy Again");
    ASSERT_TRUE(first != 0 && second != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, first, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, first, 0), BLOCK_IN(&f, second, 0), 0);
    nmo_object_id_t options[2] = {0}, original_pins[2] = {0};
    const nmo_object_id_t copiers[2] = {first, second};
    for (int i = 0; i < 2; i++) {
        ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(
                              f.tx, BLOCK_PIN(&f, copiers[i], 0), &options[i]));
        ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(
                              f.tx, BLOCK_PIN(&f, copiers[i], 1), &original_pins[i]));
    }
    /* CKObject's name with CK_DEPENDENCIES_COPY_OBJECT_UNIQUENAME, the children copied too */
    const uint32_t pairs[] = {NMO_CID_OBJECT, 3u, NMO_CID_3DENTITY, 7u};
    save_dependencies(&f, options[0], pairs, 2u);
    save_dependencies(&f, options[1], pairs, 2u);
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);
    int32_t file = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_load(f.engine, "template.nmo", true, &file));
    nmo_object_id_t original = loaded_named(&f, file, "Template");
    ASSERT_TRUE(original != 0);
    for (int i = 0; i < 2; i++) {
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, original_pins[i], &original,
                                                     sizeof(original)));
    }

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    uint32_t copy1 = 0, copy2 = 0;
    read_value(&f, BLOCK_POUT(&f, first, 0), &copy1, sizeof(copy1));
    read_value(&f, BLOCK_POUT(&f, second, 0), &copy2, sizeof(copy2));
    ASSERT_TRUE(copy1 != 0 && copy2 != 0 && copy1 != copy2);
    ASSERT_STR_EQ("Template", nmo_engine_object_name(f.engine, original));
    ASSERT_STR_EQ("Template001", nmo_engine_object_name(f.engine, copy1));
    ASSERT_STR_EQ("Template002", nmo_engine_object_name(f.engine, copy2));
    /* The scripts keep their names: CKBehavior's default options skip the check */
    ASSERT_TRUE(script_named(&f, "Template Script", 0) != 0);
    ASSERT_EQ(original, nmo_engine_object_named(f.engine, "Template", 0));
    fixture_end(&f);
}

/* The source of the block's target, made for it */
static nmo_object_id_t target_source(engine_fixture_t *f, nmo_object_id_t block)
{
    nmo_object_id_t source = 0;
    nmo_object_id_t target = fixture_target(f, block);
    if (target == 0 ||
        nmo_script_edit_ensure_input_parameter_source(f->tx, target, &source) != NMO_OK) {
        return 0;
    }
    return source;
}

TEST(engine_copy, object_delete_takes_what_its_options_delete)
{
    save_template_file();
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t deleter = fixture_block(&f, GUID_OBJECT_DELETE, "Delete");
    ASSERT_TRUE(deleter != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, deleter, 0), 0);
    nmo_object_id_t deleted_pin = 0, options = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(
                          f.tx, BLOCK_PIN(&f, deleter, 0), &deleted_pin));
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, BLOCK_PIN(&f, deleter, 1),
                                                                   &options));
    /* Ballance's level unloading: a group takes its objects along */
    const uint32_t pairs[] = {NMO_CID_GROUP, 1u};
    save_dependencies(&f, options, pairs, 1u);
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);
    int32_t file = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_load(f.engine, "template.nmo", true, &file));
    nmo_object_id_t original = loaded_named(&f, file, "Template");
    nmo_object_id_t child = loaded_named(&f, file, "Child");
    nmo_object_id_t group = loaded_named(&f, file, "Members");
    nmo_object_id_t script = script_named(&f, "Template Script", 0);
    ASSERT_TRUE(original != 0 && child != 0 && group != 0 && script != 0);
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, deleted_pin, &group, sizeof(group)));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, script));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    /* The group's member went with its script (deleting, always); not the member's child, which
     * the default delete options leave */
    float m[16];
    ASSERT_FALSE(nmo_engine_entity_world_matrix(f.engine, original, m));
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, script));
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, child, m));
    fixture_end(&f);
}

/* Destroying without dependencies takes the delete mode's defaults (CK: NULL dependencies), as the
 * blocks that destroy what they made do: the object and its script, not its child */
TEST(engine_copy, destroy_without_dependencies_uses_the_defaults)
{
    save_template_file();
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);
    int32_t file = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_load(f.engine, "template.nmo", true, &file));
    nmo_object_id_t original = loaded_named(&f, file, "Template");
    nmo_object_id_t child = loaded_named(&f, file, "Child");
    nmo_object_id_t script = script_named(&f, "Template Script", 0);
    ASSERT_TRUE(original != 0 && child != 0 && script != 0);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    eng_destroy_objects(f.engine, &original, 1, NULL);
    float m[16];
    ASSERT_FALSE(nmo_engine_entity_world_matrix(f.engine, original, m));
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, script));
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, child, m));
    fixture_end(&f);
}

TEST(engine_copy, delete_dynamic_objects_takes_the_dynamic_ones)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t dynamic = fixture_block(&f, GUID_OBJECT_CREATE, "Create Dynamic");
    nmo_object_id_t kept = fixture_block(&f, GUID_OBJECT_CREATE, "Create Kept");
    nmo_object_id_t deleter = fixture_block(&f, GUID_DELETE_DYNAMIC_OBJECTS, "Delete");
    ASSERT_TRUE(dynamic != 0 && kept != 0 && deleter != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, dynamic, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, dynamic, 0), BLOCK_IN(&f, kept, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, kept, 0), BLOCK_IN(&f, deleter, 0), 1);
    fixture_input_int(&f, BLOCK_PIN(&f, dynamic, 0), NMO_CID_DATAARRAY);
    fixture_input_value(&f, BLOCK_PIN(&f, dynamic, 1), "Dynamic", 8u);
    fixture_input_int(&f, BLOCK_PIN(&f, kept, 0), NMO_CID_DATAARRAY);
    fixture_input_value(&f, BLOCK_PIN(&f, kept, 1), "Kept", 5u);
    fixture_commit(&f, NULL);
    /* Local 0 is the Dynamic setting: off for the second */
    const nmo_behavior_state_t *state = (const nmo_behavior_state_t *)fixture_state(&f, kept);
    ASSERT_TRUE(state != NULL && state->local_parameters.count >= 1);
    const int32_t off = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(
                          f.engine, nmo_behavior_ref_array_get_id(&state->local_parameters, 0),
                          &off, sizeof(off)));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_TRUE(nmo_engine_object_named(f.engine, "Dynamic", NMO_CID_DATAARRAY) != 0);
    ASSERT_TRUE(nmo_engine_object_named(f.engine, "Kept", NMO_CID_DATAARRAY) != 0);
    /* Deleted at the end of the frame Delete Dynamic Objects ran in */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, deleter));
    ASSERT_EQ(0u, nmo_engine_object_named(f.engine, "Dynamic", NMO_CID_DATAARRAY));
    ASSERT_TRUE(nmo_engine_object_named(f.engine, "Kept", NMO_CID_DATAARRAY) != 0);
    fixture_end(&f);
}

TEST(engine_copy, initial_conditions_are_restored)
{
    save_template_file();
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t array = fixture_create(&f, NMO_CID_DATAARRAY, "Rows");
    ASSERT_TRUE(array != 0);
    /* Frame 0: the template's own initial value back; frame 1: the template and its child, and
     * the array, saved as they are; frame 2: those back */
    nmo_object_id_t restore = fixture_block(&f, GUID_RESTORE_IC, "Restore");
    nmo_object_id_t save = fixture_block(&f, GUID_TT_SAVE_IC, "Save");
    nmo_object_id_t save_rows = fixture_block(&f, GUID_TT_SAVE_IC, "Save Rows");
    nmo_object_id_t restore_all = fixture_block(&f, GUID_TT_RESTORE_IC, "Restore All");
    nmo_object_id_t restore_rows = fixture_block(&f, GUID_RESTORE_IC, "Restore Rows");
    nmo_object_id_t detach = fixture_block(&f, GUID_SET_PARENT, "Detach"); /* after the save */
    nmo_object_id_t restore_child = fixture_block(&f, GUID_RESTORE_IC, "Restore Child");
    ASSERT_TRUE(restore != 0 && save != 0 && save_rows != 0 && restore_all != 0 && restore_rows != 0 &&
                detach != 0 && restore_child != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, restore, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, save, 0), 1);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, save_rows, 0), 1);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, restore_all, 0), 2);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, restore_rows, 0), 2);
    fixture_link(&f, BLOCK_OUT(&f, save, 0), BLOCK_IN(&f, detach, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, restore_child, 0), 2);
    fixture_input_int(&f, BLOCK_PIN(&f, save, 0), 1); /* Hierarchy */
    fixture_input_int(&f, BLOCK_PIN(&f, restore_all, 0), 1);
    nmo_object_id_t restore_target = target_source(&f, restore);
    nmo_object_id_t save_target = target_source(&f, save);
    nmo_object_id_t restore_all_target = target_source(&f, restore_all);
    nmo_object_id_t detach_target = target_source(&f, detach);
    nmo_object_id_t restore_child_target = target_source(&f, restore_child);
    ASSERT_TRUE(restore_target != 0 && save_target != 0 && restore_all_target != 0 &&
                detach_target != 0 && restore_child_target != 0);
    fixture_input_int(&f, fixture_target(&f, save_rows), (int32_t)array);
    fixture_input_int(&f, fixture_target(&f, restore_rows), (int32_t)array);
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);
    int32_t file = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_load(f.engine, "template.nmo", true, &file));
    nmo_object_id_t original = loaded_named(&f, file, "Template");
    nmo_object_id_t child = loaded_named(&f, file, "Child");
    ASSERT_TRUE(original != 0 && child != 0);
    for (int i = 0; i < 3; i++) {
        nmo_object_id_t pin = i == 0 ? restore_target : i == 1 ? save_target : restore_all_target;
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, pin, &original, sizeof(original)));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, detach_target, &child, sizeof(child)));
    ASSERT_EQ(NMO_OK,
              nmo_engine_set_param_value(f.engine, restore_child_target, &child, sizeof(child)));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    /* Moved with its child: Restore IC puts it back where it was loaded (it was saved with an
     * initial value), the child keeps its place (it has none) */
    float m[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, original, m));
    m[12] = 10.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, original, m, false));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_FLOAT_EQ(3.0f, position_x(&f, original), 0.0001f);
    ASSERT_FLOAT_EQ(11.0f, position_x(&f, child), 0.0001f);
    /* Saved at frame 1 with the hierarchy and an empty array, the child then detached; moved
     * and filled after */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(0u, nmo_engine_entity_parent(f.engine, child));
    m[12] = 20.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, original, m, false));
    ASSERT_FLOAT_EQ(11.0f, position_x(&f, child), 0.0001f);
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(f.engine, array, -1, CKARRAYTYPE_INT,
                                                     NMO_GUID(0u, 0u)));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, array, -1, NULL));
    ASSERT_EQ(1, nmo_engine_array_row_count(f.engine, array));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_FLOAT_EQ(3.0f, position_x(&f, original), 0.0001f);
    ASSERT_FLOAT_EQ(11.0f, position_x(&f, child), 0.0001f);
    /* Its own Restore IC gives the child its parent back (CK3dEntity::Load): it moves with it */
    ASSERT_EQ(original, nmo_engine_entity_parent(f.engine, child));
    m[12] = 5.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, original, m, false));
    ASSERT_FLOAT_EQ(13.0f, position_x(&f, child), 0.0001f);
    ASSERT_EQ(0, nmo_engine_array_row_count(f.engine, array));
    ASSERT_EQ(0, nmo_engine_array_column_count(f.engine, array));
    fixture_end(&f);
}

static void input_float_value(engine_fixture_t *f, nmo_object_id_t pin, float value)
{
    fixture_input_value(f, pin, &value, sizeof(value));
}

/* A camera's initial value holds its clipping planes too (CKCamera::Load) */
TEST(engine_copy, initial_condition_restores_camera_planes)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t camera = fixture_create(&f, NMO_CID_CAMERA, "Camera");
    ASSERT_TRUE(camera != 0);
    place_entity(&f, camera, 0.0f, 0);
    nmo_camera_state_t *state = (nmo_camera_state_t *)fixture_state(&f, camera);
    ASSERT_NOT_NULL(state);
    state->fov = 1.0f;
    state->orthographic_zoom = 1.0f;
    state->projection_type = 1u;
    state->near_plane = 1.0f;
    state->far_plane = 200.0f;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    /* Frame 0: active, planes 2-300; frame 1: saved; frame 2: planes 4-2500; frame 3: restored */
    nmo_object_id_t active = fixture_block(&f, GUID_SET_AS_ACTIVE_CAMERA, "Active");
    nmo_object_id_t first = fixture_block(&f, GUID_SET_CLIPPING_PLANES, "First Planes");
    nmo_object_id_t save = fixture_block(&f, GUID_TT_SAVE_IC, "Save");
    nmo_object_id_t later = fixture_block(&f, GUID_SET_CLIPPING_PLANES, "Later Planes");
    nmo_object_id_t restore = fixture_block(&f, GUID_RESTORE_IC, "Restore");
    nmo_object_id_t blocks[5] = {active, first, save, later, restore};
    const uint32_t delays[5] = {0, 0, 1, 2, 3};
    for (int i = 0; i < 5; i++) {
        ASSERT_TRUE(blocks[i] != 0 && fixture_target(&f, blocks[i]) != 0);
        fixture_input_int(&f, fixture_target(&f, blocks[i]), (int32_t)camera);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, blocks[i], 0), delays[i]);
    }
    input_float_value(&f, BLOCK_PIN(&f, first, 0), 2.0f);
    input_float_value(&f, BLOCK_PIN(&f, first, 1), 300.0f);
    input_float_value(&f, BLOCK_PIN(&f, later, 0), 4.0f);
    input_float_value(&f, BLOCK_PIN(&f, later, 1), 2500.0f);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_frame_t frame;
    for (int i = 0; i < 3; i++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_EQ(camera, frame.camera);
    ASSERT_FLOAT_EQ(2500.0f, frame.far_plane, 0.001f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_FLOAT_EQ(2.0f, frame.near_plane, 0.001f);
    ASSERT_FLOAT_EQ(300.0f, frame.far_plane, 0.001f);
    fixture_end(&f);
}

typedef struct copy_callback_log {
    nmo_object_id_t attached, owner;
    unsigned attaches, calls;
} copy_callback_log_t;

static int selected_copy_function(nmo_engine_block_t *block)
{
    copy_callback_log_t *log = nmo_engine_block_user_data(block);
    log->calls++;
    return NMO_ENGINE_BR_OK;
}

static int observe_copy_callbacks(nmo_engine_block_t *block, uint32_t message)
{
    copy_callback_log_t *log = nmo_engine_block_user_data(block);
    if (message == NMO_ENGINE_MSG_LOAD) nmo_engine_block_set_function(block, selected_copy_function);
    if (message == NMO_ENGINE_MSG_ATTACH) {
        log->attached = nmo_engine_block_id(block);
        log->owner = nmo_engine_block_owner(block);
        log->attaches++;
        return NMO_ENGINE_BR_GENERICERROR;
    }
    return NMO_ENGINE_BR_OK;
}

TEST(engine_copy, copied_block_preserves_its_selected_function_and_notifies_attach)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t child = fixture_block(&f, GUID_NOP, "Observer");
    fixture_commit_bare(&f, NULL);
    copy_callback_log_t log = {0};
    const nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Observer",
        .callback = observe_copy_callbacks, .user_data = &log};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(0u, log.attaches);

    nmo_object_id_t copy = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &child, 1, false, &copy));
    ASSERT_TRUE(copy != 0 && copy != child);
    ASSERT_EQ(1u, log.attaches);
    ASSERT_EQ(copy, log.attached);
    ASSERT_EQ(f.owner_id, log.owner);
    int32_t node = eng_map_get(&f.engine->node_map, copy);
    ASSERT_TRUE(node >= 0);
    ASSERT_EQ(NMO_ENGINE_BR_OK, eng_execute_behavior(f.engine, node));
    ASSERT_EQ(1u, log.calls);
    fixture_end(&f);
}

typedef struct delete_callback_log {
    nmo_object_id_t children[2];
    nmo_object_id_t owner;
    unsigned detaches;
    bool queued_without_notification, alive_during_detach;
} delete_callback_log_t;

static int observe_delete_detach(nmo_engine_block_t *block, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_DETACH) return NMO_ENGINE_BR_OK;
    delete_callback_log_t *log = nmo_engine_block_user_data(block);
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    log->alive_during_detach &=
        nmo_engine_block_id(block) == log->children[log->detaches % 2] &&
        nmo_engine_block_owner(block) == log->owner &&
        nmo_world_has(engine->world, log->children[0]) &&
        nmo_world_has(engine->world, log->children[1]);
    log->detaches++;
    return NMO_ENGINE_BR_GENERICERROR; /* deletion does not use SetOwner's veto */
}

static int queue_test_deletions(nmo_engine_block_t *block)
{
    delete_callback_log_t *log = nmo_engine_block_user_data(block);
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_engine_destroy_object(engine, log->children[0]);
    eng_dependencies_t deps = {0};
    eng_destroy_objects(engine, &log->children[1], 1, &deps);
    nmo_engine_destroy_object(engine, log->children[0]);
    log->queued_without_notification = log->detaches == 0 &&
        nmo_world_has(engine->world, log->children[0]) &&
        nmo_world_has(engine->world, log->children[1]);
    nmo_engine_block_activate_input(block, 0, false);
    return NMO_ENGINE_BR_OK;
}

TEST(engine_copy, deletion_notifies_owned_blocks_before_the_batch_disappears)
{
    for (int deferred = 0; deferred < 2; ++deferred) {
        engine_fixture_t f;
        fixture_begin(&f);
        delete_callback_log_t log = {.owner = f.owner_id, .alive_during_detach = true};
        log.children[0] = fixture_block(&f, GUID_NOP, "First");
        log.children[1] = fixture_block(&f, GUID_NOP, "Second");
        nmo_object_id_t driver = fixture_block(&f, GUID_OBJECT_DELETE, "Queue Delete");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, driver, 0), 0);
        fixture_commit_bare(&f, NULL);
        const nmo_engine_block_desc_t victim = {.guid = GUID_NOP, .name = "Observer",
            .callback = observe_delete_detach, .user_data = &log};
        const nmo_engine_block_desc_t request = {.guid = GUID_OBJECT_DELETE, .name = "Queue Delete",
            .function = queue_test_deletions, .user_data = &log};
        ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &victim));
        ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &request));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        if (deferred) {
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
            ASSERT_TRUE(log.queued_without_notification);
        } else {
            eng_destroy_objects(f.engine, log.children, 2, NULL);
        }
        ASSERT_EQ(2u, log.detaches);
        ASSERT_TRUE(log.alive_during_detach);
        ASSERT_FALSE(nmo_world_has(f.engine->world, log.children[0]));
        ASSERT_FALSE(nmo_world_has(f.engine->world, log.children[1]));
        fixture_end(&f);
    }
}

static void execute_delay_graph(engine_fixture_t *f, nmo_object_id_t graph, unsigned inputs)
{
    int32_t index = eng_map_get(&f->engine->node_map, graph);
    ASSERT_TRUE(index >= 0);
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &f->engine->nodes)[index];
    for (uint32_t i = 0; i < node->input_count; i++) {
        if ((inputs & (1u << i)) != 0)
            eng_set_io_active(f->engine, *eng_index(f->engine, node->first_input + i), true);
    }
    ASSERT_EQ(NMO_ENGINE_BR_OK, eng_execute_behavior(f->engine, index));
}

TEST(engine_copy, copying_a_pending_graph_keeps_the_queue_but_clears_the_link_flags)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t graph = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_graph(f.tx, f.script_id, "Pending", &graph));
    nmo_object_id_t in = 0, out = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f.tx, graph, NMO_SCRIPT_EDIT_IO_INPUT, "In", &in));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f.tx, graph, NMO_SCRIPT_EDIT_IO_OUTPUT, "Out", &out));
    fixture_link_in(&f, graph, in, out, 3);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    execute_delay_graph(&f, graph, 1);
    nmo_object_id_t copy = 0, reset_copy = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &graph, 1, false, &copy));
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &graph, 1, false, &reset_copy));

    int32_t node = eng_map_get(&f.engine->node_map, copy);
    ASSERT_TRUE(node >= 0);
    eng_node_t *pending = &NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[node];
    ASSERT_EQ(1u, pending->delayed_count);
    ASSERT_EQ(2, eng_link_delay(f.engine, pending->first_link));
    ASSERT_FALSE(NMO_ARRAY_DATA(eng_link_t, &f.engine->links)[pending->first_link].in_delayed_list);
    execute_delay_graph(&f, copy, 1);
    ASSERT_TRUE(eng_io_active(f.engine, *eng_index(f.engine, pending->first_output)));
    ASSERT_EQ(0, eng_link_delay(f.engine, pending->first_link));

    int32_t reset = eng_map_get(&f.engine->node_map, reset_copy);
    ASSERT_TRUE(reset >= 0);
    eng_behavior_reset(f.engine, reset);
    ASSERT_EQ(0u, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[reset].delayed_count);
    execute_delay_graph(&f, reset_copy, 1);
    ASSERT_EQ(2, eng_link_delay(f.engine, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[reset].first_link));
    ASSERT_FALSE(eng_io_active(f.engine, *eng_index(f.engine, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[reset].first_output)));
    fixture_end(&f);
}

TEST(engine_copy, copies_preserve_delayed_queue_order_and_duplicate_entries)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t graph = 0, in[2], out[2];
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_graph(f.tx, f.script_id, "Ordered", &graph));
    for (unsigned i = 0; i < 2; i++) {
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f.tx, graph, NMO_SCRIPT_EDIT_IO_INPUT,
                                               i ? "Second In" : "First In", &in[i]));
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f.tx, graph, NMO_SCRIPT_EDIT_IO_OUTPUT,
                                               i ? "Second Out" : "First Out", &out[i]));
        fixture_link_in(&f, graph, in[i], out[i], 6);
    }
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    execute_delay_graph(&f, graph, 2);
    execute_delay_graph(&f, graph, 1);
    nmo_object_id_t first = 0, second = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &graph, 1, false, &first));
    execute_delay_graph(&f, first, 3);
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &first, 1, false, &second));
    int32_t node = eng_map_get(&f.engine->node_map, second);
    ASSERT_TRUE(node >= 0);
    const eng_node_t *pending = &NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[node];
    ASSERT_EQ(4u, pending->delayed_count);
    const int32_t *queue = eng_index(f.engine, pending->first_delayed);
    ASSERT_EQ((int32_t)pending->first_link + 1, queue[0]);
    ASSERT_EQ((int32_t)pending->first_link, queue[1]);
    ASSERT_EQ(queue[1], queue[2]);
    ASSERT_EQ(queue[0], queue[3]);
    ASSERT_FALSE(NMO_ARRAY_DATA(eng_link_t, &f.engine->links)[queue[0]].in_delayed_list);
    ASSERT_FALSE(NMO_ARRAY_DATA(eng_link_t, &f.engine->links)[queue[1]].in_delayed_list);
    fixture_end(&f);
}

TEST(engine_copy, deletion_clears_object_values_and_disconnects_deleted_parameter_sources)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t gone = fixture_create(&f, NMO_CID_GROUP, "Gone");
    nmo_object_id_t kept = fixture_create(&f, NMO_CID_GROUP, "Kept");
    nmo_object_id_t table = fixture_create(&f, NMO_CID_DATAARRAY, "Object Refs");
    nmo_object_id_t output = 0, local = 0, integer = 0, collection = 0, input = 0;
    ASSERT_TRUE(gone != 0 && kept != 0 && table != 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_OUT,
              CKPGUID_GROUP, "Object", &output));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
              CKPGUID_GROUP, "Destination", &local));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
              CKPGUID_INT, "Integer", &integer));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
              CKPGUID_OBJECTARRAY, "Object Array", &collection));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_IN,
              CKPGUID_GROUP, "Input", &input));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, output, local));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, output, input));
    fixture_commit(&f, NULL);

    const nmo_object_id_t ids[] = {kept, gone, 0, gone};
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, output, &gone, sizeof(gone)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local, &kept, sizeof(kept)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, integer, &gone, sizeof(gone)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, collection, ids, sizeof(ids)));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(f.engine, table, -1, CKARRAYTYPE_PARAMETER, CKPGUID_GROUP));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, table, -1, NULL));
    nmo_engine_cell_t cell = {.type = CKARRAYTYPE_PARAMETER, .data = &gone, .size = sizeof(gone)};
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, table, 0, 0, &cell));
    nmo_engine_destroy_object(f.engine, gone);

    nmo_object_id_t value = 0, found[4];
    read_value(&f, output, &value, sizeof(value));
    ASSERT_EQ(0u, value);
    read_value(&f, input, &value, sizeof(value));
    ASSERT_EQ(0u, value);
    read_value(&f, local, &value, sizeof(value));
    ASSERT_EQ(kept, value);
    read_value(&f, integer, &value, sizeof(value));
    ASSERT_EQ(gone, value);
    read_value(&f, collection, found, sizeof(found));
    const nmo_object_id_t expected[] = {kept, 0, 0, 0};
    ASSERT_EQ(0, memcmp(expected, found, sizeof(found)));
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, table, 0, 0, &cell));
    ASSERT_EQ(sizeof(value), cell.size);
    memcpy(&value, cell.data, sizeof(value));
    ASSERT_EQ(0u, value);

    nmo_engine_destroy_object(f.engine, output);
    const void *bytes = NULL;
    size_t size = 0;
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_engine_param_value(f.engine, input, &bytes, &size, NULL));
    fixture_end(&f);
}

typedef struct plugin_delete_log {
    nmo_object_id_t retired, kept, first_target, second_target;
    unsigned deleted, checked;
    bool targets_live_during_delete, targets_gone_during_check;
} plugin_delete_log_t;

static void plugin_delete_value(const nmo_engine_t *engine, nmo_object_id_t parameter,
                                 void *value, size_t size, void *user_data)
{
    (void)value;
    (void)size;
    plugin_delete_log_t *log = user_data;
    if (parameter == log->retired) {
        log->targets_live_during_delete =
            nmo_engine_object_class(engine, log->first_target) == NMO_CID_GROUP &&
            nmo_engine_object_class(engine, log->second_target) == NMO_CID_GROUP;
    }
    log->deleted++;
}

static void plugin_check_refs(const nmo_engine_t *engine, nmo_object_id_t parameter,
                               void *value, size_t size, void *user_data)
{
    plugin_delete_log_t *log = user_data;
    if (parameter != log->kept || size != 2 * sizeof(nmo_object_id_t)) return;
    log->targets_gone_during_check =
        nmo_engine_object_class(engine, log->first_target) == 0 &&
        nmo_engine_object_class(engine, log->second_target) == 0;
    nmo_object_id_t *ids = value;
    for (unsigned i = 0; i < 2; i++) {
        if (nmo_engine_object_class(engine, ids[i]) == 0) ids[i] = 0;
    }
    log->checked++;
}

TEST(engine_copy, registered_parameter_callbacks_bracket_complete_deletion_batches)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const nmo_guid_t guid = NMO_GUID(0x67cb6ca2, 0x416e87af);
    const nmo_type_descriptor_t type = {.guid = guid, .name = "Plugin Object Pair",
        .size = 2 * sizeof(nmo_object_id_t), .alignment = _Alignof(nmo_object_id_t),
        .category = NMO_TYPE_CATEGORY_SCALAR, .valid = true};
    nmo_type_registry_t *types = nmo_context_get_type_registry(f.ctx);
    ASSERT_EQ(NMO_OK, nmo_type_registry_begin_update(types));
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(types, &type));
    ASSERT_EQ(NMO_OK, nmo_type_registry_finalize(types));
    plugin_delete_log_t log = {
        .first_target = fixture_create(&f, NMO_CID_GROUP, "First Target"),
        .second_target = fixture_create(&f, NMO_CID_GROUP, "Second Target"),
    };
    ASSERT_TRUE(log.first_target != 0 && log.second_target != 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                   guid, "Retired", &log.retired));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                   guid, "Kept", &log.kept));
    fixture_commit(&f, NULL);
    const nmo_engine_param_delete_hooks_t hooks = {.type = guid, .delete_value = plugin_delete_value,
        .check_references = plugin_check_refs, .user_data = &log};
    ASSERT_EQ(NMO_OK, nmo_engine_register_param_delete_hooks(f.engine, &hooks));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    const nmo_object_id_t targets[] = {log.first_target, log.second_target};
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, log.kept, targets, sizeof(targets)));

    const nmo_object_id_t batch[] = {log.first_target, log.retired, log.second_target, log.retired};
    eng_destroy_objects(f.engine, batch, 4, NULL);
    ASSERT_TRUE(log.targets_live_during_delete);
    ASSERT_TRUE(log.targets_gone_during_check);
    ASSERT_EQ(1u, log.deleted);
    ASSERT_EQ(1u, log.checked);
    nmo_object_id_t value[2];
    read_value(&f, log.kept, value, sizeof(value));
    ASSERT_EQ(0u, value[0]);
    ASSERT_EQ(0u, value[1]);
    fixture_end(&f);
    ASSERT_EQ(2u, log.deleted);
    ASSERT_EQ(1u, log.checked);
}

typedef struct projected_value {
    nmo_object_id_t target;
    uint32_t tag;
} projected_value_t;

typedef struct delete_queue_allocator {
    nmo_allocator_t system;
    bool armed;
    unsigned allocations_before_failure;
    unsigned failures;
} delete_queue_allocator_t;

static void *allocate_for_delete_test(void *user, size_t size, size_t alignment)
{
    delete_queue_allocator_t *allocator = user;
    if (allocator->armed) {
        if (allocator->allocations_before_failure == 0) {
            allocator->failures++;
            return NULL;
        }
        allocator->allocations_before_failure--;
    }
    return nmo_alloc(&allocator->system, size, alignment);
}

static void free_for_delete_test(void *user, void *ptr)
{
    delete_queue_allocator_t *allocator = user;
    nmo_free(&allocator->system, ptr);
}

typedef struct shortcut_delete_log {
    nmo_object_id_t array;
    nmo_object_id_t source;
    nmo_object_id_t temporary;
    unsigned deleted_source;
    unsigned deleted_temporary;
    unsigned checked_replacements;
    unsigned checked_temporary;
    bool source_was_still_shared;
} shortcut_delete_log_t;

static void log_shortcut_delete(const nmo_engine_t *engine, nmo_object_id_t parameter,
                                 void *data, size_t size, void *user)
{
    (void)data;
    (void)size;
    shortcut_delete_log_t *log = user;
    if (parameter == log->source) {
        log->deleted_source++;
        log->source_was_still_shared =
            nmo_engine_array_cell_parameter(engine, log->array, 0, 0) == log->source;
    } else if (parameter == log->temporary) {
        log->deleted_temporary++;
    }
}

static void log_shortcut_check(const nmo_engine_t *engine, nmo_object_id_t parameter,
                                void *data, size_t size, void *user)
{
    (void)data;
    (void)size;
    shortcut_delete_log_t *log = user;
    if (parameter == 0 || nmo_engine_object_class(engine, log->source) != 0) return;
    if (parameter == log->temporary) {
        log->checked_temporary++;
    } else if (parameter == nmo_engine_array_cell_parameter(engine, log->array, 0, 0) ||
               parameter == nmo_engine_array_cell_parameter(engine, log->array, 1, 0)) {
        log->checked_replacements++;
    }
}

static void bind_saved_parameter_cells(engine_fixture_t *f, nmo_object_id_t array,
                                       nmo_object_id_t parameter, nmo_guid_t type, uint32_t rows)
{
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    nmo_dataarray_state_t *table = fixture_state(f, array);
    table->column_count = 1;
    table->row_count = rows;
    table->column_formats = nmo_arena_alloc(arena, sizeof(*table->column_formats),
                                            _Alignof(nmo_dataarray_column_format_t));
    table->rows = nmo_arena_alloc(arena, rows * sizeof(*table->rows), _Alignof(nmo_dataarray_row_t));
    ASSERT_NOT_NULL(table->column_formats);
    ASSERT_NOT_NULL(table->rows);
    table->column_formats[0] = (nmo_dataarray_column_format_t){
        .type = CKARRAYTYPE_PARAMETER, .parameter_type_guid = type};
    for (uint32_t r = 0; r < table->row_count; r++) {
        nmo_dataarray_cell_t *cell = nmo_arena_alloc(arena, sizeof(*cell), _Alignof(nmo_dataarray_cell_t));
        ASSERT_NOT_NULL(cell);
        *cell = (nmo_dataarray_cell_t){.parameter = {.ref = nmo_ref_from_id(parameter)}};
        table->rows[r] = (nmo_dataarray_row_t){.column_count = 1, .cells = cell};
    }
}

TEST(engine_copy, external_parameter_is_shared_until_a_deletion_splits_array_cells)
{
    delete_queue_allocator_t heap = {.system = nmo_allocator_default()};
    const nmo_allocator_t allocator = {.alloc = allocate_for_delete_test, .free = free_for_delete_test,
                                       .user_data = &heap};
    engine_fixture_t f;
    fixture_begin_document_with_allocator(&f, &allocator);
    f.script_id = fixture_add_script(&f, "Shortcuts", &f.script_in);
    ASSERT_TRUE(f.script_id != 0);
    fixture_begin_edit(&f);
    nmo_object_id_t other = fixture_create(&f, NMO_CID_GROUP, "Other Attribute Holder");
    nmo_object_id_t array = fixture_create(&f, NMO_CID_DATAARRAY, "Shortcuts");
    nmo_object_id_t parameter = fixture_create(&f, NMO_CID_PARAMETEROUT, "External Value");
    nmo_object_id_t normal = fixture_create(&f, NMO_CID_GROUP, "Normal Deletion");
    ASSERT_TRUE(other != 0 && array != 0 && parameter != 0 && normal != 0);
    nmo_parameterout_state_t *p = fixture_state(&f, parameter);
    p->base.type_guid = CKPGUID_INT;

    const nmo_manager_entry_create_options_t attribute = {.category = "Custom", .enabled = true,
        .has_flags = true, .attribute_type_guid = CKPGUID_INT, .has_compatible_class_id = true,
        .compatible_class_id = NMO_CID_BEOBJECT};
    uint32_t type;
    ASSERT_EQ(NMO_OK, nmo_object_edit_ensure_attribute_manager_entry(
        nmo_script_edit_document_edit(f.tx), "Shared Value", &attribute, &type));
    const nmo_object_id_t holders[] = {f.owner_id, other};
    for (size_t i = 0; i < sizeof(holders) / sizeof(holders[0]); i++) {
        nmo_group_state_t *group = fixture_state(&f, holders[i]);
        nmo_beobject_attribute_t *slot;
        ASSERT_EQ(NMO_OK, nmo_array_extend(&group->base.attributes, 1, (void **)&slot));
        *slot = (nmo_beobject_attribute_t){.type_id = type, .parameter = nmo_ref_from_id(parameter)};
    }

    bind_saved_parameter_cells(&f, array, parameter, CKPGUID_INT, 3);

    fixture_commit(&f, NULL);
    shortcut_delete_log_t log = {.array = array, .source = parameter};
    const nmo_engine_param_delete_hooks_t hooks = {.type = CKPGUID_INT, .delete_value = log_shortcut_delete,
        .check_references = log_shortcut_check, .user_data = &log};
    ASSERT_EQ(NMO_OK, nmo_engine_register_param_delete_hooks(f.engine, &hooks));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    int32_t value = 17;
    nmo_engine_cell_t cell = {.type = CKARRAYTYPE_PARAMETER, .data = &value, .size = sizeof(value)};
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, array, 1, 0, &cell));
    const void *bytes;
    size_t size;
    for (size_t i = 0; i < sizeof(holders) / sizeof(holders[0]); i++) {
        ASSERT_EQ(NMO_OK, nmo_engine_object_attribute_value(f.engine, holders[i], type, &bytes, &size, NULL));
        ASSERT_EQ(sizeof(value), size);
        ASSERT_EQ(17, *(const int32_t *)bytes);
    }
    nmo_object_id_t copy = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &other, 1, false, &copy));
    ASSERT_TRUE(copy != 0);
    const eng_attribute_t *copied = eng_attribute_find(f.engine, copy, type);
    ASSERT_NOT_NULL(copied);
    ASSERT_TRUE(copied->parameter != 0 && copied->parameter != parameter);
    const int32_t independent = 41;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, copied->parameter, &independent, sizeof(independent)));
    ASSERT_EQ(NMO_OK, nmo_engine_object_attribute_value(f.engine, copy, type, &bytes, &size, NULL));
    ASSERT_EQ(41, *(const int32_t *)bytes);
    ASSERT_EQ(NMO_OK, nmo_engine_object_attribute_value(f.engine, other, type, &bytes, &size, NULL));
    ASSERT_EQ(17, *(const int32_t *)bytes);

    nmo_object_id_t *arrays = NULL;
    size_t array_count = eng_objects_of_class(f.engine, NMO_CID_DATAARRAY, &arrays);
    nmo_free(f.engine->host_allocator, arrays);
    nmo_object_id_t array_copy = 1;
    heap.armed = true;
    nmo_status_t copy_status = nmo_engine_copy_objects(f.engine, &array, 1, false, &array_copy);
    heap.armed = false;
    ASSERT_EQ(NMO_ERR_NOMEM, copy_status);
    ASSERT_EQ(0u, array_copy);
    ASSERT_EQ(array_count, eng_objects_of_class(f.engine, NMO_CID_DATAARRAY, &arrays));
    nmo_free(f.engine->host_allocator, arrays);
    ASSERT_EQ(parameter, nmo_engine_array_cell_parameter(f.engine, array, 0, 0));
    ASSERT_EQ(0u, log.deleted_source);
    ASSERT_EQ(0u, log.checked_replacements);
    heap.failures = 0;

    ASSERT_EQ(NMO_OK, nmo_engine_array_remove_row(f.engine, array, 2));
    ASSERT_EQ(NMO_CID_PARAMETEROUT, nmo_engine_object_class(f.engine, parameter));
    /* After collecting the dependency set, each cell needs a record and value buffer. */
    for (unsigned allocation = 2; allocation < 6; allocation++) {
        heap.allocations_before_failure = allocation;
        heap.armed = true;
        bool removed = nmo_engine_object_remove_attribute(f.engine, f.owner_id, type);
        heap.armed = false;
        ASSERT_FALSE(removed);
        ASSERT_TRUE(nmo_engine_object_has_attribute(f.engine, f.owner_id, type));
        ASSERT_EQ(parameter, nmo_engine_array_cell_parameter(f.engine, array, 0, 0));
        ASSERT_EQ(parameter, nmo_engine_array_cell_parameter(f.engine, array, 1, 0));
        ASSERT_EQ(0u, log.deleted_source);
        ASSERT_EQ(0u, log.checked_replacements);
    }
    ASSERT_EQ(4u, heap.failures);
    ASSERT_TRUE(nmo_engine_object_remove_attribute(f.engine, f.owner_id, type));
    ASSERT_EQ(1u, log.deleted_source);
    ASSERT_TRUE(log.source_was_still_shared);
    ASSERT_EQ(2u, log.checked_replacements);
    ASSERT_EQ(0, nmo_engine_object_class(f.engine, parameter));
    ASSERT_TRUE(nmo_engine_object_has_attribute(f.engine, other, type));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_engine_object_attribute_value(f.engine, other, type, &bytes, NULL, NULL));
    nmo_object_id_t first_cell = nmo_engine_array_cell_parameter(f.engine, array, 0, 0);
    nmo_object_id_t second_cell = nmo_engine_array_cell_parameter(f.engine, array, 1, 0);
    ASSERT_TRUE(first_cell != 0 && second_cell != 0 && first_cell != second_cell);
    ASSERT_EQ(NMO_CID_PARAMETEROUT, nmo_engine_object_class(f.engine, first_cell));
    ASSERT_EQ(NMO_CID_PARAMETEROUT, nmo_engine_object_class(f.engine, second_cell));
    nmo_engine_cell_t found;
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, 0, 0, &found));
    ASSERT_EQ(17, *(const int32_t *)found.data);
    value = 31;
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, array, 0, 0, &cell));
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, 1, 0, &found));
    ASSERT_EQ(17, *(const int32_t *)found.data);
    log.temporary = first_cell;
    f.engine->dynamic.defer = true;
    ASSERT_EQ(NMO_OK, nmo_engine_array_remove_row(f.engine, array, 0));
    ASSERT_EQ(NMO_OK, eng_destroy_objects(f.engine, &normal, 1, NULL));
    f.engine->dynamic.defer = false;
    ASSERT_EQ(NMO_CID_PARAMETEROUT, nmo_engine_object_class(f.engine, first_cell));
    ASSERT_EQ(0u, log.deleted_temporary);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, log.checked_temporary);
    ASSERT_EQ(1u, log.deleted_temporary);
    ASSERT_EQ(0, nmo_engine_object_class(f.engine, first_cell));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_engine_param_value(f.engine, first_cell, &bytes, NULL, NULL));
    ASSERT_EQ(second_cell, nmo_engine_array_cell_parameter(f.engine, array, 0, 0));
    ASSERT_EQ(NMO_CID_PARAMETEROUT, nmo_engine_object_class(f.engine, second_cell));
    ASSERT_EQ(NMO_OK, eng_destroy_objects(f.engine, &array, 1, NULL));
    ASSERT_EQ(0, nmo_engine_object_class(f.engine, second_cell));
    fixture_end(&f);
}

typedef struct growing_shortcut_log {
    delete_queue_allocator_t *heap;
    nmo_engine_t *engine;
    nmo_object_id_t array;
    nmo_object_id_t source;
    int fail_after;
    bool during_delete;
    bool old_value_visible_on_failure;
    bool source_still_shared;
    nmo_status_t earlier_write_status;
    nmo_status_t write_status;
    char events[5];
    size_t event_count;
    unsigned checks_with_accepted_value;
} growing_shortcut_log_t;

static const char small_shortcut_value[] = "a";
static const char earlier_shortcut_value[] = "An earlier accepted value";
static const char grown_shortcut_value[] = "The last value produced by the callback";

static const char *shortcut_value_before_growth(int fail_after)
{
    return fail_after == 1 ? earlier_shortcut_value : small_shortcut_value;
}

static void grow_shortcut_source(growing_shortcut_log_t *log)
{
    log->source_still_shared =
        nmo_engine_array_cell_parameter(log->engine, log->array, 0, 0) == log->source &&
        nmo_engine_array_cell_parameter(log->engine, log->array, 1, 0) == log->source;
    const char *previous = shortcut_value_before_growth(log->fail_after);
    size_t previous_size = strlen(previous) + 1;
    if (log->fail_after == 1) {
        log->earlier_write_status = nmo_engine_set_param_value(log->engine, log->source,
                                                              previous, previous_size);
    }
    /* Retrying after only one reservation succeeded must need both buffers again. */
    int attempts = log->fail_after == 1 ? 2 : 1;
    log->old_value_visible_on_failure = true;
    for (int i = 0; i < attempts; i++) {
        if (log->fail_after >= 0) {
            log->heap->allocations_before_failure = (unsigned)log->fail_after;
            log->heap->armed = true;
        }
        log->write_status = nmo_engine_set_param_value(log->engine, log->source,
                                                        grown_shortcut_value, sizeof(grown_shortcut_value));
        log->heap->armed = false;
        if (log->fail_after >= 0) {
            nmo_engine_cell_t cell;
            log->old_value_visible_on_failure &= log->write_status == NMO_ERR_NOMEM &&
                nmo_engine_array_get_cell(log->engine, log->array, 0, 0, &cell) == NMO_OK &&
                cell.size == previous_size && memcmp(cell.data, previous, cell.size) == 0;
        }
    }
}

static int grow_shortcut_detach(nmo_engine_block_t *block, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_DETACH) {
        growing_shortcut_log_t *log = nmo_engine_block_user_data(block);
        if (log->event_count < sizeof(log->events)) log->events[log->event_count++] = 'D';
        if (!log->during_delete) grow_shortcut_source(log);
    }
    return NMO_ENGINE_BR_OK;
}

static void grow_shortcut_delete(const nmo_engine_t *engine, nmo_object_id_t parameter,
                                  void *data, size_t size, void *user)
{
    (void)engine;
    (void)data;
    (void)size;
    growing_shortcut_log_t *log = user;
    if (parameter != log->source) return;
    if (log->event_count < sizeof(log->events)) log->events[log->event_count++] = 'X';
    if (log->during_delete) grow_shortcut_source(log);
}

static void grow_shortcut_check(const nmo_engine_t *engine, nmo_object_id_t parameter,
                                 void *data, size_t size, void *user)
{
    growing_shortcut_log_t *log = user;
    if (parameter == 0 || nmo_engine_object_class(engine, log->source) != 0) return;
    for (int32_t row = 0; row < 2; row++) {
        if (parameter == nmo_engine_array_cell_parameter(engine, log->array, row, 0) &&
            log->event_count < sizeof(log->events)) {
            log->events[log->event_count++] = 'C';
            const char *expected = log->fail_after >= 0
                ? shortcut_value_before_growth(log->fail_after) : grown_shortcut_value;
            if (size == strlen(expected) + 1 && memcmp(data, expected, size) == 0) {
                log->checks_with_accepted_value++;
            }
        }
    }
}

TEST(engine_copy, deletion_callbacks_copy_a_grown_parameter_or_keep_the_last_successful_value)
{
    for (int during_delete = 0; during_delete < 2; during_delete++) {
        for (int fail_after = -1; fail_after < 2; fail_after++) {
            delete_queue_allocator_t heap = {.system = nmo_allocator_default()};
            const nmo_allocator_t allocator = {.alloc = allocate_for_delete_test, .free = free_for_delete_test,
                                               .user_data = &heap};
            engine_fixture_t f;
            fixture_begin_document_with_allocator(&f, &allocator);
            f.script_id = fixture_add_script(&f, "Growth", &f.script_in);
            ASSERT_TRUE(f.script_id != 0);
            fixture_begin_edit(&f);
            nmo_object_id_t block = fixture_block(&f, GUID_NOP, "Grow on deletion");
            nmo_object_id_t array = fixture_create(&f, NMO_CID_DATAARRAY, "Growth shortcuts");
            nmo_object_id_t source = 0;
            ASSERT_TRUE(block != 0 && array != 0);
            ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, block, NMO_SCRIPT_EDIT_PARAM_OUT,
                                                           CKPGUID_STRING, "Resizable", &source));
            bind_saved_parameter_cells(&f, array, source, CKPGUID_STRING, 2);
            fixture_commit_bare(&f, NULL);
            growing_shortcut_log_t log = {.heap = &heap, .engine = f.engine, .array = array, .source = source,
                                          .fail_after = fail_after, .during_delete = during_delete != 0};
            const nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Grow on deletion",
                .callback = grow_shortcut_detach, .user_data = &log};
            const nmo_engine_param_delete_hooks_t hooks = {.type = CKPGUID_STRING, .delete_value = grow_shortcut_delete,
                .check_references = grow_shortcut_check, .user_data = &log};
            ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
            ASSERT_EQ(NMO_OK, nmo_engine_register_param_delete_hooks(f.engine, &hooks));
            ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
            ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, source, small_shortcut_value,
                                                         sizeof(small_shortcut_value)));

            ASSERT_EQ(NMO_OK, eng_destroy_objects(f.engine, &block, 1, NULL));
            ASSERT_TRUE(log.source_still_shared);
            ASSERT_EQ(4u, log.event_count);
            ASSERT_EQ(0, memcmp("DXCC", log.events, 4));
            ASSERT_EQ(2u, log.checks_with_accepted_value);
            ASSERT_EQ(0, nmo_engine_object_class(f.engine, source));
            if (fail_after >= 0) {
                ASSERT_EQ(NMO_ERR_NOMEM, log.write_status);
                ASSERT_EQ((unsigned)fail_after + 1, heap.failures);
                ASSERT_TRUE(log.old_value_visible_on_failure);
            } else {
                ASSERT_EQ(NMO_OK, log.write_status);
            }
            if (fail_after == 1) ASSERT_EQ(NMO_OK, log.earlier_write_status);
            const char *expected = fail_after >= 0 ? shortcut_value_before_growth(fail_after) : grown_shortcut_value;
            size_t size = strlen(expected) + 1;
            for (int32_t row = 0; row < 2; row++) {
                nmo_engine_cell_t cell;
                ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, row, 0, &cell));
                ASSERT_EQ(size, cell.size);
                ASSERT_EQ(0, memcmp(expected, cell.data, size));
            }
            ASSERT_TRUE(nmo_engine_array_cell_parameter(f.engine, array, 0, 0) !=
                        nmo_engine_array_cell_parameter(f.engine, array, 1, 0));
            fixture_end(&f);
        }
    }
}

typedef struct parameter_copy_log {
    nmo_object_id_t source;
    unsigned copies;
    unsigned checks;
    char events[8];
} parameter_copy_log_t;

static void copy_parameter_value(const nmo_engine_t *engine,
                                 nmo_object_id_t destination,
                                 void *destination_value,
                                 size_t destination_size,
                                 nmo_object_id_t source,
                                 const void *source_value,
                                 size_t source_size,
                                 void *user)
{
    parameter_copy_log_t *log = user;
    ASSERT_TRUE(destination != source);
    ASSERT_TRUE(source != 0);
    ASSERT_EQ(NMO_CID_PARAMETEROUT, nmo_engine_object_class(engine, source));
    ASSERT_EQ(sizeof(int32_t), destination_size);
    ASSERT_EQ(sizeof(int32_t), source_size);
    *(int32_t *)destination_value = *(const int32_t *)source_value + 1;
    log->events[log->copies + log->checks] = 'K';
    log->copies++;
}

static void check_copied_parameter(const nmo_engine_t *engine,
                                   nmo_object_id_t parameter,
                                   void *value,
                                   size_t size,
                                   void *user)
{
    (void)engine;
    parameter_copy_log_t *log = user;
    if (parameter == 0 || parameter == log->source) return;
    ASSERT_EQ(sizeof(int32_t), size);
    ASSERT_EQ(42, *(const int32_t *)value);
    log->events[log->copies + log->checks] = 'C';
    log->checks++;
}

TEST(engine_copy, custom_parameter_copy_runs_for_output_writes_and_dataarray_separation)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    const nmo_guid_t guid = NMO_GUID(0x95c104f3, 0x158a8013);
    const nmo_type_descriptor_t type = {.guid = guid, .name = "Copied Value",
        .size = sizeof(int32_t), .alignment = _Alignof(int32_t),
        .category = NMO_TYPE_CATEGORY_SCALAR, .valid = true};
    nmo_type_registry_t *types = nmo_context_get_type_registry(f.ctx);
    ASSERT_EQ(NMO_OK, nmo_type_registry_begin_update(types));
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(types, &type));
    ASSERT_EQ(NMO_OK, nmo_type_registry_finalize(types));
    f.script_id = fixture_add_script(&f, "Copy callbacks", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t block = fixture_block(&f, GUID_NOP, "Copy source");
    nmo_object_id_t array = fixture_create(&f, NMO_CID_DATAARRAY, "Copy shortcuts");
    nmo_object_id_t source = 0, local = 0;
    ASSERT_TRUE(block != 0 && array != 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, block, NMO_SCRIPT_EDIT_PARAM_OUT,
                                                    guid, "Source", &source));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    guid, "Destination", &local));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, source, local));
    bind_saved_parameter_cells(&f, array, source, guid, 2);
    fixture_commit_bare(&f, NULL);
    parameter_copy_log_t log = {.source = source};
    const nmo_engine_param_delete_hooks_t hooks = {.type = guid,
        .copy_value = copy_parameter_value, .check_references = check_copied_parameter,
        .user_data = &log};
    ASSERT_EQ(NMO_OK, nmo_engine_register_param_delete_hooks(f.engine, &hooks));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    const int32_t value = 41;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, source, &value, sizeof(value)));
    int32_t copied = 0;
    read_value(&f, local, &copied, sizeof(copied));
    ASSERT_EQ(42, copied);
    ASSERT_EQ(1u, log.copies);

    ASSERT_EQ(NMO_OK, eng_destroy_objects(f.engine, &block, 1, NULL));
    ASSERT_EQ(3u, log.copies);
    ASSERT_EQ(3u, log.checks);
    ASSERT_EQ(0, memcmp("KKKCCC", log.events, 6));
    for (int32_t row = 0; row < 2; row++) {
        nmo_engine_cell_t cell;
        ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, row, 0, &cell));
        ASSERT_EQ(sizeof(int32_t), cell.size);
        ASSERT_EQ(42, *(const int32_t *)cell.data);
    }

    nmo_object_id_t array_copy = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &array, 1, false, &array_copy));
    ASSERT_TRUE(array_copy != 0 && array_copy != array);
    ASSERT_EQ(5u, log.copies);
    ASSERT_EQ(0, memcmp("KKKCCCKK", log.events, 8));
    for (int32_t row = 0; row < 2; row++) {
        nmo_engine_cell_t cell;
        ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array_copy, row, 0, &cell));
        ASSERT_EQ(sizeof(int32_t), cell.size);
        ASSERT_EQ(43, *(const int32_t *)cell.data);
    }
    fixture_end(&f);
}

TEST(engine_copy, compatible_parameter_copy_uses_destination_hook)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    const nmo_type_descriptor_t base = {
        .guid = NMO_GUID(0xf85aa394, 0x521bd83f), .name = "Base Copy Value",
        .size = sizeof(int32_t), .alignment = _Alignof(int32_t),
        .category = NMO_TYPE_CATEGORY_SCALAR, .valid = true,
    };
    nmo_type_descriptor_t derived = base;
    derived.guid = NMO_GUID(0x9d2227cf, 0x8fbed064);
    derived.name = "Derived Copy Value";
    derived.base_type = base.guid;
    nmo_type_registry_t *types = nmo_context_get_type_registry(f.ctx);
    ASSERT_EQ(NMO_OK, nmo_type_registry_begin_update(types));
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(types, &base));
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(types, &derived));
    ASSERT_EQ(NMO_OK, nmo_type_registry_finalize(types));

    f.script_id = fixture_add_script(&f, "Compatible copy", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t block = fixture_block(&f, GUID_NOP, "Copy source");
    nmo_object_id_t source = 0, destination = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, block, NMO_SCRIPT_EDIT_PARAM_OUT,
                                                    derived.guid, "Source", &source));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    base.guid, "Destination", &destination));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, source, destination));
    fixture_commit_bare(&f, NULL);
    parameter_copy_log_t base_log = {0}, derived_log = {0};
    const nmo_engine_param_delete_hooks_t base_hooks = {
        .type = base.guid, .copy_value = copy_parameter_value, .user_data = &base_log,
    };
    const nmo_engine_param_delete_hooks_t derived_hooks = {
        .type = derived.guid, .copy_value = copy_parameter_value, .user_data = &derived_log,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_param_delete_hooks(f.engine, &base_hooks));
    ASSERT_EQ(NMO_OK, nmo_engine_register_param_delete_hooks(f.engine, &derived_hooks));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    const int32_t value = 41;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, source, &value, sizeof(value)));
    int32_t copied = 0;
    read_value(&f, destination, &copied, sizeof(copied));
    ASSERT_EQ(42, copied);
    ASSERT_EQ(1u, base_log.copies);
    ASSERT_EQ(0u, derived_log.copies);
    fixture_end(&f);
}

typedef struct projected_hook_log {
    nmo_object_id_t parameters[4];
    nmo_object_id_t array;
    nmo_object_id_t attribute_owner;
    nmo_object_id_t mixed_target;
    int32_t attribute_type;
    unsigned checked[4], deleted[4];
    bool observed_deferred;
    bool mixed_delete_observed_check;
} projected_hook_log_t;

typedef struct collected_delete_log {
    nmo_object_id_t first;
    nmo_object_id_t second;
    unsigned calls;
    unsigned detaches;
    bool whole_batch_live;
} collected_delete_log_t;

static void log_collected_delete(const nmo_engine_t *engine, nmo_object_id_t parameter,
                                  void *bytes, size_t size, void *user)
{
    (void)parameter;
    (void)bytes;
    (void)size;
    collected_delete_log_t *log = user;
    log->calls++;
    log->whole_batch_live &= log->detaches == 1 && nmo_engine_object_class(engine, log->first) != 0 &&
                             nmo_engine_object_class(engine, log->second) != 0;
}

static int log_collected_detach(nmo_engine_block_t *block, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_DETACH) {
        collected_delete_log_t *log = nmo_engine_block_user_data(block);
        log->detaches++;
        log->whole_batch_live &= log->calls == 0;
    }
    return NMO_ENGINE_BR_OK;
}

TEST(engine_copy, dependency_allocation_failure_leaves_the_entire_deletion_batch_live)
{
    delete_queue_allocator_t heap = {.system = nmo_allocator_default()};
    const nmo_allocator_t allocator = {.alloc = allocate_for_delete_test, .free = free_for_delete_test,
                                       .user_data = &heap};
    engine_fixture_t f;
    fixture_begin_document_with_allocator(&f, &allocator);
    f.script_id = fixture_add_script(&f, "Collect", &f.script_in);
    ASSERT_TRUE(f.script_id != 0);
    fixture_begin_edit(&f);
    collected_delete_log_t log = {.whole_batch_live = true};
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                   CKPGUID_INT, "First", &log.first));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                   CKPGUID_INT, "Second", &log.second));
    nmo_object_id_t ids[35] = {fixture_block(&f, GUID_NOP, "Collect Observer"), log.first, log.second};
    ASSERT_TRUE(ids[0] != 0);
    for (size_t i = 3; i < sizeof(ids) / sizeof(ids[0]); i++) {
        ids[i] = fixture_create(&f, NMO_CID_GROUP, "Extra Root");
        ASSERT_TRUE(ids[i] != 0);
    }
    fixture_commit(&f, NULL);
    const nmo_engine_param_delete_hooks_t hooks = {
        .type = CKPGUID_INT, .delete_value = log_collected_delete, .user_data = &log};
    ASSERT_EQ(NMO_OK, nmo_engine_register_param_delete_hooks(f.engine, &hooks));
    const nmo_engine_block_desc_t block = {.guid = GUID_NOP, .name = "Collect Observer",
        .callback = log_collected_detach, .user_data = &log};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &block));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    const int32_t count = (int32_t)(sizeof(ids) / sizeof(ids[0]));
    for (unsigned allocation = 0; allocation < 5; allocation++) {
        heap.allocations_before_failure = allocation;
        heap.armed = true;
        nmo_status_t status = eng_destroy_objects(f.engine, ids, count, NULL);
        heap.armed = false;
        ASSERT_EQ(NMO_ERR_NOMEM, status);
        ASSERT_EQ(0u, log.calls);
        ASSERT_EQ(0u, log.detaches);
        ASSERT_EQ(NMO_CID_BEHAVIOR, nmo_engine_object_class(f.engine, ids[0]));
        ASSERT_EQ(NMO_CID_PARAMETERLOCAL, nmo_engine_object_class(f.engine, log.first));
        ASSERT_EQ(NMO_CID_PARAMETERLOCAL, nmo_engine_object_class(f.engine, log.second));
    }
    ASSERT_EQ(5u, heap.failures);
    f.engine->dynamic.defer = true;
    ASSERT_EQ(NMO_OK, eng_destroy_objects(f.engine, ids, count, NULL));
    f.engine->dynamic.defer = false;
    /* A deferred batch's collection fails as an immediate one does, and the batch stays */
    for (unsigned allocation = 0; allocation < 5; allocation++) {
        heap.allocations_before_failure = allocation;
        heap.armed = true;
        nmo_status_t step = nmo_engine_step(f.engine, 16);
        heap.armed = false;
        ASSERT_EQ(NMO_ERR_NOMEM, step);
        ASSERT_EQ(0u, log.calls);
        ASSERT_EQ(0u, log.detaches);
        ASSERT_EQ(NMO_CID_PARAMETERLOCAL, nmo_engine_object_class(f.engine, log.first));
        ASSERT_EQ(NMO_CID_PARAMETERLOCAL, nmo_engine_object_class(f.engine, log.second));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16)); /* The original batch is still pending. */
    ASSERT_EQ(2u, log.calls);
    ASSERT_EQ(1u, log.detaches);
    ASSERT_TRUE(log.whole_batch_live);
    ASSERT_EQ(0, nmo_engine_object_class(f.engine, log.first));
    ASSERT_EQ(0, nmo_engine_object_class(f.engine, log.second));
    fixture_end(&f);
}

typedef struct failing_row_delete {
    delete_queue_allocator_t *allocator;
    nmo_object_id_t array;
    nmo_object_id_t target;
    nmo_status_t result;
    unsigned callbacks;
    unsigned callbacks_inside;
    bool inject_failure;
} failing_row_delete_t;

static int remove_row_with_failed_queue(nmo_engine_block_t *block)
{
    failing_row_delete_t *log = nmo_engine_block_user_data(block);
    log->allocator->armed = log->inject_failure;
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    if (log->target != 0) {
        eng_dependencies_t dependencies;
        eng_default_copy_dependencies(&dependencies);
        log->result = eng_destroy_objects(engine, &log->target, 1, &dependencies);
    } else {
        log->result = nmo_engine_array_remove_row(engine, log->array, 0);
    }
    log->allocator->armed = false;
    log->callbacks_inside = log->callbacks;
    nmo_engine_block_activate_input(block, 0, false);
    return NMO_ENGINE_BR_OK;
}

static void log_failed_row_callback(const nmo_engine_t *engine, nmo_object_id_t id,
                                    void *data, size_t size, void *user)
{
    (void)engine; (void)id; (void)data; (void)size;
    failing_row_delete_t *log = user;
    log->callbacks++;
}

TEST(engine_copy, a_failed_retirement_reservation_keeps_the_cell_for_a_later_frame)
{
    delete_queue_allocator_t heap = {.system = nmo_allocator_default()};
    const nmo_allocator_t allocator = {.alloc = allocate_for_delete_test, .free = free_for_delete_test,
                                       .user_data = &heap};
    engine_fixture_t f;
    fixture_begin_document_with_allocator(&f, &allocator);
    f.script_id = fixture_add_script(&f, "Retry", &f.script_in);
    ASSERT_TRUE(f.script_id != 0);
    failing_row_delete_t log = {.allocator = &heap, .inject_failure = true,
        .array = fixture_create(&f, NMO_CID_DATAARRAY, "Retry Array")};
    nmo_object_id_t victim = fixture_create(&f, NMO_CID_GROUP, "Retry Object");
    ASSERT_TRUE(log.array != 0 && victim != 0);
    fixture_begin_edit(&f);
    nmo_object_id_t remove = fixture_block(&f, GUID_NOP, "Remove Row");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, remove, 0), 0);
    fixture_commit(&f, NULL);
    const nmo_engine_param_delete_hooks_t hooks = {
        .type = CKPGUID_INT, .delete_value = log_failed_row_callback, .user_data = &log};
    const nmo_engine_block_desc_t block = {.guid = GUID_NOP, .name = "Remove Row",
        .function = remove_row_with_failed_queue, .user_data = &log};
    ASSERT_EQ(NMO_OK, nmo_engine_register_param_delete_hooks(f.engine, &hooks));
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &block));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(f.engine, log.array, -1, CKARRAYTYPE_PARAMETER, CKPGUID_INT));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, log.array, -1, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(NMO_ERR_NOMEM, log.result);
    ASSERT_EQ(1u, heap.failures);
    ASSERT_EQ(0u, log.callbacks);
    ASSERT_EQ(1, nmo_engine_array_row_count(f.engine, log.array));

    log.inject_failure = false;
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(NMO_OK, log.result);
    ASSERT_EQ(0u, log.callbacks_inside);
    ASSERT_EQ(1u, log.callbacks);
    ASSERT_EQ(0, nmo_engine_array_row_count(f.engine, log.array));

    log.target = victim;
    log.inject_failure = true;
    for (unsigned allocation = 0; allocation < 2; allocation++) {
        heap.allocations_before_failure = allocation;
        ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_EQ(NMO_ERR_NOMEM, log.result);
        ASSERT_EQ(NMO_CID_GROUP, nmo_engine_object_class(f.engine, victim));
    }
    ASSERT_EQ(3u, heap.failures);
    log.inject_failure = false;
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(NMO_OK, log.result);
    ASSERT_EQ(0, nmo_engine_object_class(f.engine, victim));
    fixture_end(&f);
    ASSERT_EQ(1u, log.callbacks);
}

static void check_projected_value(const nmo_engine_t *engine, nmo_object_id_t id,
                                    void *data, size_t size, void *user_data)
{
    projected_hook_log_t *log = user_data;
    if (size != sizeof(projected_value_t)) return;
    projected_value_t *value = data;
    if (value->tag < 4 && id == log->parameters[value->tag]) log->checked[value->tag]++;
    if (nmo_engine_object_class(engine, value->target) == 0) value->target = 0;
}

static void delete_projected_value(const nmo_engine_t *engine, nmo_object_id_t id,
                                     void *data, size_t size, void *user_data)
{
    (void)engine;
    projected_hook_log_t *log = user_data;
    if (size != sizeof(projected_value_t)) return;
    const projected_value_t *value = data;
    if (value->tag < 4 && id == log->parameters[value->tag]) log->deleted[value->tag]++;
    if (value->tag == 3 && log->mixed_target != 0) {
        log->mixed_delete_observed_check = log->checked[3] == 1 && value->target == 0;
    }
}

static int remove_projected_parameter(nmo_engine_block_t *block)
{
    projected_hook_log_t *log = nmo_engine_block_user_data(block);
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    if (log->attribute_owner != 0) {
        bool removed = nmo_engine_object_remove_attribute(engine, log->attribute_owner, log->attribute_type);
        log->observed_deferred = removed && log->deleted[1] == 1 && log->checked[2] == 2;
    } else {
        unsigned before = log->deleted[3];
        nmo_status_t status = nmo_engine_array_remove_row(engine, log->array, 1);
        if (log->mixed_target != 0) nmo_engine_destroy_object(engine, log->mixed_target);
        log->observed_deferred = status == NMO_OK && log->deleted[3] == before;
    }
    nmo_engine_block_activate_input(block, 0, false);
    return NMO_ENGINE_BR_OK;
}

TEST(engine_copy, checks_and_retires_projected_attribute_and_dataarray_parameters)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const nmo_guid_t guid = NMO_GUID(0x27c71688, 0x385a19b6);
    const nmo_type_descriptor_t type = {.guid = guid, .name = "Plugin Tagged Reference",
        .size = sizeof(projected_value_t), .alignment = _Alignof(projected_value_t),
        .category = NMO_TYPE_CATEGORY_SCALAR, .valid = true};
    nmo_type_registry_t *types = nmo_context_get_type_registry(f.ctx);
    ASSERT_EQ(NMO_OK, nmo_type_registry_begin_update(types));
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(types, &type));
    ASSERT_EQ(NMO_OK, nmo_type_registry_finalize(types));
    nmo_object_id_t target = fixture_create(&f, NMO_CID_GROUP, "Referred Group");
    nmo_object_id_t mixed_target = fixture_create(&f, NMO_CID_GROUP, "Deferred Referred Group");
    projected_hook_log_t log = {.array = fixture_create(&f, NMO_CID_DATAARRAY, "Parameter Cells")};
    ASSERT_TRUE(target != 0 && mixed_target != 0 && log.array != 0);
    const nmo_manager_entry_create_options_t options = {.category = "Custom", .enabled = true,
        .has_flags = true, .attribute_type_guid = guid, .has_compatible_class_id = true,
        .compatible_class_id = NMO_CID_BEOBJECT};
    uint32_t attribute = 0;
    ASSERT_EQ(NMO_OK, nmo_object_edit_ensure_attribute_manager_entry(
        nmo_script_edit_document_edit(f.tx), "Referenced Object", &options, &attribute));

    nmo_object_id_t remover = fixture_block(&f, GUID_NOP, "Remove Last Row");
    ASSERT_TRUE(remover != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, remover, 0), 0);
    fixture_commit(&f, NULL);
    const nmo_engine_param_delete_hooks_t hooks = {.type = guid, .delete_value = delete_projected_value,
        .check_references = check_projected_value, .user_data = &log};
    const nmo_engine_block_desc_t block = {.guid = GUID_NOP, .name = "Remove Last Row",
        .function = remove_projected_parameter, .user_data = &log};
    ASSERT_EQ(NMO_OK, nmo_engine_register_param_delete_hooks(f.engine, &hooks));
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &block));
    ASSERT_TRUE(nmo_engine_object_set_attribute(f.engine, f.owner_id, (int32_t)attribute));
    eng_attribute_t *attr = eng_attribute_find(f.engine, f.owner_id, (int32_t)attribute);
    ASSERT_NOT_NULL(attr);
    const projected_value_t saved = {target, 1};
    ASSERT_EQ(NMO_OK, eng_param_write(f.engine, &attr->value, &saved, sizeof(saved)));

    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(f.engine, log.array, -1, CKARRAYTYPE_PARAMETER, guid));
    for (int32_t row = 0; row < 2; row++) {
        ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, log.array, -1, NULL));
        const projected_value_t value = {target, (uint32_t)row + 2u};
        log.parameters[value.tag] = nmo_engine_array_cell_parameter(f.engine, log.array, row, 0);
        ASSERT_TRUE(log.parameters[value.tag] != 0);
        const nmo_engine_cell_t cell = {.type = CKARRAYTYPE_PARAMETER, .data = &value, .size = sizeof(value)};
        ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, log.array, row, 0, &cell));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_TRUE(log.observed_deferred);
    ASSERT_EQ(1u, log.deleted[3]);
    ASSERT_EQ(0u, log.checked[1]);
    ASSERT_EQ(0u, log.checked[2]);

    nmo_engine_destroy_object(f.engine, target);
    ASSERT_EQ(1u, log.checked[1]);
    ASSERT_EQ(1u, log.checked[2]);
    const void *data = NULL;
    size_t size = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_object_attribute_value(f.engine, f.owner_id, (int32_t)attribute, &data, &size, NULL));
    ASSERT_EQ(sizeof(projected_value_t), size);
    ASSERT_EQ(0u, ((const projected_value_t *)data)->target);
    nmo_engine_cell_t cell;
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, log.array, 0, 0, &cell));
    ASSERT_EQ(0u, ((const projected_value_t *)cell.data)->target);

    ASSERT_TRUE(nmo_engine_object_remove_attribute(f.engine, f.owner_id, (int32_t)attribute));
    ASSERT_EQ(1u, log.checked[1]);
    ASSERT_EQ(2u, log.checked[2]);
    ASSERT_EQ(1u, log.deleted[1]);

    ASSERT_TRUE(nmo_engine_object_set_attribute(f.engine, f.owner_id, (int32_t)attribute));
    attr = eng_attribute_find(f.engine, f.owner_id, (int32_t)attribute);
    ASSERT_NOT_NULL(attr);
    ASSERT_EQ(NMO_OK, eng_param_write(f.engine, &attr->value, &saved, sizeof(saved)));
    log.attribute_owner = f.owner_id;
    log.attribute_type = (int32_t)attribute;
    log.observed_deferred = false;
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_TRUE(log.observed_deferred);
    ASSERT_EQ(2u, log.deleted[1]);
    ASSERT_EQ(3u, log.checked[2]);

    log.attribute_owner = 0;
    log.mixed_target = mixed_target;
    log.observed_deferred = false;
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, log.array, -1, NULL));
    const projected_value_t temporary = {mixed_target, 3};
    log.parameters[temporary.tag] = nmo_engine_array_cell_parameter(f.engine, log.array, 1, 0);
    ASSERT_TRUE(log.parameters[temporary.tag] != 0);
    const nmo_engine_cell_t pending = {.type = CKARRAYTYPE_PARAMETER, .data = &temporary, .size = sizeof(temporary)};
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, log.array, 1, 0, &pending));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_TRUE(log.observed_deferred);
    ASSERT_TRUE(log.mixed_delete_observed_check);
    ASSERT_EQ(1u, log.checked[3]);
    ASSERT_EQ(2u, log.deleted[3]);

    ASSERT_EQ(NMO_OK, nmo_engine_array_remove_column(f.engine, log.array, 0));
    ASSERT_EQ(1u, log.deleted[2]);
    fixture_end(&f);
    ASSERT_EQ(2u, log.deleted[1]);
    ASSERT_EQ(1u, log.deleted[2]);
    ASSERT_EQ(2u, log.deleted[3]);
}

#ifdef NMO_TEST_PARAM_PLUGIN
static nmo_status_t unload_test_parameter_plugin(void *registry)
{
    return nmo_extension_registry_unload_by_guid(registry, TEST_PARAM_PLUGIN_GUID);
}

static const nmo_guid_t child_plugin = NMO_GUID_INIT(0x95c104f3, 0x78ab2903);
static const nmo_guid_t child_type = NMO_GUID_INIT(0x95c104f3, 0x78ab2904);
static const nmo_guid_t grandchild_type = NMO_GUID_INIT(0x95c104f3, 0x78ab2905);

static nmo_status_t register_derived_plugin_types(const nmo_extension_host_t *host, void *user)
{
    const nmo_extension_type_desc_t types[] = {
        {.guid = child_type, .parent_guid = TEST_PARAM_TYPE_GUID, .name = "Plugin Child",
         .size = sizeof(uint32_t), .category = NMO_TYPE_CATEGORY_SCALAR},
        {.guid = grandchild_type, .parent_guid = child_type, .name = "Plugin Grandchild",
         .size = sizeof(uint32_t), .category = NMO_TYPE_CATEGORY_SCALAR},
    };
    return host->register_types(user, child_plugin, types, sizeof(types) / sizeof(types[0]));
}

TEST(engine_copy, unloading_a_base_plugin_retires_other_plugins_derived_parameters)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_extension_registry_t *registry = nmo_context_get_extension_registry(f.ctx);
    ASSERT_EQ(NMO_OK, nmo_extension_registry_load_library(registry, NMO_TEST_PARAM_PLUGIN, NULL));
    const nmo_extension_plugin_t plugin = {.abi_version = NMO_EXTENSION_ABI_VERSION,
        .struct_size = sizeof(plugin), .guid = child_plugin, .category = NMO_PLUGIN_CUSTOM_DLL,
        .name = "Derived Type Provider", .init = register_derived_plugin_types};
    ASSERT_EQ(NMO_OK, nmo_extension_registry_register_static(registry, &plugin, 1));
    nmo_object_id_t param;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                   grandchild_type, "Derived", &param));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    const uint32_t value = 93;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, param, &value, sizeof(value)));

    ASSERT_EQ(NMO_OK, unload_test_parameter_plugin(registry));
    ASSERT_NOT_NULL(nmo_extension_registry_find(registry, child_plugin));
    nmo_type_registry_t *types = nmo_context_get_type_registry(f.ctx);
    ASSERT_NULL(nmo_type_registry_find_by_guid(types, child_type));
    ASSERT_NULL(nmo_type_registry_find_by_guid(types, grandchild_type));
    const void *bytes;
    size_t size;
    nmo_guid_t guid;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, param, &bytes, &size, &guid));
    ASSERT_TRUE(nmo_guid_is_null(guid));
    ASSERT_EQ(sizeof(value), size);
    ASSERT_EQ(value, *(const uint32_t *)bytes);

    /* A new registration with the old GUID belongs to its new provider. */
    const nmo_type_descriptor_t replacement = {.guid = child_type, .name = "Replacement",
        .size = sizeof(uint32_t), .category = NMO_TYPE_CATEGORY_SCALAR};
    ASSERT_EQ(NMO_OK, nmo_type_registry_begin_update(types));
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(types, &replacement));
    ASSERT_EQ(NMO_OK, nmo_type_registry_finalize(types));
    ASSERT_EQ(NMO_OK, nmo_extension_registry_unload_by_guid(registry, child_plugin));
    ASSERT_NOT_NULL(nmo_type_registry_find_by_guid(types, child_type));
    fixture_end(&f);
}

TEST(engine_copy, unloading_a_parameter_plugin_retires_live_type_callbacks)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_extension_registry_t *registry = nmo_context_get_extension_registry(f.ctx);
    ASSERT_EQ(NMO_OK, nmo_extension_registry_load_library(registry, NMO_TEST_PARAM_PLUGIN, NULL));

    test_param_plugin_probe_t log = {.try_unload = unload_test_parameter_plugin,
                                    .registry = registry};
    nmo_engine_param_delete_hooks_t hooks;
    nmo_shared_library_t *plugin;
    ASSERT_EQ(NMO_OK, nmo_shared_library_open(NULL, NMO_TEST_PARAM_PLUGIN, &plugin));
    void *symbol;
    ASSERT_EQ(NMO_OK, nmo_shared_library_get_symbol(plugin, TEST_PARAM_HOOKS_SYMBOL, &symbol));
    test_param_hooks_fn initialize_hooks;
    memcpy(&initialize_hooks, &symbol, sizeof(initialize_hooks));
    initialize_hooks(&log, &hooks);
    nmo_shared_library_close(plugin);

    nmo_object_id_t first = fixture_create(&f, NMO_CID_GROUP, "Before Unload");
    nmo_object_id_t second = fixture_create(&f, NMO_CID_GROUP, "After Unload");
    nmo_object_id_t third = fixture_create(&f, NMO_CID_GROUP, "After Reload");
    nmo_object_id_t array = fixture_create(&f, NMO_CID_DATAARRAY, "Plugin Cells");
    nmo_object_id_t retired, kept, source, copied;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                   TEST_PARAM_TYPE_GUID, "Retired", &retired));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                   TEST_PARAM_TYPE_GUID, "Kept", &kept));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_OUT,
                                                   TEST_PARAM_TYPE_GUID, "Copy Source", &source));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                   TEST_PARAM_TYPE_GUID, "Copy Destination", &copied));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, source, copied));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_register_param_delete_hooks(f.engine, &hooks));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    uint32_t value = 0x11223344;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, kept, &value, sizeof(value)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, source, &value, sizeof(value)));
    ASSERT_EQ(1u, log.copies);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, log.attempted_copy_unload);
    uint32_t copied_value = 0;
    read_value(&f, copied, &copied_value, sizeof(copied_value));
    ASSERT_EQ(value, copied_value);
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(f.engine, array, -1, CKARRAYTYPE_PARAMETER,
                                                     TEST_PARAM_TYPE_GUID));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, array, -1, NULL));
    const nmo_engine_cell_t cell = {.type = CKARRAYTYPE_PARAMETER, .data = &value, .size = sizeof(value)};
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, array, 0, 0, &cell));

    eng_destroy_objects(f.engine, &first, 1, NULL);
    ASSERT_EQ(5u, log.checks);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, log.attempted_unload);
    ASSERT_EQ(0u, log.shutdowns);

    ASSERT_EQ(NMO_OK, unload_test_parameter_plugin(registry));
    ASSERT_EQ(1u, log.shutdowns);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, log.attempted_shutdown_unload);
    ASSERT_EQ(0u, log.deletes);
    nmo_guid_t guid;
    const void *data;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, kept, &data, NULL, &guid));
    ASSERT_TRUE(nmo_guid_equals(NMO_GUID_NULL, guid));
    uint32_t preserved;
    read_value(&f, kept, &preserved, sizeof(preserved));
    ASSERT_EQ(value, preserved);

    nmo_engine_cell_t preserved_cell;
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, 0, 0, &preserved_cell));
    ASSERT_TRUE(nmo_guid_is_null(preserved_cell.parameter_type));
    ASSERT_EQ(value, *(const uint32_t *)preserved_cell.data);

    const nmo_object_id_t after_unload[] = {second, retired};
    eng_destroy_objects(f.engine, after_unload, 2, NULL);
    ASSERT_EQ(NMO_OK, nmo_extension_registry_load_library(registry, NMO_TEST_PARAM_PLUGIN, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, 0, 0, &preserved_cell));
    ASSERT_TRUE(nmo_guid_is_null(preserved_cell.parameter_type));
    eng_destroy_objects(f.engine, &third, 1, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_array_remove_column(f.engine, array, 0));
    fixture_end(&f);
    ASSERT_EQ(5u, log.checks);
    ASSERT_EQ(0u, log.deletes);
}
#endif

/* The engine runs on its own copy of the document: what blocks write to a
 * mesh never reaches the document the host gave it. */
TEST(engine_copy, mesh_edits_leave_the_host_document_unchanged)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t mesh = fixture_create(&f, NMO_CID_MESH, "Mesh");
    nmo_mesh_state_t *state = fixture_state(&f, mesh);
    ASSERT_NOT_NULL(state);
    nmo_arena_t *arena = nmo_document_internal_arena(f.document);
    state->vertex_count = 1;
    state->vertices = nmo_arena_alloc(arena, sizeof(*state->vertices), _Alignof(nmo_vertex_t));
    state->vertex_colors = nmo_arena_alloc(arena, sizeof(uint32_t), 4);
    state->vertex_specular = nmo_arena_alloc(arena, sizeof(uint32_t), 4);
    ASSERT_TRUE(state->vertices != NULL && state->vertex_colors != NULL && state->vertex_specular != NULL);
    memset(state->vertices, 0, sizeof(*state->vertices));
    state->vertices[0].position = (nmo_vector_t){123, 234, 345};
    state->vertex_colors[0] = 0xffffffffu;
    state->vertex_specular[0] = 0;
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);

    /* CKMesh::SetVertexCount rewrites the mesh's own state */
    ASSERT_TRUE(nmo_engine_mesh_set_vertex_count(f.engine, mesh, 3));
    const nmo_mesh_state_t *live = fixture_engine_state(&f, mesh);
    ASSERT_NOT_NULL(live);
    ASSERT_EQ(3u, live->vertex_count);
    ASSERT_EQ(3, nmo_engine_mesh_vertex_count(f.engine, mesh));
    ASSERT_EQ(1u, state->vertex_count);
    ASSERT_FLOAT_EQ(123, state->vertices[0].position.x, 0);
    ASSERT_FLOAT_EQ(345, state->vertices[0].position.z, 0);
    fixture_end(&f);
}

TEST(engine_copy, dependency_buckets_preserve_result_mapping_after_growth)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t originals[13], copies[13];
    for (int i = 12; i >= 0; --i) {
        originals[i] = fixture_create(&f, NMO_CID_MATERIAL, "Material");
    }
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, originals, 13, false, copies));
    /* Thirteen dependencies grow the 16-bucket table. All of their source
       registrations fit in the new mask, in reverse request order. */
    for (int i = 1; i < 13; ++i) {
        ASSERT_EQ(eng_world_registration(f.engine->world, copies[i]) + 1,
                  eng_world_registration(f.engine->world, copies[i - 1]));
    }
    fixture_end(&f);
}

TEST(engine_copy, dynamic_registrations_reuse_slots_without_reusing_world_ids)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    nmo_object_id_t a = eng_create_runtime_object(f.engine, NMO_CID_MATERIAL, "A");
    nmo_object_id_t b = eng_create_runtime_object(f.engine, NMO_CID_MATERIAL, "B");
    uint32_t first = eng_world_registration(f.engine->world, a);
    uint32_t second = eng_world_registration(f.engine->world, b);
    ASSERT_TRUE(first && second && first != second);
    eng_mark_dynamic(f.engine, a);
    eng_mark_dynamic(f.engine, b);
    ASSERT_TRUE(eng_discard_object(f.engine, a));
    ASSERT_TRUE(eng_discard_object(f.engine, b));
    nmo_object_id_t c = eng_create_runtime_object(f.engine, NMO_CID_MATERIAL, "C");
    nmo_object_id_t d = eng_create_runtime_object(f.engine, NMO_CID_MATERIAL, "D");
    ASSERT_EQ(second, eng_world_registration(f.engine->world, c));
    ASSERT_EQ(first, eng_world_registration(f.engine->world, d));
    ASSERT_EQ(0u, eng_world_registration(f.engine->world, a));
    ASSERT_EQ(0u, eng_world_registration(f.engine->world, b));
    fixture_end(&f);
}

TEST(engine_copy, activation_buckets_grow_and_survive_the_next_frame)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t owners[6];
    for (int i = 0; i < 6; ++i) owners[i] = fixture_create(&f, NMO_CID_3DENTITY, "Actor");
    for (int i = 0; i < 6; ++i) {
        nmo_object_id_t input = 0;
        f.owner_id = owners[i];
        ASSERT_TRUE(fixture_add_script(&f, "Idle", &input) != 0);
    }
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    for (int i = 5; i >= 0; --i) eng_object_next_frame(f.engine, owners[i], 1);
    ASSERT_EQ(NMO_OK, eng_manager_execute(f.engine));
    ASSERT_EQ(16u, f.engine->activity_capacity);
    ASSERT_EQ(6u, f.engine->listed.count);
    /* The short priority sort moves the first of six equal entries to the end. */
    for (int i = 0; i < 6; ++i) {
        ASSERT_EQ(owners[(i + 1) % 6], NMO_ARRAY_DATA(eng_listed_t, &f.engine->listed)[i].id);
    }
    ASSERT_EQ(NMO_OK, eng_manager_execute(f.engine));
    ASSERT_EQ(0u, f.engine->listed.count);
    ASSERT_EQ(16u, f.engine->activity_capacity);
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_copy, dependency_buckets_preserve_result_mapping_after_growth);
REGISTER_TEST(engine_copy, dynamic_registrations_reuse_slots_without_reusing_world_ids);
REGISTER_TEST(engine_copy, activation_buckets_grow_and_survive_the_next_frame);
REGISTER_TEST(engine_copy, custom_parameter_copy_runs_for_output_writes_and_dataarray_separation);
REGISTER_TEST(engine_copy, compatible_parameter_copy_uses_destination_hook);
REGISTER_TEST(engine_copy, deletion_callbacks_copy_a_grown_parameter_or_keep_the_last_successful_value);
REGISTER_TEST(engine_copy, dependency_allocation_failure_leaves_the_entire_deletion_batch_live);
REGISTER_TEST(engine_copy, a_failed_retirement_reservation_keeps_the_cell_for_a_later_frame);
REGISTER_TEST(engine_copy, external_parameter_is_shared_until_a_deletion_splits_array_cells);
#ifdef NMO_TEST_PARAM_PLUGIN
REGISTER_TEST(engine_copy, unloading_a_base_plugin_retires_other_plugins_derived_parameters);
REGISTER_TEST(engine_copy, unloading_a_parameter_plugin_retires_live_type_callbacks);
#endif
REGISTER_TEST(engine_copy, checks_and_retires_projected_attribute_and_dataarray_parameters);
REGISTER_TEST(engine_copy, registered_parameter_callbacks_bracket_complete_deletion_batches);
REGISTER_TEST(engine_copy, deletion_clears_object_values_and_disconnects_deleted_parameter_sources);
REGISTER_TEST(engine_copy, copying_a_pending_graph_keeps_the_queue_but_clears_the_link_flags);
REGISTER_TEST(engine_copy, copies_preserve_delayed_queue_order_and_duplicate_entries);
REGISTER_TEST(engine_copy, deletion_notifies_owned_blocks_before_the_batch_disappears);
REGISTER_TEST(engine_copy, copies_take_scripts_children_and_the_original_state);
REGISTER_TEST(engine_copy, copied_block_preserves_its_selected_function_and_notifies_attach);
REGISTER_TEST(engine_copy, primary_document_copies_keep_runtime_state_and_leave_the_document_unchanged);
REGISTER_TEST(engine_copy, mesh_edits_leave_the_host_document_unchanged);
REGISTER_TEST(engine_copy, copies_of_primary_copies_keep_shared_dependencies);
REGISTER_TEST(engine_copy, material_writes_live_in_the_world_and_copies_keep_a_blocks_texgen);
#ifdef NMO_HAS_CHECKPOINTS
REGISTER_TEST(engine_copy, rollback_restores_mesh_channels_materials_and_topology);
#endif
REGISTER_TEST(engine_copy, copy_remaps_live_mesh_material_channels_when_requested);
REGISTER_TEST(engine_copy, object_copy_joins_groups_and_delete_leaves_them);
REGISTER_TEST(engine_copy, primary_object_copy_runs_inside_a_script);
REGISTER_TEST(engine_copy, unique_name_copies_take_the_next_number);
REGISTER_TEST(engine_copy, object_delete_takes_what_its_options_delete);
REGISTER_TEST(engine_copy, destroy_without_dependencies_uses_the_defaults);
REGISTER_TEST(engine_copy, delete_dynamic_objects_takes_the_dynamic_ones);
REGISTER_TEST(engine_copy, initial_conditions_are_restored);
REGISTER_TEST(engine_copy, initial_condition_restores_camera_planes);
TEST_MAIN_END()

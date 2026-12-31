/**
 * @file test_engine_export_subset.c
 * @brief M5 tests for subset export (include_ids) and Virtools CK_DEPENDENCIES_SAVE
 *        dependency closure modes (DEFAULT, NONE, FULL, CUSTOM), dynamic boundaries,
 *        argument validation, and strict read-only checkpoint safety.
 */

#include "engine_fixture.h"

#include "document/nmo_document_load.h"
#include "document/nmo_document_objects.h"
#include "document/nmo_document_save.h"
#include "object/nmo_object_edit.h"
#include "engine/nmo_engine_export.h"
#include "engine/sdk/nmo_engine_camera.h"
#include "engine/sdk/nmo_engine_curve.h"
#include "engine/sdk/nmo_engine_light.h"
#include "engine/sdk/nmo_engine_material.h"
#include "engine/sdk/nmo_engine_object.h"
#include "engine/sdk/nmo_engine_overlay.h"
#include "engine/sdk/nmo_engine_scene.h"
#include "object/builtin/nmo_2dentity_schemas.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_curve_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_grid_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_layer_schemas.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_light_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "object/builtin/nmo_sprite3d_schemas.h"
#include "object/builtin/nmo_targetcamera_schemas.h"
#include "object/builtin/nmo_targetlight_schemas.h"
#include "object/builtin/nmo_texture_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_statesave_ids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GUID_NOP NMO_GUID(0x302561c4u, 0x0d282980u)

static nmo_object_t *find_obj(nmo_document_t *doc, const char *name, nmo_class_id_t class_id)
{
    nmo_object_repository_t *repo = nmo_document_internal_repository(doc);
    size_t count = nmo_object_repository_get_count(repo);
    for (size_t i = 0u; i < count; ++i) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(repo, i);
        if (obj != NULL && (class_id == 0u || obj->class_id == class_id) &&
            obj->name != NULL && strcmp(obj->name, name) == 0) {
            return obj;
        }
    }
    return NULL;
}

static void export_save_and_reload(
    nmo_engine_t *engine,
    nmo_context_t *ctx,
    const nmo_engine_export_options_t *opts,
    const char *filename,
    nmo_document_t **out_mem,
    nmo_document_t **out_file,
    nmo_engine_export_stats_t *out_stats)
{
    nmo_engine_export_stats_t mem_stats = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(engine, opts, out_mem, &mem_stats));
    ASSERT_NOT_NULL(*out_mem);

    char path[512];
    int len = snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, filename);
    ASSERT_TRUE(len > 0 && (size_t)len < sizeof(path));
    remove(path);

    nmo_engine_export_stats_t save_stats = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_save_file(engine, path, opts, NULL, &save_stats));
    ASSERT_EQ(mem_stats.exported_objects, save_stats.exported_objects);

    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, path, NULL, out_file));
    ASSERT_NOT_NULL(*out_file);
    ASSERT_EQ(mem_stats.exported_objects, nmo_document_object_count(*out_file));
    remove(path);

    if (out_stats != NULL) {
        *out_stats = save_stats;
    }
}

static void init_entity_identity(engine_fixture_t *f, nmo_object_id_t id, float x, float y, float z)
{
    nmo_3dentity_state_t *st = (nmo_3dentity_state_t *)fixture_state(f, id);
    ASSERT_NOT_NULL(st);
    memset(st->world_matrix, 0, sizeof(st->world_matrix));
    st->world_matrix[0] = 1.0f;
    st->world_matrix[5] = 1.0f;
    st->world_matrix[10] = 1.0f;
    st->world_matrix[15] = 1.0f;
    st->world_matrix[12] = x;
    st->world_matrix[13] = y;
    st->world_matrix[14] = z;
    st->moveable_flags = NMO_3DENTITY_CTOR_MOVEABLE_FLAGS;
    st->has_entityndata_chunk = 1u;
    st->has_matrix_chunk = 1u;
}

static void attach_mesh_to_entity(
    engine_fixture_t *f,
    nmo_object_id_t entity_id,
    nmo_object_id_t mesh_id)
{
    nmo_3dentity_state_t *st = (nmo_3dentity_state_t *)fixture_state(f, entity_id);
    ASSERT_NOT_NULL(st);
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    nmo_ref_t *refs = (nmo_ref_t *)nmo_arena_alloc(arena, sizeof(nmo_ref_t), _Alignof(nmo_ref_t));
    ASSERT_NOT_NULL(refs);
    refs[0] = nmo_ref_from_id(mesh_id);
    st->mesh_ids = refs;
    st->mesh_count = 1u;
    st->current_mesh = nmo_ref_from_id(mesh_id);
    st->has_mesh_chunk = 1u;
}

static void attach_material_to_mesh(
    engine_fixture_t *f,
    nmo_object_id_t mesh_id,
    nmo_object_id_t mat_id)
{
    nmo_mesh_state_t *ms = (nmo_mesh_state_t *)fixture_state(f, mesh_id);
    ASSERT_NOT_NULL(ms);
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    nmo_material_group_t *grp = (nmo_material_group_t *)nmo_arena_alloc(
        arena, sizeof(*grp), _Alignof(nmo_material_group_t));
    ASSERT_NOT_NULL(grp);
    memset(grp, 0, sizeof(*grp));
    grp->material = nmo_ref_from_id(mat_id);
    ms->material_groups = grp;
    ms->material_group_count = 1u;
}

static uint32_t create_attr_type(
    engine_fixture_t *f,
    const char *name,
    nmo_guid_t param_guid,
    uint32_t flags)
{
    nmo_manager_entry_create_options_t create = {
        .enabled = true,
        .attribute_type_guid = param_guid,
        .category = "Test",
        .has_compatible_class_id = true,
        .compatible_class_id = NMO_CID_BEOBJECT,
        .has_flags = true,
        .flags = flags,
    };
    uint32_t type = UINT32_MAX;
    nmo_status_t st = nmo_object_edit_ensure_attribute_manager_entry(
        nmo_script_edit_document_edit(f->tx), name, &create, &type);
    return st == NMO_OK ? type : UINT32_MAX;
}

static void attach_texture_to_material(
    engine_fixture_t *f,
    nmo_object_id_t mat_id,
    nmo_object_id_t tex_id)
{
    nmo_material_state_t *mat = (nmo_material_state_t *)fixture_state(f, mat_id);
    ASSERT_NOT_NULL(mat);
    mat->textures[0] = nmo_ref_from_id(tex_id);
    mat->has_material_data = 1u;
}

TEST(engine_export_subset, deps_none_exports_exact_ids_and_clears_dangling_refs)
{
    engine_fixture_t f;
    fixture_begin(&f);
    init_entity_identity(&f, f.owner_id, 1.0f, 0.0f, 0.0f);

    nmo_object_id_t child = fixture_create(&f, NMO_CID_3DENTITY, "Child");
    nmo_object_id_t mesh = fixture_create(&f, NMO_CID_MESH, "ChildMesh");
    nmo_object_id_t mat = fixture_create(&f, NMO_CID_MATERIAL, "ChildMat");
    nmo_object_id_t group = fixture_create(&f, NMO_CID_GROUP, "Party");
    nmo_object_id_t sibling = fixture_create(&f, NMO_CID_3DENTITY, "Sibling");
    ASSERT_TRUE(child != 0u && mesh != 0u && mat != 0u && group != 0u && sibling != 0u);

    init_entity_identity(&f, child, 4.0f, 5.0f, 6.0f);
    init_entity_identity(&f, sibling, 9.0f, 0.0f, 0.0f);
    ((nmo_3dentity_state_t *)fixture_state(&f, child))->parent = nmo_ref_from_id(f.owner_id);
    attach_mesh_to_entity(&f, child, mesh);
    attach_material_to_mesh(&f, mesh, mat);

    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_TRUE(eng_group_add(f.engine, group, f.owner_id));
    ASSERT_TRUE(eng_group_add(f.engine, group, child));

    /* Case 1: DEPS_NONE on Child alone -> exactly 1 object, parent & meshes cleared. */
    const nmo_object_id_t only_child[1] = {child};
    const nmo_engine_export_dependencies_t none_deps = {
        .mode = NMO_ENGINE_EXPORT_DEPS_NONE,
    };
    nmo_engine_export_options_t opts = nmo_engine_export_options_default();
    opts.include_ids = only_child;
    opts.include_count = 1u;
    opts.dependencies = &none_deps;

    nmo_document_t *mem_doc = NULL;
    nmo_document_t *file_doc = NULL;
    export_save_and_reload(
        f.engine, f.ctx, &opts, "m5_deps_none_child.nmo", &mem_doc, &file_doc, NULL);

    ASSERT_EQ(1u, nmo_document_object_count(file_doc));
    nmo_object_t *re_child = find_obj(file_doc, "Child", NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(re_child);
    const nmo_3dentity_state_t *re_st =
        (const nmo_3dentity_state_t *)nmo_object_get_state(re_child);
    ASSERT_NOT_NULL(re_st);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_ref_runtime_id(&re_st->parent));
    ASSERT_EQ(0u, re_st->mesh_count);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_ref_runtime_id(&re_st->current_mesh));
    ASSERT_NULL(find_obj(file_doc, "ChildMesh", NMO_CID_MESH));
    ASSERT_NULL(find_obj(file_doc, "Sibling", NMO_CID_3DENTITY));
    nmo_document_release(mem_doc);
    nmo_document_release(file_doc);

    /* Case 2: DEPS_NONE on {owner, group} -> exactly 2 objects, group keeps only owner. */
    const nmo_object_id_t pair[2] = {f.owner_id, group};
    opts.include_ids = pair;
    opts.include_count = 2u;
    export_save_and_reload(
        f.engine, f.ctx, &opts, "m5_deps_none_pair.nmo", &mem_doc, &file_doc, NULL);

    ASSERT_EQ(2u, nmo_document_object_count(file_doc));
    nmo_object_t *re_owner = find_obj(file_doc, "Owner", NMO_CID_3DENTITY);
    nmo_object_t *re_group = find_obj(file_doc, "Party", NMO_CID_GROUP);
    ASSERT_NOT_NULL(re_owner);
    ASSERT_NOT_NULL(re_group);
    const nmo_group_state_t *gstate =
        (const nmo_group_state_t *)nmo_object_get_state(re_group);
    ASSERT_NOT_NULL(gstate);
    ASSERT_EQ(1u, gstate->object_ids.count);
    const nmo_ref_t *grefs = NMO_ARRAY_DATA(nmo_ref_t, &gstate->object_ids);
    ASSERT_EQ(nmo_object_get_id(re_owner), nmo_ref_runtime_id(&grefs[0]));

    nmo_document_release(mem_doc);
    nmo_document_release(file_doc);
    fixture_end(&f);
}

TEST(engine_export_subset, deps_default_custom_and_full_control_closure)
{
    engine_fixture_t f;
    fixture_begin(&f);
    init_entity_identity(&f, f.owner_id, 0.0f, 0.0f, 0.0f);

    nmo_object_id_t block = fixture_block(&f, GUID_NOP, "LiveBlock");
    ASSERT_TRUE(block != 0u);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), 0);

    nmo_object_id_t weapon = fixture_create(&f, NMO_CID_3DENTITY, "Weapon");
    nmo_object_id_t hero_mesh = fixture_create(&f, NMO_CID_MESH, "HeroMesh");
    nmo_object_id_t hero_mat = fixture_create(&f, NMO_CID_MATERIAL, "HeroMat");
    nmo_object_id_t hero_tex = fixture_create(&f, NMO_CID_TEXTURE, "HeroTex");
    nmo_object_id_t bystander = fixture_create(&f, NMO_CID_3DENTITY, "Bystander");
    nmo_object_id_t bystander_mesh = fixture_create(&f, NMO_CID_MESH, "BystanderMesh");
    nmo_object_id_t ref_target = fixture_create(&f, NMO_CID_3DENTITY, "RefTarget");
    nmo_object_id_t locked_script = fixture_create(&f, NMO_CID_BEHAVIOR, "LockedScript");
    nmo_object_id_t ref_local = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "TargetRefLocal");
    ASSERT_TRUE(weapon != 0u && hero_mesh != 0u && hero_mat != 0u && hero_tex != 0u &&
                bystander != 0u && bystander_mesh != 0u && ref_target != 0u &&
                locked_script != 0u && ref_local != 0u);

    init_entity_identity(&f, weapon, 2.0f, 0.0f, 0.0f);
    init_entity_identity(&f, bystander, 10.0f, 0.0f, 0.0f);
    init_entity_identity(&f, ref_target, 20.0f, 0.0f, 0.0f);

    ((nmo_3dentity_state_t *)fixture_state(&f, weapon))->parent = nmo_ref_from_id(f.owner_id);
    attach_mesh_to_entity(&f, f.owner_id, hero_mesh);
    attach_material_to_mesh(&f, hero_mesh, hero_mat);
    attach_texture_to_material(&f, hero_mat, hero_tex);
    attach_mesh_to_entity(&f, bystander, bystander_mesh);

    /* Mark locked_script as a locked CKBehavior script owned by f.owner_id. */
    nmo_behavior_state_t *lbeh = (nmo_behavior_state_t *)fixture_state(&f, locked_script);
    ASSERT_NOT_NULL(lbeh);
    lbeh->flags = CKBEHAVIOR_SCRIPT | CKBEHAVIOR_LOCKED;
    lbeh->behavior_type = 1u;
    nmo_behavior_set_owner_id(lbeh, f.owner_id);
    nmo_beobject_state_t *owner_be = (nmo_beobject_state_t *)fixture_state(&f, f.owner_id);
    ASSERT_NOT_NULL(owner_be);
    nmo_ref_t *script_slot = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&owner_be->scripts, 1u, (void **)&script_slot));
    *script_slot = nmo_ref_from_id(locked_script);

    /* Attach TargetRefLocal (pointing to RefTarget) to f.script_id's local_parameters. */
    nmo_parameterlocal_state_t *pl = (nmo_parameterlocal_state_t *)fixture_state(&f, ref_local);
    ASSERT_NOT_NULL(pl);
    pl->base.type_guid = CKPGUID_3DENTITY;
    pl->base.mode = CKPARAM_MODE_OBJECT;
    pl->base.object_ref = nmo_ref_from_id(ref_target);
    pl->base.has_state = true;
    nmo_parameterlocal_set_owner_id(pl, f.script_id);

    nmo_behavior_state_t *sbeh = (nmo_behavior_state_t *)fixture_state(&f, f.script_id);
    ASSERT_NOT_NULL(sbeh);
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&sbeh->local_parameters, ref_local, NULL));

    uint32_t hp_type = create_attr_type(&f, "HP", CKPGUID_INT, 0u);
    uint32_t nosave_type =
        create_attr_type(&f, "TransientAttr", CKPGUID_INT, CK_ATTRIBUT_DONOTSAVE);
    ASSERT_TRUE(hp_type != UINT32_MAX && nosave_type != UINT32_MAX);

    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    /* Attach saved and DONOTSAVE attributes on f.owner_id at runtime. */
    ASSERT_TRUE(nmo_engine_object_set_attribute(f.engine, f.owner_id, (int32_t)hp_type));
    ASSERT_TRUE(nmo_engine_object_set_attribute(f.engine, f.owner_id, (int32_t)nosave_type));
    NMO_ARRAY_DATA(eng_attribute_type_t, &f.engine->attributes.types)[nosave_type].flags |=
        CK_ATTRIBUT_DONOTSAVE;
    eng_attribute_t *hp_attr = eng_attribute_find(f.engine, f.owner_id, (int32_t)hp_type);
    ASSERT_NOT_NULL(hp_attr);
    eng_param_t *hp_param = eng_attribute_parameter(f.engine, hp_attr);
    ASSERT_NOT_NULL(hp_param);
    ASSERT_EQ(NMO_OK, eng_param_set_text(f.engine, hp_param, "42"));

    /* Also add a runtime dynamic port on LiveBlock to prove live graph topology is closed. */
    const int32_t bnode = eng_map_get(&f.engine->node_map, block);
    ASSERT_TRUE(bnode >= 0);
    nmo_engine_block_t blk_handle = {.engine = f.engine, .node = bnode};
    ASSERT_TRUE(eng_block_append_io(&blk_handle, true, "RuntimeOut"));

    const nmo_object_id_t seed[1] = {f.owner_id};

    /* A. DEPS_DEFAULT: Owner + Weapon + Mesh + Mat + Tex + Scripts (incl. Locked) + live port;
          excludes Bystander, BystanderMesh, and external RefTarget. */
    nmo_engine_export_options_t opts = nmo_engine_export_options_default();
    opts.include_ids = seed;
    opts.include_count = 1u;

    nmo_document_t *mem_doc = NULL;
    nmo_document_t *file_doc = NULL;
    export_save_and_reload(
        f.engine, f.ctx, &opts, "m5_deps_default.nmo", &mem_doc, &file_doc, NULL);

    ASSERT_NOT_NULL(find_obj(file_doc, "Owner", NMO_CID_3DENTITY));
    ASSERT_NOT_NULL(find_obj(file_doc, "Weapon", NMO_CID_3DENTITY));
    ASSERT_NOT_NULL(find_obj(file_doc, "HeroMesh", NMO_CID_MESH));
    ASSERT_NOT_NULL(find_obj(file_doc, "HeroMat", NMO_CID_MATERIAL));
    ASSERT_NOT_NULL(find_obj(file_doc, "HeroTex", NMO_CID_TEXTURE));
    ASSERT_NOT_NULL(find_obj(file_doc, "LockedScript", NMO_CID_BEHAVIOR));
    ASSERT_NOT_NULL(find_obj(file_doc, "LiveBlock", NMO_CID_BEHAVIOR));
    ASSERT_NOT_NULL(find_obj(file_doc, "RuntimeOut", NMO_CID_BEHAVIORIO));
    ASSERT_NOT_NULL(find_obj(file_doc, "TargetRefLocal", NMO_CID_PARAMETERLOCAL));
    ASSERT_NULL(find_obj(file_doc, "Bystander", NMO_CID_3DENTITY));
    ASSERT_NULL(find_obj(file_doc, "BystanderMesh", NMO_CID_MESH));
    ASSERT_NULL(find_obj(file_doc, "RefTarget", NMO_CID_3DENTITY));
    nmo_document_release(mem_doc);
    nmo_document_release(file_doc);

    /* B. DEPS_CUSTOM (start_from_defaults=true, 3DENTITY mask=1 -> meshes only, no children). */
    const nmo_engine_export_class_dep_t no_children_ov[1] = {
        {.class_id = NMO_CID_3DENTITY, .mask = 1u},
    };
    const nmo_engine_export_dependencies_t custom_no_children = {
        .mode = NMO_ENGINE_EXPORT_DEPS_CUSTOM,
        .start_from_defaults = true,
        .overrides = no_children_ov,
        .override_count = 1u,
    };
    opts.dependencies = &custom_no_children;
    export_save_and_reload(
        f.engine, f.ctx, &opts, "m5_deps_custom_no_children.nmo", &mem_doc, &file_doc, NULL);

    ASSERT_NOT_NULL(find_obj(file_doc, "Owner", NMO_CID_3DENTITY));
    ASSERT_NOT_NULL(find_obj(file_doc, "HeroMesh", NMO_CID_MESH));
    ASSERT_NOT_NULL(find_obj(file_doc, "HeroMat", NMO_CID_MATERIAL));
    ASSERT_NOT_NULL(find_obj(file_doc, "HeroTex", NMO_CID_TEXTURE));
    ASSERT_NULL(find_obj(file_doc, "Weapon", NMO_CID_3DENTITY));
    nmo_document_release(mem_doc);
    nmo_document_release(file_doc);

    /* C. DEPS_CUSTOM (start_from_defaults=true, MESH mask=0 -> mesh without material/texture). */
    const nmo_engine_export_class_dep_t no_mats_ov[1] = {
        {.class_id = NMO_CID_MESH, .mask = 0u},
    };
    const nmo_engine_export_dependencies_t custom_no_mats = {
        .mode = NMO_ENGINE_EXPORT_DEPS_CUSTOM,
        .start_from_defaults = true,
        .overrides = no_mats_ov,
        .override_count = 1u,
    };
    opts.dependencies = &custom_no_mats;
    export_save_and_reload(
        f.engine, f.ctx, &opts, "m5_deps_custom_no_mats.nmo", &mem_doc, &file_doc, NULL);

    ASSERT_NOT_NULL(find_obj(file_doc, "HeroMesh", NMO_CID_MESH));
    ASSERT_NULL(find_obj(file_doc, "HeroMat", NMO_CID_MATERIAL));
    ASSERT_NULL(find_obj(file_doc, "HeroTex", NMO_CID_TEXTURE));
    nmo_document_release(mem_doc);
    nmo_document_release(file_doc);

    /* D. DEPS_CUSTOM (start_from_defaults=false, ONLY 3DENTITY children bit=2). */
    const nmo_engine_export_class_dep_t only_children_ov[1] = {
        {.class_id = NMO_CID_3DENTITY, .mask = 2u},
    };
    const nmo_engine_export_dependencies_t custom_only_children = {
        .mode = NMO_ENGINE_EXPORT_DEPS_CUSTOM,
        .start_from_defaults = false,
        .overrides = only_children_ov,
        .override_count = 1u,
    };
    opts.dependencies = &custom_only_children;
    export_save_and_reload(
        f.engine, f.ctx, &opts, "m5_deps_custom_only_children.nmo", &mem_doc, &file_doc, NULL);

    /* Owner + Weapon + synthesized HP attribute param (Wait: BEOBJECT mask is 0 so no scripts/
       attributes are pulled, so only Owner and Weapon are exported — note HP attr was NOT pulled
       into allowed, and its inline param is synthesized only if Owner's attrs are projected!). */
    ASSERT_NOT_NULL(find_obj(file_doc, "Owner", NMO_CID_3DENTITY));
    ASSERT_NOT_NULL(find_obj(file_doc, "Weapon", NMO_CID_3DENTITY));
    ASSERT_NULL(find_obj(file_doc, "HeroMesh", NMO_CID_MESH));
    ASSERT_NULL(find_obj(file_doc, "LockedScript", NMO_CID_BEHAVIOR));
    nmo_document_release(mem_doc);
    nmo_document_release(file_doc);

    /* E. DEPS_FULL: pulls TargetRefLocal's referenced RefTarget too! */
    const nmo_engine_export_dependencies_t full_deps = {
        .mode = NMO_ENGINE_EXPORT_DEPS_FULL,
    };
    opts.dependencies = &full_deps;
    export_save_and_reload(
        f.engine, f.ctx, &opts, "m5_deps_full.nmo", &mem_doc, &file_doc, NULL);

    nmo_object_t *re_ref_target = find_obj(file_doc, "RefTarget", NMO_CID_3DENTITY);
    nmo_object_t *re_local = find_obj(file_doc, "TargetRefLocal", NMO_CID_PARAMETERLOCAL);
    ASSERT_NOT_NULL(re_ref_target);
    ASSERT_NOT_NULL(re_local);
    const nmo_parameterlocal_state_t *re_pl =
        (const nmo_parameterlocal_state_t *)nmo_object_get_state(re_local);
    ASSERT_NOT_NULL(re_pl);
    ASSERT_EQ(nmo_object_get_id(re_ref_target), nmo_ref_runtime_id(&re_pl->base.object_ref));
    ASSERT_NULL(find_obj(file_doc, "Bystander", NMO_CID_3DENTITY));

    nmo_document_release(mem_doc);
    nmo_document_release(file_doc);
    fixture_end(&f);
}

TEST(engine_export_subset, domain_closures_cover_curve_camera_light_2d_sprite3d_array_grid_scene)
{
    engine_fixture_t f;
    fixture_begin(&f);
    init_entity_identity(&f, f.owner_id, 0.0f, 0.0f, 0.0f);

    nmo_object_id_t curve = fixture_create(&f, NMO_CID_CURVE, "PathCurve");
    nmo_object_id_t cp0 = fixture_create(&f, NMO_CID_CURVEPOINT, "CP0");
    nmo_object_id_t cp1 = fixture_create(&f, NMO_CID_CURVEPOINT, "CP1");
    nmo_object_id_t tcam = fixture_create(&f, NMO_CID_TARGETCAMERA, "TCam");
    nmo_object_id_t cam_tgt = fixture_create(&f, NMO_CID_3DENTITY, "CamTarget");
    nmo_object_id_t tlight = fixture_create(&f, NMO_CID_TARGETLIGHT, "TLight");
    nmo_object_id_t light_tgt = fixture_create(&f, NMO_CID_3DENTITY, "LightTarget");
    nmo_object_id_t sp3d = fixture_create(&f, NMO_CID_SPRITE3D, "Billboard");
    nmo_object_id_t sp3d_mat = fixture_create(&f, NMO_CID_MATERIAL, "BillboardMat");
    nmo_object_id_t ov_parent = fixture_create(&f, NMO_CID_2DENTITY, "HudParent");
    nmo_object_id_t ov_child = fixture_create(&f, NMO_CID_2DENTITY, "HudChild");
    nmo_object_id_t ov_mat = fixture_create(&f, NMO_CID_MATERIAL, "HudMat");
    nmo_object_id_t arr = fixture_create(&f, NMO_CID_DATAARRAY, "Roster");
    nmo_object_id_t arr_ent = fixture_create(&f, NMO_CID_3DENTITY, "RosterEnt");
    nmo_object_id_t grid = fixture_create(&f, NMO_CID_GRID, "FloorGrid");
    nmo_object_id_t layer = fixture_create(&f, NMO_CID_LAYER, "FloorLayer");
    nmo_object_id_t level = fixture_create(&f, NMO_CID_LEVEL, "MainLevel");
    nmo_object_id_t scene = fixture_create(&f, NMO_CID_SCENE, "SubScene");
    nmo_object_id_t bg_tex = fixture_create(&f, NMO_CID_TEXTURE, "SceneBgTex");
    nmo_object_id_t sc_ent = fixture_create(&f, NMO_CID_3DENTITY, "SceneProp");
    ASSERT_TRUE(curve && cp0 && cp1 && tcam && cam_tgt && tlight && light_tgt &&
                sp3d && sp3d_mat && ov_parent && ov_child && ov_mat && arr && arr_ent &&
                grid && layer && level && scene && bg_tex && sc_ent);

    init_entity_identity(&f, curve, 0.0f, 0.0f, 0.0f);
    init_entity_identity(&f, cp0, 1.0f, 0.0f, 0.0f);
    init_entity_identity(&f, cp1, 2.0f, 0.0f, 0.0f);
    init_entity_identity(&f, tcam, 0.0f, 5.0f, -10.0f);
    init_entity_identity(&f, cam_tgt, 0.0f, 0.0f, 0.0f);
    init_entity_identity(&f, tlight, 0.0f, 8.0f, 0.0f);
    init_entity_identity(&f, light_tgt, 0.0f, 0.0f, 0.0f);
    init_entity_identity(&f, sp3d, 3.0f, 0.0f, 0.0f);
    init_entity_identity(&f, arr_ent, 4.0f, 0.0f, 0.0f);
    init_entity_identity(&f, grid, 0.0f, 0.0f, 0.0f);
    init_entity_identity(&f, sc_ent, 5.0f, 0.0f, 0.0f);

    /* Wire grid -> layer in document state before commit. */
    nmo_grid_state_t *gst = (nmo_grid_state_t *)fixture_state(&f, grid);
    nmo_layer_state_t *lst = (nmo_layer_state_t *)fixture_state(&f, layer);
    ASSERT_NOT_NULL(gst);
    ASSERT_NOT_NULL(lst);
    gst->width = 2;
    gst->length = 2;
    gst->has_grid_data = 1u;
    nmo_grid_layer_t *gl = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&gst->layers, 1u, (void **)&gl));
    gl->ref = nmo_ref_from_id(layer);
    gl->chunk = NULL;
    lst->grid = nmo_ref_from_id(grid);
    lst->type = 1;
    lst->has_type = 1u;
    lst->has_layer_data = 1u;

    /* Wire level -> scene and scene -> background_texture / starting_camera. */
    nmo_scene_state_t *scst = (nmo_scene_state_t *)fixture_state(&f, scene);
    ASSERT_NOT_NULL(scst);
    scst->background_texture = nmo_ref_from_id(bg_tex);
    scst->starting_camera = nmo_ref_from_id(tcam);

    nmo_level_state_t *lvst = (nmo_level_state_t *)fixture_state(&f, level);
    ASSERT_NOT_NULL(lvst);
    lvst->level_scene = nmo_ref_from_id(scene);
    lvst->current_scene = nmo_ref_from_id(scene);
    nmo_ref_t *sc_slot = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&lvst->scene_ids, 1u, (void **)&sc_slot));
    *sc_slot = nmo_ref_from_id(scene);

    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    /* Wire live domain relationships after start. */
    nmo_object_id_t cpts[2] = {cp0, cp1};
    eng_curve_points_t cplist = {.ids = cpts, .count = 2u};
    ASSERT_TRUE(eng_curve_set_points(f.engine, curve, &cplist));
    ASSERT_TRUE(nmo_engine_camera_set_target(f.engine, tcam, cam_tgt));
    ASSERT_TRUE(nmo_engine_light_set_target(f.engine, tlight, light_tgt));
    ASSERT_TRUE(eng_sprite3d_set_material(f.engine, sp3d, sp3d_mat));
    ASSERT_TRUE(eng_2d_set_material(f.engine, ov_parent, ov_mat));
    ASSERT_TRUE(eng_2d_set_parent(f.engine, ov_child, ov_parent));

    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(
        f.engine, arr, -1, CKARRAYTYPE_OBJECT, NMO_GUID_NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, arr, -1, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(
        f.engine, arr, 0, 0, &(nmo_engine_cell_t){.type = CKARRAYTYPE_OBJECT, .value = arr_ent}));

    nmo_engine_scene_set_membership(f.engine, scene, sc_ent, true, false);

    /* Verify each domain root pulls its closure cleanly. */
    const struct {
        nmo_object_id_t seed;
        const char *expected_name;
        nmo_class_id_t expected_cid;
        const char *absent_name;
    } cases[] = {
        {curve, "CP1", NMO_CID_CURVEPOINT, "CamTarget"},
        {tcam, "CamTarget", NMO_CID_3DENTITY, "LightTarget"},
        {tlight, "LightTarget", NMO_CID_3DENTITY, "CamTarget"},
        {sp3d, "BillboardMat", NMO_CID_MATERIAL, "HudMat"},
        {ov_parent, "HudChild", NMO_CID_2DENTITY, "BillboardMat"},
        {ov_parent, "HudMat", NMO_CID_MATERIAL, "BillboardMat"},
        {arr, "RosterEnt", NMO_CID_3DENTITY, "SceneProp"},
        {grid, "FloorLayer", NMO_CID_LAYER, "SceneProp"},
        {scene, "SceneProp", NMO_CID_3DENTITY, "RosterEnt"},
        {scene, "SceneBgTex", NMO_CID_TEXTURE, "RosterEnt"},
        {scene, "CamTarget", NMO_CID_3DENTITY, "RosterEnt"},
        {level, "SubScene", NMO_CID_SCENE, "RosterEnt"},
    };
    for (size_t i = 0u; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        nmo_engine_export_options_t opts = nmo_engine_export_options_default();
        opts.include_ids = &cases[i].seed;
        opts.include_count = 1u;

        nmo_document_t *doc = NULL;
        ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &opts, &doc, NULL));
        ASSERT_NOT_NULL(doc);
        ASSERT_NOT_NULL(find_obj(doc, cases[i].expected_name, cases[i].expected_cid));
        ASSERT_NULL(find_obj(doc, cases[i].absent_name, 0u));
        nmo_document_release(doc);
    }

    fixture_end(&f);
}

TEST(engine_export_subset, dynamic_boundary_validation_and_readonly_checkpoint)
{
    engine_fixture_t f;
    fixture_begin(&f);
    init_entity_identity(&f, f.owner_id, 0.0f, 0.0f, 0.0f);

    nmo_object_id_t shared_mesh = fixture_create(&f, NMO_CID_MESH, "StaticMesh");
    nmo_object_id_t shared_mat = fixture_create(&f, NMO_CID_MATERIAL, "StaticMat");
    nmo_object_id_t nosave_ent = fixture_create(&f, NMO_CID_3DENTITY, "NoSaveEnt");
    nmo_object_id_t nosave_mesh = fixture_create(&f, NMO_CID_MESH, "NoSaveMesh");
    ASSERT_TRUE(shared_mesh && shared_mat && nosave_ent && nosave_mesh);
    init_entity_identity(&f, nosave_ent, 0.0f, 0.0f, 0.0f);
    attach_material_to_mesh(&f, shared_mesh, shared_mat);
    attach_mesh_to_entity(&f, nosave_ent, nosave_mesh);
    nmo_object_t *ns_obj = nmo_object_repository_find_by_id(f.repo, nosave_ent);
    ASSERT_NOT_NULL(ns_obj);
    ns_obj->flags |= CK_OBJECT_NOTTOBESAVED;

    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    /* Create a dynamic entity referencing a static mesh + attach dynamic child to static owner. */
    nmo_object_id_t dyn_ent = eng_create_related_object_with_options(
        f.engine, f.owner_id, NMO_CID_3DENTITY, "DynEntity", true);
    ASSERT_TRUE(dyn_ent != 0u);
    nmo_3dentity_state_t *dst =
        (nmo_3dentity_state_t *)eng_world_layer_mut(f.engine->world, dyn_ent, NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(dst);
    nmo_arena_t *warena = nmo_world_arena(f.engine->world, dyn_ent);
    ASSERT_NOT_NULL(warena);
    nmo_ref_t *mref = (nmo_ref_t *)nmo_arena_alloc(warena, sizeof(nmo_ref_t), _Alignof(nmo_ref_t));
    ASSERT_NOT_NULL(mref);
    ASSERT_TRUE(nmo_world_ref_to(f.engine->world, dyn_ent, shared_mesh, mref));
    dst->mesh_ids = mref;
    dst->mesh_count = 1u;
    dst->current_mesh = *mref;
    dst->has_mesh_chunk = 1u;
    ASSERT_TRUE(eng_entity_set_parent(
        f.engine, eng_entity_index(f.engine, dyn_ent),
        eng_entity_index(f.engine, f.owner_id), false));

    /* 1. Dynamic seed without INCLUDE_DYNAMIC -> 0 objects, skipped_dynamic=1, static mesh NOT
          leaked into output. */
    nmo_engine_export_options_t opts = nmo_engine_export_options_default();
    opts.include_ids = &dyn_ent;
    opts.include_count = 1u;
    nmo_document_t *doc = NULL;
    nmo_engine_export_stats_t stats = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &opts, &doc, &stats));
    ASSERT_EQ(0u, stats.exported_objects);
    ASSERT_EQ(1u, stats.skipped_dynamic);
    nmo_document_release(doc);

    /* 2. Dynamic seed WITH INCLUDE_DYNAMIC -> exports DynEntity + StaticMesh + StaticMat! */
    opts.flags = NMO_ENGINE_EXPORT_INCLUDE_DYNAMIC;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &opts, &doc, &stats));
    ASSERT_EQ(3u, stats.exported_objects);
    ASSERT_NOT_NULL(find_obj(doc, "DynEntity", NMO_CID_3DENTITY));
    ASSERT_NOT_NULL(find_obj(doc, "StaticMesh", NMO_CID_MESH));
    ASSERT_NOT_NULL(find_obj(doc, "StaticMat", NMO_CID_MATERIAL));
    nmo_document_release(doc);

    /* 3. Static seed with dynamic child: INCLUDE_DYNAMIC off omits DynEntity; on includes it. */
    opts.include_ids = &f.owner_id;
    opts.include_count = 1u;
    opts.flags = NMO_ENGINE_EXPORT_DEFAULT;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &opts, &doc, NULL));
    ASSERT_NULL(find_obj(doc, "DynEntity", NMO_CID_3DENTITY));
    nmo_document_release(doc);

    opts.flags = NMO_ENGINE_EXPORT_INCLUDE_DYNAMIC;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &opts, &doc, NULL));
    ASSERT_NOT_NULL(find_obj(doc, "DynEntity", NMO_CID_3DENTITY));
    ASSERT_NOT_NULL(find_obj(doc, "StaticMesh", NMO_CID_MESH));
    nmo_document_release(doc);

    /* 4. CK_OBJECT_NOTTOBESAVED seed -> 0 objects, NoSaveMesh NOT pulled. */
    opts.include_ids = &nosave_ent;
    opts.include_count = 1u;
    opts.flags = NMO_ENGINE_EXPORT_DEFAULT;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &opts, &doc, &stats));
    ASSERT_EQ(0u, stats.exported_objects);
    nmo_document_release(doc);

    /* 5. Duplicate seed IDs deduplicated cleanly. */
    const nmo_object_id_t dup_ids[2] = {shared_mesh, shared_mesh};
    opts.include_ids = dup_ids;
    opts.include_count = 2u;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &opts, &doc, &stats));
    ASSERT_EQ(2u, stats.exported_objects); /* StaticMesh + StaticMat */
    nmo_document_release(doc);

    /* 6. Empty subset (non-NULL include_ids, include_count == 0) -> 0 objects. */
    opts.include_ids = dup_ids;
    opts.include_count = 0u;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &opts, &doc, &stats));
    ASSERT_EQ(0u, stats.exported_objects);
    nmo_document_release(doc);

    /* 7. Validation errors. */
    opts = nmo_engine_export_options_default();
    opts.include_ids = NULL;
    opts.include_count = 1u;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_engine_export_document(f.engine, &opts, &doc, NULL));

    const nmo_object_id_t missing_id = 999999u;
    opts = nmo_engine_export_options_default();
    opts.include_ids = &missing_id;
    opts.include_count = 1u;
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_engine_export_document(f.engine, &opts, &doc, NULL));

    const nmo_engine_export_class_dep_t bad_ov = {.class_id = 0u, .mask = 1u};
    const nmo_engine_export_dependencies_t bad_custom = {
        .mode = NMO_ENGINE_EXPORT_DEPS_CUSTOM,
        .overrides = &bad_ov,
        .override_count = 1u,
    };
    opts = nmo_engine_export_options_default();
    opts.include_ids = &shared_mesh;
    opts.include_count = 1u;
    opts.dependencies = &bad_custom;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_engine_export_document(f.engine, &opts, &doc, NULL));

    const nmo_engine_export_class_dep_t good_ov = {.class_id = NMO_CID_MESH, .mask = 0u};
    const nmo_engine_export_dependencies_t bad_mode_ov = {
        .mode = NMO_ENGINE_EXPORT_DEPS_DEFAULT,
        .overrides = &good_ov,
        .override_count = 1u,
    };
    opts.dependencies = &bad_mode_ov;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_engine_export_document(f.engine, &opts, &doc, NULL));

    const nmo_engine_export_dependencies_t invalid_mode = {
        .mode = (nmo_engine_export_dependency_mode_t)99,
    };
    opts.dependencies = &invalid_mode;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_engine_export_document(f.engine, &opts, &doc, NULL));

    /* 8. Destroyed seed ID rejected with NMO_ERR_NOT_FOUND. */
    nmo_engine_destroy_object(f.engine, dyn_ent);
    opts = nmo_engine_export_options_default();
    opts.include_ids = &dyn_ent;
    opts.include_count = 1u;
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_engine_export_document(f.engine, &opts, &doc, NULL));

    fixture_end(&f);
}

#ifdef NMO_HAS_CHECKPOINTS
TEST(engine_export_subset, subset_closure_is_bitwise_readonly_on_checkpoint_engine)
{
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 16u * 1024u * 1024u;
    init_entity_identity(&f, f.owner_id, 1.0f, 2.0f, 3.0f);
    nmo_object_id_t child = fixture_create(&f, NMO_CID_3DENTITY, "RoChild");
    nmo_object_id_t mesh = fixture_create(&f, NMO_CID_MESH, "RoMesh");
    nmo_object_id_t mat = fixture_create(&f, NMO_CID_MATERIAL, "RoMat");
    ASSERT_TRUE(child && mesh && mat);
    init_entity_identity(&f, child, 4.0f, 5.0f, 6.0f);
    ((nmo_3dentity_state_t *)fixture_state(&f, child))->parent = nmo_ref_from_id(f.owner_id);
    attach_mesh_to_entity(&f, f.owner_id, mesh);
    attach_material_to_mesh(&f, mesh, mat);
    fixture_commit(&f, NULL);
    fixture_attach_stub_checkpoint_provider(&f);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    nmo_engine_checkpoint_t *before = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &before));
    ASSERT_NOT_NULL(before);
    ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, before));

    const nmo_engine_export_dependencies_t full_deps = {
        .mode = NMO_ENGINE_EXPORT_DEPS_FULL,
    };
    nmo_engine_export_options_t opts = nmo_engine_export_options_default();
    opts.flags = NMO_ENGINE_EXPORT_NO_SAVE_HOOKS;
    opts.include_ids = &f.owner_id;
    opts.include_count = 1u;
    opts.dependencies = &full_deps;

    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &opts, &doc, NULL));
    ASSERT_NOT_NULL(doc);
    nmo_document_release(doc);

    ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, before));
    nmo_engine_checkpoint_destroy(before);
    fixture_end(&f);
}
#endif

TEST(engine_export_subset, review_regressions_attr_fields_texgen_subset_and_level_scene_mask)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_arena_t *doc_arena = nmo_document_internal_arena(f.document);

    /* 1. Struct attribute scalar field whose int32 value equals a live parameter's engine ID
       must NOT be treated as a parameter ID during dependency expansion. */
    nmo_object_id_t holder = fixture_create(&f, NMO_CID_3DENTITY, "AttrFieldHolder");
    nmo_object_id_t victim_ent = fixture_create(&f, NMO_CID_3DENTITY, "AttrFieldVictimEnt");
    nmo_object_id_t victim_param = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "AttrFieldVictimP");
    nmo_object_id_t struct_param = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "AttrFieldStructP");
    ASSERT_TRUE(holder && victim_ent && victim_param && struct_param);

    nmo_parameterlocal_state_t *vp = (nmo_parameterlocal_state_t *)fixture_state(&f, victim_param);
    vp->base.type_guid = CKPGUID_3DENTITY;
    vp->base.mode = CKPARAM_MODE_OBJECT;
    vp->base.object_ref = nmo_ref_from_id(victim_ent);
    vp->base.has_state = true;

    int32_t colliding_scalar = (int32_t)victim_param;
    const nmo_parameter_struct_member_t struct_m[1] = {{
        .type_guid = CKPGUID_INT,
        .mode = CKPARAM_MODE_BUFFER,
        .buffer_data = &colliding_scalar,
        .buffer_size = sizeof(colliding_scalar),
    }};
    nmo_parameterlocal_state_t *sp = (nmo_parameterlocal_state_t *)fixture_state(&f, struct_param);
    ASSERT_EQ(NMO_OK, nmo_parameter_set_struct(
        &sp->base, doc_arena, CKPGUID_TEXGENREFEFFECT, struct_m, 1u));

    nmo_manager_entry_create_options_t attr_opt = {
        .enabled = true,
        .attribute_type_guid = CKPGUID_TEXGENREFEFFECT,
        .category = "SubsetCat",
        .has_compatible_class_id = true,
        .compatible_class_id = NMO_CID_3DENTITY,
        .has_flags = true,
        .flags = 0u,
    };
    uint32_t attr_type = UINT32_MAX;
    ASSERT_EQ(NMO_OK, nmo_object_edit_ensure_attribute_manager_entry(
        nmo_script_edit_document_edit(f.tx), "FakeIdStruct", &attr_opt, &attr_type));
    nmo_beobject_state_t *hbe = (nmo_beobject_state_t *)fixture_state(&f, holder);
    ASSERT_EQ(NMO_OK, nmo_array_resize(&hbe->attributes, 1u));
    NMO_ARRAY_DATA(nmo_beobject_attribute_t, &hbe->attributes)[0] = (nmo_beobject_attribute_t){
        .type_id = attr_type,
        .parameter = nmo_ref_from_id(struct_param),
    };
    hbe->has_attributes_section = 1u;

    /* 2. Material with real effect_parameter exported under DEPS_NONE must NOT synthesize one. */
    nmo_object_id_t mat = fixture_create(&f, NMO_CID_MATERIAL, "SubsetTexGenMat");
    nmo_object_id_t mat_param = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "SubsetTexGenParam");
    ASSERT_TRUE(mat && mat_param);
    nmo_parameterlocal_state_t *mp = (nmo_parameterlocal_state_t *)fixture_state(&f, mat_param);
    mp->base.type_guid = CKPGUID_TEXGENEFFECT;
    mp->base.mode = CKPARAM_MODE_BUFFER;
    mp->base.has_state = true;
    uint32_t init_tg = 1u;
    ASSERT_EQ(NMO_OK, nmo_array_resize(&mp->base.buffer_data, sizeof(init_tg)));
    memcpy(mp->base.buffer_data.data, &init_tg, sizeof(init_tg));
    nmo_material_state_t *ms = (nmo_material_state_t *)fixture_state(&f, mat);
    ms->has_effect = 1u;
    ms->effect = 1u; /* VXEFFECT_TEXGEN */
    ms->has_effect_param = 1u;
    ms->effect_parameter = nmo_ref_from_id(mat_param);

    /* 3. Level with embedded-only level_scene (id == 0) respects NMO_CID_SCENE mask. */
    nmo_object_id_t emb_member = fixture_create(&f, NMO_CID_3DENTITY, "EmbSceneMember");
    nmo_object_id_t lvl = fixture_create(&f, NMO_CID_LEVEL, "EmbLevel");
    ASSERT_TRUE(emb_member && lvl);
    nmo_scene_state_t emb_scene = {0};
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&emb_scene, NULL, NULL));
    nmo_scene_object_desc_t *ed = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&emb_scene.object_descs, 1u, (void **)&ed));
    *ed = (nmo_scene_object_desc_t){
        .ref = nmo_ref_from_id(emb_member),
        .flags = CK_SCENEOBJECT_START_ACTIVATE,
    };
    ed->reserved = nmo_chunk_create(doc_arena);
    ASSERT_NOT_NULL(ed->reserved);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(ed->reserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(ed->reserved, 0x1234abcdu));
    nmo_chunk_close(ed->reserved);
    nmo_level_state_t *ls = (nmo_level_state_t *)fixture_state(&f, lvl);
    ls->level_scene = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    ls->current_scene = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    ASSERT_EQ(NMO_OK, nmo_level_scene_set(ls, doc_arena, &emb_scene));
    nmo_scene_vtable.destroy(&emb_scene, NULL, NULL);

    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    /* Load victim_param into live engine->params so buggy attr->fields scan would match it. */
    ASSERT_EQ(NMO_OK, eng_load_parameter_object(f.engine, victim_param));
    ASSERT_TRUE(nmo_engine_material_set_texgen(f.engine, mat, 2, 0u));

    /* Check 1: DEPS_FULL on holder does NOT pull AttrFieldVictimEnt. */
    const nmo_engine_export_dependencies_t full_deps = {.mode = NMO_ENGINE_EXPORT_DEPS_FULL};
    nmo_engine_export_options_t opts = nmo_engine_export_options_default();
    opts.include_ids = &holder;
    opts.include_count = 1u;
    opts.dependencies = &full_deps;
    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &opts, &doc, NULL));
    ASSERT_NOT_NULL(find_obj(doc, "AttrFieldHolder", NMO_CID_3DENTITY));
    ASSERT_NOT_NULL(find_obj(doc, "AttrFieldStructP", NMO_CID_PARAMETERLOCAL));
    ASSERT_NULL(find_obj(doc, "AttrFieldVictimEnt", NMO_CID_3DENTITY));
    nmo_document_release(doc);

    /* Check 2: DEPS_NONE on mat exports ONLY 1 object (no synthetic TexGen param). */
    const nmo_engine_export_dependencies_t none_deps = {.mode = NMO_ENGINE_EXPORT_DEPS_NONE};
    opts = nmo_engine_export_options_default();
    opts.include_ids = &mat;
    opts.include_count = 1u;
    opts.dependencies = &none_deps;
    nmo_engine_export_stats_t stats = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &opts, &doc, &stats));
    ASSERT_EQ(1u, stats.exported_objects);
    ASSERT_NOT_NULL(find_obj(doc, "SubsetTexGenMat", NMO_CID_MATERIAL));
    nmo_document_release(doc);

    /* Check 3: Embedded level_scene follows NMO_CID_SCENE mask (0 excludes, 1 includes). */
    const nmo_engine_export_class_dep_t ov_no_scene[2] = {
        {.class_id = NMO_CID_LEVEL, .mask = 1u},
        {.class_id = NMO_CID_SCENE, .mask = 0u},
    };
    const nmo_engine_export_dependencies_t deps_no_scene = {
        .mode = NMO_ENGINE_EXPORT_DEPS_CUSTOM,
        .overrides = ov_no_scene,
        .override_count = 2u,
    };
    opts = nmo_engine_export_options_default();
    opts.include_ids = &lvl;
    opts.include_count = 1u;
    opts.dependencies = &deps_no_scene;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &opts, &doc, NULL));
    ASSERT_NULL(find_obj(doc, "EmbSceneMember", NMO_CID_3DENTITY));
    nmo_document_release(doc);

    const nmo_engine_export_class_dep_t ov_with_scene[2] = {
        {.class_id = NMO_CID_LEVEL, .mask = 1u},
        {.class_id = NMO_CID_SCENE, .mask = 1u},
    };
    const nmo_engine_export_dependencies_t deps_with_scene = {
        .mode = NMO_ENGINE_EXPORT_DEPS_CUSTOM,
        .overrides = ov_with_scene,
        .override_count = 2u,
    };
    opts.dependencies = &deps_with_scene;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &opts, &doc, NULL));
    nmo_object_t *member = find_obj(doc, "EmbSceneMember", NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(member);
    const nmo_level_state_t *out_level = find_obj(doc, "EmbLevel", NMO_CID_LEVEL)->state;
    nmo_chunk_t *scene_chunk = nmo_chunk_clone(out_level->level_scene_chunk, doc_arena);
    ASSERT_NOT_NULL(scene_chunk);
    scene_chunk->chunk_options &= ~(uint32_t)NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(scene_chunk, NULL);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(scene_chunk));
    nmo_scene_state_t scene = {0};
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&scene, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_scene_deserialize(&scene, scene_chunk, NULL, NULL));
    const nmo_scene_object_desc_t *saved = NULL;
    for (size_t i = 0; i < scene.object_descs.count; ++i) {
        const nmo_scene_object_desc_t *entry = nmo_array_get(&scene.object_descs, i);
        if (nmo_ref_runtime_id(&entry->ref) == member->id) saved = entry;
    }
    ASSERT_NOT_NULL(saved);
    ASSERT_NOT_NULL(saved->reserved);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(saved->reserved));
    uint32_t word;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(saved->reserved, &word));
    ASSERT_EQ(0x1234abcdu, word);
    nmo_scene_vtable.destroy(&scene, NULL, NULL);
    nmo_document_release(doc);

    const char *path = NMO_TEST_SCRATCH_FILE("embedded_scene_indices.nmo");
    ASSERT_EQ(NMO_OK, nmo_engine_save_file(f.engine, path, &opts, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_load_file(f.ctx, path, NULL, &doc));
    nmo_object_t *file_level = find_obj(doc, "EmbLevel", NMO_CID_LEVEL);
    member = find_obj(doc, "EmbSceneMember", NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(file_level);
    ASSERT_NOT_NULL(member);
    nmo_chunk_t *wire = nmo_chunk_clone(file_level->chunk, doc_arena);
    ASSERT_NOT_NULL(wire);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(wire));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(wire, CK_STATESAVE_LEVELSCENE));
    ASSERT_EQ(NMO_OK, nmo_chunk_skip(wire, 2u));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_sub_chunk(wire, &scene_chunk));
    ASSERT_NOT_NULL(scene_chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(scene_chunk));
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&scene, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_scene_deserialize(&scene, scene_chunk, NULL, NULL));
    ASSERT_EQ(NMO_OBJECT_ID_INVALID, scene.background_texture.raw_id);
    ASSERT_EQ(NMO_OBJECT_ID_INVALID, scene.starting_camera.raw_id);
    bool found_member = false;
    for (size_t i = 0; i < scene.object_descs.count; ++i) {
        const nmo_scene_object_desc_t *entry = nmo_array_get(&scene.object_descs, i);
        if (nmo_ref_runtime_id(&entry->ref) == member->id) found_member = true;
    }
    ASSERT_TRUE(found_member);
    nmo_scene_vtable.destroy(&scene, NULL, NULL);
    nmo_document_release(doc);
    remove(path);

    fixture_end(&f);
}

TEST(engine_export_subset, follows_skin_bones_and_live_material_referential)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t bone = fixture_create(&f, NMO_CID_3DENTITY, "Bone");
    nmo_object_id_t owner = fixture_create(&f, NMO_CID_3DENTITY, "Skinned");
    nmo_object_id_t mat = fixture_create(&f, NMO_CID_MATERIAL, "ProjectedMaterial");
    nmo_arena_t *arena = nmo_document_internal_arena(f.document);
    nmo_3dentity_state_t *entity = fixture_state(&f, owner);
    entity->skin = nmo_arena_alloc(arena, sizeof(*entity->skin), _Alignof(nmo_3dentity_skin_t));
    ASSERT_NOT_NULL(entity->skin);
    *entity->skin = (nmo_3dentity_skin_t){.bone_count = 1};
    entity->skin->bones = nmo_arena_alloc(arena, sizeof(*entity->skin->bones),
                                          _Alignof(nmo_3dentity_skin_bone_t));
    ASSERT_NOT_NULL(entity->skin->bones);
    *entity->skin->bones = (nmo_3dentity_skin_bone_t){.bone = nmo_ref_from_id(bone)};
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_TRUE(nmo_engine_material_set_texgen(f.engine, mat, 2, bone));
    nmo_engine_export_options_t opts = nmo_engine_export_options_default();
    opts.include_ids = &owner;
    opts.include_count = 1;
    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &opts, &doc, NULL));
    nmo_object_t *saved_bone = find_obj(doc, "Bone", NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(saved_bone);
    const nmo_3dentity_state_t *saved_entity = find_obj(doc, "Skinned", NMO_CID_3DENTITY)->state;
    ASSERT_EQ(1u, saved_entity->skin->bone_count);
    ASSERT_EQ(saved_bone->id, nmo_ref_runtime_id(&saved_entity->skin->bones[0].bone));
    nmo_document_release(doc);

    const nmo_engine_export_dependencies_t full = {.mode = NMO_ENGINE_EXPORT_DEPS_FULL};
    opts.include_ids = &mat;
    opts.dependencies = &full;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &opts, &doc, NULL));
    saved_bone = find_obj(doc, "Bone", NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(saved_bone);
    nmo_engine_t *re = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(doc, NULL, &re));
    nmo_engine_material_t material;
    ASSERT_TRUE(nmo_engine_material(re, find_obj(doc, "ProjectedMaterial", NMO_CID_MATERIAL)->id, &material));
    ASSERT_EQ(saved_bone->id, material.texgen_referential);
    nmo_engine_destroy(re);
    nmo_document_release(doc);
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_export_subset, follows_skin_bones_and_live_material_referential);
    REGISTER_TEST(engine_export_subset, deps_none_exports_exact_ids_and_clears_dangling_refs);
    REGISTER_TEST(engine_export_subset, deps_default_custom_and_full_control_closure);
    REGISTER_TEST(engine_export_subset,
                  domain_closures_cover_curve_camera_light_2d_sprite3d_array_grid_scene);
    REGISTER_TEST(engine_export_subset, dynamic_boundary_validation_and_readonly_checkpoint);
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(engine_export_subset, subset_closure_is_bitwise_readonly_on_checkpoint_engine);
#endif
    REGISTER_TEST(engine_export_subset,
                  review_regressions_attr_fields_texgen_subset_and_level_scene_mask);
TEST_MAIN_END()

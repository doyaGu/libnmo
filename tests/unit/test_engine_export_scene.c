/**
 * @file test_engine_export_scene.c
 * @brief M4 tests for live CKScene/CKLevel projection, Initial Conditions (IC)
 *        serialization across kernel/behavior/domain classes, untouched file_ic
 *        preservation, and manager SAVE_DATA persistence.
 */

#include "engine_fixture.h"
#include "../../src/engine/engine_internal.h"
#include "../../src/engine/motion/grid/grid.h"

#include "document/nmo_document_file_state.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_objects.h"
#include "document/nmo_document_save.h"
#include "engine/nmo_engine_export.h"
#include "engine/nmo_engine_render.h"
#include "engine/sdk/nmo_engine_animation.h"
#include "engine/sdk/nmo_engine_camera.h"
#include "engine/sdk/nmo_engine_curve.h"
#include "engine/sdk/nmo_engine_environment.h"
#include "engine/sdk/nmo_engine_grid.h"
#include "engine/sdk/nmo_engine_light.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "engine/sdk/nmo_engine_material.h"
#include "engine/sdk/nmo_engine_overlay.h"
#include "engine/sdk/nmo_engine_scene.h"
#include "engine/sdk/nmo_engine_time.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_data.h"
#include "object/builtin/nmo_2dentity_schemas.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_animation_schemas.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_behaviormanager_schemas.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_curve_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_grid_schemas.h"
#include "object/builtin/nmo_layer_schemas.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_light_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_messagemanager_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "object/builtin/nmo_sprite3d_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_manager_guids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_statesave_ids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define CUSTOM_CHUNK_MGR_GUID NMO_GUID(0x7c44a101u, 0x55aa66bbu)
#define CUSTOM_CHUNK_MGR_ID 0x7c44a101u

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

static const nmo_scene_object_desc_t *find_scene_desc(
    const nmo_scene_state_t *scene,
    nmo_object_id_t object_id)
{
    const nmo_scene_object_desc_t *descs =
        NMO_ARRAY_DATA(nmo_scene_object_desc_t, &scene->object_descs);
    for (size_t i = 0u; i < scene->object_descs.count; ++i) {
        if (nmo_ref_runtime_id(&descs[i].ref) == object_id) {
            return &descs[i];
        }
    }
    return NULL;
}

static void decode_level_scene_from_doc(
    nmo_document_t *doc,
    nmo_arena_t *arena,
    nmo_scene_state_t *out_scene)
{
    nmo_object_t *lvl_obj = find_obj(doc, "MainLevel", NMO_CID_LEVEL);
    ASSERT_NOT_NULL(lvl_obj);
    const nmo_level_state_t *lvl = (const nmo_level_state_t *)nmo_object_get_state(lvl_obj);
    ASSERT_NOT_NULL(lvl);
    ASSERT_NOT_NULL(lvl->level_scene_chunk);

    nmo_chunk_t *clone = nmo_chunk_clone(lvl->level_scene_chunk, arena);
    ASSERT_NOT_NULL(clone);
    clone->chunk_options &= ~(uint32_t)NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(clone, NULL);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(clone));
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(out_scene, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_scene_deserialize(out_scene, clone, NULL, NULL));
}

static void set_identity_at_x(float m[16], float x)
{
    memset(m, 0, 16u * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1.0f;
    m[12] = x;
}

static void make_nonfile_ic(
    engine_fixture_t *f,
    nmo_class_id_t class_id,
    const void *state,
    const nmo_type_vtable_t *vtable,
    nmo_chunk_t **out_chunk)
{
    *out_chunk = NULL;
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = class_id;
    nmo_serialize_context_t sctx =
        nmo_serialize_context_create_nonfile(arena, f->repo, CK_STATESAVE_ALL);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, vtable->serialize(state, chunk, NULL, &sctx));
    nmo_chunk_close(chunk);
    *out_chunk = chunk;
}

static void install_level_with_scenes(
    engine_fixture_t *f,
    nmo_object_id_t level_scene_id,
    const nmo_object_id_t *member_ids,
    nmo_chunk_t *const *member_ics,
    const uint32_t *member_flags,
    size_t member_count,
    const nmo_object_id_t *extra_scenes,
    size_t extra_scene_count,
    nmo_object_id_t *out_level_id)
{
    nmo_object_id_t level_id = fixture_create(f, NMO_CID_LEVEL, "MainLevel");
    nmo_level_state_t *lvl = (nmo_level_state_t *)fixture_state(f, level_id);
    ASSERT_NOT_NULL(lvl);
    lvl->level_scene = nmo_ref_from_id(level_scene_id);
    lvl->current_scene = nmo_ref_from_id(level_scene_id);

    if (level_scene_id != 0u) {
        nmo_ref_t r = nmo_ref_from_id(level_scene_id);
        ASSERT_EQ(NMO_OK, nmo_array_append(&lvl->scene_ids, &r));
    }
    for (size_t i = 0u; i < extra_scene_count; ++i) {
        nmo_ref_t r = nmo_ref_from_id(extra_scenes[i]);
        ASSERT_EQ(NMO_OK, nmo_array_append(&lvl->scene_ids, &r));
    }

    nmo_scene_state_t ls;
    memset(&ls, 0, sizeof(ls));
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&ls, NULL, NULL));
    ls.level = nmo_ref_from_id(level_id);
    if (member_count > 0u) {
        nmo_scene_object_desc_t *descs = NULL;
        ASSERT_EQ(NMO_OK, nmo_array_extend(&ls.object_descs, member_count, (void **)&descs));
        for (size_t i = 0u; i < member_count; ++i) {
            descs[i] = (nmo_scene_object_desc_t){
                .ref = nmo_ref_from_id(member_ids[i]),
                .initial_value = member_ics != NULL ? member_ics[i] : NULL,
                .flags = member_flags != NULL ? member_flags[i] : CK_SCENEOBJECT_START_ACTIVATE,
            };
        }
    }
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    ASSERT_EQ(NMO_OK, nmo_level_scene_set(lvl, arena, &ls));
    nmo_scene_vtable.destroy(&ls, NULL, NULL);
    if (out_level_id != NULL) {
        *out_level_id = level_id;
    }
}

TEST(engine_export_scene, live_scene_level_membership_flags_env_and_multi_scene_roundtrip)
{
    engine_fixture_t f;
    fixture_begin(&f);

    nmo_object_id_t ent_a = fixture_create(&f, NMO_CID_3DENTITY, "EntA");
    nmo_object_id_t ent_b = fixture_create(&f, NMO_CID_3DENTITY, "EntB");
    nmo_object_id_t ent_c = fixture_create(&f, NMO_CID_3DENTITY, "EntC");
    nmo_object_id_t bg_tex = fixture_create(&f, NMO_CID_TEXTURE, "BgTex");
    nmo_object_id_t start_cam = fixture_create(&f, NMO_CID_CAMERA, "StartCam");
    nmo_object_id_t level_scene = fixture_create(&f, NMO_CID_SCENE, "LevelScene");
    nmo_object_id_t alt_scene = fixture_create(&f, NMO_CID_SCENE, "AltScene");

    nmo_scene_state_t *alt = (nmo_scene_state_t *)fixture_state(&f, alt_scene);
    ASSERT_NOT_NULL(alt);
    alt->environment_settings = CK_SCENE_USEENVIRONMENTSETTINGS;
    alt->background_color = 0xFF112233u;
    alt->ambient_light_color = 0xFF445566u;
    alt->fog_mode = 2u;
    alt->fog_color = 0xFF778899u;
    alt->fog_start = 12.5f;
    alt->fog_end = 250.0f;
    alt->fog_density = 0.35f;
    alt->background_texture = nmo_ref_from_id(bg_tex);
    alt->starting_camera = nmo_ref_from_id(start_cam);

    const nmo_object_id_t initial_members[] = {ent_a, ent_b};
    const uint32_t initial_flags[] = {
        CK_SCENEOBJECT_START_ACTIVATE,
        CK_SCENEOBJECT_START_ACTIVATE,
    };
    const nmo_object_id_t extras[] = {alt_scene};
    nmo_object_id_t level_id = 0u;
    install_level_with_scenes(
        &f, level_scene, initial_members, NULL, initial_flags, 2u, extras, 1u, &level_id);
    alt->level = nmo_ref_from_id(level_id);

    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));

    /* Mutate memberships, startup activities, and switch active scene to AltScene. */
    nmo_engine_scene_set_membership(f.engine, level_scene, ent_b, false, false);
    nmo_engine_scene_set_membership(f.engine, level_scene, ent_c, true, false);
    nmo_engine_scene_set_start_activity(
        f.engine, level_scene, ent_a, CK_SCENEOBJECTACTIVITY_DEACTIVATE);
    nmo_engine_scene_set_start_activity(
        f.engine, level_scene, ent_c, CK_SCENEOBJECTACTIVITY_DONOTHING);
    nmo_engine_scene_set_membership(f.engine, alt_scene, ent_b, true, false);
    nmo_engine_scene_set_start_activity(
        f.engine, alt_scene, ent_b, CK_SCENEOBJECTACTIVITY_ACTIVATE);

    nmo_engine_request_scene(
        f.engine, alt_scene, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT,
        CK_SCENEOBJECTRESET_SCENEDEFAULT);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(alt_scene, nmo_engine_current_scene(f.engine));

    nmo_document_t *mem_doc = NULL, *file_doc = NULL;
    export_save_and_reload(
        f.engine, f.ctx, NULL, "test_engine_export_scene_live.nmo",
        &mem_doc, &file_doc, NULL);

    nmo_object_t *r_lvl = find_obj(file_doc, "MainLevel", NMO_CID_LEVEL);
    nmo_object_t *r_ls = find_obj(file_doc, "LevelScene", NMO_CID_SCENE);
    nmo_object_t *r_alt = find_obj(file_doc, "AltScene", NMO_CID_SCENE);
    nmo_object_t *r_a = find_obj(file_doc, "EntA", NMO_CID_3DENTITY);
    nmo_object_t *r_b = find_obj(file_doc, "EntB", NMO_CID_3DENTITY);
    nmo_object_t *r_c = find_obj(file_doc, "EntC", NMO_CID_3DENTITY);
    nmo_object_t *r_tex = find_obj(file_doc, "BgTex", NMO_CID_TEXTURE);
    nmo_object_t *r_cam = find_obj(file_doc, "StartCam", NMO_CID_CAMERA);
    ASSERT_TRUE(r_lvl != NULL && r_ls != NULL && r_alt != NULL &&
                r_a != NULL && r_b != NULL && r_c != NULL &&
                r_tex != NULL && r_cam != NULL);

    const nmo_level_state_t *rlvl = (const nmo_level_state_t *)nmo_object_get_state(r_lvl);
    ASSERT_EQ(r_ls->id, nmo_ref_runtime_id(&rlvl->level_scene));
    ASSERT_EQ(r_alt->id, nmo_ref_runtime_id(&rlvl->current_scene));
    ASSERT_EQ(2u, rlvl->scene_ids.count);

    const nmo_scene_state_t *ralt = (const nmo_scene_state_t *)nmo_object_get_state(r_alt);
    ASSERT_EQ(r_lvl->id, nmo_ref_runtime_id(&ralt->level));
    ASSERT_EQ(CK_SCENE_USEENVIRONMENTSETTINGS, ralt->environment_settings);
    ASSERT_EQ(0xFF112233u, ralt->background_color);
    ASSERT_EQ(0xFF445566u, ralt->ambient_light_color);
    ASSERT_EQ(2u, ralt->fog_mode);
    ASSERT_EQ(0xFF778899u, ralt->fog_color);
    ASSERT_FLOAT_EQ(12.5f, ralt->fog_start, 1e-5f);
    ASSERT_FLOAT_EQ(250.0f, ralt->fog_end, 1e-5f);
    ASSERT_FLOAT_EQ(0.35f, ralt->fog_density, 1e-5f);
    ASSERT_EQ(r_tex->id, nmo_ref_runtime_id(&ralt->background_texture));
    ASSERT_EQ(r_cam->id, nmo_ref_runtime_id(&ralt->starting_camera));
    ASSERT_NOT_NULL(find_scene_desc(ralt, r_b->id));

    nmo_arena_t *scratch = nmo_arena_create(NULL, 8192u);
    nmo_scene_state_t decoded_ls = {0};
    decode_level_scene_from_doc(file_doc, scratch, &decoded_ls);
    const nmo_scene_object_desc_t *da = find_scene_desc(&decoded_ls, r_a->id);
    const nmo_scene_object_desc_t *dc = find_scene_desc(&decoded_ls, r_c->id);
    ASSERT_NOT_NULL(da);
    ASSERT_NULL(find_scene_desc(&decoded_ls, r_b->id));
    ASSERT_NOT_NULL(dc);
    ASSERT_NE(0u, da->flags & CK_SCENEOBJECT_START_DEACTIVATE);
    ASSERT_NE(0u, dc->flags & CK_SCENEOBJECT_START_LEAVE);
    nmo_scene_vtable.destroy(&decoded_ls, NULL, NULL);
    nmo_arena_destroy(scratch);

    /* Reload into a fresh engine and verify AltScene environment applies on launch. */
    nmo_engine_t *re = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(file_doc, NULL, &re));
    ASSERT_EQ(NMO_OK, nmo_engine_start(re, NMO_ENGINE_START_SCENE_DEFAULT));
    nmo_engine_request_scene(
        re, r_alt->id, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT, CK_SCENEOBJECTRESET_SCENEDEFAULT);
    ASSERT_EQ(NMO_OK, nmo_engine_step(re, 16.0f));
    ASSERT_EQ(r_alt->id, nmo_engine_current_scene(re));
    ASSERT_EQ(r_cam->id, nmo_engine_render_camera(re));

    nmo_engine_destroy(re);
    nmo_document_release(file_doc);
    nmo_document_release(mem_doc);
    fixture_end(&f);
}

TEST(engine_export_scene, live_ic_capture_and_restore_parity_core_classes)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_arena_t *doc_arena = nmo_document_internal_arena(f.document);

    nmo_object_id_t parent_ent = fixture_create(&f, NMO_CID_3DENTITY, "ParentEnt");
    nmo_object_id_t hero_ent = fixture_create(&f, NMO_CID_3DENTITY, "HeroEnt");
    nmo_object_id_t arr_id = fixture_create(&f, NMO_CID_DATAARRAY, "StatsArray");
    nmo_object_id_t curve_id = fixture_create(&f, NMO_CID_CURVE, "PathCurve");
    nmo_object_id_t pt0 = fixture_create(&f, NMO_CID_CURVEPOINT, "Pt0");
    nmo_object_id_t pt1 = fixture_create(&f, NMO_CID_CURVEPOINT, "Pt1");
    nmo_object_id_t sub_beh = fixture_create(&f, NMO_CID_BEHAVIOR, "SubGraph");
    nmo_object_id_t loc_int = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "LocalInt");
    nmo_object_id_t loc_set = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "SettingFloat");
    nmo_object_id_t loc_self = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "MyselfLocal");
    nmo_object_id_t level_scene = fixture_create(&f, NMO_CID_SCENE, "LevelScene");

    nmo_object_id_t loc_curve = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "LocalCurve");
    nmo_object_id_t loc_type = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "LocalType");
    nmo_curve2d_point_t points[] = {{.x = 0, .y = 0.25f}, {.x = 1, .y = 1}};
    nmo_parameterlocal_state_t *curve_param = fixture_state(&f, loc_curve);
    nmo_parameterlocal_set_owner_id(curve_param, sub_beh);
    ASSERT_EQ(NMO_OK, nmo_parameter_set_2d_curve(&curve_param->base, doc_arena, points, 2, 10));
    nmo_parameterlocal_state_t *type_param = fixture_state(&f, loc_type);
    nmo_parameterlocal_set_owner_id(type_param, sub_beh);
    type_param->base.type_guid = CKPGUID_PARAMETERTYPE;
    type_param->base.mode = CKPARAM_MODE_BUFFER;
    type_param->base.has_state = true;
    const nmo_guid_t float_guid = CKPGUID_FLOAT;
    ASSERT_EQ(NMO_OK, nmo_array_resize(&type_param->base.buffer_data, sizeof(float_guid)));
    memcpy(type_param->base.buffer_data.data, &float_guid, sizeof(float_guid));

    /* Wire SubGraph and its locals under f.script_id. */
    nmo_behavior_state_t *root_beh = (nmo_behavior_state_t *)fixture_state(&f, f.script_id);
    nmo_behavior_state_t *sub_s = (nmo_behavior_state_t *)fixture_state(&f, sub_beh);
    sub_s->flags = 0u;
    sub_s->behavior_type = CKBEHAVIORTYPE_BEHAVIOR;
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&sub_s->local_parameters, loc_curve, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&sub_s->local_parameters, loc_type, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_beh->sub_behaviors, sub_beh, NULL));

    nmo_parameterlocal_state_t *pl_int = (nmo_parameterlocal_state_t *)fixture_state(&f, loc_int);
    nmo_parameterlocal_set_owner_id(pl_int, sub_beh);
    pl_int->base.type_guid = CKPGUID_INT;
    pl_int->base.has_state = true;
    pl_int->base.mode = CKPARAM_MODE_BUFFER;
    ASSERT_EQ(NMO_OK, nmo_array_resize(&pl_int->base.buffer_data, sizeof(int32_t)));
    int32_t init_i = 11;
    memcpy(pl_int->base.buffer_data.data, &init_i, sizeof(init_i));

    nmo_parameterlocal_state_t *pl_set = (nmo_parameterlocal_state_t *)fixture_state(&f, loc_set);
    nmo_parameterlocal_set_owner_id(pl_set, sub_beh);
    pl_set->is_setting = 1u;
    pl_set->base.type_guid = CKPGUID_FLOAT;
    pl_set->base.has_state = true;
    pl_set->base.mode = CKPARAM_MODE_BUFFER;
    ASSERT_EQ(NMO_OK, nmo_array_resize(&pl_set->base.buffer_data, sizeof(float)));
    float init_f = 1.5f;
    memcpy(pl_set->base.buffer_data.data, &init_f, sizeof(init_f));
    nmo_object_repository_find_by_id(f.repo, loc_set)->flags |= CK_PARAMETEROUT_SETTINGS;

    nmo_parameterlocal_state_t *pl_self = (nmo_parameterlocal_state_t *)fixture_state(&f, loc_self);
    nmo_parameterlocal_set_owner_id(pl_self, sub_beh);
    pl_self->is_myself = 1u;
    pl_self->base.type_guid = CKPGUID_3DENTITY;
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&sub_s->local_parameters, loc_int, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&sub_s->local_parameters, loc_set, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&sub_s->local_parameters, loc_self, NULL));

    /* Configure DataArray columns. */
    nmo_dataarray_state_t *arr_s = (nmo_dataarray_state_t *)fixture_state(&f, arr_id);
    arr_s->column_count = 5u;
    arr_s->column_formats = (nmo_dataarray_column_format_t *)nmo_arena_alloc(
        doc_arena, 5u * sizeof(nmo_dataarray_column_format_t),
        _Alignof(nmo_dataarray_column_format_t));
    arr_s->column_formats[0] = (nmo_dataarray_column_format_t){
        .name = "I", .type = CKARRAYTYPE_INT,
    };
    arr_s->column_formats[1] = (nmo_dataarray_column_format_t){
        .name = "F", .type = CKARRAYTYPE_FLOAT,
    };
    arr_s->column_formats[2] = (nmo_dataarray_column_format_t){
        .name = "S", .type = CKARRAYTYPE_STRING,
    };
    arr_s->column_formats[3] = (nmo_dataarray_column_format_t){
        .name = "O", .type = CKARRAYTYPE_OBJECT,
    };
    arr_s->column_formats[4] = (nmo_dataarray_column_format_t){
        .name = "P", .type = CKARRAYTYPE_PARAMETER, .parameter_type_guid = CKPGUID_INT,
    };

    /* Configure Curve + CurvePoints. */
    nmo_curve_state_t *cs = (nmo_curve_state_t *)fixture_state(&f, curve_id);
    cs->opened = 1u;
    cs->step_count = 12u;
    cs->fitting_coeff = 0.25f;
    cs->control_point_count = 2u;
    cs->control_point_ids = (nmo_ref_t *)nmo_arena_alloc(
        doc_arena, 2u * sizeof(nmo_ref_t), _Alignof(nmo_ref_t));
    cs->control_point_ids[0] = nmo_ref_from_id(pt0);
    cs->control_point_ids[1] = nmo_ref_from_id(pt1);
    cs->has_curve_data = 1u;
    nmo_curvepoint_state_t *cp0 = (nmo_curvepoint_state_t *)fixture_state(&f, pt0);
    nmo_curvepoint_state_t *cp1 = (nmo_curvepoint_state_t *)fixture_state(&f, pt1);
    cp0->curve = nmo_ref_from_id(curve_id);
    cp1->curve = nmo_ref_from_id(curve_id);
    cp0->has_default_data = 1u;
    cp1->has_default_data = 1u;

    const nmo_object_id_t members[] = {
        parent_ent, hero_ent, arr_id, curve_id, pt0, pt1, f.owner_id, f.script_id,
    };
    install_level_with_scenes(&f, level_scene, members, NULL, NULL, 8u, NULL, 0u, NULL);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));

    /* Set desired IC states and capture runtime ICs. */
    float ic_mat[16];
    set_identity_at_x(ic_mat, 15.0f);
    ASSERT_TRUE(eng_entity_set_parent(
        f.engine, eng_entity_index(f.engine, hero_ent),
        eng_entity_index(f.engine, parent_ent), false));
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, hero_ent, ic_mat, true));
    nmo_engine_object_set_visible(f.engine, hero_ent, false);
    nmo_engine_save_initial_condition(f.engine, hero_ent);

    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, arr_id, -1, NULL));
    const float ic_flt_val = 3.25f;
    uint32_t ic_flt_bits = 0u;
    memcpy(&ic_flt_bits, &ic_flt_val, sizeof(ic_flt_bits));
    nmo_engine_cell_t c_int = {.type = CKARRAYTYPE_INT, .value = 77u};
    nmo_engine_cell_t c_flt = {.type = CKARRAYTYPE_FLOAT, .value = ic_flt_bits};
    nmo_engine_cell_t c_str = {.type = CKARRAYTYPE_STRING, .text = "ic-row"};
    nmo_engine_cell_t c_obj = {.type = CKARRAYTYPE_OBJECT, .value = hero_ent};
    int32_t ic_pcell = 555;
    nmo_engine_cell_t c_prm = {
        .type = CKARRAYTYPE_PARAMETER, .data = &ic_pcell, .size = sizeof(ic_pcell),
    };
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, arr_id, 0, 0, &c_int));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, arr_id, 0, 1, &c_flt));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, arr_id, 0, 2, &c_str));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, arr_id, 0, 3, &c_obj));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, arr_id, 0, 4, &c_prm));
    nmo_engine_save_initial_condition(f.engine, arr_id);

    int32_t ic_loc_i = 420;
    float ic_loc_f = 6.75f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(
        f.engine, loc_int, &ic_loc_i, sizeof(ic_loc_i)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(
        f.engine, loc_set, &ic_loc_f, sizeof(ic_loc_f)));
    nmo_engine_save_initial_condition(f.engine, f.script_id);

    const nmo_engine_curve_properties_t ic_cp = {
        .opened = 0, .step_count = 24, .fitting_coeff = 0.8f,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_curve_set_properties(f.engine, curve_id, &ic_cp));
    nmo_engine_save_initial_condition(f.engine, curve_id);

    const nmo_engine_curve_point_properties_t ic_pt = {
        .bias = 0.4f, .tension = -0.3f, .continuity = 0.6f, .linear = 1,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_curve_point_set_properties(f.engine, pt0, &ic_pt));
    nmo_engine_save_initial_condition(f.engine, pt0);

    /* Mutate all live values away from their captured ICs before exporting. */
    const uint32_t invalid_type = UINT32_MAX;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, loc_type, &invalid_type, sizeof(invalid_type)));
    points[0].y = 0.75f;
    nmo_parameter_state_t changed_curve = {0};
    ASSERT_EQ(NMO_OK, nmo_parameter_set_2d_curve(&changed_curve, doc_arena, points, 2, 10));
    uint8_t *curve_value = NULL;
    uint32_t curve_size = 0;
    ASSERT_TRUE(eng_curve_value(f.engine->host_allocator, &changed_curve, &curve_value, &curve_size));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, loc_curve, curve_value, curve_size));

    float live_mat[16];
    set_identity_at_x(live_mat, 999.0f);
    ASSERT_TRUE(eng_entity_set_parent(
        f.engine, eng_entity_index(f.engine, hero_ent), -1, false));
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, hero_ent, live_mat, true));
    nmo_engine_object_set_visible(f.engine, hero_ent, true);

    nmo_engine_cell_t mut_int = {.type = CKARRAYTYPE_INT, .value = (uint32_t)-1};
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, arr_id, 0, 0, &mut_int));
    int32_t live_loc_i = -99;
    float live_loc_f = -2.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(
        f.engine, loc_int, &live_loc_i, sizeof(live_loc_i)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(
        f.engine, loc_set, &live_loc_f, sizeof(live_loc_f)));
    const nmo_engine_curve_properties_t mut_cp = {
        .opened = 1, .step_count = 4, .fitting_coeff = 0.1f,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_curve_set_properties(f.engine, curve_id, &mut_cp));
    const nmo_engine_curve_point_properties_t mut_pt = {
        .bias = 0.0f, .tension = 0.0f, .continuity = 0.0f, .linear = 0,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_curve_point_set_properties(f.engine, pt0, &mut_pt));

    nmo_document_t *mem_doc = NULL, *file_doc = NULL;
    export_save_and_reload(
        f.engine, f.ctx, NULL, "test_engine_export_scene_core_ic.nmo",
        &mem_doc, &file_doc, NULL);

    /* Verify live state in exported .nmo reflects mutated runtime values (not IC). */
    nmo_object_t *doc_hero = find_obj(file_doc, "HeroEnt", NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(doc_hero);
    const nmo_3dentity_state_t *doc_hero_s =
        (const nmo_3dentity_state_t *)nmo_object_get_state(doc_hero);
    ASSERT_FLOAT_EQ(999.0f, doc_hero_s->world_matrix[12], 1e-4f);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_ref_runtime_id(&doc_hero_s->parent));

    nmo_engine_t *re = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(file_doc, NULL, &re));
    ASSERT_EQ(NMO_OK, nmo_engine_start(re, NMO_ENGINE_START_SCENE_DEFAULT));

    nmo_object_id_t r_parent = nmo_engine_object_named(re, "ParentEnt", NMO_CID_3DENTITY);
    nmo_object_id_t r_hero = nmo_engine_object_named(re, "HeroEnt", NMO_CID_3DENTITY);
    nmo_object_id_t r_arr = nmo_engine_object_named(re, "StatsArray", NMO_CID_DATAARRAY);
    nmo_object_id_t r_curve = nmo_engine_object_named(re, "PathCurve", NMO_CID_CURVE);
    nmo_object_id_t r_pt0 = nmo_engine_object_named(re, "Pt0", NMO_CID_CURVEPOINT);
    nmo_object_id_t r_script = nmo_engine_object_named(re, "Script", NMO_CID_BEHAVIOR);
    nmo_object_id_t r_loc_i = nmo_engine_object_named(re, "LocalInt", NMO_CID_PARAMETERLOCAL);
    nmo_object_id_t r_loc_f = nmo_engine_object_named(re, "SettingFloat", NMO_CID_PARAMETERLOCAL);
    ASSERT_TRUE(r_parent != 0u && r_hero != 0u && r_arr != 0u && r_curve != 0u &&
                r_pt0 != 0u && r_script != 0u && r_loc_i != 0u && r_loc_f != 0u);

    /* Engine start auto-restored ICs; mutate HeroEnt again and verify explicit restore too. */
    float got_m[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(re, r_hero, got_m));
    ASSERT_FLOAT_EQ(15.0f, got_m[12], 1e-4f);
    set_identity_at_x(got_m, 500.0f);
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(re, r_hero, got_m, true));
    ASSERT_TRUE(eng_entity_set_parent(re, eng_entity_index(re, r_hero), -1, false));
    nmo_engine_object_set_visible(re, r_hero, true);

    /* Restore each IC and verify exact parity with the captured IC snapshot. */
    nmo_engine_restore_initial_condition(re, r_hero);
    ASSERT_TRUE(nmo_engine_entity_world_matrix(re, r_hero, got_m));
    ASSERT_FLOAT_EQ(15.0f, got_m[12], 1e-4f);
    ASSERT_EQ(r_parent, nmo_engine_entity_parent(re, r_hero));
    ASSERT_FALSE(nmo_engine_object_is_visible(re, r_hero));

    nmo_engine_restore_initial_condition(re, r_arr);
    nmo_engine_cell_t out_c = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(re, r_arr, 0, 0, &out_c));
    ASSERT_EQ(77u, out_c.value);
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(re, r_arr, 0, 1, &out_c));
    float got_flt = 0.0f;
    memcpy(&got_flt, &out_c.value, sizeof(got_flt));
    ASSERT_FLOAT_EQ(3.25f, got_flt, 1e-5f);
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(re, r_arr, 0, 2, &out_c));
    ASSERT_STR_EQ("ic-row", out_c.text);
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(re, r_arr, 0, 3, &out_c));
    ASSERT_EQ(r_hero, out_c.value);
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(re, r_arr, 0, 4, &out_c));
    int32_t got_pcell = 0;
    ASSERT_EQ(sizeof(got_pcell), out_c.size);
    memcpy(&got_pcell, out_c.data, sizeof(got_pcell));
    ASSERT_EQ(555, got_pcell);

    const nmo_behavior_state_t *projected_sub = find_obj(mem_doc, "SubGraph", NMO_CID_BEHAVIOR)->state;
    ASSERT_EQ(CKBEHAVIORTYPE_BEHAVIOR, projected_sub->behavior_type);
    /* Modern files encode a graph's kind in the flags. Older files store behavior_type. */
    const nmo_behavior_state_t *saved_sub = find_obj(file_doc, "SubGraph", NMO_CID_BEHAVIOR)->state;
    ASSERT_EQ(0u, saved_sub->flags & (CKBEHAVIOR_SCRIPT | CKBEHAVIOR_BUILDINGBLOCK));
    const nmo_parameterlocal_state_t *saved_type = find_obj(file_doc, "LocalType", NMO_CID_PARAMETERLOCAL)->state;
    nmo_guid_t exported_guid;
    ASSERT_EQ(sizeof(exported_guid), saved_type->base.buffer_data.count);
    memcpy(&exported_guid, saved_type->base.buffer_data.data, sizeof(exported_guid));
    ASSERT_TRUE(nmo_guid_is_null(exported_guid));

    const void *pdata = NULL;
    size_t psize = 0u;
    nmo_object_id_t r_curve_param = nmo_engine_object_named(re, "LocalCurve", NMO_CID_PARAMETERLOCAL);
    const nmo_curve2d_point_t *saved_points = NULL;
    uint32_t saved_count = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(re, r_curve_param, curve_value, curve_size));
    eng_storage_free(f.engine->host_allocator, curve_value);
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(re, r_curve_param, &pdata, &psize, NULL));
    ASSERT_TRUE(eng_curve2d_points(pdata, psize, &saved_points, &saved_count, NULL));
    ASSERT_EQ(2u, saved_count);
    ASSERT_FLOAT_EQ(0.75f, saved_points[0].y, 1e-5f);
    nmo_engine_restore_initial_condition(re, r_script);
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(re, r_curve_param, &pdata, &psize, NULL));
    ASSERT_TRUE(eng_curve2d_points(pdata, psize, &saved_points, &saved_count, NULL));
    ASSERT_EQ(2u, saved_count);
    ASSERT_FLOAT_EQ(0.25f, saved_points[0].y, 1e-5f);
    int32_t got_li = 0;
    float got_lf = 0.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(re, r_loc_i, &pdata, &psize, NULL));
    ASSERT_EQ(sizeof(got_li), psize);
    memcpy(&got_li, pdata, sizeof(got_li));
    ASSERT_EQ(420, got_li);
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(re, r_loc_f, &pdata, &psize, NULL));
    ASSERT_EQ(sizeof(got_lf), psize);
    memcpy(&got_lf, pdata, sizeof(got_lf));
    ASSERT_FLOAT_EQ(6.75f, got_lf, 1e-5f);

    nmo_engine_restore_initial_condition(re, r_curve);
    nmo_engine_curve_properties_t got_cp = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_curve_get_properties(re, r_curve, &got_cp));
    ASSERT_EQ(0, got_cp.opened);
    ASSERT_EQ(24, got_cp.step_count);
    ASSERT_FLOAT_EQ(0.8f, got_cp.fitting_coeff, 1e-5f);

    nmo_engine_restore_initial_condition(re, r_pt0);
    nmo_engine_curve_point_properties_t got_pt = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_curve_point_get_properties(re, r_pt0, &got_pt));
    ASSERT_FLOAT_EQ(0.4f, got_pt.bias, 1e-5f);
    ASSERT_FLOAT_EQ(-0.3f, got_pt.tension, 1e-5f);
    ASSERT_FLOAT_EQ(0.6f, got_pt.continuity, 1e-5f);
    ASSERT_EQ(1, got_pt.linear);

    nmo_engine_destroy(re);
    nmo_document_release(file_doc);
    nmo_document_release(mem_doc);
    fixture_end(&f);
}

TEST(engine_export_scene, domain_kinds_ic_serialization_all_seven_kinds)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_arena_t *doc_arena = nmo_document_internal_arena(f.document);

    nmo_object_id_t spacer = fixture_create(&f, NMO_CID_3DENTITY, "DummyShift");
    nmo_object_id_t target_a = fixture_create(&f, NMO_CID_3DENTITY, "TargetA");
    nmo_object_id_t target_b = fixture_create(&f, NMO_CID_3DENTITY, "TargetB");
    nmo_object_id_t tex_a = fixture_create(&f, NMO_CID_TEXTURE, "TexA");
    nmo_object_id_t cam_id = fixture_create(&f, NMO_CID_TARGETCAMERA, "HeroCam");
    nmo_object_id_t light_id = fixture_create(&f, NMO_CID_TARGETLIGHT, "HeroLight");
    nmo_object_id_t mat_id = fixture_create(&f, NMO_CID_MATERIAL, "HeroMat");
    nmo_object_id_t sp3d_id = fixture_create(&f, NMO_CID_SPRITE3D, "HeroSprite3D");
    nmo_object_id_t e2d_parent = fixture_create(&f, NMO_CID_2DENTITY, "HudParent");
    nmo_object_id_t e2d_id = fixture_create(&f, NMO_CID_2DENTITY, "HudChild");
    nmo_object_id_t anim_id = fixture_create(&f, NMO_CID_KEYEDANIMATION, "HeroAnim");
    nmo_object_id_t oa_id = fixture_create(&f, NMO_CID_OBJECTANIMATION, "HeroObjAnim");
    nmo_object_id_t grid_id = fixture_create(&f, NMO_CID_GRID, "HeroGrid");
    nmo_object_id_t layer_id = fixture_create(&f, NMO_CID_LAYER, "NavLayer");
    nmo_object_id_t level_scene = fixture_create(&f, NMO_CID_SCENE, "LevelScene");

    nmo_objectanimation_state_t *oas = (nmo_objectanimation_state_t *)fixture_state(&f, oa_id);
    oas->entity = nmo_ref_from_id(target_a);
    oas->length = 100.0f;
    oas->format = CKOBJANIM_FORMAT_NEWDATA;
    nmo_keyedanimation_state_t *kas = (nmo_keyedanimation_state_t *)fixture_state(&f, anim_id);
    kas->base.length = 100.0f;
    kas->animation_count = 1u;
    kas->animation_ids = (nmo_ref_t *)nmo_arena_alloc(
        doc_arena, sizeof(nmo_ref_t), _Alignof(nmo_ref_t));
    kas->animation_ids[0] = nmo_ref_from_id(oa_id);

    nmo_grid_state_t *gs = (nmo_grid_state_t *)fixture_state(&f, grid_id);
    gs->width = 2;
    gs->length = 2;
    gs->priority = 1;
    gs->has_grid_data = 1u;
    const nmo_grid_layer_t gl = {.ref = nmo_ref_from_id(layer_id), .chunk = NULL};
    ASSERT_EQ(NMO_OK, nmo_array_append(&gs->layers, &gl));
    nmo_layer_state_t *ls = (nmo_layer_state_t *)fixture_state(&f, layer_id);
    ls->has_layer_data = 1u;
    ls->grid = nmo_ref_from_id(grid_id);
    const int32_t init_sq[4] = {1, 2, 3, 4};
    ls->square_data = nmo_arena_alloc(doc_arena, sizeof(init_sq), _Alignof(int32_t));
    memcpy(ls->square_data, init_sq, sizeof(init_sq));
    ls->square_data_size = sizeof(init_sq);
    ls->has_square_data = 1u;

    const nmo_object_id_t members[] = {
        target_a, target_b, cam_id, light_id, mat_id, sp3d_id,
        e2d_parent, e2d_id, anim_id, grid_id,
    };
    install_level_with_scenes(&f, level_scene, members, NULL, NULL, 10u, NULL, 0u, NULL);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));

    /* Set IC values across all 7 domain kinds and save runtime ICs. */
    ASSERT_TRUE(nmo_engine_camera_set_fov(f.engine, cam_id, 0.9f));
    ASSERT_TRUE(nmo_engine_camera_set_target(f.engine, cam_id, target_a));
    nmo_engine_camera_set_clipping(f.engine, cam_id, 0.5f, 400.0f);
    nmo_engine_save_initial_condition(f.engine, cam_id);

    const nmo_color_t ic_lcol = {0.2f, 0.4f, 0.8f, 1.0f};
    const float ic_lrange = 75.0f;
    ASSERT_TRUE(nmo_engine_light_write(f.engine, light_id, NMO_ENGINE_LIGHT_COLOR,
                                       &ic_lcol, sizeof(ic_lcol)));
    ASSERT_TRUE(nmo_engine_light_write(f.engine, light_id, NMO_ENGINE_LIGHT_RANGE,
                                       &ic_lrange, sizeof(ic_lrange)));
    ASSERT_TRUE(nmo_engine_light_set_target(f.engine, light_id, target_b));
    nmo_engine_save_initial_condition(f.engine, light_id);

    ASSERT_TRUE(nmo_engine_material_prepare(f.engine, mat_id));
    const nmo_color_t ic_mdiff = {0.9f, 0.1f, 0.2f, 0.75f};
    nmo_engine_material_set_color(f.engine, mat_id, NMO_ENGINE_MATERIAL_DIFFUSE, &ic_mdiff, false);
    nmo_engine_material_set_power(f.engine, mat_id, 32.0f);
    ASSERT_TRUE(nmo_engine_material_set_texture(f.engine, mat_id, tex_a));
    ASSERT_TRUE(nmo_engine_material_set_texgen(f.engine, mat_id, 2, target_a));
    nmo_engine_save_initial_condition(f.engine, mat_id);

    ASSERT_TRUE(nmo_engine_sprite3d_set_size(f.engine, sp3d_id, (nmo_vector2_t){4.5f, 2.5f}));
    ASSERT_TRUE(nmo_engine_sprite3d_set_material(f.engine, sp3d_id, mat_id));
    nmo_engine_sprite3d_set_offset(f.engine, sp3d_id, (nmo_vector2_t){0.25f, -0.5f});
    nmo_engine_sprite3d_set_mode(f.engine, sp3d_id, 3u);
    nmo_engine_save_initial_condition(f.engine, sp3d_id);

    ASSERT_TRUE(nmo_engine_entity2d_set_rect(
        f.engine, e2d_id, (nmo_rect_t){10.0f, 20.0f, 110.0f, 70.0f}));
    ASSERT_TRUE(nmo_engine_entity2d_set_z_order(f.engine, e2d_id, 9));
    ASSERT_TRUE(nmo_engine_entity2d_set_parent(f.engine, e2d_id, e2d_parent));
    nmo_engine_save_initial_condition(f.engine, e2d_id);

    ASSERT_TRUE(nmo_engine_animation_set_step(f.engine, anim_id, 0.4f));
    nmo_engine_save_initial_condition(f.engine, anim_id);

    eng_grid_t *grid_rt = eng_grid(f.engine, grid_id);
    ASSERT_NOT_NULL(grid_rt);
    int32_t ltype = eng_grid_type_from_name(f.engine, "NavLayer");
    ASSERT_TRUE(ltype > 0);
    eng_layer_t *layer_rt = eng_grid_layer(f.engine, grid_rt, ltype);
    ASSERT_NOT_NULL(layer_rt);
    eng_layer_set_value(grid_rt, layer_rt, 1, 0, 99);
    nmo_engine_save_initial_condition(f.engine, grid_id);

    /* Mutate all live values away from IC and destroy spacer to force ID shift. */
    ASSERT_TRUE(nmo_engine_camera_set_fov(f.engine, cam_id, 1.5f));
    ASSERT_TRUE(nmo_engine_camera_set_target(f.engine, cam_id, target_b));
    const float mut_lrange = 10.0f;
    ASSERT_TRUE(nmo_engine_light_write(f.engine, light_id, NMO_ENGINE_LIGHT_RANGE,
                                       &mut_lrange, sizeof(mut_lrange)));
    ASSERT_TRUE(nmo_engine_light_set_target(f.engine, light_id, 0u));
    nmo_engine_material_set_power(f.engine, mat_id, 2.0f);
    ASSERT_TRUE(nmo_engine_material_set_texgen(f.engine, mat_id, 1, target_b));
    ASSERT_TRUE(nmo_engine_sprite3d_set_size(f.engine, sp3d_id, (nmo_vector2_t){1.0f, 1.0f}));
    ASSERT_TRUE(nmo_engine_entity2d_set_rect(
        f.engine, e2d_id, (nmo_rect_t){0.0f, 0.0f, 5.0f, 5.0f}));
    ASSERT_TRUE(nmo_engine_animation_set_step(f.engine, anim_id, 0.9f));
    eng_layer_set_value(grid_rt, layer_rt, 1, 0, 5);
    nmo_engine_destroy_object(f.engine, spacer);

    nmo_document_t *mem_doc = NULL, *file_doc = NULL;
    export_save_and_reload(
        f.engine, f.ctx, NULL, "test_engine_export_scene_domains_ic.nmo",
        &mem_doc, &file_doc, NULL);

    /* Inspect serialized IC chunks directly for 2dEntity, Animation, and Grid. */
    nmo_arena_t *scratch = nmo_arena_create(NULL, 16384u);
    nmo_scene_state_t dec_ls = {0};
    decode_level_scene_from_doc(file_doc, scratch, &dec_ls);

    nmo_object_t *r_e2d = find_obj(file_doc, "HudChild", NMO_CID_2DENTITY);
    nmo_object_t *r_e2dp = find_obj(file_doc, "HudParent", NMO_CID_2DENTITY);
    nmo_object_t *r_anim = find_obj(file_doc, "HeroAnim", NMO_CID_KEYEDANIMATION);
    nmo_object_t *r_grid = find_obj(file_doc, "HeroGrid", NMO_CID_GRID);
    nmo_object_t *r_layer = find_obj(file_doc, "NavLayer", NMO_CID_LAYER);
    ASSERT_TRUE(r_e2d != NULL && r_e2dp != NULL && r_anim != NULL &&
                r_grid != NULL && r_layer != NULL);

    nmo_deserialize_context_t dctx = nmo_deserialize_context_create(scratch, NULL, NULL, 0u);
    const nmo_scene_object_desc_t *d2d = find_scene_desc(&dec_ls, r_e2d->id);
    ASSERT_TRUE(d2d != NULL && d2d->initial_value != NULL);
    ASSERT_EQ(0u, d2d->initial_value->chunk_options & NMO_CHUNK_OPTION_FILE);
    nmo_chunk_t *c2d = nmo_chunk_clone(d2d->initial_value, scratch);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c2d));
    nmo_2dentity_state_t s2d = {0};
    ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(&s2d, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_2dentity_deserialize(&s2d, c2d, NULL, &dctx));
    ASSERT_FLOAT_EQ(10.0f, s2d.rect.left, 1e-4f);
    ASSERT_FLOAT_EQ(110.0f, s2d.rect.right, 1e-4f);
    ASSERT_EQ(9, s2d.z_order);
    ASSERT_EQ(r_e2dp->id, nmo_ref_runtime_id(&s2d.parent));
    nmo_2dentity_vtable.destroy(&s2d, NULL, NULL);

    const nmo_scene_object_desc_t *danim = find_scene_desc(&dec_ls, r_anim->id);
    ASSERT_TRUE(danim != NULL && danim->initial_value != NULL);
    ASSERT_EQ(0u, danim->initial_value->chunk_options & NMO_CHUNK_OPTION_FILE);
    nmo_chunk_t *canim = nmo_chunk_clone(danim->initial_value, scratch);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(canim));
    nmo_animation_state_t sanim = {0};
    ASSERT_EQ(NMO_OK, nmo_animation_vtable.create(&sanim, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_animation_deserialize(&sanim, canim, NULL, &dctx));
    ASSERT_FLOAT_EQ(0.4f, sanim.current_step, 1e-4f);
    nmo_animation_vtable.destroy(&sanim, NULL, NULL);

    const nmo_scene_object_desc_t *dgrid = find_scene_desc(&dec_ls, r_grid->id);
    ASSERT_TRUE(dgrid != NULL && dgrid->initial_value != NULL);
    ASSERT_EQ(0u, dgrid->initial_value->chunk_options & NMO_CHUNK_OPTION_FILE);
    nmo_chunk_t *cgrid = nmo_chunk_clone(dgrid->initial_value, scratch);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(cgrid));
    nmo_grid_state_t sgrid = {0};
    ASSERT_EQ(NMO_OK, nmo_grid_vtable.create(&sgrid, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_grid_deserialize(&sgrid, cgrid, NULL, &dctx));
    ASSERT_EQ(1u, sgrid.layers.count);
    const nmo_grid_layer_t *sgl = NMO_ARRAY_DATA(nmo_grid_layer_t, &sgrid.layers);
    ASSERT_EQ(r_layer->id, nmo_ref_runtime_id(&sgl[0].ref));
    ASSERT_NOT_NULL(sgl[0].chunk);
    nmo_chunk_t *clayer = nmo_chunk_clone(sgl[0].chunk, scratch);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(clayer));
    nmo_layer_state_t slayer = {0};
    ASSERT_EQ(NMO_OK, nmo_layer_vtable.create(&slayer, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_layer_deserialize(&slayer, clayer, NULL, &dctx));
    ASSERT_TRUE(slayer.has_square_data && slayer.square_data_size == 4u * sizeof(int32_t));
    ASSERT_EQ(99, ((const int32_t *)slayer.square_data)[1]);
    nmo_layer_vtable.destroy(&slayer, NULL, NULL);
    nmo_grid_vtable.destroy(&sgrid, NULL, NULL);
    nmo_scene_vtable.destroy(&dec_ls, NULL, NULL);
    nmo_arena_destroy(scratch);

    /* Verify live HeroMat in exported file kept live power (2.0) & wasn't clobbered by IC. */
    nmo_object_t *doc_mat = find_obj(file_doc, "HeroMat", NMO_CID_MATERIAL);
    ASSERT_NOT_NULL(doc_mat);
    const nmo_material_state_t *doc_mat_s =
        (const nmo_material_state_t *)nmo_object_get_state(doc_mat);
    ASSERT_FLOAT_EQ(2.0f, doc_mat_s->power, 1e-4f);

    /* Reload into a fresh engine and verify restored IC parity across domain kinds. */
    nmo_engine_t *re = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(file_doc, NULL, &re));
    ASSERT_EQ(NMO_OK, nmo_engine_start(re, NMO_ENGINE_START_SCENE_DEFAULT));

    nmo_object_id_t r_ta = nmo_engine_object_named(re, "TargetA", NMO_CID_3DENTITY);
    nmo_object_id_t r_tb = nmo_engine_object_named(re, "TargetB", NMO_CID_3DENTITY);
    nmo_object_id_t r_cam = nmo_engine_object_named(re, "HeroCam", NMO_CID_TARGETCAMERA);
    nmo_object_id_t r_lgt = nmo_engine_object_named(re, "HeroLight", NMO_CID_TARGETLIGHT);
    nmo_object_id_t r_mat = nmo_engine_object_named(re, "HeroMat", NMO_CID_MATERIAL);
    nmo_object_id_t r_sp3 = nmo_engine_object_named(re, "HeroSprite3D", NMO_CID_SPRITE3D);
    nmo_object_id_t r_tex = nmo_engine_object_named(re, "TexA", NMO_CID_TEXTURE);
    ASSERT_TRUE(r_ta != 0u && r_tb != 0u && r_cam != 0u && r_lgt != 0u &&
                r_mat != 0u && r_sp3 != 0u && r_tex != 0u);

    nmo_engine_restore_initial_condition(re, r_cam);
    float fov = 0.0f;
    ASSERT_TRUE(nmo_engine_camera_fov(re, r_cam, &fov));
    ASSERT_FLOAT_EQ(0.9f, fov, 1e-4f);
    ASSERT_EQ(r_ta, nmo_engine_camera_target(re, r_cam));

    nmo_engine_restore_initial_condition(re, r_lgt);
    nmo_engine_light_settings_t got_l = {0};
    ASSERT_TRUE(nmo_engine_light_get(re, r_lgt, &got_l));
    ASSERT_FLOAT_EQ(75.0f, got_l.range, 1e-4f);
    ASSERT_FLOAT_EQ(0.8f, got_l.color.b, 1e-4f);
    ASSERT_EQ(r_tb, got_l.target);

    nmo_engine_restore_initial_condition(re, r_mat);
    nmo_engine_material_t restored_m = {0};
    ASSERT_TRUE(nmo_engine_material(re, r_mat, &restored_m));
    ASSERT_FLOAT_EQ(32.0f, restored_m.power, 1e-4f);
    ASSERT_FLOAT_EQ(0.9f, restored_m.diffuse[0], 1.0f / 255.0f);
    ASSERT_EQ(r_tex, restored_m.texture);

    nmo_engine_restore_initial_condition(re, r_sp3);
    nmo_vector2_t sp3_size = {0.0f, 0.0f};
    nmo_object_id_t sp3_mat = 0u;
    ASSERT_TRUE(nmo_engine_sprite3d_get(re, r_sp3, &sp3_size, &sp3_mat));
    ASSERT_FLOAT_EQ(4.5f, sp3_size.x, 1e-4f);
    ASSERT_FLOAT_EQ(2.5f, sp3_size.y, 1e-4f);
    ASSERT_EQ(r_mat, sp3_mat);

    nmo_engine_destroy(re);
    nmo_document_release(file_doc);
    nmo_document_release(mem_doc);
    fixture_end(&f);
}

TEST(engine_export_scene, untouched_file_ic_preservation_id_shift_and_non_resurrection)
{
    engine_fixture_t f;
    fixture_begin(&f);

    nmo_object_id_t spacer = fixture_create(&f, NMO_CID_3DENTITY, "ShiftSpacer");
    nmo_object_id_t parent_ent = fixture_create(&f, NMO_CID_3DENTITY, "KeepParent");
    nmo_object_id_t unmodeled_mesh = fixture_create(&f, NMO_CID_MESH, "UntouchedMesh");
    nmo_object_id_t file_ic_ent = fixture_create(&f, NMO_CID_3DENTITY, "FileIcEnt");
    nmo_object_id_t readded_ent = fixture_create(&f, NMO_CID_3DENTITY, "ReaddedEnt");
    nmo_object_id_t level_scene = fixture_create(&f, NMO_CID_SCENE, "LevelScene");
    nmo_object_id_t dormant_scene = fixture_create(&f, NMO_CID_SCENE, "DormantScene");

    /* Build untouched file_ic chunks referencing parent_ent to verify ID shift remapping. */
    nmo_mesh_state_t mesh_ic_state;
    memset(&mesh_ic_state, 0, sizeof(mesh_ic_state));
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&mesh_ic_state, NULL, NULL));
    mesh_ic_state.beobject.base.base.visibility_flags = 0u; /* hidden in mesh IC */
    nmo_chunk_t *mesh_ic = NULL;
    make_nonfile_ic(&f, NMO_CID_MESH, &mesh_ic_state, &nmo_mesh_vtable, &mesh_ic);
    nmo_mesh_vtable.destroy(&mesh_ic_state, NULL, NULL);

    nmo_3dentity_state_t ent_ic_state = *(nmo_3dentity_state_t *)fixture_state(&f, file_ic_ent);
    set_identity_at_x(ent_ic_state.world_matrix, 88.0f);
    ent_ic_state.parent = nmo_ref_from_id(parent_ent);
    ent_ic_state.has_entityndata_chunk = 1u;
    nmo_chunk_t *ent_ic = NULL, *readded_ic = NULL, *dormant_ic = NULL;
    make_nonfile_ic(&f, NMO_CID_3DENTITY, &ent_ic_state, &nmo_3dentity_vtable, &ent_ic);
    make_nonfile_ic(&f, NMO_CID_3DENTITY, &ent_ic_state, &nmo_3dentity_vtable, &readded_ic);
    make_nonfile_ic(&f, NMO_CID_3DENTITY, &ent_ic_state, &nmo_3dentity_vtable, &dormant_ic);

    nmo_scene_state_t *dorm = (nmo_scene_state_t *)fixture_state(&f, dormant_scene);
    nmo_scene_object_desc_t *dd = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&dorm->object_descs, 1u, (void **)&dd));
    dd[0] = (nmo_scene_object_desc_t){
        .ref = nmo_ref_from_id(file_ic_ent),
        .initial_value = dormant_ic,
        .flags = CK_SCENEOBJECT_START_ACTIVATE,
    };

    const nmo_object_id_t members[] = {parent_ent, unmodeled_mesh, file_ic_ent, readded_ent};
    nmo_chunk_t *const ics[] = {NULL, mesh_ic, ent_ic, readded_ic};
    const nmo_object_id_t extras[] = {dormant_scene};
    nmo_object_id_t level_id = 0u;
    install_level_with_scenes(
        &f, level_scene, members, ics, NULL, 4u, extras, 1u, &level_id);
    dorm->level = nmo_ref_from_id(level_id);

    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));

    /* Remove and re-add readded_ent without saving a new IC; add a dynamic Sprite3D. */
    nmo_engine_scene_set_membership(f.engine, level_scene, readded_ent, false, false);
    nmo_engine_scene_set_membership(f.engine, level_scene, readded_ent, true, false);
    nmo_object_id_t dyn_sp = nmo_engine_sprite3d_create(f.engine, "DynSceneSprite");
    ASSERT_NE(0u, dyn_sp);
    nmo_world_set_flags(f.engine->world, dyn_sp,
                        nmo_world_flags(f.engine->world, dyn_sp) | CK_OBJECT_DYNAMIC);
    nmo_engine_scene_set_membership(f.engine, level_scene, dyn_sp, true, false);

    /* Destroy ShiftSpacer so all remaining exported object IDs shift down by 1. */
    nmo_engine_destroy_object(f.engine, spacer);

    /* 1. Default export: dynamic excluded, untouched file_ics preserved & remapped. */
    nmo_document_t *def_mem = NULL, *def_file = NULL;
    export_save_and_reload(
        f.engine, f.ctx, NULL, "test_engine_export_scene_untouched_def.nmo",
        &def_mem, &def_file, NULL);

    nmo_object_t *r_parent = find_obj(def_file, "KeepParent", NMO_CID_3DENTITY);
    nmo_object_t *r_mesh = find_obj(def_file, "UntouchedMesh", NMO_CID_MESH);
    nmo_object_t *r_fent = find_obj(def_file, "FileIcEnt", NMO_CID_3DENTITY);
    nmo_object_t *r_readd = find_obj(def_file, "ReaddedEnt", NMO_CID_3DENTITY);
    nmo_object_t *r_dorm = find_obj(def_file, "DormantScene", NMO_CID_SCENE);
    ASSERT_TRUE(r_parent != NULL && r_mesh != NULL && r_fent != NULL &&
                r_readd != NULL && r_dorm != NULL);
    ASSERT_NULL(find_obj(def_file, "DynSceneSprite", NMO_CID_SPRITE3D));

    nmo_arena_t *scratch = nmo_arena_create(NULL, 16384u);
    nmo_scene_state_t dec_ls = {0};
    decode_level_scene_from_doc(def_file, scratch, &dec_ls);

    const nmo_scene_object_desc_t *dm = find_scene_desc(&dec_ls, r_mesh->id);
    const nmo_scene_object_desc_t *df = find_scene_desc(&dec_ls, r_fent->id);
    const nmo_scene_object_desc_t *dr = find_scene_desc(&dec_ls, r_readd->id);
    ASSERT_TRUE(dm != NULL && dm->initial_value != NULL);
    ASSERT_TRUE(df != NULL && df->initial_value != NULL);
    ASSERT_TRUE(dr != NULL && dr->initial_value == NULL);

    /* Verify DormantScene untouched file_ic survived with remapped KeepParent ID. */
    nmo_deserialize_context_t dctx = nmo_deserialize_context_create(scratch, NULL, NULL, 0u);
    const nmo_scene_state_t *rdorm = (const nmo_scene_state_t *)nmo_object_get_state(r_dorm);
    const nmo_scene_object_desc_t *dd_out = find_scene_desc(rdorm, r_fent->id);
    ASSERT_TRUE(dd_out != NULL && dd_out->initial_value != NULL);
    ASSERT_EQ(0u, dd_out->initial_value->chunk_options & NMO_CHUNK_OPTION_FILE);
    nmo_chunk_t *cdorm = nmo_chunk_clone(dd_out->initial_value, scratch);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(cdorm));
    nmo_3dentity_state_t dec_dorm_ent = {0};
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&dec_dorm_ent, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_3dentity_deserialize(&dec_dorm_ent, cdorm, NULL, &dctx));
    ASSERT_FLOAT_EQ(88.0f, dec_dorm_ent.world_matrix[12], 1e-4f);
    ASSERT_EQ(r_parent->id, nmo_ref_runtime_id(&dec_dorm_ent.parent));
    nmo_3dentity_vtable.destroy(&dec_dorm_ent, NULL, NULL);

    /* Verify LevelScene untouched FileIcEnt also remapped KeepParent ID. */
    nmo_chunk_t *clent = nmo_chunk_clone(df->initial_value, scratch);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(clent));
    nmo_3dentity_state_t dec_lvl_ent = {0};
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&dec_lvl_ent, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_3dentity_deserialize(&dec_lvl_ent, clent, NULL, &dctx));
    ASSERT_EQ(r_parent->id, nmo_ref_runtime_id(&dec_lvl_ent.parent));
    nmo_3dentity_vtable.destroy(&dec_lvl_ent, NULL, NULL);

    nmo_scene_vtable.destroy(&dec_ls, NULL, NULL);

    /* 2. INCLUDE_DYNAMIC export includes DynSceneSprite in scene descriptors. */
    nmo_engine_export_options_t dyn_opts = nmo_engine_export_options_default();
    dyn_opts.flags = NMO_ENGINE_EXPORT_INCLUDE_DYNAMIC;
    nmo_document_t *dyn_mem = NULL, *dyn_file = NULL;
    export_save_and_reload(
        f.engine, f.ctx, &dyn_opts, "test_engine_export_scene_untouched_dyn.nmo",
        &dyn_mem, &dyn_file, NULL);
    nmo_object_t *r_dyn = find_obj(dyn_file, "DynSceneSprite", NMO_CID_SPRITE3D);
    ASSERT_NOT_NULL(r_dyn);
    nmo_scene_state_t dec_dyn_ls = {0};
    decode_level_scene_from_doc(dyn_file, scratch, &dec_dyn_ls);
    ASSERT_NOT_NULL(find_scene_desc(&dec_dyn_ls, r_dyn->id));
    nmo_scene_vtable.destroy(&dec_dyn_ls, NULL, NULL);

    nmo_arena_destroy(scratch);
    nmo_document_release(dyn_file);
    nmo_document_release(dyn_mem);
    nmo_document_release(def_file);
    nmo_document_release(def_mem);
    fixture_end(&f);
}

typedef struct custom_save_mgr_state {
    nmo_object_id_t first_engine_id;
    nmo_object_id_t target_engine_id;
    nmo_object_id_t dead_engine_id;
    nmo_object_id_t last_mapped_id;
    nmo_status_t chunk_status;
    nmo_status_t file_mode_reject_status;
    nmo_status_t state_status;
    uint32_t save_data_calls;
    bool abort_save;
    bool unknown_schema;
} custom_save_mgr_state_t;

static void custom_save_mgr_hook(nmo_engine_t *engine, void *raw_state)
{
    custom_save_mgr_state_t *st = (custom_save_mgr_state_t *)raw_state;
    st->save_data_calls++;
    if (st->abort_save) {
        st->chunk_status = nmo_engine_save_abort(engine, NMO_ERR_CANT_WRITE_FILE);
        return;
    }
    if (st->unknown_schema) {
        st->state_status = nmo_engine_save_emit_manager_state(engine, CUSTOM_CHUNK_MGR_GUID, st, 0);
        return;
    }
    st->last_mapped_id = nmo_engine_save_map_object_id(engine, st->target_engine_id);

    nmo_arena_t *arena = nmo_arena_create(nmo_engine_host_allocator(engine), 4096u);
    if (arena == NULL) {
        st->chunk_status = NMO_ERR_NOMEM;
        return;
    }

    /* Emit non-file chunk with 3 engine IDs: first (file index 0), shifted target, and dead. */
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    if (chunk != NULL && nmo_chunk_start_write(chunk) == NMO_OK &&
        nmo_chunk_write_identifier(chunk, CUSTOM_CHUNK_MGR_ID) == NMO_OK &&
        nmo_chunk_write_object_id(chunk, st->first_engine_id) == NMO_OK &&
        nmo_chunk_write_object_id(chunk, st->target_engine_id) == NMO_OK &&
        nmo_chunk_write_object_id(chunk, st->dead_engine_id) == NMO_OK &&
        nmo_chunk_write_dword(chunk, 0x12345678u) == NMO_OK) {
        nmo_chunk_close(chunk);
        st->chunk_status = nmo_engine_save_emit_manager_chunk(
            engine, CUSTOM_CHUNK_MGR_GUID, chunk, 0u, true);
    } else {
        st->chunk_status = NMO_ERR_NOMEM;
    }

    /* Verify file-mode chunk with remap_engine_ids=true is rejected. */
    nmo_chunk_t *bad_chunk = nmo_chunk_create(arena);
    if (bad_chunk != NULL) {
        bad_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
        st->file_mode_reject_status = nmo_engine_save_emit_manager_chunk(
            engine, CUSTOM_CHUNK_MGR_GUID, bad_chunk, 0u, true);
    }

    /* Replace CKMessageManager via nmo_engine_save_emit_manager_state. */
    const char *msg_names[1] = {"CustomSaveDataMsg"};
    const nmo_messagemanager_state_t mm = {
        .message_type_count = 1u,
        .message_type_names = msg_names,
    };
    st->state_status = nmo_engine_save_emit_manager_state(
        engine, NMO_MANAGER_GUID_MESSAGE, &mm, 0u);

    nmo_arena_destroy(arena);
}

TEST(engine_export_scene, manager_save_data_behaviormanager_custom_sdk_and_no_save_hooks)
{
    static const nmo_engine_manager_desc_t custom_mgr_desc = {
        .name = "CustomSaveDataMgr",
        .guid = CUSTOM_CHUNK_MGR_GUID,
        .state_size = sizeof(custom_save_mgr_state_t),
        .save_data = custom_save_mgr_hook,
    };

    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t spacer = fixture_create(&f, NMO_CID_3DENTITY, "MgrSpacer");
    nmo_object_id_t target = fixture_create(&f, NMO_CID_3DENTITY, "MgrTarget");
    nmo_object_id_t level_scene = fixture_create(&f, NMO_CID_SCENE, "LevelScene");
    const nmo_object_id_t members[] = {spacer, target};
    install_level_with_scenes(&f, level_scene, members, NULL, NULL, 2u, NULL, 0u, NULL);

    nmo_engine_options_t eopts = nmo_engine_options_default();
    eopts.max_iterations = 1234;
    fixture_commit(&f, &eopts);

    void *mgr_raw = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_register_manager(f.engine, &custom_mgr_desc, NULL, &mgr_raw));
    ASSERT_NOT_NULL(mgr_raw);
    custom_save_mgr_state_t *mst = (custom_save_mgr_state_t *)mgr_raw;
    mst->first_engine_id = f.owner_id;
    mst->target_engine_id = target;
    mst->dead_engine_id = spacer;

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));

    /* Outside SAVE_DATA, all save_emit / save_map APIs reject or return 0. */
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_engine_save_map_object_id(f.engine, target));
    nmo_arena_t *scratch = nmo_arena_create(NULL, 8192u);
    nmo_chunk_t *dummy = nmo_chunk_create(scratch);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_save_emit_manager_chunk(
        f.engine, CUSTOM_CHUNK_MGR_GUID, dummy, 0u, false));
    const nmo_behaviormanager_state_t bm_probe = {.max_iterations = 500};
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_save_emit_manager_state(
        f.engine, NMO_MANAGER_GUID_BEHAVIOR, &bm_probe, 0u));

    /* Delete MgrSpacer to force ID shift before export. */
    nmo_engine_destroy_object(f.engine, spacer);

    const nmo_engine_time_settings_update_t update = {
        .has_frame = true, .has_frame_limit = true, .frame_limit = 45,
        .has_behavior = true, .has_behavior_limit = true, .behavior_limit = 30,
        .has_time_scale = true, .time_scale = 0.75f,
        .has_min_delta = true, .min_delta = 3, .has_max_delta = true, .max_delta = 80,
    };
    nmo_engine_apply_time_settings(f.engine, &update);

    /* 1. Normal export invokes custom SAVE_DATA hook and emits CKBehaviorManager. */
    nmo_document_t *mem_doc = NULL, *file_doc = NULL;
    export_save_and_reload(
        f.engine, f.ctx, NULL, "test_engine_export_scene_mgr_hooks.nmo",
        &mem_doc, &file_doc, NULL);

    ASSERT_EQ(2u, mst->save_data_calls); /* once for export_document, once for save_file */
    ASSERT_EQ(NMO_OK, mst->chunk_status);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, mst->file_mode_reject_status);
    ASSERT_EQ(NMO_OK, mst->state_status);

    nmo_object_t *r_target = find_obj(file_doc, "MgrTarget", NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(r_target);
    ASSERT_EQ(r_target->id, mst->last_mapped_id);

    const nmo_file_state_t *rfs = nmo_document_get_file_state(file_doc);
    ASSERT_NOT_NULL(rfs);
    bool found_bm = false, found_custom = false, found_mm = false;
    for (uint32_t i = 0u; i < rfs->manager_data_count; ++i) {
        const nmo_manager_data_t *md = &rfs->manager_data[i];
        if (nmo_guid_equals(md->guid, NMO_MANAGER_GUID_BEHAVIOR)) {
            nmo_chunk_t *c = nmo_chunk_clone(md->chunk, scratch);
            ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
            nmo_behaviormanager_state_t dec_bm = {0};
            ASSERT_EQ(NMO_OK, nmo_behaviormanager_deserialize(&dec_bm, c, NULL, NULL));
            ASSERT_EQ(1234, dec_bm.max_iterations);
            found_bm = true;
        } else if (nmo_guid_equals(md->guid, CUSTOM_CHUNK_MGR_GUID)) {
            nmo_chunk_t *c = nmo_chunk_clone(md->chunk, scratch);
            ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
            ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(c, CUSTOM_CHUNK_MGR_ID));
            nmo_object_id_t stored_first = 0u, stored_target = 0u, stored_dead = 99u;
            uint32_t magic = 0u;
            ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(c, &stored_first));
            ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(c, &stored_target));
            ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(c, &stored_dead));
            ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(c, &magic));
            ASSERT_EQ(1u, stored_first);
            ASSERT_EQ(r_target->id, stored_target);
            ASSERT_EQ(NMO_OBJECT_ID_NONE, stored_dead);
            ASSERT_EQ(0x12345678u, magic);
            found_custom = true;
        } else if (nmo_guid_equals(md->guid, NMO_MANAGER_GUID_MESSAGE)) {
            nmo_chunk_t *c = nmo_chunk_clone(md->chunk, scratch);
            ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
            nmo_messagemanager_state_t dec_mm = {0};
            nmo_deserialize_context_t dctx = nmo_deserialize_context_create(
                scratch, NULL, NULL, 0u);
            ASSERT_EQ(NMO_OK, nmo_messagemanager_deserialize(&dec_mm, c, NULL, &dctx));
            ASSERT_EQ(1u, dec_mm.message_type_count);
            ASSERT_STR_EQ("CustomSaveDataMsg", dec_mm.message_type_names[0]);
            found_mm = true;
        }
    }
    ASSERT_TRUE(found_bm);
    ASSERT_TRUE(found_custom);
    ASSERT_TRUE(found_mm);

    /* Fresh engine with default max_iterations=0 adopts 1234 from exported file. */
    nmo_engine_t *re = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(file_doc, NULL, &re));
    ASSERT_EQ(1234, re->options.max_iterations);
    nmo_engine_time_settings_t saved_time;
    nmo_engine_time_settings(re, &saved_time);
    ASSERT_EQ(0x44u, saved_time.limit_options);
    ASSERT_FLOAT_EQ(45, saved_time.frame_rate_limit, 1e-5f);
    ASSERT_FLOAT_EQ(30, saved_time.behavior_rate_limit, 1e-5f);
    ASSERT_FLOAT_EQ(0.75f, saved_time.time_scale, 1e-5f);
    ASSERT_FLOAT_EQ(3, saved_time.min_delta, 1e-5f);
    ASSERT_FLOAT_EQ(80, saved_time.max_delta, 1e-5f);
    nmo_engine_destroy(re);

    /* 2. NO_SAVE_HOOKS skips custom SAVE_DATA hook but still emits CKBehaviorManager. */
    nmo_engine_export_options_t no_hooks = nmo_engine_export_options_default();
    no_hooks.flags = NMO_ENGINE_EXPORT_NO_SAVE_HOOKS;
    nmo_document_t *nh_mem = NULL, *nh_file = NULL;
    export_save_and_reload(
        f.engine, f.ctx, &no_hooks, "test_engine_export_scene_mgr_nohooks.nmo",
        &nh_mem, &nh_file, NULL);

    ASSERT_EQ(2u, mst->save_data_calls);
    const nmo_file_state_t *nh_fs = nmo_document_get_file_state(nh_file);
    ASSERT_NOT_NULL(nh_fs);
    bool nh_bm = false, nh_custom = false;
    for (uint32_t i = 0u; i < nh_fs->manager_data_count; ++i) {
        if (nmo_guid_equals(nh_fs->manager_data[i].guid, NMO_MANAGER_GUID_BEHAVIOR)) {
            nh_bm = true;
        } else if (nmo_guid_equals(nh_fs->manager_data[i].guid, CUSTOM_CHUNK_MGR_GUID)) {
            nh_custom = true;
        }
    }
    ASSERT_TRUE(nh_bm);
    ASSERT_FALSE(nh_custom);

    const char *path = NMO_TEST_SCRATCH_FILE("export_abort_existing.nmo");
    FILE *fp = fopen(path, "wb");
    ASSERT_NOT_NULL(fp);
    ASSERT_EQ(4u, fwrite("keep", 1, 4, fp));
    fclose(fp);
    mst->abort_save = true;
    ASSERT_EQ(NMO_ERR_CANT_WRITE_FILE, nmo_engine_save_file(f.engine, path, NULL, NULL, NULL));
    ASSERT_EQ(NMO_ERR_CANT_WRITE_FILE, mst->chunk_status);
    fp = fopen(path, "rb");
    ASSERT_NOT_NULL(fp);
    char bytes[5] = {0};
    ASSERT_EQ(4u, fread(bytes, 1, sizeof(bytes), fp));
    fclose(fp);
    ASSERT_STR_EQ("keep", bytes);
    mst->abort_save = false;
    mst->unknown_schema = true;
    nmo_document_t *rejected = NULL;
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_engine_export_document(f.engine, NULL, &rejected, NULL));
    ASSERT_NULL(rejected);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, mst->state_status);
    mst->unknown_schema = false;
    ASSERT_EQ(NMO_OK, nmo_engine_save_file(f.engine, path, NULL, NULL, NULL));
    remove(path);

    nmo_arena_destroy(scratch);
    nmo_document_release(nh_file);
    nmo_document_release(nh_mem);
    nmo_document_release(file_doc);
    nmo_document_release(mem_doc);
    fixture_end(&f);
}

#ifdef NMO_HAS_CHECKPOINTS
TEST(engine_export_scene, export_scene_is_strictly_readonly_checkpoint_identical)
{
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 2u * 1024u * 1024u;

    nmo_object_id_t ent = fixture_create(&f, NMO_CID_3DENTITY, "CkptEnt");
    nmo_object_id_t level_scene = fixture_create(&f, NMO_CID_SCENE, "LevelScene");
    nmo_3dentity_state_t ic_s = *(nmo_3dentity_state_t *)fixture_state(&f, ent);
    set_identity_at_x(ic_s.world_matrix, 33.0f);
    ic_s.has_entityndata_chunk = 1u;
    nmo_chunk_t *file_ic = NULL;
    make_nonfile_ic(&f, NMO_CID_3DENTITY, &ic_s, &nmo_3dentity_vtable, &file_ic);
    const nmo_object_id_t members[] = {ent};
    nmo_chunk_t *const ics[] = {file_ic};
    install_level_with_scenes(&f, level_scene, members, ics, NULL, 1u, NULL, 0u, NULL);

    nmo_engine_options_t eopts = nmo_engine_options_default();
    eopts.max_iterations = 2345;
    fixture_commit(&f, &eopts);
    fixture_attach_stub_checkpoint_provider(&f);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));

    float live_m[16];
    set_identity_at_x(live_m, 77.0f);
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, ent, live_m, true));
    nmo_engine_save_initial_condition(f.engine, ent);

    nmo_engine_checkpoint_t *before = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &before));

    nmo_document_t *doc1 = NULL, *doc2 = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, NULL, &doc1, NULL));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, before));

    nmo_engine_export_options_t no_hooks = nmo_engine_export_options_default();
    no_hooks.flags = NMO_ENGINE_EXPORT_NO_SAVE_HOOKS;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &no_hooks, &doc2, NULL));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, before));

    nmo_document_release(doc2);
    nmo_document_release(doc1);
    nmo_engine_checkpoint_destroy(before);
    fixture_end(&f);
}
#endif

#define CUSTOM_FILE_MGR_GUID NMO_GUID(0x7c44a202u, 0x11bb22ccu)
#define CUSTOM_FILE_MGR_ID 0x7c44a202u

typedef struct custom_file_mgr_state {
    nmo_object_id_t first_engine_id;
    nmo_object_id_t target_engine_id;
    nmo_object_id_t dead_engine_id;
    nmo_status_t begin_status;
    nmo_status_t emit_status;
} custom_file_mgr_state_t;

static void custom_file_mgr_save_hook(nmo_engine_t *engine, void *raw_state)
{
    custom_file_mgr_state_t *st = (custom_file_mgr_state_t *)raw_state;
    nmo_arena_t *arena = nmo_arena_create(nmo_engine_host_allocator(engine), 4096u);
    if (arena == NULL) {
        st->begin_status = NMO_ERR_NOMEM;
        return;
    }
    nmo_chunk_t *chunk = NULL;
    st->begin_status = nmo_engine_save_begin_manager_chunk(engine, arena, &chunk);
    if (st->begin_status == NMO_OK && chunk != NULL) {
        if (nmo_chunk_write_identifier(chunk, CUSTOM_FILE_MGR_ID) == NMO_OK &&
            nmo_chunk_write_object_id(
                chunk, nmo_engine_save_map_object_id(engine, st->first_engine_id)) == NMO_OK &&
            nmo_chunk_write_object_id(chunk, NMO_OBJECT_ID_NONE) == NMO_OK &&
            nmo_chunk_write_object_id(
                chunk, nmo_engine_save_map_object_id(engine, st->target_engine_id)) == NMO_OK &&
            nmo_chunk_write_object_id(
                chunk, nmo_engine_save_map_object_id(engine, st->dead_engine_id)) == NMO_OK) {
            nmo_chunk_close(chunk);
            st->emit_status = nmo_engine_save_emit_manager_chunk(
                engine, CUSTOM_FILE_MGR_GUID, chunk, 0u, false);
        } else {
            st->emit_status = NMO_ERR_NOMEM;
        }
    }
    nmo_arena_destroy(arena);
}

static void assert_file_mgr_ids(
    nmo_document_t *doc,
    nmo_arena_t *scratch,
    nmo_object_id_t expected_target)
{
    const nmo_file_state_t *fs = nmo_document_get_file_state(doc);
    ASSERT_NOT_NULL(fs);
    bool found = false;
    for (uint32_t i = 0u; i < fs->manager_data_count; ++i) {
        if (!nmo_guid_equals(fs->manager_data[i].guid, CUSTOM_FILE_MGR_GUID)) {
            continue;
        }
        nmo_chunk_t *c = nmo_chunk_clone(fs->manager_data[i].chunk, scratch);
        ASSERT_NOT_NULL(c);
        ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
        ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(c, CUSTOM_FILE_MGR_ID));
        nmo_object_id_t got0 = 99u, got_null = 99u, got_tgt = 99u, got_dead = 99u;
        ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(c, &got0));
        ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(c, &got_null));
        ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(c, &got_tgt));
        ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(c, &got_dead));
        ASSERT_EQ(1u, got0);
        ASSERT_EQ(NMO_OBJECT_ID_NONE, got_null);
        ASSERT_EQ(expected_target, got_tgt);
        ASSERT_EQ(NMO_OBJECT_ID_NONE, got_dead);
        found = true;
    }
    ASSERT_TRUE(found);
}

TEST(engine_export_scene, review_regressions_begin_mgr_chunk_level_scene_dedup_and_objarray_ic)
{
    static const nmo_engine_manager_desc_t mgr_desc = {
        .name = "CustomFileMgr",
        .guid = CUSTOM_FILE_MGR_GUID,
        .state_size = sizeof(custom_file_mgr_state_t),
        .save_data = custom_file_mgr_save_hook,
    };

    engine_fixture_t f;
    fixture_begin(&f);
    nmo_arena_t *doc_arena = nmo_document_internal_arena(f.document);

    nmo_object_id_t spacer = fixture_create(&f, NMO_CID_3DENTITY, "RegSpacer");
    nmo_object_id_t target = fixture_create(&f, NMO_CID_3DENTITY, "RegTarget");
    nmo_object_id_t mat = fixture_create(&f, NMO_CID_MATERIAL, "DedupTexGenMat");
    nmo_object_id_t arr = fixture_create(&f, NMO_CID_DATAARRAY, "ObjArrIC");
    nmo_object_id_t level_scene = fixture_create(&f, NMO_CID_SCENE, "LevelScene");

    /* Give RegTarget a distinct file_id != runtime id to exercise CKPGUID_OBJECTARRAY IC load. */
    nmo_object_t *target_obj = nmo_object_repository_find_by_id(f.repo, target);
    ASSERT_NOT_NULL(target_obj);
    target_obj->file_id = 42u;

    /* Build a non-file DataArray IC whose CKPGUID_OBJECTARRAY parameter cell stores file_id 42. */
    nmo_dataarray_state_t arr_ic = {0};
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(&arr_ic, NULL, NULL));
    arr_ic.column_count = 1u;
    arr_ic.row_count = 1u;
    arr_ic.column_formats = (nmo_dataarray_column_format_t *)nmo_arena_alloc(
        doc_arena, sizeof(*arr_ic.column_formats), _Alignof(nmo_dataarray_column_format_t));
    arr_ic.column_formats[0] = (nmo_dataarray_column_format_t){
        .name = "Objs", .type = CKARRAYTYPE_PARAMETER, .parameter_type_guid = CKPGUID_OBJECTARRAY,
    };
    arr_ic.rows = (nmo_dataarray_row_t *)nmo_arena_alloc(
        doc_arena, sizeof(*arr_ic.rows), _Alignof(nmo_dataarray_row_t));
    arr_ic.rows[0].column_count = 1u;
    arr_ic.rows[0].cells = (nmo_dataarray_cell_t *)nmo_arena_alloc(
        doc_arena, sizeof(nmo_dataarray_cell_t), _Alignof(nmo_dataarray_cell_t));
    memset(arr_ic.rows[0].cells, 0, sizeof(nmo_dataarray_cell_t));

    nmo_parameterout_state_t cell_p = {0};
    ASSERT_EQ(NMO_OK, nmo_parameterout_vtable.create(&cell_p, NULL, NULL));
    const nmo_object_id_t file_ids[1] = {42u};
    ASSERT_EQ(NMO_OK, nmo_parameter_set_object_array(&cell_p.base, doc_arena, file_ids, 1u));
    nmo_chunk_t *cell_chunk = NULL;
    make_nonfile_ic(&f, NMO_CID_PARAMETEROUT, &cell_p, &nmo_parameterout_vtable, &cell_chunk);
    nmo_parameterout_vtable.destroy(&cell_p, NULL, NULL);
    arr_ic.rows[0].cells[0].parameter.chunk = cell_chunk;

    nmo_chunk_t *arr_ic_chunk = NULL;
    make_nonfile_ic(&f, NMO_CID_DATAARRAY, &arr_ic, &nmo_dataarray_vtable, &arr_ic_chunk);
    nmo_dataarray_vtable.destroy(&arr_ic, NULL, NULL);

    const nmo_object_id_t members[] = {spacer, target, mat, arr};
    nmo_chunk_t *const ics[] = {NULL, NULL, NULL, arr_ic_chunk};
    install_level_with_scenes(&f, level_scene, members, ics, NULL, 4u, NULL, 0u, NULL);

    fixture_commit(&f, NULL);

    void *mgr_raw = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_register_manager(f.engine, &mgr_desc, NULL, &mgr_raw));
    custom_file_mgr_state_t *mst = (custom_file_mgr_state_t *)mgr_raw;
    mst->first_engine_id = f.owner_id;
    mst->target_engine_id = target;
    mst->dead_engine_id = spacer;

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));

    /* Outside SAVE_DATA, nmo_engine_save_begin_manager_chunk returns NMO_ERR_INVALID_STATE. */
    nmo_arena_t *scratch = nmo_arena_create(NULL, 8192u);
    nmo_chunk_t *bad_begin = NULL;
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
              nmo_engine_save_begin_manager_chunk(f.engine, scratch, &bad_begin));

    /* Spec #6: Restore DataArray IC and verify CKPGUID_OBJECTARRAY resolves file_id 42. */
    nmo_engine_restore_initial_condition(f.engine, arr);
    const eng_array_t *live_arr = (const eng_array_t *)nmo_world_get(
        f.engine->world, arr, f.engine->array_cid);
    ASSERT_NOT_NULL(live_arr);
    ASSERT_EQ(1u, live_arr->row_count);
    ASSERT_EQ(sizeof(nmo_object_id_t), live_arr->cells[0].size);
    nmo_object_id_t loaded_ref = 0u;
    memcpy(&loaded_ref, live_arr->cells[0].data, sizeof(loaded_ref));
    ASSERT_EQ(target, loaded_ref);

    /* Spec #5: Capture live texgen IC on DedupTexGenMat, then clear live texgen. */
    ASSERT_TRUE(nmo_engine_material_set_texgen(f.engine, mat, 1, 0u));
    nmo_engine_save_initial_condition(f.engine, mat);
    ASSERT_TRUE(nmo_engine_material_set_texgen(f.engine, mat, 0, 0u));

    /* Delete spacer so target ID shifts before export. */
    nmo_engine_destroy_object(f.engine, spacer);

    nmo_document_t *mem_doc = NULL, *file_doc = NULL;
    export_save_and_reload(
        f.engine, f.ctx, NULL, "test_engine_export_scene_review_regs.nmo",
        &mem_doc, &file_doc, NULL);
    ASSERT_EQ(NMO_OK, mst->begin_status);
    ASSERT_EQ(NMO_OK, mst->emit_status);

    nmo_object_t *r_target = find_obj(file_doc, "RegTarget", NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(r_target);
    assert_file_mgr_ids(mem_doc, scratch, r_target->id);
    assert_file_mgr_ids(file_doc, scratch, r_target->id);

    /* Spec #5: Exactly one synthetic CKParameterLocal for DedupTexGenMat IC (not duplicated). */
    size_t local_param_count = 0u;
    nmo_object_repository_t *rrepo = nmo_document_internal_repository(file_doc);
    for (size_t i = 0u; i < nmo_object_repository_get_count(rrepo); ++i) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(rrepo, i);
        if (obj != NULL && obj->class_id == NMO_CID_PARAMETERLOCAL &&
            obj->name != NULL && strcmp(obj->name, "TexGen Type") == 0) {
            local_param_count++;
        }
    }
    ASSERT_EQ(1u, local_param_count);

    nmo_arena_destroy(scratch);
    nmo_document_release(file_doc);
    nmo_document_release(mem_doc);
    fixture_end(&f);
}

static const char *resolve_manager_fixture(void *data, const char *name)
{
    (void)name;
    return data;
}

TEST(engine_export_scene, malformed_attribute_categories_abort_export)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_arena_t *arena = nmo_document_internal_arena(f.document);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0x52u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, -1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
    nmo_chunk_close(chunk);
    nmo_manager_data_t manager = {.guid = NMO_MANAGER_GUID_ATTRIBUTE, .chunk = chunk};
    nmo_document_internal_set_manager_data(f.document, &manager, 1);
    ASSERT_EQ(NMO_OK, nmo_engine_create(f.document, NULL, &f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_document_t *out = NULL;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_engine_export_document(f.engine, NULL, &out, NULL));
    ASSERT_NULL(out);
    fixture_end(&f);
}

static void check_loaded_time_limits(bool invalid_limits)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_arena_t *arena = nmo_document_internal_arena(f.document);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0x80u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, invalid_limits ? 0.0f : 50.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, invalid_limits ? -20.0f : 20.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, 10));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, 0.5f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0x44u));
    if (invalid_limits) ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, NAN));
    nmo_chunk_close(chunk);
    nmo_manager_data_t manager = {.guid = NMO_MANAGER_GUID_TIME, .chunk = chunk};
    nmo_document_internal_set_manager_data(f.document, &manager, 1);
    char path[] = NMO_TEST_SCRATCH_FILE("legacy_time_manager.nmo");
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(f.document, path, NULL, NULL));
    nmo_document_t *empty = nmo_document_create(f.ctx, NULL);
    ASSERT_NOT_NULL(empty);
    unsigned runs = 1;
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_module_cache_t *cache = nmo_engine_module_cache_create(f.ctx, NULL);
    ASSERT_NOT_NULL(cache);
    runs++;
#endif
    for (unsigned i = 0; i < runs; ++i) {
        nmo_engine_t *engine = NULL;
        nmo_engine_options_t opts = nmo_engine_options_default();
        opts.max_iterations = 750;
        ASSERT_EQ(NMO_OK, nmo_engine_create(empty, &opts, &engine));
#ifdef NMO_HAS_CHECKPOINTS
        if (i == 1) ASSERT_EQ(NMO_OK, nmo_engine_set_module_cache(engine, cache));
#endif
        nmo_engine_set_file_resolver(engine, resolve_manager_fixture, path);
        nmo_engine_apply_time_settings(engine, &(nmo_engine_time_settings_update_t){
            .has_min_delta = true, .min_delta = 7,
        });
        nmo_engine_time_settings_t before;
        nmo_engine_time_settings(engine, &before);
        ASSERT_EQ(NMO_OK, nmo_engine_load(engine, "time", false, NULL));
        nmo_engine_time_settings_t settings;
        nmo_engine_time_settings(engine, &settings);
        ASSERT_FLOAT_EQ(invalid_limits ? before.frame_rate_limit : 50.0f, settings.frame_rate_limit, 1e-5f);
        ASSERT_FLOAT_EQ(invalid_limits ? before.behavior_rate_limit : 20.0f, settings.behavior_rate_limit, 1e-5f);
        ASSERT_FLOAT_EQ(7, settings.min_delta, 1e-5f);
        ASSERT_FLOAT_EQ(100, settings.max_delta, 1e-5f);
        ASSERT_FLOAT_EQ(0.5f, settings.time_scale, 1e-5f);
        nmo_engine_destroy(engine);
    }
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_module_cache_destroy(cache);
#endif
    nmo_document_release(empty);
    remove(path);
    fixture_end(&f);
}

TEST(engine_export_scene, legacy_and_invalid_time_limits_preserve_current_settings)
{
    check_loaded_time_limits(false);
    check_loaded_time_limits(true);
}

static void set_reserved_word(nmo_scene_state_t *scene, nmo_arena_t *arena,
                              nmo_object_id_t id, uint32_t word)
{
    nmo_scene_object_desc_t desc = {
        .ref = nmo_ref_from_id(id), .flags = CK_SCENEOBJECT_START_ACTIVATE,
        .reserved = nmo_chunk_create(arena),
    };
    ASSERT_NOT_NULL(desc.reserved);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(desc.reserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(desc.reserved, word));
    nmo_chunk_close(desc.reserved);
    ASSERT_EQ(NMO_OK, nmo_array_append(&scene->object_descs, &desc));
}

static void check_reserved_word(const nmo_scene_state_t *scene, nmo_object_id_t id, uint32_t expected)
{
    const nmo_scene_object_desc_t *desc = find_scene_desc(scene, id);
    ASSERT_NOT_NULL(desc);
    ASSERT_NOT_NULL(desc->reserved);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(desc->reserved));
    uint32_t word;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(desc->reserved, &word));
    ASSERT_EQ(expected, word);
}

TEST(engine_export_scene, embedded_and_standalone_scenes_keep_their_reserved_companions)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_arena_t *arena = nmo_document_internal_arena(f.document);
    nmo_object_id_t id = fixture_create(&f, NMO_CID_SCENE, "Scene");
    nmo_object_id_t level_id = fixture_create(&f, NMO_CID_LEVEL, "MainLevel");
    nmo_level_state_t *level = fixture_state(&f, level_id);
    level->level_scene = level->current_scene = nmo_ref_from_id(id);
    set_reserved_word(fixture_state(&f, id), arena, f.owner_id, 0xaaaau);
    nmo_scene_state_t embedded = {0};
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&embedded, NULL, NULL));
    set_reserved_word(&embedded, arena, f.owner_id, 0xbbbbu);
    ASSERT_EQ(NMO_OK, nmo_level_scene_set(level, arena, &embedded));
    nmo_scene_vtable.destroy(&embedded, NULL, NULL);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    nmo_document_t *mem = NULL, *file = NULL;
    export_save_and_reload(f.engine, f.ctx, NULL, "reserved_companions.nmo", &mem, &file, NULL);
    nmo_object_t *owner = find_obj(file, "Owner", 0);
    nmo_object_t *scene = find_obj(file, "Scene", NMO_CID_SCENE);
    ASSERT_NOT_NULL(owner);
    ASSERT_NOT_NULL(scene);
    check_reserved_word(scene->state, owner->id, 0xaaaau);
    decode_level_scene_from_doc(file, arena, &embedded);
    check_reserved_word(&embedded, owner->id, 0xbbbbu);
    nmo_scene_vtable.destroy(&embedded, NULL, NULL);
    nmo_document_release(file);
    nmo_document_release(mem);
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_export_scene, malformed_attribute_categories_abort_export);
    REGISTER_TEST(engine_export_scene, legacy_and_invalid_time_limits_preserve_current_settings);
    REGISTER_TEST(engine_export_scene, embedded_and_standalone_scenes_keep_their_reserved_companions);
    REGISTER_TEST(engine_export_scene,
                  live_scene_level_membership_flags_env_and_multi_scene_roundtrip);
    REGISTER_TEST(engine_export_scene, live_ic_capture_and_restore_parity_core_classes);
    REGISTER_TEST(engine_export_scene, domain_kinds_ic_serialization_all_seven_kinds);
    REGISTER_TEST(engine_export_scene,
                  untouched_file_ic_preservation_id_shift_and_non_resurrection);
    REGISTER_TEST(engine_export_scene,
                  manager_save_data_behaviormanager_custom_sdk_and_no_save_hooks);
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(engine_export_scene, export_scene_is_strictly_readonly_checkpoint_identical);
#endif
    REGISTER_TEST(engine_export_scene,
                  review_regressions_begin_mgr_chunk_level_scene_dedup_and_objarray_ic);
TEST_MAIN_END()

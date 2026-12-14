/**
 * @file test_engine_export_sidecars.c
 * @brief M2 round-trip and read-only immutability tests for engine sidecar export.
 */

#include "engine_fixture.h"

#include "../../src/engine/kernel/entity3d/transform.h"
#include "../../src/engine/kernel/lifecycle/scene.h"
#include "../../src/engine/kernel/object/array.h"
#include "../../src/engine/kernel/object/attributes.h"
#include "../../src/engine/motion/animation/animation_internal.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_objects.h"
#include "document/nmo_document_save.h"
#include "engine/nmo_engine_export.h"
#include "engine/sdk/nmo_engine_material.h"
#include "engine/nmo_engine_render.h"
#include "engine/sdk/nmo_engine_bitmap.h"
#include "engine/sdk/nmo_engine_curve.h"
#include "engine/sdk/nmo_engine_object.h"
#include "engine/sdk/nmo_engine_overlay.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_animation_schemas.h"
#include "object/builtin/nmo_attributemanager_schemas.h"
#include "object/builtin/nmo_curve_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_grid_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_layer_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_messagemanager_schemas.h"
#include "object/builtin/nmo_object_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/builtin/nmo_place_schemas.h"
#include "object/builtin/nmo_sprite_schemas.h"
#include "object/builtin/nmo_synchro_schemas.h"
#include "object/builtin/nmo_texture_schemas.h"
#include "object/nmo_object_edit.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static void export_save_and_reload(
    nmo_engine_t *engine,
    nmo_context_t *ctx,
    const char *filename,
    nmo_document_t **out_mem,
    nmo_document_t **out_file)
{
    nmo_engine_export_stats_t mem_stats = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(engine, NULL, out_mem, &mem_stats));
    ASSERT_NOT_NULL(*out_mem);

    char path[512];
    int len = snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, filename);
    ASSERT_TRUE(len > 0 && (size_t)len < sizeof(path));
    remove(path);
    nmo_engine_export_stats_t save_stats = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_save_file(engine, path, NULL, NULL, &save_stats));
    ASSERT_EQ(mem_stats.exported_objects, save_stats.exported_objects);

    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, path, NULL, out_file));
    ASSERT_NOT_NULL(*out_file);
    ASSERT_EQ(mem_stats.exported_objects, nmo_document_object_count(*out_file));
    remove(path);
}

static int32_t find_attr_type_by_name(const nmo_engine_t *engine, const char *name)
{
    const eng_attribute_type_t *types =
        NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types);
    for (size_t i = 0u; i < engine->attributes.types.count; ++i) {
        if (types[i].present && types[i].name != NULL && strcmp(types[i].name, name) == 0) {
            return (int32_t)i;
        }
    }
    return -1;
}

static nmo_object_t *find_doc_obj(nmo_document_t *doc, const char *name)
{
    return nmo_object_repository_find_by_name(nmo_document_internal_repository(doc), name);
}

static const void *find_doc_state(nmo_document_t *doc, const char *name)
{
    nmo_object_t *obj = find_doc_obj(doc, name);
    return obj != NULL ? nmo_object_get_state(obj) : NULL;
}

static uint32_t create_attr_type(engine_fixture_t *f, const char *name, nmo_guid_t param_guid,
                                 const char *category, uint32_t class_id)
{
    nmo_manager_entry_create_options_t create = {
        .enabled = true,
        .attribute_type_guid = param_guid,
        .category = category,
        .has_compatible_class_id = true,
        .compatible_class_id = class_id,
        .has_flags = true,
        .flags = 0u,
    };
    uint32_t type = UINT32_MAX;
    nmo_status_t st = nmo_object_edit_ensure_attribute_manager_entry(
        nmo_script_edit_document_edit(f->tx), name, &create, &type);
    return st == NMO_OK ? type : UINT32_MAX;
}

#ifdef NMO_HAS_CHECKPOINTS
TEST(engine_export_sidecars, export_is_strictly_readonly_checkpoint_unchanged)
{
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 2u * 1024u * 1024u;
    nmo_object_id_t peer = fixture_create(&f, NMO_CID_3DENTITY, "PeerEntity");
    nmo_object_id_t grp = fixture_create(&f, NMO_CID_GROUP, "LiveGroup");
    nmo_object_id_t mat = fixture_create(&f, NMO_CID_MATERIAL, "LiveMaterial");
    nmo_object_id_t tex = fixture_create(&f, NMO_CID_TEXTURE, "LiveTexture");
    nmo_object_id_t arr = fixture_create(&f, NMO_CID_DATAARRAY, "LiveArray");
    nmo_dataarray_state_t *arr_s = (nmo_dataarray_state_t *)fixture_state(&f, arr);
    ASSERT_NOT_NULL(arr_s);
    arr_s->column_count = 1u;
    arr_s->column_formats = (nmo_dataarray_column_format_t *)nmo_arena_alloc(
        nmo_document_internal_arena(f.document), sizeof(nmo_dataarray_column_format_t),
        _Alignof(nmo_dataarray_column_format_t));
    ASSERT_NOT_NULL(arr_s->column_formats);
    arr_s->column_formats[0] = (nmo_dataarray_column_format_t){
        .type = CKARRAYTYPE_INT, .name = "Val", .parameter_type_guid = NMO_GUID_NULL,
    };
    fixture_commit(&f, NULL);
    fixture_attach_stub_checkpoint_provider(&f);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    /* Apply runtime mutations across kernel & domains before capturing checkpoint. */
    ASSERT_TRUE(eng_show(f.engine, peer, 0));
    float m[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, peer, m));
    m[12] = 9.5f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, peer, m, false));
    ASSERT_TRUE(nmo_engine_group_add(f.engine, grp, peer));
    ASSERT_TRUE(eng_material_set_texgen(f.engine, mat, 2, peer));
    eng_texture_t *tx_rt = eng_texture(f.engine, tex);
    ASSERT_NOT_NULL(tx_rt);
    ASSERT_TRUE(eng_texture_create(f.engine, tx_rt, 2, 2, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, arr, -1, NULL));
    nmo_engine_cell_t cell = {.type = CKARRAYTYPE_INT, .value = 42u};
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, arr, 0, 0, &cell));

    nmo_engine_checkpoint_t *before = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &before));
    ASSERT_NOT_NULL(before);
    ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, before));

    nmo_document_t *mem_doc = NULL, *file_doc = NULL;
    export_save_and_reload(f.engine, f.ctx, "m2_sidecars_readonly.nmo", &mem_doc, &file_doc);

    /* Export & save must not mutate a single byte of runtime_region or world state. */
    ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, before));

    nmo_engine_checkpoint_destroy(before);
    nmo_document_release(mem_doc);
    nmo_document_release(file_doc);
    fixture_end(&f);
}
#endif

TEST(engine_export_sidecars, kernel_visibility_beobject_3dentity_group_and_managers)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t parent_id = fixture_create(&f, NMO_CID_3DENTITY, "ParentEnt");
    nmo_object_id_t child_id = fixture_create(&f, NMO_CID_3DENTITY, "ChildEnt");
    nmo_object_id_t grp_id = fixture_create(&f, NMO_CID_GROUP, "EntityGroup");
    uint32_t dyn_attr = create_attr_type(&f, "DynFloat", CKPGUID_FLOAT, "DynCat", NMO_CID_3DENTITY);
    ASSERT_TRUE(dyn_attr != UINT32_MAX);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    /* Live mutations across visibility, beobject, 3D entity, group, message & attribute managers */
    ASSERT_TRUE(eng_show(f.engine, child_id, 0));
    eng_object_t *be_rt = eng_beobject_find(f.engine, f.owner_id);
    ASSERT_NOT_NULL(be_rt);
    be_rt->priority = 11;

    float m[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, child_id, m));
    m[13] = 24.5f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, child_id, m, false));
    ASSERT_TRUE(eng_entity_set_parent(
        f.engine, eng_entity_index(f.engine, child_id),
        eng_entity_index(f.engine, parent_id), true));
    nmo_engine_entity_set_render_priority(f.engine, child_id, 19);

    ASSERT_TRUE(nmo_engine_group_add(f.engine, grp_id, child_id));
    ASSERT_TRUE(nmo_engine_group_add(f.engine, grp_id, parent_id));

    int32_t msg_id = nmo_engine_register_message_type(f.engine, "RuntimeSidecarMsg");
    ASSERT_TRUE(msg_id >= 0);

    ASSERT_TRUE(nmo_engine_object_set_attribute(f.engine, child_id, (int32_t)dyn_attr));
    eng_attributes_t *attrs = &f.engine->attributes;
    eng_object_attributes_t *holder = (eng_object_attributes_t *)nmo_world_get_mut(
        f.engine->world, child_id, attrs->object_cid);
    ASSERT_NOT_NULL(holder);
    float attr_val = 6.25f;
    for (size_t i = 0u; i < holder->items.count; ++i) {
        eng_attribute_t *item = &NMO_ARRAY_DATA(eng_attribute_t, &holder->items)[i];
        if (item->type == (int32_t)dyn_attr) {
            ASSERT_EQ(NMO_OK, eng_param_write(f.engine, &item->value, &attr_val, sizeof(attr_val)));
        }
    }

    nmo_document_t *mem_doc = NULL, *file_doc = NULL;
    export_save_and_reload(f.engine, f.ctx, "m2_sidecars_kernel.nmo", &mem_doc, &file_doc);

    nmo_document_t *docs[2] = {mem_doc, file_doc};
    for (size_t d = 0u; d < 2u; ++d) {
        nmo_document_t *doc = docs[d];
        nmo_object_t *r_owner = find_doc_obj(doc, "Owner");
        nmo_object_t *r_parent = find_doc_obj(doc, "ParentEnt");
        nmo_object_t *r_child = find_doc_obj(doc, "ChildEnt");
        ASSERT_NOT_NULL(r_owner);
        ASSERT_NOT_NULL(r_parent);
        ASSERT_NOT_NULL(r_child);

        ASSERT_EQ(0u, r_child->flags & CK_OBJECT_VISIBLE);

        const nmo_beobject_state_t *owner_be =
            (const nmo_beobject_state_t *)nmo_object_get_state(r_owner);
        ASSERT_EQ(11, owner_be->priority);
        ASSERT_TRUE(owner_be->scripts.count >= 1u);

        const nmo_3dentity_state_t *child_3d =
            (const nmo_3dentity_state_t *)nmo_object_get_state(r_child);
        ASSERT_FLOAT_EQ(24.5f, child_3d->world_matrix[13], 1e-4f);
        ASSERT_EQ(r_parent->id, nmo_ref_runtime_id(&child_3d->parent));
        ASSERT_EQ(19, child_3d->z_order);

        const nmo_group_state_t *grp_s =
            (const nmo_group_state_t *)find_doc_state(doc, "EntityGroup");
        ASSERT_NOT_NULL(grp_s);
        ASSERT_EQ(2u, grp_s->object_ids.count);

        const nmo_beobject_state_t *child_be =
            (const nmo_beobject_state_t *)nmo_object_get_state(r_child);
        ASSERT_EQ(1u, child_be->attributes.count);
    }

    /* Verify live engine created from reloaded file sees messages & dynamic attribute value. */
    nmo_engine_t *reloaded_eng = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(file_doc, NULL, &reloaded_eng));
    ASSERT_EQ(NMO_OK, nmo_bb_virtools_register(reloaded_eng));
    ASSERT_EQ(NMO_OK, nmo_engine_start(reloaded_eng, NMO_ENGINE_START_ALL));

    nmo_object_t *r_child = find_doc_obj(file_doc, "ChildEnt");
    ASSERT_TRUE(nmo_engine_message_type(reloaded_eng, "RuntimeSidecarMsg") >= 0);
    int32_t r_attr = find_attr_type_by_name(reloaded_eng, "DynFloat");
    ASSERT_TRUE(r_attr >= 0);
    const void *out_data = NULL;
    size_t out_sz = 0u;
    ASSERT_EQ(NMO_OK, nmo_engine_object_attribute_value(
        reloaded_eng, r_child->id, r_attr, &out_data, &out_sz, NULL));
    float got_attr = 0.0f;
    ASSERT_EQ(sizeof(got_attr), out_sz);
    memcpy(&got_attr, out_data, sizeof(got_attr));
    ASSERT_FLOAT_EQ(6.25f, got_attr, 1e-5f);

    nmo_engine_destroy(reloaded_eng);
    nmo_document_release(mem_doc);
    nmo_document_release(file_doc);
    fixture_end(&f);
}

TEST(engine_export_sidecars, kernel_live_params_and_dataarray_columns)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t target_ent = fixture_create(&f, NMO_CID_3DENTITY, "ParamTarget");
    nmo_object_id_t p_int = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "PInt");
    nmo_object_id_t p_ref = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "PRef");
    nmo_object_id_t p_arr = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "PObjArr");
    nmo_object_id_t p_crv = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "PCurve2D");
    nmo_object_id_t p_msg = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "PMsg");
    nmo_object_id_t arr_id = fixture_create(&f, NMO_CID_DATAARRAY, "FullArray");

    nmo_arena_t *doc_arena = nmo_document_internal_arena(f.document);
    ((nmo_parameterlocal_state_t *)fixture_state(&f, p_int))->base.type_guid = CKPGUID_INT;
    ((nmo_parameterlocal_state_t *)fixture_state(&f, p_ref))->base.type_guid = CKPGUID_3DENTITY;
    nmo_parameterlocal_state_t *pa_doc = (nmo_parameterlocal_state_t *)fixture_state(&f, p_arr);
    const nmo_object_id_t init_arr[2] = {f.owner_id, 0u};
    ASSERT_EQ(NMO_OK, nmo_parameter_set_object_array(&pa_doc->base, doc_arena, init_arr, 2u));

    nmo_parameterlocal_state_t *pc_doc = (nmo_parameterlocal_state_t *)fixture_state(&f, p_crv);
    const nmo_curve2d_point_t init_pts[2] = {{.x = 0.0f, .y = 0.2f}, {.x = 1.0f, .y = 0.2f}};
    ASSERT_EQ(NMO_OK, nmo_parameter_set_2d_curve(&pc_doc->base, doc_arena, init_pts, 2u, 10.0f));
    ((nmo_parameterlocal_state_t *)fixture_state(&f, p_msg))->base.type_guid = CKPGUID_MESSAGE;

    nmo_dataarray_state_t *arr_s = (nmo_dataarray_state_t *)fixture_state(&f, arr_id);
    arr_s->column_count = 5u;
    arr_s->column_formats = (nmo_dataarray_column_format_t *)nmo_arena_alloc(
        doc_arena, 5u * sizeof(nmo_dataarray_column_format_t),
        _Alignof(nmo_dataarray_column_format_t));
    arr_s->column_formats[0] = (nmo_dataarray_column_format_t){.name = "CInt", .type = CKARRAYTYPE_INT};
    arr_s->column_formats[1] = (nmo_dataarray_column_format_t){.name = "CFlt", .type = CKARRAYTYPE_FLOAT};
    arr_s->column_formats[2] = (nmo_dataarray_column_format_t){.name = "CStr", .type = CKARRAYTYPE_STRING};
    arr_s->column_formats[3] = (nmo_dataarray_column_format_t){.name = "CObj", .type = CKARRAYTYPE_OBJECT};
    arr_s->column_formats[4] = (nmo_dataarray_column_format_t){
        .name = "CPrm", .type = CKARRAYTYPE_PARAMETER, .parameter_type_guid = CKPGUID_INT,
    };
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    ASSERT_EQ(NMO_OK, eng_load_parameter_object(f.engine, p_int));
    ASSERT_EQ(NMO_OK, eng_load_parameter_object(f.engine, p_ref));
    ASSERT_EQ(NMO_OK, eng_load_parameter_object(f.engine, p_arr));
    ASSERT_EQ(NMO_OK, eng_load_parameter_object(f.engine, p_crv));
    ASSERT_EQ(NMO_OK, eng_load_parameter_object(f.engine, p_msg));

    int32_t new_int = 777;
    ASSERT_EQ(NMO_OK, eng_param_write(f.engine, eng_live_value_parameter(f.engine, p_int), &new_int, sizeof(new_int)));
    ASSERT_EQ(NMO_OK, eng_param_write(f.engine, eng_live_value_parameter(f.engine, p_ref), &target_ent, sizeof(target_ent)));

    /* Write [f.owner_id (id=1), 0 (null), target_ent] into PObjArr */
    nmo_object_id_t live_arr_ids[3] = {f.owner_id, 0u, target_ent};
    ASSERT_EQ(NMO_OK, eng_param_write(
        f.engine, eng_live_value_parameter(f.engine, p_arr), live_arr_ids, sizeof(live_arr_ids)));

    /* Update midpoint y in PCurve2D buffer */
    eng_param_t *live_crv = eng_live_value_parameter(f.engine, p_crv);
    ASSERT_NOT_NULL(live_crv);
    const eng_value_t *crv_v = eng_param_value(f.engine, live_crv);
    ASSERT_TRUE(crv_v != NULL && crv_v->size >= sizeof(nmo_curve2d_point_t) + 12u);
    const nmo_curve2d_point_t *ro_pts = NULL;
    uint32_t pt_cnt = 0u;
    float ro_coeff = 0.0f;
    ASSERT_TRUE(eng_curve2d_points(crv_v->data, crv_v->size, &ro_pts, &pt_cnt, &ro_coeff));
    ASSERT_EQ(2u, pt_cnt);
    ASSERT_FLOAT_EQ(10.0f, ro_coeff, 1e-4f);
    uint8_t *mut_bytes = (uint8_t *)eng_storage_alloc(f.engine->host_allocator, crv_v->size);
    memcpy(mut_bytes, crv_v->data, crv_v->size);
    nmo_curve2d_point_t patched = ro_pts[0];
    patched.y = 0.85f;
    size_t pt_off = crv_v->size - pt_cnt * sizeof(nmo_curve2d_point_t);
    memcpy(mut_bytes + pt_off, &patched, sizeof(patched));
    ASSERT_EQ(NMO_OK, eng_param_write(f.engine, live_crv, mut_bytes, crv_v->size));
    eng_storage_free(f.engine->host_allocator, mut_bytes);

    int32_t msg_idx = nmo_engine_register_message_type(f.engine, "ParamMsg");
    ASSERT_TRUE(msg_idx >= 0);
    ASSERT_EQ(NMO_OK, eng_param_write(f.engine, eng_live_value_parameter(f.engine, p_msg), &msg_idx, sizeof(msg_idx)));

    /* Populate all 5 columns in FullArray including synthetic CKParameterOut cell */
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, arr_id, -1, NULL));
    float fval = 3.5f;
    uint32_t fbits = 0u;
    memcpy(&fbits, &fval, sizeof(fbits));
    int32_t pcell_val = 909;
    const nmo_engine_cell_t cells[5] = {
        {.type = CKARRAYTYPE_INT, .value = 123u},
        {.type = CKARRAYTYPE_FLOAT, .value = fbits},
        {.type = CKARRAYTYPE_STRING, .text = "CellText"},
        {.type = CKARRAYTYPE_OBJECT, .value = target_ent},
        {.type = CKARRAYTYPE_PARAMETER, .data = &pcell_val, .size = sizeof(pcell_val), .parameter_type = CKPGUID_INT},
    };
    for (int32_t c = 0; c < 5; ++c) {
        ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, arr_id, 0, c, &cells[c]));
    }

    nmo_document_t *mem_doc = NULL, *file_doc = NULL;
    export_save_and_reload(f.engine, f.ctx, "m2_sidecars_params.nmo", &mem_doc, &file_doc);

    nmo_engine_t *re = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(file_doc, NULL, &re));
    ASSERT_EQ(NMO_OK, nmo_bb_virtools_register(re));
    ASSERT_EQ(NMO_OK, nmo_engine_start(re, NMO_ENGINE_START_ALL));

    nmo_object_t *r_owner = find_doc_obj(file_doc, "Owner");
    nmo_object_t *r_tgt = find_doc_obj(file_doc, "ParamTarget");
    nmo_object_t *r_arr = find_doc_obj(file_doc, "FullArray");
    ASSERT_NOT_NULL(r_owner);
    ASSERT_NOT_NULL(r_tgt);
    ASSERT_NOT_NULL(r_arr);

    /* Reloaded parameter values */
    const nmo_parameter_state_t *rp_int = nmo_parameter_get_state(find_doc_obj(file_doc, "PInt"));
    int32_t got_int = 0;
    memcpy(&got_int, rp_int->buffer_data.data, sizeof(got_int));
    ASSERT_EQ(777, got_int);

    const nmo_parameter_state_t *rp_ref = nmo_parameter_get_state(find_doc_obj(file_doc, "PRef"));
    ASSERT_EQ(r_tgt->id, nmo_parameter_object_id(rp_ref));

    nmo_object_id_t re_arr_id = find_doc_obj(file_doc, "PObjArr")->id;
    ASSERT_EQ(NMO_OK, eng_load_parameter_object(re, re_arr_id));
    eng_param_t *re_arr_p = eng_live_value_parameter(re, re_arr_id);
    ASSERT_NOT_NULL(re_arr_p);
    ASSERT_EQ(3u * sizeof(nmo_object_id_t), eng_param_value(re, re_arr_p)->size);
    nmo_object_id_t got_arr[3];
    memcpy(got_arr, eng_param_value(re, re_arr_p)->data, sizeof(got_arr));
    ASSERT_EQ(r_owner->id, got_arr[0]);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, got_arr[1]);
    ASSERT_EQ(r_tgt->id, got_arr[2]);

    nmo_object_id_t re_crv_id = find_doc_obj(file_doc, "PCurve2D")->id;
    ASSERT_EQ(NMO_OK, eng_load_parameter_object(re, re_crv_id));
    ASSERT_FLOAT_EQ(0.85f, nmo_engine_parameter_curve_y(re, re_crv_id, 0.0f), 1e-4f);
    ASSERT_EQ(nmo_engine_message_type(re, "ParamMsg"),
              (int32_t)nmo_parameter_get_state(find_doc_obj(file_doc, "PMsg"))->manager_value);

    /* Reloaded DataArray cells across all 5 column types */
    nmo_engine_cell_t out_c;
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(re, r_arr->id, 0, 0, &out_c));
    ASSERT_EQ(123u, out_c.value);
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(re, r_arr->id, 0, 2, &out_c));
    ASSERT_STR_EQ("CellText", out_c.text);
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(re, r_arr->id, 0, 3, &out_c));
    ASSERT_EQ(r_tgt->id, out_c.value);
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(re, r_arr->id, 0, 4, &out_c));
    ASSERT_EQ(sizeof(int32_t), out_c.size);
    int32_t got_pcell = 0;
    memcpy(&got_pcell, out_c.data, sizeof(got_pcell));
    ASSERT_EQ(909, got_pcell);

    nmo_engine_destroy(re);
    nmo_document_release(mem_doc);
    nmo_document_release(file_doc);
    fixture_end(&f);
}

TEST(engine_export_sidecars, domain_grid_layer_portal_and_synchro_roundtrip)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t grid_id = fixture_create(&f, NMO_CID_GRID, "MainGrid");
    nmo_object_id_t layer_id = fixture_create(&f, NMO_CID_LAYER, "TerrainLayer");
    nmo_grid_state_t *gs = (nmo_grid_state_t *)fixture_state(&f, grid_id);
    gs->width = 2;
    gs->length = 2;
    gs->priority = 3;
    gs->has_grid_data = 1u;
    const nmo_grid_layer_t gl = {.ref = nmo_ref_from_id(layer_id), .chunk = NULL};
    ASSERT_EQ(NMO_OK, nmo_array_append(&gs->layers, &gl));
    nmo_layer_state_t *ls = (nmo_layer_state_t *)fixture_state(&f, layer_id);
    ls->has_layer_data = 1u;
    ls->grid = nmo_ref_from_id(grid_id);
    const int32_t init_sq[4] = {0, 0, 0, 0};
    ls->square_data = nmo_arena_alloc(nmo_document_internal_arena(f.document), sizeof(init_sq), _Alignof(int32_t));
    memcpy(ls->square_data, init_sq, sizeof(init_sq));
    ls->square_data_size = sizeof(init_sq);
    ls->has_square_data = 1u;

    nmo_object_id_t p1 = fixture_create(&f, NMO_CID_PLACE, "PlaceA");
    nmo_object_id_t p2 = fixture_create(&f, NMO_CID_PLACE, "PlaceB");
    nmo_object_id_t portal = fixture_create(&f, NMO_CID_3DENTITY, "PortalDoor");
    nmo_object_id_t syn_id = fixture_create(&f, NMO_CID_SYNCHRO, "GateSync");
    nmo_object_id_t cs_id = fixture_create(&f, NMO_CID_CRITICALSECTION, "CritSec");
    nmo_object_id_t st_id = fixture_create(&f, NMO_CID_STATE, "StateObj");
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    eng_grid_t *grid = eng_grid(f.engine, grid_id);
    ASSERT_NOT_NULL(grid);
    int32_t ltype = eng_grid_type_from_name(f.engine, "TerrainLayer");
    ASSERT_TRUE(ltype > 0);
    eng_layer_t *layer = eng_grid_layer(f.engine, grid, ltype);
    ASSERT_NOT_NULL(layer);
    eng_layer_set_value(grid, layer, 1, 1, 88);

    eng_entity_at(f.engine, eng_entity_index(f.engine, portal))->entity_flags |= CK_3DENTITY_PORTAL;
    ASSERT_TRUE(eng_place_add_portal(f.engine, p1, p2, portal));

    eng_synchro_t *syn = eng_synchro(f.engine, syn_id);
    ASSERT_NOT_NULL(syn);
    syn->max_waiters = 3;
    ASSERT_FALSE(eng_rendezvous_pass(f.engine, syn, f.owner_id));

    eng_synchro_t *cs = eng_synchro(f.engine, cs_id);
    ASSERT_NOT_NULL(cs);
    ASSERT_TRUE(eng_critical_enter(cs, f.owner_id));

    eng_synchro_t *st_rt = eng_synchro(f.engine, st_id);
    ASSERT_NOT_NULL(st_rt);
    st_rt->is_state = true;
    st_rt->state_active = true;

    nmo_document_t *mem_doc = NULL, *file_doc = NULL;
    export_save_and_reload(f.engine, f.ctx, "m2_sidecars_domains1.nmo", &mem_doc, &file_doc);

    const nmo_layer_state_t *r_layer =
        (const nmo_layer_state_t *)find_doc_state(file_doc, "TerrainLayer");
    ASSERT_NOT_NULL(r_layer);
    ASSERT_EQ(4u * sizeof(int32_t), r_layer->square_data_size);
    const int32_t *sq = (const int32_t *)r_layer->square_data;
    ASSERT_EQ(88, sq[3]);

    const nmo_place_state_t *r_p1 = (const nmo_place_state_t *)find_doc_state(file_doc, "PlaceA");
    ASSERT_EQ(1u, r_p1->portals.count);
    const nmo_place_portal_entry_t *pe = NMO_ARRAY_DATA(nmo_place_portal_entry_t, &r_p1->portals);
    ASSERT_EQ(find_doc_obj(file_doc, "PlaceB")->id, nmo_ref_runtime_id(&pe->place));
    ASSERT_EQ(find_doc_obj(file_doc, "PortalDoor")->id, nmo_ref_runtime_id(&pe->portal));

    const nmo_synchro_state_t *r_syn =
        (const nmo_synchro_state_t *)find_doc_state(file_doc, "GateSync");
    ASSERT_EQ(3, r_syn->max_waiters);
    ASSERT_EQ(1u, r_syn->arrived_ids.count);
    const nmo_criticalsection_state_t *r_cs =
        (const nmo_criticalsection_state_t *)find_doc_state(file_doc, "CritSec");
    ASSERT_EQ(find_doc_obj(file_doc, "Owner")->id, nmo_ref_runtime_id(&r_cs->object_in_section));
    const nmo_state_state_t *r_st =
        (const nmo_state_state_t *)find_doc_state(file_doc, "StateObj");
    ASSERT_EQ(1, r_st->event_flag);

    nmo_document_release(mem_doc);
    nmo_document_release(file_doc);
    fixture_end(&f);
}

TEST(engine_export_sidecars, domain_animation_material_texture_and_sprite_roundtrip)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_arena_t *doc_arena = nmo_document_internal_arena(f.document);
    nmo_object_id_t ka_id = fixture_create(&f, NMO_CID_KEYEDANIMATION, "KeyedAnim");
    nmo_object_id_t oa_id = fixture_create(&f, NMO_CID_OBJECTANIMATION, "RootObjAnim");
    nmo_object_id_t mat_id = fixture_create(&f, NMO_CID_MATERIAL, "TexGenMat");
    nmo_object_id_t tex_id = fixture_create(&f, NMO_CID_TEXTURE, "DynTex");
    nmo_object_id_t src_sp = fixture_create(&f, NMO_CID_SPRITE, "SrcSprite");
    nmo_object_id_t shr_sp = fixture_create(&f, NMO_CID_SPRITE, "SharedSprite");

    nmo_objectanimation_state_t *oas = (nmo_objectanimation_state_t *)fixture_state(&f, oa_id);
    oas->entity = nmo_ref_from_id(f.owner_id);
    oas->format = CKOBJANIM_FORMAT_NEWDATA;
    nmo_keyedanimation_state_t *kas = (nmo_keyedanimation_state_t *)fixture_state(&f, ka_id);
    kas->animation_count = 1u;
    kas->animation_ids = (nmo_ref_t *)nmo_arena_alloc(doc_arena, sizeof(nmo_ref_t), _Alignof(nmo_ref_t));
    kas->animation_ids[0] = nmo_ref_from_id(oa_id);

    nmo_sprite_state_t *src_s = (nmo_sprite_state_t *)fixture_state(&f, src_sp);
    src_s->has_bitmap_data = true;
    const uint8_t src_px[4] = {10u, 20u, 30u, 255u};
    src_s->bitmap.slot_count = 1u;
    src_s->bitmap.kind = CKTEXTURE_BITMAP_RAW;
    src_s->bitmap.raw_slots = (nmo_texture_raw_slot_t *)nmo_arena_alloc(
        doc_arena, sizeof(nmo_texture_raw_slot_t), _Alignof(nmo_texture_raw_slot_t));
    ASSERT_EQ(NMO_OK, nmo_texture_raw_slot_from_rgba32(doc_arena, src_px, 1, 1, &src_s->bitmap.raw_slots[0]));

    nmo_sprite_state_t *shr_s = (nmo_sprite_state_t *)fixture_state(&f, shr_sp);
    shr_s->has_sprite_ref = true;
    shr_s->sprite_ref = nmo_ref_from_id(src_sp);
    shr_s->has_bitmap_data = false;
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    /* Trigger keyed animation ready + root_animation offset directly via keyed runtime */
    ASSERT_EQ(oa_id, eng_keyed_animation_root(f.engine, ka_id));
    eng_animations_t *anims = eng_animations_state(f.engine);
    eng_keyed_animation_t *ka_rt = (eng_keyed_animation_t *)nmo_world_get_mut(
        f.engine->world, ka_id, anims->keyed_cid);
    ASSERT_NOT_NULL(ka_rt);
    ka_rt->offset = (nmo_vector_t){1.25f, -2.5f, 3.75f};

    /* Material texgen with referential */
    ASSERT_TRUE(eng_material_set_texgen(f.engine, mat_id, 2, f.owner_id));

    /* Texture with modified pixels & user mipmap */
    eng_texture_t *tx_rt = eng_texture(f.engine, tex_id);
    ASSERT_TRUE(eng_texture_create(f.engine, tx_rt, 2, 2, 0));
    eng_surface_t *tx_surf = eng_texture_surface(f.engine, tx_rt, 0);
    ASSERT_NOT_NULL(tx_surf);
    tx_surf->rgba[0] = 200u; tx_surf->rgba[1] = 100u; tx_surf->rgba[2] = 50u; tx_surf->rgba[3] = 255u;
    ASSERT_TRUE(eng_texture_use_user_levels(f.engine, tx_rt));

    /* Shared sprite gets its own live surface -> detaches from sprite_ref */
    eng_texture_t *sp_rt = eng_texture(f.engine, shr_sp);
    ASSERT_TRUE(eng_texture_create(f.engine, sp_rt, 3, 2, 0));
    eng_surface_t *sp_surf = eng_texture_surface(f.engine, sp_rt, 0);
    ASSERT_NOT_NULL(sp_surf);
    sp_surf->rgba[0] = 99u; sp_surf->rgba[3] = 255u;

    nmo_document_t *mem_doc = NULL, *file_doc = NULL;
    export_save_and_reload(f.engine, f.ctx, "m2_sidecars_domains2.nmo", &mem_doc, &file_doc);

    const nmo_objectanimation_state_t *r_oa =
        (const nmo_objectanimation_state_t *)find_doc_state(file_doc, "RootObjAnim");
    ASSERT_EQ(1u, r_oa->has_root_pos);
    ASSERT_FLOAT_EQ(1.25f, r_oa->root_pos.x, 1e-4f);
    ASSERT_FLOAT_EQ(-2.5f, r_oa->root_pos.y, 1e-4f);

    const nmo_texture_state_t *r_tex =
        (const nmo_texture_state_t *)find_doc_state(file_doc, "DynTex");
    ASSERT_EQ(CKTEXTURE_BITMAP_RAW, r_tex->bitmap_kind);
    ASSERT_EQ(1u, r_tex->slot_count);
    ASSERT_EQ(2, r_tex->raw_slots[0].width);
    ASSERT_EQ(1u, r_tex->has_user_mipmaps);

    const nmo_sprite_state_t *r_shr =
        (const nmo_sprite_state_t *)find_doc_state(file_doc, "SharedSprite");
    ASSERT_FALSE(r_shr->has_sprite_ref);
    ASSERT_TRUE(r_shr->has_bitmap_data);
    ASSERT_EQ(CKTEXTURE_BITMAP_RAW, r_shr->bitmap.kind);
    ASSERT_EQ(3, r_shr->bitmap.raw_slots[0].width);
    ASSERT_EQ(2, r_shr->bitmap.raw_slots[0].height);

    /* Verify reloaded engine sees texgen referential & sprite/texture dimensions */
    nmo_engine_t *re = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(file_doc, NULL, &re));
    ASSERT_EQ(NMO_OK, nmo_bb_virtools_register(re));
    ASSERT_EQ(NMO_OK, nmo_engine_start(re, NMO_ENGINE_START_ALL));

    nmo_engine_material_t r_mat_view = {0};
    ASSERT_TRUE(nmo_engine_material(re, find_doc_obj(file_doc, "TexGenMat")->id, &r_mat_view));
    ASSERT_EQ(2, r_mat_view.texgen);
    ASSERT_EQ(find_doc_obj(file_doc, "Owner")->id, r_mat_view.texgen_referential);

    nmo_engine_image_t r_img = {0};
    ASSERT_TRUE(nmo_engine_texture_image(re, find_doc_obj(file_doc, "DynTex")->id, &r_img));
    ASSERT_EQ(2, r_img.width);
    ASSERT_EQ(200u, r_img.rgba[0]);

    ASSERT_TRUE(nmo_engine_texture_image(re, find_doc_obj(file_doc, "SharedSprite")->id, &r_img));
    ASSERT_EQ(3, r_img.width);
    ASSERT_EQ(2, r_img.height);
    ASSERT_EQ(99u, r_img.rgba[0]);

    nmo_engine_destroy(re);
    nmo_document_release(mem_doc);
    nmo_document_release(file_doc);
    fixture_end(&f);
}

TEST(engine_export_sidecars, polish_params_curve_type_change_struct_attr_and_donotsave)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t host_ent = fixture_create(&f, NMO_CID_3DENTITY, "AttrHost");
    nmo_object_id_t p_switch = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "PSwitch");
    nmo_object_id_t p_curve_custom = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "PCurveCustom");
    nmo_object_id_t p_curve_clear = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "PCurveClear");
    nmo_object_id_t excl_param = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "ExclAttrParam");

    uint32_t floor_type = create_attr_type(
        &f, "StructAttr", CKPGUID_TEXGENREFEFFECT, "StructCat", NMO_CID_3DENTITY);
    uint32_t nosave_type = create_attr_type(
        &f, "NoSaveAttr", CKPGUID_INT, "StructCat", NMO_CID_3DENTITY);
    uint32_t excl_type = create_attr_type(
        &f, "ExclObjAttr", CKPGUID_INT, "StructCat", NMO_CID_3DENTITY);
    ASSERT_TRUE(floor_type != UINT32_MAX);
    ASSERT_TRUE(nosave_type != UINT32_MAX);
    ASSERT_TRUE(excl_type != UINT32_MAX);

    nmo_arena_t *doc_arena = nmo_document_internal_arena(f.document);
    ((nmo_parameterlocal_state_t *)fixture_state(&f, p_switch))->base.type_guid = CKPGUID_INT;

    nmo_parameterlocal_state_t *pcc = (nmo_parameterlocal_state_t *)fixture_state(&f, p_curve_custom);
    const nmo_curve2d_point_t init_pts[2] = {{.x = 0.0f, .y = 0.1f}, {.x = 1.0f, .y = 0.9f}};
    ASSERT_EQ(NMO_OK, nmo_parameter_set_2d_curve(&pcc->base, doc_arena, init_pts, 2u, 27.5f));

    nmo_parameterlocal_state_t *pcl = (nmo_parameterlocal_state_t *)fixture_state(&f, p_curve_clear);
    ASSERT_EQ(NMO_OK, nmo_parameter_set_2d_curve(&pcl->base, doc_arena, init_pts, 2u, 15.0f));

    nmo_parameterlocal_state_t *pex = (nmo_parameterlocal_state_t *)fixture_state(&f, excl_param);
    pex->base.type_guid = CKPGUID_INT;
    pex->base.mode = CKPARAM_MODE_BUFFER;
    pex->base.has_state = true;
    int32_t excl_v = 88;
    ASSERT_EQ(NMO_OK, nmo_array_resize(&pex->base.buffer_data, sizeof(excl_v)));
    memcpy(pex->base.buffer_data.data, &excl_v, sizeof(excl_v));
    nmo_object_t *excl_doc_obj = nmo_object_repository_find_by_id(f.repo, excl_param);
    ASSERT_NOT_NULL(excl_doc_obj);
    excl_doc_obj->flags |= CK_OBJECT_NOTTOBESAVED;

    /* Attach ExclObjAttr referencing excl_param directly on AttrHost before start. */
    nmo_beobject_state_t *host_be = (nmo_beobject_state_t *)fixture_state(&f, host_ent);
    ASSERT_EQ(NMO_OK, nmo_array_resize(&host_be->attributes, 1u));
    NMO_ARRAY_DATA(nmo_beobject_attribute_t, &host_be->attributes)[0] = (nmo_beobject_attribute_t){
        .type_id = excl_type,
        .parameter = nmo_ref_from_id(excl_param),
    };
    host_be->has_attributes_section = 1u;

    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    /* Switch PSwitch from CKPGUID_INT to CKPGUID_FLOAT at runtime */
    ASSERT_EQ(NMO_OK, eng_load_parameter_object(f.engine, p_switch));
    eng_param_t *sw = eng_live_value_parameter(f.engine, p_switch);
    ASSERT_NOT_NULL(sw);
    sw->type = CKPGUID_FLOAT;
    sw->type_desc = nmo_type_registry_find_by_guid(f.engine->types, CKPGUID_FLOAT);
    float sw_f = 4.25f;
    ASSERT_EQ(NMO_OK, eng_param_write(f.engine, sw, &sw_f, sizeof(sw_f)));

    /* Clear PCurveClear points to 0 at runtime while leaving PCurveCustom at 27.5 */
    ASSERT_EQ(NMO_OK, eng_load_parameter_object(f.engine, p_curve_custom));
    ASSERT_EQ(NMO_OK, eng_load_parameter_object(f.engine, p_curve_clear));
    eng_param_t *clr_p = eng_live_value_parameter(f.engine, p_curve_clear);
    ASSERT_NOT_NULL(clr_p);
    ASSERT_EQ(NMO_OK, eng_param_clear(f.engine, clr_p));

    /* Add StructAttr with inline 2-int fields + NoSaveAttr marked DONOTSAVE */
    ASSERT_TRUE(nmo_engine_object_set_attribute(f.engine, host_ent, (int32_t)floor_type));
    ASSERT_TRUE(nmo_engine_object_set_attribute(f.engine, host_ent, (int32_t)nosave_type));
    NMO_ARRAY_DATA(eng_attribute_type_t, &f.engine->attributes.types)[nosave_type].flags |=
        CK_ATTRIBUT_DONOTSAVE;
    eng_attribute_t *st_attr = eng_attribute_find(f.engine, host_ent, (int32_t)floor_type);
    ASSERT_NOT_NULL(st_attr);
    st_attr->fields = (int32_t *)eng_storage_calloc(f.engine->world_allocator, 2u, sizeof(int32_t));
    ASSERT_NOT_NULL(st_attr->fields);
    st_attr->fields[0] = 17;
    st_attr->fields[1] = -31;
    st_attr->field_count = 2u;

    nmo_document_t *mem_doc = NULL, *file_doc = NULL;
    export_save_and_reload(f.engine, f.ctx, "m2_polish_params.nmo", &mem_doc, &file_doc);

    /* Excluded parameter must not be duplicated when ExclObjAttr references it. */
    ASSERT_NULL(find_doc_obj(file_doc, "ExclAttrParam"));

    const nmo_parameter_state_t *r_sw = nmo_parameter_get_state(find_doc_obj(file_doc, "PSwitch"));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_FLOAT, r_sw->type_guid));
    ASSERT_EQ(sizeof(float), r_sw->buffer_data.count);
    float got_f = 0.0f;
    memcpy(&got_f, r_sw->buffer_data.data, sizeof(got_f));
    ASSERT_FLOAT_EQ(4.25f, got_f, 1e-4f);

    nmo_engine_t *re = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(file_doc, NULL, &re));
    ASSERT_EQ(NMO_OK, nmo_bb_virtools_register(re));
    ASSERT_EQ(NMO_OK, nmo_engine_start(re, NMO_ENGINE_START_ALL));

    nmo_object_id_t r_cc_id = find_doc_obj(file_doc, "PCurveCustom")->id;
    ASSERT_EQ(NMO_OK, eng_load_parameter_object(re, r_cc_id));
    const eng_value_t *cc_v = eng_param_value(re, eng_live_value_parameter(re, r_cc_id));
    const nmo_curve2d_point_t *ro_pts = NULL;
    uint32_t pt_cnt = 0u;
    float ro_coeff = 0.0f;
    ASSERT_TRUE(eng_curve2d_points(cc_v->data, cc_v->size, &ro_pts, &pt_cnt, &ro_coeff));
    ASSERT_EQ(2u, pt_cnt);
    ASSERT_FLOAT_EQ(27.5f, ro_coeff, 1e-4f);

    nmo_object_id_t r_cl_id = find_doc_obj(file_doc, "PCurveClear")->id;
    ASSERT_EQ(NMO_OK, eng_load_parameter_object(re, r_cl_id));
    const eng_value_t *cl_v = eng_param_value(re, eng_live_value_parameter(re, r_cl_id));
    ASSERT_TRUE(eng_curve2d_points(cl_v->data, cl_v->size, &ro_pts, &pt_cnt, &ro_coeff));
    ASSERT_EQ(0u, pt_cnt);

    ASSERT_EQ(-1, find_attr_type_by_name(re, "NoSaveAttr"));
    int32_t r_struct_t = find_attr_type_by_name(re, "StructAttr");
    ASSERT_TRUE(r_struct_t >= 0);
    nmo_object_t *r_host = find_doc_obj(file_doc, "AttrHost");
    eng_attribute_t *r_st_attr = eng_attribute_find(re, r_host->id, r_struct_t);
    ASSERT_NOT_NULL(r_st_attr);
    ASSERT_EQ(2u, r_st_attr->field_count);
    ASSERT_NOT_NULL(r_st_attr->fields);
    ASSERT_EQ(17, r_st_attr->fields[0]);
    ASSERT_EQ(-31, r_st_attr->fields[1]);

    const nmo_beobject_state_t *r_host_be = (const nmo_beobject_state_t *)nmo_object_get_state(r_host);
    /* Only StructAttr and ExclObjAttr (skipped param -> no synthetic) or StructAttr: check count <= 2 and no NoSaveAttr. */
    int32_t r_excl_t = find_attr_type_by_name(re, "ExclObjAttr");
    for (size_t i = 0u; i < r_host_be->attributes.count; ++i) {
        uint32_t t = NMO_ARRAY_DATA(nmo_beobject_attribute_t, &r_host_be->attributes)[i].type_id;
        ASSERT_TRUE(t == (uint32_t)r_struct_t || (r_excl_t >= 0 && t == (uint32_t)r_excl_t));
    }

    nmo_engine_destroy(re);
    nmo_document_release(mem_doc);
    nmo_document_release(file_doc);
    fixture_end(&f);
}

TEST(engine_export_sidecars, polish_texture_growth_mipmaps_readonly_and_material_preserve)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t grow_tex = fixture_create(&f, NMO_CID_TEXTURE, "GrowTex");
    nmo_object_id_t ro_tex = fixture_create(&f, NMO_CID_TEXTURE, "ReadOnlyTex");
    nmo_object_id_t leg_tex = fixture_create(&f, NMO_CID_TEXTURE, "UntouchedLegacyTex");
    nmo_object_id_t base_sp = fixture_create(&f, NMO_CID_SPRITE, "BaseSp2");
    nmo_object_id_t shr_sp = fixture_create(&f, NMO_CID_SPRITE, "SharedSp2");
    nmo_object_id_t bump_mat = fixture_create(&f, NMO_CID_MATERIAL, "BumpMat");
    nmo_object_id_t bump_prm = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "BumpParam");
    nmo_object_id_t tg_mat = fixture_create(&f, NMO_CID_MATERIAL, "UpdateTexGenMat");
    nmo_object_id_t tg_prm = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "ExistingTexGenParam");
    nmo_object_id_t tg_peer = fixture_create(&f, NMO_CID_MATERIAL, "OtherTexGenMat");

    nmo_arena_t *doc_arena = nmo_document_internal_arena(f.document);
    uint8_t px4[16] = {
        11u, 22u, 33u, 255u, 44u, 55u, 66u, 255u,
        77u, 88u, 99u, 255u, 111u, 122u, 133u, 255u,
    };

    /* ReadOnlyTex has raw pixels + filename keep_me.tga */
    nmo_texture_state_t *ro_ts = (nmo_texture_state_t *)fixture_state(&f, ro_tex);
    nmo_texture_raw_slot_t *ro_raw = (nmo_texture_raw_slot_t *)nmo_arena_alloc(
        doc_arena, sizeof(*ro_raw), _Alignof(nmo_texture_raw_slot_t));
    ASSERT_EQ(NMO_OK, nmo_texture_raw_slot_from_rgba32(doc_arena, px4, 2, 2, ro_raw));
    char **ro_names = (char **)nmo_arena_alloc(doc_arena, sizeof(char *), _Alignof(char *));
    ro_names[0] = (char *)nmo_arena_strdup(doc_arena, "keep_me.tga");
    nmo_bitmap_slots_t ro_slots = {
        .kind = CKTEXTURE_BITMAP_RAW,
        .slot_count = 1u,
        .raw_slots = ro_raw,
        .has_slot_filenames = 1u,
        .slot_filenames = ro_names,
    };
    nmo_texture_apply_bitmap_slots(ro_ts, &ro_slots);

    /* GrowTex starts 2x2 with 1 slot + 1 user mipmap level (to be cleared when recreated 4x4) */
    nmo_texture_state_t *gr_ts = (nmo_texture_state_t *)fixture_state(&f, grow_tex);
    nmo_texture_raw_slot_t *gr_raw = (nmo_texture_raw_slot_t *)nmo_arena_alloc(
        doc_arena, sizeof(*gr_raw), _Alignof(nmo_texture_raw_slot_t));
    ASSERT_EQ(NMO_OK, nmo_texture_raw_slot_from_rgba32(doc_arena, px4, 2, 2, gr_raw));
    nmo_bitmap_slots_t gr_slots = {.kind = CKTEXTURE_BITMAP_RAW, .slot_count = 1u, .raw_slots = gr_raw};
    nmo_texture_apply_bitmap_slots(gr_ts, &gr_slots);
    nmo_texture_raw_slot_t *gr_mip = (nmo_texture_raw_slot_t *)nmo_arena_alloc(
        doc_arena, sizeof(*gr_mip), _Alignof(nmo_texture_raw_slot_t));
    ASSERT_EQ(NMO_OK, nmo_texture_raw_slot_from_rgba32(doc_arena, px4, 1, 1, gr_mip));
    ASSERT_EQ(NMO_OK, nmo_texture_set_user_mipmaps(gr_ts, gr_mip, 1u));

    /* UntouchedLegacyTex has pre-v5 legacy flags and zero runtime edits */
    nmo_texture_state_t *lg_ts = (nmo_texture_state_t *)fixture_state(&f, leg_tex);
    lg_ts->has_oldtexonly = 0u;
    lg_ts->has_legacy_video_format = 1u;
    lg_ts->legacy_use_mipmap = 1;
    lg_ts->mipmap_level = UINT8_MAX;
    lg_ts->is_transparent = 1u;

    /* BaseSp2 & SharedSp2 */
    nmo_sprite_state_t *bsp = (nmo_sprite_state_t *)fixture_state(&f, base_sp);
    nmo_texture_raw_slot_t *sp_raw = (nmo_texture_raw_slot_t *)nmo_arena_alloc(
        doc_arena, sizeof(*sp_raw), _Alignof(nmo_texture_raw_slot_t));
    ASSERT_EQ(NMO_OK, nmo_texture_raw_slot_from_rgba32(doc_arena, px4, 2, 2, sp_raw));
    bsp->has_bitmap_data = true;
    bsp->bitmap = (nmo_bitmap_slots_t){.kind = CKTEXTURE_BITMAP_RAW, .slot_count = 1u, .raw_slots = sp_raw};
    nmo_sprite_state_t *ssp = (nmo_sprite_state_t *)fixture_state(&f, shr_sp);
    ssp->has_sprite_ref = true;
    ssp->sprite_ref = nmo_ref_from_id(base_sp);

    /* Non-texgen BumpMat (effect=5) and existing TexGenMat (effect=1 -> updated to 2 + owner) */
    nmo_parameterlocal_state_t *bp_s = (nmo_parameterlocal_state_t *)fixture_state(&f, bump_prm);
    bp_s->base.type_guid = CKPGUID_INT;
    bp_s->base.mode = CKPARAM_MODE_BUFFER;
    bp_s->base.has_state = true;
    int32_t bp_val = 5;
    ASSERT_EQ(NMO_OK, nmo_array_resize(&bp_s->base.buffer_data, sizeof(bp_val)));
    memcpy(bp_s->base.buffer_data.data, &bp_val, sizeof(bp_val));
    nmo_material_state_t *bm_s = (nmo_material_state_t *)fixture_state(&f, bump_mat);
    bm_s->has_effect = 1u;
    bm_s->effect = 5u;
    bm_s->has_effect_param = 1u;
    bm_s->effect_parameter = nmo_ref_from_id(bump_prm);

    nmo_parameterlocal_state_t *tgp_s = (nmo_parameterlocal_state_t *)fixture_state(&f, tg_prm);
    tgp_s->base.type_guid = CKPGUID_TEXGENEFFECT;
    tgp_s->base.mode = CKPARAM_MODE_BUFFER;
    tgp_s->base.has_state = true;
    uint32_t tg_v0 = 1u;
    ASSERT_EQ(NMO_OK, nmo_array_resize(&tgp_s->base.buffer_data, sizeof(tg_v0)));
    memcpy(tgp_s->base.buffer_data.data, &tg_v0, sizeof(tg_v0));
    nmo_material_state_t *tgm_s = (nmo_material_state_t *)fixture_state(&f, tg_mat);
    tgm_s->has_effect = 1u;
    tgm_s->effect = 1u;
    tgm_s->has_effect_param = 1u;
    tgm_s->effect_parameter = nmo_ref_from_id(tg_prm);
    nmo_material_state_t *peer = fixture_state(&f, tg_peer);
    peer->has_effect = peer->has_effect_param = 1;
    peer->effect = 1;
    peer->effect_parameter = nmo_ref_from_id(tg_prm);

    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    /* Grow GrowTex to 2 slots AND recreate at 4x4 (drops stale user mipmap level). */
    eng_texture_t *gr_rt = eng_texture(f.engine, grow_tex);
    ASSERT_NOT_NULL(gr_rt);
    ASSERT_TRUE(eng_texture_create(f.engine, gr_rt, 4, 4, 0));
    ASSERT_TRUE(eng_texture_create(f.engine, gr_rt, 4, 4, 1));
    eng_surface_t *gr_s1 = eng_texture_surface_mut(f.engine, gr_rt, 1);
    ASSERT_NOT_NULL(gr_s1);
    gr_s1->rgba[0] = 222u;

    /* Read-only queries must NOT dirty ReadOnlyTex or detach SharedSp2. */
    const float uv[2] = {0.25f, 0.25f};
    float sampled[4] = {0};
    (void)nmo_engine_bitmap_sample(f.engine, ro_tex, 0, uv, true, VXTEXTURE_ADDRESSCLAMP, sampled);
    nmo_engine_image_t sp_img = {0};
    ASSERT_TRUE(nmo_engine_sprite_image(f.engine, shr_sp, &sp_img));

    /* Two overrides on one shared source parameter. */
    eng_save_ic(f.engine, bump_mat);
    eng_restore_ic(f.engine, bump_mat);
    ASSERT_TRUE(eng_material_set_texgen(f.engine, tg_mat, 2, f.owner_id));
    ASSERT_TRUE(eng_material_set_texgen(f.engine, tg_peer, 3, 0));

    nmo_document_t *mem_doc = NULL, *file_doc = NULL;
    export_save_and_reload(f.engine, f.ctx, "m2_polish_tex_mat.nmo", &mem_doc, &file_doc);

    const nmo_texture_state_t *r_gr = (const nmo_texture_state_t *)find_doc_state(file_doc, "GrowTex");
    ASSERT_EQ(2u, r_gr->slot_count);
    ASSERT_EQ(4, r_gr->raw_slots[1].width);
    ASSERT_EQ(0u, r_gr->has_user_mipmaps);

    const nmo_texture_state_t *r_ro = (const nmo_texture_state_t *)find_doc_state(file_doc, "ReadOnlyTex");
    ASSERT_TRUE(r_ro->has_slot_filenames);
    ASSERT_STR_EQ("keep_me.tga", r_ro->slot_filenames[0]);

    const nmo_texture_state_t *r_lg = (const nmo_texture_state_t *)find_doc_state(file_doc, "UntouchedLegacyTex");
    ASSERT_EQ(0u, r_lg->has_legacy_video_format);
    ASSERT_EQ(UINT8_MAX, r_lg->mipmap_level);
    ASSERT_EQ(1u, r_lg->is_transparent);

    const nmo_sprite_state_t *r_ssp = (const nmo_sprite_state_t *)find_doc_state(file_doc, "SharedSp2");
    ASSERT_TRUE(r_ssp->has_sprite_ref);

    const nmo_material_state_t *r_bm = (const nmo_material_state_t *)find_doc_state(file_doc, "BumpMat");
    ASSERT_EQ(5u, r_bm->effect);
    ASSERT_EQ(find_doc_obj(file_doc, "BumpParam")->id, nmo_ref_runtime_id(&r_bm->effect_parameter));

    const nmo_parameterlocal_state_t *original = find_doc_state(file_doc, "ExistingTexGenParam");
    ASSERT_EQ(sizeof(tg_v0), original->base.buffer_data.count);
    ASSERT_MEM_EQ(&tg_v0, original->base.buffer_data.data, sizeof(tg_v0));

    nmo_engine_t *reloaded = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(file_doc, NULL, &reloaded));
    nmo_engine_material_t view;
    ASSERT_TRUE(nmo_engine_material(reloaded, find_doc_obj(file_doc, "UpdateTexGenMat")->id, &view));
    ASSERT_EQ(2, view.texgen);
    ASSERT_EQ(find_doc_obj(file_doc, "Owner")->id, view.texgen_referential);
    ASSERT_TRUE(nmo_engine_material(reloaded, find_doc_obj(file_doc, "OtherTexGenMat")->id, &view));
    ASSERT_EQ(3, view.texgen);
    ASSERT_EQ(0u, view.texgen_referential);
    /* Reapplying both saved overrides keeps their existing parameters. */
    ASSERT_TRUE(nmo_engine_material_set_texgen(reloaded,
        find_doc_obj(file_doc, "OtherTexGenMat")->id, 3, 0));
    ASSERT_TRUE(nmo_engine_material_set_texgen(reloaded,
        find_doc_obj(file_doc, "UpdateTexGenMat")->id, 2, find_doc_obj(file_doc, "Owner")->id));
    nmo_engine_export_options_t snapshot = nmo_engine_export_options_default();
    snapshot.flags = NMO_ENGINE_EXPORT_NO_SAVE_HOOKS;
    nmo_document_t *again = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(reloaded, &snapshot, &again, NULL));
    ASSERT_EQ(nmo_document_object_count(file_doc), nmo_document_object_count(again));
    nmo_document_release(again);
    nmo_engine_destroy(reloaded);

    nmo_document_release(mem_doc);
    nmo_document_release(file_doc);
    fixture_end(&f);
}

TEST(engine_export_sidecars, polish_cold_keyed_anim_portal_filter_and_curvepoint_sync)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t ka_id = fixture_create(&f, NMO_CID_KEYEDANIMATION, "ColdKA");
    nmo_object_id_t oa_root = fixture_create(&f, NMO_CID_OBJECTANIMATION, "ColdRootOA");
    nmo_object_id_t oa_child = fixture_create(&f, NMO_CID_OBJECTANIMATION, "ColdChildOA");
    nmo_object_id_t oa_none = fixture_create(&f, NMO_CID_OBJECTANIMATION, "ColdNoneOA");
    nmo_object_id_t root_ent = fixture_create(&f, NMO_CID_3DENTITY, "KARootEnt");
    nmo_object_id_t ch_ent = fixture_create(&f, NMO_CID_3DENTITY, "KAChildEnt");
    nmo_object_id_t place_a = fixture_create(&f, NMO_CID_PLACE, "PlaceA");
    nmo_object_id_t place_b = fixture_create(&f, NMO_CID_PLACE, "PlaceB");
    nmo_object_id_t portal_excl = fixture_create(&f, NMO_CID_3DENTITY, "PortalExcl");
    nmo_object_id_t curve = fixture_create(&f, NMO_CID_CURVE, "SyncCurve");
    nmo_object_id_t cp1 = fixture_create(&f, NMO_CID_CURVEPOINT, "SyncCP1");
    nmo_object_id_t cp2 = fixture_create(&f, NMO_CID_CURVEPOINT, "SyncCP2");

    nmo_object_t *pexcl_doc = nmo_object_repository_find_by_id(f.repo, portal_excl);
    ASSERT_NOT_NULL(pexcl_doc);
    pexcl_doc->flags |= CK_OBJECT_NOTTOBESAVED;

    nmo_arena_t *doc_arena = nmo_document_internal_arena(f.document);
    nmo_3dentity_state_t *c3d = (nmo_3dentity_state_t *)fixture_state(&f, ch_ent);
    c3d->parent = nmo_ref_from_id(root_ent);

    nmo_objectanimation_state_t *oar_s = (nmo_objectanimation_state_t *)fixture_state(&f, oa_root);
    oar_s->format = CKOBJANIM_FORMAT_CONTROLLERS;
    oar_s->has_root_pos = 1u;
    oar_s->entity = nmo_ref_from_id(root_ent);

    nmo_objectanimation_state_t *oac_s = (nmo_objectanimation_state_t *)fixture_state(&f, oa_child);
    oac_s->format = CKOBJANIM_FORMAT_CONTROLLERS;
    oac_s->has_root_pos = 1u;
    oac_s->entity = nmo_ref_from_id(ch_ent);

    nmo_objectanimation_state_t *oan_s = (nmo_objectanimation_state_t *)fixture_state(&f, oa_none);
    oan_s->format = CKOBJANIM_FORMAT_NONE;
    oan_s->has_root_pos = 0u;
    oan_s->entity = nmo_ref_from_id(ch_ent);

    nmo_keyedanimation_state_t *ka_s = (nmo_keyedanimation_state_t *)fixture_state(&f, ka_id);
    ka_s->base.has_root_entity = 1u;
    ka_s->base.root_entity = nmo_ref_from_id(root_ent);
    ka_s->animation_count = 3u;
    ka_s->animation_ids = (nmo_ref_t *)nmo_arena_alloc(
        doc_arena, 3u * sizeof(nmo_ref_t), _Alignof(nmo_ref_t));
    ka_s->animation_ids[0] = nmo_ref_from_id(oa_root);
    ka_s->animation_ids[1] = nmo_ref_from_id(oa_child);
    ka_s->animation_ids[2] = nmo_ref_from_id(oa_none);

    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    eng_entity_at(f.engine, eng_entity_index(f.engine, portal_excl))->entity_flags |= CK_3DENTITY_PORTAL;
    ASSERT_TRUE(eng_place_add_portal(f.engine, place_a, place_b, portal_excl));

    /* Cold KeyedAnimation (root_animation == 0) */
    const eng_animations_t *anims = eng_animations_state(f.engine);
    eng_keyed_animation_t *ka_rt = (eng_keyed_animation_t *)nmo_world_get_mut(
        f.engine->world, ka_id, anims->keyed_cid);
    ASSERT_NOT_NULL(ka_rt);
    ka_rt->root_animation = 0u;
    ka_rt->offset = (nmo_vector_t){4.0f, 5.0f, 6.0f};

    /* Curve point insert & remove sync */
    ASSERT_TRUE(eng_curve_insert_point(f.engine, curve, 0u, cp1));
    ASSERT_TRUE(eng_curve_insert_point(f.engine, curve, 0u, cp2));
    ASSERT_TRUE(eng_curve_remove_point(f.engine, curve, cp2));

    nmo_document_t *mem_doc = NULL, *file_doc = NULL;
    export_save_and_reload(f.engine, f.ctx, "m2_polish_ka_portal_curve.nmo", &mem_doc, &file_doc);

    const nmo_objectanimation_state_t *r_oar =
        (const nmo_objectanimation_state_t *)find_doc_state(file_doc, "ColdRootOA");
    ASSERT_EQ(1u, r_oar->has_root_pos);
    ASSERT_FLOAT_EQ(4.0f, r_oar->root_pos.x, 1e-4f);

    const nmo_objectanimation_state_t *r_oac =
        (const nmo_objectanimation_state_t *)find_doc_state(file_doc, "ColdChildOA");
    ASSERT_EQ(1u, r_oac->has_root_pos);
    ASSERT_FLOAT_EQ(0.0f, r_oac->root_pos.x, 1e-4f);

    const nmo_objectanimation_state_t *r_oan =
        (const nmo_objectanimation_state_t *)find_doc_state(file_doc, "ColdNoneOA");
    ASSERT_EQ(0u, r_oan->has_root_pos);

    /* Portal link targeting excluded CKPortal was omitted rather than written with NULL portal. */
    const nmo_place_state_t *r_pa =
        (const nmo_place_state_t *)find_doc_state(file_doc, "PlaceA");
    ASSERT_EQ(0u, r_pa->portals.count);
    ASSERT_EQ(0u, r_pa->has_portals);

    /* CurvePoint::curve synced */
    const nmo_curvepoint_state_t *r_cp1 =
        (const nmo_curvepoint_state_t *)find_doc_state(file_doc, "SyncCP1");
    const nmo_curvepoint_state_t *r_cp2 =
        (const nmo_curvepoint_state_t *)find_doc_state(file_doc, "SyncCP2");
    ASSERT_EQ(find_doc_obj(file_doc, "SyncCurve")->id, nmo_ref_runtime_id(&r_cp1->curve));
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_ref_runtime_id(&r_cp2->curve));

    nmo_document_release(mem_doc);
    nmo_document_release(file_doc);
    fixture_end(&f);
}

TEST(engine_export_sidecars, struct_attribute_preserves_non_int_scalar_member_guids)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_arena_t *doc_arena = nmo_document_internal_arena(f.document);

    nmo_object_id_t host = fixture_create(&f, NMO_CID_3DENTITY, "TypedStructHost");
    nmo_object_id_t cloned = fixture_create(&f, NMO_CID_3DENTITY, "TypedStructClone");
    nmo_object_id_t prm = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "TypedStructParam");
    ASSERT_TRUE(host && cloned && prm);

    uint32_t attr_t = create_attr_type(
        &f, "TypedStructAttr", CKPGUID_TEXGENREFEFFECT, "TypedCat", NMO_CID_3DENTITY);
    ASSERT_TRUE(attr_t != UINT32_MAX);

    const float fval = 3.25f;
    const uint32_t bval = 1u;
    const nmo_parameter_struct_member_t init_m[2] = {
        {
            .type_guid = CKPGUID_FLOAT,
            .mode = CKPARAM_MODE_BUFFER,
            .buffer_data = &fval,
            .buffer_size = sizeof(fval),
        },
        {
            .type_guid = CKPGUID_BOOL,
            .mode = CKPARAM_MODE_BUFFER,
            .buffer_data = &bval,
            .buffer_size = sizeof(bval),
        },
    };
    nmo_parameterlocal_state_t *ps = (nmo_parameterlocal_state_t *)fixture_state(&f, prm);
    ASSERT_EQ(NMO_OK, nmo_parameter_set_struct(
        &ps->base, doc_arena, CKPGUID_TEXGENREFEFFECT, init_m, 2u));

    nmo_beobject_state_t *hbe = (nmo_beobject_state_t *)fixture_state(&f, host);
    ASSERT_EQ(NMO_OK, nmo_array_resize(&hbe->attributes, 1u));
    NMO_ARRAY_DATA(nmo_beobject_attribute_t, &hbe->attributes)[0] = (nmo_beobject_attribute_t){
        .type_id = attr_t,
        .parameter = nmo_ref_from_id(prm),
    };
    hbe->has_attributes_section = 1u;

    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    eng_attribute_t *live_attr = eng_attribute_find(f.engine, host, (int32_t)attr_t);
    ASSERT_NOT_NULL(live_attr);
    ASSERT_NOT_NULL(live_attr->fields);
    ASSERT_NOT_NULL(live_attr->field_types);
    ASSERT_EQ(2u, live_attr->field_count);

    /* Copy attribute to another entity to verify field_types also propagate across copies. */
    eng_merge_attributes(f.engine, host, cloned);

    nmo_document_t *mem_doc = NULL, *file_doc = NULL;
    export_save_and_reload(
        f.engine, f.ctx, "m2_struct_attr_member_guids.nmo", &mem_doc, &file_doc);

    nmo_arena_t *scratch = nmo_arena_create(NULL, 8192u);
    ASSERT_NOT_NULL(scratch);

    const nmo_parameter_state_t *r_prm = nmo_parameter_get_state(
        find_doc_obj(file_doc, "TypedStructParam"));
    ASSERT_NOT_NULL(r_prm);
    nmo_parameter_struct_member_t *got = NULL;
    size_t got_count = 0u;
    ASSERT_EQ(NMO_OK, nmo_parameter_read_struct(r_prm, scratch, &got, &got_count));
    ASSERT_EQ(2u, got_count);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_FLOAT, got[0].type_guid));
    ASSERT_EQ(sizeof(float), got[0].buffer_size);
    float got_f = 0.0f;
    memcpy(&got_f, got[0].buffer_data, sizeof(got_f));
    ASSERT_FLOAT_EQ(3.25f, got_f, 1e-5f);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_BOOL, got[1].type_guid));
    ASSERT_EQ(sizeof(uint32_t), got[1].buffer_size);
    uint32_t got_b = 0u;
    memcpy(&got_b, got[1].buffer_data, sizeof(got_b));
    ASSERT_EQ(1u, got_b);

    const nmo_beobject_state_t *r_clone_be =
        (const nmo_beobject_state_t *)find_doc_state(file_doc, "TypedStructClone");
    ASSERT_NOT_NULL(r_clone_be);
    ASSERT_EQ(1u, r_clone_be->attributes.count);
    nmo_object_id_t clone_param_id = nmo_ref_runtime_id(
        &NMO_ARRAY_DATA(nmo_beobject_attribute_t, &r_clone_be->attributes)[0].parameter);
    nmo_object_t *clone_param_obj = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(file_doc), clone_param_id);
    ASSERT_NOT_NULL(clone_param_obj);
    got = NULL;
    got_count = 0u;
    ASSERT_EQ(NMO_OK, nmo_parameter_read_struct(
        nmo_parameter_get_state(clone_param_obj), scratch, &got, &got_count));
    ASSERT_EQ(2u, got_count);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_FLOAT, got[0].type_guid));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_BOOL, got[1].type_guid));

    nmo_arena_destroy(scratch);
    nmo_document_release(mem_doc);
    nmo_document_release(file_doc);
    fixture_end(&f);
}

TEST(engine_export_sidecars, raw_slot_rebuild_reports_undecodable_neighbor)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t id = fixture_create(&f, NMO_CID_TEXTURE, "EncodedTexture");
    nmo_texture_state_t *texture = fixture_state(&f, id);
    uint8_t encoded[] = {1, 2, 3};
    nmo_texture_reader_slot_t slots[2] = {{.format_type = 1, .data = encoded, .data_size = sizeof(encoded)}};
    nmo_texture_apply_bitmap_slots(texture, &(nmo_bitmap_slots_t){
        .kind = CKTEXTURE_BITMAP_READER, .slot_count = 2, .reader_slots = slots,
        .reader_width = 2, .reader_height = 2, .reader_bpp = 32,
    });
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    eng_texture_t *runtime = eng_texture(f.engine, id);
    ASSERT_TRUE(eng_texture_create(f.engine, runtime, 2, 2, 1));
    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_engine_export_document(f.engine, NULL, &doc, NULL));
    ASSERT_NULL(doc);
    ASSERT_TRUE(eng_texture_create(f.engine, runtime, 2, 2, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, NULL, &doc, NULL));
    nmo_document_release(doc);
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_export_sidecars, raw_slot_rebuild_reports_undecodable_neighbor);
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(engine_export_sidecars, export_is_strictly_readonly_checkpoint_unchanged);
#endif
    REGISTER_TEST(engine_export_sidecars, kernel_visibility_beobject_3dentity_group_and_managers);
    REGISTER_TEST(engine_export_sidecars, kernel_live_params_and_dataarray_columns);
    REGISTER_TEST(engine_export_sidecars, domain_grid_layer_portal_and_synchro_roundtrip);
    REGISTER_TEST(engine_export_sidecars, domain_animation_material_texture_and_sprite_roundtrip);
    REGISTER_TEST(engine_export_sidecars, polish_params_curve_type_change_struct_attr_and_donotsave);
    REGISTER_TEST(engine_export_sidecars, polish_texture_growth_mipmaps_readonly_and_material_preserve);
    REGISTER_TEST(engine_export_sidecars, polish_cold_keyed_anim_portal_filter_and_curvepoint_sync);
    REGISTER_TEST(engine_export_sidecars, struct_attribute_preserves_non_int_scalar_member_guids);
TEST_MAIN_END()

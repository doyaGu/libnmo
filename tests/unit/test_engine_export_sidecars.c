/**
 * @file test_engine_export_sidecars.c
 * @brief M2 round-trip and read-only immutability tests for engine sidecar export.
 */

#include "engine_fixture.h"

#include "../../src/engine/kernel/entity3d/transform.h"
#include "../../src/engine/kernel/object/array.h"
#include "../../src/engine/kernel/object/attributes.h"
#include "../../src/engine/motion/animation/animation_internal.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_objects.h"
#include "document/nmo_document_save.h"
#include "engine/nmo_engine_export.h"
#include "engine/nmo_engine_render.h"
#include "engine/sdk/nmo_engine_object.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_animation_schemas.h"
#include "object/builtin/nmo_attributemanager_schemas.h"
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
    eng_value_t *crv_v = eng_param_value(f.engine, live_crv);
    ASSERT_TRUE(crv_v != NULL && crv_v->size >= sizeof(nmo_curve2d_point_t) + 12u);
    const nmo_curve2d_point_t *ro_pts = NULL;
    uint32_t pt_cnt = 0u;
    ASSERT_TRUE(eng_curve2d_points(crv_v->data, crv_v->size, &ro_pts, &pt_cnt));
    ASSERT_EQ(2u, pt_cnt);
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

TEST_MAIN_BEGIN()
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(engine_export_sidecars, export_is_strictly_readonly_checkpoint_unchanged);
#endif
    REGISTER_TEST(engine_export_sidecars, kernel_visibility_beobject_3dentity_group_and_managers);
    REGISTER_TEST(engine_export_sidecars, kernel_live_params_and_dataarray_columns);
    REGISTER_TEST(engine_export_sidecars, domain_grid_layer_portal_and_synchro_roundtrip);
    REGISTER_TEST(engine_export_sidecars, domain_animation_material_texture_and_sprite_roundtrip);
TEST_MAIN_END()

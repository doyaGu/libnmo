/**
 * @file test_engine_export_sidecars.c
 * @brief M2 round-trip and read-only immutability tests for engine sidecar export.
 */

#include "bb_fixture.h"

#include "engine/kernel/entity3d/transform.h"
#include "engine/kernel/lifecycle/scene.h"
#include "engine/kernel/object/array.h"
#include "engine/kernel/object/attributes.h"
#include "engine/motion/animation/animation_internal.h"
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

#ifdef NMO_HAS_CHECKPOINTS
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

TEST_MAIN_BEGIN()
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(engine_export_sidecars, export_is_strictly_readonly_checkpoint_unchanged);
#endif
TEST_MAIN_END()

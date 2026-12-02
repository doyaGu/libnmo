/**
 * @file test_generated_chunk_roundtrip.c
 * @brief The save fidelity checks of the corpus tests, on files the library generates
 *
 * test_corpus_chunk_roundtrip and test_fidelity_save need the Virtools sample files,
 * which are not in the repository, so a clean checkout (and CI) skips them. These tests
 * build their own files and run the same comparisons, so the guarantees that a save
 * keeps what it did not change are checked everywhere:
 *
 *  - all_classes: one object of every class the library can write;
 *  - scene: a project-authored level with references between objects and a script;
 *  - foreign: all_classes with data the schemas do not model, as a newer tool or the
 *    engine itself would leave it (a trailing dword in the last section, or a whole
 *    section nobody knows).
 */

#define SCRATCH_FILE "generated_chunk_roundtrip.tmp"
#include "chunk_roundtrip_check.h"

#include "document/nmo_document_load.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/nmo_object_system.h"
#include "project/nmo_project_executor.h"
#include "project/nmo_project_plan.h"
#include "project/nmo_scene_authoring.h"
#include "project/nmo_script_authoring.h"
#include "document/nmo_document.h"
#include "document/nmo_document_save.h"
#include "object/nmo_object_repository.h"
#include "../../src/document/document_internal.h"

#define ALL_CLASSES_FILE "generated_all_classes.cmo"
#define SCENE_FILE "generated_scene.cmo"
#define FOREIGN_TRAILING_FILE "generated_foreign_trailing.cmo"
#define FOREIGN_SECTION_FILE "generated_foreign_section.cmo"

#define EXTRA_DWORD 0xC0FFEE42u
#define UNKNOWN_SECTION_ID 0x7E57C0DEu
#define UNKNOWN_SECTION_PAYLOAD 0x0DDBA11u

/* Ids 7, 14, 17 and 44 are not classes. */
#define FIRST_CLASS_ID 1
#define LAST_CLASS_ID 53

typedef enum extra_flavor {
    EXTRA_TRAILING_DWORD,
    EXTRA_UNKNOWN_SECTION
} extra_flavor_t;

static nmo_context_t *make_context(void)
{
    nmo_context_desc_t desc = {0};
    desc.data_dir = NMO_TEST_DATA_DIR;
    return nmo_context_create(&desc);
}

static int is_class_id(int class_id)
{
    return class_id != 7 && class_id != 14 && class_id != 17 && class_id != 44;
}

/* One object of every class, with a name that tells the class. */
static int generate_all_classes(nmo_context_t *ctx, const char *path, size_t *out_created)
{
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) return NMO_ERR_NOMEM;
    int status = NMO_OK;
    size_t created = 0;
    for (int class_id = FIRST_CLASS_ID; status == NMO_OK && class_id <= LAST_CLASS_ID; class_id++) {
        if (!is_class_id(class_id)) continue;
        char name[32];
        snprintf(name, sizeof(name), "obj_%d", class_id);
        nmo_object_id_t id = 0;
        status = nmo_document_internal_create_object(document,
                                           (nmo_class_id_t)class_id, name,
                                           (nmo_guid_t){0, 0}, &id, NULL);
        if (status == NMO_OK) created++;
    }
    if (status == NMO_OK) status = nmo_document_save_file(document, path, NULL);
    nmo_document_release(document);
    if (out_created != NULL) *out_created = created;
    return status;
}

/* A level with a camera, a light, a parent and a child entity and a script on the child. */
static int generate_scene(const char *path)
{
    nmo_project_plan_t *plan = NULL;
    int status = nmo_project_plan_create(&plan);
    uint32_t scene = 0, camera = 0, light = 0, parent = 0, child = 0, script = 0;
    if (status == NMO_OK) status = nmo_project_plan_set_document_name(plan, "GeneratedChunks");
    if (status == NMO_OK) status = nmo_project_plan_add_scene(plan, "Scene_Main", &scene);
    nmo_project_object_spec_t spec = {.scene_handle = scene,
                                      .flags = NMO_PROJECT_OBJECT_FLAG_ACTIVE};
    if (status == NMO_OK) {
        spec.class_id = NMO_CID_CAMERA; spec.name = "Camera_Main";
        status = nmo_project_plan_add_object(plan, &spec, &camera);
    }
    if (status == NMO_OK) {
        spec.class_id = NMO_CID_LIGHT; spec.name = "Light_Key";
        status = nmo_project_plan_add_object(plan, &spec, &light);
    }
    if (status == NMO_OK) {
        spec.class_id = NMO_CID_3DENTITY; spec.name = "Parent";
        status = nmo_project_plan_add_object(plan, &spec, &parent);
    }
    if (status == NMO_OK) {
        spec.class_id = NMO_CID_3DENTITY; spec.name = "Child";
        status = nmo_project_plan_add_object(plan, &spec, &child);
    }
    if (status == NMO_OK) status = nmo_project_plan_set_scene_active_camera(plan, scene, camera);
    if (status == NMO_OK) status = nmo_project_plan_set_object_parent(plan, child, parent);
    if (status == NMO_OK) status = nmo_project_plan_set_object_position(plan, child, 1.0f, 2.0f, 3.0f);
    if (status == NMO_OK) status = nmo_project_plan_add_object_script(plan, child, "ChildScript", &script);
    if (status == NMO_OK) {
        status = nmo_project_plan_script_add_on_start_debug_output(plan, script, "generated chunks");
    }
    nmo_project_report_t report;
    nmo_project_report_init(&report);
    if (status == NMO_OK) status = nmo_project_executor_execute_to_file(plan, path, &report);
    if (status == NMO_OK && !report.ok) status = NMO_ERR_VALIDATION_FAILED;
    nmo_project_report_dispose(&report);
    nmo_project_plan_destroy(plan);
    (void)light;
    return status;
}

/* Position of the identifier that starts the last section, or SIZE_MAX when the data
 * is not a clean chain of sections. */
static size_t last_section_start(const nmo_chunk_t *chunk)
{
    const uint32_t *d = (const uint32_t *)chunk->data.data;
    const size_t count = chunk->data.count;
    if (count < 2u || d[0] == 0u) return (size_t)-1;
    size_t pos = 0;
    while (d[pos + 1u] != 0u) {
        const size_t next = d[pos + 1u];
        if (next <= pos + 1u || next + 1u >= count || d[next] == 0u) return (size_t)-1;
        pos = next;
    }
    return pos;
}

static int add_unmodeled_data(nmo_chunk_t *chunk, extra_flavor_t flavor)
{
    const size_t start = last_section_start(chunk);
    if (start == (size_t)-1) return 0;
    const size_t old_count = chunk->data.count;
    const size_t added = flavor == EXTRA_TRAILING_DWORD ? 1u : 3u;
    if (nmo_chunk_array_resize(&chunk->data, chunk->arena, sizeof(uint32_t), old_count + added) != NMO_OK) return 0;
    uint32_t *d = (uint32_t *)chunk->data.data;
    if (flavor == EXTRA_TRAILING_DWORD) {
        d[old_count] = EXTRA_DWORD;
    } else {
        d[start + 1u] = (uint32_t)old_count;   /* the old last section now links to the new one */
        d[old_count] = UNKNOWN_SECTION_ID;
        d[old_count + 1u] = 0u;
        d[old_count + 2u] = UNKNOWN_SECTION_PAYLOAD;
    }
    return 1;
}

/* all_classes with unmodeled data in every chunk that takes it. The file comes out of an
 * ordinary default save of objects nobody edited, so it carries the data exactly as the
 * chunks held it. */
static int generate_foreign(nmo_context_t *ctx, const char *source, const char *path,
                            extra_flavor_t flavor, size_t *out_with_residue)
{
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) return NMO_ERR_NOMEM;
    int status = nmo_document_internal_load_file(document, source, NULL, NULL);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    size_t modified = 0;
    for (size_t i = 0; status == NMO_OK && i < nmo_object_repository_get_count(repo); i++) {
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        if (object != NULL && object->chunk != NULL && add_unmodeled_data(object->chunk, flavor)) {
            modified++;
        }
    }
    nmo_object_system_fidelity_stats_t stats = {0};
    if (status == NMO_OK) {
        status = nmo_object_system_capture_fidelity(
            repo, nmo_context_get_type_runtime(ctx), NULL, &stats);
    }
    if (status == NMO_OK) {
        nmo_save_options_t options = nmo_save_options_default();
        status = nmo_document_internal_save_file(document, path, &options, NULL);
    }
    nmo_document_release(document);
    if (out_with_residue != NULL) *out_with_residue = stats.with_residue;
    if (status == NMO_OK && modified == 0) status = NMO_ERR_VALIDATION_FAILED;
    if (status != NMO_OK) {
        char detail[512];
        nmo_last_error_message_copy(detail, sizeof(detail));
        printf("  generate_foreign(%s) failed (%d, %zu chunks modified): %s\n", path, status,
               modified, detail);
    }
    return status;
}

static int chunk_contains_word(const nmo_chunk_t *chunk, uint32_t word)
{
    const uint32_t *words = (const uint32_t *)chunk->data.data;
    for (size_t i = 0; i < chunk->data.count; i++) {
        if (words[i] == word) return 1;
    }
    return 0;
}

/* Objects of `path` whose chunk holds `word`. */
static size_t count_chunks_with_word(nmo_context_t *ctx, const char *path, uint32_t word)
{
    nmo_document_t *document = load_document(ctx, path);
    if (document == NULL) return 0;
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    size_t found = 0;
    for (size_t i = 0; i < nmo_object_repository_get_count(repo); i++) {
        const nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        found += object != NULL && object->chunk != NULL && chunk_contains_word(object->chunk, word);
    }
    nmo_document_release(document);
    return found;
}

static void generate_files(nmo_context_t *ctx, size_t *out_classes, size_t *out_residue)
{
    size_t created = 0;
    ASSERT_EQ(NMO_OK, generate_all_classes(ctx, ALL_CLASSES_FILE, &created));
    ASSERT_GE(created, 45u);
    ASSERT_EQ(NMO_OK, generate_scene(SCENE_FILE));
    size_t residue_trailing = 0, residue_section = 0;
    ASSERT_EQ(NMO_OK, generate_foreign(ctx, ALL_CLASSES_FILE, FOREIGN_TRAILING_FILE,
                                       EXTRA_TRAILING_DWORD, &residue_trailing));
    ASSERT_EQ(NMO_OK, generate_foreign(ctx, ALL_CLASSES_FILE, FOREIGN_SECTION_FILE,
                                       EXTRA_UNKNOWN_SECTION, &residue_section));
    /* The files must hold the data on disk: the checks below compare against it. */
    ASSERT_GE(count_chunks_with_word(ctx, FOREIGN_TRAILING_FILE, EXTRA_DWORD), 30u);
    ASSERT_GE(count_chunks_with_word(ctx, FOREIGN_SECTION_FILE, UNKNOWN_SECTION_PAYLOAD), 30u);
    if (out_classes != NULL) *out_classes = created;
    if (out_residue != NULL) *out_residue = residue_trailing < residue_section ? residue_trailing
                                                                               : residue_section;
}

static void remove_generated_files(void)
{
    /* NMO_KEEP_GENERATED=1 leaves the files for inspection with the nmo tool. */
    if (getenv("NMO_KEEP_GENERATED") != NULL) return;
    remove(ALL_CLASSES_FILE);
    remove(SCENE_FILE);
    remove(FOREIGN_TRAILING_FILE);
    remove(FOREIGN_SECTION_FILE);
    remove(SCRATCH_FILE);
}

static const char *const generated_files[] = {
    ALL_CLASSES_FILE, SCENE_FILE, FOREIGN_TRAILING_FILE, FOREIGN_SECTION_FILE};

static size_t count_distinct_classes(nmo_context_t *ctx, const char *path)
{
    nmo_document_t *document = load_document(ctx, path);
    if (document == NULL) return 0;
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    unsigned char seen[256] = {0};
    size_t distinct = 0;
    for (size_t i = 0; i < nmo_object_repository_get_count(repo); i++) {
        const nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        if (object != NULL && object->class_id < sizeof(seen) && !seen[object->class_id]) {
            seen[object->class_id] = 1;
            distinct++;
        }
    }
    nmo_document_release(document);
    return distinct;
}

TEST(generated_chunk_roundtrip, the_files_cover_the_classes_and_carry_unmodeled_data)
{
    nmo_context_t *ctx = make_context();
    ASSERT_NOT_NULL(ctx);
    size_t classes = 0, residue = 0;
    generate_files(ctx, &classes, &residue);

    const size_t distinct = count_distinct_classes(ctx, ALL_CLASSES_FILE);
    printf("  Generated: %zu classes created, %zu distinct after reload, %zu objects with unmodeled data\n",
           classes, distinct, residue);
    ASSERT_EQ(classes, distinct);
    /* Nearly every class takes the extra data; a drop means the generator stopped working. */
    ASSERT_GE(residue, 30u);
    ASSERT_GE(count_distinct_classes(ctx, SCENE_FILE), 6u);
    remove_generated_files();
    nmo_context_release(ctx);
}

static void run_roundtrip(nmo_context_t *ctx, const char *path, int require_schema,
                          corpus_chunk_stats_t *stats)
{
    stats->ctx = ctx;
    stats->require_schema = require_schema;
    check_file_roundtrip(path, stats);
}

TEST(generated_chunk_roundtrip, every_object_chunk_survives_save_and_reload)
{
    nmo_context_t *ctx = make_context();
    ASSERT_NOT_NULL(ctx);
    generate_files(ctx, NULL, NULL);

    /* Required schema serialization drops what the schemas do not model, so the foreign
     * files are not part of this pass. */
    corpus_chunk_stats_t stats;
    memset(&stats, 0, sizeof(stats));
    run_roundtrip(ctx, ALL_CLASSES_FILE, 1, &stats);
    run_roundtrip(ctx, SCENE_FILE, 1, &stats);
    remove_generated_files();
    nmo_context_release(ctx);

    printf("  Generated round-trip: files=%zu objects=%zu chunk_mismatches=%zu padding_dwords=%zu\n",
           stats.files, stats.objects, stats.chunk_mismatches, stats.padding_fixes);
    ASSERT_EQ(2u, stats.files);
    ASSERT_GE(stats.objects, 50u);
    ASSERT_EQ(0u, stats.load_errors);
    ASSERT_EQ(0u, stats.save_errors);
    ASSERT_EQ(0u, stats.reload_errors);
    ASSERT_EQ(0u, stats.count_mismatches);
    ASSERT_EQ(0u, stats.missing_objects);
    ASSERT_EQ(0u, stats.chunk_mismatches);
}

TEST(generated_chunk_roundtrip, default_save_keeps_untouched_objects_byte_exact)
{
    nmo_context_t *ctx = make_context();
    ASSERT_NOT_NULL(ctx);
    generate_files(ctx, NULL, NULL);

    corpus_chunk_stats_t stats;
    memset(&stats, 0, sizeof(stats));
    for (size_t i = 0; i < sizeof(generated_files) / sizeof(generated_files[0]); i++) {
        run_roundtrip(ctx, generated_files[i], 0, &stats);
    }
    remove_generated_files();
    nmo_context_release(ctx);

    printf("  Generated default save: files=%zu objects=%zu chunk_mismatches=%zu padding_dwords=%zu\n",
           stats.files, stats.objects, stats.chunk_mismatches, stats.padding_fixes);
    ASSERT_EQ(4u, stats.files);
    ASSERT_GE(stats.objects, 150u);
    ASSERT_EQ(0u, stats.load_errors);
    ASSERT_EQ(0u, stats.save_errors);
    ASSERT_EQ(0u, stats.reload_errors);
    ASSERT_EQ(0u, stats.count_mismatches);
    ASSERT_EQ(0u, stats.missing_objects);
    ASSERT_EQ(0u, stats.chunk_mismatches);
    ASSERT_EQ(0u, stats.padding_fixes);
}

TEST(generated_chunk_roundtrip, deleting_an_object_keeps_the_others_intact)
{
    nmo_context_t *ctx = make_context();
    ASSERT_NOT_NULL(ctx);
    generate_files(ctx, NULL, NULL);

    /* The scene and the level's own scene list the deleted entity, and its child had it
       as parent. */
    const nmo_class_id_t scene_changes[] = {NMO_CID_SCENE, NMO_CID_LEVEL, NMO_CID_3DENTITY};
    check_deletion_keeps_the_others(ctx, SCENE_FILE, NMO_CID_3DENTITY, 6u, scene_changes,
                                    sizeof(scene_changes) / sizeof(scene_changes[0]));
    /* Nothing refers to the objects of all_classes, so nothing may change. */
    check_deletion_keeps_the_others(ctx, FOREIGN_TRAILING_FILE, NMO_CID_GROUP, 40u, NULL, 0u);
    check_deletion_keeps_the_others(ctx, FOREIGN_SECTION_FILE, NMO_CID_GROUP, 40u, NULL, 0u);
    remove_generated_files();
    nmo_context_release(ctx);
}

/* The generated counterpart of test_fidelity_save's material test: an edited object is
 * written from its state, keeps the data the schema does not model, and no other object
 * changes. */
static void check_edit_keeps_unmodeled_data(nmo_context_t *ctx, const char *path,
                                            uint32_t marker)
{
    nmo_document_t *pristine = load_document(ctx, path);
    nmo_document_t *edited = load_document(ctx, path);
    ASSERT_NOT_NULL(pristine);
    ASSERT_NOT_NULL(edited);

    nmo_object_repository_t *repo = nmo_document_internal_repository(edited);
    nmo_object_t *material = NULL;
    for (size_t i = 0; i < nmo_object_repository_get_count(repo) && material == NULL; i++) {
        nmo_object_t *candidate = nmo_object_repository_get_by_index(repo, i);
        if (candidate != NULL && candidate->class_id == NMO_CID_MATERIAL) material = candidate;
    }
    ASSERT_NOT_NULL(material);
    ASSERT_NOT_NULL(material->chunk);
    ASSERT_TRUE(chunk_contains_word(material->chunk, marker));
    ASSERT_NOT_NULL(material->fidelity_canonical);
    const uint32_t file_id = material->file_id;
    const size_t chunk_words = material->chunk->data.count;

    nmo_material_state_t *state = (nmo_material_state_t *)nmo_object_get_state(material);
    ASSERT_NOT_NULL(state);
    const float new_power = state->power + 7.25f;
    state->power = new_power;

    nmo_save_options_t options = nmo_save_options_default();
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(edited, SCRATCH_FILE, &options, NULL));
    nmo_document_t *reloaded = load_document(ctx, SCRATCH_FILE);
    ASSERT_NOT_NULL(reloaded);

    const nmo_object_t *saved =
        nmo_object_repository_find_by_file_id(nmo_document_internal_repository(reloaded), file_id);
    ASSERT_NOT_NULL(saved);
    ASSERT_NOT_NULL(saved->chunk);
    const nmo_material_state_t *saved_state = (const nmo_material_state_t *)nmo_object_get_state(saved);
    ASSERT_NOT_NULL(saved_state);
    ASSERT_TRUE(saved_state->power == new_power);
    ASSERT_TRUE(chunk_contains_word(saved->chunk, marker));
    ASSERT_EQ(chunk_words, saved->chunk->data.count);

    /* Everything else is what it was: the edited material is the one chunk that differs. */
    corpus_chunk_stats_t stats;
    memset(&stats, 0, sizeof(stats));
    compare_repositories(nmo_document_internal_repository(pristine),
                         nmo_document_internal_repository(reloaded), path, &stats);
    ASSERT_EQ(1u, stats.chunk_mismatches);
    ASSERT_EQ(0u, stats.missing_objects);
    ASSERT_EQ(0u, stats.count_mismatches);

    remove(SCRATCH_FILE);
    nmo_document_release(reloaded);
    nmo_document_release(edited);
    nmo_document_release(pristine);
}

TEST(generated_chunk_roundtrip, parsed_chunks_serialize_to_the_bytes_they_came_from)
{
    nmo_context_t *ctx = make_context();
    ASSERT_NOT_NULL(ctx);
    generate_files(ctx, NULL, NULL);

    section_bytes_stats_t stats;
    memset(&stats, 0, sizeof(stats));
    for (size_t i = 0; i < sizeof(generated_files) / sizeof(generated_files[0]); i++) {
        check_data_section_bytes(generated_files[i], &stats);
    }
    remove_generated_files();
    nmo_context_release(ctx);

    printf("  Data sections: files=%zu managers=%zu objects=%zu different=%zu errors=%zu\n",
           stats.files, stats.managers, stats.objects, stats.different_files, stats.errors);
    ASSERT_EQ(4u, stats.files);
    ASSERT_GE(stats.objects, 150u);
    ASSERT_EQ(0u, stats.errors);
    ASSERT_EQ(0u, stats.different_files);
}

TEST(generated_chunk_roundtrip, edited_object_keeps_a_trailing_dword_it_does_not_model)
{
    nmo_context_t *ctx = make_context();
    ASSERT_NOT_NULL(ctx);
    generate_files(ctx, NULL, NULL);
    check_edit_keeps_unmodeled_data(ctx, FOREIGN_TRAILING_FILE, EXTRA_DWORD);
    remove_generated_files();
    nmo_context_release(ctx);
}

TEST(generated_chunk_roundtrip, edited_object_keeps_a_section_it_does_not_know)
{
    nmo_context_t *ctx = make_context();
    ASSERT_NOT_NULL(ctx);
    generate_files(ctx, NULL, NULL);
    check_edit_keeps_unmodeled_data(ctx, FOREIGN_SECTION_FILE, UNKNOWN_SECTION_PAYLOAD);
    remove_generated_files();
    nmo_context_release(ctx);
}

static nmo_object_t *find_first_object_by_class(nmo_object_repository_t *repo, nmo_class_id_t class_id)
{
    for (size_t i = 0; i < nmo_object_repository_get_count(repo); i++) {
        nmo_object_t *candidate = nmo_object_repository_get_by_index(repo, i);
        if (candidate != NULL && candidate->class_id == class_id) {
            return candidate;
        }
    }
    return NULL;
}

TEST(generated_chunk_roundtrip, injected_fidelity_commit_failure_aborts_save_and_restores_chunk)
{
    nmo_context_t *ctx = make_context();
    ASSERT_NOT_NULL(ctx);
    generate_files(ctx, NULL, NULL);
    remove(SCRATCH_FILE);

    nmo_document_t *edited = load_document(ctx, FOREIGN_SECTION_FILE);
    ASSERT_NOT_NULL(edited);
    nmo_object_repository_t *repo = nmo_document_internal_repository(edited);
    nmo_object_t *material = find_first_object_by_class(repo, NMO_CID_MATERIAL);
    ASSERT_NOT_NULL(material);
    ASSERT_NOT_NULL(material->chunk);
    ASSERT_EQ(1u, material->fidelity_captured);

    /* Modify schema state so save takes the serialize + fidelity_commit path. */
    nmo_material_state_t *state = (nmo_material_state_t *)nmo_object_get_state(material);
    ASSERT_NOT_NULL(state);
    state->power += 5.0f;

    /* Inject a malformed sub-chunk ref inside the carried unknown section to fail fidelity_commit. */
    const uint32_t *words = (const uint32_t *)material->chunk->data.data;
    uint32_t bad_ref = UINT32_MAX;
    for (size_t i = 0; i < material->chunk->data.count; i++) {
        if (words[i] == UNKNOWN_SECTION_PAYLOAD) {
            bad_ref = (uint32_t)i;
            break;
        }
    }
    ASSERT_NE(UINT32_MAX, bad_ref);
    ASSERT_EQ(NMO_OK, nmo_chunk_array_append(
        &material->chunk->chunk_refs, material->chunk->arena, sizeof(uint32_t), &bad_ref));

    nmo_chunk_t *const before_chunk = material->chunk;
    const uint8_t before_captured = material->fidelity_captured;

    nmo_save_options_t options = nmo_save_options_default();
    nmo_status_t save_status = nmo_document_internal_save_file(edited, SCRATCH_FILE, &options, NULL);
    ASSERT_NE(NMO_OK, save_status);
    ASSERT_TRUE(material->chunk == before_chunk);
    ASSERT_EQ(before_captured, material->fidelity_captured);
    ASSERT_TRUE(fopen(SCRATCH_FILE, "rb") == NULL);

    nmo_document_release(edited);
    remove_generated_files();
    nmo_context_release(ctx);
}

TEST(generated_chunk_roundtrip, strict_fidelity_rejects_opaque_residue_under_reordering)
{
    nmo_context_t *ctx = make_context();
    ASSERT_NOT_NULL(ctx);
    generate_files(ctx, NULL, NULL);
    remove(SCRATCH_FILE);

    nmo_document_t *edited = load_document(ctx, FOREIGN_SECTION_FILE);
    ASSERT_NOT_NULL(edited);
    nmo_object_repository_t *repo = nmo_document_internal_repository(edited);
    nmo_object_t *material = find_first_object_by_class(repo, NMO_CID_MATERIAL);
    ASSERT_NOT_NULL(material);
    ASSERT_NOT_NULL(material->chunk);
    ASSERT_EQ(1u, material->fidelity_captured);

    /* Remove an unrelated earlier object so load-to-save ID mapping is non-identity. */
    nmo_object_t *earlier = NULL;
    for (size_t i = 0; i < nmo_object_repository_get_count(repo); i++) {
        nmo_object_t *candidate = nmo_object_repository_get_by_index(repo, i);
        if (candidate != NULL && candidate != material && candidate->file_id < material->file_id) {
            earlier = candidate;
            break;
        }
    }
    ASSERT_NOT_NULL(earlier);
    ASSERT_EQ(NMO_OK, nmo_object_repository_remove(repo, earlier->id));

    nmo_material_state_t *state = (nmo_material_state_t *)nmo_object_get_state(material);
    ASSERT_NOT_NULL(state);
    state->power += 7.25f;

    nmo_chunk_t *const before_chunk = material->chunk;
    const uint8_t before_captured = material->fidelity_captured;

    nmo_save_options_t strict_options = nmo_save_options_default();
    strict_options.flags |= NMO_SAVE_STRICT_FIDELITY;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED,
              nmo_document_internal_save_file(edited, SCRATCH_FILE, &strict_options, NULL));
    ASSERT_TRUE(material->chunk == before_chunk);
    ASSERT_EQ(before_captured, material->fidelity_captured);
    ASSERT_TRUE(fopen(SCRATCH_FILE, "rb") == NULL);

    /* Without NMO_SAVE_STRICT_FIDELITY, the default warning behavior still allows saving. */
    nmo_save_options_t compat_options = nmo_save_options_default();
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(edited, SCRATCH_FILE, &compat_options, NULL));

    remove(SCRATCH_FILE);
    nmo_document_release(edited);
    remove_generated_files();
    nmo_context_release(ctx);
}

static const uint32_t kMultiwordSec1Id = 0x7E571001u;
static const uint32_t kMultiwordSec2Id = 0x7E571002u;
static const uint32_t kMultiwordSec1Words[5] = {
    0xA1010001u, 0xA1010002u, 0xA1010003u, 0xA1010004u, 0xA1010005u
};
static const uint32_t kMultiwordSec2Words[4] = {
    0xB2020001u, 0xB2020002u, 0xB2020003u, 0xB2020004u
};

static int append_unknown_section_words(
    nmo_chunk_t *chunk,
    uint32_t section_id,
    const uint32_t *payload,
    size_t payload_count)
{
    const size_t start = last_section_start(chunk);
    if (start == (size_t)-1 || payload == NULL || payload_count == 0u) {
        return 0;
    }
    const size_t old_count = chunk->data.count;
    if (nmo_chunk_array_resize(&chunk->data, chunk->arena, sizeof(uint32_t),
                               old_count + 2u + payload_count) != NMO_OK) {
        return 0;
    }
    uint32_t *d = (uint32_t *)chunk->data.data;
    d[start + 1u] = (uint32_t)old_count;
    d[old_count] = section_id;
    d[old_count + 1u] = 0u;
    memcpy(d + old_count + 2u, payload, payload_count * sizeof(uint32_t));
    return 1;
}

static int find_section_payload(
    const nmo_chunk_t *chunk,
    uint32_t target_id,
    size_t *out_section_index,
    const uint32_t **out_words,
    size_t *out_word_count)
{
    const uint32_t *d = (const uint32_t *)chunk->data.data;
    const size_t count = chunk->data.count;
    if (count < 2u || d[0] == 0u) {
        return 0;
    }
    size_t pos = 0u;
    size_t idx = 0u;
    for (;;) {
        const size_t next = d[pos + 1u];
        const size_t end = (next == 0u) ? count : next;
        if (end < pos + 2u || end > count) {
            return 0;
        }
        if (d[pos] == target_id) {
            if (out_section_index != NULL) *out_section_index = idx;
            if (out_words != NULL) *out_words = d + pos + 2u;
            if (out_word_count != NULL) *out_word_count = end - (pos + 2u);
            return 1;
        }
        if (next == 0u) {
            break;
        }
        pos = next;
        idx++;
    }
    return 0;
}

TEST(generated_chunk_roundtrip, edited_object_preserves_multiword_plugin_sections_exact_bytes_and_placement)
{
    const char *baseline_path = "generated_multiword_baseline.cmo";
    nmo_context_t *ctx = make_context();
    ASSERT_NOT_NULL(ctx);
    generate_files(ctx, NULL, NULL);
    remove(baseline_path);
    remove(SCRATCH_FILE);

    /* Populate CKMaterial with two multiword unknown plugin sections and write baseline. */
    nmo_document_t *seed = load_document(ctx, ALL_CLASSES_FILE);
    ASSERT_NOT_NULL(seed);
    nmo_object_repository_t *seed_repo = nmo_document_internal_repository(seed);
    nmo_object_t *seed_mat = find_first_object_by_class(seed_repo, NMO_CID_MATERIAL);
    ASSERT_NOT_NULL(seed_mat);
    ASSERT_NOT_NULL(seed_mat->chunk);
    ASSERT_TRUE(append_unknown_section_words(
        seed_mat->chunk, kMultiwordSec1Id, kMultiwordSec1Words, 5u));
    ASSERT_TRUE(append_unknown_section_words(
        seed_mat->chunk, kMultiwordSec2Id, kMultiwordSec2Words, 4u));
    ASSERT_EQ(NMO_OK, nmo_object_system_capture_fidelity(
        seed_repo, nmo_context_get_type_runtime(ctx), NULL, NULL));
    const uint32_t material_file_id = seed_mat->file_id;
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(seed, baseline_path, NULL, NULL));
    nmo_document_release(seed);

    /* Reload baseline, inspect initial placement, then edit CKMaterial and save. */
    nmo_document_t *pristine = load_document(ctx, baseline_path);
    nmo_document_t *edited = load_document(ctx, baseline_path);
    ASSERT_NOT_NULL(pristine);
    ASSERT_NOT_NULL(edited);

    nmo_object_t *orig_mat = nmo_object_repository_find_by_file_id(
        nmo_document_internal_repository(pristine), material_file_id);
    ASSERT_NOT_NULL(orig_mat);
    size_t orig_idx1 = 0u, orig_idx2 = 0u, orig_len1 = 0u, orig_len2 = 0u;
    const uint32_t *orig_w1 = NULL, *orig_w2 = NULL;
    ASSERT_TRUE(find_section_payload(orig_mat->chunk, kMultiwordSec1Id, &orig_idx1, &orig_w1, &orig_len1));
    ASSERT_TRUE(find_section_payload(orig_mat->chunk, kMultiwordSec2Id, &orig_idx2, &orig_w2, &orig_len2));
    ASSERT_EQ(5u, orig_len1);
    ASSERT_EQ(4u, orig_len2);
    ASSERT_EQ(orig_idx1 + 1u, orig_idx2);

    nmo_object_t *edit_mat = nmo_object_repository_find_by_file_id(
        nmo_document_internal_repository(edited), material_file_id);
    ASSERT_NOT_NULL(edit_mat);
    nmo_material_state_t *state = (nmo_material_state_t *)nmo_object_get_state(edit_mat);
    ASSERT_NOT_NULL(state);
    const float new_power = state->power + 11.5f;
    state->power = new_power;

    nmo_save_options_t options = nmo_save_options_default();
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(edited, SCRATCH_FILE, &options, NULL));

    nmo_document_t *reloaded = load_document(ctx, SCRATCH_FILE);
    ASSERT_NOT_NULL(reloaded);
    const nmo_object_t *saved_mat = nmo_object_repository_find_by_file_id(
        nmo_document_internal_repository(reloaded), material_file_id);
    ASSERT_NOT_NULL(saved_mat);
    ASSERT_NOT_NULL(saved_mat->chunk);
    const nmo_material_state_t *saved_state = (const nmo_material_state_t *)nmo_object_get_state(saved_mat);
    ASSERT_NOT_NULL(saved_state);
    ASSERT_TRUE(saved_state->power == new_power);

    size_t saved_idx1 = 0u, saved_idx2 = 0u, saved_len1 = 0u, saved_len2 = 0u;
    const uint32_t *saved_w1 = NULL, *saved_w2 = NULL;
    ASSERT_TRUE(find_section_payload(saved_mat->chunk, kMultiwordSec1Id, &saved_idx1, &saved_w1, &saved_len1));
    ASSERT_TRUE(find_section_payload(saved_mat->chunk, kMultiwordSec2Id, &saved_idx2, &saved_w2, &saved_len2));
    ASSERT_EQ(orig_idx1, saved_idx1);
    ASSERT_EQ(orig_idx2, saved_idx2);
    ASSERT_EQ(5u, saved_len1);
    ASSERT_EQ(4u, saved_len2);
    ASSERT_TRUE(memcmp(kMultiwordSec1Words, saved_w1, sizeof(kMultiwordSec1Words)) == 0);
    ASSERT_TRUE(memcmp(kMultiwordSec2Words, saved_w2, sizeof(kMultiwordSec2Words)) == 0);

    corpus_chunk_stats_t stats;
    memset(&stats, 0, sizeof(stats));
    compare_repositories(nmo_document_internal_repository(pristine),
                         nmo_document_internal_repository(reloaded), baseline_path, &stats);
    ASSERT_EQ(1u, stats.chunk_mismatches);
    ASSERT_EQ(0u, stats.missing_objects);
    ASSERT_EQ(0u, stats.count_mismatches);

    remove(SCRATCH_FILE);
    remove(baseline_path);
    nmo_document_release(reloaded);
    nmo_document_release(edited);
    nmo_document_release(pristine);
    remove_generated_files();
    nmo_context_release(ctx);
}

TEST(generated_chunk_roundtrip, tracked_ids_in_unknown_section_remap_under_reordering)
{
    nmo_context_t *ctx = make_context();
    ASSERT_NOT_NULL(ctx);
    generate_files(ctx, NULL, NULL);
    remove(SCRATCH_FILE);

    nmo_document_t *edited = load_document(ctx, ALL_CLASSES_FILE);
    ASSERT_NOT_NULL(edited);
    nmo_object_repository_t *repo = nmo_document_internal_repository(edited);

    nmo_object_t *material = find_first_object_by_class(repo, NMO_CID_MATERIAL);
    ASSERT_NOT_NULL(material);
    ASSERT_NOT_NULL(material->chunk);
    ASSERT_EQ(1u, material->fidelity_captured);

    nmo_object_t *earlier = NULL;
    nmo_object_t *target = NULL;
    for (size_t i = 0; i < nmo_object_repository_get_count(repo); i++) {
        nmo_object_t *cand = nmo_object_repository_get_by_index(repo, i);
        if (cand == NULL || cand == material) {
            continue;
        }
        if (earlier == NULL) {
            earlier = cand;
        }
        if (cand != earlier &&
            (target == NULL || cand->fidelity_load_index > target->fidelity_load_index)) {
            target = cand;
        }
    }
    ASSERT_NOT_NULL(earlier);
    ASSERT_NOT_NULL(target);
    ASSERT_TRUE(target->fidelity_load_index > earlier->fidelity_load_index);

    const uint32_t old_target_file_index = target->fidelity_load_index;
    const uint32_t target_id = target->id;
    const uint32_t sec_payload[4] = {
        0xCAFE0001u,
        old_target_file_index,
        0xCAFE0002u,
        0xCAFE0003u,
    };
    const size_t sec_word_base = material->chunk->data.count + 2u;
    ASSERT_TRUE(append_unknown_section_words(material->chunk, kMultiwordSec1Id, sec_payload, 4u));

    /* Mark slot 1 of the unknown section as a tracked ID so merge_residue translates it. */
    const uint32_t tracked_pos = (uint32_t)(sec_word_base + 1u);
    ASSERT_EQ(NMO_OK, nmo_chunk_array_append(
        &material->chunk->ids, material->chunk->arena, sizeof(uint32_t), &tracked_pos));
    material->chunk->chunk_options |= NMO_CHUNK_OPTION_IDS;
    ASSERT_EQ(NMO_OK, nmo_object_system_capture_fidelity(
        repo, nmo_context_get_type_runtime(ctx), NULL, NULL));
    ASSERT_NOT_NULL(material->fidelity_canonical);
    ASSERT_EQ(old_target_file_index, target->fidelity_load_index);

    /* Remove `earlier` so `target` shifts to old_target_file_index - 1, then edit material. */
    ASSERT_EQ(NMO_OK, nmo_object_repository_remove(repo, earlier->id));
    nmo_material_state_t *state = (nmo_material_state_t *)nmo_object_get_state(material);
    ASSERT_NOT_NULL(state);
    state->power += 3.5f;

    /* Tracked residue must succeed even under NMO_SAVE_STRICT_FIDELITY. */
    nmo_save_options_t strict_options = nmo_save_options_default();
    strict_options.flags |= NMO_SAVE_STRICT_FIDELITY;
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(edited, SCRATCH_FILE, &strict_options, NULL));

    nmo_document_t *reloaded = load_document(ctx, SCRATCH_FILE);
    ASSERT_NOT_NULL(reloaded);
    nmo_object_repository_t *reloaded_repo = nmo_document_internal_repository(reloaded);

    /* Locate reloaded target (whose file index shifted) and reloaded material. */
    const nmo_object_t *reloaded_target = NULL;
    for (size_t i = 0; i < nmo_object_repository_get_count(reloaded_repo); i++) {
        const nmo_object_t *cand = nmo_object_repository_get_by_index(reloaded_repo, i);
        if (cand != NULL && strcmp(cand->name, target->name) == 0) {
            reloaded_target = cand;
            break;
        }
    }
    (void)target_id;
    ASSERT_NOT_NULL(reloaded_target);
    ASSERT_NE(old_target_file_index, reloaded_target->fidelity_load_index);

    const nmo_object_t *reloaded_mat = NULL;
    for (size_t i = 0; i < nmo_object_repository_get_count(reloaded_repo); i++) {
        const nmo_object_t *cand = nmo_object_repository_get_by_index(reloaded_repo, i);
        if (cand != NULL && cand->class_id == NMO_CID_MATERIAL) {
            reloaded_mat = cand;
            break;
        }
    }
    ASSERT_NOT_NULL(reloaded_mat);
    ASSERT_NOT_NULL(reloaded_mat->chunk);

    const uint32_t *saved_words = NULL;
    size_t saved_count = 0u;
    ASSERT_TRUE(find_section_payload(
        reloaded_mat->chunk, kMultiwordSec1Id, NULL, &saved_words, &saved_count));
    ASSERT_EQ(4u, saved_count);
    ASSERT_EQ(0xCAFE0001u, saved_words[0]);
    ASSERT_EQ(reloaded_target->fidelity_load_index, saved_words[1]);
    ASSERT_EQ(0xCAFE0002u, saved_words[2]);
    ASSERT_EQ(0xCAFE0003u, saved_words[3]);

    remove(SCRATCH_FILE);
    nmo_document_release(reloaded);
    nmo_document_release(edited);
    remove_generated_files();
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(generated_chunk_roundtrip, the_files_cover_the_classes_and_carry_unmodeled_data);
    REGISTER_TEST(generated_chunk_roundtrip, every_object_chunk_survives_save_and_reload);
    REGISTER_TEST(generated_chunk_roundtrip, default_save_keeps_untouched_objects_byte_exact);
    REGISTER_TEST(generated_chunk_roundtrip, deleting_an_object_keeps_the_others_intact);
    REGISTER_TEST(generated_chunk_roundtrip, parsed_chunks_serialize_to_the_bytes_they_came_from);
    REGISTER_TEST(generated_chunk_roundtrip, edited_object_keeps_a_trailing_dword_it_does_not_model);
    REGISTER_TEST(generated_chunk_roundtrip, edited_object_keeps_a_section_it_does_not_know);
    REGISTER_TEST(generated_chunk_roundtrip, injected_fidelity_commit_failure_aborts_save_and_restores_chunk);
    REGISTER_TEST(generated_chunk_roundtrip, strict_fidelity_rejects_opaque_residue_under_reordering);
    REGISTER_TEST(generated_chunk_roundtrip,
                  edited_object_preserves_multiword_plugin_sections_exact_bytes_and_placement);
    REGISTER_TEST(generated_chunk_roundtrip, tracked_ids_in_unknown_section_remap_under_reordering);
TEST_MAIN_END()

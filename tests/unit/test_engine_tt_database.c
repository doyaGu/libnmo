#include "engine_tt_fixture.h"

#define GUID_SET_DATABASE_PROPERTIES NMO_GUID(0x1436624f, 0x34e1290a)
#define GUID_LOAD_DATABASE NMO_GUID(0x05441494, 0x38ac7789)
#define GUID_SAVE_DATABASE NMO_GUID(0x5d303e9d, 0x552c0af2)
#define GUID_REGISTER_ARRAY NMO_GUID(0x348773dc, 0x19ae6322)

/* Bytes of a database file */
typedef struct tdb {
    unsigned char data[256];
    size_t size;
} tdb_t;

static void tdb_bytes(tdb_t *t, const void *bytes, size_t size)
{
    ASSERT_TRUE(t->size + size <= sizeof(t->data));
    memcpy(t->data + t->size, bytes, size);
    t->size += size;
}

static void tdb_int(tdb_t *t, int32_t value)
{
    tdb_bytes(t, &value, sizeof(value));
}

static void tdb_text(tdb_t *t, const char *text)
{
    tdb_bytes(t, text, strlen(text) + 1u);
}

/* The "Scores" array as the database file holds it */
static void scores_table(tdb_t *array)
{
    tdb_int(array, 3); /* columns */
    tdb_int(array, 2); /* rows */
    tdb_int(array, 1); /* key column */
    tdb_text(array, "Name");
    tdb_int(array, CKARRAYTYPE_STRING);
    tdb_text(array, "Points");
    tdb_int(array, CKARRAYTYPE_INT);
    tdb_text(array, "Ratio");
    tdb_int(array, CKARRAYTYPE_FLOAT);
    tdb_text(array, "Ann"); /* column by column */
    tdb_text(array, "Bob");
    tdb_int(array, 4200);
    tdb_int(array, 3100);
    const float ratios[2] = {0.5f, 0.25f};
    tdb_bytes(array, ratios, sizeof(ratios));
}

/* The reader turns b into -(rotl(b, 3) ^ 0xAF); this is its inverse */
static void scramble(tdb_t *t)
{
    for (size_t i = 0; i < t->size; i++) {
        unsigned char x = (unsigned char)((unsigned char)-t->data[i] ^ 0xAFu);
        t->data[i] = (unsigned char)((x >> 3) | (x << 5));
    }
}

/* The database file TT Database Manager reads: another chunk, then "Scores", scrambled */
static void write_database(const char *name)
{
    tdb_t array = {0};
    scores_table(&array);

    tdb_t file = {0};
    tdb_text(&file, "Other"); /* a chunk before it */
    tdb_int(&file, 4);
    tdb_int(&file, 0);
    tdb_text(&file, "Scores");
    tdb_int(&file, (int32_t)array.size);
    tdb_bytes(&file, array.data, array.size);
    scramble(&file);

    char path[512];
    snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, name);
    FILE *out = fopen(path, "wb");
    ASSERT_NOT_NULL(out);
    ASSERT_EQ(file.size, fwrite(file.data, 1, file.size, out));
    fclose(out);
}

TEST(engine_tt, load_database_fills_the_array_of_its_name)
{
    write_database("tt.tdb");
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t set = fixture_block(&f, GUID_SET_DATABASE_PROPERTIES, "Set");
    nmo_object_id_t empty = fixture_block(&f, GUID_SET_DATABASE_PROPERTIES, "Empty");
    nmo_object_id_t load = fixture_block(&f, GUID_LOAD_DATABASE, "Load");
    nmo_object_id_t missing = fixture_block(&f, GUID_LOAD_DATABASE, "Missing");
    nmo_object_id_t loaded = fixture_block(&f, GUID_NOP, "Loaded");
    nmo_object_id_t failed = fixture_block(&f, GUID_NOP, "Failed");
    ASSERT_TRUE(set != 0 && load != 0 && missing != 0 && loaded != 0 && failed != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, set, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, set, 0), BLOCK_IN(&f, empty, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, empty, 0), BLOCK_IN(&f, load, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, load, 0), BLOCK_IN(&f, loaded, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, loaded, 0), BLOCK_IN(&f, missing, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, missing, 1), BLOCK_IN(&f, failed, 0), 0);
    input_text(&f, BLOCK_PIN(&f, set, 0), "tt.tdb");
    input_text(&f, BLOCK_PIN(&f, empty, 0), "");
    fixture_input_int(&f, BLOCK_PIN(&f, empty, 1), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, load, 0), 2);
    input_text(&f, BLOCK_PIN(&f, load, 1), "Scores");
    input_text(&f, BLOCK_PIN(&f, missing, 1), "Nothing");
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, loaded));
    ASSERT_EQ(1u, runs(&f, failed));
    nmo_object_id_t scores = eng_object_named(f.engine, "Scores", NMO_CID_DATAARRAY);
    ASSERT_TRUE(scores != 0);
    ASSERT_TRUE(eng_scene_contains(eng_current_scene(f.engine), scores));
    ASSERT_EQ(3, nmo_engine_array_column_count(f.engine, scores));
    ASSERT_EQ(2, nmo_engine_array_row_count(f.engine, scores));
    ASSERT_EQ(CKARRAYTYPE_STRING, nmo_engine_array_column_type(f.engine, scores, 0));
    ASSERT_EQ(CKARRAYTYPE_FLOAT, nmo_engine_array_column_type(f.engine, scores, 2));
    nmo_engine_cell_t cell;
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, scores, 1, 0, &cell));
    ASSERT_STR_EQ("Bob", cell.text);
    ASSERT_EQ(4200, cell_int(&f, scores, 0, 1));
    float ratio = 0.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, scores, 1, 2, &cell));
    memcpy(&ratio, &cell.value, sizeof(ratio));
    ASSERT_FLOAT_EQ(0.25f, ratio, 0.0001f);

    fixture_end(&f);
}

TEST(engine_tt, database_load_clears_matched_tables_only_with_an_active_manager)
{
    tdb_t file = {0};
    tdb_text(&file, "Scores");
    tdb_int(&file, 4);
    tdb_int(&file, -1); /* a matched chunk whose payload is shorter than its header */
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, "bad-db.tdb");
    FILE *out = fopen(path, "wb");
    ASSERT_NOT_NULL(out);
    ASSERT_EQ(file.size, fwrite(file.data, 1, file.size, out));
    fclose(out);

    for (int active = 0; active < 2; ++active) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t array = fixture_create(&f, NMO_CID_DATAARRAY, "Scores");
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        nmo_object_id_t set = fixture_block(&f, GUID_SET_DATABASE_PROPERTIES, "Set");
        nmo_object_id_t load = fixture_block(&f, GUID_LOAD_DATABASE, "Load");
        nmo_object_id_t reg = fixture_block(&f, GUID_REGISTER_ARRAY, "Register");
        nmo_object_id_t ok = fixture_block(&f, GUID_NOP, "Registered");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, set, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, set, active ? 0 : 1), BLOCK_IN(&f, load, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, load, 1), BLOCK_IN(&f, reg, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, reg, 0), BLOCK_IN(&f, ok, 0), 0);
        input_text(&f, BLOCK_PIN(&f, set, 0), "bad-db.tdb");
        fixture_input_int(&f, BLOCK_PIN(&f, set, 1), 0);
        fixture_input_int(&f, BLOCK_PIN(&f, load, 0), 2);
        input_text(&f, BLOCK_PIN(&f, load, 1), "Scores");
        fixture_input_int(&f, BLOCK_PIN(&f, reg, 0), (int32_t)array);
        fixture_commit(&f, NULL);
        nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(f.engine, array, -1, CKARRAYTYPE_INT,
                                                        NMO_GUID_NULL));
        ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, array, -1, NULL));
        const eng_manager_desc_t *database = NULL;
        for (size_t i = 0; i < f.engine->managers.count; ++i) {
            const eng_manager_desc_t *desc = NMO_ARRAY_DATA(eng_manager_t, &f.engine->managers)[i].desc;
            if (nmo_guid_equals(desc->guid, NMO_GUID(0x4db6188e, 0x287e1410))) database = desc;
        }
        ASSERT_NOT_NULL(database);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        if (!active) ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, database, false));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
        ASSERT_EQ(!active, nmo_engine_io_is_active(f.engine, BLOCK_IN(&f, load, 0)));
        ASSERT_EQ(!active, nmo_engine_io_is_active(f.engine, BLOCK_IN(&f, reg, 0)));
        ASSERT_EQ(0, nmo_engine_io_is_active(f.engine, BLOCK_IN(&f, set, 0)));
        ASSERT_EQ(!active, nmo_engine_array_column_count(f.engine, array));
        ASSERT_EQ(!active, nmo_engine_array_row_count(f.engine, array));
        ASSERT_EQ((unsigned)active, runs(&f, ok));
        fixture_end(&f);
    }
    remove(path);
}

TEST(engine_tt, save_database_writes_the_registered_arrays)
{
    write_database("save.tdb");
    for (int with_writer = 0; with_writer < 2; with_writer++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        ASSERT_TRUE(fixture_create(&f, NMO_CID_DATAARRAY, "Scores") != 0);
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        /* Loaded with Auto Register (its default), then saved */
        nmo_object_id_t set = fixture_block(&f, GUID_SET_DATABASE_PROPERTIES, "Set");
        nmo_object_id_t load = fixture_block(&f, GUID_LOAD_DATABASE, "Load");
        nmo_object_id_t save = fixture_block(&f, GUID_SAVE_DATABASE, "Save");
        nmo_object_id_t saved = fixture_block(&f, GUID_NOP, "Saved");
        nmo_object_id_t failed = fixture_block(&f, GUID_NOP, "Failed");
        ASSERT_TRUE(set != 0 && load != 0 && save != 0 && saved != 0 && failed != 0);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, set, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, set, 0), BLOCK_IN(&f, load, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, load, 0), BLOCK_IN(&f, save, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, save, 0), BLOCK_IN(&f, saved, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, save, 1), BLOCK_IN(&f, failed, 0), 0);
        input_text(&f, BLOCK_PIN(&f, set, 0), "save.tdb");
        input_text(&f, BLOCK_PIN(&f, load, 1), "Scores");
        fixture_commit(&f, NULL);
        nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);
        written_t w;
        memset(&w, 0, sizeof(w));
        if (with_writer) {
            nmo_engine_set_file_writer(f.engine, keep_written, &w);
        }

        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        if (!with_writer) {
            /* Nowhere to write: an unwritable file */
            ASSERT_EQ(1u, runs(&f, failed));
            ASSERT_EQ(0u, runs(&f, saved));
            fixture_end(&f);
            continue;
        }
        ASSERT_EQ(1u, runs(&f, saved));
        ASSERT_EQ(1, w.count);
        ASSERT_STR_EQ("save.tdb", w.name);
        /* Only the registered array, as it was read: names, types, cells column by column */
        tdb_t array = {0};
        scores_table(&array);
        tdb_t expected = {0};
        tdb_text(&expected, "Scores");
        tdb_int(&expected, (int32_t)array.size);
        tdb_bytes(&expected, array.data, array.size);
        scramble(&expected);
        ASSERT_EQ(expected.size, w.size);
        ASSERT_TRUE(memcmp(expected.data, w.data, w.size) == 0);
        fixture_end(&f);
    }
}

TEST(engine_tt, register_array_registers_once_and_clear_forgets)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t array = fixture_create(&f, NMO_CID_DATAARRAY, "A");
    ASSERT_TRUE(array != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t set = fixture_block(&f, GUID_SET_DATABASE_PROPERTIES, "Set");
    nmo_object_id_t once = fixture_block(&f, GUID_REGISTER_ARRAY, "Register");
    nmo_object_id_t twice = fixture_block(&f, GUID_REGISTER_ARRAY, "Register Again");
    nmo_object_id_t save = fixture_block(&f, GUID_SAVE_DATABASE, "Save");
    nmo_object_id_t clear = fixture_block(&f, GUID_REGISTER_ARRAY, "Clear");
    nmo_object_id_t save_cleared = fixture_block(&f, GUID_SAVE_DATABASE, "Save Cleared");
    nmo_object_id_t failed = fixture_block(&f, GUID_NOP, "Failed");
    ASSERT_TRUE(set != 0 && once != 0 && twice != 0 && save != 0 && clear != 0 &&
                save_cleared != 0 && failed != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, set, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, set, 0), BLOCK_IN(&f, once, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, once, 0), BLOCK_IN(&f, twice, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, twice, 1), BLOCK_IN(&f, save, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, save, 0), BLOCK_IN(&f, clear, 1), 0);
    fixture_link(&f, BLOCK_OUT(&f, clear, 0), BLOCK_IN(&f, save_cleared, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, save_cleared, 1), BLOCK_IN(&f, failed, 0), 0);
    input_text(&f, BLOCK_PIN(&f, set, 0), "registered.tdb");
    fixture_input_int(&f, BLOCK_PIN(&f, once, 0), (int32_t)array);
    fixture_input_int(&f, BLOCK_PIN(&f, twice, 0), (int32_t)array);
    fixture_commit(&f, NULL);
    written_t w;
    memset(&w, 0, sizeof(w));
    nmo_engine_set_file_writer(f.engine, keep_written, &w);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    /* Registered once (the second is an Error): one chunk, the array "A" */
    ASSERT_EQ(1, w.count);
    ASSERT_STR_EQ("registered.tdb", w.name);
    ASSERT_TRUE(w.size > 6);
    unsigned char plain[512];
    for (size_t i = 0; i < w.size; i++) {
        unsigned char r = (unsigned char)((w.data[i] << 3) | (w.data[i] >> 5));
        plain[i] = (unsigned char)(0u - (r ^ 0xAFu));
    }
    ASSERT_TRUE(memcmp(plain, "A", 2) == 0);
    int32_t chunk_size = 0;
    memcpy(&chunk_size, plain + 2, sizeof(chunk_size));
    ASSERT_EQ(w.size, 6u + (size_t)chunk_size);
    /* Cleared: no array and no file to save to */
    ASSERT_EQ(1u, runs(&f, failed));
    ASSERT_EQ(1, w.count);
    fixture_end(&f);
}

static void append_empty_database_array(tdb_t *file, const char *name)
{
    tdb_text(file, name);
    tdb_int(file, 12);
    tdb_int(file, 0);
    tdb_int(file, 0);
    tdb_int(file, -1);
}

static void step_database_script(engine_fixture_t *f, nmo_object_id_t script)
{
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f->engine, script, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f->engine, 20.0f));
}

TEST(engine_tt, database_checkpoint_replays_file_and_array_registration_order)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 4u * 1024u * 1024u;
#endif
    nmo_object_id_t first = fixture_create(&f, NMO_CID_DATAARRAY, "First");
    nmo_object_id_t second = fixture_create(&f, NMO_CID_DATAARRAY, "Second");
    nmo_object_id_t other = fixture_create(&f, NMO_CID_DATAARRAY, "Other");
    ASSERT_TRUE(first != 0 && second != 0 && other != 0);

    nmo_object_id_t root_in = 0, branch_in = 0, save_in = 0;
    nmo_object_id_t root = fixture_add_script(&f, "Set Original Database", &root_in);
    nmo_object_id_t branch = fixture_add_script(&f, "Replace Database", &branch_in);
    nmo_object_id_t save_script = fixture_add_script(&f, "Save Database", &save_in);
    ASSERT_TRUE(root != 0 && branch != 0 && save_script != 0);
    fixture_begin_edit(&f);

    nmo_object_id_t set_root = fixture_block_in(&f, root, GUID_SET_DATABASE_PROPERTIES, "Set");
    nmo_object_id_t register_first = fixture_block_in(&f, root, GUID_REGISTER_ARRAY, "Register First");
    nmo_object_id_t register_second = fixture_block_in(&f, root, GUID_REGISTER_ARRAY, "Register Second");
    fixture_link_in(&f, root, root_in, BLOCK_IN(&f, set_root, 0), 0);
    fixture_link_in(&f, root, BLOCK_OUT(&f, set_root, 0), BLOCK_IN(&f, register_second, 0), 0);
    fixture_link_in(&f, root, BLOCK_OUT(&f, register_second, 0), BLOCK_IN(&f, register_first, 0), 0);
    input_text(&f, BLOCK_PIN(&f, set_root, 0), "original.tdb");
    fixture_input_int(&f, BLOCK_PIN(&f, set_root, 1), 1);
    fixture_input_int(&f, BLOCK_PIN(&f, register_first, 0), (int32_t)first);
    fixture_input_int(&f, BLOCK_PIN(&f, register_second, 0), (int32_t)second);

    nmo_object_id_t clear = fixture_block_in(&f, branch, GUID_REGISTER_ARRAY, "Clear");
    nmo_object_id_t set_other = fixture_block_in(&f, branch, GUID_SET_DATABASE_PROPERTIES, "Set");
    nmo_object_id_t register_other = fixture_block_in(&f, branch, GUID_REGISTER_ARRAY, "Register Other");
    fixture_link_in(&f, branch, branch_in, BLOCK_IN(&f, clear, 1), 0);
    fixture_link_in(&f, branch, BLOCK_OUT(&f, clear, 0), BLOCK_IN(&f, set_other, 0), 0);
    fixture_link_in(&f, branch, BLOCK_OUT(&f, set_other, 0), BLOCK_IN(&f, register_other, 0), 0);
    input_text(&f, BLOCK_PIN(&f, set_other, 0), "branch.tdb");
    fixture_input_int(&f, BLOCK_PIN(&f, set_other, 1), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, register_other, 0), (int32_t)other);

    nmo_object_id_t save = fixture_block_in(&f, save_script, GUID_SAVE_DATABASE, "Save");
    fixture_link_in(&f, save_script, save_in, BLOCK_IN(&f, save, 0), 0);
    fixture_commit(&f, NULL);

    /* Capture writes in host-owned scratch without committing speculative files. */
    written_t written = {0};
    nmo_engine_set_file_writer(f.engine, keep_written, &written);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    step_database_script(&f, root);
    ASSERT_EQ(1u, runs(&f, set_root));
    ASSERT_EQ(1u, runs(&f, register_second));
    ASSERT_EQ(1u, runs(&f, register_first));
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_TRUE(nmo_engine_at_checkpoint_boundary(f.engine));
    nmo_region_image_t *image = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(image);
#endif

    tdb_t original = {0};
    append_empty_database_array(&original, "Second");
    append_empty_database_array(&original, "First");
    scramble(&original);
    step_database_script(&f, save_script);
    ASSERT_EQ(1u, runs(&f, save));
    ASSERT_EQ(1, written.count);
    ASSERT_STR_EQ("original.tdb", written.name);
    ASSERT_EQ(original.size, written.size);
    ASSERT_MEM_EQ(original.data, written.data, original.size);

    step_database_script(&f, branch);
    step_database_script(&f, save_script);
    tdb_t replacement = {0};
    append_empty_database_array(&replacement, "Other");
    ASSERT_EQ(2, written.count);
    ASSERT_STR_EQ("branch.tdb", written.name);
    ASSERT_EQ(replacement.size, written.size);
    ASSERT_MEM_EQ(replacement.data, written.data, replacement.size);

#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_TRUE(nmo_engine_at_checkpoint_boundary(f.engine));
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, image));
    step_database_script(&f, save_script);
    ASSERT_EQ(3, written.count);
    ASSERT_STR_EQ("original.tdb", written.name);
    ASSERT_EQ(original.size, written.size);
    ASSERT_MEM_EQ(original.data, written.data, original.size);
    nmo_region_image_destroy(image);
#endif
    fixture_end(&f);
}

typedef struct database_manager_change {
    nmo_engine_t *engine;
    const eng_manager_desc_t *manager;
    nmo_object_id_t operation;
    nmo_status_t result;
    unsigned count;
} database_manager_change_t;

static void deactivate_database_on_parameter_read(const nmo_engine_event_t *event, void *user_data)
{
    database_manager_change_t *change = user_data;
    if (event->kind == NMO_ENGINE_EVENT_OPERATION && event->object_id == change->operation) {
        change->count++;
        change->result = eng_set_manager_active(change->engine, change->manager, false);
    }
}

TEST(engine_tt, set_database_properties_uses_the_manager_selected_before_parameter_evaluation)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t array = fixture_create(&f, NMO_CID_DATAARRAY, "Array");
    ASSERT_TRUE(array != 0);
    nmo_object_id_t set_in = 0, save_in = 0;
    nmo_object_id_t setup = fixture_add_script(&f, "Setup", &set_in);
    nmo_object_id_t save_script = fixture_add_script(&f, "Export", &save_in);
    ASSERT_TRUE(setup != 0 && save_script != 0);
    fixture_begin_edit(&f);

    nmo_object_id_t set = fixture_block_in(&f, setup, GUID_SET_DATABASE_PROPERTIES, "Set");
    nmo_object_id_t done = fixture_block_in(&f, setup, GUID_NOP, "Set Done");
    fixture_link_in(&f, setup, set_in, BLOCK_IN(&f, set, 0), 0);
    fixture_link_in(&f, setup, BLOCK_OUT(&f, set, 0), BLOCK_IN(&f, done, 0), 0);
    input_text(&f, BLOCK_PIN(&f, set, 0), "selected.tdb");

    database_manager_change_t change = {0};
    nmo_object_id_t operand = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, setup, NMO_SCRIPT_EDIT_PARAM_LOCAL,
        CKPGUID_BOOL, "Scrambled", &operand));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, operand, "false"));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, setup, NMO_OP_GUID_NOT,
        operand, 0, 0, &change.operation));
    const nmo_parameteroperation_state_t *operation = fixture_state(&f, change.operation);
    ASSERT_NOT_NULL(operation);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, nmo_parameteroperation_out_id(operation),
        BLOCK_PIN(&f, set, 1)));

    nmo_object_id_t reg = fixture_block_in(&f, save_script, GUID_REGISTER_ARRAY, "Register");
    nmo_object_id_t save = fixture_block_in(&f, save_script, GUID_SAVE_DATABASE, "Save");
    fixture_link_in(&f, save_script, save_in, BLOCK_IN(&f, reg, 0), 0);
    fixture_link_in(&f, save_script, BLOCK_OUT(&f, reg, 0), BLOCK_IN(&f, save, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, reg, 0), (int32_t)array);
    fixture_commit(&f, NULL);

    change.engine = f.engine;
    for (size_t i = 0; i < f.engine->managers.count; i++) {
        const eng_manager_desc_t *desc = NMO_ARRAY_DATA(eng_manager_t, &f.engine->managers)[i].desc;
        if (nmo_guid_equals(desc->guid, NMO_GUID(0x4db6188e, 0x287e1410))) {
            change.manager = desc;
            break;
        }
    }
    ASSERT_NOT_NULL(change.manager);
    written_t written = {0};
    nmo_engine_set_file_writer(f.engine, keep_written, &written);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_engine_set_trace(f.engine, deactivate_database_on_parameter_read, &change);
    step_database_script(&f, setup);
    nmo_engine_set_trace(f.engine, NULL, NULL);
    ASSERT_EQ(1u, change.count);
    ASSERT_EQ(NMO_OK, change.result);
    ASSERT_EQ(1u, runs(&f, done));

    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, change.manager, true));
    step_database_script(&f, save_script);
    tdb_t expected = {0};
    append_empty_database_array(&expected, "Array");
    scramble(&expected);
    ASSERT_EQ(1, written.count);
    ASSERT_STR_EQ("selected.tdb", written.name);
    ASSERT_EQ(expected.size, written.size);
    ASSERT_MEM_EQ(expected.data, written.data, expected.size);
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_tt, load_database_fills_the_array_of_its_name);
    REGISTER_TEST(engine_tt, database_load_clears_matched_tables_only_with_an_active_manager);
    REGISTER_TEST(engine_tt, save_database_writes_the_registered_arrays);
    REGISTER_TEST(engine_tt, register_array_registers_once_and_clear_forgets);
    REGISTER_TEST(engine_tt, database_checkpoint_replays_file_and_array_registration_order);
    REGISTER_TEST(engine_tt, set_database_properties_uses_the_manager_selected_before_parameter_evaluation);
TEST_MAIN_END()

#include "engine_tt_fixture.h"

#define GUID_LIST_DRIVER NMO_GUID(0x62d00456, 0x30eb4245)
#define GUID_LIST_SCREEN_MODES NMO_GUID(0x4e7a0194, 0x040328fd)
#define GUID_TT_GET_TIME NMO_GUID(0x3e715746, 0x45ce3b5a)
#define GUID_SPLIT_STRING NMO_GUID(0x5ae74e2f, 0x799c49b5)
#define GUID_LOAD_STRING NMO_GUID(0x391555d6, 0x42f2500e)
#define GUID_LINEAR_VOLUME NMO_GUID(0x09b335b3, 0x12d17cdc)
#define GUID_CHANGE_SCREEN_MODE NMO_GUID(0x38b84d97, 0x13932f28)
#define GUID_CONVERT_PIXEL NMO_GUID(0x18f96977, 0x18e20f83)
#define GUID_PLANAR_FILTER NMO_GUID(0x00cd320b, 0x32ed010b)
#define GUID_TT_COUNTER NMO_GUID(0x750f20fc, 0x3741186d)
#define GUID_TT_DEBUG NMO_GUID(0x4a446c43, 0x66fa2375)
#define GUID_DEBUG_ON NMO_GUID(0x3d00718f, 0x2c8b33a2)
#define GUID_GET_ENVIRONMENT_VARIABLE NMO_GUID(0x4c6513e9, 0x20e11177)
#define GUID_GET_CURRENT_DIRECTORY NMO_GUID(0x556e6df3, 0x24207d37)
#define GUID_REPLACE_PATH NMO_GUID(0x524a6bcb, 0x66f67774)
#define GUID_STATISTICS NMO_GUID(0x5fb70201, 0x65595af3)
#define GUID_CONVERT_BOX NMO_GUID(0x694867ff, 0x7db16d1f)
#define GUID_FIND_SUBSTRING NMO_GUID(0x12f31e27, 0x4cea0bf5)
#define GUID_GET_FULL_ANGLE NMO_GUID(0x7a18014d, 0x009d2e73)
#define GUID_CONVERT_TIME_TO_STRING NMO_GUID(0x69e34443, 0x459f23db)
#define GUID_PARAMETER_MAPPER NMO_GUID(0x033e30a1, 0x42f452fc)
#define GUID_CHRONO NMO_GUID(0x325d722d, 0x3d9e16e9)
#define GUID_CHILDREN_ITERATOR NMO_GUID(0x78041c90, 0x16de3cde)
#define GUID_WRITE_BACK NMO_GUID(0x78b31127, 0x0a875030)

TEST(engine_tt, system_values_come_from_the_host)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t variable = fixture_block(&f, GUID_GET_ENVIRONMENT_VARIABLE, "Variable");
    nmo_object_id_t unset = fixture_block(&f, GUID_GET_ENVIRONMENT_VARIABLE, "Unset");
    nmo_object_id_t directory = fixture_block(&f, GUID_GET_CURRENT_DIRECTORY, "Directory");
    nmo_object_id_t replace = fixture_block(&f, GUID_REPLACE_PATH, "Replace");
    nmo_object_id_t no_category = fixture_block(&f, GUID_REPLACE_PATH, "No Category");
    nmo_object_id_t not_found = fixture_block(&f, GUID_NOP, "Not Found");
    nmo_object_id_t replaced = fixture_block(&f, GUID_NOP, "Replaced");
    nmo_object_id_t failed = fixture_block(&f, GUID_NOP, "Failed");
    ASSERT_TRUE(variable != 0 && unset != 0 && directory != 0 && replace != 0 &&
                no_category != 0 && not_found != 0 && replaced != 0 && failed != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, variable, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, variable, 0), BLOCK_IN(&f, unset, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, unset, 1), BLOCK_IN(&f, not_found, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, not_found, 0), BLOCK_IN(&f, directory, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, directory, 0), BLOCK_IN(&f, replace, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, replace, 0), BLOCK_IN(&f, replaced, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, replaced, 0), BLOCK_IN(&f, no_category, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, no_category, 1), BLOCK_IN(&f, failed, 0), 0);
    input_text(&f, BLOCK_PIN(&f, variable, 0), "gravity");
    input_text(&f, BLOCK_PIN(&f, unset, 0), "Missing");
    input_text(&f, BLOCK_PIN(&f, replace, 0), "\\Sounds\\");
    input_text(&f, BLOCK_PIN(&f, replace, 1), "\\Sounds_low\\");
    input_text(&f, BLOCK_PIN(&f, replace, 2), "C:\\Game");
    fixture_input_int(&f, BLOCK_PIN(&f, replace, 3), NMO_ENGINE_PATH_SOUND);
    fixture_input_int(&f, BLOCK_PIN(&f, no_category, 3), 3);
    fixture_commit(&f, NULL);
    /* Names compare without case, as Windows compares them */
    ASSERT_EQ(NMO_OK, nmo_engine_set_environment_variable(f.engine, "Gravity", "C:\\Game\\"));
    ASSERT_EQ(NMO_OK, nmo_engine_set_current_directory(f.engine, "C:\\Game\\Bin"));
    ASSERT_EQ(NMO_OK, nmo_engine_add_path(f.engine, NMO_ENGINE_PATH_SOUND, "C:\\Game\\Sounds\\"));
    ASSERT_EQ(NMO_OK, nmo_engine_add_path(f.engine, NMO_ENGINE_PATH_SOUND, "C:\\Game\\Music\\"));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    const void *text = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, BLOCK_POUT(&f, variable, 0), &text, NULL, NULL));
    ASSERT_STR_EQ("C:\\Game\\", (const char *)text);
    ASSERT_EQ(1u, runs(&f, not_found));
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, BLOCK_POUT(&f, directory, 0), &text, NULL, NULL));
    ASSERT_STR_EQ("C:\\Game\\Bin", (const char *)text);
    /* NeMo2 renames the first path matching the old path. */
    ASSERT_EQ(1u, runs(&f, replaced));
    ASSERT_STR_EQ("C:\\Game\\Sounds_low\\", nmo_engine_path(f.engine, NMO_ENGINE_PATH_SOUND, 0));
    ASSERT_STR_EQ("C:\\Game\\Music\\", nmo_engine_path(f.engine, NMO_ENGINE_PATH_SOUND, 1));
    ASSERT_NULL(nmo_engine_path(f.engine, NMO_ENGINE_PATH_SOUND, 2));
    ASSERT_EQ(1u, runs(&f, failed));
    fixture_end(&f);
}

TEST(engine_tt, debug_mode_and_exit_to_system)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t before = fixture_block(&f, GUID_TT_DEBUG, "Before");
    nmo_object_id_t debug_on = fixture_block(&f, GUID_DEBUG_ON, "Debug On");
    nmo_object_id_t after = fixture_block(&f, GUID_TT_DEBUG, "After");
    nmo_object_id_t exit_block = fixture_block(&f, GUID_EXIT_TO_SYSTEM, "Exit");
    ASSERT_TRUE(before != 0 && debug_on != 0 && after != 0 && exit_block != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, before, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, before, 0), BLOCK_IN(&f, debug_on, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, debug_on, 0), BLOCK_IN(&f, after, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, after, 0), BLOCK_IN(&f, exit_block, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, before, 3), 1); /* Enable */
    fixture_input_int(&f, BLOCK_PIN(&f, after, 3), 1);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_FALSE(nmo_engine_exit_requested(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    /* Not in debug mode the first keeps its input; the second writes and takes it */
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, BLOCK_IN(&f, before, 0)));
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, BLOCK_IN(&f, after, 0)));
    ASSERT_EQ(1u, runs(&f, exit_block));
    ASSERT_TRUE(nmo_engine_exit_requested(f.engine));
    fixture_end(&f);
}

TEST(engine_tt, statistics_reports_the_last_frame)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t stats = fixture_block(&f, GUID_STATISTICS, "Statistics");
    ASSERT_TRUE(stats != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, stats, 0), 0);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    /* Each frame runs the script and the block, and parses the script's link; from the
     * second frame on the profiling counts the object too */
    const int32_t objects[2] = {0, 1};
    for (int frame = 0; frame < 2; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        float fps = 0.0f;
        read_value(&f, BLOCK_POUT(&f, stats, 0), &fps, sizeof(fps));
        ASSERT_FLOAT_EQ(50.0f, fps, 0.0001f);
        float interface_time = 0.0f;
        read_value(&f, BLOCK_POUT(&f, stats, 1), &interface_time, sizeof(interface_time));
        ASSERT_FLOAT_EQ(20.0f, interface_time, 0.0001f);
        if (frame == 0) {
            continue; /* the counts of the frame before the first */
        }
        const int32_t expected[5] = {objects[frame - 1], 2, 1, 1, 0};
        for (int i = 0; i < 5; i++) {
            int32_t count = -1;
            read_value(&f, BLOCK_POUT(&f, stats, 9 + i), &count, sizeof(count));
            ASSERT_EQ(expected[i], count);
        }
    }
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    int32_t active_objects = -1;
    read_value(&f, BLOCK_POUT(&f, stats, 9), &active_objects, sizeof(active_objects));
    ASSERT_EQ(objects[1], active_objects);
    fixture_end(&f);
}

TEST(engine_tt, read_registry_reads_what_the_host_set)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t found = fixture_block(&f, GUID_READ_REGISTRY, "Found");
    nmo_object_id_t missing = fixture_block(&f, GUID_READ_REGISTRY, "Missing");
    nmo_object_id_t ok = fixture_block(&f, GUID_NOP, "OK");
    nmo_object_id_t missing_ok = fixture_block(&f, GUID_NOP, "Miss still continues");
    nmo_object_id_t failed = fixture_block(&f, GUID_NOP, "Failed");
    ASSERT_TRUE(found != 0 && missing != 0 && ok != 0 && failed != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, found, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, found, 0), BLOCK_IN(&f, ok, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, ok, 0), BLOCK_IN(&f, missing, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, missing, 1), BLOCK_IN(&f, failed, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, missing, 0), BLOCK_IN(&f, missing_ok, 0), 0);
    input_text(&f, BLOCK_PIN(&f, found, 0), "Software\\Game\\");
    input_text(&f, BLOCK_PIN(&f, found, 1), "Language");
    input_text(&f, BLOCK_PIN(&f, missing, 0), "Software\\Game\\");
    input_text(&f, BLOCK_PIN(&f, missing, 1), "Volume");
    fixture_commit(&f, NULL);
    /* Keys and names compare without case, and without the key's trailing backslashes */
    ASSERT_EQ(NMO_OK, nmo_engine_set_registry_value(f.engine, "software\\game", "LANGUAGE", "1"));
    ASSERT_EQ(NMO_OK, nmo_engine_set_registry_value(f.engine, "Software\\Game", "Language", "3"));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    int32_t language = 0;
    read_value(&f, BLOCK_POUT(&f, found, 0), &language, sizeof(language));
    ASSERT_EQ(3, language);
    ASSERT_EQ(1u, runs(&f, ok));
    ASSERT_EQ(1u, runs(&f, failed));
    ASSERT_EQ(1u, runs(&f, missing_ok));
    fixture_end(&f);
}

TEST(engine_tt, registry_array_reads_continue_past_misses_without_an_ok_pulse)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t table = fixture_create(&f, NMO_CID_DATAARRAY, "Ignored Object Name");
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t read = fixture_block(&f, GUID_READ_REGISTRY, "Read");
    nmo_object_id_t ok = fixture_block(&f, GUID_NOP, "OK");
    nmo_object_id_t failed = fixture_block(&f, GUID_NOP, "Failed");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, read, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, read, 0), BLOCK_IN(&f, ok, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, read, 1), BLOCK_IN(&f, failed, 0), 0);
    input_text(&f, BLOCK_PIN(&f, read, 0), "Section");
    fixture_input_int(&f, BLOCK_PIN(&f, read, 2), (int32_t)table);
    input_text(&f, BLOCK_PIN(&f, read, 3), "");
    const nmo_behavior_state_t *state = fixture_state(&f, read);
    nmo_object_id_t mode = nmo_behavior_ref_array_get_id(&state->local_parameters, 0);
    fixture_commit(&f, NULL);
    int32_t flag = 0x100; /* full CKBOOL, not its low byte */
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, mode, &flag, sizeof(flag)));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(f.engine, table, -1, CKARRAYTYPE_INT, NMO_GUID_NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(f.engine, table, -1, CKARRAYTYPE_PARAMETER, CKPGUID_BOOL));
    for (int32_t row = 0; row < 2; ++row) {
        ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, table, -1, NULL));
        nmo_engine_cell_t cell = {.type = CKARRAYTYPE_INT, .value = 71};
        ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, table, row, 0, &cell));
        cell = (nmo_engine_cell_t){.type = CKARRAYTYPE_PARAMETER, .data = &flag, .size = sizeof(flag)};
        ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, table, row, 1, &cell));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_set_registry_value(f.engine, "Section\\\\0", "1", "012suffix"));
    ASSERT_EQ(NMO_OK, nmo_engine_set_registry_value(f.engine, "Section\\\\1", "1", "429"));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, BLOCK_IN(&f, read, 0)));
    ASSERT_EQ(0u, runs(&f, ok));
    ASSERT_EQ(1u, runs(&f, failed));
    ASSERT_EQ(0, cell_int(&f, table, 0, 0));
    ASSERT_EQ(12, cell_int(&f, table, 1, 0));
    nmo_engine_cell_t cell;
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, table, 0, 1, &cell));
    ASSERT_NOT_NULL(cell.data);
    memcpy(&flag, cell.data, sizeof(flag));
    ASSERT_EQ(0x100, flag);
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, table, 1, 1, &cell));
    ASSERT_NOT_NULL(cell.data);
    memcpy(&flag, cell.data, sizeof(flag));
    ASSERT_EQ(429, flag);
    fixture_end(&f);
}

TEST(engine_tt, drivers_and_screen_modes_fill_their_arrays)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t drivers = fixture_create(&f, NMO_CID_DATAARRAY, "Drivers");
    nmo_object_id_t modes = fixture_create(&f, NMO_CID_DATAARRAY, "Modes");
    ASSERT_TRUE(drivers != 0 && modes != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t list_drivers = fixture_block(&f, GUID_LIST_DRIVER, "Drivers");
    nmo_object_id_t list_modes = fixture_block(&f, GUID_LIST_SCREEN_MODES, "Modes");
    nmo_object_id_t done = fixture_block(&f, GUID_NOP, "Done");
    ASSERT_TRUE(list_drivers != 0 && list_modes != 0 && done != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, list_drivers, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, list_drivers, 0), BLOCK_IN(&f, list_modes, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, list_modes, 0), BLOCK_IN(&f, done, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, list_drivers, 0), (int32_t)drivers);
    fixture_input_int(&f, BLOCK_PIN(&f, list_modes, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, list_modes, 1), (int32_t)modes);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, done));
    /* DriverName, DriverID, DriverDesc; Mode, Width, Height, Bpp */
    ASSERT_EQ(1, nmo_engine_array_row_count(f.engine, drivers));
    ASSERT_EQ(CKARRAYTYPE_STRING, nmo_engine_array_column_type(f.engine, drivers, 0));
    ASSERT_EQ(CKARRAYTYPE_INT, nmo_engine_array_column_type(f.engine, drivers, 1));
    ASSERT_EQ(CKARRAYTYPE_STRING, nmo_engine_array_column_type(f.engine, drivers, 2));
    ASSERT_EQ(4, nmo_engine_array_column_count(f.engine, modes));
    int32_t rows = nmo_engine_array_row_count(f.engine, modes);
    ASSERT_TRUE(rows > 1);
    bool has_16 = false;
    for (int32_t r = 0; r < rows; r++) {
        ASSERT_EQ(r, cell_int(&f, modes, r, 0));
        ASSERT_EQ(cell_int(&f, modes, r, 1) * 3, cell_int(&f, modes, r, 2) * 4);
        has_16 = has_16 || cell_int(&f, modes, r, 3) == 16;
    }
    ASSERT_TRUE(has_16);
    fixture_end(&f);
}

TEST(engine_tt, a_host_screen_mode_sizes_the_render_context)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);

    ASSERT_EQ(ENG_SCREEN_MODE_COUNT, nmo_engine_screen_mode_count());
    int32_t width = 0, height = 0, bpp = 0;
    ASSERT_TRUE(nmo_engine_screen_mode_info(2, &width, &height, &bpp));
    ASSERT_EQ(800, width);
    ASSERT_EQ(600, height);
    ASSERT_FALSE(nmo_engine_screen_mode_info(ENG_SCREEN_MODE_COUNT, NULL, NULL, NULL));
    ASSERT_EQ(0, nmo_engine_screen_mode(f.engine));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_engine_set_screen_mode(f.engine, -1));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_engine_set_screen_mode(f.engine, ENG_SCREEN_MODE_COUNT));
    ASSERT_EQ(NMO_OK, nmo_engine_set_screen_mode(f.engine, 2));
    ASSERT_EQ(2, nmo_engine_screen_mode(f.engine));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_EQ(800, frame.viewport[2]);
    ASSERT_EQ(600, frame.viewport[3]);
    fixture_end(&f);
}

TEST(engine_tt, timer_and_strings)
{
    FILE *text = fopen(NMO_TEST_SCRATCH_FILE("text.txt"), "wb");
    ASSERT_NOT_NULL(text);
    fputs("one\r\ntwo", text);
    fclose(text);
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t timer = fixture_block(&f, GUID_TT_TIMER, "Timer");
    nmo_object_id_t split = fixture_block(&f, GUID_SPLIT_STRING, "Split");
    nmo_object_id_t load = fixture_block(&f, GUID_LOAD_STRING, "Load");
    ASSERT_TRUE(timer != 0 && split != 0 && load != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, timer, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, split, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, split, 0), BLOCK_IN(&f, load, 0), 0);
    input_text(&f, BLOCK_PIN(&f, split, 0), "a,b,,c");
    input_text(&f, BLOCK_PIN(&f, split, 1), ",");
    input_text(&f, BLOCK_PIN(&f, load, 0), "text.txt");
    nmo_object_id_t parts[3];
    for (int i = 0; i < 3; i++) {
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, split, NMO_SCRIPT_EDIT_PARAM_OUT,
                                                        CKPGUID_STRING, "Part", &parts[i]));
    }
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 3; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    }
    /* The time manager's time with this frame's, each frame */
    float elapsed = 0.0f;
    read_value(&f, BLOCK_POUT(&f, timer, 0), &elapsed, sizeof(elapsed));
    ASSERT_FLOAT_EQ(60.0f, elapsed, 0.001f);
    /* Empty parts are skipped */
    int32_t found = 0;
    read_value(&f, BLOCK_POUT(&f, split, 0), &found, sizeof(found));
    ASSERT_EQ(3, found);
    const char *expected[3] = {"a", "b", "c"};
    for (int i = 0; i < 3; i++) {
        const void *data = NULL;
        ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, parts[i], &data, NULL, NULL));
        ASSERT_STR_EQ(expected[i], (const char *)data);
    }
    /* Read as Windows reads a text file */
    const void *loaded = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, BLOCK_POUT(&f, load, 0), &loaded, NULL, NULL));
    ASSERT_STR_EQ("one\ntwo", (const char *)loaded);
    fixture_end(&f);
}

typedef struct timer_observation {
    nmo_object_id_t timer;
    int result;
} timer_observation_t;

static void record_timer_result(const nmo_engine_event_t *event, void *user_data)
{
    timer_observation_t *observation = user_data;
    if (event->kind == NMO_ENGINE_EVENT_EXECUTE && event->behavior_id == observation->timer) {
        observation->result = event->result;
    }
}

TEST(engine_tt, inactive_time_manager_preserves_timer_and_get_time_writes_zero)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t timer = fixture_block(&f, GUID_TT_TIMER, "Timer");
    nmo_object_id_t read = fixture_block(&f, GUID_TT_GET_TIME, "Get Time");
    nmo_object_id_t timer_exit = fixture_block(&f, GUID_NOP, "Timer Exit");
    nmo_object_id_t read_exit = fixture_block(&f, GUID_NOP, "Get Time Exit");
    nmo_object_id_t elapsed = BLOCK_POUT(&f, timer, 0), time = BLOCK_POUT(&f, read, 0);
    nmo_object_id_t inputs[4];
    for (size_t i = 0; i < 4; i++) {
        inputs[i] = BLOCK_IN(&f, timer, i);
        fixture_link(&f, f.script_in, inputs[i], 0);
        fixture_link(&f, BLOCK_OUT(&f, timer, i), BLOCK_IN(&f, timer_exit, 0), 0);
    }
    nmo_object_id_t read_input = BLOCK_IN(&f, read, 0);
    fixture_link(&f, f.script_in, read_input, 0);
    fixture_link(&f, BLOCK_OUT(&f, read, 0), BLOCK_IN(&f, read_exit, 0), 0);
    fixture_commit(&f, NULL);
    const eng_manager_desc_t *manager = NULL;
    for (size_t i = 0; i < f.engine->managers.count; i++) {
        const eng_manager_desc_t *desc = NMO_ARRAY_DATA(eng_manager_t, &f.engine->managers)[i].desc;
        if (nmo_guid_equals(desc->guid, NMO_GUID(0x60632e28, 0x7d3b3c7d))) manager = desc;
    }
    ASSERT_NOT_NULL(manager);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_block_t timer_block = {f.engine, eng_map_get(&f.engine->node_map, timer)};
    nmo_engine_block_fn timer_fn = NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[timer_block.node].fn;
    f.engine->delta = 31.0f;
    ASSERT_EQ(NMO_ENGINE_BR_ACTIVATENEXTFRAME, timer_fn(&timer_block));
    nmo_engine_block_activate_input(&timer_block, 1, true);
    ASSERT_EQ(NMO_ENGINE_BR_ACTIVATENEXTFRAME, timer_fn(&timer_block));
    nmo_engine_block_activate_output(&timer_block, 1, false);

    float observed = 0.0f;
    ASSERT_TRUE(nmo_bb_terratools_elapsed_ms(f.engine, &observed));
    ASSERT_FLOAT_EQ(31.0f, observed, 0.0f);
    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, manager, false));
    ASSERT_FALSE(nmo_bb_terratools_elapsed_ms(f.engine, &observed));
    ASSERT_FLOAT_EQ(31.0f, observed, 0.0f);
    const float sentinel = 73.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, elapsed, &sentinel, sizeof(sentinel)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, time, &sentinel, sizeof(sentinel)));
    timer_observation_t observation = {.timer = timer, .result = NMO_ENGINE_BR_OK};
    nmo_engine_set_trace(f.engine, record_timer_result, &observation);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(NMO_ENGINE_BR_OWNERERROR, observation.result);
    for (size_t i = 0; i < 4; i++) ASSERT_TRUE(nmo_engine_io_is_active(f.engine, inputs[i]));
    ASSERT_EQ(0u, runs(&f, timer_exit));
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, read_input));
    ASSERT_EQ(1u, runs(&f, read_exit));
    float value;
    read_value(&f, elapsed, &value, sizeof(value));
    ASSERT_FLOAT_EQ(sentinel, value, 0.0f);
    read_value(&f, time, &value, sizeof(value));
    ASSERT_FLOAT_EQ(0.0f, value, 0.0f);

    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, manager, true));
    for (int i = 0; i < 4; i++) nmo_engine_block_activate_input(&timer_block, i, false);
    ASSERT_EQ(NMO_ENGINE_BR_ACTIVATENEXTFRAME, timer_fn(&timer_block));
    nmo_engine_block_t reader = {f.engine, eng_map_get(&f.engine->node_map, read)};
    ASSERT_EQ(NMO_ENGINE_BR_OK, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[reader.node].fn(&reader));
    read_value(&f, time, &value, sizeof(value));
    ASSERT_FLOAT_EQ(31.0f, value, 0.0f);
    fixture_end(&f);
}

typedef struct clock_recorder {
    char *events;
    size_t *count;
    char label;
    unsigned initializations;
    tt_clock_t clock;
} clock_recorder_t;

static tt_clock_t *recorded_clock(void *state)
{
    clock_recorder_t *recorder = state;
    return &recorder->clock;
}

static void record_clock_hook(nmo_engine_t *engine, void *state, bool init)
{
    clock_recorder_t *recorder = state;
    if (recorder->events == NULL || *recorder->count >= 4) return;
    void *current;
    eng_active_manager_interface(engine, TT_TIME_MANAGER_GUID, &current);
    recorder->events[(*recorder->count)++] =
        current == state ? recorder->label + (init ? 0 : 'a' - 'A') : '?';
}

static void clock_init(nmo_engine_t *engine, void *state)
{
    clock_recorder_t *recorder = state;
    recorder->initializations++;
    record_clock_hook(engine, state, true);
}
static void clock_end(nmo_engine_t *engine, void *state) { record_clock_hook(engine, state, false); }

TEST(engine_tt, replaced_time_manager_preserves_each_clock_and_routes_timer_outputs)
{
    static const tt_time_service_t service = {
        .base = {TT_TIME_MANAGER_GUID_INIT}, .clock = recorded_clock,
    };
    static const eng_manager_desc_t descriptions[] = {
        {.name = "Test Clock A", .guid = TT_TIME_MANAGER_GUID_INIT, .state_size = sizeof(clock_recorder_t),
         .init = clock_init, .end = clock_end, .service = &service.base},
        {.name = "Test Clock B", .guid = TT_TIME_MANAGER_GUID_INIT, .state_size = sizeof(clock_recorder_t),
         .init = clock_init, .end = clock_end, .service = &service.base},
    };
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t timer = fixture_block(&f, GUID_TT_TIMER, "Timer");
    nmo_object_id_t read = fixture_block(&f, GUID_TT_GET_TIME, "Get Time");
    nmo_object_id_t elapsed = BLOCK_POUT(&f, timer, 0), time = BLOCK_POUT(&f, read, 0);
    nmo_object_id_t pause = BLOCK_IN(&f, timer, 1), paused = BLOCK_OUT(&f, timer, 1);
    nmo_object_id_t read_in = BLOCK_IN(&f, read, 0), read_out = BLOCK_OUT(&f, read, 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    void *state;
    ASSERT_EQ(NMO_ERR_ALREADY_EXISTS, eng_add_manager(f.engine, &descriptions[0], &state));
    clock_recorder_t *a = state;
    ASSERT_EQ(0u, a->initializations);
    a->clock = (tt_clock_t){.elapsed = 31.0f, .running = false};
    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, &descriptions[0], true));
    char events[5] = "";
    size_t count = 0;
    a->events = events;
    a->count = &count;
    a->label = 'A';
    ASSERT_EQ(NMO_ERR_ALREADY_EXISTS, eng_add_manager(f.engine, &descriptions[1], &state));
    clock_recorder_t *b = state;
    ASSERT_EQ(0u, b->initializations);
    *b = (clock_recorder_t){.events = events, .count = &count, .label = 'B', .clock = {70.0f, true}};

    nmo_engine_block_t timer_block = {f.engine, eng_map_get(&f.engine->node_map, timer)};
    nmo_engine_block_t read_block = {f.engine, eng_map_get(&f.engine->node_map, read)};
    nmo_engine_block_fn timer_fn = NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[timer_block.node].fn;
    nmo_engine_block_fn read_fn = NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[read_block.node].fn;
    const float times[] = {31.0f, 70.0f, 31.0f};
    const char *expected_events[] = {"", "aB", "aBbA"};
    f.engine->delta = 5.0f;
    for (size_t phase = 0; phase < 3; phase++) {
        if (phase != 0) {
            ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, &descriptions[2 - phase], true));
        }
        ASSERT_STR_EQ(expected_events[phase], events);
        nmo_engine_block_activate_input(&read_block, 0, true);
        nmo_engine_block_activate_output(&read_block, 0, false);
        ASSERT_EQ(NMO_ENGINE_BR_OK, read_fn(&read_block));
        ASSERT_FALSE(nmo_engine_io_is_active(f.engine, read_in));
        ASSERT_TRUE(nmo_engine_io_is_active(f.engine, read_out));
        float value;
        read_value(&f, time, &value, sizeof(value));
        ASSERT_FLOAT_EQ(times[phase], value, 0.0f);

        ASSERT_EQ(NMO_ENGINE_BR_ACTIVATENEXTFRAME, timer_fn(&timer_block));
        if (phase == 1) {
            ASSERT_FLOAT_EQ(75.0f, b->clock.elapsed, 0.0f);
            nmo_engine_block_activate_input(&timer_block, 1, true);
            ASSERT_EQ(NMO_ENGINE_BR_ACTIVATENEXTFRAME, timer_fn(&timer_block));
            ASSERT_FALSE(nmo_engine_io_is_active(f.engine, pause));
            ASSERT_TRUE(nmo_engine_io_is_active(f.engine, paused));
            ASSERT_FALSE(b->clock.running);
        }
        read_value(&f, elapsed, &value, sizeof(value));
        ASSERT_FLOAT_EQ(times[phase] + 5.0f, value, 0.0f);
        // A paused timer's output pin may advance while its manager clock stays frozen.
        ASSERT_TRUE(nmo_bb_terratools_elapsed_ms(f.engine, &value));
        ASSERT_FLOAT_EQ(phase == 1 ? 75.0f : 31.0f, value, 0.0f);
        ASSERT_FLOAT_EQ(31.0f, a->clock.elapsed, 0.0f);
        ASSERT_FALSE(a->clock.running);
    }
    ASSERT_FLOAT_EQ(75.0f, b->clock.elapsed, 0.0f);
    fixture_end(&f);
}

TEST(engine_tt, linear_volume_maps_the_volume)
{
    engine_fixture_t f;
    fixture_begin(&f);
    /* 1 above 1, 0 at 0.01 or below, 0.02 * 50^x between */
    const float volumes[4] = {2.0f, 1.0f, 0.5f, 0.01f};
    const float linear[4] = {1.0f, 1.0f, 0.141421f, 0.0f};
    nmo_object_id_t blocks[4];
    for (int i = 0; i < 4; i++) {
        blocks[i] = fixture_block(&f, GUID_LINEAR_VOLUME, "Volume");
        ASSERT_TRUE(blocks[i] != 0);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, blocks[i], 0), 0);
        fixture_input_value(&f, BLOCK_PIN(&f, blocks[i], 0), &volumes[i], sizeof(volumes[i]));
    }
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    for (int i = 0; i < 4; i++) {
        float value = -1.0f;
        read_value(&f, BLOCK_POUT(&f, blocks[i], 0), &value, sizeof(value));
        ASSERT_FLOAT_EQ(linear[i], value, 0.0001f);
    }
    fixture_end(&f);
}

TEST(engine_tt, preload_textures_counts_each_texture_once)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    ASSERT_TRUE(fixture_create(&f, NMO_CID_TEXTURE, "One") != 0);
    ASSERT_TRUE(fixture_create(&f, NMO_CID_TEXTURE, "Two") != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t first = fixture_block(&f, GUID_PRELOAD_TEXTURES, "First");
    nmo_object_id_t again = fixture_block(&f, GUID_PRELOAD_TEXTURES, "Again");
    ASSERT_TRUE(first != 0 && again != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, first, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, first, 0), BLOCK_IN(&f, again, 0), 0);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    int32_t moved = -1;
    read_value(&f, BLOCK_POUT(&f, first, 0), &moved, sizeof(moved));
    ASSERT_EQ(2, moved);
    read_value(&f, BLOCK_POUT(&f, again, 0), &moved, sizeof(moved));
    ASSERT_EQ(0, moved); /* in video memory already */
    fixture_end(&f);
}

typedef struct player_handler {
    nmo_engine_t *engine;
    bool accepts;
    unsigned calls;
} player_handler_t;

static bool accept_player_mode(void *data, const nmo_engine_player_message_t *command)
{
    player_handler_t *handler = data;
    ++handler->calls;
    return handler->accepts && command->message == NMO_ENGINE_PLAYER_SCREEN_MODE_CHANGE &&
           command->param2 == 0 && nmo_engine_set_screen_mode(handler->engine, command->param) == NMO_OK;
}

TEST(engine_tt, convert_pixel_uses_the_screen_mode)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t change = fixture_block(&f, GUID_CHANGE_SCREEN_MODE, "Mode");
    nmo_object_id_t rejected = fixture_block(&f, GUID_NOP, "Rejected");
    nmo_object_id_t to_homogen = fixture_block(&f, GUID_CONVERT_PIXEL, "To Homogen");
    nmo_object_id_t to_pixel = fixture_block(&f, GUID_CONVERT_PIXEL, "To Pixel");
    ASSERT_TRUE(change != 0 && to_homogen != 0 && to_pixel != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, change, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, change, 0), BLOCK_IN(&f, to_homogen, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, change, 1), BLOCK_IN(&f, rejected, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, to_homogen, 0), BLOCK_IN(&f, to_pixel, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, change, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, change, 1), 2); /* 800 x 600 x 16 */
    const float pixels[2] = {400.0f, 150.0f}, homogen[2] = {0.5f, 0.3333f};
    fixture_input_value(&f, BLOCK_PIN(&f, to_homogen, 0), pixels, sizeof(pixels));
    fixture_input_value(&f, BLOCK_PIN(&f, to_pixel, 0), homogen, sizeof(homogen));
    fixture_commit(&f, NULL);
    const nmo_behavior_state_t *state = (const nmo_behavior_state_t *)fixture_state(&f, to_pixel);
    ASSERT_TRUE(state != NULL && state->local_parameters.count > 0);
    const int32_t pixel_to_homogen = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(
                          f.engine, nmo_behavior_ref_array_get_id(&state->local_parameters, 0),
                          &pixel_to_homogen, sizeof(pixel_to_homogen)));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    player_handler_t handler = {.engine = f.engine};
    nmo_engine_set_player_command_handler(f.engine, accept_player_mode, &handler);
    int32_t previous_mode = nmo_engine_screen_mode(f.engine);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, handler.calls);
    ASSERT_EQ(1u, runs(&f, rejected));
    ASSERT_EQ(previous_mode, nmo_engine_screen_mode(f.engine));
    ASSERT_EQ(0u, runs(&f, to_homogen));
    handler.accepts = true;
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2u, handler.calls);
    ASSERT_EQ(2, nmo_engine_screen_mode(f.engine));
    float x = -1.0f, y = -1.0f, v[2] = {-1.0f, -1.0f};
    read_value(&f, BLOCK_POUT(&f, to_homogen, 0), &x, sizeof(x));
    read_value(&f, BLOCK_POUT(&f, to_homogen, 1), &y, sizeof(y));
    read_value(&f, BLOCK_POUT(&f, to_homogen, 2), v, sizeof(v));
    ASSERT_FLOAT_EQ(0.5f, x, 0.0001f);
    ASSERT_FLOAT_EQ(0.25f, y, 0.0001f);
    ASSERT_FLOAT_EQ(0.5f, v[0], 0.0001f);
    ASSERT_FLOAT_EQ(0.25f, v[1], 0.0001f);
    /* Pixels truncated */
    read_value(&f, BLOCK_POUT(&f, to_pixel, 2), v, sizeof(v));
    ASSERT_FLOAT_EQ(400.0f, v[0], 0.0001f);
    ASSERT_FLOAT_EQ(199.0f, v[1], 0.0001f);
    fixture_end(&f);
}

TEST(engine_tt, planar_filter_stays_on_until_off)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t filter = fixture_block(&f, GUID_PLANAR_FILTER, "Filter");
    nmo_object_id_t on = fixture_block(&f, GUID_NOP, "On");
    nmo_object_id_t off = fixture_block(&f, GUID_NOP, "Off");
    ASSERT_TRUE(filter != 0 && on != 0 && off != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, filter, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, filter, 1), 3);
    fixture_link(&f, BLOCK_OUT(&f, filter, 0), BLOCK_IN(&f, on, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, filter, 1), BLOCK_IN(&f, off, 0), 0);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 2; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    }
    ASSERT_EQ(1u, runs(&f, on));
    ASSERT_EQ(0u, runs(&f, off));
    ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, filter));
    for (int frame = 0; frame < 4; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    }
    ASSERT_EQ(1u, runs(&f, on));
    ASSERT_EQ(1u, runs(&f, off));
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, filter));
    fixture_end(&f);
}

/* The draws of the frame now; -1 when it cannot be made */
static int32_t frame_draws(engine_fixture_t *f)
{
    nmo_engine_frame_t frame;
    return nmo_engine_render_frame(f->engine, &frame) == NMO_OK ? frame.draw_count : -1;
}

/* CKScene::ActivateScript and ActivateBeObject call the script's blocks back at once */
TEST(engine_tt, planar_filter_leaves_with_its_script_and_comes_back)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t filter = fixture_block(&f, GUID_PLANAR_FILTER, "Filter");
    ASSERT_TRUE(filter != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, filter, 0), 0);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    int32_t before = frame_draws(&f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    int32_t drawn = frame_draws(&f);
    ASSERT_EQ(before + 1, drawn);

    /* Not after the next frame: the deactivation takes it out now */
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, false, false));
    ASSERT_EQ(before, frame_draws(&f));
    ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, filter));
    ASSERT_FALSE(nmo_engine_parent_script_is_active(f.engine, filter));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, false));
    ASSERT_EQ(drawn, frame_draws(&f));
    ASSERT_TRUE(nmo_engine_parent_script_is_active(f.engine, filter));

    /* The owner's deactivation tells its scripts too, its activation brings the filter back */
    ASSERT_EQ(NMO_OK, nmo_engine_activate_object(f.engine, f.owner_id, false));
    ASSERT_EQ(before, frame_draws(&f));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_object(f.engine, f.owner_id, true));
    ASSERT_EQ(drawn, frame_draws(&f));
    fixture_end(&f);
}

TEST(engine_tt, counter_wraps_around_its_range)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t counter = fixture_block(&f, GUID_TT_COUNTER, "Counter");
    ASSERT_TRUE(counter != 0);
    /* Frame 0: initialized and counted down at once; frames 1 and 2: counted up */
    fixture_link(&f, f.script_in, BLOCK_IN(&f, counter, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, counter, 2), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, counter, 1), 1);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, counter, 1), 2);
    fixture_input_int(&f, BLOCK_PIN(&f, counter, 0), 5); /* outside [0, 3]: Min */
    fixture_input_int(&f, BLOCK_PIN(&f, counter, 1), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, counter, 2), 3);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    const int32_t expected[3] = {3, 0, 1}; /* 0 - 1 wraps to Max, Max + 1 to Min */
    for (int frame = 0; frame < 3; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        int32_t count = -1;
        read_value(&f, BLOCK_POUT(&f, counter, 0), &count, sizeof(count));
        ASSERT_EQ(expected[frame], count);
    }
    fixture_end(&f);
}

TEST(engine_tt, logic_blocks_convert_map_and_find)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t named = fixture_create(&f, NMO_CID_3DENTITY, "Cube Floor");
    ASSERT_TRUE(named != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t box = started_block(&f, GUID_CONVERT_BOX, "Box");
    nmo_object_id_t angle = started_block(&f, GUID_GET_FULL_ANGLE, "Angle");
    nmo_object_id_t time = started_block(&f, GUID_CONVERT_TIME_TO_STRING, "Time");
    nmo_object_id_t find = started_block(&f, GUID_FIND_SUBSTRING, "Find");
    nmo_object_id_t mapper = started_block(&f, GUID_PARAMETER_MAPPER, "Mapper");
    nmo_object_id_t mapped = fixture_block(&f, GUID_NOP, "Out0"), found = fixture_block(&f, GUID_NOP, "Found");
    ASSERT_TRUE(box && angle && time && find && mapper && mapped && found);
    const float min[3] = {1, 2, 3}, max[3] = {4, 5, 6}, a[2] = {1, 0}, c[2] = {0, 1}, ms = 75430.0f;
    fixture_input_value(&f, BLOCK_PIN(&f, box, 0), min, sizeof(min));
    fixture_input_value(&f, BLOCK_PIN(&f, box, 1), max, sizeof(max));
    fixture_input_value(&f, BLOCK_PIN(&f, angle, 0), a, sizeof(a));
    fixture_input_value(&f, BLOCK_PIN(&f, angle, 1), c, sizeof(c));
    fixture_input_value(&f, BLOCK_PIN(&f, time, 0), &ms, sizeof(ms));
    fixture_input_int(&f, BLOCK_PIN(&f, find, 0), (int32_t)named);
    input_text(&f, BLOCK_PIN(&f, find, 1), "Floor");
    fixture_link(&f, BLOCK_OUT(&f, find, 1), BLOCK_IN(&f, found, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, mapper, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, mapper, 1), BLOCK_IN(&f, mapped, 0), 0);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    float bbox[6];
    read_value(&f, BLOCK_POUT(&f, box, 0), bbox, sizeof(bbox));
    ASSERT_FLOAT_EQ(4.0f, bbox[0], 0.0f); /* Max first, as a VxBbox */
    ASSERT_FLOAT_EQ(1.0f, bbox[3], 0.0f);
    float degrees = 0.0f;
    read_value(&f, BLOCK_POUT(&f, angle, 1), &degrees, sizeof(degrees));
    ASSERT_FLOAT_EQ(270.0f, degrees, 0.001f); /* a quarter turn the other way round */
    const void *text = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, BLOCK_POUT(&f, time, 0), &text, NULL, NULL));
    ASSERT_STR_EQ("01:15:43", (const char *)text);
    int32_t rank = 0;
    read_value(&f, BLOCK_POUT(&f, find, 0), &rank, sizeof(rank));
    ASSERT_EQ(1, rank);
    ASSERT_EQ(1u, runs(&f, found));
    ASSERT_EQ(1u, runs(&f, mapped)); /* 0 is the first output after None */
    fixture_end(&f);
}

TEST(engine_tt, chrono_counts_and_children_iterate)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t parent = fixture_create(&f, NMO_CID_3DENTITY, "Parent");
    nmo_object_id_t kids[2] = {fixture_create(&f, NMO_CID_3DENTITY, "Kid A"), fixture_create(&f, NMO_CID_3DENTITY, "Kid B")};
    ASSERT_TRUE(parent && kids[0] && kids[1]);
    for (int i = 0; i < 2; i++) {
        ((nmo_3dentity_state_t *)fixture_state(&f, kids[i]))->parent = nmo_ref_from_id(parent);
    }
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t chrono = started_block(&f, GUID_CHRONO, "Chrono");
    nmo_object_id_t iterator = started_block(&f, GUID_CHILDREN_ITERATOR, "Children");
    nmo_object_id_t each = fixture_block(&f, GUID_NOP, "Each"), done = fixture_block(&f, GUID_NOP, "Done");
    ASSERT_TRUE(chrono && iterator && each && done);
    fixture_input_int(&f, fixture_target(&f, iterator), (int32_t)parent);
    fixture_link(&f, BLOCK_OUT(&f, iterator, 1), BLOCK_IN(&f, each, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, each, 0), BLOCK_IN(&f, iterator, 1), 0);
    fixture_link(&f, BLOCK_OUT(&f, iterator, 0), BLOCK_IN(&f, done, 0), 0);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 3; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    }
    float elapsed = 0.0f;
    read_value(&f, BLOCK_POUT(&f, chrono, 0), &elapsed, sizeof(elapsed));
    ASSERT_FLOAT_EQ(60.0f, elapsed, 0.001f); /* counted from On's frame */
    ASSERT_EQ(2u, runs(&f, each));
    ASSERT_EQ(1u, runs(&f, done));
    int32_t count = 0;
    nmo_object_id_t last = 0;
    read_value(&f, BLOCK_POUT(&f, iterator, 0), &count, sizeof(count));
    read_value(&f, BLOCK_POUT(&f, iterator, 1), &last, sizeof(last));
    ASSERT_EQ(2, count);
    ASSERT_EQ(kids[1], last);
    fixture_end(&f);
}

TEST(engine_tt, chrono_accumulates_raw_frames_and_timer_uses_behavior_time)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t chrono = started_block(&f, GUID_CHRONO, "Chrono");
    nmo_object_id_t timer = started_block(&f, GUID_TT_TIMER, "Timer");
    nmo_object_id_t chrono_elapsed = BLOCK_POUT(&f, chrono, 0);
    nmo_object_id_t timer_elapsed = BLOCK_POUT(&f, timer, 0);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    f.engine->time_settings.time_scale = 0.5f;
    f.engine->time_settings.min_delta = 2.0f;
    f.engine->time_settings.max_delta = 200.0f;
    float elapsed = 0.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_step_elapsed(f.engine, 312.5f));
    read_value(&f, chrono_elapsed, &elapsed, sizeof(elapsed));
    ASSERT_FLOAT_EQ(312.5f, elapsed, 0.0f);
    read_value(&f, timer_elapsed, &elapsed, sizeof(elapsed));
    ASSERT_FLOAT_EQ(100.0f, elapsed, 0.0f);
    ASSERT_EQ(NMO_OK, nmo_engine_step_elapsed(f.engine, 0.25f));
    read_value(&f, chrono_elapsed, &elapsed, sizeof(elapsed));
    ASSERT_FLOAT_EQ(312.75f, elapsed, 0.0f);
    read_value(&f, timer_elapsed, &elapsed, sizeof(elapsed));
    ASSERT_FLOAT_EQ(101.0f, elapsed, 0.0f);

    const float boundary = 16777216.0f; /* The next representable FLOAT is 2 ms away. */
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, chrono_elapsed, &boundary, sizeof(boundary)));
    ASSERT_EQ(NMO_OK, nmo_engine_step_elapsed(f.engine, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step_elapsed(f.engine, 1.0f));
    read_value(&f, chrono_elapsed, &elapsed, sizeof(elapsed));
    ASSERT_FLOAT_EQ(boundary, elapsed, 0.0f);
    ASSERT_EQ(NMO_OK, nmo_engine_step_elapsed(f.engine, 2.0f));
    read_value(&f, chrono_elapsed, &elapsed, sizeof(elapsed));
    ASSERT_FLOAT_EQ(16777218.0f, elapsed, 0.0f);
    fixture_end(&f);
}

TEST(engine_tt, write_back_writes_into_the_source_read)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t write = started_block(&f, GUID_WRITE_BACK, "Write");
    ASSERT_TRUE(write != 0);
    fixture_input_int(&f, BLOCK_PIN(&f, write, 0), 1);
    fixture_input_int(&f, BLOCK_PIN(&f, write, 1), 7);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    int32_t value = 0;
    read_value(&f, BLOCK_PIN(&f, write, 0), &value, sizeof(value));
    ASSERT_EQ(7, value);
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_tt, system_values_come_from_the_host);
    REGISTER_TEST(engine_tt, debug_mode_and_exit_to_system);
    REGISTER_TEST(engine_tt, statistics_reports_the_last_frame);
    REGISTER_TEST(engine_tt, read_registry_reads_what_the_host_set);
    REGISTER_TEST(engine_tt, registry_array_reads_continue_past_misses_without_an_ok_pulse);
    REGISTER_TEST(engine_tt, drivers_and_screen_modes_fill_their_arrays);
    REGISTER_TEST(engine_tt, a_host_screen_mode_sizes_the_render_context);
    REGISTER_TEST(engine_tt, timer_and_strings);
    REGISTER_TEST(engine_tt, inactive_time_manager_preserves_timer_and_get_time_writes_zero);
    REGISTER_TEST(engine_tt, replaced_time_manager_preserves_each_clock_and_routes_timer_outputs);
    REGISTER_TEST(engine_tt, linear_volume_maps_the_volume);
    REGISTER_TEST(engine_tt, preload_textures_counts_each_texture_once);
    REGISTER_TEST(engine_tt, convert_pixel_uses_the_screen_mode);
    REGISTER_TEST(engine_tt, planar_filter_stays_on_until_off);
    REGISTER_TEST(engine_tt, planar_filter_leaves_with_its_script_and_comes_back);
    REGISTER_TEST(engine_tt, counter_wraps_around_its_range);
    REGISTER_TEST(engine_tt, logic_blocks_convert_map_and_find);
    REGISTER_TEST(engine_tt, chrono_counts_and_children_iterate);
    REGISTER_TEST(engine_tt, chrono_accumulates_raw_frames_and_timer_uses_behavior_time);
    REGISTER_TEST(engine_tt, write_back_writes_into_the_source_read);
TEST_MAIN_END()

#include "engine_tt_fixture.h"

#define GUID_COPY_FILE NMO_GUID(0x22e510f9, 0x070f528a)
#define GUID_CREATE_DIRECTORY NMO_GUID(0x03442842, 0x01df7a5f)
#define GUID_EXIST_FILE NMO_GUID(0x53ba46bc, 0x31782f60)
#define GUID_DELETE_FILE NMO_GUID(0x562f6aab, 0x07ea0f0b)
#define GUID_LIST_DIR NMO_GUID(0x496f429e, 0x7d602e9d)
#define GUID_FILE_NAME_FROM_PATH NMO_GUID(0x68e631f7, 0x13f914fe)
#define GUID_GET_GAME_SCORE NMO_GUID(0x34951557, 0x4d180895)
#define GUID_SET_GAME_SCORE NMO_GUID(0x2a5a3d0b, 0x04e6466c)
#define GUID_CREATE_GAME_INFO NMO_GUID(0x0a8b6c27, 0x402b43b4)
#define GUID_EXISTS_GAME_INFO NMO_GUID(0x56173aa5, 0x73ff1a7f)
#define GUID_DELETE_GAME_INFO NMO_GUID(0x29f17890, 0x2e0117a2)
#define GUID_SET_LEVEL_DATA NMO_GUID(0x02030ea1, 0x30182971)
#define GUID_SET_LEVEL_ID NMO_GUID(0x20b86a4c, 0x3c62472a)
#define GUID_GET_LEVEL_DATA NMO_GUID(0x6bca40f9, 0x42641a24)
#define GUID_GET_LEVEL_ID NMO_GUID(0x649011fe, 0x437d5918)
#define GUID_SET_GAME_NAME NMO_GUID(0x30641426, 0x12403bb9)
#define GUID_GET_GAME_NAME NMO_GUID(0x39b21b0c, 0x5db65810)
#define GUID_SET_INT_REGISTRY NMO_GUID(0x175c07d1, 0x1d235544)
#define GUID_SET_FLOAT_REGISTRY NMO_GUID(0x0060522f, 0x041d4c1f)
#define GUID_GET_INT_REGISTRY NMO_GUID(0x50c02b30, 0x2e5a2eda)
#define GUID_GET_FLOAT_REGISTRY NMO_GUID(0x00fe6fe4, 0x12a66150)
#define GUID_WRITE_REGISTRY NMO_GUID(0x7aa8084e, 0x1ee229b7)
#define GUID_INSTALL_ARRAY NMO_GUID(0x41f47ec4, 0x69470bbd)
#define GUID_UNINSTALL_ARRAY NMO_GUID(0x77dd56cf, 0x63dc30b4)
#define GUID_READ_ARRAY NMO_GUID(0x5c825017, 0x6d367973)
#define GUID_WRITE_ARRAY NMO_GUID(0x07414af4, 0x505e52ee)
#define GUID_LOAD_CMO NMO_GUID(0x63dd09a7, 0x567f7218)
#define GUID_RESTART_CMO NMO_GUID(0x0b585f6f, 0x46253c21)
#define GUID_LIMIT_FRAMERATE NMO_GUID(0x12a40e8f, 0x6f2d0613)
#define GUID_SET_ROOKIE NMO_GUID(0x77de64df, 0x694f141f)
#define GUID_IS_ROOKIE NMO_GUID(0x6dc06abb, 0x44451de5)
#define GUID_WINDOW_ACTIVATE NMO_GUID(0x70936783, 0x7fee4a3b)
#define GUID_PLAYER_ACTIVE NMO_GUID(0x0694658d, 0x7ffd236f)

/* A host file system that records what it is asked */
typedef struct fake_files {
    int copies;
    bool last_overwrite;
    char last_copy[64];
    int removes;
} fake_files_t;

static bool fake_exists(void *user_data, const char *name)
{
    (void)user_data;
    return strcmp(name, "Data\\here.txt") == 0;
}

static bool fake_copy(void *user_data, const char *source, const char *destination, bool overwrite)
{
    fake_files_t *files = (fake_files_t *)user_data;
    files->copies++;
    files->last_overwrite = overwrite;
    size_t length = strlen(source);
    if (length < sizeof(files->last_copy)) {
        memcpy(files->last_copy, source, length + 1u);
    }
    return strcmp(destination, "Save\\copy.txt") == 0;
}

static bool fake_remove(void *user_data, const char *name)
{
    (void)name;
    ((fake_files_t *)user_data)->removes++;
    return false; /* in use */
}

static bool fake_list(void *user_data, const char *pattern, void (*found)(void *, const char *), void *context)
{
    (void)user_data;
    if (strcmp(pattern, "Lv\\*.nmo") != 0) {
        return false;
    }
    const char *names[4] = {".", "..", "Level_01.nmo", "Level_02.nmo"};
    for (int i = 0; i < 4; i++) {
        found(context, names[i]);
    }
    return true;
}

TEST(engine_tt, file_blocks_go_through_the_host_file_system)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t levels = fixture_create(&f, NMO_CID_DATAARRAY, "Levels");
    ASSERT_TRUE(levels != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t copy = started_block(&f, GUID_COPY_FILE, "Copy");
    nmo_object_id_t remove = started_block(&f, GUID_DELETE_FILE, "Delete");
    nmo_object_id_t here = started_block(&f, GUID_EXIST_FILE, "Here");
    nmo_object_id_t gone = started_block(&f, GUID_EXIST_FILE, "Gone");
    nmo_object_id_t name = started_block(&f, GUID_FILE_NAME_FROM_PATH, "Name");
    nmo_object_id_t slash = started_block(&f, GUID_FILE_NAME_FROM_PATH, "Slash");
    nmo_object_id_t list = started_block(&f, GUID_LIST_DIR, "List");
    nmo_object_id_t make = started_block(&f, GUID_CREATE_DIRECTORY, "Make");
    ASSERT_TRUE(copy && remove && here && gone && name && slash && list && make);
    input_text(&f, BLOCK_PIN(&f, copy, 0), "Data\\here.txt");
    input_text(&f, BLOCK_PIN(&f, copy, 1), "Save\\copy.txt");
    fixture_input_int(&f, BLOCK_PIN(&f, copy, 2), 0);
    input_text(&f, BLOCK_PIN(&f, remove, 0), "Data\\here.txt");
    input_text(&f, BLOCK_PIN(&f, here, 0), "Data\\here.txt");
    input_text(&f, BLOCK_PIN(&f, gone, 0), "Data\\gone.txt");
    input_text(&f, BLOCK_PIN(&f, name, 0), "C:\\B\\base.cmo");
    input_text(&f, BLOCK_PIN(&f, slash, 0), "3D/PH/Box.nmo");
    input_text(&f, BLOCK_PIN(&f, list, 0), "Lv\\*.nmo");
    fixture_input_int(&f, BLOCK_PIN(&f, list, 1), (int32_t)levels);
    input_text(&f, BLOCK_PIN(&f, make, 0), "Save");
    /* OK and Fail (Yes and No) of each */
    nmo_object_id_t outs[5][2];
    const nmo_object_id_t blocks[5] = {copy, remove, here, gone, make};
    for (int i = 0; i < 5; i++) {
        watch_outputs(&f, blocks[i], outs[i]);
    }
    fixture_commit(&f, NULL);
    const int32_t use_slash = 1;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local_of(&f, slash, 0), &use_slash, sizeof(use_slash)));
    fake_files_t record;
    memset(&record, 0, sizeof(record));
    const nmo_engine_file_system_t files = {&record, fake_exists, fake_copy, fake_remove, NULL, NULL, NULL, fake_list};
    nmo_engine_set_file_system(f.engine, &files);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(f.engine, levels, -1, CKARRAYTYPE_STRING, NMO_GUID(0u, 0u)));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, record.copies);
    ASSERT_FALSE(record.last_overwrite); /* fails on an existing destination */
    ASSERT_STR_EQ("Data\\here.txt", record.last_copy);
    ASSERT_EQ(1u, runs(&f, outs[0][0]));
    ASSERT_EQ(1u, runs(&f, outs[1][1])); /* the host refused */
    ASSERT_EQ(1u, runs(&f, outs[2][0]));
    ASSERT_EQ(1u, runs(&f, outs[3][1]));
    ASSERT_EQ(1u, runs(&f, outs[4][1])); /* no directory operation from the host */
    const void *text = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, BLOCK_POUT(&f, name, 0), &text, NULL, NULL));
    ASSERT_STR_EQ("base.cmo", (const char *)text);
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, BLOCK_POUT(&f, slash, 0), &text, NULL, NULL));
    ASSERT_STR_EQ("Box.nmo", (const char *)text);
    ASSERT_EQ(2, nmo_engine_array_row_count(f.engine, levels)); /* without "." and ".." */
    nmo_engine_cell_t cell;
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, levels, 1, 0, &cell));
    ASSERT_STR_EQ("Level_02.nmo", cell.text);
    /* Their inputs stay set, but nothing runs them again */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, record.copies);
    ASSERT_EQ(2, nmo_engine_array_row_count(f.engine, levels));
    fixture_end(&f);
}

typedef struct file_system_change {
    nmo_engine_t *engine;
    nmo_object_id_t filename;
    unsigned reads;
} file_system_change_t;

static void clear_file_system_on_parameter_read(const nmo_engine_event_t *event, void *user_data)
{
    file_system_change_t *change = user_data;
    if (event->kind == NMO_ENGINE_EVENT_OPERATION && event->object_id == change->filename) {
        change->reads++;
        nmo_engine_set_file_system(change->engine, NULL);
    }
}

TEST(engine_tt, delete_file_selects_the_host_callback_before_reading_the_name)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t remove = started_block(&f, GUID_DELETE_FILE, "Delete");
    ASSERT_TRUE(remove != 0);
    nmo_object_id_t prefix = 0, suffix = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
        CKPGUID_STRING, "Prefix", &prefix));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
        CKPGUID_STRING, "Suffix", &suffix));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, prefix, "Data/"));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, suffix, "here.txt"));
    file_system_change_t change = {0};
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, NMO_OP_GUID_ADD,
        prefix, suffix, 0, &change.filename));
    const nmo_parameteroperation_state_t *operation = fixture_state(&f, change.filename);
    ASSERT_NOT_NULL(operation);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, nmo_parameteroperation_out_id(operation),
        BLOCK_PIN(&f, remove, 0)));
    fixture_commit(&f, NULL);

    fake_files_t record = {0};
    const nmo_engine_file_system_t files = {.user_data = &record, .remove_file = fake_remove};
    nmo_engine_set_file_system(f.engine, &files);
    change.engine = f.engine;
    nmo_engine_set_trace(f.engine, clear_file_system_on_parameter_read, &change);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, change.reads);
    ASSERT_EQ(1, record.removes);
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2u, runs(&f, remove));
    ASSERT_EQ(1u, change.reads);
    ASSERT_EQ(1, record.removes);
    fixture_end(&f);
}

/* A chain of blocks, each run from the one before's output `outs[i]` in the same frame */
static void chain(engine_fixture_t *f, const nmo_object_id_t *blocks, const int *outs, int count)
{
    fixture_link(f, f->script_in, BLOCK_IN(f, blocks[0], 0), 0);
    for (int i = 1; i < count; i++) {
        fixture_link(f, BLOCK_OUT(f, blocks[i - 1], outs[i - 1]), BLOCK_IN(f, blocks[i], 0), 0);
    }
}

TEST(engine_tt, game_info_blocks_keep_the_game_and_level_fields)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t early = fixture_block(&f, GUID_GET_GAME_SCORE, "Early");
    nmo_object_id_t create = fixture_block(&f, GUID_CREATE_GAME_INFO, "Create");
    nmo_object_id_t again = fixture_block(&f, GUID_CREATE_GAME_INFO, "Again");
    nmo_object_id_t exists = fixture_block(&f, GUID_EXISTS_GAME_INFO, "Exists");
    nmo_object_id_t set_level = fixture_block(&f, GUID_SET_LEVEL_DATA, "Set Level");
    nmo_object_id_t set_id = fixture_block(&f, GUID_SET_LEVEL_ID, "Set ID");
    nmo_object_id_t get_level = fixture_block(&f, GUID_GET_LEVEL_DATA, "Get Level");
    nmo_object_id_t get_id = fixture_block(&f, GUID_GET_LEVEL_ID, "Get ID");
    nmo_object_id_t set_name = fixture_block(&f, GUID_SET_GAME_NAME, "Set Name");
    nmo_object_id_t get_name = fixture_block(&f, GUID_GET_GAME_NAME, "Get Name");
    nmo_object_id_t wrong = fixture_block(&f, GUID_DELETE_GAME_INFO, "Wrong");
    nmo_object_id_t remove = fixture_block(&f, GUID_DELETE_GAME_INFO, "Delete");
    nmo_object_id_t gone = fixture_block(&f, GUID_EXISTS_GAME_INFO, "Gone");
    nmo_object_id_t done = fixture_block(&f, GUID_NOP, "Done");
    const nmo_object_id_t blocks[] = {early, create, again, exists, set_level, set_id, get_level,
                                      get_id, set_name, get_name, wrong, remove, gone, done};
    for (size_t i = 0; i < sizeof(blocks) / sizeof(blocks[0]); i++) {
        ASSERT_TRUE(blocks[i] != 0);
    }
    /* Exists: True; Wrong (another address): Not Found; Gone: False */
    const int outs[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1};
    chain(&f, blocks, outs, 14);
    input_text(&f, BLOCK_PIN(&f, create, 0), "Software\\Game\\");
    input_text(&f, BLOCK_PIN(&f, again, 0), "Other\\");
    fixture_input_int(&f, BLOCK_PIN(&f, exists, 0), 1);
    fixture_input_int(&f, BLOCK_PIN(&f, set_level, 0), 5);
    fixture_input_int(&f, BLOCK_PIN(&f, set_level, 1), 6);
    fixture_input_int(&f, BLOCK_PIN(&f, set_level, 2), 7);
    fixture_input_int(&f, BLOCK_PIN(&f, set_id, 0), 9);
    input_text(&f, BLOCK_PIN(&f, set_name, 0), "Ballance");
    fixture_input_int(&f, BLOCK_PIN(&f, wrong, 0), 2);
    fixture_input_int(&f, BLOCK_PIN(&f, remove, 0), 1);
    fixture_input_int(&f, BLOCK_PIN(&f, gone, 0), 1);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    char name_storage[16] = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, BLOCK_POUT(&f, get_name, 0),
                                                name_storage, sizeof(name_storage)));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, done));
    /* Without a game info the getter posts TT_MSG_NO_GAMEINFO with its number and goes on */
    ASSERT_EQ(1, nmo_engine_player_message_count(f.engine));
    nmo_engine_player_message_t message = {0};
    ASSERT_TRUE(nmo_engine_player_message(f.engine, 0, &message));
    ASSERT_EQ((int64_t)NMO_ENGINE_PLAYER_NO_GAMEINFO, (int64_t)message.message);
    ASSERT_EQ(4, message.param);
    /* The first address is 1; a second create leaves its output alone */
    int32_t address = -1;
    read_value(&f, BLOCK_POUT(&f, create, 0), &address, sizeof(address));
    ASSERT_EQ(1, address);
    address = -1;
    read_value(&f, BLOCK_POUT(&f, again, 0), &address, sizeof(address));
    ASSERT_EQ(0, address);
    /* Set Level ID writes the level bonus, as the DLL does; the level ID stays 0 */
    int32_t level[3] = {-1, -1, -1}, id = -1;
    for (int i = 0; i < 3; i++) {
        read_value(&f, BLOCK_POUT(&f, get_level, i), &level[i], sizeof(level[i]));
    }
    read_value(&f, BLOCK_POUT(&f, get_id, 0), &id, sizeof(id));
    ASSERT_EQ(5, level[0]);
    ASSERT_EQ(9, level[1]);
    ASSERT_EQ(7, level[2]);
    ASSERT_EQ(0, id);
    const void *name = NULL;
    size_t name_size = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, BLOCK_POUT(&f, get_name, 0), &name, &name_size, NULL));
    ASSERT_EQ(sizeof(name_storage), name_size);
    ASSERT_STR_EQ("Ballance", (const char *)name);
    /* Commands stay queued across frames until the host polls them. */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, nmo_engine_player_message_count(f.engine));
    ASSERT_TRUE(nmo_engine_poll_player_message(f.engine, &message));
    ASSERT_EQ(NMO_ENGINE_PLAYER_NO_GAMEINFO, message.message);
    ASSERT_EQ(0, nmo_engine_player_message_count(f.engine));
    fixture_end(&f);
}

TEST(engine_tt, player_commands_keep_the_oldest_thirty_one_until_polled)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t exit = fixture_block(&f, GUID_EXIT_TO_SYSTEM, "Exit");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, exit, 0), 0);
    fixture_commit(&f, NULL);
    for (int i = 0; i < 33; ++i) {
        nmo_engine_post_player_message(f.engine, NMO_ENGINE_PLAYER_LIMIT_FPS, i, 0, NULL);
    }
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
    ASSERT_EQ(31, nmo_engine_player_message_count(f.engine));
    ASSERT_FALSE(nmo_engine_exit_requested(f.engine));
    nmo_engine_player_message_t message;
    for (int i = 0; i < 31; ++i) {
        ASSERT_TRUE(nmo_engine_poll_player_message(f.engine, &message));
        ASSERT_EQ(NMO_ENGINE_PLAYER_LIMIT_FPS, message.message);
        ASSERT_EQ(i, message.param);
    }
    ASSERT_FALSE(nmo_engine_poll_player_message(f.engine, &message));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
    ASSERT_TRUE(nmo_engine_exit_requested(f.engine));
    ASSERT_TRUE(nmo_engine_poll_player_message(f.engine, &message));
    ASSERT_EQ(NMO_ENGINE_PLAYER_EXIT_TO_SYSTEM, message.message);
    fixture_end(&f);
}

TEST(engine_tt, registry_blocks_write_and_read_the_game_key)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t table = fixture_create(&f, NMO_CID_DATAARRAY, "Table");
    ASSERT_TRUE(table != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t no_info = fixture_block(&f, GUID_SET_INT_REGISTRY, "No Info");
    nmo_object_id_t get_without_info = fixture_block(&f, GUID_GET_FLOAT_REGISTRY, "Get Without Info");
    nmo_object_id_t create = fixture_block(&f, GUID_CREATE_GAME_INFO, "Create");
    nmo_object_id_t set_int = fixture_block(&f, GUID_SET_INT_REGISTRY, "Set Int");
    nmo_object_id_t set_float = fixture_block(&f, GUID_SET_FLOAT_REGISTRY, "Set Float");
    nmo_object_id_t get_int = fixture_block(&f, GUID_GET_INT_REGISTRY, "Get Int");
    nmo_object_id_t no_value = fixture_block(&f, GUID_GET_INT_REGISTRY, "No Value");
    nmo_object_id_t no_key = fixture_block(&f, GUID_GET_INT_REGISTRY, "No Key");
    nmo_object_id_t get_float = fixture_block(&f, GUID_GET_FLOAT_REGISTRY, "Get Float");
    nmo_object_id_t write = fixture_block(&f, GUID_WRITE_REGISTRY, "Write");
    nmo_object_id_t write_array = fixture_block(&f, GUID_WRITE_REGISTRY, "Write Array");
    nmo_object_id_t done = fixture_block(&f, GUID_NOP, "Done");
    const nmo_object_id_t blocks[] = {no_info, get_without_info, create, set_int, set_float, get_int, no_value,
                                      no_key, get_float, write, write_array, done};
    for (size_t i = 0; i < sizeof(blocks) / sizeof(blocks[0]); i++) {
        ASSERT_TRUE(blocks[i] != 0);
    }
    /* No Info: FAILED; the missing value and key: FAILED */
    const int outs[] = {1, 1, 0, 0, 0, 0, 1, 1, 0, 0, 0};
    chain(&f, blocks, outs, sizeof(blocks) / sizeof(*blocks));
    input_text(&f, BLOCK_PIN(&f, create, 0), "Software\\Game\\");
    fixture_input_int(&f, BLOCK_PIN(&f, set_int, 0), 42);
    input_text(&f, BLOCK_PIN(&f, set_int, 1), "Keys");
    input_text(&f, BLOCK_PIN(&f, set_int, 2), "Up");
    const float quarter = 0.25f;
    fixture_input_value(&f, BLOCK_PIN(&f, set_float, 0), &quarter, sizeof(quarter));
    input_text(&f, BLOCK_PIN(&f, set_float, 1), "Keys");
    input_text(&f, BLOCK_PIN(&f, set_float, 2), "Speed");
    input_text(&f, BLOCK_PIN(&f, get_int, 0), "keys\\");
    input_text(&f, BLOCK_PIN(&f, get_int, 1), "UP");
    input_text(&f, BLOCK_PIN(&f, no_value, 0), "Keys");
    input_text(&f, BLOCK_PIN(&f, no_value, 1), "Down");
    input_text(&f, BLOCK_PIN(&f, no_key, 0), "Mouse");
    input_text(&f, BLOCK_PIN(&f, no_key, 1), "Up");
    input_text(&f, BLOCK_PIN(&f, get_float, 0), "Keys");
    input_text(&f, BLOCK_PIN(&f, get_float, 1), "Speed");
    input_text(&f, BLOCK_PIN(&f, write, 0), "Software\\W");
    input_text(&f, BLOCK_PIN(&f, write, 1), "Lives");
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, BLOCK_PIN(&f, write, 3), CKPGUID_BOOL));
    fixture_input_int(&f, BLOCK_PIN(&f, write, 3), 0x100);
    input_text(&f, BLOCK_PIN(&f, write_array, 0), "Software\\W");
    fixture_input_int(&f, BLOCK_PIN(&f, write_array, 2), (int32_t)table);
    nmo_object_id_t save_array = local_of(&f, write_array, 0);
    ASSERT_TRUE(save_array != 0);
    fixture_commit(&f, NULL);
    const int32_t on = 1;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, save_array, &on, sizeof(on)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, BLOCK_POUT(&f, get_without_info, 0),
                                                &quarter, sizeof(quarter)));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(f.engine, table, -1, CKARRAYTYPE_INT,
                                                     NMO_GUID(0u, 0u)));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(f.engine, table, -1, CKARRAYTYPE_STRING,
                                                     NMO_GUID(0u, 0u)));
    for (int32_t r = 0; r < 2; r++) {
        ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, table, -1, NULL));
        nmo_engine_cell_t number = {.type = CKARRAYTYPE_INT, .value = (uint32_t)(10 + r)};
        nmo_engine_cell_t text = {.type = CKARRAYTYPE_STRING, .text = r == 0 ? "a" : "b"};
        ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, table, r, 0, &number));
        ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, table, r, 1, &text));
    }

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, done));
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, BLOCK_IN(&f, no_info, 0)));
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, BLOCK_IN(&f, get_without_info, 0)));
    float missing = 1.0f;
    read_value(&f, BLOCK_POUT(&f, get_without_info, 0), &missing, sizeof(missing));
    ASSERT_FLOAT_EQ(0.0f, missing, 0.0f);
    /* The game info's key and RegKey are joined as they are */
    ASSERT_STR_EQ("42", nmo_engine_registry_value(f.engine, "Software\\Game\\Keys", "Up"));
    ASSERT_STR_EQ("0.25", nmo_engine_registry_value(f.engine, "Software\\Game\\Keys", "Speed"));
    int32_t value = 0;
    read_value(&f, BLOCK_POUT(&f, get_int, 0), &value, sizeof(value));
    ASSERT_EQ(42, value);
    /* The getter publishes zero for both kinds of miss. */
    read_value(&f, BLOCK_POUT(&f, no_value, 0), &value, sizeof(value));
    ASSERT_EQ(0, value);
    read_value(&f, BLOCK_POUT(&f, no_key, 0), &value, sizeof(value));
    ASSERT_EQ(0, value);
    float speed = 0.0f;
    read_value(&f, BLOCK_POUT(&f, get_float, 0), &speed, sizeof(speed));
    ASSERT_FLOAT_EQ(0.25f, speed, 0.0f);
    /* TT_WriteRegistry writes under the section alone; the array as TT_ReadRegistry reads it */
    ASSERT_STR_EQ("256", nmo_engine_registry_value(f.engine, "Software\\W", "Lives"));
    ASSERT_STR_EQ("11", nmo_engine_registry_value(f.engine, "Software\\W\\Table\\0", "1"));
    ASSERT_STR_EQ("a", nmo_engine_registry_value(f.engine, "Software\\W\\Table\\1", "0"));
    ASSERT_STR_EQ("b", nmo_engine_registry_value(f.engine, "a1", "1"));
    fixture_end(&f);
}

TEST(engine_tt, registry_blocks_separate_local_machine_reads_from_current_user_writes)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t write = fixture_block(&f, GUID_WRITE_REGISTRY, "Write user value");
    nmo_object_id_t read = fixture_block(&f, GUID_READ_REGISTRY, "Read machine value");
    nmo_object_id_t create = fixture_block(&f, GUID_CREATE_GAME_INFO, "Create GameInfo");
    nmo_object_id_t get = fixture_block(&f, GUID_GET_INT_REGISTRY, "Read user value");
    nmo_object_id_t missing = fixture_block(&f, GUID_READ_REGISTRY, "Read absent machine value");
    nmo_object_id_t failed = fixture_block(&f, GUID_NOP, "Machine value absent");
    const nmo_object_id_t blocks[] = {write, read, create, get, missing};
    const int outputs[] = {0, 0, 0, 0};
    chain(&f, blocks, outputs, sizeof(blocks) / sizeof(*blocks));
    fixture_link(&f, BLOCK_OUT(&f, missing, 1), BLOCK_IN(&f, failed, 0), 0);
    input_text(&f, BLOCK_PIN(&f, write, 0), "Game\\Keys");
    input_text(&f, BLOCK_PIN(&f, write, 1), "Value");
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, BLOCK_PIN(&f, write, 3), CKPGUID_INT));
    fixture_input_int(&f, BLOCK_PIN(&f, write, 3), 42);
    input_text(&f, BLOCK_PIN(&f, read, 0), "Game\\Keys");
    input_text(&f, BLOCK_PIN(&f, read, 1), "Value");
    input_text(&f, BLOCK_PIN(&f, create, 0), "Game\\");
    input_text(&f, BLOCK_PIN(&f, get, 0), "Keys");
    input_text(&f, BLOCK_PIN(&f, get, 1), "Value");
    input_text(&f, BLOCK_PIN(&f, missing, 0), "Game\\Keys");
    input_text(&f, BLOCK_PIN(&f, missing, 1), "UserOnly");
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_set_registry_root_value(f.engine, NMO_ENGINE_REGISTRY_LOCAL_MACHINE,
                                                          "GAME\\KEYS\\", "value", "11"));
    ASSERT_EQ(NMO_OK, nmo_engine_set_registry_root_value(f.engine, NMO_ENGINE_REGISTRY_CURRENT_USER,
                                                          "Game\\Keys", "UserOnly", "19"));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    int32_t value = 0;
    read_value(&f, BLOCK_POUT(&f, read, 0), &value, sizeof(value));
    ASSERT_EQ(11, value);
    read_value(&f, BLOCK_POUT(&f, get, 0), &value, sizeof(value));
    ASSERT_EQ(42, value);
    ASSERT_EQ(1u, runs(&f, failed));
    fixture_end(&f);
}

static void set_int_cell_value(engine_fixture_t *f, nmo_object_id_t array, int32_t column,
                               int32_t value)
{
    nmo_engine_cell_t cell = {.type = CKARRAYTYPE_INT, .value = (uint32_t)value};
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f->engine, array, 0, column, &cell));
}

TEST(engine_tt, game_info_uses_the_host_default_only_when_the_path_is_unconnected)
{
    for (int connected = 0; connected < 2; ++connected) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t create = fixture_block(&f, GUID_CREATE_GAME_INFO, "Create");
        nmo_object_id_t read = fixture_block(&f, GUID_GET_INT_REGISTRY, "Read key");
        nmo_object_id_t done = fixture_block(&f, GUID_NOP, "Read succeeded");
        nmo_object_id_t path = BLOCK_PIN(&f, create, 0);
        if (connected) {
            input_text(&f, path, "");
        } else {
            ASSERT_EQ(NMO_OK, nmo_script_edit_disconnect_parameter(f.tx, path));
        }
        fixture_link(&f, f.script_in, BLOCK_IN(&f, create, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, create, 0), BLOCK_IN(&f, read, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, read, 0), BLOCK_IN(&f, done, 0), 0);
        input_text(&f, BLOCK_PIN(&f, read, 0), "");
        input_text(&f, BLOCK_PIN(&f, read, 1), "Key");
        fixture_commit(&f, NULL);
        char host_path[620];
        memset(host_path, 'p', sizeof(host_path) - 1);
        host_path[sizeof(host_path) - 1] = '\0';
        nmo_engine_set_default_registry_path(f.engine, host_path);
        host_path[511] = '\0';
        ASSERT_EQ(NMO_OK, nmo_engine_set_registry_root_value(f.engine, NMO_ENGINE_REGISTRY_CURRENT_USER,
            host_path, "Key", "511"));
        ASSERT_EQ(NMO_OK, nmo_engine_set_registry_root_value(f.engine, NMO_ENGINE_REGISTRY_CURRENT_USER,
            "", "Key", "0"));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
        ASSERT_EQ(1u, runs(&f, done));
        int32_t value = -1;
        read_value(&f, BLOCK_POUT(&f, read, 0), &value, sizeof(value));
        ASSERT_EQ(connected ? 0 : 511, value);
        fixture_end(&f);
    }
}

TEST(engine_tt, installed_arrays_keep_their_first_row_across_frames)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t array = fixture_create(&f, NMO_CID_DATAARRAY, "Kept");
    ASSERT_TRUE(array != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t install = fixture_block(&f, GUID_INSTALL_ARRAY, "Install");
    nmo_object_id_t read = fixture_block(&f, GUID_READ_ARRAY, "Read");
    nmo_object_id_t write = fixture_block(&f, GUID_WRITE_ARRAY, "Write");
    nmo_object_id_t read_again = fixture_block(&f, GUID_READ_ARRAY, "Read Again");
    nmo_object_id_t write_empty = fixture_block(&f, GUID_WRITE_ARRAY, "Write Empty");
    nmo_object_id_t read_empty = fixture_block(&f, GUID_READ_ARRAY, "Read Empty");
    nmo_object_id_t uninstall = fixture_block(&f, GUID_UNINSTALL_ARRAY, "Uninstall");
    nmo_object_id_t read_none = fixture_block(&f, GUID_READ_ARRAY, "Read None");
    nmo_object_id_t write_none = fixture_block(&f, GUID_WRITE_ARRAY, "Write None");
    nmo_object_id_t done = fixture_block(&f, GUID_NOP, "Done");
    const nmo_object_id_t blocks[] = {install, read, write, read_again, write_empty,
                                      read_empty, uninstall, read_none, write_none};
    nmo_object_id_t cmo_sources[sizeof(blocks) / sizeof(*blocks)];
    char cmo[130];
    memset(cmo, 'x', sizeof(cmo) - 1);
    cmo[sizeof(cmo) - 1] = '\0';
    /* one block a frame */
    fixture_link(&f, f.script_in, BLOCK_IN(&f, install, 0), 0);
    for (size_t i = 0; i < sizeof(blocks) / sizeof(*blocks); i++) {
        ASSERT_TRUE(blocks[i] != 0);
        fixture_input_int(&f, BLOCK_PIN(&f, blocks[i], 0), (int32_t)array);
        ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(
                    f.tx, BLOCK_PIN(&f, blocks[i], 1), &cmo_sources[i]));
        fixture_input_int(&f, BLOCK_PIN(&f, blocks[i], 2), 1);
        if (i > 0) {
            fixture_link(&f, BLOCK_OUT(&f, blocks[i - 1], 0), BLOCK_IN(&f, blocks[i], 0), 1);
        }
    }
    fixture_link(&f, BLOCK_OUT(&f, write_none, 0), BLOCK_IN(&f, done, 0), 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(f.engine, array, -1, CKARRAYTYPE_INT,
                                                     NMO_GUID(0u, 0u)));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(f.engine, array, -1, CKARRAYTYPE_STRING,
                                                     NMO_GUID(0u, 0u)));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, array, -1, NULL));
    set_int_cell_value(&f, array, 0, 5);
    char long_text[560];
    memset(long_text, 'a', sizeof(long_text) - 1);
    long_text[sizeof(long_text) - 1] = '\0';
    nmo_engine_cell_t text = {.type = CKARRAYTYPE_STRING, .text = long_text};
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, array, 0, 1, &text));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (size_t i = 0; i < sizeof(blocks) / sizeof(*blocks); ++i) {
        cmo[124] = (char)('a' + i);
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, cmo_sources[i], cmo, sizeof(cmo)));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, install));
    ASSERT_EQ(1, nmo_engine_console_line_count(f.engine));
    set_int_cell_value(&f, array, 0, 9);
    text.text = "b";
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, array, 0, 1, &text));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f)); /* Read puts them back */
    ASSERT_EQ(1u, runs(&f, read));
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, BLOCK_IN(&f, read, 0)));
    ASSERT_EQ(5, cell_int(&f, array, 0, 0));
    nmo_engine_cell_t cell = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, 0, 1, &cell));
    ASSERT_NOT_NULL(cell.text);
    ASSERT_EQ(511u, strlen(cell.text));
    ASSERT_TRUE(memcmp(long_text, cell.text, 511) == 0);
    nmo_engine_console_line_t message;
    ASSERT_TRUE(nmo_engine_console_line(f.engine, 0, &message));
    ASSERT_FALSE(message.beep);
    ASSERT_EQ(127u, strlen(message.text));
    set_int_cell_value(&f, array, 0, 7);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f)); /* Write keeps 7 */
    ASSERT_EQ(1u, runs(&f, write));
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, BLOCK_IN(&f, write, 0)));
    set_int_cell_value(&f, array, 0, 0);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f)); /* Read Again */
    ASSERT_EQ(1u, runs(&f, read_again));
    ASSERT_EQ(7, cell_int(&f, array, 0, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, 0, 1, &cell));
    ASSERT_NOT_NULL(cell.text);
    ASSERT_EQ(127u, strlen(cell.text));
    text.text = "";
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, array, 0, 1, &text));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    text.text = "retained";
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, array, 0, 1, &text));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, 0, 1, &cell));
    ASSERT_STR_EQ("retained", cell.text);
    set_int_cell_value(&f, array, 0, 0);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f)); /* Uninstall forgets it */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f)); /* so Read None changes nothing */
    ASSERT_EQ(1u, runs(&f, read_none));
    ASSERT_EQ(0, nmo_engine_console_line_count(f.engine));
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, BLOCK_IN(&f, read_none, 0)));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f)); /* Write None still passes Out */
    ASSERT_EQ(1u, runs(&f, write_none));
    ASSERT_EQ(0, nmo_engine_console_line_count(f.engine));
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, BLOCK_IN(&f, write_none, 0)));
    ASSERT_EQ(1u, runs(&f, done));
    ASSERT_EQ(0, cell_int(&f, array, 0, 0));
    fixture_end(&f);
}

static void set_interface_array_row(engine_fixture_t *f, nmo_object_id_t array,
                                    const char *value, int32_t number)
{
    nmo_engine_cell_t text = {.type = CKARRAYTYPE_STRING, .text = value};
    nmo_engine_cell_t parameter = {
        .type = CKARRAYTYPE_PARAMETER, .parameter_type = CKPGUID_INT, .data = &number, .size = sizeof(number),
    };
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f->engine, array, 0, 0, &text));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f->engine, array, 0, 1, &parameter));
}

TEST(engine_tt, interface_checkpoint_replays_game_info_arrays_and_player_messages)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 4u * 1024u * 1024u;
#endif
    nmo_object_id_t array = fixture_create(&f, NMO_CID_DATAARRAY, "Saved row");
    nmo_object_id_t in[3] = {0};
    nmo_object_id_t setup = fixture_add_script(&f, "Set initial interface state", &in[0]);
    nmo_object_id_t branch = fixture_add_script(&f, "Replace interface state", &in[1]);
    nmo_object_id_t observe = fixture_add_script(&f, "Observe interface state", &in[2]);
    ASSERT_TRUE(array != 0 && setup != 0 && branch != 0 && observe != 0);
    fixture_begin_edit(&f);

    nmo_object_id_t handles[2] = {0};
    const int primary_outputs[6] = {0};
    for (int change = 0; change < 2; change++) {
        f.script_id = change ? branch : setup;
        f.script_in = in[change];
        nmo_object_id_t remove = change ? fixture_block(&f, GUID_DELETE_GAME_INFO, "Delete old instance") : 0;
        nmo_object_id_t create = fixture_block(&f, GUID_CREATE_GAME_INFO, "Create GameInfo");
        nmo_object_id_t score = fixture_block(&f, GUID_SET_GAME_SCORE, "Set score");
        nmo_object_id_t save = fixture_block(&f, GUID_SET_INT_REGISTRY, "Set registry value");
        nmo_object_id_t store = fixture_block(&f, change ? GUID_WRITE_ARRAY : GUID_INSTALL_ARRAY, "Store row");
        nmo_object_id_t rookie = fixture_block(&f, GUID_SET_ROOKIE, "Set rookie");
        nmo_object_id_t command = fixture_block(&f, change ? GUID_RESTART_CMO : GUID_LIMIT_FRAMERATE, "Post command");
        const nmo_object_id_t blocks[] = {remove, create, score, save, store, rookie, command};
        chain(&f, blocks + (change ? 0 : 1), primary_outputs, change ? 7 : 6);
        if (change) {
            fixture_input_int(&f, BLOCK_PIN(&f, remove, 0), 1);
        } else {
            fixture_input_int(&f, BLOCK_PIN(&f, command, 0), 30);
        }
        input_text(&f, BLOCK_PIN(&f, create, 0), change ? "Branch\\" : "Root\\");
        fixture_input_int(&f, BLOCK_PIN(&f, score, 0), change ? 90 : 40);
        fixture_input_int(&f, BLOCK_PIN(&f, save, 0), change ? 99 : 77);
        input_text(&f, BLOCK_PIN(&f, save, 1), "Save");
        input_text(&f, BLOCK_PIN(&f, save, 2), "Score");
        fixture_input_int(&f, BLOCK_PIN(&f, store, 0), (int32_t)array);
        input_text(&f, BLOCK_PIN(&f, store, 1), "Menu.cmo");
        fixture_input_int(&f, BLOCK_PIN(&f, rookie, 0), !change);
        handles[change] = BLOCK_POUT(&f, create, 0);
    }
    f.script_id = observe;
    f.script_in = in[2];
    nmo_object_id_t get_score = fixture_block(&f, GUID_GET_GAME_SCORE, "Get score");
    nmo_object_id_t get_registry = fixture_block(&f, GUID_GET_INT_REGISTRY, "Get registry value");
    nmo_object_id_t read_array = fixture_block(&f, GUID_READ_ARRAY, "Get row");
    nmo_object_id_t load = fixture_block(&f, GUID_LOAD_CMO, "Load");
    nmo_object_id_t window = fixture_block(&f, GUID_WINDOW_ACTIVATE, "Window activation");
    nmo_object_id_t rookie = fixture_block(&f, GUID_IS_ROOKIE, "Is rookie");
    nmo_object_id_t window_active = fixture_block(&f, GUID_NOP, "Was activated");
    nmo_object_id_t rookie_yes = fixture_block(&f, GUID_NOP, "Rookie");
    nmo_object_id_t rookie_no = fixture_block(&f, GUID_NOP, "Experienced");
    const nmo_object_id_t observation[] = {get_score, get_registry, read_array, load, window};
    chain(&f, observation, primary_outputs, 5);
    fixture_link(&f, BLOCK_OUT(&f, window, 0), BLOCK_IN(&f, window_active, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, window_active, 0), BLOCK_IN(&f, rookie, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, rookie, 0), BLOCK_IN(&f, rookie_yes, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, rookie, 1), BLOCK_IN(&f, rookie_no, 0), 0);
    input_text(&f, BLOCK_PIN(&f, get_registry, 0), "Save");
    input_text(&f, BLOCK_PIN(&f, get_registry, 1), "Score");
    fixture_input_int(&f, BLOCK_PIN(&f, read_array, 0), (int32_t)array);
    input_text(&f, BLOCK_PIN(&f, read_array, 1), "Menu.cmo");
    input_text(&f, BLOCK_PIN(&f, load, 0), "Level.cmo");
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(f.engine, array, -1, CKARRAYTYPE_STRING, NMO_GUID_NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(f.engine, array, -1, CKARRAYTYPE_PARAMETER, CKPGUID_INT));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, array, -1, NULL));
    set_interface_array_row(&f, array, "Root row", 12);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, setup, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    int32_t value = 0;
    read_value(&f, handles[0], &value, sizeof(value));
    ASSERT_EQ(1, value);
    nmo_engine_set_window_activated(f.engine);
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_TRUE(nmo_engine_at_checkpoint_boundary(f.engine));
    nmo_region_image_t *image = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(image);
    const bool paths[] = {false, true, false, true};
#else
    const bool paths[] = {true};
#endif
    for (size_t pass = 0; pass < sizeof(paths) / sizeof(paths[0]); pass++) {
#ifdef NMO_HAS_CHECKPOINTS
        if (pass != 0) {
            ASSERT_TRUE(nmo_engine_at_checkpoint_boundary(f.engine));
            ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, image));
        }
#endif
        bool changed = paths[pass];
        if (changed) {
            set_interface_array_row(&f, array, "Branch row", 34);
            ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, branch, true, true));
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
            read_value(&f, handles[1], &value, sizeof(value));
            ASSERT_EQ(2, value);
        }
        set_interface_array_row(&f, array, "Live row", -1);
        ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, observe, true, true));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        read_value(&f, BLOCK_POUT(&f, get_score, 0), &value, sizeof(value));
        ASSERT_EQ(changed ? 90 : 40, value);
        read_value(&f, BLOCK_POUT(&f, get_registry, 0), &value, sizeof(value));
        ASSERT_EQ(changed ? 99 : 77, value);
        ASSERT_STR_EQ(changed ? "99" : "77", nmo_engine_registry_value(f.engine,
            changed ? "Branch\\Save" : "Root\\Save", "Score"));
        if (!changed) {
            ASSERT_NULL(nmo_engine_registry_value(f.engine, "Branch\\Save", "Score"));
        }
        nmo_engine_cell_t cell = {0};
        ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, 0, 0, &cell));
        ASSERT_STR_EQ(changed ? "Branch row" : "Root row", cell.text);
        ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, 0, 1, &cell));
        value = changed ? 34 : 12;
        ASSERT_EQ(sizeof(value), cell.size);
        ASSERT_MEM_EQ(&value, cell.data, sizeof(value));
        ASSERT_EQ(1u, runs(&f, window_active));
        ASSERT_EQ(changed ? 0u : 1u, runs(&f, rookie_yes));
        ASSERT_EQ(changed ? 1u : 0u, runs(&f, rookie_no));
        ASSERT_EQ(changed ? 3 : 2, nmo_engine_player_message_count(f.engine));
        nmo_engine_player_message_t message = {0};
        ASSERT_TRUE(nmo_engine_poll_player_message(f.engine, &message));
        ASSERT_EQ(NMO_ENGINE_PLAYER_LIMIT_FPS, message.message);
        ASSERT_EQ(30, message.param);
        if (changed) {
            ASSERT_TRUE(nmo_engine_poll_player_message(f.engine, &message));
            ASSERT_EQ(NMO_ENGINE_PLAYER_CMO_RESTART, message.message);
        }
        ASSERT_TRUE(nmo_engine_poll_player_message(f.engine, &message));
        ASSERT_EQ(NMO_ENGINE_PLAYER_CMO_LOAD, message.message);
        ASSERT_STR_EQ("Level.cmo", message.text);
        ASSERT_FALSE(nmo_engine_poll_player_message(f.engine, NULL));
    }
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_destroy(image);
#endif
    fixture_end(&f);
}

static void count_player_parameter_reads(const nmo_engine_event_t *event, void *user_data)
{
    if (event->kind == NMO_ENGINE_EVENT_OPERATION) ++*(unsigned *)user_data;
}

TEST(engine_tt, player_blocks_post_messages_and_keep_flags)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t no_info = fixture_block(&f, GUID_LOAD_CMO, "No Info");
    nmo_object_id_t limit = fixture_block(&f, GUID_LIMIT_FRAMERATE, "Limit");
    nmo_object_id_t create = fixture_block(&f, GUID_CREATE_GAME_INFO, "Create");
    nmo_object_id_t load = fixture_block(&f, GUID_LOAD_CMO, "Load");
    nmo_object_id_t restart = fixture_block(&f, GUID_RESTART_CMO, "Restart");
    nmo_object_id_t rookie = fixture_block(&f, GUID_SET_ROOKIE, "Rookie");
    nmo_object_id_t is_rookie = fixture_block(&f, GUID_IS_ROOKIE, "Is Rookie");
    nmo_object_id_t window = fixture_block(&f, GUID_WINDOW_ACTIVATE, "Window");
    nmo_object_id_t window_again = fixture_block(&f, GUID_WINDOW_ACTIVATE, "Window Again");
    nmo_object_id_t done = fixture_block(&f, GUID_NOP, "Done");
    ASSERT_TRUE(no_info != 0 && limit != 0 && create != 0 && load != 0 && restart != 0 &&
                rookie != 0 && is_rookie != 0 && window != 0 && window_again != 0 && done != 0);
    const nmo_object_id_t blocks[] = {no_info, limit, create, load, restart, rookie, is_rookie, window,
                                      window_again, done};
    /* Window: Activate; Window Again: else */
    const int outs[] = {0, 0, 0, 0, 0, 0, 0, 0, 1};
    chain(&f, blocks, outs, 10);
    nmo_object_id_t operand = 0, operation = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_STRING, "Name", &operand));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, operand, "missing"));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, NMO_OP_GUID_ADD,
                                                    operand, operand, 0, &operation));
    const nmo_parameteroperation_state_t *op_state = fixture_state(&f, operation);
    ASSERT_NOT_NULL(op_state);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, nmo_parameteroperation_out_id(op_state),
                                                        BLOCK_PIN(&f, no_info, 0)));
    fixture_input_int(&f, BLOCK_PIN(&f, limit, 0), 30);
    char name[600];
    memset(name, 'x', sizeof(name) - 1);
    memcpy(name, "Level_02", sizeof("Level_02") - 1);
    name[sizeof(name) - 1] = '\0';
    nmo_object_id_t load_name = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, BLOCK_PIN(&f, load, 0), &load_name));
    fixture_input_int(&f, BLOCK_PIN(&f, rookie, 0), 1);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, load_name, name, sizeof(name)));
    nmo_engine_set_window_activated(f.engine);
    unsigned reads = 0;
    nmo_engine_set_trace(f.engine, count_player_parameter_reads, &reads);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, reads);
    ASSERT_EQ(1u, runs(&f, done));
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, BLOCK_IN(&f, no_info, 0)));
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, BLOCK_IN(&f, load, 0)));
    ASSERT_EQ(1u, runs(&f, limit));
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, BLOCK_IN(&f, limit, 0)));
    ASSERT_EQ(1, nmo_engine_console_line_count(f.engine));
    nmo_engine_console_line_t line;
    ASSERT_TRUE(nmo_engine_console_line(f.engine, 0, &line));
    ASSERT_TRUE(line.beep);
    ASSERT_STR_EQ("LoadCMO: gameInfo == NULL, exit CMO", line.text);
    name[511] = '\0';
    const uint32_t expected[] = {NMO_ENGINE_PLAYER_LIMIT_FPS, NMO_ENGINE_PLAYER_CMO_LOAD,
                                 NMO_ENGINE_PLAYER_CMO_RESTART};
    ASSERT_EQ(3, nmo_engine_player_message_count(f.engine));
    for (int i = 0; i < 3; i++) {
        nmo_engine_player_message_t message = {0};
        ASSERT_TRUE(nmo_engine_player_message(f.engine, i, &message));
        ASSERT_EQ((int64_t)expected[i], (int64_t)message.message);
        if (i == 0) {
            ASSERT_EQ(30, message.param);
        } else if (i == 1) {
            ASSERT_NOT_NULL(message.text);
            ASSERT_EQ(511u, strlen(message.text));
            ASSERT_MEM_EQ(name, message.text, 512);
        }
    }
    fixture_end(&f);
}

TEST(engine_tt, player_active_uses_the_current_interface_mode)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t check = fixture_block(&f, GUID_PLAYER_ACTIVE, "Player Active");
    nmo_object_id_t active = fixture_block(&f, GUID_NOP, "Active");
    nmo_object_id_t inactive = fixture_block(&f, GUID_NOP, "Inactive");
    ASSERT_TRUE(check != 0 && active != 0 && inactive != 0);
    nmo_object_id_t input = BLOCK_IN(&f, check, 0);
    fixture_link(&f, f.script_in, input, 0);
    fixture_link(&f, BLOCK_OUT(&f, check, 0), BLOCK_IN(&f, active, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, check, 1), BLOCK_IN(&f, inactive, 0), 0);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, active));
    ASSERT_EQ(0u, runs(&f, inactive));
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, input));

    nmo_engine_set_interface_mode(f.engine, true);
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, active));
    ASSERT_EQ(1u, runs(&f, inactive));
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, input));

    nmo_engine_set_interface_mode(f.engine, false);
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(2u, runs(&f, active));
    ASSERT_EQ(1u, runs(&f, inactive));
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, input));
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_tt, player_active_uses_the_current_interface_mode);
    REGISTER_TEST(engine_tt, game_info_uses_the_host_default_only_when_the_path_is_unconnected);
    REGISTER_TEST(engine_tt, player_commands_keep_the_oldest_thirty_one_until_polled);
    REGISTER_TEST(engine_tt, file_blocks_go_through_the_host_file_system);
    REGISTER_TEST(engine_tt, delete_file_selects_the_host_callback_before_reading_the_name);
    REGISTER_TEST(engine_tt, game_info_blocks_keep_the_game_and_level_fields);
    REGISTER_TEST(engine_tt, registry_blocks_write_and_read_the_game_key);
    REGISTER_TEST(engine_tt, registry_blocks_separate_local_machine_reads_from_current_user_writes);
    REGISTER_TEST(engine_tt, installed_arrays_keep_their_first_row_across_frames);
    REGISTER_TEST(engine_tt, interface_checkpoint_replays_game_info_arrays_and_player_messages);
    REGISTER_TEST(engine_tt, player_blocks_post_messages_and_keep_flags);
TEST_MAIN_END()

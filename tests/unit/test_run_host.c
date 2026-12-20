/**
 * @file test_run_host.c
 * @brief Tests for what a run's host gives the engine (cli/nmo_run_host.c):
 *        files found by the names a document gives in any case, registry
 *        values and keys held down by frame.
 */

#include "test_framework.h"
#include "nmo_run_host.h"
#include "nmo_run_file_branch.h"
#include "engine/nmo_engine_render.h"
#include "../../src/engine/engine_internal.h"
#include "../../src/platform/platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RUN_HOST_GAME NMO_TEST_SCRATCH_DIR "/run_host/Game"

/* A game folder holding base.cmo and Textures/Wood.BMP, in their own case */
static void make_game_folder(void)
{
    ASSERT_TRUE(nmo_platform_make_directory(NMO_TEST_SCRATCH_DIR) >= 0);
    ASSERT_TRUE(nmo_platform_make_directory(NMO_TEST_SCRATCH_DIR "/run_host") >= 0);
    ASSERT_TRUE(nmo_platform_make_directory(RUN_HOST_GAME) >= 0);
    ASSERT_TRUE(nmo_platform_make_directory(RUN_HOST_GAME "/Textures") >= 0);
    const char *files[] = {RUN_HOST_GAME "/base.cmo", RUN_HOST_GAME "/Textures/Wood.BMP"};
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        FILE *file = nmo_platform_fopen(files[i], "wb");
        ASSERT_NOT_NULL(file);
        ASSERT_EQ((size_t)1, fwrite("x", 1, 1, file));
        fclose(file);
    }
}

/* Whether `path` names a file that opens */
static bool opens(const char *path)
{
    FILE *file = path != NULL ? nmo_platform_fopen(path, "rb") : NULL;
    if (file != NULL) {
        fclose(file);
    }
    return file != NULL;
}

/* Windows finds a name in any case: so does the resolver on any file system */
TEST(run_host, files_are_found_in_any_case)
{
    make_game_folder();
    nmo_run_files_t files;
    ASSERT_TRUE(nmo_run_files_init(&files, RUN_HOST_GAME "/base.cmo", NULL, NULL, false));

    ASSERT_TRUE(opens(nmo_run_files_resolve(&files, "Textures\\Wood.BMP")));
    ASSERT_TRUE(opens(nmo_run_files_resolve(&files, "TEXTURES\\wood.bmp")));
    ASSERT_TRUE(opens(nmo_run_files_resolve(&files, "..\\textures\\WOOD.bmp")));
    ASSERT_TRUE(opens(nmo_run_files_resolve(&files, "BASE.CMO")));
    /* An absolute name is found by its last part only, in the folders */
    ASSERT_NULL(nmo_run_files_resolve(&files, "E:\\Gravity\\Textures\\wood.bmp"));
    ASSERT_NULL(nmo_run_files_resolve(&files, "Textures\\Stone.bmp"));
    ASSERT_NULL(nmo_run_files_resolve(&files, "Sounds\\Wood.BMP"));

    nmo_run_files_release(&files);
}

static int first_byte(nmo_run_files_t *files, const char *name)
{
    const char *path = nmo_run_files_resolve(files, name);
    FILE *in = path ? nmo_platform_fopen(path, "rb") : NULL;
    if (!in) return EOF;
    int c = fgetc(in);
    fclose(in);
    return c;
}

typedef struct listed_files {
    char names[4][64];
    size_t count;
} listed_files_t;

static void collect_name(void *context, const char *name)
{
    listed_files_t *list = context;
    if (list->count < 4) snprintf(list->names[list->count], 64, "%s", name);
    ++list->count;
}

TEST(run_host, file_mutations_are_visible_only_to_their_branch)
{
    make_game_folder();
    /* Native case folding includes non-ASCII names on Windows and on common
     * macOS volumes. Match what this test's writable filesystem itself does. */
    const char mixed[] = "\xc3\x85ngstr\xc3\xb6m.BMP", folded[] = "\xc3\xa5NGSTR\xc3\x96M.bmp";
    const char *mixed_path = RUN_HOST_GAME "/\xc3\x85ngstr\xc3\xb6m.BMP";
    FILE *unicode = nmo_platform_fopen(mixed_path, "wb");
    ASSERT_NOT_NULL(unicode);
    ASSERT_EQ(0, fclose(unicode));
    bool native_alias = nmo_platform_same_file(mixed_path, RUN_HOST_GAME "/\xc3\xa5NGSTR\xc3\x96M.bmp");
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
    /* The logical volume and the private slot can have opposite case policies. */
    ASSERT_TRUE(nmo_platform_private_leaf_matches(mixed_path, mixed, folded, true));
    ASSERT_FALSE(nmo_platform_private_leaf_matches(mixed_path, mixed, folded, false));
#endif
    ASSERT_EQ(0, nmo_platform_remove(mixed_path));
    nmo_run_files_t parent, child, nested;
    ASSERT_TRUE(nmo_run_files_init(&parent, RUN_HOST_GAME "/base.cmo", RUN_HOST_GAME "/.", RUN_HOST_GAME, false));
    ASSERT_TRUE(nmo_run_files_fork(&child, &parent));
    nmo_engine_t engine = {0};
    nmo_run_files_attach(&child, &engine);
    nmo_engine_file_system_t fs = engine.host.files;
    ASSERT_EQ('x', first_byte(&child, "BASE.CMO"));
    ASSERT_EQ(NMO_OK, nmo_run_files_write(&child, "base.cmo", "y", 1));
    ASSERT_EQ('y', first_byte(&child, "BASE.CMO"));
    ASSERT_EQ('x', first_byte(&parent, "base.cmo"));
    char private_file[1024];
    snprintf(private_file, sizeof(private_file), "%s", child.found);

    ASSERT_EQ(NMO_OK, nmo_run_files_write(&child, mixed, "u", 1));
    ASSERT_EQ(native_alias ? 'u' : EOF, first_byte(&child, folded));
    ASSERT_TRUE(fs.remove_file(&child, mixed));
    ASSERT_EQ(EOF, first_byte(&child, folded));

    ASSERT_TRUE(fs.create_directory(&child, "Saved"));
    ASSERT_TRUE(fs.exists(&child, "SAVED"));
    ASSERT_TRUE(fs.copy(&child, "BASE.CMO", "Saved/Second.cmo", false));
    ASSERT_FALSE(fs.copy(&child, "BASE.CMO", "Saved/Second.cmo", false));
    ASSERT_FALSE(fs.copy(&child, "Saved/Second.cmo", "Saved/Second.cmo", true));
    ASSERT_TRUE(fs.copy(&child, "Textures/Wood.BMP", "Saved/Second.cmo", true));
    ASSERT_TRUE(fs.copy(&child, "base.cmo", "Saved/First.cmo", false));
    ASSERT_EQ('x', first_byte(&child, "saved/second.CMO"));
    ASSERT_EQ('y', first_byte(&child, "saved/first.CMO"));
    listed_files_t list = {0};
    ASSERT_TRUE(fs.list(&child, "sAvEd/*.CMO", collect_name, &list));
    ASSERT_EQ(2u, list.count);
    ASSERT_STR_EQ("First.cmo", list.names[0]);
    ASSERT_STR_EQ("Second.cmo", list.names[1]);
    ASSERT_FALSE(fs.remove_directory(&child, "Saved"));

    ASSERT_TRUE(nmo_run_files_fork(&nested, &child));
    ASSERT_EQ('y', first_byte(&nested, "base.cmo"));
    nmo_run_files_attach(&nested, &engine);
    fs = engine.host.files;
    ASSERT_TRUE(fs.remove_file(&nested, "base.cmo"));
    ASSERT_FALSE(fs.exists(&nested, "BASE.cmo"));
    ASSERT_TRUE(fs.remove_file(&nested, "Saved/First.cmo"));
    ASSERT_TRUE(fs.remove_file(&nested, "Saved/Second.cmo"));
    ASSERT_TRUE(fs.remove_directory(&nested, "Saved"));
    ASSERT_TRUE(fs.create_directory(&nested, "Saved"));
    ASSERT_FALSE(fs.exists(&nested, "Saved/First.cmo"));
    ASSERT_TRUE(nmo_run_files_release(&nested));
    ASSERT_EQ('y', first_byte(&child, "base.cmo"));
    ASSERT_EQ('y', first_byte(&child, "Saved/First.cmo"));
    ASSERT_TRUE(nmo_run_files_fork(&nested, &child));
    ASSERT_TRUE(nmo_run_files_release(&child));
    ASSERT_TRUE(opens(private_file));
    ASSERT_EQ('y', first_byte(&nested, "Saved/First.cmo"));
    ASSERT_TRUE(nmo_run_files_release(&nested));
    ASSERT_FALSE(opens(private_file));
    ASSERT_TRUE(nmo_run_files_fork(&child, &parent));
    ASSERT_EQ('x', first_byte(&child, "base.cmo"));
    ASSERT_EQ(EOF, first_byte(&child, "Saved/First.cmo"));
    ASSERT_TRUE(nmo_run_files_release(&child));
    ASSERT_TRUE(nmo_run_files_release(&parent));
}

TEST(run_host, copy_refreshes_case_lookup_and_repeated_writes_release_private_files) {
    make_game_folder();
    nmo_run_files_t parent, child;
    ASSERT_TRUE(nmo_run_files_init(&parent, RUN_HOST_GAME "/base.cmo", NULL, RUN_HOST_GAME, false));
    ASSERT_TRUE(nmo_run_files_fork(&child, &parent));
    nmo_engine_t engine = {0};
    nmo_run_files_attach(&child, &engine);
    ASSERT_TRUE(engine.host.files.copy(&child, "BASE.CMO", "Fresh.CMO", false));
    ASSERT_EQ('x', first_byte(&child, "fresh.cmo"));
    char *old = nmo_run_visible_path(child.branch, RUN_HOST_GAME "/Fresh.CMO");
    ASSERT_TRUE(opens(old));
    ASSERT_EQ(NMO_OK, nmo_run_files_write(&child, "Fresh.CMO", "z", 1));
    ASSERT_FALSE(opens(old));
    free(old);
    ASSERT_EQ('z', first_byte(&child, "fresh.cmo"));
    ASSERT_EQ(EOF, first_byte(&parent, "Fresh.CMO"));
    ASSERT_TRUE(nmo_run_files_release(&child));
    ASSERT_TRUE(nmo_run_files_release(&parent));
}

TEST(run_host, private_directories_retain_their_logical_parents) {
    make_game_folder();
    nmo_run_file_branch_t *branch = nmo_run_file_branch_create(NULL);
    ASSERT_NOT_NULL(branch);
    ASSERT_TRUE(nmo_run_branch_mkdir(branch, RUN_HOST_GAME "/Saved/"));
    ASSERT_TRUE(nmo_run_branch_mkdir(branch, RUN_HOST_GAME "/Saved/Sub"));
    char *sibling = nmo_run_visible_path(branch, RUN_HOST_GAME "/Saved/Sub/../../base.cmo");
    ASSERT_NOT_NULL(sibling);
    ASSERT_TRUE(nmo_platform_same_file(sibling, RUN_HOST_GAME "/base.cmo"));
    free(sibling);
    ASSERT_TRUE(nmo_run_file_branch_close(branch));
}

TEST(run_host, drive_root_with_repeated_separators_keeps_the_branch_view) {
    if (!nmo_platform_is_windows()) return;
    char *temp = nmo_platform_make_temporary_directory("nmo-drive-");
    ASSERT_NOT_NULL(temp);
    ASSERT_TRUE(strlen(temp) > 3 && temp[1] == ':');
    char *path = nmo_run_join(temp, "s.cmo", 5);
    ASSERT_NOT_NULL(path);
    nmo_run_file_branch_t *branch = nmo_run_file_branch_create(NULL);
    ASSERT_NOT_NULL(branch);
    ASSERT_EQ(NMO_OK, nmo_run_branch_write(branch, path, "v", 1));
    size_t bytes = strlen(path) + 2;
    char *alternate = malloc(bytes);
    ASSERT_NOT_NULL(alternate);
    snprintf(alternate, bytes, "%.2s/%s", path, path + 2);
    char *resolved = nmo_run_visible_path(branch, alternate);
    ASSERT_TRUE(opens(resolved));
    free(resolved);
    for (char *c = path; *c; ++c) {
        if (*c == '/') *c = '\\';
    }
    ASSERT_TRUE(nmo_run_branch_remove(branch, path, false));
    ASSERT_NULL(nmo_run_visible_path(branch, alternate));
    free(alternate);
    free(path);
    ASSERT_TRUE(nmo_run_file_branch_close(branch));
    ASSERT_EQ(0, nmo_platform_remove_directory(temp));
    free(temp);
}

TEST(run_host, private_deletion_exposes_the_next_distinct_search_folder)
{
    make_game_folder();
    nmo_run_files_t parent, child;
    ASSERT_TRUE(nmo_run_files_init(&parent, RUN_HOST_GAME "/base.cmo", RUN_HOST_GAME "/Textures", NULL, true));
    ASSERT_NOT_NULL(parent.write);
    ASSERT_EQ(NMO_OK, nmo_run_files_write(&parent, "Wood.BMP", "w", 1));
    ASSERT_TRUE(nmo_run_files_fork(&child, &parent));
    nmo_engine_t engine = {0};
    nmo_run_files_attach(&child, &engine);
    ASSERT_EQ('w', first_byte(&child, "wood.bmp"));
    ASSERT_TRUE(engine.host.files.remove_file(&child, "Wood.BMP"));
    ASSERT_EQ('x', first_byte(&child, "wood.bmp"));
    ASSERT_EQ('w', first_byte(&parent, "wood.bmp"));
    ASSERT_TRUE(nmo_run_files_release(&child));
    ASSERT_TRUE(nmo_run_files_release(&parent));
    ASSERT_TRUE(nmo_run_files_init(&parent, RUN_HOST_GAME "/base.cmo", NULL, NULL, false));
    ASSERT_TRUE(nmo_run_files_fork(&child, &parent));
    ASSERT_EQ(NMO_ERR_NOT_SUPPORTED, nmo_run_files_write(&child, "base.cmo", "z", 1));
    ASSERT_TRUE(nmo_run_files_release(&child));
    ASSERT_TRUE(nmo_run_files_release(&parent));
}

TEST(run_host, applies_supported_player_screen_modes)
{
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(doc);
    nmo_engine_t *engine = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(doc, NULL, &engine));
    nmo_engine_set_player_command_handler(engine, nmo_run_player_command, engine);
    nmo_engine_player_message_t command = {NMO_ENGINE_PLAYER_SCREEN_MODE_CHANGE, 2, 0, NULL};
    ASSERT_TRUE(nmo_engine_send_player_command(engine, &command));
    ASSERT_EQ(2, nmo_engine_screen_mode(engine));
    command.param2 = 1;
    ASSERT_FALSE(nmo_engine_send_player_command(engine, &command));
    command.param2 = 0;
    command.param = nmo_engine_screen_mode_count();
    ASSERT_FALSE(nmo_engine_send_player_command(engine, &command));
    ASSERT_EQ(2, nmo_engine_screen_mode(engine));
    nmo_engine_destroy(engine);
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

TEST(run_host, registry_entries_need_a_key_and_a_name)
{
    ASSERT_TRUE(nmo_run_set_registry(NULL, "Software\\Ballance\\Settings\\Language=1"));
    ASSERT_TRUE(nmo_run_set_registry(NULL, "A\\B=1;C\\D=two"));
    ASSERT_FALSE(nmo_run_set_registry(NULL, "Language=1"));
    ASSERT_FALSE(nmo_run_set_registry(NULL, "Software\\=1"));
}

TEST(run_host, keys_are_held_for_their_frames)
{
    ASSERT_EQ(-1L, nmo_run_parse_keys("Enter", NULL));
    ASSERT_EQ(-1L, nmo_run_parse_keys("Enter@9-3", NULL));
    ASSERT_EQ(-1L, nmo_run_parse_keys("NoSuchKey@3", NULL));
    const char *const directions[] = {"Up", "Down", "Left", "Right"};
    for (size_t i = 0; i < 4; ++i) {
        ASSERT_EQ(nmo_run_key_code(directions[i], strlen(directions[i])), nmo_run_arrow_keys[i]);
    }
    nmo_run_key_t keys[3];
    ASSERT_EQ(3L, nmo_run_parse_keys("Enter@800-805,Up@3200,0x1C@900", keys));
    ASSERT_EQ(keys[0].key, keys[2].key);
    ASSERT_EQ(800u, keys[0].first);
    ASSERT_EQ(805u, keys[0].last);
    ASSERT_EQ(3200u, keys[1].first);
    ASSERT_EQ(3200u, keys[1].last);
    ASSERT_EQ(900u, keys[2].first);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(run_host, files_are_found_in_any_case);
    REGISTER_TEST(run_host, file_mutations_are_visible_only_to_their_branch);
    REGISTER_TEST(run_host, copy_refreshes_case_lookup_and_repeated_writes_release_private_files);
    REGISTER_TEST(run_host, private_directories_retain_their_logical_parents);
    REGISTER_TEST(run_host, drive_root_with_repeated_separators_keeps_the_branch_view);
    REGISTER_TEST(run_host, private_deletion_exposes_the_next_distinct_search_folder);
    REGISTER_TEST(run_host, applies_supported_player_screen_modes);
    REGISTER_TEST(run_host, registry_entries_need_a_key_and_a_name);
    REGISTER_TEST(run_host, keys_are_held_for_their_frames);
TEST_MAIN_END()

/* Replay the PlayerSize graph measured with CK2 0x13022002. Each nullary
 * operation publishes to a named local. Poison the local before every call
 * so repeated equal dimensions still require a fresh publication. */
#include "document/nmo_document_load.h"
#include "engine/engine_internal.h"
#include "engine/nmo_engine_render.h"
#include "object/nmo_context.h"
#include "object/nmo_class_ids.h"
#include "runtime/nmo_workspace.h"
#ifdef NMO_HAS_VIEW
#include "engine/nmo_view.h"
#endif
#include <stdio.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return false; } } while (0)

static bool check_dimension(nmo_engine_t *engine, const char *output, const char *destination, int32_t expected)
{
    nmo_object_id_t id = nmo_engine_object_named(engine, output, NMO_CID_PARAMETEROUT);
    eng_param_t *out = eng_live_value_parameter(engine, id);
    nmo_object_id_t local = nmo_engine_object_named(engine, destination, NMO_CID_PARAMETERLOCAL);
    int32_t poison = -1;
    CHECK(out && out->operation >= 0 && local);
    CHECK(nmo_engine_set_param_value(engine, local, &poison, sizeof(poison)) == NMO_OK);
    CHECK(eng_operation_run(engine, &engine->operations.data[out->operation]) == NMO_OK);
    const void *published = NULL;
    size_t size = 0;
    CHECK(nmo_engine_param_value(engine, local, &published, &size, NULL) == NMO_OK);
    CHECK(out->size == sizeof(expected) && !memcmp(out->data, &expected, sizeof(expected)));
    CHECK(size == sizeof(expected) && !memcmp(published, &expected, sizeof(expected)));
    return true;
}

static bool check_size(nmo_engine_t *engine, int32_t width, int32_t height)
{
    return check_dimension(engine, "Width", "PublishedWidth", width) &&
           check_dimension(engine, "Height", "PublishedHeight", height);
}

static bool replay(nmo_engine_t *engine)
{
    CHECK(nmo_engine_set_screen_mode(engine, 2) == NMO_OK); /* 800 x 600 */
    CHECK(check_size(engine, 0, 0));
    CHECK(nmo_engine_set_player_render_size(engine, 347, 219) == NMO_OK);
    CHECK(check_size(engine, 347, 219));
    nmo_engine_frame_t frame;
    CHECK(nmo_engine_render_frame(engine, &frame) == NMO_OK && frame.width == 347 && frame.height == 219);

    eng_render_settings(engine)->render_options &= ~CK_RENDER_USECAMERARATIO;
    nmo_rect_t crop = {11, 17, 94, 58};
    eng_render_set_view_rect(engine, &crop);
    int32_t viewport[4];
    eng_render_viewport(engine, viewport);
    CHECK(viewport[0] == 11 && viewport[1] == 17 && viewport[2] == 83 && viewport[3] == 41);
    CHECK(check_size(engine, 347, 219));
    CHECK(nmo_engine_set_screen_mode(engine, 4) == NMO_OK);
    CHECK(check_size(engine, 347, 219));
    CHECK(nmo_engine_set_player_render_size(engine, 421, 263) == NMO_OK);
    CHECK(nmo_engine_set_player_render_size(engine, 0, 263) == NMO_ERR_INVALID_ARGUMENT);
    CHECK(check_size(engine, 421, 263));
    CHECK(nmo_engine_set_player_render_size(engine, 0, 0) == NMO_OK);
    CHECK(check_size(engine, 0, 0));

    nmo_engine_retain_player_view(engine);
    nmo_engine_retain_player_view(engine);
    CHECK(check_size(engine, 1024, 768));
    nmo_engine_release_player_view(engine);
    CHECK(nmo_engine_set_screen_mode(engine, 2) == NMO_OK && check_size(engine, 800, 600));
    nmo_engine_release_player_view(engine);
    return check_size(engine, 0, 0);
}

#ifdef NMO_HAS_VIEW
static bool replay_window(nmo_engine_t *engine)
{
    nmo_view_t *view = NULL;
    CHECK(check_size(engine, 0, 0));
    CHECK(nmo_engine_set_screen_mode(engine, 2) == NMO_OK);
    CHECK(nmo_view_open_with(engine, "PlayerSize", 2, NMO_VIEW_RENDERER_SOFT, &view) == NMO_OK);
    bool ok = check_size(engine, 800, 600);
    nmo_view_close(view);
    return ok && check_size(engine, 0, 0);
}
#endif

int main(int argc, char **argv)
{
    if (argc != 2 && argc != 3) return 2;
    nmo_context_t *context = nmo_context_create(NULL);
    nmo_document_t *doc = NULL;
    nmo_workspace_t *workspace = NULL;
    nmo_engine_t *engine = NULL;
    bool ok = context && nmo_document_load_file(context, argv[1], NULL, NULL, &doc) == NMO_OK &&
              nmo_workspace_create(context, doc, &workspace) == NMO_OK &&
              nmo_engine_create(nmo_workspace_get_document(workspace), NULL, &engine) == NMO_OK &&
              nmo_engine_start(engine, NMO_ENGINE_START_NONE) == NMO_OK;
    if (argc == 2) ok = ok && replay(engine);
#ifdef NMO_HAS_VIEW
    else ok = ok && !strcmp(argv[2], "--window") && replay_window(engine);
#else
    else ok = false;
#endif
    if (engine) nmo_engine_destroy(engine);
    if (workspace) nmo_workspace_destroy(workspace);
    if (doc) nmo_document_release(doc);
    if (context) nmo_context_release(context);
    return ok ? 0 : 1;
}

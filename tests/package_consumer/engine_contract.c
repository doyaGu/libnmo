/* Built both in-tree and against the installed package. No engine internals. */
#include "nmo.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_objects.h"
#include "format/nmo_object.h"
#include "object/nmo_object_repository.h"
#include "document/nmo_document_save.h"
#include "engine/nmo_engine.h"
#include "engine/nmo_engine_checkpoint.h"
#include "engine/nmo_engine_export.h"
#include "engine/nmo_world.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/nmo_object_edit.h"
#include <stdio.h>
#include <string.h>

#define CHECK_READ_TYPE(expr, type) _Static_assert(_Generic((expr), const type *: 1, default: 0), #expr)
CHECK_READ_TYPE(nmo_object_repository_read_by_id(NULL, 0), nmo_object_t);
CHECK_READ_TYPE(nmo_object_repository_read_at(NULL, 0), nmo_object_t);
CHECK_READ_TYPE(nmo_object_read_state(NULL), void);
CHECK_READ_TYPE(nmo_document_object_state(NULL, 0, 0), void);
CHECK_READ_TYPE(nmo_world_row_get(NULL, 0), void);

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); return 1; \
} } while (0)

static int check_position(nmo_engine_t *engine, nmo_object_id_t id, float x)
{
    float matrix[16];
    CHECK(nmo_engine_entity_world_matrix(engine, id, matrix));
    CHECK(matrix[12] == x);
    const nmo_world_t *world = nmo_engine_world(engine);
    const nmo_3dentity_state_t *state = nmo_world_get(world, id, NMO_CID_3DENTITY);
    CHECK(state && memcmp(state->world_matrix, matrix, sizeof(matrix)) == 0);
    nmo_world_row_t row;
    CHECK(nmo_world_resolve(world, id, &row));
    CHECK(nmo_world_row_get(&row, NMO_CID_3DENTITY) == state);
    return 0;
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){.data_dir = LIBNMO_DATA_DIR});
    CHECK(ctx);
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    CHECK(doc);
    nmo_document_edit_t *edit = NULL;
    nmo_object_id_t id = 0, camera = 0;
    CHECK(nmo_document_edit_begin(doc, "create entity", &edit) == NMO_OK);
    CHECK(nmo_object_edit_create(edit, &(nmo_object_create_desc_t){
        .class_id = NMO_CID_3DENTITY, .name = "Subject"}, &id) == NMO_OK);
    CHECK(nmo_object_edit_create(edit, &(nmo_object_create_desc_t){
        .class_id = NMO_CID_CAMERA, .name = "View"}, &camera) == NMO_OK);
    CHECK(nmo_document_edit_commit(edit) == NMO_OK);
    const nmo_object_repository_t *repo = nmo_document_get_repository(doc);
    const nmo_object_t *object = nmo_object_repository_read_by_id(repo, id);
    CHECK(object && nmo_object_repository_read_at(repo, 0) == object);
    const nmo_3dentity_state_t *source = nmo_document_object_state(doc, id, NMO_CID_3DENTITY);
    CHECK(source && (const void *)source == nmo_object_read_state(object));
    CHECK(!nmo_document_object_state(doc, id, NMO_CID_MATERIAL));
    CHECK(!nmo_document_object_state(doc, 0, NMO_CID_3DENTITY));
    CHECK(nmo_document_object_state(doc, camera, NMO_CID_3DENTITY));
    const float original_x = source->world_matrix[12];

    nmo_engine_t *engine = NULL;
    CHECK(nmo_document_edit_begin(doc, "in progress", &edit) == NMO_OK);
    CHECK(nmo_engine_create(doc, NULL, &engine) == NMO_ERR_INVALID_STATE);
    CHECK(!engine);
    nmo_document_edit_rollback(edit);
#ifdef NMO_HAS_CHECKPOINTS
    CHECK(nmo_engine_create_with_region(doc, NULL, 1, &engine) == NMO_ERR_NOMEM);
    CHECK(!engine);
    CHECK(nmo_document_edit_begin(doc, "failed creation released its read", &edit) == NMO_OK);
    nmo_document_edit_rollback(edit);
    CHECK(nmo_engine_create_with_region(doc, NULL, 32u << 20, &engine) == NMO_OK);
#else
    CHECK(nmo_engine_create(doc, NULL, &engine) == NMO_OK);
#endif
    CHECK(nmo_engine_start(engine, NMO_ENGINE_START_NONE) == NMO_OK);
    camera = nmo_engine_unique_entity_named(engine, "View");
    CHECK(camera && nmo_world_get(nmo_engine_world(engine), camera, NMO_CID_CAMERA));
    CHECK(!nmo_world_get_mut(nmo_engine_world(engine), camera, NMO_CID_CAMERA));
    CHECK(!nmo_world_get_mut(nmo_engine_world(engine), camera, NMO_CID_3DENTITY));
    nmo_engine_t *reader = NULL;
    CHECK(nmo_engine_create(doc, NULL, &reader) == NMO_OK);
    CHECK(nmo_document_edit_begin(doc, "two readers", &edit) == NMO_ERR_INVALID_STATE);
    CHECK(!edit);
    nmo_engine_destroy(reader);
    CHECK(nmo_document_edit_begin(doc, "one reader", &edit) == NMO_ERR_INVALID_STATE);
    CHECK(nmo_document_save_file(doc, argv[1], NULL) == NMO_ERR_INVALID_STATE);
    id = nmo_engine_unique_entity_named(engine, "Subject");
    CHECK(id != 0);
    float m[16];
    CHECK(nmo_engine_entity_world_matrix(engine, id, m));
    m[12] = 44.5f;
    CHECK(nmo_engine_set_entity_world_matrix(engine, id, m, false) == NMO_OK);
    CHECK(check_position(engine, id, 44.5f) == 0);
    CHECK(source->world_matrix[12] == original_x);
    CHECK(!nmo_world_get_mut(nmo_engine_world(engine), id, NMO_CID_3DENTITY));
    CHECK(nmo_engine_step(engine, 16) == NMO_OK);
    CHECK(nmo_engine_frame(engine) == 1);
    CHECK(check_position(engine, id, 44.5f) == 0);
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *image = NULL;
    CHECK(nmo_engine_checkpoint_capture(engine, 0, &image) == NMO_OK);
    m[12] = 123.25f;
    CHECK(nmo_engine_set_entity_world_matrix(engine, id, m, false) == NMO_OK);
    CHECK(nmo_engine_step(engine, 16) == NMO_OK);
    CHECK(check_position(engine, id, 123.25f) == 0);
    CHECK(nmo_engine_checkpoint_restore(engine, image) == NMO_OK);
    nmo_engine_checkpoint_destroy(image);
    CHECK(nmo_engine_frame(engine) == 1);
    CHECK(nmo_engine_step(engine, 16) == NMO_OK);
    CHECK(check_position(engine, id, 44.5f) == 0);
#endif
    nmo_document_t *exported = NULL;
    CHECK(nmo_engine_export_document(engine, NULL, &exported, NULL) == NMO_OK);
    nmo_engine_destroy(engine);
    CHECK(nmo_document_edit_begin(doc, "released", &edit) == NMO_OK);
    nmo_document_edit_rollback(edit);
    CHECK(nmo_document_save_file(exported, argv[1], NULL) == NMO_OK);
    nmo_document_release(exported);
    CHECK(nmo_document_load_file(ctx, argv[1], NULL, &exported) == NMO_OK);
    CHECK(remove(argv[1]) == 0);
    CHECK(nmo_engine_create(exported, NULL, &engine) == NMO_OK);
    nmo_document_release(exported); /* The engine keeps the last read reference. */
    id = nmo_engine_unique_entity_named(engine, "Subject");
    CHECK(check_position(engine, id, 44.5f) == 0);
    nmo_engine_destroy(engine);
    nmo_document_release(doc);
    nmo_context_release(ctx);
    return 0;
}

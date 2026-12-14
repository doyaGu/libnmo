/**
 * @file test_object_state_create.c
 * @brief A new object's default state without a document: the state a
 *        document's create makes, for every class with a type.
 */

#include "../test_framework.h"
#include "core/nmo_arena.h"
#include "document/nmo_document.h"
#include "document/nmo_document_edit.h"
#include "object/nmo_object_edit.h"
#include "document/nmo_object_state_copy.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_object.h"
#include "object/nmo_class_ids.h"
#include "object/builtin/nmo_texture_schemas.h"
#include "object/nmo_context.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_serialize_context.h"
#include "type/nmo_type_system.h"

#include <stdlib.h>
#include <string.h>

/* The words the type writes for `state` in file mode; false when it writes none */
static bool serialized(const nmo_type_descriptor_t *type, const void *state, nmo_arena_t *arena,
                       nmo_object_repository_t *repo, const uint32_t **out_words, size_t *out_count)
{
    if (type->vtable == NULL || type->vtable->serialize == NULL) return false;
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    if (chunk == NULL || nmo_chunk_start_write(chunk) != NMO_OK) return false;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_serialize_context_t context =
        nmo_serialize_context_create(arena, repo, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    if (type->vtable->serialize(state, chunk, type, &context) != NMO_OK) return false;
    nmo_chunk_close(chunk);
    *out_words = (const uint32_t *)chunk->data.data;
    *out_count = chunk->data.count;
    return true;
}

/* Every class with a state: made in an arena, it equals, hashes and writes as the state a
   document makes for a new object of the class */
TEST(object_state_create, makes_the_state_a_document_makes)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    const nmo_type_registry_t *types = nmo_context_get_type_registry(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(document, "create every class", &edit));
    nmo_object_repository_t *repo = (nmo_object_repository_t *)nmo_document_get_repository(document);
    size_t classes = 0, written = 0;
    for (nmo_class_id_t cid = 1; cid <= NMO_CID_MAXCLASSID; cid++) {
        nmo_object_id_t id = 0;
        nmo_object_create_desc_t desc = {.class_id = cid, .name = "", .type_guid = NMO_GUID_NULL};
        if (nmo_object_edit_create(edit, &desc, &id) != NMO_OK || id == 0) {
            continue;
        }
        const nmo_object_t *made = nmo_object_repository_find_by_id(repo, id);
        ASSERT_NOT_NULL(made);
        const nmo_type_descriptor_t *type = nmo_type_registry_find_by_class_id_inherited(types, cid);
        nmo_arena_t *arena = nmo_object_state_arena_create(NULL, 0);
        ASSERT_NOT_NULL(arena);
        void *state = calloc(1, made->state_size + 1u);
        ASSERT_NOT_NULL(state);
        nmo_status_t status = nmo_object_state_create(types, cid, arena, state, made->state_size);
        if (made->state == NULL) {
            ASSERT_EQ(NMO_ERR_NOT_FOUND, status);
        } else {
            ASSERT_EQ(NMO_OK, status);
            ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
                      nmo_object_state_create(types, cid, arena, state, made->state_size - 1u));
            if (type->vtable != NULL && type->vtable->equals != NULL) {
                ASSERT_TRUE(type->vtable->equals(made->state, state));
            }
            if (type->vtable != NULL && type->vtable->hash != NULL) {
                ASSERT_EQ(type->vtable->hash(made->state), type->vtable->hash(state));
            }
            const uint32_t *expected = NULL, *words = NULL;
            size_t expected_count = 0, count = 0;
            if (serialized(type, made->state, arena, repo, &expected, &expected_count)) {
                ASSERT_TRUE(serialized(type, state, arena, repo, &words, &count));
                ASSERT_EQ(expected_count, count);
                ASSERT_TRUE(count == 0 || memcmp(expected, words, count * sizeof(*words)) == 0);
                written++;
            }
            nmo_object_t released = {.class_id = cid, .state = state, .state_size = made->state_size};
            nmo_object_state_release(types, &released);
            classes++;
        }
        free(state);
        nmo_arena_destroy(arena);
    }
    printf("  classes=%zu written=%zu\n", classes, written);
    ASSERT_GT(classes, (size_t)40);
    ASSERT_GT(written, (size_t)30);
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    nmo_document_release(document);
    nmo_context_release(ctx);
}

/* A data array's columns grow from the arena's allocator; a class without a type has no state */
TEST(object_state_create, refuses_what_it_cannot_make)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    const nmo_type_registry_t *types = nmo_context_get_type_registry(ctx);
    nmo_arena_t *arena = nmo_object_state_arena_create(NULL, 0);
    ASSERT_NOT_NULL(arena);
    unsigned char state[16];
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_object_state_create(NULL, NMO_CID_GROUP, arena, state, 16));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_object_state_create(types, NMO_CID_GROUP, NULL, state, 16));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_object_state_create(types, NMO_CID_GROUP, arena, NULL, 16));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_object_state_create(types, 0, arena, state, sizeof(state)));
    nmo_arena_destroy(arena);
    nmo_context_release(ctx);
}

static nmo_object_id_t keep_texture_id(void *unused, nmo_object_id_t id) {
    (void)unused;
    return id;
}

TEST(object_state_create, shares_only_immutable_texture_bytes) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    const nmo_type_registry_t *types = nmo_context_get_type_registry(ctx);
    nmo_arena_t *arena = nmo_object_state_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    nmo_texture_state_t source;
    ASSERT_EQ(NMO_OK, nmo_texture_vtable.create(&source, NULL, NULL));
    uint8_t bytes[] = {1, 2};
    nmo_texture_reader_slot_t reader = {.data = bytes, .data_size = 2,
                                        .alpha_plane = bytes, .alpha_plane_size = 2};
    nmo_texture_raw_slot_t raw = {.blue_data = bytes, .blue_size = 2};
    nmo_texture_bitmap2_slot_t bitmap = {.buffer = bytes, .buffer_size = 2};
    source.slot_count = 1;
    source.reader_slots = &reader;
    source.raw_slots = &raw;
    source.bitmap2_slots = &bitmap;
    nmo_object_t obj = {.class_id = NMO_CID_TEXTURE, .state = &source, .state_size = sizeof(source)};
    for (int share = 1; share >= 0; --share) {
        nmo_texture_state_t copy = {0};
        ASSERT_EQ(NMO_OK, nmo_object_state_copy(types, &obj, arena, keep_texture_id, NULL,
                    share ? NMO_OBJECT_STATE_COPY_SHARE : 0, &copy, sizeof(copy)));
        ASSERT_TRUE(copy.reader_slots != &reader && copy.raw_slots != &raw &&
                    copy.bitmap2_slots != &bitmap);
        ASSERT_EQ(share, copy.reader_slots[0].data == bytes);
        ASSERT_EQ(share, copy.reader_slots[0].alpha_plane == bytes);
        ASSERT_EQ(share, copy.raw_slots[0].blue_data == bytes);
        ASSERT_EQ(share, copy.bitmap2_slots[0].buffer == bytes);
        copy.reader_slots[0].data = NULL;
        ASSERT_TRUE(reader.data == bytes);
        nmo_object_t result = obj;
        result.state = &copy;
        nmo_object_state_release(types, &result);
    }
    source.reader_slots = NULL;
    source.raw_slots = NULL;
    source.bitmap2_slots = NULL;
    nmo_texture_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(arena);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(object_state_create, shares_only_immutable_texture_bytes);
    REGISTER_TEST(object_state_create, makes_the_state_a_document_makes);
    REGISTER_TEST(object_state_create, refuses_what_it_cannot_make);
TEST_MAIN_END()

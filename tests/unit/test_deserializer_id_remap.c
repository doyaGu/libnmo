/**
 * @file test_deserializer_id_remap.c
 * @brief Test suite for load session and ID remapping (Phase 7.2 and 7.3)
 */

#include "test_framework.h"
#include "../../src/document/nmo_id_mapping.h"
#include "../../src/document/nmo_serializer.h"
#include "format/nmo_id_remap.h"
#include "core/nmo_arena.h"
#include "object/nmo_object_repository.h"
#include "format/nmo_object.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static nmo_id_remap_t *test_build_format_remap_table(nmo_id_mapping_t *mapping) {
    if (mapping == NULL) {
        return NULL;
    }

    nmo_object_id_t *file_indices = NULL;
    nmo_object_id_t *runtime_ids = NULL;
    size_t count = 0;
    int result = nmo_id_mapping_get_all(mapping, &file_indices, &runtime_ids, &count);
    if (result != NMO_OK || count == 0) {
        return NULL;
    }

    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    if (arena == NULL) {
        return NULL;
    }

    nmo_id_remap_t *remap = nmo_id_remap_create(arena);
    if (remap == NULL) {
        nmo_arena_destroy(arena);
        return NULL;
    }

    for (size_t i = 0; i < count; i++) {
        if (nmo_id_remap_add(remap, file_indices[i], runtime_ids[i]) != NMO_OK) {
            nmo_arena_destroy(arena);
            return NULL;
        }
    }

    return remap;
}

static void test_destroy_format_remap_table(nmo_id_remap_t *table) {
    if (table != NULL) {
        nmo_arena_destroy(table->arena);
    }
}

/**
 * Test basic load document creation and destruction
 */
TEST(load_document_id_remap, create_destroy) {
    nmo_allocator_t allocator = nmo_allocator_default();

    nmo_object_repository_t* repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_id_mapping_t* document = nmo_id_mapping_create(repo, 100);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t id_base = nmo_id_mapping_get_id_base(document);
    ASSERT_EQ(1, id_base);

    nmo_object_id_t max_saved = nmo_id_mapping_get_max_saved_id(document);
    ASSERT_EQ(100, max_saved);

    nmo_id_mapping_destroy(document);
    nmo_object_repository_destroy(repo);
}

/**
 * Test load document with existing objects
 */
TEST(load_document_id_remap, with_existing_objects) {
    nmo_allocator_t allocator = nmo_allocator_default();

    nmo_object_repository_t* repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    /* Add some existing objects */
    for (int i = 1; i <= 5; i++) {
        nmo_object_t* obj = nmo_object_create(&allocator, (nmo_object_id_t)i, 0x00000001);
        ASSERT_NOT_NULL(obj);
        ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &obj));
    }

    /* Start load document */
    nmo_id_mapping_t* document = nmo_id_mapping_create(repo, 50);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t id_base = nmo_id_mapping_get_id_base(document);
    ASSERT_EQ(6, id_base);

    nmo_id_mapping_destroy(document);
    nmo_object_repository_destroy(repo);
}

/**
 * Test registering objects in load document
 */
TEST(load_document_id_remap, register_objects) {
    nmo_allocator_t allocator = nmo_allocator_default();

    nmo_object_repository_t* repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_id_mapping_t* document = nmo_id_mapping_create(repo, 10);
    ASSERT_NOT_NULL(document);

    /* Create and register objects */
    for (int i = 0; i < 10; i++) {
        nmo_object_t* obj = nmo_object_create(&allocator, (nmo_object_id_t)(100 + i), 0x00000001);
        ASSERT_NOT_NULL(obj);
        nmo_object_t *repo_obj = obj;
        ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &obj));

        /* Register with file object index */
        int result = nmo_id_mapping_register(document, repo_obj, (nmo_object_id_t)i);
        ASSERT_EQ(NMO_OK, result);
    }

    /* Try to register duplicate - should fail */
    nmo_object_t* dup_obj = nmo_object_create(&allocator, 999, 0x00000001);
    ASSERT_NOT_NULL(dup_obj);

    int result = nmo_id_mapping_register(document, dup_obj, 0);  // Duplicate file index 0
    ASSERT_EQ(NMO_ERR_INVALID_STATE, result);

    nmo_object_destroy(dup_obj);

    nmo_id_mapping_destroy(document);
    nmo_object_repository_destroy(repo);
}

/* File indices index an array; indices past it go to a hash table, and both
 * answer lookups and the full listing. */
TEST(load_document_id_remap, register_far_and_near_file_indices) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);
    nmo_id_mapping_t *document = nmo_id_mapping_create(repo, 10);
    ASSERT_NOT_NULL(document);

    const nmo_object_id_t indices[] = {0u, 3000u, 1u << 25};
    for (size_t i = 0; i < 3; i++) {
        nmo_object_t *obj = nmo_object_create(&allocator, (nmo_object_id_t)(200 + i), 0x00000001);
        ASSERT_NOT_NULL(obj);
        nmo_object_t *repo_obj = obj;
        ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &obj));
        ASSERT_EQ(NMO_OK, nmo_id_mapping_register(document, repo_obj, indices[i]));
        ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_id_mapping_register(document, repo_obj, indices[i]));
    }
    for (size_t i = 0; i < 3; i++) {
        nmo_object_id_t runtime_id = 0;
        ASSERT_EQ(NMO_OK, nmo_id_mapping_get_runtime_id(document, indices[i], &runtime_id));
        ASSERT_EQ((nmo_object_id_t)(200 + i), runtime_id);
    }
    nmo_object_id_t missing = 0;
    ASSERT_NE(NMO_OK, nmo_id_mapping_get_runtime_id(document, 2u, &missing));
    ASSERT_NE(NMO_OK, nmo_id_mapping_get_runtime_id(document, (1u << 25) + 1u, &missing));

    nmo_object_id_t *file_ids = NULL;
    nmo_object_id_t *runtime_ids = NULL;
    size_t count = 0;
    ASSERT_EQ(NMO_OK, nmo_id_mapping_get_all(document, &file_ids, &runtime_ids, &count));
    ASSERT_EQ((size_t)3, count);

    nmo_id_mapping_destroy(document);
    nmo_object_repository_destroy(repo);
}

/**
 * Test building remap table from load document
 */
TEST(load_document_id_remap, build_remap_table) {
    nmo_allocator_t allocator = nmo_allocator_default();

    nmo_object_repository_t* repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_id_mapping_t* document = nmo_id_mapping_create(repo, 5);
    ASSERT_NOT_NULL(document);

    /* Register objects */
    for (int i = 0; i < 5; i++) {
        nmo_object_t* obj = nmo_object_create(&allocator, (nmo_object_id_t)(100 + i), 0x00000001);
        ASSERT_NOT_NULL(obj);
        nmo_object_t *repo_obj = obj;
        ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &obj));

        nmo_id_mapping_register(document, repo_obj, (nmo_object_id_t)i);  // File object indices: 0-4
    }

    /* Build remap table */
    nmo_id_remap_t* table = test_build_format_remap_table(document);
    ASSERT_NOT_NULL(table);

    size_t count = nmo_id_remap_get_count(table);
    ASSERT_EQ(5, count);

    /* Test lookups */
    for (int i = 0; i < 5; i++) {
        nmo_object_id_t file_id = (nmo_object_id_t)i;
        nmo_object_id_t runtime_id;

        int result = nmo_id_remap_lookup_id(table, file_id, &runtime_id);
        ASSERT_EQ(NMO_OK, result);
        ASSERT_EQ((nmo_object_id_t)(100 + i), runtime_id);
    }

    /* Test lookup of non-existent ID */
    nmo_object_id_t runtime_id;
    int result = nmo_id_remap_lookup_id(table, 999, &runtime_id);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, result);

    test_destroy_format_remap_table(table);
    nmo_id_mapping_destroy(document);
    nmo_object_repository_destroy(repo);
}

/**
 * Test remap table iteration
 */
TEST(load_document_id_remap, remap_table_iteration) {
    nmo_allocator_t allocator = nmo_allocator_default();

    nmo_object_repository_t* repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_id_mapping_t* document = nmo_id_mapping_create(repo, 3);
    ASSERT_NOT_NULL(document);

    /* Register objects */
    for (int i = 0; i < 3; i++) {
        nmo_object_t* obj = nmo_object_create(&allocator, (nmo_object_id_t)(50 + i), 0x00000001);
        ASSERT_NOT_NULL(obj);
        nmo_object_t *repo_obj = obj;
        ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &obj));
        nmo_id_mapping_register(document, repo_obj, (nmo_object_id_t)i);
    }

    nmo_id_remap_t* table = test_build_format_remap_table(document);
    ASSERT_NOT_NULL(table);

    /* Iterate through entries and verify all exist */
    size_t count = nmo_id_remap_get_count(table);
    int found[3] = {0, 0, 0};  // Track which file indices we've seen

    for (size_t i = 0; i < count; i++) {
        const nmo_id_remap_entry_t* entry = &table->entries[i];
        ASSERT_NOT_NULL(entry);

        /* Verify it's one of our expected entries */
        ASSERT_TRUE(entry->old_id < 3);
        ASSERT_EQ((nmo_object_id_t)(50 + entry->old_id), entry->new_id);

        /* Mark as found */
        found[entry->old_id] = 1;
    }

    /* Verify all entries were found */
    for (int i = 0; i < 3; i++) {
        ASSERT_EQ(1, found[i]);
    }

    /* Test out of bounds */
    const nmo_id_remap_entry_t* entry = (999 < table->count) ? &table->entries[999] : NULL;
    ASSERT_NULL(entry);

    test_destroy_format_remap_table(table);
    nmo_id_mapping_destroy(document);
    nmo_object_repository_destroy(repo);
}

/**
 * Test ID remap plan creation for save
 */
TEST(load_document_id_remap, id_remap_plan_create) {
    nmo_allocator_t allocator = nmo_allocator_default();

    nmo_object_repository_t* repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    /* Create objects */
    nmo_object_t* objects[5];
    for (int i = 0; i < 5; i++) {
        objects[i] = nmo_object_create(&allocator, (nmo_object_id_t)(200 + i), 0x00000001);
        ASSERT_NOT_NULL(objects[i]);
        nmo_object_t *repo_obj = objects[i];
        ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &objects[i]));
        objects[i] = repo_obj;
    }

    /* Create remap plan */
    nmo_save_id_remap_plan_t* plan = nmo_save_id_remap_plan_create(repo, (nmo_object_t**)objects, 5);
    ASSERT_NOT_NULL(plan);

    size_t remapped_count = nmo_save_id_remap_plan_get_remapped_count(plan);
    ASSERT_EQ(5, remapped_count);

    /* Test lookups - runtime IDs should map to sequential file IDs (1-5) */
    for (int i = 0; i < 5; i++) {
        nmo_object_id_t runtime_id = (nmo_object_id_t)(200 + i);
        nmo_object_id_t file_id;

        nmo_id_remap_t* plan_table = nmo_save_id_remap_plan_get_table(plan);
        int result = nmo_id_remap_lookup_id(plan_table, runtime_id, &file_id);
        ASSERT_EQ(NMO_OK, result);
        ASSERT_EQ((nmo_object_id_t)(i + 1), file_id);  /* File IDs start from 1, not 0 */
    }

    nmo_save_id_remap_plan_destroy(plan);
    nmo_object_repository_destroy(repo);
}

/**
 * Test ID remap plan preserves existing file IDs and fills gaps
 */
TEST(load_document_id_remap, id_remap_plan_preserve_and_fill_gaps) {
    nmo_allocator_t allocator = nmo_allocator_default();

    nmo_object_repository_t* repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_object_t* objects[5];

    /*
     * Runtime IDs 300..304
     * Preserve file IDs for some objects and leave gaps:
     * - obj0: file_id = 1
     * - obj1: file_id = 3
     * - obj2: file_id = 0 (should get 2)
     * - obj3: file_id = 10
     * - obj4: file_id = 0 (should get 4)
     */
    for (int i = 0; i < 5; i++) {
        objects[i] = nmo_object_create(&allocator, (nmo_object_id_t)(300 + i), 0x00000001);
        ASSERT_NOT_NULL(objects[i]);
        nmo_object_t *repo_obj = objects[i];
        ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &objects[i]));
        objects[i] = repo_obj;
    }

    objects[0]->file_id = 1;
    objects[1]->file_id = 3;
    objects[3]->file_id = 10;

    nmo_save_id_remap_plan_t* plan = nmo_save_id_remap_plan_create(repo, (nmo_object_t**)objects, 5);
    ASSERT_NOT_NULL(plan);

    nmo_id_remap_t* table = nmo_save_id_remap_plan_get_table(plan);
    ASSERT_NOT_NULL(table);

    nmo_object_id_t file_id = 0;
    ASSERT_EQ(NMO_OK, nmo_id_remap_lookup_id(table, 300, &file_id));
    ASSERT_EQ(1, file_id);

    ASSERT_EQ(NMO_OK, nmo_id_remap_lookup_id(table, 301, &file_id));
    ASSERT_EQ(3, file_id);

    ASSERT_EQ(NMO_OK, nmo_id_remap_lookup_id(table, 302, &file_id));
    ASSERT_EQ(2, file_id);

    ASSERT_EQ(NMO_OK, nmo_id_remap_lookup_id(table, 303, &file_id));
    ASSERT_EQ(10, file_id);

    ASSERT_EQ(NMO_OK, nmo_id_remap_lookup_id(table, 304, &file_id));
    ASSERT_EQ(4, file_id);

    nmo_save_id_remap_plan_destroy(plan);
    nmo_object_repository_destroy(repo);
}

/**
 * Test ID remap plan rejects invalid inputs
 */
TEST(load_document_id_remap, id_remap_plan_invalid_inputs) {
    nmo_allocator_t allocator = nmo_allocator_default();

    nmo_object_repository_t* repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_object_t* objects[1] = {0};

    ASSERT_NULL(nmo_save_id_remap_plan_create(NULL, (nmo_object_t**)objects, 1));
    ASSERT_NULL(nmo_save_id_remap_plan_create(repo, NULL, 1));
    ASSERT_NULL(nmo_save_id_remap_plan_create(repo, (nmo_object_t**)objects, 0));

    nmo_object_repository_destroy(repo);
}

/**
 * Test ID remap plan rejects duplicate preserved file IDs
 */
TEST(load_document_id_remap, id_remap_plan_rejects_duplicate_preserved_ids) {
    nmo_allocator_t allocator = nmo_allocator_default();

    nmo_object_repository_t* repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_object_t* objects[2];
    for (int i = 0; i < 2; i++) {
        objects[i] = nmo_object_create(&allocator, (nmo_object_id_t)(400 + i), 0x00000001);
        ASSERT_NOT_NULL(objects[i]);
        nmo_object_t *repo_obj = objects[i];
        ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &objects[i]));
        objects[i] = repo_obj;
    }

    objects[0]->file_id = 7;
    objects[1]->file_id = 7;

    ASSERT_NULL(nmo_save_id_remap_plan_create(repo, (nmo_object_t**)objects, 2));

    nmo_object_repository_destroy(repo);
}

/**
 * Test remap plan with large number of objects
 */
TEST(load_document_id_remap, remap_plan_large) {
    nmo_allocator_t allocator = nmo_allocator_default();

    nmo_object_repository_t* repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    /* Create 100 objects */
    const int count = 100;
    nmo_object_t** objects = (nmo_object_t**)malloc(count * sizeof(nmo_object_t*));
    ASSERT_NOT_NULL(objects);

    for (int i = 0; i < count; i++) {
        objects[i] = nmo_object_create(&allocator, (nmo_object_id_t)(1000 + i), 0x00000001);
        ASSERT_NOT_NULL(objects[i]);
        nmo_object_t *repo_obj = objects[i];
        ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &objects[i]));
        objects[i] = repo_obj;
    }

    /* Create remap plan */
    nmo_save_id_remap_plan_t* plan = nmo_save_id_remap_plan_create(repo, objects, count);
    ASSERT_NOT_NULL(plan);

    size_t remapped_count = nmo_save_id_remap_plan_get_remapped_count(plan);
    ASSERT_EQ((size_t)count, remapped_count);

    /* Verify all lookups work - file IDs are sequential starting from 1 */
    for (int i = 0; i < count; i++) {
        nmo_object_id_t runtime_id = (nmo_object_id_t)(1000 + i);
        nmo_object_id_t file_id;

        nmo_id_remap_t* plan_table = nmo_save_id_remap_plan_get_table(plan);
        int result = nmo_id_remap_lookup_id(plan_table, runtime_id, &file_id);
        ASSERT_EQ(NMO_OK, result);
        ASSERT_EQ((nmo_object_id_t)(i + 1), file_id);  /* File IDs start from 1 */
    }

    free(objects);
    nmo_save_id_remap_plan_destroy(plan);
    nmo_object_repository_destroy(repo);
}

/**
 * Test load document end
 */
TEST(load_document_id_remap, load_document_end) {
    nmo_allocator_t allocator = nmo_allocator_default();

    nmo_object_repository_t* repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_id_mapping_t* document = nmo_id_mapping_create(repo, 5);
    ASSERT_NOT_NULL(document);

    /* Register an object */
    nmo_object_t* obj = nmo_object_create(&allocator, 100, 0x00000001);
    ASSERT_NOT_NULL(obj);
    nmo_object_t *repo_obj = obj;
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &obj));

    int result = nmo_id_mapping_register(document, repo_obj, 0);
    ASSERT_EQ(NMO_OK, result);

    /* End document */
    result = nmo_id_mapping_end(document);
    ASSERT_EQ(NMO_OK, result);

    /* Try to register after end - should fail */
    nmo_object_t* obj2 = nmo_object_create(&allocator, 101, 0x00000001);
    ASSERT_NOT_NULL(obj2);

    result = nmo_id_mapping_register(document, obj2, 1);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, result);

    nmo_object_destroy(obj2);

    nmo_id_mapping_destroy(document);
    nmo_object_repository_destroy(repo);
}

TEST(load_document_id_remap, id_remap_plan_sparse_and_dense_ids) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    /* Mix sparse preserved IDs well beyond the dense bitset window with dense and gap-filled IDs. */
    const size_t count = 128;
    nmo_object_t **objects = (nmo_object_t **)malloc(count * sizeof(nmo_object_t *));
    ASSERT_NOT_NULL(objects);
    for (size_t i = 0; i < count; i++) {
        objects[i] = nmo_object_create(&allocator, (nmo_object_id_t)(1000u + i), 0x00000001);
        ASSERT_NOT_NULL(objects[i]);
        nmo_object_t *repo_obj = objects[i];
        ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &objects[i]));
        objects[i] = repo_obj;
    }

    objects[0]->file_id = 1u;
    objects[1]->file_id = 3u;
    objects[2]->file_id = 5000000u;
    objects[3]->file_id = 4000000000u;

    nmo_save_id_remap_plan_t *plan = nmo_save_id_remap_plan_create(repo, objects, count);
    ASSERT_NOT_NULL(plan);
    ASSERT_EQ(count, nmo_save_id_remap_plan_get_remapped_count(plan));

    nmo_id_remap_t *table = nmo_save_id_remap_plan_get_table(plan);
    nmo_object_id_t fid = 0;
    ASSERT_EQ(NMO_OK, nmo_id_remap_lookup_id(table, 1000u, &fid));
    ASSERT_EQ(1u, fid);
    ASSERT_EQ(NMO_OK, nmo_id_remap_lookup_id(table, 1001u, &fid));
    ASSERT_EQ(3u, fid);
    ASSERT_EQ(NMO_OK, nmo_id_remap_lookup_id(table, 1002u, &fid));
    ASSERT_EQ(5000000u, fid);
    ASSERT_EQ(NMO_OK, nmo_id_remap_lookup_id(table, 1003u, &fid));
    ASSERT_EQ(4000000000u, fid);
    /* First gap-filled object gets 2, next skips 3 and gets 4. */
    ASSERT_EQ(NMO_OK, nmo_id_remap_lookup_id(table, 1004u, &fid));
    ASSERT_EQ(2u, fid);
    ASSERT_EQ(NMO_OK, nmo_id_remap_lookup_id(table, 1005u, &fid));
    ASSERT_EQ(4u, fid);

    nmo_save_id_remap_plan_destroy(plan);

    /* Duplicate sparse preserved ID must be rejected. */
    objects[4]->file_id = 4000000000u;
    ASSERT_NULL(nmo_save_id_remap_plan_create(repo, objects, count));

    free(objects);
    nmo_object_repository_destroy(repo);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(load_document_id_remap, create_destroy);
    REGISTER_TEST(load_document_id_remap, with_existing_objects);
    REGISTER_TEST(load_document_id_remap, register_objects);
    REGISTER_TEST(load_document_id_remap, register_far_and_near_file_indices);
    REGISTER_TEST(load_document_id_remap, build_remap_table);
    REGISTER_TEST(load_document_id_remap, remap_table_iteration);
    REGISTER_TEST(load_document_id_remap, id_remap_plan_create);
    REGISTER_TEST(load_document_id_remap, id_remap_plan_preserve_and_fill_gaps);
    REGISTER_TEST(load_document_id_remap, id_remap_plan_invalid_inputs);
    REGISTER_TEST(load_document_id_remap, id_remap_plan_rejects_duplicate_preserved_ids);
    REGISTER_TEST(load_document_id_remap, remap_plan_large);
    REGISTER_TEST(load_document_id_remap, load_document_end);
    REGISTER_TEST(load_document_id_remap, id_remap_plan_sparse_and_dense_ids);
TEST_MAIN_END()

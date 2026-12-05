/**
 * @file test_object_index.c
 * @brief Unit tests for object indexing system (Phase 5)
 */

#include "test_framework.h"
#include "object/nmo_object_index.h"
#include "object/nmo_object_repository.h"
#include "format/nmo_object.h"
#include "core/nmo_allocator.h"
#include "core/nmo_arena.h"
#include "core/nmo_guid.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

/* Test fixture */
typedef struct test_fixture {
    nmo_arena_t *arena;
    nmo_allocator_t allocator;
    nmo_object_repository_t *repo;
    nmo_object_index_t *index;
} test_fixture_t;

typedef struct fail_at_allocator_state {
    size_t allocation_count;
    size_t fail_at;
} fail_at_allocator_state_t;

static void *fail_at_alloc(void *user_data, size_t size, size_t alignment) {
    fail_at_allocator_state_t *state =
        (fail_at_allocator_state_t *)user_data;
    size_t allocation_index = state->allocation_count++;
    if (allocation_index == state->fail_at) {
        return NULL;
    }
    nmo_allocator_t allocator = nmo_allocator_default();
    return allocator.alloc(allocator.user_data, size, alignment);
}

static void fail_at_free(void *user_data, void *ptr) {
    (void)user_data;
    nmo_allocator_t allocator = nmo_allocator_default();
    allocator.free(allocator.user_data, ptr);
}

static test_fixture_t *setup_fixture(void) {
    test_fixture_t *fixture = (test_fixture_t *)malloc(sizeof(test_fixture_t));
    if (!fixture) return NULL;
    
    fixture->arena = nmo_arena_create(NULL, 0);
    if (!fixture->arena) {
        free(fixture);
        return NULL;
    }

    fixture->allocator = nmo_allocator_default();
    
    fixture->repo = nmo_object_repository_create(&fixture->allocator);
    if (!fixture->repo) {
        nmo_arena_destroy(fixture->arena);
        free(fixture);
        return NULL;
    }
    
    fixture->index = nmo_object_index_create(fixture->repo, fixture->arena, NULL);
    if (!fixture->index) {
        nmo_object_repository_destroy(fixture->repo);
        nmo_arena_destroy(fixture->arena);
        free(fixture);
        return NULL;
    }
    
    return fixture;
}

static void teardown_fixture(test_fixture_t *fixture) {
    if (fixture) {
        nmo_object_index_destroy(fixture->index);
        nmo_object_repository_destroy(fixture->repo);
        nmo_arena_destroy(fixture->arena);
        free(fixture);
    }
}

/* Helper: Create test object */
static nmo_object_t *create_test_object(
    test_fixture_t *f,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const char *name
) {
    nmo_object_t *obj = nmo_object_create(&f->allocator, id, class_id);
    if (!obj) return NULL;
    
    if (name) {
        nmo_object_set_name(obj, name);
    }

    nmo_object_t *repo_obj = obj;
    if (nmo_object_repository_add(f->repo, &obj) != NMO_OK) {
        nmo_object_destroy(obj);
        return NULL;
    }
    return repo_obj;
}

/* ==================== Tests ==================== */

/**
 * Test: Basic index creation and destruction
 */
TEST(object_index, create_destroy) {
    test_fixture_t *f = setup_fixture();
    ASSERT_NOT_NULL(f);
    ASSERT_NOT_NULL(f->index);
    
    teardown_fixture(f);
}

/**
 * Test: Class ID indexing
 */
TEST(object_index, class_index) {
    test_fixture_t *f = setup_fixture();
    ASSERT_NOT_NULL(f);
    
    /* Create test objects with different classes */
    create_test_object(f, 1, 100, "Object1");
    create_test_object(f, 2, 100, "Object2");
    create_test_object(f, 3, 200, "Object3");
    create_test_object(f, 4, 100, "Object4");
    create_test_object(f, 5, 300, "Object5");
    
    /* Build class index */
    int result = nmo_object_index_build(f->index, NMO_INDEX_BUILD_CLASS);
    ASSERT_EQ(NMO_OK, result);
    
    /* Verify class index is built */
    ASSERT_TRUE(nmo_object_index_has_class_index(f->index));
    
    /* Query by class ID */
    size_t count;
    nmo_object_t **objects;
    
    objects = nmo_object_index_get_by_class(f->index, 100, &count);
    ASSERT_NOT_NULL(objects);
    ASSERT_EQ(3, count);
    
    objects = nmo_object_index_get_by_class(f->index, 200, &count);
    ASSERT_NOT_NULL(objects);
    ASSERT_EQ(1, count);
    
    objects = nmo_object_index_get_by_class(f->index, 300, &count);
    ASSERT_NOT_NULL(objects);
    ASSERT_EQ(1, count);
    
    /* Query non-existent class */
    objects = nmo_object_index_get_by_class(f->index, 999, &count);
    ASSERT_NULL(objects);
    ASSERT_EQ(0, count);
    
    /* Test count_by_class */
    count = nmo_object_index_count_by_class(f->index, 100);
    ASSERT_EQ(3, count);
    
    teardown_fixture(f);
}

/**
 * Test: Name indexing
 */
TEST(object_index, name_index) {
    test_fixture_t *f = setup_fixture();
    ASSERT_NOT_NULL(f);
    
    /* Create test objects with names */
    create_test_object(f, 1, 100, "Alice");
    create_test_object(f, 2, 200, "Bob");
    create_test_object(f, 3, 100, "Alice");  /* Duplicate name, different class */
    create_test_object(f, 4, 300, "Charlie");
    create_test_object(f, 5, 100, NULL);     /* No name */
    
    /* Build name index */
    int result = nmo_object_index_build(f->index, NMO_INDEX_BUILD_NAME);
    ASSERT_EQ(NMO_OK, result);
    ASSERT_TRUE(nmo_object_index_has_name_index(f->index));
    
    /* Find by name (exact match) */
    nmo_object_t *obj = nmo_object_index_find_by_name(f->index, "Alice", 0);
    ASSERT_NOT_NULL(obj);
    ASSERT_EQ(1, obj->id);
    
    obj = nmo_object_index_find_by_name(f->index, "Bob", 0);
    ASSERT_NOT_NULL(obj);
    ASSERT_EQ(2, obj->id);
    
    /* Find by name with class filter */
    obj = nmo_object_index_find_by_name(f->index, "Alice", 100);
    ASSERT_NOT_NULL(obj);
    
    obj = nmo_object_index_find_by_name(f->index, "Alice", 999);
    ASSERT_NULL(obj);
    
    /* Get all objects with name */
    size_t count;
    nmo_object_t **objects = nmo_object_index_get_by_name_all(f->index, "Alice", 0, &count);
    ASSERT_NOT_NULL(objects);
    ASSERT_EQ(2, count);
    
    /* Case-insensitive search */
    obj = nmo_object_index_find_by_name_fuzzy(f->index, "alice", 0);
    ASSERT_NOT_NULL(obj);
    
    obj = nmo_object_index_find_by_name_fuzzy(f->index, "CHARLIE", 0);
    ASSERT_NOT_NULL(obj);
    
    /* Non-existent name */
    obj = nmo_object_index_find_by_name(f->index, "David", 0);
    ASSERT_NULL(obj);
    
    teardown_fixture(f);
}

/**
 * Test: GUID indexing
 */
TEST(object_index, guid_index) {
    test_fixture_t *f = setup_fixture();
    ASSERT_NOT_NULL(f);
    
    /* Create GUIDs */
    nmo_guid_t guid1 = {0x12345678, 0xABCD};
    nmo_guid_t guid2 = {0x87654321, 0xDCBA};
    nmo_guid_t guid3 = {0x12345678, 0xABCD};  /* Same as guid1 */
    
    /* Create objects with GUIDs */
    nmo_object_t *obj1 = create_test_object(f, 1, 100, "Obj1");
    obj1->type_guid = guid1;
    
    nmo_object_t *obj2 = create_test_object(f, 2, 200, "Obj2");
    obj2->type_guid = guid2;
    
    nmo_object_t *obj3 = create_test_object(f, 3, 100, "Obj3");
    obj3->type_guid = guid3;
    
    /* obj4 created but has null GUID - used for testing null GUID handling */
    create_test_object(f, 4, 300, "Obj4");
    
    /* Build GUID index */
    int result = nmo_object_index_build(f->index, NMO_INDEX_BUILD_GUID);
    ASSERT_EQ(NMO_OK, result);
    ASSERT_TRUE(nmo_object_index_has_guid_index(f->index));
    
    /* Find by GUID */
    nmo_object_t *obj = nmo_object_index_find_by_guid(f->index, guid1);
    ASSERT_NOT_NULL(obj);
    ASSERT_EQ(1, obj->id);
    
    obj = nmo_object_index_find_by_guid(f->index, guid2);
    ASSERT_NOT_NULL(obj);
    ASSERT_EQ(2, obj->id);
    
    /* Get all objects with same GUID */
    size_t count;
    nmo_object_t **objects = nmo_object_index_get_by_guid_all(f->index, guid1, &count);
    ASSERT_NOT_NULL(objects);
    ASSERT_EQ(2, count);
    
    /* Non-existent GUID */
    nmo_guid_t guid_invalid = {0xFFFFFFFF, 0xFFFF};
    obj = nmo_object_index_find_by_guid(f->index, guid_invalid);
    ASSERT_NULL(obj);
    
    teardown_fixture(f);
}

/**
 * Test: Incremental updates
 */
TEST(object_index, incremental_update) {
    test_fixture_t *f = setup_fixture();
    ASSERT_NOT_NULL(f);
    
    /* Create initial objects */
    create_test_object(f, 1, 100, "Obj1");
    create_test_object(f, 2, 200, "Obj2");
    
    /* Build indexes */
    nmo_object_index_build(f->index, NMO_INDEX_BUILD_ALL);
    
    /* Verify initial count */
    size_t count = nmo_object_index_count_by_class(f->index, 100);
    ASSERT_EQ(1, count);
    
    /* Add new object incrementally */
    nmo_object_t *obj3 = create_test_object(f, 3, 100, "Obj3");
    int result = nmo_object_index_add_object(f->index, obj3, NMO_INDEX_BUILD_ALL);
    ASSERT_EQ(NMO_OK, result);
    
    /* Verify updated count */
    count = nmo_object_index_count_by_class(f->index, 100);
    ASSERT_EQ(2, count);
    
    /* Remove object */
    result = nmo_object_index_remove_object(f->index, 1, NMO_INDEX_BUILD_ALL);
    ASSERT_EQ(NMO_OK, result);
    
    count = nmo_object_index_count_by_class(f->index, 100);
    ASSERT_EQ(1, count);
    
    teardown_fixture(f);
}

TEST(object_index, remove_clears_empty_entries) {
    test_fixture_t *f = setup_fixture();
    ASSERT_NOT_NULL(f);

    nmo_guid_t guid = {0x11111111, 0x2222};

    nmo_object_t *obj = create_test_object(f, 1, 100, "Solo");
    obj->type_guid = guid;

    nmo_object_index_build(f->index, NMO_INDEX_BUILD_ALL);
    nmo_object_repository_set_index(f->repo, f->index);

    int result = nmo_object_repository_remove(f->repo, obj->id);
    ASSERT_EQ(NMO_OK, result);

    size_t count = 0;
    nmo_object_t **objects = nmo_object_index_get_by_class(f->index, 100, &count);
    ASSERT_NULL(objects);
    ASSERT_EQ(0, count);

    objects = nmo_object_index_get_by_name_all(f->index, "Solo", 0, &count);
    ASSERT_NULL(objects);
    ASSERT_EQ(0, count);

    objects = nmo_object_index_get_by_guid_all(f->index, guid, &count);
    ASSERT_NULL(objects);
    ASSERT_EQ(0, count);

    ASSERT_NULL(nmo_object_index_find_by_name(f->index, "Solo", 0));
    ASSERT_NULL(nmo_object_index_find_by_guid(f->index, guid));

    teardown_fixture(f);
}

/* Two objects share a name and the first one leaves: the entry of the name must
 * not keep the name storage of the object that left as its key. */
TEST(object_index, a_shared_name_outlives_the_first_object_that_had_it) {
    test_fixture_t *f = setup_fixture();
    ASSERT_NOT_NULL(f);

    create_test_object(f, 1, 100, "Alice");
    create_test_object(f, 2, 100, "Alice");
    ASSERT_EQ(NMO_OK, nmo_object_index_build(f->index, NMO_INDEX_BUILD_NAME));
    nmo_object_repository_set_index(f->repo, f->index);

    nmo_object_t *taken = NULL;
    ASSERT_EQ(NMO_OK, nmo_object_repository_take(f->repo, 1, &taken));
    ASSERT_NOT_NULL(taken);
    nmo_object_destroy(taken);

    nmo_object_t *obj = nmo_object_index_find_by_name(f->index, "Alice", 0);
    ASSERT_NOT_NULL(obj);
    ASSERT_EQ(2, obj->id);

    ASSERT_EQ(NMO_OK, nmo_object_repository_remove(f->repo, 2));
    ASSERT_NULL(nmo_object_index_find_by_name(f->index, "Alice", 0));

    teardown_fixture(f);
}

TEST(object_index, a_shared_name_outlives_the_rename_of_the_first_object) {
    test_fixture_t *f = setup_fixture();
    ASSERT_NOT_NULL(f);

    create_test_object(f, 1, 100, "Alice");
    create_test_object(f, 2, 100, "Alice");
    ASSERT_EQ(NMO_OK, nmo_object_index_build(f->index, NMO_INDEX_BUILD_NAME));
    nmo_object_repository_set_index(f->repo, f->index);

    /* The rename frees the old name of object 1 and allocates the new one,
     * which the allocator is free to put where the old one was. */
    ASSERT_EQ(NMO_OK, nmo_object_repository_rename(f->repo, 1, "Bob"));

    nmo_object_t *obj = nmo_object_index_find_by_name(f->index, "Alice", 0);
    ASSERT_NOT_NULL(obj);
    ASSERT_EQ(2, obj->id);
    obj = nmo_object_index_find_by_name(f->index, "Bob", 0);
    ASSERT_NOT_NULL(obj);
    ASSERT_EQ(1, obj->id);

    size_t count = 0;
    ASSERT_NOT_NULL(nmo_object_index_get_by_name_all(f->index, "Alice", 0, &count));
    ASSERT_EQ(1, count);

    teardown_fixture(f);
}

TEST(object_index, repository_type_guid_update_refreshes_guid_index) {
    test_fixture_t *f = setup_fixture();
    ASSERT_NOT_NULL(f);

    nmo_guid_t old_guid = {0x11111111, 0x2222};
    nmo_guid_t new_guid = {0x33333333, 0x4444};

    nmo_object_t *obj = nmo_object_create(&f->allocator, 1, 100);
    ASSERT_NOT_NULL(obj);
    ASSERT_EQ(NMO_OK, nmo_object_set_name(obj, "GuidObject"));
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(obj, old_guid));
    nmo_object_t *repo_obj = obj;
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(f->repo, &obj));
    ASSERT_NULL(obj);

    ASSERT_EQ(NMO_OK, nmo_object_index_build(f->index, NMO_INDEX_BUILD_ALL));
    nmo_object_repository_set_index(f->repo, f->index);

    ASSERT_EQ(repo_obj, nmo_object_index_find_by_guid(f->index, old_guid));
    ASSERT_NULL(nmo_object_index_find_by_guid(f->index, new_guid));

    ASSERT_EQ(NMO_OK, nmo_object_repository_set_type_guid(f->repo, repo_obj->id, new_guid));

    ASSERT_NULL(nmo_object_index_find_by_guid(f->index, old_guid));
    ASSERT_EQ(repo_obj, nmo_object_index_find_by_guid(f->index, new_guid));

    teardown_fixture(f);
}

/**
 * Test: Index statistics
 */
TEST(object_index, statistics) {
    test_fixture_t *f = setup_fixture();
    ASSERT_NOT_NULL(f);
    
    /* Create test objects */
    create_test_object(f, 1, 100, "Obj1");
    create_test_object(f, 2, 100, "Obj2");
    create_test_object(f, 3, 200, "Obj3");
    
    /* Build all indexes */
    nmo_object_index_build(f->index, NMO_INDEX_BUILD_ALL);
    
    /* Get statistics */
    nmo_index_stats_t stats;
    int result = nmo_object_index_get_stats(f->index, &stats);
    ASSERT_EQ(NMO_OK, result);
    
    ASSERT_EQ(3, stats.total_objects);
    ASSERT_EQ(2, stats.class_index_entries);
    ASSERT_EQ(3, stats.name_index_entries);
    ASSERT_TRUE(stats.memory_usage > 0);
    
    (void)stats; // Suppress unused variable warning
    
    teardown_fixture(f);
}

TEST(object_index, active_flags) {
    test_fixture_t *f = setup_fixture();
    ASSERT_NOT_NULL(f);

    create_test_object(f, 1, 100, "Obj1");

    nmo_object_index_build(f->index, NMO_INDEX_BUILD_NAME);
    ASSERT_EQ(NMO_INDEX_BUILD_NAME, nmo_object_index_get_active_flags(f->index));

    nmo_object_index_build(f->index, NMO_INDEX_BUILD_CLASS);
    ASSERT_EQ(
        (uint32_t)(NMO_INDEX_BUILD_NAME | NMO_INDEX_BUILD_CLASS),
        nmo_object_index_get_active_flags(f->index));

    nmo_object_index_clear(f->index, NMO_INDEX_BUILD_NAME);
    ASSERT_EQ(NMO_INDEX_BUILD_CLASS, nmo_object_index_get_active_flags(f->index));

    teardown_fixture(f);
}

TEST(object_index, repository_add_rolls_back_partial_index_update) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);

    fail_at_allocator_state_t fail_state = {0, SIZE_MAX};
    nmo_allocator_t index_allocator = nmo_allocator_custom(
        fail_at_alloc, fail_at_free, &fail_state);
    nmo_object_index_t *index = nmo_object_index_create(
        repo, arena, &index_allocator);
    ASSERT_NOT_NULL(index);
    ASSERT_EQ(NMO_OK, nmo_object_index_build(index, NMO_INDEX_BUILD_ALL));
    nmo_object_repository_set_index(repo, index);

    nmo_object_t *object = nmo_object_create(&allocator, 77, 700);
    ASSERT_NOT_NULL(object);
    ASSERT_EQ(NMO_OK, nmo_object_set_name(object, "rollback-me"));
    object->file_id = 177;
    object->type_guid = (nmo_guid_t){0x12345678u, 0xabcdef01u};

    /* Class entry allocation succeeds; name entry allocation then fails. */
    fail_state.fail_at = fail_state.allocation_count + 2u;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_object_repository_add(repo, &object));
    ASSERT_NOT_NULL(object);
    ASSERT_EQ(0u, nmo_object_repository_get_count(repo));
    ASSERT_NULL(nmo_object_repository_find_by_id(repo, 77));
    ASSERT_NULL(nmo_object_repository_find_by_name(repo, "rollback-me"));
    ASSERT_NULL(nmo_object_repository_find_by_file_id(repo, 177));

    size_t count = 0;
    ASSERT_NULL(nmo_object_index_get_by_class(index, 700, &count));
    ASSERT_EQ(0u, count);
    ASSERT_NULL(nmo_object_index_get_by_name_all(
        index, "rollback-me", 0, &count));
    ASSERT_EQ(0u, count);
    ASSERT_NULL(nmo_object_index_get_by_guid_all(
        index, object->type_guid, &count));
    ASSERT_EQ(0u, count);

    nmo_object_destroy(object);
    nmo_object_repository_set_index(repo, NULL);
    nmo_object_index_destroy(index);
    nmo_object_repository_destroy(repo);
    nmo_arena_destroy(arena);
}

/**
 * Test: Rebuild indexes
 */
TEST(object_index, rebuild) {
    test_fixture_t *f = setup_fixture();
    ASSERT_NOT_NULL(f);
    
    /* Create initial objects */
    create_test_object(f, 1, 100, "Obj1");
    create_test_object(f, 2, 200, "Obj2");
    
    /* Build indexes */
    nmo_object_index_build(f->index, NMO_INDEX_BUILD_ALL);
    
    size_t count1 = nmo_object_index_count_by_class(f->index, 100);
    ASSERT_EQ(1, count1);
    
    /* Add more objects directly to repository (bypass index) */
    create_test_object(f, 3, 100, "Obj3");
    create_test_object(f, 4, 100, "Obj4");
    
    /* Count should still be old value */
    count1 = nmo_object_index_count_by_class(f->index, 100);
    ASSERT_EQ(1, count1);
    
    /* Rebuild index */
    int result = nmo_object_index_rebuild(f->index, NMO_INDEX_BUILD_ALL);
    ASSERT_EQ(NMO_OK, result);
    
    /* Count should now reflect new objects */
    count1 = nmo_object_index_count_by_class(f->index, 100);
    ASSERT_EQ(3, count1);
    
    teardown_fixture(f);
}

TEST(object_index, high_cardinality_remove_readd_and_repo_find_by_class) {
    test_fixture_t *f = setup_fixture();
    ASSERT_NOT_NULL(f);

    nmo_guid_t shared_guid = {0xCAFEBABEu, 0x12345678u};
    for (uint32_t i = 1u; i <= 128u; i++) {
        nmo_object_t *obj = create_test_object(f, i, 777u, "SharedHotName");
        ASSERT_NOT_NULL(obj);
        obj->type_guid = shared_guid;
    }

    ASSERT_EQ(NMO_OK, nmo_object_index_build(f->index, NMO_INDEX_BUILD_ALL));
    nmo_object_repository_set_index(f->repo, f->index);

    /* Query via repo find_by_class (delegates to attached class index into scratch_class),
     * then remove half the objects while iterating the returned snapshot slice. */
    size_t class_count = 0u;
    nmo_object_t **objs = nmo_object_repository_find_by_class(f->repo, 777u, &class_count);
    ASSERT_NOT_NULL(objs);
    ASSERT_EQ(128u, class_count);

    for (size_t i = 0u; i < class_count; i += 2u) {
        ASSERT_EQ(NMO_OK, nmo_object_repository_remove(f->repo, objs[i]->id));
    }
    ASSERT_EQ(64u, nmo_object_index_count_by_class(f->index, 777u));

    /* Rename remaining objects: only name index updates, class & GUID indexes stay intact. */
    ASSERT_EQ(NMO_OK, nmo_object_repository_rename(f->repo, 2u, "RenamedOne"));
    ASSERT_EQ(64u, nmo_object_index_count_by_class(f->index, 777u));
    size_t guid_count = 0u;
    ASSERT_NOT_NULL(nmo_object_index_get_by_guid_all(f->index, shared_guid, &guid_count));
    ASSERT_EQ(64u, guid_count);
    ASSERT_NOT_NULL(nmo_object_index_find_by_name(f->index, "RenamedOne", 777u));

    /* Re-add 32 objects while pos_map is active, then remove everything. */
    for (uint32_t i = 200u; i < 232u; i++) {
        nmo_object_t *obj = create_test_object(f, i, 777u, "SharedHotName");
        ASSERT_NOT_NULL(obj);
        ASSERT_EQ(NMO_OK, nmo_object_repository_set_type_guid(f->repo, i, shared_guid));
    }
    ASSERT_EQ(96u, nmo_object_index_count_by_class(f->index, 777u));

    objs = nmo_object_repository_find_by_class(f->repo, 777u, &class_count);
    ASSERT_NOT_NULL(objs);
    ASSERT_EQ(96u, class_count);
    for (size_t i = 0u; i < class_count; i++) {
        ASSERT_EQ(NMO_OK, nmo_object_repository_remove(f->repo, objs[i]->id));
    }
    ASSERT_EQ(0u, nmo_object_index_count_by_class(f->index, 777u));
    ASSERT_NULL(nmo_object_repository_find_by_class(f->repo, 777u, &class_count));
    ASSERT_EQ(0u, class_count);
    ASSERT_NULL(nmo_object_index_find_by_name(f->index, "SharedHotName", 0));
    ASSERT_NULL(nmo_object_index_find_by_guid(f->index, shared_guid));

    teardown_fixture(f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(object_index, create_destroy);
    REGISTER_TEST(object_index, class_index);
    REGISTER_TEST(object_index, name_index);
    REGISTER_TEST(object_index, guid_index);
    REGISTER_TEST(object_index, incremental_update);
    REGISTER_TEST(object_index, remove_clears_empty_entries);
    REGISTER_TEST(object_index, a_shared_name_outlives_the_first_object_that_had_it);
    REGISTER_TEST(object_index, a_shared_name_outlives_the_rename_of_the_first_object);
    REGISTER_TEST(object_index, repository_type_guid_update_refreshes_guid_index);
    REGISTER_TEST(object_index, statistics);
    REGISTER_TEST(object_index, active_flags);
    REGISTER_TEST(object_index, repository_add_rolls_back_partial_index_update);
    REGISTER_TEST(object_index, rebuild);
    REGISTER_TEST(object_index, high_cardinality_remove_readd_and_repo_find_by_class);
TEST_MAIN_END()

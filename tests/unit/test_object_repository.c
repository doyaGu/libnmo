/**
 * @file test_object_repository.c
 * @brief Comprehensive unit tests for object repository
 */

#include "test_framework.h"
#include "object/nmo_object_repository.h"
#include "format/nmo_object.h"
#include "core/nmo_allocator.h"
#include "core/nmo_error.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct fail_next_allocator_state {
    int fail_next;
} fail_next_allocator_state_t;

static void *fail_next_alloc(void *user_data, size_t size, size_t alignment) {
    fail_next_allocator_state_t *state = (fail_next_allocator_state_t *)user_data;
    if (state != NULL && state->fail_next) {
        state->fail_next = 0;
        return NULL;
    }
    (void)alignment;
    return malloc(size);
}

static void fail_next_free(void *user_data, void *ptr) {
    (void)user_data;
    free(ptr);
}

/* Helper to create a test object */
static nmo_object_t* create_test_object(const nmo_allocator_t *allocator,
                                        nmo_object_id_t id,
                                        const char* name,
                                        nmo_class_id_t class_id) {
    nmo_object_t* obj = nmo_object_create(allocator, id, class_id);
    if (obj == NULL) {
        return NULL;
    }

    if (name != NULL) {
        if (nmo_object_set_name(obj, name) != NMO_OK) {
            nmo_object_destroy(obj);
            return NULL;
        }
    }

    return obj;
}

TEST(object_repository, create_destroy) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);
    ASSERT_EQ(0, nmo_object_repository_get_count(repo));

    nmo_object_repository_destroy(repo);
}

TEST(object_repository, auto_assign_ids) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    /* Create objects with ID 0 - should auto-assign sequential IDs */
    nmo_object_t *obj1 = create_test_object(&allocator, 0, "Object1", 100);
    nmo_object_t *obj2 = create_test_object(&allocator, 0, "Object2", 100);
    nmo_object_t *obj3 = create_test_object(&allocator, 0, "Object3", 100);

    ASSERT_NOT_NULL(obj1);
    ASSERT_NOT_NULL(obj2);
    ASSERT_NOT_NULL(obj3);

    int result1 = nmo_object_repository_add(repo, &obj1);
    int result2 = nmo_object_repository_add(repo, &obj2);
    int result3 = nmo_object_repository_add(repo, &obj3);

    ASSERT_EQ(NMO_OK, result1);
    ASSERT_EQ(NMO_OK, result2);
    ASSERT_EQ(NMO_OK, result3);
    ASSERT_NULL(obj1);
    ASSERT_NULL(obj2);
    ASSERT_NULL(obj3);

    /* Verify sequential ID assignment */
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, 1));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, 2));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, 3));

    ASSERT_EQ(3, nmo_object_repository_get_count(repo));

    nmo_object_repository_destroy(repo);
}

TEST(object_repository, explicit_ids) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_object_t *obj1 = create_test_object(&allocator, 100, "Obj100", 200);
    nmo_object_t *obj2 = create_test_object(&allocator, 200, "Obj200", 200);

    int result1 = nmo_object_repository_add(repo, &obj1);
    int result2 = nmo_object_repository_add(repo, &obj2);

    ASSERT_EQ(NMO_OK, result1);
    ASSERT_EQ(NMO_OK, result2);
    ASSERT_NULL(obj1);
    ASSERT_NULL(obj2);

    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, 100));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, 200));

    nmo_object_repository_destroy(repo);
}

TEST(object_repository, auto_assign_follows_sparse_imported_ids) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_object_t *high = create_test_object(&allocator, 10, "High", 200);
    nmo_object_t *low = create_test_object(&allocator, 3, "Low", 200);
    nmo_object_t *created = create_test_object(&allocator, 0, "Created", 200);
    ASSERT_NOT_NULL(high);
    ASSERT_NOT_NULL(low);
    ASSERT_NOT_NULL(created);
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &high));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &low));
    ASSERT_EQ(NMO_OK, nmo_object_repository_remove(repo, 10));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &created));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, 11));
    ASSERT_NULL(nmo_object_repository_find_by_id(repo, 1));

    nmo_object_repository_destroy(repo);
}

TEST(object_repository, find_by_id) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_object_t *obj1 = create_test_object(&allocator, 42, "FindMe", 300);
    int result = nmo_object_repository_add(repo, &obj1);
    ASSERT_EQ(NMO_OK, result);

    nmo_object_t *found = nmo_object_repository_find_by_id(repo, 42);
    ASSERT_NOT_NULL(found);
    ASSERT_EQ(42, found->id);

    nmo_object_t *not_found = nmo_object_repository_find_by_id(repo, 999);
    ASSERT_NULL(not_found);

    nmo_object_repository_destroy(repo);
}

TEST(object_repository, find_by_name) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_object_t *obj1 = create_test_object(&allocator, 10, "Alice", 400);
    nmo_object_t *obj2 = create_test_object(&allocator, 20, "Bob", 400);

    nmo_object_repository_add(repo, &obj1);
    nmo_object_repository_add(repo, &obj2);

    nmo_object_t *found = nmo_object_repository_find_by_name(repo, "Alice");
    ASSERT_NOT_NULL(found);
    ASSERT_EQ(10, found->id);

    found = nmo_object_repository_find_by_name(repo, "Bob");
    ASSERT_NOT_NULL(found);
    ASSERT_EQ(20, found->id);

    nmo_object_t *not_found = nmo_object_repository_find_by_name(repo, "Charlie");
    ASSERT_NULL(not_found);

    nmo_object_repository_destroy(repo);
}

TEST(object_repository, find_by_class) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    /* Add objects with different classes */
    nmo_object_t *obj1 = create_test_object(&allocator, 1, "Type500_A", 500);
    nmo_object_t *obj2 = create_test_object(&allocator, 2, "Type500_B", 500);
    nmo_object_t *obj3 = create_test_object(&allocator, 3, "Type600", 600);

    nmo_object_repository_add(repo, &obj1);
    nmo_object_repository_add(repo, &obj2);
    nmo_object_repository_add(repo, &obj3);

    size_t count = 0;
    nmo_object_t **results = nmo_object_repository_find_by_class(repo, 500, &count);

    ASSERT_NOT_NULL(results);
    ASSERT_EQ(2, count);

    /* Verify both objects are present */
    int found_obj1 = 0, found_obj2 = 0;
    for (size_t i = 0; i < count; i++) {
        if (results[i] != NULL && results[i]->id == 1) found_obj1 = 1;
        if (results[i] != NULL && results[i]->id == 2) found_obj2 = 1;
    }
    ASSERT_TRUE(found_obj1 && found_obj2);

    /* Test class 600 */
    results = nmo_object_repository_find_by_class(repo, 600, &count);
    ASSERT_NOT_NULL(results);
    ASSERT_EQ(1, count);
    ASSERT_EQ(3, results[0]->id);

    /* Test non-existent class */
    results = nmo_object_repository_find_by_class(repo, 999, &count);
    ASSERT_NULL(results);
    ASSERT_EQ(0, count);

    nmo_object_repository_destroy(repo);
}

TEST(object_repository, remove_object) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_object_t *obj1 = create_test_object(&allocator, 10, "ToRemove", 700);
    nmo_object_t *obj2 = create_test_object(&allocator, 20, "ToKeep", 700);

    nmo_object_repository_add(repo, &obj1);
    nmo_object_repository_add(repo, &obj2);

    ASSERT_EQ(2, nmo_object_repository_get_count(repo));

    /* Remove obj1 */
    int result = nmo_object_repository_remove(repo, 10);
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(1, nmo_object_repository_get_count(repo));

    /* Verify obj1 is gone */
    nmo_object_t *found = nmo_object_repository_find_by_id(repo, 10);
    ASSERT_NULL(found);

    /* Verify obj2 is still there */
    found = nmo_object_repository_find_by_id(repo, 20);
    ASSERT_NOT_NULL(found);
    ASSERT_EQ(20, found->id);

    /* Try to remove non-existent object */
    result = nmo_object_repository_remove(repo, 999);
    ASSERT_NE(NMO_OK, result);

    nmo_object_repository_destroy(repo);
}

TEST(object_repository, take_object) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_object_t *obj = create_test_object(&allocator, 77, "TakeMe", 701);
    ASSERT_NOT_NULL(obj);
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &obj));
    ASSERT_NULL(obj);

    nmo_object_t *taken = NULL;
    int result = nmo_object_repository_take(repo, 77, &taken);
    ASSERT_EQ(NMO_OK, result);
    ASSERT_NOT_NULL(taken);
    ASSERT_EQ(77, taken->id);
    ASSERT_EQ(0, nmo_object_repository_get_count(repo));
    ASSERT_NULL(nmo_object_repository_find_by_id(repo, 77));
    ASSERT_NULL(nmo_object_repository_find_by_name(repo, "TakeMe"));

    nmo_object_destroy(taken);

    taken = (nmo_object_t *)0x1;
    result = nmo_object_repository_take(repo, 999, &taken);
    ASSERT_NE(NMO_OK, result);
    ASSERT_NULL(taken);

    nmo_object_repository_destroy(repo);
}

TEST(object_repository, clear_repository) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    /* Add multiple objects */
    for (int i = 0; i < 10; i++) {
        char name[32];
        snprintf(name, sizeof(name), "Object%d", i);
        nmo_object_t *obj = create_test_object(&allocator, i + 1, name, 800);
        nmo_object_repository_add(repo, &obj);
    }

    ASSERT_EQ(10, nmo_object_repository_get_count(repo));

    /* Clear */
    int result = nmo_object_repository_clear(repo);
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(0, nmo_object_repository_get_count(repo));

    /* Verify objects are gone */
    nmo_object_t *found = nmo_object_repository_find_by_id(repo, 1);
    ASSERT_NULL(found);

    nmo_object_repository_destroy(repo);
}

TEST(object_repository, get_all_objects) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_object_t *obj1 = create_test_object(&allocator, 1, "One", 900);
    nmo_object_t *obj2 = create_test_object(&allocator, 2, "Two", 900);
    nmo_object_t *obj3 = create_test_object(&allocator, 3, "Three", 900);

    nmo_object_repository_add(repo, &obj1);
    nmo_object_repository_add(repo, &obj2);
    nmo_object_repository_add(repo, &obj3);

    size_t count = 0;
    nmo_object_t **all = nmo_object_repository_get_all(repo, &count);

    ASSERT_NOT_NULL(all);
    ASSERT_EQ(3, count);

    /* Verify all objects are present */
    int found1 = 0, found2 = 0, found3 = 0;
    for (size_t i = 0; i < count; i++) {
        if (all[i] != NULL && all[i]->id == 1) found1 = 1;
        if (all[i] != NULL && all[i]->id == 2) found2 = 1;
        if (all[i] != NULL && all[i]->id == 3) found3 = 1;
    }
    ASSERT_TRUE(found1 && found2 && found3);

    nmo_object_repository_destroy(repo);
}

TEST(object_repository, auto_assign_skips_existing_ids) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_object_t *obj1 = create_test_object(&allocator, 1, "First", 1000);
    nmo_object_t *obj2 = create_test_object(&allocator, 0, "Second", 1000);

    int result1 = nmo_object_repository_add(repo, &obj1);
    ASSERT_EQ(NMO_OK, result1);

    int result2 = nmo_object_repository_add(repo, &obj2);
    ASSERT_EQ(NMO_OK, result2);
    ASSERT_NULL(obj2);
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, 2));

    nmo_object_repository_destroy(repo);
}

TEST(object_repository, duplicate_name_handling) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_object_t *obj1 = create_test_object(&allocator, 10, "SameName", 1000);
    nmo_object_t *obj2 = create_test_object(&allocator, 20, "SameName", 1000);

    int result1 = nmo_object_repository_add(repo, &obj1);
    ASSERT_EQ(NMO_OK, result1);

    int result2 = nmo_object_repository_add(repo, &obj2);
    ASSERT_EQ(NMO_OK, result2);

    ASSERT_EQ(2, nmo_object_repository_get_count(repo));
    nmo_object_t *found = nmo_object_repository_find_by_name(repo, "SameName");
    ASSERT_NOT_NULL(found);
    ASSERT_TRUE(found->id == 10 || found->id == 20);

    int remove_result = nmo_object_repository_remove(repo, 20);
    ASSERT_EQ(NMO_OK, remove_result);
    ASSERT_EQ(1, nmo_object_repository_get_count(repo));

    found = nmo_object_repository_find_by_name(repo, "SameName");
    ASSERT_NOT_NULL(found);
    ASSERT_EQ(10, found->id);

    nmo_object_repository_destroy(repo);
}

TEST(object_repository, renaming_older_duplicate_keeps_name_index_valid) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_object_t *older = create_test_object(&allocator, 10, "SameName", 1000);
    nmo_object_t *newer = create_test_object(&allocator, 20, "SameName", 1000);
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &older));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &newer));

    ASSERT_EQ(NMO_OK, nmo_object_repository_rename(repo, 10, "Renamed"));
    nmo_object_t *same_name =
        nmo_object_repository_find_by_name(repo, "SameName");
    ASSERT_NOT_NULL(same_name);
    ASSERT_EQ(20, same_name->id);

    ASSERT_EQ(NMO_OK, nmo_object_repository_rename(repo, 10, "SameName"));
    same_name = nmo_object_repository_find_by_name(repo, "SameName");
    ASSERT_NOT_NULL(same_name);
    ASSERT_EQ(10, same_name->id);

    nmo_object_repository_destroy(repo);
}

TEST(object_repository, duplicate_id_handling) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_object_t *obj1 = create_test_object(&allocator, 42, "First", 1000);
    nmo_object_t *obj2 = create_test_object(&allocator, 42, "Duplicate", 1000);

    int result1 = nmo_object_repository_add(repo, &obj1);
    ASSERT_EQ(NMO_OK, result1);
    ASSERT_NULL(obj1);

    int result2 = nmo_object_repository_add(repo, &obj2);
    ASSERT_NE(NMO_OK, result2);
    ASSERT_NOT_NULL(obj2);

    /* Verify only one object exists */
    ASSERT_EQ(1, nmo_object_repository_get_count(repo));

    nmo_object_t *found = nmo_object_repository_find_by_id(repo, 42);
    ASSERT_NOT_NULL(found);
    ASSERT_EQ(42, found->id);

    /* obj2 was never added due to duplicate ID; destroy it to avoid leaks. */
    nmo_object_destroy(obj2);

    nmo_object_repository_destroy(repo);
}

TEST(object_repository, add_failure_keeps_caller_ownership) {
    fail_next_allocator_state_t repo_alloc_state = {0};
    nmo_allocator_t repo_allocator = nmo_allocator_custom(
        fail_next_alloc,
        fail_next_free,
        &repo_alloc_state
    );
    nmo_allocator_t object_allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&repo_allocator);
    ASSERT_NOT_NULL(repo);

    /* Keep ID-map growth ahead of name-table growth so the next allocation hit is name-table rehash. */
    for (int i = 0; i < 44; i++) {
        nmo_object_t *obj = create_test_object(&object_allocator, (nmo_object_id_t)(1000 + i), NULL, 1100);
        ASSERT_NOT_NULL(obj);
        ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &obj));
        ASSERT_NULL(obj);
    }

    for (int i = 0; i < 44; i++) {
        char name[32];
        snprintf(name, sizeof(name), "Named%02d", i);
        nmo_object_t *obj = create_test_object(&object_allocator, (nmo_object_id_t)(2000 + i), name, 1100);
        ASSERT_NOT_NULL(obj);
        ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &obj));
        ASSERT_NULL(obj);
    }

    ASSERT_EQ(88, nmo_object_repository_get_count(repo));

    nmo_object_t *failing_obj = create_test_object(&object_allocator, 99999, "TriggerGrowFailure", 1100);
    ASSERT_NOT_NULL(failing_obj);

    repo_alloc_state.fail_next = 1;
    int result = nmo_object_repository_add(repo, &failing_obj);
    ASSERT_NE(NMO_OK, result);
    ASSERT_NOT_NULL(failing_obj);
    ASSERT_EQ(88, nmo_object_repository_get_count(repo));
    ASSERT_NULL(nmo_object_repository_find_by_id(repo, 99999));

    nmo_object_destroy(failing_obj);
    nmo_object_repository_destroy(repo);
}

TEST(object_repository, lookup_instance_generation_invalidated_on_remove_take_clear_and_same_id_reinsert) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_object_t *first = create_test_object(&allocator, 42u, "First42", 1100);
    ASSERT_NOT_NULL(first);
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &first));
    ASSERT_NULL(first);

    uint64_t gen1 = 0u;
    nmo_object_t *ptr1 = nmo_object_repository_lookup_instance(repo, 42u, &gen1);
    ASSERT_NOT_NULL(ptr1);
    ASSERT_NE(0u, gen1);
    ASSERT_TRUE(ptr1 == nmo_object_repository_find_by_id(repo, 42u));

    /* Repeated lookups preserve identical pointer and generation. */
    uint64_t gen1_repeat = 0u;
    ASSERT_TRUE(ptr1 == nmo_object_repository_lookup_instance(repo, 42u, &gen1_repeat));
    ASSERT_EQ(gen1, gen1_repeat);

    /* Remove ID 42: lookup yields NULL and generation 0. */
    ASSERT_EQ(NMO_OK, nmo_object_repository_remove(repo, 42u));
    uint64_t gen_missing = 123u;
    ASSERT_NULL(nmo_object_repository_lookup_instance(repo, 42u, &gen_missing));
    ASSERT_EQ(0u, gen_missing);

    /* Reinsert a different object at same ID 42: generation must advance. */
    nmo_object_t *second = create_test_object(&allocator, 42u, "Second42", 1100);
    ASSERT_NOT_NULL(second);
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &second));
    uint64_t gen2 = 0u;
    nmo_object_t *ptr2 = nmo_object_repository_lookup_instance(repo, 42u, &gen2);
    ASSERT_NOT_NULL(ptr2);
    ASSERT_NE(0u, gen2);
    ASSERT_NE(gen1, gen2);

    /* Take ID 42 without destroying, confirm invalidation, then reinsert taken object. */
    nmo_object_t *taken = NULL;
    ASSERT_EQ(NMO_OK, nmo_object_repository_take(repo, 42u, &taken));
    ASSERT_TRUE(taken == ptr2);
    gen_missing = 123u;
    ASSERT_NULL(nmo_object_repository_lookup_instance(repo, 42u, &gen_missing));
    ASSERT_EQ(0u, gen_missing);

    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &taken));
    uint64_t gen3 = 0u;
    ASSERT_TRUE(ptr2 == nmo_object_repository_lookup_instance(repo, 42u, &gen3));
    ASSERT_NE(0u, gen3);
    ASSERT_NE(gen1, gen3);
    ASSERT_NE(gen2, gen3);

    /* clear() invalidates generation even if ID 42 is added again afterward. */
    nmo_object_repository_clear(repo);
    gen_missing = 123u;
    ASSERT_NULL(nmo_object_repository_lookup_instance(repo, 42u, &gen_missing));
    ASSERT_EQ(0u, gen_missing);

    nmo_object_t *third = create_test_object(&allocator, 42u, "Third42", 1100);
    ASSERT_NOT_NULL(third);
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &third));
    uint64_t gen4 = 0u;
    ASSERT_NOT_NULL(nmo_object_repository_lookup_instance(repo, 42u, &gen4));
    ASSERT_NE(0u, gen4);
    ASSERT_NE(gen3, gen4);

    nmo_object_repository_destroy(repo);
}

TEST(object_repository, borrowed_query_arrays_reflect_subsequent_queries_and_mutations) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    nmo_object_t *c1 = create_test_object(&allocator, 100u, "CamA", 10);
    nmo_object_t *c2 = create_test_object(&allocator, 101u, "CamB", 10);
    nmo_object_t *l1 = create_test_object(&allocator, 102u, "LightA", 20);
    ASSERT_NOT_NULL(c1);
    ASSERT_NOT_NULL(c2);
    ASSERT_NOT_NULL(l1);
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &c1));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &c2));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &l1));

    size_t count = 0u;
    nmo_object_t **cameras = nmo_object_repository_find_by_class(repo, 10, &count);
    ASSERT_NOT_NULL(cameras);
    ASSERT_EQ(2u, count);

    /* Subsequent class query reuses repository scratch storage for class 20. */
    nmo_object_t **lights = nmo_object_repository_find_by_class(repo, 20, &count);
    ASSERT_NOT_NULL(lights);
    ASSERT_EQ(1u, count);
    ASSERT_EQ(102u, lights[0]->id);

    size_t all_count = 0u;
    nmo_object_t **all = nmo_object_repository_get_all(repo, &all_count);
    ASSERT_NOT_NULL(all);
    ASSERT_EQ(3u, all_count);

    /* Mutating repository invalidates old query slices; fresh queries see updated membership. */
    ASSERT_EQ(NMO_OK, nmo_object_repository_remove(repo, 100u));
    cameras = nmo_object_repository_find_by_class(repo, 10, &count);
    ASSERT_NOT_NULL(cameras);
    ASSERT_EQ(1u, count);
    ASSERT_EQ(101u, cameras[0]->id);

    all = nmo_object_repository_get_all(repo, &all_count);
    ASSERT_NOT_NULL(all);
    ASSERT_EQ(2u, all_count);

    nmo_object_repository_destroy(repo);
}

TEST(object_repository, duplicate_name_and_file_id_bulk_remove_and_rename) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    /* Add 5 groups x 16 objects sharing duplicate names and duplicate file_ids. */
    for (uint32_t g = 0u; g < 5u; g++) {
        char name[32];
        snprintf(name, sizeof(name), "DupGroup_%u", g);
        for (uint32_t k = 0u; k < 16u; k++) {
            nmo_object_id_t id = (nmo_object_id_t)(100u + g * 100u + k);
            nmo_object_t *obj = create_test_object(&allocator, id, name, 1000u + g);
            ASSERT_NOT_NULL(obj);
            obj->file_id = 500u + g;
            ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &obj));
            ASSERT_NULL(obj);
        }
    }
    ASSERT_EQ(80u, nmo_object_repository_get_count(repo));

    /* For group 0: remove primary (last added), middle extra, oldest extra,
     * then drain the entire group and verify lookup returns NULL at the end. */
    nmo_object_t *cur = nmo_object_repository_find_by_name(repo, "DupGroup_0");
    ASSERT_NOT_NULL(cur);
    ASSERT_EQ(115u, cur->id);
    cur = nmo_object_repository_find_by_file_id(repo, 500u);
    ASSERT_NOT_NULL(cur);
    ASSERT_EQ(115u, cur->id);

    ASSERT_EQ(NMO_OK, nmo_object_repository_remove(repo, 115u)); /* primary */
    ASSERT_EQ(NMO_OK, nmo_object_repository_remove(repo, 107u)); /* middle extra */
    ASSERT_EQ(NMO_OK, nmo_object_repository_remove(repo, 100u)); /* oldest extra */
    ASSERT_NOT_NULL(nmo_object_repository_find_by_name(repo, "DupGroup_0"));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_file_id(repo, 500u));

    for (uint32_t k = 0u; k < 16u; k++) {
        nmo_object_id_t id = 100u + k;
        if (id == 100u || id == 107u || id == 115u) continue;
        ASSERT_EQ(NMO_OK, nmo_object_repository_remove(repo, id));
    }
    ASSERT_NULL(nmo_object_repository_find_by_name(repo, "DupGroup_0"));
    ASSERT_NULL(nmo_object_repository_find_by_file_id(repo, 500u));

    /* Rename primary of group 1 into group 2, and a non-primary extra of group 1 to unique. */
    ASSERT_EQ(NMO_OK, nmo_object_repository_rename(repo, 215u, "DupGroup_2"));
    cur = nmo_object_repository_find_by_name(repo, "DupGroup_2");
    ASSERT_NOT_NULL(cur);
    ASSERT_EQ(215u, cur->id);
    cur = nmo_object_repository_find_by_name(repo, "DupGroup_1");
    ASSERT_NOT_NULL(cur);
    ASSERT_NE(215u, cur->id);

    ASSERT_EQ(NMO_OK, nmo_object_repository_rename(repo, 203u, "UniqueRenamed"));
    cur = nmo_object_repository_find_by_name(repo, "UniqueRenamed");
    ASSERT_NOT_NULL(cur);
    ASSERT_EQ(203u, cur->id);

    /* Clear while duplicate buckets still hold overflow arrays (ASan leak check). */
    ASSERT_EQ(NMO_OK, nmo_object_repository_clear(repo));
    ASSERT_EQ(0u, nmo_object_repository_get_count(repo));
    ASSERT_NULL(nmo_object_repository_find_by_name(repo, "DupGroup_2"));
    ASSERT_NULL(nmo_object_repository_find_by_file_id(repo, 502u));

    /* Repopulate duplicates and destroy directly (ASan leak check on destroy). */
    for (uint32_t k = 0u; k < 10u; k++) {
        nmo_object_t *obj = create_test_object(&allocator, 900u + k, "LeftoverDup", 2000u);
        ASSERT_NOT_NULL(obj);
        obj->file_id = 777u;
        ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &obj));
    }

    nmo_object_repository_destroy(repo);
}

TEST(object_repository, growth_resizes_storage_and_keeps_all_ids_findable) {
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repo = nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repo);

    for (uint32_t i = 0u; i < 100u; i++) {
        nmo_object_t *obj = create_test_object(&allocator, 1000u + i, NULL, 1u);
        ASSERT_NOT_NULL(obj);
        ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &obj));
        ASSERT_NULL(obj);
    }

    ASSERT_EQ(100u, nmo_object_repository_get_count(repo));
    for (uint32_t i = 0u; i < 100u; i++) {
        nmo_object_t *found = nmo_object_repository_find_by_id(repo, 1000u + i);
        ASSERT_NOT_NULL(found);
        ASSERT_EQ(1000u + i, found->id);
    }

    nmo_object_repository_destroy(repo);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(object_repository, create_destroy);
    REGISTER_TEST(object_repository, auto_assign_ids);
    REGISTER_TEST(object_repository, explicit_ids);
    REGISTER_TEST(object_repository, auto_assign_follows_sparse_imported_ids);
    REGISTER_TEST(object_repository, find_by_id);
    REGISTER_TEST(object_repository, find_by_name);
    REGISTER_TEST(object_repository, find_by_class);
    REGISTER_TEST(object_repository, remove_object);
    REGISTER_TEST(object_repository, take_object);
    REGISTER_TEST(object_repository, clear_repository);
    REGISTER_TEST(object_repository, get_all_objects);
    REGISTER_TEST(object_repository, auto_assign_skips_existing_ids);
    REGISTER_TEST(object_repository, duplicate_name_handling);
    REGISTER_TEST(object_repository, renaming_older_duplicate_keeps_name_index_valid);
    REGISTER_TEST(object_repository, duplicate_id_handling);
    REGISTER_TEST(object_repository, add_failure_keeps_caller_ownership);
    REGISTER_TEST(object_repository,
                  lookup_instance_generation_invalidated_on_remove_take_clear_and_same_id_reinsert);
    REGISTER_TEST(object_repository, borrowed_query_arrays_reflect_subsequent_queries_and_mutations);
    REGISTER_TEST(object_repository, duplicate_name_and_file_id_bulk_remove_and_rename);
    REGISTER_TEST(object_repository, growth_resizes_storage_and_keeps_all_ids_findable);
TEST_MAIN_END()

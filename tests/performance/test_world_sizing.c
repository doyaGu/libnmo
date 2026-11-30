/*
 * Sizing for the engine data model: per document, how many bytes of object
 * state are inline layer structs, and how much hangs off them in arrays that
 * hold no references (which a world can borrow from the document), arrays
 * that hold references (which it must copy and patch) and strings.
 *
 * Reads base.cmo and the object files from the test data, and the levels from
 * $NMO_BALLANCE_DIR ("3D Entities/Level/Level_NN.NMO") when it is set. Prints
 * one JSON line per document.
 */
#include "test_framework.h"
#include "nmo.h"
#include "type/nmo_reflection.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct unsized_field {
    const nmo_type_descriptor_t *layer;
    const nmo_type_field_t *field;
    size_t count;
} unsized_field_t;

typedef struct sizing {
    const nmo_type_registry_t *types;
    size_t objects, with_state, inline_bytes;
    size_t ref_free_array_bytes, ref_array_bytes, string_bytes;
    size_t unsized_pointer_fields;
    unsized_field_t *unsized;
    size_t unsized_count, unsized_capacity;
    const nmo_type_descriptor_t *layer;
    const void *instance;
} sizing_t;

static char *join_path(const char *dir, const char *name)
{
    size_t a = strlen(dir), b = strlen(name);
    char *path = malloc(a + b + 2);
    if (path == NULL) return NULL;
    memcpy(path, dir, a);
    path[a] = '/';
    memcpy(path + a + 1, name, b + 1);
    return path;
}

static bool type_has_refs(const nmo_type_registry_t *types, const nmo_type_descriptor_t *type, int depth)
{
    if (type == NULL || depth > 8) return false;
    if (type->category & NMO_TYPE_CATEGORY_OBJECT_REF) return true;
    for (size_t i = 0; i < type->field_count; i++) {
        const nmo_type_field_t *field = &type->fields[i];
        if (field->flags & (NMO_FIELD_REFERENCE | NMO_FIELD_REF_RECORD)) return true;
        const nmo_type_descriptor_t *inner = nmo_type_query_find_by_guid(types, field->type_guid);
        if (inner != NULL && inner != type && type_has_refs(types, inner, depth + 1)) return true;
    }
    return false;
}

/* Pointer fields with no count metadata, which a load plan cannot size from reflection. */
static void note_unsized(sizing_t *s, const nmo_type_field_t *field)
{
    s->unsized_pointer_fields++;
    for (size_t i = 0; i < s->unsized_count; i++) {
        if (s->unsized[i].field == field) {
            s->unsized[i].count++;
            return;
        }
    }
    if (s->unsized_count == s->unsized_capacity) {
        size_t capacity = s->unsized_capacity ? s->unsized_capacity * 2 : 16;
        unsized_field_t *grown = realloc(s->unsized, capacity * sizeof(*grown));
        if (grown == NULL) return;
        s->unsized = grown;
        s->unsized_capacity = capacity;
    }
    s->unsized[s->unsized_count++] = (unsized_field_t){s->layer, field, 1};
}

static int by_count(const void *a, const void *b)
{
    size_t x = ((const unsized_field_t *)a)->count, y = ((const unsized_field_t *)b)->count;
    return x < y ? 1 : x > y ? -1 : 0;
}

static bool visit_field(void *user, const nmo_type_field_t *field, const void *field_ptr)
{
    sizing_t *s = user;
    if (!(field->flags & (NMO_FIELD_POINTER | NMO_FIELD_REPEATED)) ||
        nmo_field_is_base_embedding(s->layer, field)) {
        return true;
    }
    const void *data = *(const void *const *)field_ptr;
    if (data == NULL) return true;
    uint32_t count = 0;
    const nmo_type_descriptor_t *element = nmo_type_query_find_by_guid(s->types, field->type_guid);
    if (nmo_field_resolve_count(s->layer, field, s->instance, &count) == NMO_OK) {
        size_t bytes = (size_t)count * nmo_field_resolve_element_size(field, element);
        bool refs = (field->flags & (NMO_FIELD_REFERENCE | NMO_FIELD_REF_RECORD)) ||
                    type_has_refs(s->types, element, 0);
        if (refs) s->ref_array_bytes += bytes;
        else s->ref_free_array_bytes += bytes;
        return true;
    }
    const char *name = nmo_field_type_name(s->types, field->type_guid);
    if (name != NULL && strstr(name, "string") != NULL) {
        s->string_bytes += strlen((const char *)data) + 1;
    } else {
        note_unsized(s, field);
    }
    return true;
}

static void size_object(sizing_t *s, const nmo_object_t *object)
{
    s->objects++;
    if (object->state == NULL || object->state_size == 0) return;
    s->with_state++;
    s->inline_bytes += object->state_size;
    const nmo_type_descriptor_t *derived = nmo_type_query_find_for_object(s->types, object);
    for (const nmo_type_descriptor_t *layer = derived; layer != NULL;) {
        const void *state = nmo_object_get_ancestor_state(object, layer, derived);
        if (state != NULL) {
            s->layer = layer;
            s->instance = state;
            (void)nmo_type_foreach_field(layer, state, visit_field, s);
        }
        layer = nmo_guid_is_null(layer->base_type) ? NULL
                                                   : nmo_type_query_find_by_guid(s->types, layer->base_type);
    }
}

static bool size_file(nmo_context_t *ctx, const char *path, const char *label)
{
    if (!test_file_exists(path)) return false;
    nmo_document_t *document = NULL;
    if (nmo_document_load_file(ctx, path, NULL, NULL, &document) != NMO_OK || document == NULL) {
        printf("{\"file\":\"%s\",\"error\":\"load failed\"}\n", label);
        return false;
    }
    sizing_t s = {.types = nmo_context_get_type_registry(ctx)};
    const nmo_object_repository_t *repo = nmo_document_get_repository(document);
    size_t count = nmo_object_repository_get_count(repo);
    for (size_t i = 0; i < count; i++) {
        const nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        if (object != NULL) size_object(&s, object);
    }
    printf("{\"file\":\"%s\",\"objects\":%zu,\"with_state\":%zu,\"chunk_only\":%zu,"
           "\"inline_bytes\":%zu,\"ref_free_array_bytes\":%zu,\"ref_array_bytes\":%zu,"
           "\"string_bytes\":%zu,\"unsized_pointer_fields\":%zu,\"unsized\":[",
           label, s.objects, s.with_state, s.objects - s.with_state, s.inline_bytes,
           s.ref_free_array_bytes, s.ref_array_bytes, s.string_bytes, s.unsized_pointer_fields);
    qsort(s.unsized, s.unsized_count, sizeof(*s.unsized), by_count);
    for (size_t i = 0; i < s.unsized_count && i < 6; i++) {
        printf("%s{\"field\":\"%s.%s\",\"count\":%zu}", i ? "," : "", s.unsized[i].layer->name,
               s.unsized[i].field->name, s.unsized[i].count);
    }
    printf("]}\n");
    free(s.unsized);
    nmo_document_release(document);
    return true;
}

TEST(world_sizing, ballance_documents)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(ctx);
    ASSERT_TRUE(size_file(ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"), "base.cmo"));

    static const char *const objects[] = {
        "Balls.nmo", "Gameplay.nmo", "Levelinit.nmo", "Menu.nmo", "MenuLevel.nmo", "PE_Balloon.nmo",
        "P_Ball_Paper.nmo", "P_Ball_Stone.nmo", "P_Ball_Wood.nmo", "P_Box.nmo", "P_Dome.nmo",
        "P_Extra_Life.nmo", "P_Extra_Point.nmo", "P_Modul_01.nmo", "P_Modul_18.nmo", "P_Modul_41.nmo",
        "P_Trafo_Wood.nmo", "Sound.nmo",
    };
    for (size_t i = 0; i < sizeof(objects) / sizeof(objects[0]); i++) {
        char *path = join_path(NMO_TEST_DATA_DIR "/Ballance", objects[i]);
        ASSERT_NOT_NULL(path);
        (void)size_file(ctx, path, objects[i]);
        free(path);
    }

    const char *game = getenv("NMO_BALLANCE_DIR");
    if (game != NULL && game[0] != '\0') {
        static const char *const levels[] = {"Level_01.NMO", "Level_06.NMO", "Level_12.NMO"};
        char *dir = join_path(game, "3D Entities/Level");
        ASSERT_NOT_NULL(dir);
        for (size_t i = 0; i < sizeof(levels) / sizeof(levels[0]); i++) {
            char *path = join_path(dir, levels[i]);
            ASSERT_NOT_NULL(path);
            ASSERT_TRUE(size_file(ctx, path, levels[i]));
            free(path);
        }
        free(dir);
    }
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST_CATEGORIZED(world_sizing, ballance_documents, TEST_CATEGORY_PERFORMANCE);
TEST_MAIN_END()

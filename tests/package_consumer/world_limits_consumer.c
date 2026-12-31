/**
 * @file world_limits_consumer.c
 * @brief Installed-header consumer test crossing old class (256), component (512),
 *        and dense-column (15) limits via public nmo_world_t and type registry APIs.
 */

#include "engine/nmo_world.h"
#include "nmo.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_type_query.h"

#include <stdio.h>
#include <stdlib.h>

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "FAIL (%s:%d): %s\n", __FILE__, __LINE__, (msg));                      \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

static nmo_status_t noop_serialize(const void *obj, struct nmo_chunk *chunk,
                                   const nmo_type_descriptor_t *desc, void *ctx)
{
    (void)obj; (void)chunk; (void)desc; (void)ctx;
    return NMO_OK;
}

static nmo_status_t noop_deserialize(void *obj, struct nmo_chunk *chunk,
                                     const nmo_type_descriptor_t *desc, void *ctx)
{
    (void)obj; (void)chunk; (void)desc; (void)ctx;
    return NMO_OK;
}

int main(void) {
    static const nmo_type_vtable_t noop_vtable = {
        .serialize = noop_serialize,
        .deserialize = noop_deserialize,
    };
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){.data_dir = LIBNMO_DATA_DIR});
    CHECK(ctx != NULL, "nmo_context_create failed");

    nmo_type_registry_t *types = (nmo_type_registry_t *)nmo_context_get_type_registry(ctx);
    const nmo_type_descriptor_t *entity_type = nmo_type_query_find_by_class_id(types, NMO_CID_3DENTITY);
    CHECK(entity_type != NULL, "NMO_CID_3DENTITY missing");

    /* Register classes strictly below 256 (210) and at/above 256 (300, 520). */
    const nmo_type_descriptor_t low_class = {
        .guid = NMO_GUID(0x61000001u, 0x00000001u),
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 210u,
        .category = entity_type->category,
        .name = "ConsumerLow210",
        .base_type = entity_type->guid,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = entity_type->size,
        .alignment = entity_type->alignment,
        .vtable = &noop_vtable,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
    };
    const nmo_type_descriptor_t high_class = {
        .guid = NMO_GUID(0x61000002u, 0x00000002u),
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 300u,
        .category = entity_type->category,
        .name = "ConsumerHigh300",
        .base_type = entity_type->guid,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = entity_type->size,
        .alignment = entity_type->alignment,
        .vtable = &noop_vtable,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
    };
    const nmo_type_descriptor_t higher_class = {
        .guid = NMO_GUID(0x61000003u, 0x00000003u),
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 520u,
        .category = entity_type->category,
        .name = "ConsumerHigher520",
        .base_type = high_class.guid,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = entity_type->size,
        .alignment = entity_type->alignment,
        .vtable = &noop_vtable,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
    };
    CHECK(nmo_type_registry_begin_update(types) == NMO_OK, "begin type update");
    CHECK(nmo_type_registry_register(types, &low_class) == NMO_OK, "register cid 210");
    CHECK(nmo_type_registry_register(types, &high_class) == NMO_OK, "register cid 300");
    CHECK(nmo_type_registry_register(types, &higher_class) == NMO_OK, "register cid 520");
    CHECK(nmo_type_registry_finalize(types) == NMO_OK, "finalize type update");

    nmo_allocator_t alloc = nmo_allocator_default();
    nmo_world_t *world = NULL;
    CHECK(nmo_world_create(&(nmo_world_desc_t){.allocator = &alloc, .types = types}, &world) == NMO_OK,
          "nmo_world_create");

    /* Register <= 15 and > 15 (20) dense columns + enough sparse components to cross 512 total. */
    nmo_class_id_t carriers[] = {NMO_CID_3DENTITY};
    const nmo_component_desc_t col_desc = {
        .kind = NMO_COMPONENT_COLUMN,
        .size = sizeof(uint64_t),
        .align = _Alignof(uint64_t),
        .classes = carriers,
        .class_count = 1u,
    };
    const nmo_component_desc_t sparse_desc = {
        .kind = NMO_COMPONENT_SPARSE,
        .size = sizeof(uint64_t),
        .align = _Alignof(uint64_t),
    };
    nmo_component_id_t cols[20] = {0};
    for (int i = 0; i < 20; i++) {
        CHECK(nmo_world_register_component(world, &col_desc, &cols[i]) == NMO_OK, "register col");
        CHECK((cols[i] & NMO_WORLD_REGISTERED_COMPONENT_BIT) != 0u, "component bit");
    }
    nmo_component_id_t sparse_below = 0, sparse_above = 0;
    for (int i = 0; i < 510; i++) {
        nmo_component_id_t cid = 0;
        CHECK(nmo_world_register_component(world, &sparse_desc, &cid) == NMO_OK, "register sparse");
        if (i == 100) sparse_below = cid;
        sparse_above = cid;
    }
    CHECK((sparse_above & ~NMO_WORLD_REGISTERED_COMPONENT_BIT) >= 512u, "component id >= 512");

    nmo_object_id_t first = 0;
    CHECK(nmo_world_reserve(world, 4u, &first) == NMO_OK, "nmo_world_reserve");
    CHECK(nmo_world_add(world, first, 210u, "Obj210") == NMO_OK, "add 210");
    CHECK(nmo_world_add(world, first + 1u, 300u, "Obj300") == NMO_OK, "add 300");
    CHECK(nmo_world_add(world, first + 2u, 520u, "Obj520") == NMO_OK, "add 520");

    nmo_world_row_t row210, row520;
    CHECK(nmo_world_resolve(world, first, &row210), "resolve 210");
    CHECK(nmo_world_resolve(world, first + 2u, &row520), "resolve 520");
    CHECK(nmo_world_row_get(&row210, NMO_CID_3DENTITY) != NULL, "210 has 3DENTITY layer");
    CHECK(nmo_world_row_get(&row210, 210u) != NULL, "210 has self layer");
    CHECK(nmo_world_row_get(&row210, 300u) == NULL, "210 lacks 300 layer");

    CHECK(nmo_world_row_get(&row520, NMO_CID_3DENTITY) != NULL, "520 inherits 3DENTITY");
    CHECK(nmo_world_row_get(&row520, 300u) != NULL, "520 inherits 300");
    CHECK(nmo_world_row_get(&row520, 520u) != NULL, "520 has 520 layer");
    CHECK(nmo_world_row_get(&row520, 210u) == NULL, "520 lacks 210 layer");

    uint64_t *c14 = nmo_world_get_mut(world, first + 2u, cols[14]);
    uint64_t *c19 = nmo_world_get_mut(world, first + 2u, cols[19]);
    CHECK(c14 != NULL && c19 != NULL && c14 != c19, "columns <= 15 and > 15 distinct");
    CHECK(c14 == nmo_world_row_get(&row520, cols[14]), "row reads column 14");
    CHECK(c19 == nmo_world_row_get(&row520, cols[19]), "row reads column 19");
    *c14 = 1414u;
    *c19 = 1919u;
    CHECK(*(const uint64_t *)nmo_world_get(world, first + 2u, cols[14]) == 1414u, "read col 14");
    CHECK(*(const uint64_t *)nmo_world_get(world, first + 2u, cols[19]) == 1919u, "read col 19");

    uint64_t *s_lo = nmo_world_sparse_ensure(world, first + 2u, sparse_below);
    uint64_t *s_hi = nmo_world_sparse_ensure(world, first + 2u, sparse_above);
    CHECK(s_lo != NULL && s_hi != NULL, "ensure sparse");
    *s_lo = 100u;
    *s_hi = 529u;
    CHECK(*(const uint64_t *)nmo_world_get(world, first + 2u, sparse_below) == 100u, "read sparse < 512");
    CHECK(*(const uint64_t *)nmo_world_get(world, first + 2u, sparse_above) == 529u, "read sparse >= 512");

    nmo_world_destroy(world);
    nmo_context_release(ctx);
    printf("world_limits_consumer OK\n");
    return 0;
}

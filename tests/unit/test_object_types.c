/**
 * @file test_object_types.c
 * @brief Unit tests for rebuilt object type system (Phase 6.1)
 */

#include "test_framework.h"
#include "object/nmo_object_types.h"
#include "object/nmo_object_type_common.h"
#include "type/nmo_object_guids.h"
#include "object/nmo_object_struct_defs.h"
#include "object/nmo_object_struct_guids.h"
#include "object/nmo_class_ids.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_grid_schemas.h"
#include "type/nmo_operations.h"
#include "type/nmo_reflection.h"
#include "type/nmo_type_system.h"
#include "core/nmo_arena.h"
#include "core/nmo_error.h"
#include "core/nmo_guid.h"
#include <stdint.h>
#include <string.h>

static nmo_status_t register_test_object_types(nmo_type_registry_t *registry) {
    nmo_status_t result = nmo_register_builtin_types(registry);
    if (result != NMO_OK) {
        return result;
    }
    return nmo_register_object_types(registry);
}

static int is_parameter_class(nmo_type_registry_t *registry, nmo_class_id_t class_id) {
    if (!registry) {
        return 0;
    }

    if (nmo_type_registry_is_class_derived_from(registry, class_id, NMO_CID_PARAMETER)) {
        return 1;
    }

    switch (class_id) {
    case NMO_CID_PARAMETERIN:
    case NMO_CID_PARAMETEROUT:
    case NMO_CID_PARAMETEROPERATION:
        return 1;
    default:
        return 0;
    }
}

/* Test: Basic registration */
TEST(object_types, register_base_types) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    ASSERT_NE(NULL, arena);

    nmo_type_registry_t *registry = nmo_type_registry_create(arena);
    ASSERT_NE(NULL, registry);

    nmo_status_t result = nmo_register_base_object_types(registry);
    ASSERT_EQ(NMO_OK, result);

    /* Verify CKObject was registered */
    const nmo_type_descriptor_t *ckobject = nmo_type_registry_find_by_guid(
        registry, CKPGUID_OBJECT);
    ASSERT_NE(NULL, ckobject);
    ASSERT_EQ(0, strcmp(ckobject->name, "CKObject"));
    ASSERT_EQ(1, ckobject->class_id);  /* NMO_CID_OBJECT */

    nmo_type_registry_destroy(registry);
    nmo_arena_destroy(arena);
}

/* Test: Full registration */
TEST(object_types, register_all_types) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    ASSERT_NE(NULL, arena);

    nmo_type_registry_t *registry = nmo_type_registry_create(arena);
    ASSERT_NE(NULL, registry);

    nmo_last_error_clear();
     nmo_status_t result = register_test_object_types(registry);
    if (result != NMO_OK) {
        char chain[1024];
        nmo_last_error_chain_copy(chain, sizeof(chain));

        char msg[512];
        test_format_error(msg, sizeof(msg),
                          "nmo_register_object_types failed: %d (%s)\n  %s",
                          (int)result, nmo_error_string(result), chain);
        test_add_result(__func__, __func__, 0, msg, __FILE__, __LINE__);
        return;
    }

    /* Verify key types were registered */
    ASSERT_NE(NULL, nmo_type_registry_find_by_guid(registry, CKPGUID_OBJECT));
    ASSERT_NE(NULL, nmo_type_registry_find_by_guid(registry, CKPGUID_MESH));
    ASSERT_NE(NULL, nmo_type_registry_find_by_guid(registry, CKPGUID_MATERIAL));
    ASSERT_NE(NULL, nmo_type_registry_find_by_guid(registry, CKPGUID_3DENTITY));
    ASSERT_NE(NULL, nmo_type_registry_find_by_guid(registry, CKPGUID_BEHAVIOR));

    const nmo_type_descriptor_t *layer =
        nmo_type_registry_find_by_guid(registry, CKPGUID_LAYER);
    ASSERT_NOT_NULL(layer);
    ASSERT_NOT_NULL(nmo_type_get_field_by_name(layer, "has_layer_data"));
    ASSERT_NOT_NULL(nmo_type_get_field_by_name(layer, "has_flags"));
    ASSERT_NOT_NULL(nmo_type_get_field_by_name(layer, "has_square_data"));

    const struct {
        nmo_guid_t type_guid;
        const char *field_name;
    } layout_fields[] = {
        {CKPGUID_3DENTITY, "has_mesh_chunk"},
        {CKPGUID_3DENTITY, "has_animation_chunk"},
        {CKPGUID_3DENTITY, "has_entityndata_chunk"},
        {CKPGUID_3DENTITY, "has_parent_chunk"},
        {CKPGUID_3DENTITY, "has_flags_chunk"},
        {CKPGUID_3DENTITY, "has_matrix_chunk"},
        {CKPGUID_CAMERA, "has_cameraonly_chunk"},
        {CKPGUID_CAMERA, "has_fov_chunk"},
        {CKPGUID_CAMERA, "has_proj_chunk"},
        {CKPGUID_CAMERA, "has_ortho_chunk"},
        {CKPGUID_CAMERA, "has_aspect_chunk"},
        {CKPGUID_CAMERA, "has_planes_chunk"},
        {CKPGUID_CURVE, "has_curveonly_chunk"},
        {CKPGUID_CURVE, "has_controlpoints_chunk"},
        {CKPGUID_CURVE, "has_fitting_chunk"},
        {CKPGUID_CURVE, "has_steps_chunk"},
        {CKPGUID_CURVE, "has_open_chunk"},
        {CKPGUID_CURVE, "has_savepoints_chunk"},
        {CKPGUID_CURVE, "savepoints_in_file"},
        {CKPGUID_CURVEPOINT, "defaultdata_is_modern"},
        {CKPGUID_CURVEPOINT, "has_tcb_chunk"},
        {CKPGUID_CURVEPOINT, "has_tangents_chunk"},
        {CKPGUID_CURVEPOINT, "has_legacy_position"},
        {CKPGUID_CURVEPOINT, "legacy_position"},
        {CKPGUID_GRID, "has_grid_data"},
        {CKPGUID_MESH, "has_progressive_mesh"},
    };
    for (size_t i = 0;
         i < sizeof(layout_fields) / sizeof(layout_fields[0]); ++i) {
        const nmo_type_descriptor_t *layout_type =
            nmo_type_registry_find_by_guid(
                registry, layout_fields[i].type_guid);
        ASSERT_NOT_NULL(layout_type);
        ASSERT_NOT_NULL(nmo_type_get_field_by_name(
            layout_type, layout_fields[i].field_name));
    }

    const nmo_type_descriptor_t *portal_entry =
        nmo_type_registry_find_by_guid(
            registry, NMO_GUID_STRUCT_CKPLACEPORTALENTRY);
    ASSERT_NOT_NULL(portal_entry);
    ASSERT_EQ(sizeof(nmo_place_portal_entry_t), portal_entry->size);
    ASSERT_EQ(2u, portal_entry->field_count);
    ASSERT_EQ(sizeof(nmo_ref_t), portal_entry->fields[0].size);
    ASSERT_TRUE(nmo_field_is_ref(&portal_entry->fields[0]));
    ASSERT_TRUE(nmo_field_uses_ref_records(&portal_entry->fields[0]));
    ASSERT_FALSE(nmo_field_is_array(&portal_entry->fields[0]));
    ASSERT_EQ(sizeof(nmo_ref_t), portal_entry->fields[1].size);
    ASSERT_TRUE(nmo_field_is_ref(&portal_entry->fields[1]));
    ASSERT_TRUE(nmo_field_uses_ref_records(&portal_entry->fields[1]));
    ASSERT_FALSE(nmo_field_is_array(&portal_entry->fields[1]));

    const nmo_type_descriptor_t *skin_bone =
        nmo_type_registry_find_by_guid(
            registry, CKPGUID_CK3DENTITYSKINBONE);
    ASSERT_NOT_NULL(skin_bone);
    ASSERT_EQ(sizeof(nmo_3dentity_skin_bone_t), skin_bone->size);
    ASSERT_EQ(4u, skin_bone->field_count);
    ASSERT_EQ(sizeof(nmo_ref_t), skin_bone->fields[0].size);
    ASSERT_TRUE(nmo_field_is_ref(&skin_bone->fields[0]));
    ASSERT_TRUE(nmo_field_uses_ref_records(&skin_bone->fields[0]));
    ASSERT_FALSE(nmo_field_is_array(&skin_bone->fields[0]));
    const nmo_type_field_t *legacy_before_matrix =
        nmo_type_get_field_by_name(skin_bone, "legacy_before_matrix");
    ASSERT_NOT_NULL(legacy_before_matrix);
    ASSERT_TRUE(nmo_guid_equals(
        legacy_before_matrix->type_guid, CKPGUID_UINT32));

    const nmo_type_descriptor_t *entity3d =
        nmo_type_registry_find_by_guid(registry, CKPGUID_3DENTITY);
    ASSERT_NOT_NULL(entity3d);
    const nmo_type_field_t *parent = nmo_type_get_field_by_name(
        entity3d, "parent");
    ASSERT_NOT_NULL(parent);
    ASSERT_TRUE(nmo_field_uses_ref_records(parent));
    const nmo_type_field_t *skin = nmo_type_get_field_by_name(
        entity3d, "skin");
    ASSERT_NOT_NULL(skin);
    ASSERT_TRUE(nmo_guid_equals(skin->type_guid, CKPGUID_CK3DENTITYSKIN));
    ASSERT_TRUE((skin->flags & NMO_FIELD_POINTER) != 0u);

    const nmo_type_descriptor_t *beobject =
        nmo_type_registry_find_by_guid(registry, CKPGUID_BEOBJECT);
    ASSERT_NOT_NULL(beobject);
    const nmo_type_field_t *scripts = nmo_type_get_field_by_name(
        beobject, "scripts");
    ASSERT_NOT_NULL(scripts);
    ASSERT_TRUE(nmo_field_is_array(scripts));
    ASSERT_TRUE(nmo_field_is_ref(scripts));
    ASSERT_TRUE(nmo_field_uses_ref_records(scripts));

    const nmo_type_descriptor_t *character_subpart =
        nmo_type_registry_find_by_guid(
            registry, NMO_GUID_STRUCT_CKCHARACTERSUBPART);
    ASSERT_NOT_NULL(character_subpart);
    ASSERT_EQ(sizeof(nmo_character_subpart_t), character_subpart->size);
    ASSERT_EQ(sizeof(nmo_ref_t), character_subpart->fields[0].size);
    ASSERT_TRUE(nmo_field_uses_ref_records(
        &character_subpart->fields[0]));

    const nmo_type_descriptor_t *character =
        nmo_type_registry_find_by_guid(registry, CKPGUID_CHARACTER);
    ASSERT_NOT_NULL(character);
    const nmo_type_field_t *body_parts = nmo_type_get_field_by_name(
        character, "body_parts");
    ASSERT_NOT_NULL(body_parts);
    ASSERT_TRUE(nmo_field_is_array(body_parts));
    ASSERT_TRUE(nmo_guid_equals(
        body_parts->type_guid, NMO_GUID_STRUCT_CKCHARACTERSUBPART));

    const struct {
        nmo_guid_t type_guid;
        const char *field_name;
    } nested_ref_fields[] = {
        {NMO_GUID_STRUCT_CKSCENEOBJECTDESC, "ref"},
        {NMO_GUID_STRUCT_CKPATCHMESHPATCHRECORD, "material"},
        {NMO_GUID_STRUCT_CKPATCHMESHCHANNEL, "material"},
        {NMO_GUID_STRUCT_CKDATAARRAYPARAMETER, "ref"},
        {NMO_GUID_STRUCT_CKDATAARRAYCELL, "object_ref"},
        {NMO_GUID_STRUCT_CKCURVEPOINTSUBCHUNK, "ref"},
        {NMO_GUID_STRUCT_CKMATERIALCHANNEL, "material"},
        {NMO_GUID_STRUCT_CKMATERIALGROUP, "material"},
        {NMO_GUID_STRUCT_CKKEYEDANIMATIONSUBANIM, "ref"},
        {NMO_GUID_STRUCT_CKBEOBJECTATTRIBUTE, "parameter"},
        {NMO_GUID_STRUCT_CKBEOBJECTLEGACYATTRIBUTE, "parameter"},
        {NMO_GUID_STRUCT_CKBEHAVIORREF, "ref"},
        {NMO_GUID_STRUCT_CKGRIDLAYER, "ref"},
    };
    for (size_t i = 0;
         i < sizeof(nested_ref_fields) / sizeof(nested_ref_fields[0]);
         ++i) {
        const nmo_type_descriptor_t *nested_type =
            nmo_type_registry_find_by_guid(
                registry, nested_ref_fields[i].type_guid);
        ASSERT_NOT_NULL(nested_type);
        const nmo_type_field_t *ref_field = nmo_type_get_field_by_name(
            nested_type, nested_ref_fields[i].field_name);
        ASSERT_NOT_NULL(ref_field);
        ASSERT_EQ(sizeof(nmo_ref_t), ref_field->size);
        ASSERT_TRUE(nmo_field_is_ref(ref_field));
        ASSERT_TRUE(nmo_field_uses_ref_records(ref_field));
        ASSERT_FALSE(nmo_field_is_array(ref_field));
    }

    ASSERT_EQ(
        sizeof(nmo_beobject_attribute_t),
        nmo_type_registry_find_by_guid(
            registry, NMO_GUID_STRUCT_CKBEOBJECTATTRIBUTE)->size);
    const nmo_type_descriptor_t *legacy_attribute =
        nmo_type_registry_find_by_guid(registry, NMO_GUID_STRUCT_CKBEOBJECTLEGACYATTRIBUTE);
    ASSERT_NOT_NULL(legacy_attribute);
    ASSERT_EQ(sizeof(nmo_beobject_legacy_attribute_t), legacy_attribute->size);
    const nmo_type_field_t *legacy_chunk = nmo_type_get_field_by_name(legacy_attribute, "chunk");
    ASSERT_NOT_NULL(legacy_chunk);
    ASSERT_EQ(offsetof(nmo_beobject_legacy_attribute_t, chunk), legacy_chunk->offset);
    ASSERT_EQ(
        sizeof(nmo_behavior_ref_t),
        nmo_type_registry_find_by_guid(
            registry, NMO_GUID_STRUCT_CKBEHAVIORREF)->size);
    ASSERT_EQ(
        sizeof(nmo_grid_layer_t),
        nmo_type_registry_find_by_guid(
            registry, NMO_GUID_STRUCT_CKGRIDLAYER)->size);

    const struct {
        nmo_guid_t owner_guid;
        const char *field_name;
        nmo_guid_t element_guid;
    } record_arrays[] = {
        {CKPGUID_BEOBJECT, "attributes", NMO_GUID_STRUCT_CKBEOBJECTATTRIBUTE},
        {CKPGUID_BEOBJECT, "legacy_attributes",
         NMO_GUID_STRUCT_CKBEOBJECTLEGACYATTRIBUTE},
        {CKPGUID_BEHAVIOR, "sub_behaviors", NMO_GUID_STRUCT_CKBEHAVIORREF},
        {CKPGUID_BEHAVIOR, "sub_behavior_links", NMO_GUID_STRUCT_CKBEHAVIORREF},
        {CKPGUID_BEHAVIOR, "operations", NMO_GUID_STRUCT_CKBEHAVIORREF},
        {CKPGUID_BEHAVIOR, "in_parameters", NMO_GUID_STRUCT_CKBEHAVIORREF},
        {CKPGUID_BEHAVIOR, "out_parameters", NMO_GUID_STRUCT_CKBEHAVIORREF},
        {CKPGUID_BEHAVIOR, "local_parameters", NMO_GUID_STRUCT_CKBEHAVIORREF},
        {CKPGUID_BEHAVIOR, "inputs", NMO_GUID_STRUCT_CKBEHAVIORREF},
        {CKPGUID_BEHAVIOR, "outputs", NMO_GUID_STRUCT_CKBEHAVIORREF},
        {CKPGUID_GRID, "layers", NMO_GUID_STRUCT_CKGRIDLAYER},
    };
    for (size_t i = 0; i < sizeof(record_arrays) / sizeof(record_arrays[0]);
         ++i) {
        const nmo_type_descriptor_t *owner_type =
            nmo_type_registry_find_by_guid(
                registry, record_arrays[i].owner_guid);
        ASSERT_NOT_NULL(owner_type);
        const nmo_type_field_t *record_field = nmo_type_get_field_by_name(
            owner_type, record_arrays[i].field_name);
        ASSERT_NOT_NULL(record_field);
        ASSERT_TRUE(nmo_field_is_array(record_field));
        ASSERT_TRUE(nmo_guid_equals(
            record_field->type_guid, record_arrays[i].element_guid));
    }

    nmo_type_registry_destroy(registry);
    nmo_arena_destroy(arena);
}

/* Test: Class ID lookup */
TEST(object_types, lookup_by_class_id) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    nmo_type_registry_t *registry = nmo_type_registry_create(arena);
    nmo_status_t result = register_test_object_types(registry);
    ASSERT_EQ(NMO_OK, result);

    /* Lookup CKMesh (class 32) */
    const nmo_type_descriptor_t *mesh = nmo_get_object_type_by_class_id(registry, 32);
    ASSERT_NE(NULL, mesh);
    ASSERT_EQ(0, strcmp(mesh->name, "CKMesh"));
    ASSERT_EQ(32, mesh->class_id);

    /* Verify GUID matches canonical CKPGUID_* constant */
    ASSERT_TRUE(nmo_guid_equals(mesh->guid, CKPGUID_MESH));

    nmo_type_registry_destroy(registry);
    nmo_arena_destroy(arena);
}

/* Test: Inheritance check */
TEST(object_types, inheritance_check) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    nmo_type_registry_t *registry = nmo_type_registry_create(arena);
    nmo_status_t result = register_test_object_types(registry);
    ASSERT_EQ(NMO_OK, result);

    /* CKSprite (28) should derive from CK2dEntity (27) */
    const nmo_type_descriptor_t *sprite = nmo_type_registry_find_by_class_id(registry, 28);
    const nmo_type_descriptor_t *entity2d = nmo_type_registry_find_by_class_id(registry, 27);
    ASSERT_NE(NULL, sprite);
    ASSERT_NE(NULL, entity2d);

    bool is_derived = nmo_type_is_derived_from(registry, sprite->id, entity2d->id);
    ASSERT_TRUE(is_derived);

    /* CKSprite should also derive from CKObject (1) */
    const nmo_type_descriptor_t *ckobject = nmo_type_registry_find_by_class_id(registry, 1);
    ASSERT_NE(NULL, ckobject);
    is_derived = nmo_type_is_derived_from(registry, sprite->id, ckobject->id);
    ASSERT_TRUE(is_derived);

    /* CKMesh (32) should NOT derive from CK3dEntity (33) */
    const nmo_type_descriptor_t *mesh = nmo_type_registry_find_by_class_id(registry, 32);
    const nmo_type_descriptor_t *entity3d = nmo_type_registry_find_by_class_id(registry, 33);
    ASSERT_NE(NULL, mesh);
    ASSERT_NE(NULL, entity3d);
    is_derived = nmo_type_is_derived_from(registry, mesh->id, entity3d->id);
    ASSERT_FALSE(is_derived);

    /* CKObjectAnimation and CKAnimation are sibling CKSceneObject classes. */
    const nmo_type_descriptor_t *object_animation =
        nmo_type_registry_find_by_class_id(registry, NMO_CID_OBJECTANIMATION);
    const nmo_type_descriptor_t *animation =
        nmo_type_registry_find_by_class_id(registry, NMO_CID_ANIMATION);
    const nmo_type_descriptor_t *scene_object =
        nmo_type_registry_find_by_class_id(registry, NMO_CID_SCENEOBJECT);
    ASSERT_NE(NULL, object_animation);
    ASSERT_NE(NULL, animation);
    ASSERT_NE(NULL, scene_object);
    ASSERT_TRUE(nmo_type_is_derived_from(
        registry, object_animation->id, scene_object->id));
    ASSERT_FALSE(nmo_type_is_derived_from(
        registry, object_animation->id, animation->id));

    nmo_type_registry_destroy(registry);
    nmo_arena_destroy(arena);
}

/* Test: Object type check */
TEST(object_types, is_object_type) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    nmo_type_registry_t *registry = nmo_type_registry_create(arena);
    nmo_status_t result = register_test_object_types(registry);
    ASSERT_EQ(NMO_OK, result);

    /* CKMesh is an object type */
    int group_result = nmo_is_object_type(registry, CKPGUID_MESH);
    ASSERT_EQ(1, group_result);

    /* CKObject itself is an object type */
    group_result = nmo_is_object_type(registry, CKPGUID_OBJECT);
    ASSERT_EQ(1, group_result);

    /* Non-existent type */
    nmo_guid_t fake_guid = {0x12345678, 0xABCDEF00};
    group_result = nmo_is_object_type(registry, fake_guid);
    ASSERT_EQ(0, group_result);

    nmo_type_registry_destroy(registry);
    nmo_arena_destroy(arena);
}

/* Test: Behavior/parameter group helpers */
TEST(object_types, class_group_checks) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    nmo_type_registry_t *registry = nmo_type_registry_create(arena);
    nmo_status_t result = register_test_object_types(registry);
    ASSERT_EQ(NMO_OK, result);

    int is_behavior = nmo_type_registry_is_class_derived_from(registry, NMO_CID_BEHAVIOR, NMO_CID_BEHAVIOR) ? 1 : 0;
    int is_parameter = is_parameter_class(registry, NMO_CID_PARAMETER);
    int is_parameter_in = is_parameter_class(registry, NMO_CID_PARAMETERIN);
    int mesh_is_behavior = nmo_type_registry_is_class_derived_from(registry, NMO_CID_MESH, NMO_CID_BEHAVIOR) ? 1 : 0;
    int mesh_is_parameter = is_parameter_class(registry, NMO_CID_MESH);

    ASSERT_EQ(1, is_behavior);
    ASSERT_EQ(1, is_parameter);
    ASSERT_EQ(1, is_parameter_in);
    ASSERT_EQ(0, mesh_is_behavior);
    ASSERT_EQ(0, mesh_is_parameter);

    nmo_type_registry_destroy(registry);
    nmo_arena_destroy(arena);
}

/* Test: 3D entity hierarchy */
TEST(object_types, 3d_entity_hierarchy) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    nmo_type_registry_t *registry = nmo_type_registry_create(arena);
    nmo_status_t result = register_test_object_types(registry);
    ASSERT_EQ(NMO_OK, result);

    /* Get types */
    const nmo_type_descriptor_t *ckobject = nmo_type_registry_find_by_class_id(registry, 1);
    const nmo_type_descriptor_t *beobject = nmo_type_registry_find_by_class_id(registry, 19);
    const nmo_type_descriptor_t *renderobject = nmo_type_registry_find_by_class_id(registry, 47);
    const nmo_type_descriptor_t *entity3d = nmo_type_registry_find_by_class_id(registry, 33);
    const nmo_type_descriptor_t *camera = nmo_type_registry_find_by_class_id(registry, 34);

    ASSERT_NE(NULL, ckobject);
    ASSERT_NE(NULL, beobject);
    ASSERT_NE(NULL, renderobject);
    ASSERT_NE(NULL, entity3d);
    ASSERT_NE(NULL, camera);

    /* Verify hierarchy: CKCamera -> CK3dEntity -> CKRenderObject -> CKBeObject -> CKSceneObject -> CKObject */
    ASSERT_TRUE(nmo_type_is_derived_from(registry, camera->id, entity3d->id));
    ASSERT_TRUE(nmo_type_is_derived_from(registry, entity3d->id, renderobject->id));
    ASSERT_TRUE(nmo_type_is_derived_from(registry, renderobject->id, beobject->id));
    ASSERT_TRUE(nmo_type_is_derived_from(registry, camera->id, ckobject->id));

    nmo_type_registry_destroy(registry);
    nmo_arena_destroy(arena);
}

/* Test: Resource types */
TEST(object_types, resource_types) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    nmo_type_registry_t *registry = nmo_type_registry_create(arena);
    nmo_status_t result = register_test_object_types(registry);
    ASSERT_EQ(NMO_OK, result);

    /* Get resource types */
    const nmo_type_descriptor_t *material = nmo_type_registry_find_by_class_id(registry, 30);
    const nmo_type_descriptor_t *texture = nmo_type_registry_find_by_class_id(registry, 31);
    const nmo_type_descriptor_t *mesh = nmo_type_registry_find_by_class_id(registry, 32);

    ASSERT_NE(NULL, material);
    ASSERT_NE(NULL, texture);
    ASSERT_NE(NULL, mesh);

    /* All should derive from CKBeObject */
    const nmo_type_descriptor_t *beobject = nmo_type_registry_find_by_class_id(registry, 19);
    ASSERT_NE(NULL, beobject);
    ASSERT_TRUE(nmo_type_is_derived_from(registry, material->id, beobject->id));
    ASSERT_TRUE(nmo_type_is_derived_from(registry, texture->id, beobject->id));
    ASSERT_TRUE(nmo_type_is_derived_from(registry, mesh->id, beobject->id));

    nmo_type_registry_destroy(registry);
    nmo_arena_destroy(arena);
}

TEST(object_types, default_validate_allows_null_type) {
    uint32_t dummy = 0;
    nmo_status_t result = nmo_object_default_validate(&dummy, NULL, NULL);
    ASSERT_EQ(NMO_OK, result);
}

TEST(object_types, default_validate_rejects_null_instance) {
    nmo_status_t result = nmo_object_default_validate(NULL, NULL, NULL);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, result);
}

TEST(object_types, copy_helpers_reject_invalid_sizes_atomically) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 1024);
    ASSERT_NOT_NULL(arena);
    uint32_t source[2] = {1, 2};
    void *sentinel = source;
    void *destination = sentinel;

    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_object_copy_bytes(
        NULL, &destination, source, sizeof(source)));
    ASSERT_EQ(sentinel, destination);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_object_copy_bytes(
        arena, NULL, source, sizeof(source)));

    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_object_copy_array(
        arena, &destination, source, SIZE_MAX, 2));
    ASSERT_EQ(sentinel, destination);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_object_copy_array(
        arena, &destination, source, 0, 2));
    ASSERT_EQ(sentinel, destination);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_object_copy_array(
        NULL, &destination, source, sizeof(source[0]), 2));
    ASSERT_EQ(sentinel, destination);

    ASSERT_EQ(NMO_OK, nmo_object_copy_array(
        arena, &destination, source, sizeof(source[0]), 2));
    ASSERT_NE(source, destination);
    ASSERT_EQ(0, memcmp(source, destination, sizeof(source)));

    destination = sentinel;
    ASSERT_EQ(NMO_OK, nmo_object_copy_bytes(NULL, &destination, NULL, 0));
    ASSERT_NULL(destination);
    ASSERT_EQ(NMO_OK, nmo_object_copy_array(
        NULL, &destination, NULL, 0, 0));
    ASSERT_NULL(destination);

    nmo_arena_destroy(arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(object_types, register_base_types);
    REGISTER_TEST(object_types, register_all_types);
    REGISTER_TEST(object_types, lookup_by_class_id);
    REGISTER_TEST(object_types, inheritance_check);
    REGISTER_TEST(object_types, is_object_type);
    REGISTER_TEST(object_types, class_group_checks);
    REGISTER_TEST(object_types, 3d_entity_hierarchy);
    REGISTER_TEST(object_types, resource_types);
    REGISTER_TEST(object_types, default_validate_allows_null_type);
    REGISTER_TEST(object_types, default_validate_rejects_null_instance);
    REGISTER_TEST(object_types, copy_helpers_reject_invalid_sizes_atomically);
TEST_MAIN_END()

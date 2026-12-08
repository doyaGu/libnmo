#include "test_framework.h"

#include "core/nmo_arena.h"
#include "core/nmo_error.h"
#include "document/nmo_document.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_obj_parser.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_asset_edit.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_statesave_ids.h"
#include "type/nmo_object_guids.h"
#include "object/nmo_object_query.h"
#include "object/nmo_context.h"
#include "document/nmo_document.h"
#include "type/nmo_type_query.h"

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

static void create_document(nmo_context_t **out_ctx, nmo_document_t **out_doc)
{
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(doc);
    *out_ctx = ctx;
    *out_doc = doc;
}

static void destroy_document(nmo_context_t *ctx, nmo_document_t *doc)
{
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

static nmo_object_t *find_object(nmo_document_t *doc, nmo_object_id_t id)
{
    nmo_object_t *object = NULL;
    if (nmo_object_query_find_first(
            doc,
            &(nmo_object_query_t){.object_id = id},
            &object,
            NULL) != NMO_OK) {
        return NULL;
    }
    return object;
}

static void parse_obj_or_fail(
    nmo_arena_t *arena,
    const char *text,
    nmo_obj_data_t *out_data)
{
    ASSERT_EQ(NMO_OK, nmo_obj_parse(arena, text, strlen(text), out_data));
}

TEST(asset_edit_obj_mesh, imports_triangle_from_parsed_obj)
{
    nmo_context_t *ctx = NULL;
    nmo_document_t *doc = NULL;
    create_document(&ctx, &doc);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "obj mesh", &edit));
    nmo_object_id_t mesh_id = 0;
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_MESH,
                      .name = "TriangleMesh",
                  },
                  &mesh_id));

    nmo_arena_t *parse_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(parse_arena);
    nmo_obj_data_t obj = {0};
    parse_obj_or_fail(
        parse_arena,
        "v 0 0 0 1 0 0\n"
        "v 1 0 0 0 1 0\n"
        "v 0 1 0 0 0 1\n"
        "vt 0 0\n"
        "vt 1 0\n"
        "vt 0 1\n"
        "vn 0 0 1\n"
        "f 1/1/1 2/2/1 3/3/1\n",
        &obj);

    ASSERT_EQ(NMO_OK, nmo_asset_edit_set_obj_mesh(edit, mesh_id, &obj, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    nmo_object_t *mesh_object = find_object(doc, mesh_id);
    ASSERT_NOT_NULL(mesh_object);
    const nmo_mesh_state_t *mesh =
        (const nmo_mesh_state_t *)nmo_object_get_state(mesh_object);
    ASSERT_NOT_NULL(mesh);
    ASSERT_EQ(3u, mesh->vertex_count);
    ASSERT_EQ(1u, mesh->face_count);
    ASSERT_EQ(0u, mesh->line_count);
    ASSERT_EQ(1u, mesh->material_group_count);
    ASSERT_NOT_NULL(mesh->vertices);
    ASSERT_NOT_NULL(mesh->face_vertex_indices);
    ASSERT_NOT_NULL(mesh->vertex_colors);
    ASSERT_EQ(0xFFFF0000u, mesh->vertex_colors[0]);
    ASSERT_EQ(0xFF00FF00u, mesh->vertex_colors[1]);
    ASSERT_EQ(0xFF0000FFu, mesh->vertex_colors[2]);
    ASSERT_EQ(0u, mesh->face_vertex_indices[0]);
    ASSERT_EQ(1u, mesh->face_vertex_indices[1]);
    ASSERT_EQ(2u, mesh->face_vertex_indices[2]);
    /* The barycenter is the mean of the three vertices, not the box center. */
    ASSERT_FLOAT_EQ(1.0f / 3.0f, mesh->bary_center.x, 0.0001f);
    ASSERT_FLOAT_EQ(1.0f / 3.0f, mesh->bary_center.y, 0.0001f);
    ASSERT_FLOAT_EQ(0.0f, mesh->bary_center.z, 0.0001f);
    /* A new mesh is visible, and its faces take part in every channel. */
    ASSERT_EQ((uint32_t)(VXMESH_VISIBLE | VXMESH_RENDERCHANNELS), mesh->flags);
    ASSERT_EQ(0xFFFFu, mesh->faces[0].channel_mask);

    nmo_arena_destroy(parse_arena);
    destroy_document(ctx, doc);
}

TEST(asset_edit_obj_mesh, binds_named_obj_materials)
{
    nmo_context_t *ctx = NULL;
    nmo_document_t *doc = NULL;
    create_document(&ctx, &doc);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "obj material", &edit));
    nmo_object_id_t material_id = 0;
    nmo_object_id_t mesh_id = 0;
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_MATERIAL,
                      .name = "Red",
                  },
                  &material_id));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_MESH,
                      .name = "MaterialMesh",
                  },
                  &mesh_id));

    nmo_arena_t *parse_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(parse_arena);
    nmo_obj_data_t obj = {0};
    parse_obj_or_fail(
        parse_arena,
        "v 0 0 0\n"
        "v 1 0 0\n"
        "v 0 1 0\n"
        "usemtl Red\n"
        "f 1 2 3\n",
        &obj);

    nmo_asset_mesh_material_binding_t bindings[] = {
        {.name = "Red", .material_id = material_id},
    };
    ASSERT_EQ(NMO_OK,
              nmo_asset_edit_set_obj_mesh(
                  edit,
                  mesh_id,
                  &obj,
                  &(nmo_asset_mesh_import_options_t){
                      .materials = bindings,
                      .material_count = 1u,
                  }));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    nmo_object_t *mesh_object = find_object(doc, mesh_id);
    ASSERT_NOT_NULL(mesh_object);
    const nmo_mesh_state_t *mesh =
        (const nmo_mesh_state_t *)nmo_object_get_state(mesh_object);
    ASSERT_NOT_NULL(mesh);
    ASSERT_EQ(1u, mesh->material_group_count);
    ASSERT_NOT_NULL(mesh->material_groups);
    ASSERT_EQ(material_id, nmo_ref_runtime_id(
        &mesh->material_groups[0].material));

    nmo_arena_destroy(parse_arena);
    destroy_document(ctx, doc);
}

TEST(asset_edit_obj_mesh, rejects_wrong_class_material_binding)
{
    nmo_context_t *ctx = NULL;
    nmo_document_t *doc = NULL;
    create_document(&ctx, &doc);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "obj bad material", &edit));
    nmo_object_id_t wrong_id = 0;
    nmo_object_id_t mesh_id = 0;
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){.class_id = NMO_CID_CAMERA, .name = "Camera"},
                  &wrong_id));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){.class_id = NMO_CID_MESH, .name = "Mesh"},
                  &mesh_id));

    nmo_arena_t *parse_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(parse_arena);
    nmo_obj_data_t obj = {0};
    parse_obj_or_fail(parse_arena, "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n", &obj);

    ASSERT_NE(NMO_OK,
              nmo_asset_edit_set_obj_mesh(
                  edit,
                  mesh_id,
                  &obj,
                  &(nmo_asset_mesh_import_options_t){.default_material_id = wrong_id}));

    nmo_document_edit_rollback(edit);
    nmo_arena_destroy(parse_arena);
    destroy_document(ctx, doc);
}

TEST(asset_edit_obj_mesh, rejects_missing_face_array)
{
    nmo_context_t *ctx = NULL;
    nmo_document_t *doc = NULL;
    create_document(&ctx, &doc);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "obj missing faces", &edit));
    nmo_object_id_t mesh_id = 0;
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){.class_id = NMO_CID_MESH, .name = "Mesh"},
                  &mesh_id));

    nmo_obj_data_t obj = {
        .face_count = 1u,
        .faces = NULL,
    };
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_asset_edit_set_obj_mesh(edit, mesh_id, &obj, NULL));

    nmo_document_edit_rollback(edit);
    destroy_document(ctx, doc);
}

TEST(asset_edit_obj_mesh, rejects_missing_line_array)
{
    nmo_context_t *ctx = NULL;
    nmo_document_t *doc = NULL;
    create_document(&ctx, &doc);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "obj missing lines", &edit));
    nmo_object_id_t mesh_id = 0;
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){.class_id = NMO_CID_MESH, .name = "Mesh"},
                  &mesh_id));

    nmo_obj_data_t obj = {
        .line_count = 1u,
        .lines = NULL,
    };
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_asset_edit_set_obj_mesh(edit, mesh_id, &obj, NULL));

    nmo_document_edit_rollback(edit);
    destroy_document(ctx, doc);
}

TEST(asset_edit_obj_mesh, rejects_overflowing_line_count)
{
    nmo_context_t *ctx = NULL;
    nmo_document_t *doc = NULL;
    create_document(&ctx, &doc);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "obj overflow", &edit));
    nmo_object_id_t mesh_id = 0;
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){.class_id = NMO_CID_MESH, .name = "Mesh"},
                  &mesh_id));

    nmo_obj_line_t line = {0};
    nmo_obj_data_t obj = {
        .line_count = SIZE_MAX / 2u + 2u,
        .lines = &line,
    };
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_asset_edit_set_obj_mesh(edit, mesh_id, &obj, NULL));

    nmo_document_edit_rollback(edit);
    destroy_document(ctx, doc);
}

TEST(asset_edit_obj_mesh, rejects_overflowing_face_count)
{
    nmo_context_t *ctx = NULL;
    nmo_document_t *doc = NULL;
    create_document(&ctx, &doc);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "obj face overflow", &edit));
    nmo_object_id_t mesh_id = 0;
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){.class_id = NMO_CID_MESH, .name = "Mesh"},
                  &mesh_id));

    nmo_obj_face_t face = {0};
    nmo_obj_data_t obj = {
        .face_count = SIZE_MAX / 3u + 1u,
        .faces = &face,
    };
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_asset_edit_set_obj_mesh(edit, mesh_id, &obj, NULL));

    nmo_document_edit_rollback(edit);
    destroy_document(ctx, doc);
}

TEST(asset_edit_obj_mesh, rejects_overflowing_combined_vertex_count)
{
    nmo_context_t *ctx = NULL;
    nmo_document_t *doc = NULL;
    create_document(&ctx, &doc);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "obj combined overflow", &edit));
    nmo_object_id_t mesh_id = 0;
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){.class_id = NMO_CID_MESH, .name = "Mesh"},
                  &mesh_id));

    nmo_obj_face_t face = {0};
    nmo_obj_line_t line = {0};
    nmo_obj_data_t obj = {
        .face_count = SIZE_MAX / 3u,
        .faces = &face,
        .line_count = SIZE_MAX / 2u,
        .lines = &line,
    };
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_asset_edit_set_obj_mesh(edit, mesh_id, &obj, NULL));

    nmo_document_edit_rollback(edit);
    destroy_document(ctx, doc);
}

TEST(asset_edit_obj_mesh, imports_obj_from_file)
{
    const char *path = "test_asset_edit_obj_mesh_tmp.obj";
    remove(path);
    FILE *fp = fopen(path, "wb");
    ASSERT_NOT_NULL(fp);
    fputs("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n", fp);
    fclose(fp);

    nmo_context_t *ctx = NULL;
    nmo_document_t *doc = NULL;
    create_document(&ctx, &doc);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "obj file", &edit));
    nmo_object_id_t mesh_id = 0;
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){.class_id = NMO_CID_MESH, .name = "FileMesh"},
                  &mesh_id));

    ASSERT_EQ(NMO_OK, nmo_asset_edit_set_obj_mesh_from_file(edit, mesh_id, path, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    nmo_object_t *mesh_object = find_object(doc, mesh_id);
    ASSERT_NOT_NULL(mesh_object);
    const nmo_mesh_state_t *mesh =
        (const nmo_mesh_state_t *)nmo_object_get_state(mesh_object);
    ASSERT_NOT_NULL(mesh);
    ASSERT_EQ(3u, mesh->vertex_count);
    ASSERT_EQ(1u, mesh->face_count);

    destroy_document(ctx, doc);
    remove(path);
}

TEST(asset_edit_obj_mesh, binds_derived_entity_to_explicit_mesh)
{
    nmo_context_t *ctx = NULL;
    nmo_document_t *doc = NULL;
    create_document(&ctx, &doc);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "typed mesh", &edit));
    nmo_object_id_t camera_id = 0u;
    nmo_object_id_t mesh_id = 0u;
    nmo_object_id_t conflicting_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){
            .class_id = NMO_CID_CAMERA,
            .name = "Camera",
        },
        &camera_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){
            .class_id = NMO_CID_OBJECT,
            .name = "Typed mesh",
            .type_guid = CKPGUID_MESH,
        },
        &mesh_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){
            .class_id = NMO_CID_MESH,
            .name = "Conflicting mesh",
            .type_guid = CKPGUID_MATERIAL,
        },
        &conflicting_id));

    ASSERT_EQ(NMO_OK,
              nmo_asset_edit_bind_entity_mesh(edit, camera_id, mesh_id));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_asset_edit_bind_entity_mesh(
                  edit, camera_id, conflicting_id));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    nmo_3dentity_state_t *entity = (nmo_3dentity_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            nmo_context_get_type_registry(ctx),
            find_object(doc, camera_id),
            CKPGUID_3DENTITY);
    ASSERT_NOT_NULL(entity);
    ASSERT_EQ(mesh_id, nmo_ref_runtime_id(&entity->current_mesh));
    ASSERT_EQ(1u, entity->mesh_count);
    ASSERT_EQ(mesh_id, nmo_ref_runtime_id(&entity->mesh_ids[0]));

    destroy_document(ctx, doc);
}

TEST(asset_edit_obj_mesh, reimport_keeps_the_scripts_and_visibility_of_the_mesh)
{
    nmo_context_t *ctx = NULL;
    nmo_document_t *doc = NULL;
    create_document(&ctx, &doc);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "obj mesh", &edit));
    nmo_object_id_t mesh_id = 0;
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit, &(nmo_object_create_desc_t){.class_id = NMO_CID_MESH, .name = "Mesh"}, &mesh_id));

    nmo_object_t *mesh_object = find_object(doc, mesh_id);
    ASSERT_NOT_NULL(mesh_object);
    nmo_mesh_state_t *before = (nmo_mesh_state_t *)nmo_object_get_state(mesh_object);
    ASSERT_NOT_NULL(before);
    const uint32_t visibility = before->beobject.base.base.visibility_flags;
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(&before->beobject.scripts, 4321u));
    before->beobject.priority = 77;

    nmo_arena_t *parse_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(parse_arena);
    nmo_obj_data_t obj = {0};
    parse_obj_or_fail(parse_arena, "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n", &obj);
    ASSERT_EQ(NMO_OK, nmo_asset_edit_set_obj_mesh(edit, mesh_id, &obj, NULL));
    ASSERT_EQ(NMO_OK, nmo_asset_edit_set_obj_mesh(edit, mesh_id, &obj, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    const nmo_mesh_state_t *mesh =
        (const nmo_mesh_state_t *)nmo_object_get_state(find_object(doc, mesh_id));
    ASSERT_NOT_NULL(mesh);
    ASSERT_EQ(3u, mesh->vertex_count);
    ASSERT_EQ(1u, mesh->beobject.scripts.count);
    ASSERT_EQ(4321u, nmo_beobject_script_array_get_id(&mesh->beobject.scripts, 0));
    ASSERT_EQ(77, mesh->beobject.priority);
    ASSERT_EQ(visibility, mesh->beobject.base.base.visibility_flags);

    nmo_arena_destroy(parse_arena);
    destroy_document(ctx, doc);
}

TEST(asset_edit_obj_mesh, imported_normals_survive_finite_geometry_scales)
{
    const char *sources[] = {
        "v 0 0 0\nv 1e-30 0 0\nv 0 1e-30 0\nf 1 2 3\n",
        "v 0 0 0\nv 1e30 0 0\nv 0 1e30 0\nf 1 2 3\n"};
    for (size_t i = 0u; i < sizeof(sources) / sizeof(sources[0]); ++i) {
        nmo_context_t *ctx = NULL;
        nmo_document_t *doc = NULL;
        create_document(&ctx, &doc);
        nmo_document_edit_t *edit = NULL;
        ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "scaled normals", &edit));
        nmo_object_id_t mesh_id = 0u;
        ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit,
            &(nmo_object_create_desc_t){.class_id = NMO_CID_MESH, .name = "Scaled"}, &mesh_id));
        nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
        ASSERT_NOT_NULL(arena);
        nmo_obj_data_t obj = {0};
        parse_obj_or_fail(arena, sources[i], &obj);
        ASSERT_EQ(NMO_OK, nmo_asset_edit_set_obj_mesh(edit, mesh_id, &obj, NULL));
        ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
        const nmo_object_t *object = find_object(doc, mesh_id);
        ASSERT_NOT_NULL(object);
        const nmo_mesh_state_t *mesh = nmo_object_get_state(object);
        ASSERT_NOT_NULL(mesh);
        ASSERT_EQ(1u, mesh->face_count);
        ASSERT_TRUE(isfinite(mesh->faces[0].normal.z));
        ASSERT_FLOAT_EQ(1.0f, mesh->faces[0].normal.z, 1.0e-6f);
        ASSERT_TRUE(isfinite(mesh->radius) && mesh->radius > 0.0f);
        nmo_arena_destroy(arena);
        destroy_document(ctx, doc);
    }
}

/* More face corners than a mesh's 65535 vertices is fine when they share
   few distinct vertices: the limit is on the vertices, not the corners. */
TEST(asset_edit_obj_mesh, imports_more_corners_than_vertices_allow)
{
    static const char head[] = "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\n";
    static const char faces[] = "f 1 2 3\nf 1 3 4\n";
    const size_t pairs = 11000u; /* 22000 triangles, 66000 corners */
    size_t length = (sizeof(head) - 1u) + pairs * (sizeof(faces) - 1u);
    char *text = malloc(length + 1u);
    ASSERT_NOT_NULL(text);
    memcpy(text, head, sizeof(head) - 1u);
    for (size_t i = 0u; i < pairs; ++i) {
        memcpy(text + (sizeof(head) - 1u) + i * (sizeof(faces) - 1u), faces, sizeof(faces) - 1u);
    }
    text[length] = '\0';

    nmo_context_t *ctx = NULL;
    nmo_document_t *doc = NULL;
    create_document(&ctx, &doc);
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "shared corners", &edit));
    nmo_object_id_t mesh_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit,
        &(nmo_object_create_desc_t){.class_id = NMO_CID_MESH, .name = "Shared"}, &mesh_id));
    nmo_arena_t *arena = nmo_arena_create(NULL, 1u << 20);
    ASSERT_NOT_NULL(arena);
    nmo_obj_data_t obj = {0};
    parse_obj_or_fail(arena, text, &obj);
    ASSERT_EQ(NMO_OK, nmo_asset_edit_set_obj_mesh(edit, mesh_id, &obj, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    const nmo_object_t *object = find_object(doc, mesh_id);
    ASSERT_NOT_NULL(object);
    const nmo_mesh_state_t *mesh = nmo_object_get_state(object);
    ASSERT_NOT_NULL(mesh);
    ASSERT_EQ(4u, mesh->vertex_count);
    ASSERT_EQ(22000u, mesh->face_count);
    nmo_arena_destroy(arena);
    destroy_document(ctx, doc);
    free(text);
}

/* A mesh the import refuses says why, not only that an argument is invalid. */
TEST(asset_edit_obj_mesh, rejects_a_mesh_with_no_faces_saying_so)
{
    nmo_context_t *ctx = NULL;
    nmo_document_t *doc = NULL;
    create_document(&ctx, &doc);
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "no faces", &edit));
    nmo_object_id_t mesh_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit,
        &(nmo_object_create_desc_t){.class_id = NMO_CID_MESH, .name = "Empty"}, &mesh_id));
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    nmo_obj_data_t obj = {0};
    parse_obj_or_fail(arena, "v 0 0 0\nv 1 0 0\n", &obj);
    nmo_last_error_clear();
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_asset_edit_set_obj_mesh(edit, mesh_id, &obj, NULL));
    const char *message = nmo_last_error_message();
    ASSERT_NOT_NULL(message);
    ASSERT_TRUE(strstr(message, "no faces or lines") != NULL);
    nmo_arena_destroy(arena);
    nmo_document_edit_rollback(edit);
    destroy_document(ctx, doc);
}

TEST(asset_edit_obj_mesh, distinguishes_explicit_zero_vn_from_omitted_vn)
{
    struct {
        const char *obj_text;
        bool expect_zero_stored;
        bool expect_missing_flag;
    } cases[] = {
        {
            "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n",
            false,
            true,
        },
        {
            "v 0 0 0\nv 1 0 0\nv 0 1 0\nvn 0 0 0\nf 1 2 3\n",
            false,
            true,
        },
        {
            "v 0 0 0\nv 1 0 0\nv 0 1 0\nvn 0 0 0\nf 1//1 2//1 3//1\n",
            true,
            false,
        },
        {
            "v 0 0 0\nv 1 0 0\nv 0 1 0\nvn 0 0 1\nf 1//1 2//1 3//1\n",
            false,
            false,
        },
    };
    for (size_t i = 0u; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        nmo_context_t *ctx = NULL;
        nmo_document_t *doc = NULL;
        create_document(&ctx, &doc);
        nmo_document_edit_t *edit = NULL;
        ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "obj normals", &edit));
        nmo_object_id_t mesh_id = 0u;
        ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit,
            &(nmo_object_create_desc_t){.class_id = NMO_CID_MESH, .name = "NormMesh"}, &mesh_id));
        nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
        ASSERT_NOT_NULL(arena);
        nmo_obj_data_t obj = {0};
        parse_obj_or_fail(arena, cases[i].obj_text, &obj);
        ASSERT_EQ(NMO_OK, nmo_asset_edit_set_obj_mesh(edit, mesh_id, &obj, NULL));
        ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

        const nmo_object_t *object = find_object(doc, mesh_id);
        ASSERT_NOT_NULL(object);
        const nmo_mesh_state_t *mesh = nmo_object_get_state(object);
        ASSERT_NOT_NULL(mesh);
        ASSERT_EQ(cases[i].expect_zero_stored, mesh->zero_normals_stored);
        ASSERT_FLOAT_EQ(1.0f, mesh->faces[0].normal.z, 1.0e-6f);

        nmo_chunk_t *chunk = nmo_object_get_chunk((nmo_object_t *)object);
        ASSERT_NOT_NULL(chunk);
        ASSERT_EQ(NMO_OK, nmo_chunk_start_read(chunk));
        ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(chunk, CK_STATESAVE_MESHVERTICES));
        int32_t vcount = 0;
        uint32_t save_flags = 0u;
        ASSERT_EQ(NMO_OK, nmo_chunk_read_int(chunk, &vcount));
        ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(chunk, &save_flags));
        ASSERT_EQ(3, vcount);
        ASSERT_EQ(cases[i].expect_missing_flag, (save_flags & NMO_VERTEX_NORMALS_MISSING) != 0u);

        nmo_arena_destroy(arena);
        destroy_document(ctx, doc);
    }
}

TEST_MAIN_BEGIN()
REGISTER_TEST(asset_edit_obj_mesh, imports_triangle_from_parsed_obj);
REGISTER_TEST(asset_edit_obj_mesh, rejects_a_mesh_with_no_faces_saying_so);
REGISTER_TEST(asset_edit_obj_mesh, imports_more_corners_than_vertices_allow);
REGISTER_TEST(asset_edit_obj_mesh, binds_named_obj_materials);
REGISTER_TEST(asset_edit_obj_mesh, rejects_wrong_class_material_binding);
REGISTER_TEST(asset_edit_obj_mesh, rejects_missing_face_array);
REGISTER_TEST(asset_edit_obj_mesh, rejects_missing_line_array);
REGISTER_TEST(asset_edit_obj_mesh, rejects_overflowing_line_count);
REGISTER_TEST(asset_edit_obj_mesh, rejects_overflowing_face_count);
REGISTER_TEST(asset_edit_obj_mesh, rejects_overflowing_combined_vertex_count);
REGISTER_TEST(asset_edit_obj_mesh, imports_obj_from_file);
REGISTER_TEST(asset_edit_obj_mesh, binds_derived_entity_to_explicit_mesh);
REGISTER_TEST(asset_edit_obj_mesh, reimport_keeps_the_scripts_and_visibility_of_the_mesh);
REGISTER_TEST(asset_edit_obj_mesh, imported_normals_survive_finite_geometry_scales);
REGISTER_TEST(asset_edit_obj_mesh, distinguishes_explicit_zero_vn_from_omitted_vn);
TEST_MAIN_END()

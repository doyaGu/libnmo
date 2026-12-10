#include "../unit/engine_fixture.h"
#include "document/nmo_document_load.h"
#include "object/builtin/nmo_mesh_schemas.h"

typedef struct mesh_reads {
    uint32_t vertex_count;
    uint32_t face_count;
    nmo_vector_t vertex0;
    nmo_vector_t face0_corner0;
    nmo_vector_t face1_corner0;
} mesh_reads_t;

static void read_output(engine_fixture_t *f, const char *name, void *value, size_t size)
{
    nmo_object_t *param = nmo_object_repository_find_by_name(f->repo, name);
    ASSERT_NOT_NULL(param);
    ASSERT_EQ(NMO_CID_PARAMETEROUT, param->class_id);
    read_value(f, param->id, value, size);
}

static void start_copy(engine_fixture_t *f, const char *graph, const char *options, char path[1024])
{
    snprintf(path, 1024, "%s/mesh-%s-%s.nmo", NMO_TEST_SCRATCH_DIR, graph,
             *options ? "optimized" : "ordinary");
    char cmd[4096];
#ifdef _WIN32
    /* cmd.exe strips the outer quotes when the executable path is quoted. */
    const char *wrapper = "\"";
#else
    const char *wrapper = "";
#endif
    snprintf(cmd, sizeof(cmd), "%s\"%s\" convert copy %s --compress 9 -o \"%s\" \"%s/%s.nmo\"%s",
             wrapper, NMO_CLI_PATH, options, path, NMO_MESH_FIXTURES, graph, wrapper);
    ASSERT_EQ(0, system(cmd));

    f->ctx = nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(f->ctx);
    ASSERT_EQ(NMO_OK, nmo_document_load_file(f->ctx, path, NULL, &f->document));
    f->repo = nmo_document_internal_repository(f->document);
    ASSERT_EQ(NMO_OK, nmo_engine_create(f->document, NULL, &f->engine));
    ASSERT_EQ(NMO_OK, nmo_bb_virtools_register(f->engine));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f->engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f->engine, 16.0f));
}

static void run_copy(const char *graph, bool optimize, const char *first_material, mesh_reads_t *reads)
{
    char path[1024];
    engine_fixture_t f = {0};
    start_copy(&f, graph, optimize ? "--optimize" : "", path);
    read_output(&f, "Vertices", &reads->vertex_count, sizeof(reads->vertex_count));
    read_output(&f, "Faces", &reads->face_count, sizeof(reads->face_count));
    read_output(&f, "Vertex0", &reads->vertex0, sizeof(reads->vertex0));
    read_output(&f, "Face0Corner0", &reads->face0_corner0, sizeof(reads->face0_corner0));
    read_output(&f, "Face1Corner0", &reads->face1_corner0, sizeof(reads->face1_corner0));

    /* Resolve expected references in each loaded file, since save may renumber objects. */
    const char *outputs[] = {"CurrentA", "CurrentB", "MeshSlot0", "MeshSlot1", "FaceMaterial0", "FaceMaterial1"};
    const char *targets[] = {"MeshA", "MeshB", "MeshA", "MeshB", first_material, "A"};
    for (size_t i = 0; i < sizeof(outputs) / sizeof(outputs[0]); ++i) {
        nmo_object_id_t actual = 0;
        read_output(&f, outputs[i], &actual, sizeof(actual));
        ASSERT_STR_EQ(targets[i], nmo_engine_object_name(f.engine, actual));
    }
    fixture_end(&f);
    remove(path);
}

static void check_graph(const char *graph, const char *first_material, uint32_t vertices,
                        uint32_t faces, float vertex0_x)
{
    mesh_reads_t plain = {0}, optimized = {0};
    run_copy(graph, false, first_material, &plain);
    run_copy(graph, true, first_material, &optimized);
    ASSERT_EQ(vertices, plain.vertex_count);
    ASSERT_EQ(faces, plain.face_count);
    ASSERT_FLOAT_EQ(vertex0_x, plain.vertex0.x, 0.0f);
    ASSERT_FLOAT_EQ(0.0f, plain.face0_corner0.x, 0.0f);
    ASSERT_FLOAT_EQ(10.0f, plain.face1_corner0.x, 0.0f);
    ASSERT_EQ(plain.vertex_count, optimized.vertex_count);
    ASSERT_EQ(plain.face_count, optimized.face_count);
    ASSERT_MEM_EQ(&plain.vertex0, &optimized.vertex0, sizeof(plain.vertex0));
    ASSERT_MEM_EQ(&plain.face0_corner0, &optimized.face0_corner0, sizeof(plain.face0_corner0));
    ASSERT_MEM_EQ(&plain.face1_corner0, &optimized.face1_corner0, sizeof(plain.face1_corner0));
}

TEST(cli_mesh_optimize, preserves_unused_and_duplicate_vertices_and_face_material_order)
{
    check_graph("mixed-materials", "B", 6, 2, 99.0f);
}

TEST(cli_mesh_optimize, preserves_corner_order_within_a_material)
{
    check_graph("same-material", "A", 6, 2, 99.0f);
}

TEST(cli_mesh_optimize, preserves_face_and_fetch_order_with_all_vertices_in_use)
{
    check_graph("disconnected", "A", 7, 3, 0.0f);
}

typedef struct normal_reads {
    uint32_t vertex[3];
    uint32_t face[3];
    bool derived;
} normal_reads_t;

static void read_normals(const char *graph, const char *options, normal_reads_t *reads)
{
    engine_fixture_t f = {0};
    char path[1024];
    start_copy(&f, graph, options, path);
    nmo_object_t *mesh = nmo_object_repository_find_by_name(f.repo, "ProbeMesh");
    ASSERT_NOT_NULL(mesh);
    reads->derived = nmo_mesh_normals_are_derived(nmo_object_get_state(mesh));
    read_output(&f, "Vertex0", reads->vertex, sizeof(reads->vertex));
    read_output(&f, "Face0", reads->face, sizeof(reads->face));
    fixture_end(&f);
    remove(path);
}

static void check_normals(const char *graph, const char *options, uint32_t x, uint32_t z,
                          bool should_omit)
{
    normal_reads_t ordinary = {0}, optimized = {0};
    read_normals(graph, "", &ordinary);
    read_normals(graph, options, &optimized);
    const uint32_t expected_vertex[] = {x, 0, z};
    const uint32_t expected_face[] = {0, 0, 0x3f800000};
    ASSERT_MEM_EQ(expected_vertex, ordinary.vertex, sizeof(expected_vertex));
    ASSERT_MEM_EQ(expected_face, ordinary.face, sizeof(expected_face));
    ASSERT_MEM_EQ(ordinary.vertex, optimized.vertex, sizeof(ordinary.vertex));
    ASSERT_MEM_EQ(ordinary.face, optimized.face, sizeof(ordinary.face));
    ASSERT_FALSE(ordinary.derived);
    ASSERT_EQ(should_omit, optimized.derived);
}

TEST(cli_mesh_optimize, preserves_normals_within_tolerance)
{
    check_normals("normal-within", "--optimize --normal-tol 0.001", 0x3983126f, 0x3f7fffff, false);
}

TEST(cli_mesh_optimize, preserves_explicit_prelit_normals)
{
    check_normals("normal-prelit", "--optimize", 0x3f19999a, 0x3f4ccccc, false);
}

TEST(cli_mesh_optimize, preserves_negative_zero_normal_components)
{
    check_normals("normal-signed-zero", "--optimize --normal-tol 0", 0x80000000, 0x3f800000, false);
}

TEST(cli_mesh_optimize, omits_bitwise_reconstructible_normals)
{
    check_normals("normal-exact", "--optimize", 0, 0x3f800000, true);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(cli_mesh_optimize, preserves_normals_within_tolerance);
REGISTER_TEST(cli_mesh_optimize, preserves_explicit_prelit_normals);
REGISTER_TEST(cli_mesh_optimize, preserves_negative_zero_normal_components);
REGISTER_TEST(cli_mesh_optimize, omits_bitwise_reconstructible_normals);
REGISTER_TEST(cli_mesh_optimize, preserves_unused_and_duplicate_vertices_and_face_material_order);
REGISTER_TEST(cli_mesh_optimize, preserves_corner_order_within_a_material);
REGISTER_TEST(cli_mesh_optimize, preserves_face_and_fetch_order_with_all_vertices_in_use);
TEST_MAIN_END()

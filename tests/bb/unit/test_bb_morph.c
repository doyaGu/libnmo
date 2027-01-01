#include "bb_fixture.h"
#include "engine/kernel/entity3d/transform.h"
#include "engine/motion/animation/animation.h"
#include "engine/nmo_engine_render.h"
#include "document/nmo_document_load.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_animation_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "fixtures/engine_morph_samples.h"

#include <math.h>
#include <stdio.h>

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static nmo_object_id_t morph_mesh(engine_fixture_t *f, uint32_t count)
{
    nmo_object_id_t mesh = fixture_create(f, NMO_CID_MESH, "Mesh");
    nmo_mesh_state_t *state = fixture_state(f, mesh);
    nmo_3dentity_state_t *entity = fixture_state(f, f->owner_id);
    if (state == NULL || entity == NULL) return 0;
    state->vertex_count = count;
    state->vertices = nmo_arena_alloc(nmo_document_internal_arena(f->document),
                                      count * sizeof(*state->vertices), _Alignof(nmo_vertex_t));
    state->vertex_colors = nmo_arena_alloc(nmo_document_internal_arena(f->document), count * sizeof(uint32_t), 4);
    state->vertex_specular = nmo_arena_alloc(nmo_document_internal_arena(f->document), count * sizeof(uint32_t), 4);
    if (state->vertices == NULL || state->vertex_colors == NULL || state->vertex_specular == NULL) return 0;
    memset(state->vertices, 0, count * sizeof(*state->vertices));
    for (uint32_t v = 0; v < count; v++) {
        state->vertices[v].position = (nmo_vector_t){123, 234, 345};
        state->vertices[v].normal = (nmo_vector_t){0, 1, 0};
        state->vertices[v].uv = (nmo_vector2_t){0.125f * (float)v, 0.75f};
        state->vertex_colors[v] = 0xffffffffu;
        state->vertex_specular[v] = 0;
    }
    entity->current_mesh = nmo_ref_from_id(mesh);
    return mesh;
}

static nmo_vector_t expected_normal(uint32_t word)
{
    double pitch = (word & 16383) * (6.28318530717958647692 / 16384);
    double yaw = ((word >> 16) & 16383) * (6.28318530717958647692 / 16384);
    return (nmo_vector_t){(float)(sin(yaw) * cos(pitch)), (float)-sin(pitch), (float)(cos(yaw) * cos(pitch))};
}

/* Split the packed fixture into NEWDATA/LEGACY arrays. Mode 2 supplies both
 * normal sections, with conflicting COMP data to check conversion precedence. */
static bool separate_morph(engine_fixture_t *f, nmo_objectanimation_state_t *state, int mode)
{
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    nmo_objanim_controller_t controller = {NMO_OBJANIM_CONTROLLER_MORPH, 0,
                                           sizeof(PackedNormalsWords), (void *)PackedNormalsWords};
    nmo_objanim_morph_info_t info;
    if (!nmo_objanim_morph_controller_info(&controller, &info)) return false;
    state->has_morph_counts = 1;
    state->morph_key_count = (int32_t)info.key_count;
    state->morph_vertex_count = (int32_t)info.vertex_count;
    state->morph_key_parsed_count = info.key_count;
    state->morph_keys = nmo_arena_alloc(arena, info.key_count * sizeof(*state->morph_keys), _Alignof(nmo_objanim_morph_key_t));
    if (mode) {
        state->morph_comp_count = info.key_count;
        state->morph_comp_sizes = nmo_arena_alloc(arena, info.key_count * sizeof(uint32_t), _Alignof(uint32_t));
        state->morph_comp_data = nmo_arena_alloc(arena, info.key_count * sizeof(void *), _Alignof(void *));
    }
    if (mode >= 2) {
        state->morph_normals_count = info.key_count;
        state->morph_normals_sizes = nmo_arena_alloc(arena, info.key_count * sizeof(uint32_t), _Alignof(uint32_t));
        state->morph_normals_data = nmo_arena_alloc(arena, info.key_count * sizeof(void *), _Alignof(void *));
    }
    if (!state->morph_keys || (mode && (!state->morph_comp_sizes || !state->morph_comp_data)) ||
        (mode >= 2 && (!state->morph_normals_sizes || !state->morph_normals_data))) return false;
    for (uint32_t i = 0; i < info.key_count; i++) {
        const float *positions;
        const uint8_t *normals;
        nmo_objanim_morph_controller_key(&controller, &info, i, &state->morph_keys[i].time_step, &positions, &normals);
        state->morph_keys[i].data_size = info.vertex_count * 12;
        state->morph_keys[i].data = (void *)positions;
        if (mode) {
            state->morph_comp_sizes[i] = info.vertex_count * 4;
            state->morph_comp_data[i] = mode == 2
                ? nmo_arena_alloc(arena, info.vertex_count * 4, 4) : (void *)normals;
            if (state->morph_comp_data[i] == NULL) return false;
            if (mode == 2) memset(state->morph_comp_data[i], 0, info.vertex_count * 4);
        }
        if (mode >= 2) {
            state->morph_normals_sizes[i] = mode == 3 ? 0 : info.vertex_count * 8;
            uint32_t *old = nmo_arena_alloc(arena, info.vertex_count * 8, 4);
            if (old == NULL) return false;
            state->morph_normals_data[i] = mode == 3 ? NULL : old;
            for (uint32_t v = 0; v < info.vertex_count; v++) {
                uint32_t word;
                memcpy(&word, normals + v * 4, 4);
                old[v*2] = 0x12340000u | (word & 65535);
                old[v*2+1] = 0x56780000u | (word >> 16);
            }
        }
    }
    return true;
}

TEST(engine_morph, saved_global_playback_supports_all_morph_storage_formats)
{
    const nmo_objectanimation_format_t formats[] = {CKOBJANIM_FORMAT_CONTROLLERS,
        CKOBJANIM_FORMAT_NEWDATA, CKOBJANIM_FORMAT_NEWDATA, CKOBJANIM_FORMAT_LEGACY};
    for (size_t c = 0; c < COUNT(formats); c++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t mesh = morph_mesh(&f, 4);
        nmo_object_id_t part = fixture_create(&f, NMO_CID_OBJECTANIMATION, "Part");
        nmo_object_id_t global = fixture_create(&f, NMO_CID_KEYEDANIMATION, "Global");
        ASSERT_TRUE(mesh != 0 && part != 0 && global != 0);
        nmo_objectanimation_state_t *state = fixture_state(&f, part);
        nmo_keyedanimation_state_t *keyed = fixture_state(&f, global);
        state->entity = nmo_ref_from_id(f.owner_id);
        state->format = formats[c];
        state->has_length = 1;
        state->length = 24;
        nmo_objanim_controller_t controller = {NMO_OBJANIM_CONTROLLER_MORPH, 0,
                                               sizeof(PackedNormalsWords), (void *)PackedNormalsWords};
        if (c == 0) {
            state->controller_count = 1;
            state->controllers = &controller;
        } else {
            ASSERT_TRUE(separate_morph(&f, state, c == 3 ? 0 : (int)c));
        }
        if (c == 3) {
            nmo_object_t *object = nmo_object_repository_find_by_id(f.repo, part);
            object->chunk = nmo_chunk_create(nmo_document_internal_arena(f.document));
            ASSERT_NOT_NULL(object->chunk);
            object->chunk->class_id = NMO_CID_OBJECTANIMATION;
            object->chunk->data_version = 0;
        }
        nmo_ref_t part_ref = nmo_ref_from_id(part);
        keyed->animation_count = 1;
        keyed->animation_ids = &part_ref;
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        nmo_object_id_t play = fixture_block(&f, NMO_GUID(0x1c9236e1, 0x42f40996), "Play");
        ASSERT_TRUE(play != 0);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, play, 0), 0);
        const nmo_object_id_t pins[] = {BLOCK_PIN(&f, play, 0), BLOCK_PIN(&f, play, 1)};
        char global_id[32];
        snprintf(global_id, sizeof(global_id), "%u", global);
        const char *values[] = {global_id, "8"};
        for (size_t i = 0; i < COUNT(pins); i++) {
            nmo_object_id_t source = 0;
            ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, pins[i], &source));
            ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, source, values[i]));
        }
        fixture_commit(&f, NULL);
        const char *path = NMO_TEST_SCRATCH_FILE("engine_morph.cmo");
        nmo_status_t status = nmo_document_internal_save_file(f.document, path, NULL, NULL);
        if (status != NMO_OK) fprintf(stderr, "Morph format %zu save: %s\n", c, nmo_last_error_message());
        ASSERT_EQ(NMO_OK, status);
        nmo_document_t *document = NULL;
        nmo_engine_t *engine = NULL;
        ASSERT_EQ(NMO_OK, nmo_document_load_file(f.ctx, path, NULL, &document));
        ASSERT_EQ(NMO_OK, nmo_engine_create(document, NULL, &engine));
        ASSERT_EQ(NMO_OK, nmo_bb_virtools_register(engine));
        ASSERT_EQ(NMO_OK, nmo_engine_start(engine, NMO_ENGINE_START_ALL));
        nmo_object_id_t loaded_mesh = nmo_engine_object_named(engine, "Mesh", NMO_CID_MESH);
        nmo_object_id_t loaded_part = nmo_engine_object_named(engine, "Part", NMO_CID_OBJECTANIMATION);
        ASSERT_TRUE(loaded_mesh != 0 && loaded_part != 0);
        const nmo_object_repository_t *repo = nmo_document_get_repository(document);
        const nmo_mesh_state_t *original = nmo_object_get_state(nmo_object_repository_find_by_id(repo, loaded_mesh));
        const nmo_objectanimation_state_t *saved = nmo_object_get_state(nmo_object_repository_find_by_id(repo, loaded_part));
        ASSERT_EQ(formats[c], saved->format);
        nmo_vertex_t vertices[4];
        memcpy(vertices, original->vertices, sizeof(vertices));
        ASSERT_EQ(NMO_OK, nmo_engine_step(engine, 2));
        ASSERT_EQ(NMO_OK, nmo_engine_step(engine, 2));
        nmo_engine_mesh_t runtime;
        ASSERT_TRUE(nmo_engine_mesh(engine, loaded_mesh, &runtime));
        for (int v = 0; v < 4; v++) {
            const nmo_vector_t *p = &runtime.vertices[v].position;
            ASSERT_FLOAT_EQ(PackedNormalsSamples[6].positions[v][0], p->x, 0.00001f);
            ASSERT_FLOAT_EQ(PackedNormalsSamples[6].positions[v][1], p->y, 0.00001f);
            ASSERT_FLOAT_EQ(PackedNormalsSamples[6].positions[v][2], p->z, 0.00001f);
            nmo_vector_t n = c == 3 ? (nmo_vector_t){0} : expected_normal(PackedNormalsSamples[6].normals[v]);
            ASSERT_FLOAT_EQ(n.x, runtime.vertices[v].normal.x, 0.000001f);
            ASSERT_FLOAT_EQ(n.y, runtime.vertices[v].normal.y, 0.000001f);
            ASSERT_FLOAT_EQ(n.z, runtime.vertices[v].normal.z, 0.000001f);
        }
        uint32_t version = runtime.version;
        ASSERT_EQ(NMO_OK, nmo_engine_step(engine, 6));
        ASSERT_TRUE(nmo_engine_mesh(engine, loaded_mesh, &runtime));
        ASSERT_TRUE(runtime.version > version);
        ASSERT_FLOAT_EQ(3, runtime.vertices[0].position.x, 0.00001f);
        ASSERT_FLOAT_EQ(7, runtime.vertices[0].position.y, 0.00001f);
        ASSERT_FLOAT_EQ(-4, runtime.vertices[0].position.z, 0.00001f);
        ASSERT_EQ(0, memcmp(vertices, original->vertices, sizeof(vertices)));
        if (c == 0) {
            ASSERT_EQ(sizeof(PackedNormalsWords), saved->controllers[0].data_size);
            ASSERT_EQ(0, memcmp(PackedNormalsWords, saved->controllers[0].data, sizeof(PackedNormalsWords)));
        } else {
            ASSERT_EQ(3u, saved->morph_key_parsed_count);
            for (uint32_t i = 0; i < saved->morph_key_parsed_count; i++) {
                ASSERT_EQ(state->morph_keys[i].data_size, saved->morph_keys[i].data_size);
                ASSERT_EQ(0, memcmp(state->morph_keys[i].data, saved->morph_keys[i].data, saved->morph_keys[i].data_size));
            }
        }
        nmo_engine_destroy(engine);
        nmo_document_release(document);
        fixture_end(&f);
        remove(path);
    }
}

static nmo_object_id_t morph_blend(engine_fixture_t *f, nmo_object_id_t a, nmo_object_id_t b, float length)
{
    nmo_object_id_t id = fixture_create(f, NMO_CID_OBJECTANIMATION, "Blend");
    nmo_objectanimation_state_t *state = fixture_state(f, id);
    if (state == NULL) return 0;
    state->format = CKOBJANIM_FORMAT_CONTROLLERS;
    state->entity = nmo_ref_from_id(f->owner_id);
    state->has_length = state->has_merge = 1;
    state->length = length;
    state->flags = CK_OBJECTANIMATION_MERGED;
    state->merge_factor = 0.5f;
    state->anim1 = nmo_ref_from_id(a);
    state->anim2 = nmo_ref_from_id(b);
    return id;
}

TEST(engine_morph, loaded_global_composition_blends_pose_and_mesh_in_all_formats)
{
    const nmo_objectanimation_format_t formats[] = {CKOBJANIM_FORMAT_CONTROLLERS,
        CKOBJANIM_FORMAT_NEWDATA, CKOBJANIM_FORMAT_LEGACY, CKOBJANIM_FORMAT_SHARED};
    for (size_t c = 0; c < COUNT(formats); c++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t mesh = morph_mesh(&f, 2);
        nmo_object_id_t a = fixture_create(&f, NMO_CID_OBJECTANIMATION, "A");
        nmo_object_id_t b = fixture_create(&f, NMO_CID_OBJECTANIMATION, "B");
        nmo_object_id_t merged = morph_blend(&f, a, b, 40);
        nmo_object_id_t global = fixture_create(&f, NMO_CID_KEYEDANIMATION, "Global");
        ASSERT_TRUE(mesh != 0 && merged != 0 && global != 0);
        float pa[] = {0, 0,0,0, 8, 8,0,0}, pb[] = {0, 100,0,0, 20, 120,0,0};
        struct { uint32_t header[3]; struct { float time, positions[2][3]; uint32_t normals[2]; } keys[2]; } blobs[2] = {
            {{2,2,1}, {{0,{{0,0,0},{1,0,0}},{0,0}}, {8,{{8,0,0},{9,0,0}},{0,0}}}},
            {{2,2,1}, {{0,{{100,0,0},{101,0,0}},{0x10000000u,0x10000000u}},
                      {20,{{120,0,0},{121,0,0}},{0x10000000u,0x10000000u}}}},
        };
        nmo_objanim_controller_t ca[] = {{0x637c4301u,2,sizeof(pa),pa},
            {NMO_OBJANIM_CONTROLLER_MORPH,0,sizeof(blobs[0]),&blobs[0]}};
        nmo_objanim_controller_t cb[] = {{0x637c4301u,2,sizeof(pb),pb},
            {NMO_OBJANIM_CONTROLLER_MORPH,0,sizeof(blobs[1]),&blobs[1]}};
        nmo_objectanimation_state_t *first = fixture_state(&f, a), *second = fixture_state(&f, b), *blend = fixture_state(&f, merged);
        first->format = second->format = CKOBJANIM_FORMAT_CONTROLLERS;
        first->has_length = second->has_length = 1;
        first->length = 8; second->length = 20;
        first->controller_count = second->controller_count = 2;
        first->controllers = ca; second->controllers = cb;
        blend->format = formats[c];
        blend->merge_factor = 0.25f;
        if (formats[c] == CKOBJANIM_FORMAT_SHARED) {
            nmo_object_id_t owner = fixture_create(&f, NMO_CID_OBJECTANIMATION, "Shared Keys");
            nmo_objectanimation_state_t *keys = fixture_state(&f, owner);
            keys->format = CKOBJANIM_FORMAT_CONTROLLERS;
            keys->has_length = 1;
            keys->length = 40;
            keys->flags = CK_OBJECTANIMATION_IGNOREPOS | CK_OBJECTANIMATION_IGNOREMORPH;
            blend->has_shared_anim = 1;
            blend->shared_anim = nmo_ref_from_id(owner);
        }
        if (formats[c] == CKOBJANIM_FORMAT_LEGACY) {
            nmo_object_t *object = nmo_object_repository_find_by_id(f.repo, merged);
            object->chunk = nmo_chunk_create(nmo_document_internal_arena(f.document));
            ASSERT_NOT_NULL(object->chunk);
            object->chunk->class_id = NMO_CID_OBJECTANIMATION;
            object->chunk->data_version = 0;
        }
        nmo_keyedanimation_state_t *keyed = fixture_state(&f, global);
        nmo_ref_t part = nmo_ref_from_id(merged);
        keyed->animation_count = 1;
        keyed->animation_ids = &part;
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        nmo_object_id_t play = fixture_block(&f, NMO_GUID(0x1c9236e1,0x42f40996), "Play");
        ASSERT_TRUE(play != 0);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, play, 0), 0);
        char global_id[32];
        snprintf(global_id, sizeof(global_id), "%u", global);
        const char *values[] = {global_id,"8"};
        for (uint32_t pin = 0; pin < 2; pin++) {
            nmo_object_id_t source = 0;
            ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, BLOCK_PIN(&f, play, pin), &source));
            ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, source, values[pin]));
        }
        fixture_commit(&f, NULL);
        const char *path = NMO_TEST_SCRATCH_FILE("engine_composition.cmo");
        ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(f.document, path, NULL, NULL));
        nmo_document_t *document = NULL;
        nmo_engine_t *engine = NULL;
        ASSERT_EQ(NMO_OK, nmo_document_load_file(f.ctx, path, NULL, &document));
        ASSERT_EQ(NMO_OK, nmo_engine_create(document, NULL, &engine));
        ASSERT_EQ(NMO_OK, nmo_bb_virtools_register(engine));
        ASSERT_EQ(NMO_OK, nmo_engine_start(engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(engine, 2));
        ASSERT_EQ(NMO_OK, nmo_engine_step(engine, 2));
        nmo_object_id_t loaded_mesh = nmo_engine_object_named(engine, "Mesh", NMO_CID_MESH);
        nmo_object_id_t target = nmo_engine_object_named(engine, "Owner", NMO_CID_3DENTITY);
        nmo_object_id_t loaded_blend = nmo_engine_object_named(engine, "Blend", NMO_CID_OBJECTANIMATION);
        ASSERT_TRUE(loaded_mesh != 0 && target != 0 && loaded_blend != 0);
        const nmo_object_repository_t *repo = nmo_document_get_repository(document);
        const nmo_objectanimation_state_t *saved = nmo_object_get_state(nmo_object_repository_find_by_id(repo, loaded_blend));
        ASSERT_EQ(formats[c], saved->format);
        ASSERT_TRUE(saved->has_merge);
        ASSERT_FLOAT_EQ(0.25f, saved->merge_factor, 0);
        nmo_engine_mesh_t runtime;
        float matrix[16];
        ASSERT_TRUE(nmo_engine_mesh(engine, loaded_mesh, &runtime));
        ASSERT_TRUE(nmo_engine_entity_world_matrix(engine, target, matrix));
        ASSERT_FLOAT_EQ(27.75f, matrix[12], 0.00001f);
        nmo_vector_t normal = expected_normal(1024u << 16);
        for (int v = 0; v < 2; v++) {
            ASSERT_FLOAT_EQ(27.75f+v, runtime.vertices[v].position.x, 0.00001f);
            ASSERT_FLOAT_EQ(normal.x, runtime.vertices[v].normal.x, 0.000001f);
            ASSERT_FLOAT_EQ(normal.z, runtime.vertices[v].normal.z, 0.000001f);
        }
        uint32_t version = runtime.version;
        ASSERT_EQ(NMO_OK, nmo_engine_step(engine, 6));
        ASSERT_TRUE(nmo_engine_mesh(engine, loaded_mesh, &runtime));
        ASSERT_TRUE(runtime.version > version);
        ASSERT_FLOAT_EQ(36, runtime.vertices[0].position.x, 0.00001f);
        ASSERT_TRUE(nmo_engine_entity_world_matrix(engine, target, matrix));
        ASSERT_FLOAT_EQ(36, matrix[12], 0.00001f);
        const nmo_mesh_state_t *original = nmo_object_get_state(nmo_object_repository_find_by_id(repo, loaded_mesh));
        ASSERT_FLOAT_EQ(123, original->vertices[0].position.x, 0);
        nmo_object_id_t loaded_first = nmo_engine_object_named(engine, "A", NMO_CID_OBJECTANIMATION);
        const nmo_objectanimation_state_t *saved_first = nmo_object_get_state(nmo_object_repository_find_by_id(repo, loaded_first));
        ASSERT_NOT_NULL(saved_first);
        ASSERT_EQ(2u, saved_first->controller_count);
        ASSERT_EQ(sizeof(blobs[0]), saved_first->controllers[1].data_size);
        ASSERT_EQ(0, memcmp(&blobs[0], saved_first->controllers[1].data, sizeof(blobs[0])));
        nmo_engine_destroy(engine);
        nmo_document_release(document);
        fixture_end(&f);
        remove(path);
    }
}

TEST(engine_morph, read_only_mesh_query_preserves_world_and_checkpoint_source)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t mat = fixture_create(&f, NMO_CID_MATERIAL, "ChannelMat");
    nmo_object_id_t mesh = morph_mesh(&f, 3);
    nmo_mesh_state_t *geometry = fixture_state(&f, mesh);
    uint16_t indices[] = {0, 1, 2};
    nmo_face_t face = {0};
    nmo_material_channel_t channel = {0};
    nmo_vector_t raw_normal = {0.0f, 0.0f, 0.0f};
    geometry->vertices[0] = (nmo_vertex_t){.position = {0, 0, 0}, .normal = raw_normal};
    geometry->vertices[1] = (nmo_vertex_t){.position = {0, 0, 2}, .normal = raw_normal};
    geometry->vertices[2] = (nmo_vertex_t){.position = {2, 0, 0}, .normal = raw_normal};
    geometry->face_count = 1;
    geometry->face_vertex_indices = indices;
    geometry->faces = &face;
    channel.material = nmo_ref_from_id(mat);
    channel.flags = 0x00000001u | 0x00800000u;
    geometry->has_material_channels = 1;
    geometry->material_channel_count = 1;
    geometry->material_channels = &channel;
    fixture_begin_edit(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 64u * 1024u * 1024u;
#endif
    fixture_commit(&f, NULL);
#ifdef NMO_HAS_CHECKPOINTS
    fixture_attach_stub_checkpoint_provider(&f);
#endif

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    const nmo_mesh_state_t *before_state = eng_mesh_state(f.engine, mesh);
    ASSERT_NOT_NULL(before_state);
    const nmo_vertex_t *world_verts_before = before_state->vertices;
    ASSERT_TRUE(nmo_mesh_normals_are_derived(before_state));

    nmo_engine_mesh_t view = {0};
    ASSERT_TRUE(nmo_engine_mesh(f.engine, mesh, &view));
    ASSERT_EQ(0u, view.version);
    ASSERT_NOT_NULL(view.vertices);
    ASSERT_TRUE(view.vertices != world_verts_before);
    ASSERT_FLOAT_EQ(1.0f, view.vertices[0].normal.y, 0.0001f);
    ASSERT_EQ(1, view.channel_count);
    ASSERT_NOT_NULL(view.channels);
    ASSERT_EQ(mat, view.channels[0].material);

    /* Querying did not materialize a mutable handle or alter world normals. */
    const nmo_mesh_state_t *after_state = eng_mesh_state(f.engine, mesh);
    ASSERT_TRUE(after_state->vertices == world_verts_before);
    ASSERT_FLOAT_EQ(0.0f, after_state->vertices[0].normal.y, 0.0001f);
    ASSERT_NULL(eng_mesh_handle_find(f.engine, mesh));

#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *snap_a = NULL;
    nmo_engine_checkpoint_t *snap_b = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(
        f.engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &snap_a));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(
        f.engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &snap_b));
    /* Read-only mesh query between capture and source restore must not taint live state. */
    ASSERT_TRUE(nmo_engine_mesh(f.engine, mesh, &view));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, snap_b));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore_timed(f.engine, snap_a, snap_b, NULL));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, snap_a));
    nmo_engine_checkpoint_destroy(snap_b);
    nmo_engine_checkpoint_destroy(snap_a);
#endif

    fixture_end(&f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_morph, saved_global_playback_supports_all_morph_storage_formats);
REGISTER_TEST(engine_morph, loaded_global_composition_blends_pose_and_mesh_in_all_formats);
REGISTER_TEST(engine_morph, read_only_mesh_query_preserves_world_and_checkpoint_source);
TEST_MAIN_END()

/**
 * @file engine_fixture.h
 * @brief Behavior graphs built with script edits, for the engine tests.
 *
 * A document with one 3D entity owning scripts, each with a single input,
 * and an open script edit to add building blocks to them. Committing builds
 * the engine. The helpers that return a value return 0 on failure; the
 * caller's next check fails.
 */

#ifndef NMO_TEST_ENGINE_FIXTURE_H
#define NMO_TEST_ENGINE_FIXTURE_H

#include "test_framework.h"

#include "nmo_engine.h"
#include "engine/engine_internal.h"
#include "engine/kernel/entity3d/curve.h"
#include "engine/kernel/graph/synchro.h"
#include "engine/objects/entity2d/entity2d.h"
#include "engine/objects/material/material.h"
#include "engine/objects/mesh/mesh.h"
#include "engine/objects/sprite3d/sprite3d.h"
#include "engine/objects/texture/texture.h"
#include "engine/render/context/context.h"
#include "engine/render/effects/effects.h"
#include "engine/render/environment/environment.h"
#include "engine/render/frame/frame.h"
#include "engine/render/lighting/lighting.h"
#include "engine/render/view/view.h"
#include "engine/render/visibility/visibility.h"
#include "engine/motion/animation/animation.h"
#include "engine/motion/animation/animation_character.h"
#include "engine/motion/floor/floor.h"
#include "engine/motion/grid/grid.h"
#include "engine/motion/kinematic/kinematic.h"
#include "engine/motion/physics/runtime.h"
#include "engine/io/audio/audio.h"
#include "engine/io/audio/audio_midi.h"
#include "engine/io/input/input.h"
#include "engine/io/media/media.h"
#include "engine/services/mesh_edit/mesh_edit.h"
#include "edit/nmo_script_edit.h"
#ifdef NMO_HAS_CHECKPOINTS
#include "engine/nmo_engine_checkpoint_provider.h"
#endif
#include "core/nmo_arena.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_data.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_behaviorio_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_manager_guids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_statesave_ids.h"
#include "document/nmo_document.h"
#include "document/document_internal.h"

#include <string.h>

#define ENGINE_FIXTURE_MAX_VALUES 32

typedef struct engine_fixture_value {
    nmo_object_id_t param;
    uint8_t bytes[16];
    size_t size;
} engine_fixture_value_t;

typedef struct engine_fixture {
#ifdef NMO_HAS_CHECKPOINTS
    size_t region_capacity;
#endif
    nmo_context_t *ctx;
    nmo_object_repository_t *repo;
    nmo_object_id_t owner_id;
    nmo_object_id_t script_id; /* the first script */
    nmo_object_id_t script_in;
    nmo_script_edit_tx_t *tx;
    nmo_document_t *document;
    /* The engine borrows a copy of the document, made at fixture_commit(): the engine never
       changes it, and a test may go on changing `document` (to save a file, say) */
    nmo_document_t *engine_document;
    nmo_engine_t *engine;
    /* Values the engine gets once it exists (any parameter mode) */
    engine_fixture_value_t values[ENGINE_FIXTURE_MAX_VALUES];
    size_t value_count;
} engine_fixture_t;

static inline nmo_object_id_t fixture_create(engine_fixture_t *f, nmo_class_id_t class_id,
                                      const char *name)
{
    nmo_object_id_t id = 0;
    if (nmo_document_internal_create_object(f->document, class_id, name, (nmo_guid_t){0, 0}, &id, NULL) !=
        NMO_OK) {
        return 0;
    }
    return id;
}

static inline void *fixture_state(engine_fixture_t *f, nmo_object_id_t id)
{
    /* NULL for a missing object; nmo_object_get_state checks, so no inlined NULL branch
       leaves GCC's fortified memset and memcpy a zero-size destination */
    return nmo_object_get_state(nmo_object_repository_find_by_id(f->repo, id));
}

static inline void bind_saved_parameter_cells(engine_fixture_t *f, nmo_object_id_t array,
                                              nmo_object_id_t parameter, nmo_guid_t type, uint32_t rows)
{
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    nmo_dataarray_state_t *table = fixture_state(f, array);
    table->column_count = 1;
    table->row_count = rows;
    table->column_formats = nmo_arena_alloc(arena, sizeof(*table->column_formats),
                                            _Alignof(nmo_dataarray_column_format_t));
    table->rows = nmo_arena_alloc(arena, rows * sizeof(*table->rows), _Alignof(nmo_dataarray_row_t));
    ASSERT_NOT_NULL(table->column_formats);
    ASSERT_NOT_NULL(table->rows);
    table->column_formats[0] = (nmo_dataarray_column_format_t){
        .type = CKARRAYTYPE_PARAMETER, .parameter_type_guid = type};
    for (uint32_t r = 0; r < table->row_count; r++) {
        nmo_dataarray_cell_t *cell = nmo_arena_alloc(arena, sizeof(*cell), _Alignof(nmo_dataarray_cell_t));
        ASSERT_NOT_NULL(cell);
        *cell = (nmo_dataarray_cell_t){.parameter = {.ref = nmo_ref_from_id(parameter)}};
        table->rows[r] = (nmo_dataarray_row_t){.column_count = 1, .cells = cell};
    }
}

/* Object `id`'s state in the document the engine loaded it from, which the engine never writes;
   NULL for an object it made at run time */
static inline const void *fixture_file_state(nmo_engine_t *engine, nmo_object_id_t id)
{
    const nmo_object_t *object = engine != NULL ? eng_find_object(engine, id) : NULL;
    return object != NULL ? nmo_object_get_state(object) : NULL;
}

/* The engine's state of object `id` as its world keeps it (the state of its class), to read;
   NULL for a missing object. The engine runs on its own objects: what it does shows here, not in
   the document a fixture built. The behavior graph's states stay in their documents
   (eng_graph_state), whose IDs eng_module_id makes the engine's. */
static inline const void *engine_state(const nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_class_id_t class_id = nmo_world_class(engine->world, id);
    const void *state = nmo_world_get(engine->world, id, class_id);
    const eng_module_t *module = NULL;
    return state != NULL ? state : eng_graph_state(engine, id, class_id, &module);
}

/* The world's state of `id`, to change; NULL for a behavior graph object a file loaded, whose
   state stays in the document the engine borrows and never changes */
static inline void *engine_state_mut(nmo_engine_t *engine, nmo_object_id_t id)
{
    return eng_world_layer_mut(engine->world, id, nmo_world_class(engine->world, id));
}

/* The engine ID an object ID held in `holder`'s state names (a reference's runtime ID, an ID
   array's element, a parameter's source): a world state holds engine IDs, a behavior graph
   state its document's */
static inline nmo_object_id_t engine_ref_id(const nmo_engine_t *engine, nmo_object_id_t holder,
                                            nmo_object_id_t stored)
{
    const eng_module_t *module = NULL;
    nmo_class_id_t class_id = nmo_world_class(engine->world, holder);
    return nmo_world_get(engine->world, holder, class_id) == NULL &&
                   eng_graph_state(engine, holder, class_id, &module) != NULL
               ? eng_module_id(module, stored)
               : stored;
}

/* The engine's state of object `id`, to change after fixture_commit() (changes to
   fixture_state() then no longer reach the engine). NULL before the engine exists or for a
   missing object. */
static inline void *fixture_engine_state(engine_fixture_t *f, nmo_object_id_t id)
{
    return f->engine != NULL ? engine_state_mut(f->engine, id) : NULL;
}

/* A script of the owner with one input; 0 on failure. Before fixture_begin_edit(). */
static inline nmo_object_id_t fixture_add_script(engine_fixture_t *f, const char *name,
                                          nmo_object_id_t *out_input)
{
    nmo_object_id_t script_id = fixture_create(f, NMO_CID_BEHAVIOR, name);
    nmo_object_id_t input_id = fixture_create(f, NMO_CID_BEHAVIORIO, "Start");
    nmo_beobject_state_t *owner = (nmo_beobject_state_t *)fixture_state(f, f->owner_id);
    nmo_behavior_state_t *script = (nmo_behavior_state_t *)fixture_state(f, script_id);
    nmo_behaviorio_state_t *io = (nmo_behaviorio_state_t *)fixture_state(f, input_id);
    if (owner == NULL || script == NULL || io == NULL ||
        nmo_beobject_script_array_append(&owner->scripts, script_id) != NMO_OK ||
        nmo_behavior_ref_array_append(&script->inputs, input_id, NULL) != NMO_OK) {
        return 0;
    }
    script->flags |= CKBEHAVIOR_SCRIPT;
    nmo_behavior_set_owner_id(script, f->owner_id);
    script->has_save_flags = true;
    script->save_flags |= CK_STATESAVE_BEHAVIORSUBBEHAV | CK_STATESAVE_BEHAVIORINPUTS;
    io->old_flags = NMO_BEHAVIORIO_OLD_IN;
    io->has_flags = true;
    if (out_input != NULL) {
        *out_input = input_id;
    }
    return script_id;
}

/*
 * Message manager data declaring `names` as the file's message types, so
 * message parameters (their default is "OnClick") resolve. Before
 * fixture_begin_edit().
 */
static inline void fixture_install_messages(engine_fixture_t *f, const char *const *names,
                                            int32_t count)
{
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0x53u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, count));
    for (int32_t i = 0; i < count; i++) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_string(chunk, names[i]));
    }
    nmo_chunk_close(chunk);
    nmo_manager_data_t *manager = (nmo_manager_data_t *)nmo_arena_alloc(
        arena, sizeof(*manager), _Alignof(nmo_manager_data_t));
    ASSERT_NOT_NULL(manager);
    *manager = (nmo_manager_data_t){
        .guid = NMO_MANAGER_GUID_MESSAGE,
        .data_size = (uint32_t)nmo_chunk_get_size(chunk),
        .chunk = chunk,
        .flags = 0u,
    };
    nmo_document_internal_set_manager_data(f->document, manager, 1u);
}

/* Context, document and owner; add scripts, then fixture_begin_edit(). */
static inline void fixture_install_behavior_budget(engine_fixture_t *f, int32_t budget, bool with_data)
{
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    nmo_chunk_t *chunk = NULL;
    if (with_data) {
        chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0x58d621aeu));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, budget));
        nmo_chunk_close(chunk);
    }
    nmo_manager_data_t *manager = nmo_arena_alloc(arena, sizeof(*manager), _Alignof(nmo_manager_data_t));
    ASSERT_NOT_NULL(manager);
    *manager = (nmo_manager_data_t){.guid = NMO_MANAGER_GUID_BEHAVIOR, .chunk = chunk,
        .data_size = chunk != NULL ? (uint32_t)nmo_chunk_get_size(chunk) : 0};
    nmo_document_internal_set_manager_data(f->document, manager, 1);
}

/* Context, document and owner; add scripts, then fixture_begin_edit(). */
static inline void fixture_begin_document_with_allocator(engine_fixture_t *f, const nmo_allocator_t *allocator)
{
    memset(f, 0, sizeof(*f));
    f->ctx = nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR, .allocator = allocator});
    ASSERT_NOT_NULL(f->ctx);
    f->document = nmo_document_create(f->ctx, NULL);
    ASSERT_NOT_NULL(f->document);
    f->repo = nmo_document_internal_repository(f->document);
    f->owner_id = fixture_create(f, NMO_CID_3DENTITY, "Owner");
    ASSERT_TRUE(f->owner_id != 0);
}

static inline void fixture_begin_document(engine_fixture_t *f)
{
    fixture_begin_document_with_allocator(f, NULL);
}

static inline void fixture_begin_edit(engine_fixture_t *f)
{
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(f->document, "engine fixture", &f->tx));
}

/* A document with one script, ready for blocks. */
static inline void fixture_begin(engine_fixture_t *f)
{
    fixture_begin_document(f);
    f->script_id = fixture_add_script(f, "Script", &f->script_in);
    ASSERT_TRUE(f->script_id != 0);
    fixture_begin_edit(f);
}

static inline nmo_object_id_t fixture_block_in(engine_fixture_t *f, nmo_object_id_t graph,
                                        nmo_guid_t guid, const char *name)
{
    /* As in CK2, a message a default names becomes a message type ("NULL" too) */
    nmo_script_edit_add_node_options_t options = {
        .manager_entry = nmo_manager_entry_options_default()};
    options.manager_entry.policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING;
    nmo_object_id_t id = 0;
    return nmo_script_edit_add_node_ex(f->tx, graph, guid, name, &options, &id) == NMO_OK ? id : 0;
}

static inline nmo_object_id_t fixture_block(engine_fixture_t *f, nmo_guid_t guid, const char *name)
{
    return fixture_block_in(f, f->script_id, guid, name);
}

/* which: 0 inputs, 1 outputs, 2 input parameters, 3 output parameters */
static inline nmo_object_id_t fixture_ref(engine_fixture_t *f, nmo_object_id_t behavior_id,
                                   size_t which, size_t pos)
{
    const nmo_behavior_state_t *state = (const nmo_behavior_state_t *)fixture_state(f, behavior_id);
    if (state == NULL) {
        return 0;
    }
    const nmo_array_t *arrays[] = {&state->inputs, &state->outputs, &state->in_parameters,
                                   &state->out_parameters};
    return pos < arrays[which]->count ? nmo_behavior_ref_array_get_id(arrays[which], pos) : 0;
}

#define BLOCK_IN(f, id, pos) fixture_ref((f), (id), 0, (pos))
#define BLOCK_OUT(f, id, pos) fixture_ref((f), (id), 1, (pos))
#define BLOCK_PIN(f, id, pos) fixture_ref((f), (id), 2, (pos))
#define BLOCK_POUT(f, id, pos) fixture_ref((f), (id), 3, (pos))

static inline nmo_object_id_t fixture_target(engine_fixture_t *f, nmo_object_id_t behavior_id)
{
    const nmo_behavior_state_t *state = (const nmo_behavior_state_t *)fixture_state(f, behavior_id);
    return state != NULL ? nmo_behavior_target_parameter_id(state) : 0;
}

static inline void fixture_link_in(engine_fixture_t *f, nmo_object_id_t graph, nmo_object_id_t from,
                            nmo_object_id_t to, uint32_t delay)
{
    nmo_object_id_t link = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_behavior_link(f->tx, graph, from, to, delay, &link));
}

static inline void fixture_link(engine_fixture_t *f, nmo_object_id_t from, nmo_object_id_t to,
                         uint32_t delay)
{
    fixture_link_in(f, f->script_id, from, to, delay);
}

/*
 * Give input parameter `pin` a source the engine sets to `size` bytes once
 * it is created. The engine takes the value whatever mode the source's type
 * saves in (a message or an object, not only a buffer).
 */
static inline void fixture_input_value(engine_fixture_t *f, nmo_object_id_t pin, const void *data,
                                size_t size)
{
    nmo_object_id_t source = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f->tx, pin, &source));
    ASSERT_TRUE(f->value_count < ENGINE_FIXTURE_MAX_VALUES);
    ASSERT_TRUE(size <= sizeof(f->values[0].bytes));
    engine_fixture_value_t *value = &f->values[f->value_count++];
    value->param = source;
    memcpy(value->bytes, data, size);
    value->size = size;
}

static inline void fixture_input_int(engine_fixture_t *f, nmo_object_id_t pin, int32_t value)
{
    fixture_input_value(f, pin, &value, sizeof(value));
}

/* The blocks a test's engine has: registers them before the engine starts; NULL for none */
typedef nmo_status_t (*fixture_register_blocks_t)(nmo_engine_t *engine);

/* Make the engine with the blocks `register_blocks` registers */
static inline void fixture_make_engine(engine_fixture_t *f, const nmo_engine_options_t *options,
                                       fixture_register_blocks_t register_blocks)
{
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(f->tx));
    f->tx = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_clone(f->ctx, f->document, NULL, &f->engine_document));
    /* A clone keeps no file state; the engine reads the manager data (message names, attribute
       types, the behavior budget) of the document it runs, so the copy shares the original's
       (arena memory of `document`, which outlives the copy) */
    nmo_document_internal_set_manager_data(f->engine_document, f->document->file_state.manager_data,
                                           f->document->file_state.manager_data_count);
#ifdef NMO_HAS_CHECKPOINTS
    if (f->region_capacity) {
        ASSERT_EQ(NMO_OK, nmo_engine_create_with_region(f->engine_document, options, f->region_capacity,
                                                        &f->engine));
    } else
#endif
    {
        ASSERT_EQ(NMO_OK, nmo_engine_create(f->engine_document, options, &f->engine));
    }
    if (register_blocks != NULL) {
        ASSERT_EQ(NMO_OK, register_blocks(f->engine));
    }
    for (size_t i = 0; i < f->value_count; i++) {
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f->engine, f->values[i].param,
                                                     f->values[i].bytes, f->values[i].size));
    }
}

/* Without any block */
static inline void fixture_commit_bare(engine_fixture_t *f, const nmo_engine_options_t *options)
{
    fixture_make_engine(f, options, NULL);
}

static inline int fixture_nop(nmo_engine_block_t *block)
{
    for (int i = 0; i < nmo_engine_block_input_count(block); i++) {
        nmo_engine_block_activate_input(block, i, false);
    }
    for (int i = 0; i < nmo_engine_block_output_count(block); i++) {
        nmo_engine_block_activate_output(block, i, true);
    }
    return NMO_ENGINE_BR_OK;
}

/* The stock Nop, which passes its activation on, with the capabilities the Virtools pack gives
   it: the one block the engine's own tests have, so that they need no block pack */
static inline nmo_status_t fixture_register_nop(nmo_engine_t *engine)
{
    const nmo_engine_block_desc_t nop = {
        .guid = NMO_GUID(0x302561c4, 0x0d282980), .name = "Nop", .function = fixture_nop};
    return nmo_engine_register_block_intrinsic(
        engine, &nop,
        NMO_ENGINE_BLOCK_CHECKPOINT_SAFE | NMO_ENGINE_BLOCK_NO_TOPOLOGY_MUTATION |
            NMO_ENGINE_BLOCK_NO_GRAPH_STATE_READ | NMO_ENGINE_BLOCK_NO_REENTRY,
        NMO_ENGINE_INTRINSIC_NOP);
}

static inline void fixture_commit_nop(engine_fixture_t *f, const nmo_engine_options_t *options)
{
    fixture_make_engine(f, options, fixture_register_nop);
}

static inline void fixture_end(engine_fixture_t *f)
{
    if (f->tx != NULL) {
        nmo_script_edit_rollback(f->tx);
    }
    nmo_engine_destroy(f->engine);
    nmo_document_release(f->engine_document);
    nmo_document_release(f->document);
    nmo_context_release(f->ctx);
}

static inline uint64_t runs(engine_fixture_t *f, nmo_object_id_t id)
{
    return nmo_engine_behavior_execution_count(f->engine, id);
}

/* Copy `size` bytes of the value parameter `param` holds in the engine into `out`. */
static inline void read_value(engine_fixture_t *f, nmo_object_id_t param, void *out, size_t size)
{
    const void *data = NULL;
    size_t data_size = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f->engine, param, &data, &data_size, NULL));
    ASSERT_TRUE(data_size >= size);
    memcpy(out, data, size);
}

#ifdef NMO_HAS_CHECKPOINTS
static inline bool fixture_ckpt_ready(const void *provider)
{
    return provider != NULL;
}

static inline void *fixture_ckpt_capture(void *provider, const void *root)
{
    (void)root;
    return provider;
}

static inline bool fixture_ckpt_belongs(const void *provider, const void *root)
{
    return provider != NULL && root == provider;
}

static inline bool fixture_ckpt_matches(const void *provider, const void *image)
{
    return provider != NULL && image == provider;
}

static inline size_t fixture_ckpt_bytes(const void *image, nmo_engine_checkpoint_stats_t *stats)
{
    (void)image;
    (void)stats;
    return 0u;
}

static inline size_t fixture_ckpt_workspace_bytes(const void *provider)
{
    (void)provider;
    return 0u;
}

static inline bool fixture_ckpt_prepare(void *provider, const void *image, void **out_token)
{
    if (provider == NULL || image != provider || out_token == NULL) {
        return false;
    }
    *out_token = provider;
    return true;
}

static inline void fixture_ckpt_abort(void *provider, void *token)
{
    (void)provider;
    (void)token;
}

static inline void fixture_ckpt_commit(void *provider, void *token)
{
    (void)provider;
    (void)token;
}

static inline void fixture_ckpt_destroy(void *image)
{
    (void)image;
}

static inline const nmo_engine_checkpoint_provider_t *fixture_checkpoint_ops(void)
{
    static const nmo_engine_checkpoint_provider_t ckpt_ops = {
        .ready = fixture_ckpt_ready,
        .capture = fixture_ckpt_capture,
        .belongs = fixture_ckpt_belongs,
        .matches = fixture_ckpt_matches,
        .bytes = fixture_ckpt_bytes,
        .workspace_bytes = fixture_ckpt_workspace_bytes,
        .prepare = fixture_ckpt_prepare,
        .abort = fixture_ckpt_abort,
        .commit = fixture_ckpt_commit,
        .destroy = fixture_ckpt_destroy,
    };
    return &ckpt_ops;
}

static inline void fixture_attach_stub_checkpoint_provider(engine_fixture_t *f)
{
    static int stub_tag = 1;
    const nmo_engine_physics_provider_t phys = {
        .user_data = &stub_tag,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_replace_physics_checkpoint_provider(
                          f->engine, &phys, NULL, NULL, fixture_checkpoint_ops()));
}
#endif

#endif /* NMO_TEST_ENGINE_FIXTURE_H */

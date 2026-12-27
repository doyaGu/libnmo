/**
 * @file kernel/object/manager.h
 * @brief The managers block packs add to an engine (CKBaseManager): the
 *        state each keeps and the points of a frame the engine calls it at.
 *
 * The engine's core never names a pack: a pack adds its managers when it is
 * registered, and the core calls them through these hooks. The engine's own
 * modules are managers too: src/engine/modules.c adds them to every engine.
 *
 * Two kinds of hooks. The CK callbacks (pre_process, reset, ...) run as
 * CKBaseManager's do: by lifecycle_priority, then in CK's manager table order.
 * The engine hooks (forget_object, begin_frame, ...) are the engine's own
 * points; they run in the order the managers were added.
 */

#ifndef ENG_KERNEL_OBJECT_MANAGER_H
#define ENG_KERNEL_OBJECT_MANAGER_H

#include "../base/base.h"
#include "engine/nmo_engine_checkpoint_provider.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include <string.h>

typedef nmo_engine_render_stage_t eng_render_stage_t;
#define ENG_RENDER_PREPARE    NMO_ENGINE_RENDER_PREPARE
#define ENG_RENDER_BACKGROUND NMO_ENGINE_RENDER_BACKGROUND
#define ENG_RENDER_SCENE      NMO_ENGINE_RENDER_SCENE
#define ENG_RENDER_ENTITY_2D  NMO_ENGINE_RENDER_ENTITY_2D
#define ENG_RENDER_OVERLAY    NMO_ENGINE_RENDER_OVERLAY
#define ENG_RENDER_POST       NMO_ENGINE_RENDER_POST
#define ENG_RENDER_PASSES     NMO_ENGINE_RENDER_PASSES
#define ENG_RENDER_PRE        NMO_ENGINE_RENDER_PRE

typedef nmo_engine_render_args_t eng_render_args_t;

typedef nmo_engine_manager_phase_t eng_manager_phase_t;
#define ENG_MANAGER_RESET             NMO_ENGINE_MANAGER_RESET
#define ENG_MANAGER_POST_RESET        NMO_ENGINE_MANAGER_POST_RESET
#define ENG_MANAGER_PAUSE             NMO_ENGINE_MANAGER_PAUSE
#define ENG_MANAGER_PLAY              NMO_ENGINE_MANAGER_PLAY
#define ENG_MANAGER_PRE_LAUNCH_SCENE  NMO_ENGINE_MANAGER_PRE_LAUNCH_SCENE
#define ENG_MANAGER_POST_LAUNCH_SCENE NMO_ENGINE_MANAGER_POST_LAUNCH_SCENE
#define ENG_MANAGER_PRE_PROCESS       NMO_ENGINE_MANAGER_PRE_PROCESS
#define ENG_MANAGER_POST_PROCESS      NMO_ENGINE_MANAGER_POST_PROCESS
#define ENG_MANAGER_PRE_SAVE          NMO_ENGINE_MANAGER_PRE_SAVE
#define ENG_MANAGER_SAVE_DATA         NMO_ENGINE_MANAGER_SAVE_DATA
#define ENG_MANAGER_POST_SAVE         NMO_ENGINE_MANAGER_POST_SAVE
#define ENG_MANAGER_END               NMO_ENGINE_MANAGER_END
#define ENG_MANAGER_PHASE_COUNT       NMO_ENGINE_MANAGER_PHASE_COUNT

typedef nmo_engine_manager_hook_fn eng_manager_hook_t;

/* Built-in manager slots for O(1) lookup via eng_manager_slot_state(). */
typedef enum eng_manager_slot {
    ENG_MANAGER_SLOT_NONE = 0,
    ENG_MANAGER_SLOT_CAMERAS,
    ENG_MANAGER_SLOT_CURVES,
    ENG_MANAGER_SLOT_PORTALS,
    ENG_MANAGER_SLOT_ENTITIES,
    ENG_MANAGER_SLOT_MATERIALS,
    ENG_MANAGER_SLOT_ENTITIES2D,
    ENG_MANAGER_SLOT_LIGHTS,
    ENG_MANAGER_SLOT_SYNCHROS,
    ENG_MANAGER_SLOT_INPUT,
    ENG_MANAGER_SLOT_SOUNDS,
    ENG_MANAGER_SLOT_MIDI,
    ENG_MANAGER_SLOT_TEXTURES,
    ENG_MANAGER_SLOT_MESHES,
    ENG_MANAGER_SLOT_ANIMATIONS,
    ENG_MANAGER_SLOT_CHARACTERS,
    ENG_MANAGER_SLOT_FLOORS,
    ENG_MANAGER_SLOT_GRIDS,
    ENG_MANAGER_SLOT_HOST,
    ENG_MANAGER_SLOT_RENDER,
    ENG_MANAGER_SLOT_ENVIRONMENT,
    ENG_MANAGER_SLOT_GRID_PATH,
    ENG_MANAGER_SLOT_FONT,
    ENG_MANAGER_SLOT_COLLISION,
    ENG_MANAGER_SLOT_STOCK_SOUND,
    ENG_MANAGER_SLOT_PHYSICS,
    ENG_MANAGER_SLOT_STENCIL_SHADOWS,
    ENG_MANAGER_SLOT_PARTICLES,
    ENG_MANAGER_SLOT_VISUALS,
    ENG_MANAGER_SLOT_SCENE_DRAW_QUEUE,
    ENG_MANAGER_SLOT_LIGHTMAP,
    ENG_MANAGER_SLOT_SCENE_EFFECTS,
    ENG_MANAGER_SLOT_SKY,
    ENG_MANAGER_SLOT_PORTAL_VISIBILITY,
    ENG_MANAGER_SLOT_LOD,
    ENG_MANAGER_SLOT_VIEW_TINT,
    ENG_MANAGER_BUILTIN_SLOT_COUNT
} eng_manager_slot_t;

enum { ENG_MANAGER_MAX_SLOTS = 128 };

typedef nmo_engine_manager_service_t eng_manager_interface_t;

#ifdef NMO_HAS_CHECKPOINTS
typedef enum nmo_checkpoint_binding_kind {
    NMO_CHECKPOINT_BINDING_ABSENT = 0,
    NMO_CHECKPOINT_BINDING_UNSUPPORTED = 1,
    NMO_CHECKPOINT_BINDING_CAPABLE = 2,
} nmo_checkpoint_binding_kind_t;

typedef struct nmo_engine_checkpoint_binding {
    nmo_checkpoint_binding_kind_t kind;
    const nmo_engine_checkpoint_provider_t *ops;
    void *provider;
    bool quiescent;
    bool ready;
} nmo_engine_checkpoint_binding_t;
#endif

#ifdef NMO_COW_ENABLED
/* Register only pointer-free storage, in the same order in sibling worlds.
 * Neither visitor nor field addresses may escape this call. */
typedef struct eng_transfer_visitor {
    void (*visit)(struct eng_transfer_visitor *v, const void *data, size_t bytes);
    /* Wall-clock samples differ at equivalent roots. Copy the sender's
     * observation even when its value did not change on this edge. */
    void (*sample)(struct eng_transfer_visitor *v, const void *data, size_t bytes);
    /* Use only for provider-owned bindings. Never copied as raw bytes. */
    void (*constraint)(struct eng_transfer_visitor *v, void *const *handle);
} eng_transfer_visitor_t;
#define ENG_TRANSFER(v, field) (v)->visit((v), &(field), sizeof(field))
#endif

struct eng_manager_desc {
    const char *name;
    nmo_guid_t guid; /* native CKBaseManager identity, if one is modeled */
    size_t state_size; /* the zeroed state the engine keeps for it */
#ifdef NMO_COW_ENABLED
    /* Only pointer-free scalar ranges, in declaration order. */
    struct { size_t offset, size; } transfer_fields[2];
    void (*visit_transfer)(const nmo_engine_t *, const void *, eng_transfer_visitor_t *);
#endif
    eng_manager_slot_t slot; /* fixed built-in slot for O(1) lookup, or ENG_MANAGER_SLOT_NONE */
    eng_manager_hook_t init; /* OnCKInit after registration */
    eng_manager_hook_t end;  /* OnCKEnd before manager state is destroyed */
    /* The engine is destroyed: free what the state holds (not the state) */
    void (*destroy)(nmo_engine_t *engine, void *state);
    /* Before the behaviors of a frame run (CKBaseManager::PreProcess) */
    void (*pre_process)(nmo_engine_t *engine, void *state);
    /* After the behaviors of a frame ran (CKBaseManager::PostProcess) */
    void (*post_process)(nmo_engine_t *engine, void *state);
    void (*render)(nmo_engine_t *engine, void *state, eng_render_stage_t stage,
                   const eng_render_args_t *args);
    /* CKBaseManager::OnCKReset, before the behaviors' reset callbacks. */
    eng_manager_hook_t reset;
    /* CKBaseManager::OnCKPostReset, after the scene restores initial values. */
    eng_manager_hook_t post_reset;
    eng_manager_hook_t pause;
    eng_manager_hook_t play;
    /* Active during a scene transition. engine->scene_transition supplies both IDs. */
    eng_manager_hook_t pre_launch_scene;
    eng_manager_hook_t post_launch_scene;
    eng_manager_hook_t pre_save;
    eng_manager_hook_t save_data;
    eng_manager_hook_t post_save;
    /* CKBaseManager::GetFunctionPriority for each lifecycle hook. Higher runs first. */
    int lifecycle_priority[ENG_MANAGER_PHASE_COUNT];
    /* Objects in a committed deletion batch are still live for this hook. */
    void (*sequence_to_be_deleted)(nmo_engine_t *engine, void *state, const nmo_object_id_t *ids,
                                   size_t count);
    const eng_manager_interface_t *service;
#ifdef NMO_HAS_CHECKPOINTS
    /* Read the active checkpoint provider from this manager's registration. */
    nmo_engine_checkpoint_binding_t (*checkpoint_binding)(const void *state);
    /* Immutable data the manager shares between a world and its checkpoints (the wave cache):
       the data in use now; a checkpoint retains it while it lives and puts it back on restore,
       retain failing out of memory. shared_stats adds the data's part of a checkpoint's stats,
       `root` the data of the image it was captured relative to (NULL for none). */
    void *(*checkpoint_shared)(const nmo_engine_t *engine, const void *state);
    bool (*retain_shared)(void *data);
    void (*release_shared)(void *data);
    void (*shared_stats)(const void *data, const void *root, nmo_engine_checkpoint_stats_t *stats);
#endif

    /* Engine-internal frame/lifecycle stage hooks, scheduled by explicit order. NULL for none. */
    const struct eng_engine_hooks *engine_hooks;
};

typedef enum eng_engine_stage_order {
    ENG_STAGE_INPUT       = 100,
    ENG_STAGE_SOUND       = 200,
    ENG_STAGE_MIDI        = 300,
    ENG_STAGE_TEXTURE     = 400,
    ENG_STAGE_ANIMATION   = 500,
    ENG_STAGE_CHARACTER   = 600,
    ENG_STAGE_CAMERA      = 700,
    ENG_STAGE_PORTAL      = 800,
    ENG_STAGE_SYNCHRO     = 900,
    ENG_STAGE_ENVIRONMENT = 1000,
    ENG_STAGE_PHYSICS     = 1100,
    ENG_STAGE_DEFAULT     = 10000,
} eng_engine_stage_order_t;

typedef struct eng_engine_hooks {
    int order; /* explicit stage order, independent of registration order */
    /* `id` is being destroyed: drop what refers to it (the object's own state goes in its
       kind's pre_delete, right after). After the object's attributes and data array go and
       before the graphs and scenes let go of it. */
    void (*forget_object)(nmo_engine_t *engine, void *state, nmo_object_id_t id);
    /* A frame starts, before the console clears and the CK PreProcess. Touches only the
       manager's own state and the frame time. */
    void (*begin_frame)(nmo_engine_t *engine, void *state);
    /* After the CK PreProcess, before a pending scene launches */
    void (*after_pre_process)(nmo_engine_t *engine, void *state);
    /* After the messages and the CK PostProcess, before the dynamic objects are deleted */
    void (*after_post_process)(nmo_engine_t *engine, void *state);
    /* A module's objects in `range` are loaded: build the manager's state for them. After the
       3D entities and before the attributes; the first failure stops the load. */
    nmo_status_t (*objects_loaded)(nmo_engine_t *engine, void *state, const eng_range_t *range);
    /* CKBaseManager::OnPostCopy: every object of the copy has its state, 3D entity state and
       remapped references; before the links and the scripts' attach */
    void (*post_copy)(nmo_engine_t *engine, void *state, const eng_copy_t *set);
    /* The frame is over: its dynamic objects are deleted, and it did not fail */
    void (*end_frame)(nmo_engine_t *engine, void *state);
    /* The level's objects go back to how they started (a reset), before their initial
       conditions are read back */
    void (*reset_level)(nmo_engine_t *engine, void *state);
    /* CKScene::ApplyEnvironmentSettings: the level scene's background, ambient light, fog and
       starting camera become the render context's */
    void (*apply_scene_environment)(nmo_engine_t *engine, void *state, const eng_scene_t *scene);
    /* The manager's part of the engine's diagnostic summary (nmo_engine_diagnostics()) */
    void (*diagnose)(const nmo_engine_t *engine, const void *state, nmo_engine_diagnostic_summary_t *out);
} eng_engine_hooks_t;

/* Zero is stateless. Region allocations follow the engine in its arena.
 * Heap allocations and unusually large offsets use a world-local directory. */
typedef struct { uint32_t value; } eng_manager_state_h;
#define ENG_MANAGER_INDIRECT (UINT32_C(1) << 31)

typedef struct eng_manager_states {
    /* A predecoded displacement per slot. Region offsets roll back with the
     * engine. Heap displacements are local and never enter a packet. */
    uintptr_t offsets[ENG_MANAGER_MAX_SLOTS];
    nmo_array_t indirect;
} eng_manager_states_t;

static inline void *eng_manager_resolve(const nmo_engine_t *engine, eng_manager_state_h handle)
{
    if (!handle.value) return NULL;
    if (handle.value & ENG_MANAGER_INDIRECT) {
        const eng_manager_states_t *states = (const eng_manager_states_t *)engine;
        size_t index = handle.value & ~ENG_MANAGER_INDIRECT;
        return index < states->indirect.count ? NMO_ARRAY_DATA(void *, &states->indirect)[index] : NULL;
    }
    return (void *)((uintptr_t)engine + handle.value);
}

typedef struct eng_manager {
    const eng_manager_desc_t *desc;
    const nmo_engine_manager_desc_t *sdk_desc;
    eng_manager_desc_t *sdk_adapter_desc;
    eng_engine_hooks_t *sdk_adapter_hooks;
    eng_manager_state_h state;
    size_t bucket_next; /* manager index plus one, or zero */
    size_t tie_order;
    size_t inactive_order;
    uint32_t slot;
    bool active;
} eng_manager_t;

/* Add a manager once (again: its state as it is); its state in `*out_state` when not NULL */
nmo_status_t eng_add_manager(nmo_engine_t *engine, const eng_manager_desc_t *desc, void **out_state);
/* Add a manager and return its assigned O(1) lookup slot (or 0 if unslotted). */
nmo_status_t eng_add_manager_ex(nmo_engine_t *engine, const eng_manager_desc_t *desc,
                                void **out_state, uint32_t *out_slot);
/* Activate a registered descriptor, replacing its GUID's active provider if necessary. */
nmo_status_t eng_set_manager_active(nmo_engine_t *engine, const eng_manager_desc_t *desc, bool active);
/* The state of the manager added with `desc`; NULL when it was not added */
void *eng_manager_state(const nmo_engine_t *engine, const eng_manager_desc_t *desc);
/* O(1) slot state lookup; struct nmo_engine places manager_states at offset 0. */
static inline void *eng_manager_slot_state(const nmo_engine_t *engine, uint32_t slot)
{
    if (engine == NULL || slot == ENG_MANAGER_SLOT_NONE || slot >= ENG_MANAGER_MAX_SLOTS) {
        return NULL;
    }
    const eng_manager_states_t *states = (const eng_manager_states_t *)engine;
    uintptr_t offset = states->offsets[slot];
    return offset ? (void *)((uintptr_t)engine + offset) : NULL;
}

/* Resolve the active instance's interface and state. Sharing a GUID alone does
   not declare support for the interface. */
const eng_manager_interface_t *eng_active_manager_interface(const nmo_engine_t *engine,
                                                           nmo_guid_t guid, void **out_state);

/* kernel/object/manager.c: the hooks, for the core */
nmo_status_t eng_prepare_frame_calls(nmo_engine_t *engine, nmo_array_t *scratch);
nmo_status_t eng_managers_pre_process(nmo_engine_t *engine);
void eng_managers_reset(nmo_engine_t *engine);
nmo_status_t eng_managers_lifecycle(nmo_engine_t *engine, eng_manager_phase_t phase);
void eng_restore_inactive_managers(nmo_engine_t *engine);
nmo_status_t eng_managers_post_process(nmo_engine_t *engine);
void eng_managers_sequence_to_be_deleted(nmo_engine_t *engine, const nmo_object_id_t *ids, size_t count);
void eng_managers_render(nmo_engine_t *engine, eng_render_stage_t stage, const eng_render_args_t *args);
/* Destroy the managers, the last added first */
void eng_free_managers(nmo_engine_t *engine);
/* Every active manager's engine hook, in explicit stage order. objects_loaded stops
   at the first failure and returns it. */
void eng_managers_forget_object(nmo_engine_t *engine, nmo_object_id_t id);
nmo_status_t eng_managers_begin_frame(nmo_engine_t *engine);
nmo_status_t eng_managers_after_pre_process(nmo_engine_t *engine);
nmo_status_t eng_managers_after_post_process(nmo_engine_t *engine);
nmo_status_t eng_managers_objects_loaded(nmo_engine_t *engine, const eng_range_t *range);
void eng_managers_post_copy(nmo_engine_t *engine, const eng_copy_t *set);
nmo_status_t eng_managers_end_frame(nmo_engine_t *engine);
void eng_managers_reset_level(nmo_engine_t *engine);
void eng_managers_apply_scene_environment(nmo_engine_t *engine, const eng_scene_t *scene);
void eng_managers_diagnose(const nmo_engine_t *engine, nmo_engine_diagnostic_summary_t *out);

/* kernel/lifecycle/lifecycle.c: engine-owned lifecycle hooks. */
nmo_status_t eng_register_lifecycle_managers(nmo_engine_t *engine);

#endif /* ENG_KERNEL_OBJECT_MANAGER_H */

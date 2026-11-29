/**
 * @file engine_manager.h
 * @brief The managers block packs add to an engine (CKBaseManager): the
 *        state each keeps and the points of a frame the engine calls it at.
 *
 * The engine's core never names a pack: a pack adds its managers when it is
 * registered, and the core calls them through these hooks.
 */

#ifndef NMO_ENGINE_MANAGER_H
#define NMO_ENGINE_MANAGER_H

#include "engine_base.h"
#include "engine/nmo_engine_checkpoint_provider.h"

/* Where in nmo_engine_render_frame() a render hook runs */
typedef enum eng_render_stage {
    ENG_RENDER_PREPARE,    /* before the scene's draws are made: meshes a manager changes */
    ENG_RENDER_BACKGROUND, /* after the background 2D entities, before the 3D entities */
    ENG_RENDER_SCENE,      /* after the 3D entities */
    ENG_RENDER_ENTITY_2D,  /* a 2D entity's post render callbacks; `entity` is the entity */
    ENG_RENDER_OVERLAY,    /* after the foreground 2D entities (the post render callbacks) */
    ENG_RENDER_POST,       /* the post sprite render callbacks, last */
    ENG_RENDER_PASSES,     /* after PREPARE, before the frame's draws: the render passes to make */
    ENG_RENDER_PRE         /* the render context's pre render callbacks: after the background 2D
                              entities, before BACKGROUND (ExecuteManagersOnPreRender) */
} eng_render_stage_t;

typedef struct eng_render_args {
    const float *view;     /* the camera's matrix */
    float width, height;   /* the render context's size */
    nmo_object_id_t entity; /* ENG_RENDER_ENTITY_2D's entity, else 0 (the root) */
    bool pass;             /* drawing a render pass: the temporary callbacks stay for the frame */
} eng_render_args_t;

typedef enum eng_manager_phase {
    ENG_MANAGER_RESET,
    ENG_MANAGER_POST_RESET,
    ENG_MANAGER_PAUSE,
    ENG_MANAGER_PLAY,
    ENG_MANAGER_PRE_LAUNCH_SCENE,
    ENG_MANAGER_POST_LAUNCH_SCENE,
    ENG_MANAGER_PRE_PROCESS,
    ENG_MANAGER_POST_PROCESS,
    ENG_MANAGER_PRE_SAVE,
    ENG_MANAGER_SAVE_DATA,
    ENG_MANAGER_POST_SAVE,
    ENG_MANAGER_END,
    ENG_MANAGER_PHASE_COUNT
} eng_manager_phase_t;

typedef void (*eng_manager_hook_t)(nmo_engine_t *engine, void *state);

/* The first member of a manager's optional service interface. */
typedef struct eng_manager_interface {
    nmo_guid_t guid;
} eng_manager_interface_t;

#ifdef NMO_HAS_CHECKPOINTS
typedef struct nmo_engine_checkpoint_binding {
    const nmo_engine_checkpoint_provider_t *ops;
    void *provider;
    bool quiescent;
    bool ready;
} nmo_engine_checkpoint_binding_t;
#endif

typedef struct eng_manager_desc {
    const char *name;
    nmo_guid_t guid; /* native CKBaseManager identity, if one is modeled */
    size_t state_size; /* the zeroed state the engine keeps for it */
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
    /* The font manager's (CKFontManager::GetFont(font)->m_FontCoordinates): font `font`'s 256
       characters as ustart, vstart, uwidth, uprewidth, upostwidth, vwidth; false for no font
       made. Only the font manager has it. */
    bool (*font_coordinates)(nmo_engine_t *engine, void *state, int32_t font, float out[256][6]);
    const eng_manager_interface_t *service;
#ifdef NMO_HAS_CHECKPOINTS
    /* Read the active checkpoint provider from this manager's registration. */
    nmo_engine_checkpoint_binding_t (*checkpoint_binding)(const void *state);
#endif
} eng_manager_desc_t;

typedef struct eng_manager {
    const eng_manager_desc_t *desc;
    void *state;
    size_t bucket_next; /* manager index plus one, or zero */
    size_t tie_order;
    size_t inactive_order;
    bool active;
} eng_manager_t;

/* Add a manager once (again: its state as it is); its state in `*out_state` when not NULL */
nmo_status_t eng_add_manager(nmo_engine_t *engine, const eng_manager_desc_t *desc, void **out_state);
/* Activate a registered descriptor, replacing its GUID's active provider if necessary. */
nmo_status_t eng_set_manager_active(nmo_engine_t *engine, const eng_manager_desc_t *desc, bool active);
/* The state of the manager added with `desc`; NULL when it was not added */
void *eng_manager_state(const nmo_engine_t *engine, const eng_manager_desc_t *desc);
/* Resolve the active instance's interface and state. Sharing a GUID alone does
   not declare support for the interface. */
const eng_manager_interface_t *eng_active_manager_interface(const nmo_engine_t *engine,
                                                           nmo_guid_t guid, void **out_state);

/* kernel/manager.c: the hooks, for the core */
void eng_managers_pre_process(nmo_engine_t *engine);
void eng_managers_reset(nmo_engine_t *engine);
void eng_managers_lifecycle(nmo_engine_t *engine, eng_manager_phase_t phase);
void eng_restore_inactive_managers(nmo_engine_t *engine);
void eng_managers_post_process(nmo_engine_t *engine);
void eng_managers_sequence_to_be_deleted(nmo_engine_t *engine, const nmo_object_id_t *ids, size_t count);
void eng_managers_render(nmo_engine_t *engine, eng_render_stage_t stage, const eng_render_args_t *args);
/* A font's character coordinates from the manager that has them, for the packs that cannot
   reach the font manager; false when no manager has the font */
bool eng_font_coordinates(nmo_engine_t *engine, int32_t font, float out[256][6]);
/* Destroy the managers, the last added first */
void eng_free_managers(nmo_engine_t *engine);

/* kernel/lifecycle.c: engine-owned lifecycle hooks. */
nmo_status_t eng_register_lifecycle_managers(nmo_engine_t *engine);

#endif /* NMO_ENGINE_MANAGER_H */

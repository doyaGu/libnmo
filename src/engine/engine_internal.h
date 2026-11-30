/**
 * @file engine_internal.h
 * @brief The behavior engine's state, made of its parts' (one header each),
 *        shared by its source files.
 *
 * The runtime (the documents, their behavior graphs and the objects owning
 * them) is the engine itself; each manager the blocks talk to keeps its
 * state in a member of its own.
 */

#ifndef ENG_ENGINE_INTERNAL_H
#define ENG_ENGINE_INTERNAL_H

#include "motion/animation/animation.h"
#include "motion/animation/animation_character.h"
#include "kernel/object/array.h"
#include "kernel/object/attributes.h"
#include "io/audio/audio.h"
#include "io/audio/audio_midi.h"
#include "kernel/base/base.h"
#include "kernel/entity3d/curve.h"
#include "motion/floor/floor.h"
#include "render/frame/frame.h"
#include "kernel/graph/graph.h"
#include "motion/grid/grid.h"
#include "kernel/object/host.h"
#include "io/input/input.h"
#include "motion/kinematic/kinematic.h"
#include "render/lighting/lighting.h"
#include "kernel/object/manager.h"
#include "kernel/graph/message.h"
#include "kernel/object/module.h"
#include "kernel/object/object_kind.h"
#include "render/context/context.h"
#include "objects/entity2d/entity2d.h"
#include "render/effects/effects.h"
#include "objects/material/material.h"
#include "objects/mesh/mesh.h"
#include "objects/sprite3d/sprite3d.h"
#include "objects/texture/texture.h"
#include "kernel/lifecycle/scene.h"
#include "render/environment/environment.h"
#include "kernel/graph/synchro.h"
#include "kernel/entity3d/transform.h"
#include "render/view/view.h"
#include "render/visibility/visibility.h"

#include "region/nmo_memory_region.h"
#include "engine/nmo_engine_checkpoint_provider.h"
#include "../core/allocator_util.h"

struct nmo_engine {
#ifdef NMO_HAS_CHECKPOINTS
    nmo_memory_region_t *runtime_region;
    nmo_engine_module_cache_t *module_cache;
#endif
    nmo_context_t *context;
    uintptr_t owner_thread; /* immutable during the engine's lifetime */
    ENG_VEC(eng_module_t) modules; /* the first is the document the engine was made for */
    /* What blocks give the states of a document without a session of its own (the document the
       engine was made for): made when first needed, gone with the engine */
    nmo_arena_t *arena;
    nmo_type_registry_t *types;
    /* Runtime data formerly on the C heap uses region_storage when present.
     * Allocations historically delegated to the context use runtime_allocator. */
    nmo_allocator_t *region_storage;
    nmo_allocator_t *runtime_allocator;
    nmo_allocator_t *host_allocator;
    nmo_type_retirement_listener_t type_retirement;
    nmo_operation_registry_t *operations_registry;
    ENG_VEC(eng_op_lookup_t) op_lookups;
    nmo_engine_options_t options;
    bool iteration_budget_override;

    /* The behavior graphs and their owners */
    ENG_VEC(eng_node_t) nodes;
    ENG_VEC(eng_io_t) ios;
    ENG_VEC(eng_link_t) links;
    ENG_VEC(eng_param_t) params;
    ENG_VEC(nmo_engine_param_delete_hooks_t) param_delete_hooks;
    ENG_VEC(eng_operation_t) operations;
    ENG_VEC(eng_object_t) objects;
    ENG_VEC(int32_t) indexes;
    ENG_VEC(eng_block_entry_t) blocks;
    ENG_VEC(int32_t) listed;     /* objects in the behavior manager's list, by priority */
    ENG_VEC(int32_t) scratch_io; /* CheckIOsActivation's IO lists */
    eng_map_t node_map, io_map, param_map, operation_map, object_map;

    /* The objects the engine models */
    ENG_VEC(eng_array_t) arrays;
    ENG_VEC(eng_group_t) groups;
    ENG_VEC(eng_entity_t) entities;
    eng_host_world_write_observer_t host_world_write_observer;
    eng_curves_t curves;
    eng_portals_t portals;
    eng_synchros_t synchros;
    eng_animations_t animations;
    eng_characters_t characters;
    eng_kinematics_t kinematics;
    eng_map_t array_map, group_map, entity_map;
    eng_map_t destroyed; /* the objects nmo_engine_destroy_object() deleted */
    /* CKObject::Show at run time: object -> its CK_OBJECT_VISIBLE and HIERACHICALHIDE flags */
    eng_map_t shown;
    /* Runtime name overrides for objects in read-only shared modules. */
    eng_map_t object_name_map;
    ENG_VEC(char *) object_names;
    bool has_level_scene;
    eng_scene_t level_scene;
    ENG_VEC(eng_scene_t) additional_scenes;
    nmo_object_id_t level_id;
    nmo_object_id_t current_scene; /* 0 selects the embedded Level scene */
    /* CKLevel::SetNextActiveScene: launch at the next frame boundary. */
    bool scene_launch;
    nmo_object_id_t scene_launch_id;
    int32_t scene_launch_activity, scene_launch_reset;
    struct {
        nmo_object_id_t previous, next;
    } scene_transition;
    ENG_VEC(eng_ic_t) saved_states;
    eng_dynamic_t dynamic;

    bool started;
    bool playing;
    bool reset_pending;
    bool resetting;
    bool saving;
    size_t owner_change_depth;
    bool ending;
    bool shutdown_requested;
    bool managers_ended;
    unsigned callback_depth;
    bool failed;
    nmo_engine_event_t failure;
    uint64_t frame;
    double time;
    double frame_start_time; /* timestamps for execute trace records */
    float delta;
    float raw_delta;
    bool stepping;
    struct {
        nmo_engine_monotonic_clock_fn read;
        void *user;
        uint64_t last;
        bool seen;
    } monotonic;
    uint32_t random_state;
    eng_profile_t profile;
    nmo_engine_time_settings_t time_settings; /* CKTimeManager's */

    nmo_engine_trace_fn trace;
    void *trace_user_data;

    /* The managers */
    eng_messages_t messages;
    eng_attributes_t attributes;
    eng_floors_t floors;
    eng_grids_t grids;
    eng_input_t input;
    eng_audio_t audio;
    eng_textures_t textures;
    eng_materials_t materials;
    eng_meshes_t meshes;
    eng_sprites3d_t sprites3d;
    eng_entities2d_t entities2d;
    eng_lights_t lights;
    eng_cameras_t cameras;
    eng_midi_t midi;
    ENG_VEC(nmo_engine_missing_operation_t) missing_operations;
    eng_render_t render;
    eng_host_t host;
    /* The managers, in the order they were added: the engine's modules' (src/engine/modules.c),
       the kernel's and the block packs' */
    ENG_VEC(eng_manager_t) managers;
    /* The object kinds the modules added, in order; fixed once the engine starts */
    ENG_VEC(const eng_object_kind_t *) object_kinds;
    eng_map_t object_kind_masks; /* class -> the bits of its kinds (kernel/object/object_kind.c) */
    /* The Parameter Operations the engine runs itself (services/operations/operations.h) */
    const struct eng_builtin_operations *builtin_operations;
    /* What the kernel's lower layers ask of its lifecycle layer (kernel/object/module.h) */
    const eng_lifecycle_services_t *lifecycle;
    /* The objects the engine runs, their records and state (kernel/world/world.h) */
    nmo_world_t *world;
    /* NMO_ENGINE_CHECK_WORLD: the storage world beside the documents
       (kernel/object/world_check.c) */
    struct eng_world_check *world_check;
    size_t *manager_buckets;
    size_t manager_bucket_count, native_manager_count;
    size_t manager_inactive_sequence;
    bool manager_changing;
};

/* Growing engine-owned arrays carry their ownership at the call site. Temporary
 * vectors use ENG_VEC_PUSH and the C heap even in a checkpointable world. */
#define ENG_RUNTIME_RESERVE(engine, v, needed) \
    eng_storage_reserve((engine)->region_storage, (void **)&(v).data, &(v).capacity, \
                        (needed), sizeof(*(v).data))
#define ENG_RUNTIME_PUSH(engine, v, slot) ENG_STORAGE_PUSH((engine)->region_storage, v, slot)
#define ENG_STORAGE_PUSH(storage, v, slot) \
    (eng_storage_reserve(storage, (void **)&(v).data, &(v).capacity, (v).count + 1u, sizeof(*(v).data)) \
        ? ((slot) = &(v).data[(v).count++], memset((slot), 0, sizeof(*(slot))), true) : false)

bool eng_storage_reserve(nmo_allocator_t *storage, void **data, size_t *capacity,
                         size_t needed, size_t item_size);
static inline void eng_storage_free(nmo_allocator_t *storage, void *data)
{
    if (storage) nmo_free(storage, data);
    else free(data);
}

static inline void *eng_storage_calloc(nmo_allocator_t *storage, size_t count, size_t size)
{
    return storage ? nmo_alloc_zeroed_array(storage, count, size, 0) : calloc(count, size);
}

static inline char *eng_storage_text(nmo_allocator_t *storage, const char *text, size_t length)
{
    if (length == SIZE_MAX) return NULL;
    if (!storage) return eng_text_copy(text, length);
    char *copy = nmo_alloc(storage, length + 1u, 1);
    if (copy) {
        memcpy(copy, text, length);
        copy[length] = '\0';
    }
    return copy;
}

static inline char *eng_storage_strdup(nmo_allocator_t *storage, const char *text)
{
    return text ? eng_storage_text(storage, text, strlen(text)) : NULL;
}

bool eng_engine_on_owner_thread(const nmo_engine_t *engine);
/* The calling thread becomes the engine's owner (kernel/base/trace.c) */
void eng_engine_take_thread(nmo_engine_t *engine);
#ifdef NMO_HAS_CHECKPOINTS
bool nmo_engine_at_checkpoint_boundary(const nmo_engine_t *engine);
#endif
void eng_engine_finish_shutdown(nmo_engine_t *engine);

static inline void eng_enter_callback_scope(nmo_engine_t *engine)
{
    engine->callback_depth++;
}

static inline void eng_leave_callback_scope(nmo_engine_t *engine)
{
    engine->callback_depth--;
    eng_engine_finish_shutdown(engine);
}

/* The next value of the engine's random sequence, as rand() gives one: 0..32767 */
uint32_t eng_random_u15(nmo_engine_t *engine);

static inline int32_t *eng_index(nmo_engine_t *engine, uint32_t at)
{
    return &engine->indexes.data[at];
}

static inline eng_io_t *eng_node_io(nmo_engine_t *engine, const eng_node_t *node,
                                    bool output, int pos)
{
    uint32_t count = output ? node->output_count : node->input_count;
    if (pos < 0 || (uint32_t)pos >= count) {
        return NULL;
    }
    int32_t io = *eng_index(engine, (output ? node->first_output : node->first_input) + (uint32_t)pos);
    return io >= 0 ? &engine->ios.data[io] : NULL;
}

static inline eng_param_t *eng_node_param(nmo_engine_t *engine, uint32_t first, uint32_t count,
                                          int pos)
{
    if (pos < 0 || (uint32_t)pos >= count) {
        return NULL;
    }
    int32_t param = *eng_index(engine, first + (uint32_t)pos);
    return param >= 0 ? &engine->params.data[param] : NULL;
}

/* modules.c, the engine's composition: the one file that names the modules */
/* Set up every built-in module for a new engine and add its managers, the
   kernel's lifecycle managers and the CK managers the engine always has */
nmo_status_t eng_modules_register(nmo_engine_t *engine);

#endif /* ENG_ENGINE_INTERNAL_H */

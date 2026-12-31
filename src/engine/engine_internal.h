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

#include "kernel/object/array.h"
#include "kernel/object/attributes.h"
#include "kernel/base/base.h"
#include "kernel/graph/graph.h"
#include "kernel/graph/graph_hot.h"
#include "kernel/object/host.h"
#include "kernel/object/manager.h"
#include "kernel/graph/message.h"
#include "kernel/object/module.h"
#include "kernel/object/object_kind.h"
#include "kernel/lifecycle/scene.h"
#include "kernel/entity3d/transform.h"

#include "region/nmo_memory_region.h"
#include "engine/nmo_engine_checkpoint_provider.h"
#include "core/nmo_allocator_util.h"

#include "kernel/graph/vm.h"

struct nmo_engine {
    /* Must stay at offset 0 for O(1) inline eng_manager_slot_state() reads. */
    eng_manager_states_t manager_states;
#ifdef NMO_HAS_CHECKPOINTS
    nmo_memory_region_t *runtime_region;
    nmo_engine_module_cache_t *module_cache;
#endif
    nmo_context_t *context;
    nmo_document_t *source_document; /* immutable read pin, held through world teardown */
    uintptr_t owner_thread; /* immutable during the engine's lifetime */
    nmo_array_t /* eng_module_t */ modules; /* the first is the document the engine was made for */
    nmo_type_registry_t *types;
    /* Rollback-owned world data uses world_allocator (runtime_region when present,
     * host_allocator otherwise). Host/transient/derived caches use host_allocator. */
    nmo_allocator_t *world_allocator;
    nmo_allocator_t *host_allocator;
    eng_vm_host_t *vm_host;
    nmo_type_retirement_listener_t *type_retirement;
    nmo_operation_registry_t *operations_registry;
    nmo_engine_options_t options;
    bool iteration_budget_override;

    /* The behavior graphs and their owners */
    nmo_array_t /* eng_node_t */ nodes;
    nmo_array_t /* eng_io_t */ ios;
    nmo_array_t /* eng_link_t */ links;
    nmo_array_t /* eng_param_t */ params;
    nmo_array_t /* nmo_engine_param_delete_hooks_t */ param_delete_hooks;
    nmo_array_t /* eng_operation_t */ operations;
    nmo_array_t /* int32_t */ indexes;
    uint32_t free_index_bins[32];
    nmo_array_t /* eng_block_entry_t */ blocks;
    struct nmo_hash_table *block_map; /* host-allocator GUID -> index in blocks */
    uint32_t unsafe_block_count;      /* blocks lacking CHECKPOINT_SAFE or with callback_arg */
    nmo_array_t /* nmo_object_id_t */ pending_objects;
    size_t activity_capacity; /* CKBehaviorManager keeps its buckets across frames */
    uint32_t beobject_generation;
    uint32_t pending_scripts; /* world-owned count of script requests, including unlisted owners */
    nmo_array_t /* eng_listed_t */ listed; /* objects in the behavior manager's list, by priority */
    eng_graph_hot_state_t hot;
    eng_paged_table_t param_slots, param_tags;
#ifdef NMO_COW_ENABLED
    /* Worker-local overlay. Suspended before region projection, closed
     * before ordinary capture or restore. Never stored in an image. */
    struct eng_param_delta *param_delta;
    /* Heap forks only. A write can detach a page still borrowed by a BB. */
    void **param_borrows;
    size_t param_borrow_count;
#endif
    nmo_array_t /* int32_t */ scratch_io; /* CheckIOsActivation's IO lists */
    eng_map_t node_map, io_map, link_map, param_map, operation_map;
    nmo_component_id_t beobject_cid;
    uint32_t next_object_order;

    /* The objects the engine models */
    nmo_component_id_t entity_cid;
    nmo_component_id_t entity_render_cid;
    nmo_array_t /* eng_entity_slot_t */ entity_slots;
    nmo_array_t /* int32_t */ free_entity_slots;
    nmo_array_t /* nmo_object_id_t */ last_frame_entities; /* entities tracking CK_3DENTITY_UPDATELASTFRAME */
    bool last_frame_overflow;
    uint32_t next_entity_instance;
    uint32_t entity_layout_version;
    uint64_t entity_membership_version;
    eng_entity_t retired_entity_stub;
    eng_entity_render_t retired_entity_render_stub;
    eng_host_world_write_observer_t host_world_write_observer;
    eng_map_t entity_map;
    eng_map_t mesh_box_dirty; /* meshes with unfinalized vertex position writes */
    nmo_component_id_t array_cid;
    nmo_component_id_t group_cid;
    /* CKObject::Show fallback sparse override for stateless graph objects */
    nmo_component_id_t visibility_cid;
    bool has_level_scene;
    eng_scene_t level_scene;
    nmo_array_t /* eng_scene_t */ additional_scenes;
    nmo_object_id_t level_id;
    nmo_object_id_t current_scene; /* 0 selects the embedded Level scene */
    /* CKLevel::SetNextActiveScene: launch at the next frame boundary. */
    bool scene_launch;
    nmo_object_id_t scene_launch_id;
    int32_t scene_launch_activity, scene_launch_reset;
    struct {
        nmo_object_id_t previous, next;
    } scene_transition;
    nmo_array_t /* eng_ic_t */ saved_states;
    eng_dynamic_t dynamic;
#ifdef NMO_COW_ENABLED
    eng_copy_recipe_t last_copy;
#endif

    bool started;
    bool playing;
    bool pausing;
    bool reset_pending;
    bool resetting;
    bool saving;
    bool in_save_data;
    struct eng_export_save_session *active_save_export;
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

    uint64_t block_executions;
    uint64_t trace_events;
    nmo_engine_trace_fn trace;
    nmo_engine_trace_fn activity_observer;
    void *trace_user_data;

    /* The managers */
    eng_messages_t messages;
    eng_attributes_t attributes;
    nmo_array_t /* nmo_engine_missing_operation_t */ missing_operations;
    eng_host_t host;
    /* The managers, in the order they were added: the engine's modules' (src/engine/modules.c),
       the kernel's and the block packs' */
    nmo_array_t /* eng_manager_t */ managers;
    const eng_manager_desc_t *manager_slot_descs[ENG_MANAGER_MAX_SLOTS];
    uint32_t next_dynamic_slot;
    nmo_array_t /* uint32_t */ engine_hook_order;
    nmo_array_t /* eng_frame_call_t */ stage_begin_frame;
    nmo_array_t /* eng_frame_call_t */ stage_after_pre;
    nmo_array_t /* eng_frame_call_t */ stage_after_post;
    nmo_array_t /* eng_frame_call_t */ stage_end_frame;
    nmo_array_t /* eng_frame_call_t */ ck_pre_process_order;
    nmo_array_t /* eng_frame_call_t */ ck_post_process_order;
    /* Borrowed from step_frame only while stepping, NULL at checkpoint boundaries. */
    nmo_array_t *frame_calls;
    /* The object kinds the modules added, in order; fixed once the engine starts */
    nmo_array_t /* const eng_object_kind_t * */ object_kinds;
    uint64_t *object_kind_bits; /* cached per-class kind bitsets (kernel/object/object_kind.c) */
    uint8_t *object_kind_cached;
    uint32_t object_kind_words;
    uint32_t object_kind_class_cap;
    uint64_t object_kind_local_box_mask;
    uint64_t object_kind_local_box_classes; /* bit c set if class c (<64) has a local_box kind */
    bool object_kind_has_local_box;
    uint64_t object_kind_automatic_mask;
    uint64_t object_kind_process_mask;
    uint64_t object_kind_created_mask;
    uint64_t object_kind_prepare_create_mask;
    /* The Parameter Operations the engine runs itself (services/operations/operations.h) */
    const struct eng_builtin_operations *builtin_operations;
    /* What the kernel's lower layers ask of its lifecycle layer (kernel/object/module.h) */
    const eng_lifecycle_services_t *lifecycle;
    /* The objects the engine runs, their records and state (kernel/world/world.h) */
    nmo_world_t *world;
    size_t *manager_buckets;
    size_t manager_bucket_count, native_manager_count;
    size_t manager_inactive_sequence;
    struct eng_lifecycle_order *lifecycle_order; /* Borrowed only during notification. */
    bool manager_changing;
    nmo_array_t /* uint8_t * */ heap_payloads;
    nmo_array_t /* eng_blob_entry_t */ indirect_blobs;
    uint32_t free_blob; /* one-based index */
};


static inline void *eng_blob_resolve(const nmo_engine_t *engine, eng_blob_h h)
{
    if (!h.value) return NULL;
    if (h.value & ENG_BLOB_INDIRECT) {
        uint32_t i = h.value & ~ENG_BLOB_INDIRECT;
        return i < engine->indirect_blobs.count
            ? NMO_ARRAY_DATA(eng_blob_entry_t, &engine->indirect_blobs)[i].data : NULL;
    }
    return (void *)((uintptr_t)engine + h.value);
}

#include "kernel/object/param_store.h"

static inline bool eng_vm_valid(const nmo_engine_t *e, const nmo_vm_proto_t *p)
{
    return p->key.vm_epoch == e->vm_host->vm_epoch &&
           p->key.visibility_version == e->world->visibility_version &&
           p->key.type_registry_version == e->types->registry_version &&
           p->key.op_registry_version == (e->operations_registry ? e->operations_registry->registry_version : 0);
}

/* Cache entries contain indices, never pointers into movable world arrays. */
static inline void eng_vm_note_child(nmo_engine_t *engine, uint32_t i, bool on, bool waiting)
{
    eng_vm_host_t *host = engine->vm_host;
    if (!host || i >= host->slot_count) return;
    eng_vm_slot_t *slot = &host->vm_cache[i];
    if (!slot->bound) return;
    eng_vm_plan_t *plan = host->vm_cache[slot->parent].plan;
    if (!plan || plan->proto.key.vm_epoch < host->binding_epoch) return;
    if (ENG_UNLIKELY(slot->ordinal >= 64)) {
        eng_vm_note_extra(plan, slot->ordinal, on, waiting);
        return;
    }
    uint64_t mask = UINT64_C(1) << slot->ordinal;
    uint64_t *set = waiting ? &plan->waiting : &plan->active;
    *set = on ? *set | mask : *set & ~mask;
}

static inline bool eng_node_active(const nmo_engine_t *engine, uint32_t i)
{
    return eng_bit_get(&engine->hot.node_active_bits, i);
}

static inline void eng_set_node_active(nmo_engine_t *engine, uint32_t i, bool on)
{
    if (!eng_bit_set(engine, &engine->hot.node_active_bits, i, on)) return;
    eng_vm_note_child(engine, i, on, false);
}

static inline bool eng_node_wait_msg(const nmo_engine_t *engine, uint32_t i)
{
    return eng_bit_get(&engine->hot.node_wait_msg_bits, i);
}

static inline void eng_set_node_wait_msg(nmo_engine_t *engine, uint32_t i, bool on)
{
    if (!eng_bit_set(engine, &engine->hot.node_wait_msg_bits, i, on)) return;
    eng_vm_note_child(engine, i, on, true);
}

static inline bool eng_node_in_stack(const nmo_engine_t *engine, uint32_t i)
{
    return eng_bit_get(&engine->hot.node_in_stack_bits, i);
}

static inline void eng_set_node_in_stack(nmo_engine_t *engine, uint32_t i, bool on)
{
    eng_bit_set(engine, &engine->hot.node_in_stack_bits, i, on);
}

static inline bool eng_node_exec_last(const nmo_engine_t *engine, uint32_t i)
{
    return eng_bit_get(&engine->hot.node_exec_last_bits, i);
}

static inline void eng_set_node_exec_last(nmo_engine_t *engine, uint32_t i, bool on)
{
    eng_bit_set(engine, &engine->hot.node_exec_last_bits, i, on);
}

static inline bool eng_io_active(const nmo_engine_t *engine, uint32_t i)
{
    return eng_bit_get(&engine->hot.io_active_bits, i);
}

static inline void eng_set_io_active(nmo_engine_t *engine, uint32_t i, bool on)
{
    if (!eng_bit_set(engine, &engine->hot.io_active_bits, i, on)) return;
    eng_vm_host_t *host = engine->vm_host;
    if (!host || i >= host->io_count) return;
    const eng_vm_watch_t *watch = &host->io_watch[i];
    if (ENG_UNLIKELY(watch->wake)) {
        eng_vm_plan_t *sleeping = host->vm_cache[watch->wake - 1u].plan;
        if (sleeping) sleeping->sleep.dirty = true;
    }
    if (!watch->bound) return;
    eng_vm_plan_t *plan = host->vm_cache[watch->graph].plan;
    if (!plan || plan->proto.key.vm_epoch < host->binding_epoch) return;
    if (ENG_UNLIKELY(plan->extra_pulses)) eng_vm_note_links(plan, (uint32_t)watch->links, on);
    else plan->pulses = on ? plan->pulses | watch->links : plan->pulses & ~watch->links;
}

static inline int32_t eng_link_delay(const nmo_engine_t *engine, uint32_t i)
{
    return *(const int32_t *)eng_paged_ro(&engine->hot.link_delay_hot, i);
}

static inline void eng_set_link_delay(nmo_engine_t *engine, uint32_t i, int32_t value)
{
    if (eng_link_delay(engine, i) == value) return;
    int32_t *dst = eng_paged_mut(engine, &engine->hot.link_delay_hot, i);
    if (dst) *dst = value;
}

static inline uint32_t eng_node_flags(const nmo_engine_t *engine, const eng_node_t *node)
{
    uint32_t i = (uint32_t)(node - NMO_ARRAY_DATA(eng_node_t, &engine->nodes));
    return node->flags | (eng_node_active(engine, i) ? CKBEHAVIOR_ACTIVE : 0u) |
           (eng_node_wait_msg(engine, i) ? CKBEHAVIOR_WAITSFORMESSAGE : 0u) |
           (eng_node_exec_last(engine, i) ? CKBEHAVIOR_EXECUTEDLASTFRAME : 0u);
}

static inline void eng_clear_script_request(nmo_engine_t *engine, eng_node_t *node)
{
    if (node->flags & ENG_NEXT_FRAME_FLAGS) {
        node->flags &= ~(uint32_t)ENG_NEXT_FRAME_FLAGS;
        --engine->pending_scripts;
    }
}

static inline bool eng_count_executions(const nmo_engine_t *engine)
{
    return !(engine->options.exec_flags & NMO_ENGINE_EXEC_SKIP_COUNTERS) || engine->profile.enabled;
}

static inline void eng_bump_vm_epoch(nmo_engine_t *engine)
{
    if (engine && engine->vm_host) {
        eng_vm_host_t *host = engine->vm_host;
        host->restored_topology = 0;
        host->topology_epoch = host->binding_epoch = ++host->vm_epoch;
    }
}

/* A length change still forces an OSR exit, but child and pulse subscriptions
   remain live while the program awaits validation of its parameter accesses. */
static inline void eng_bump_param_epoch(nmo_engine_t *engine)
{
    if (engine->vm_host) ++engine->vm_host->vm_epoch;
}

static inline bool eng_storage_reserve(nmo_allocator_t *storage, void **data, size_t *capacity,
                                       size_t needed, size_t item_size)
{
    return nmo_storage_reserve(storage, data, capacity, needed, item_size);
}

static inline void *eng_storage_alloc(nmo_allocator_t *storage, size_t size)
{
    return size != 0 ? nmo_alloc(storage, size, 0u) : NULL;
}

static inline void eng_storage_free(nmo_allocator_t *storage, void *data)
{
    if (data != NULL) {
        nmo_free(storage, data);
    }
}

static inline void *eng_storage_calloc(nmo_allocator_t *storage, size_t count, size_t size)
{
    return nmo_alloc_zeroed_array(storage, count, size, 0u);
}

static inline char *eng_storage_text(nmo_allocator_t *storage, const char *text, size_t length)
{
    return nmo_storage_text(storage, text, length);
}

static inline char *eng_storage_strdup(nmo_allocator_t *storage, const char *text)
{
    return nmo_storage_strdup(storage, text);
}

bool eng_engine_on_owner_thread(const nmo_engine_t *engine);
bool eng_engine_busy(const nmo_engine_t *engine);
bool eng_engine_live(const nmo_engine_t *engine);
bool eng_engine_idle(const nmo_engine_t *engine);
/* The calling thread becomes the engine's owner (kernel/base/trace.c) */
void eng_engine_take_thread(nmo_engine_t *engine);
#ifdef NMO_HAS_CHECKPOINTS
bool nmo_engine_at_checkpoint_boundary(const nmo_engine_t *engine);
#endif
void eng_engine_finish_shutdown(nmo_engine_t *engine);
nmo_status_t eng_engine_save_ex(
    nmo_engine_t *engine,
    const nmo_engine_save_callbacks_t *callbacks,
    nmo_engine_save_stage_fn capture_managers,
    bool run_hooks);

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
    return &NMO_ARRAY_DATA(int32_t, &engine->indexes)[at];
}

static inline eng_entity_slot_t *eng_entity_slot(const nmo_engine_t *engine, size_t index)
{
    return &NMO_ARRAY_DATA(eng_entity_slot_t, &engine->entity_slots)[index];
}

static inline eng_entity_t *eng_entity_at(const nmo_engine_t *engine, size_t index)
{
    const eng_entity_slot_t *slot = eng_entity_slot(engine, index);
#ifdef NMO_HAS_CHECKPOINTS
    if (slot->transform_offset)
        return (eng_entity_t *)((uintptr_t)engine + slot->transform_offset);
#endif
    eng_entity_t *entity = slot->id ? nmo_world_storage_get_held(engine->world, slot->id, engine->entity_cid) : NULL;
    return entity ? entity : (eng_entity_t *)&engine->retired_entity_stub;
}

static inline const eng_entity_t *eng_entity_const_at(const nmo_engine_t *engine, int32_t index)
{
    return eng_entity_at(engine, (size_t)index);
}

static inline eng_entity_render_t *eng_entity_render_at(const nmo_engine_t *engine, int32_t index)
{
    const eng_entity_slot_t *slot = eng_entity_slot(engine, (size_t)index);
#ifdef NMO_HAS_CHECKPOINTS
    if (slot->render_offset)
        return (eng_entity_render_t *)((uintptr_t)engine + slot->render_offset);
#endif
    eng_entity_render_t *render = slot->id ?
        nmo_world_storage_get_held(engine->world, slot->id, engine->entity_render_cid) : NULL;
    return render ? render : (eng_entity_render_t *)&engine->retired_entity_render_stub;
}

static inline const eng_entity_render_t *eng_entity_render_const_at(const nmo_engine_t *engine,
                                                                   int32_t index)
{
    return eng_entity_render_at(engine, index);
}

static inline size_t eng_entity_count(const nmo_engine_t *engine)
{
    return engine->entity_slots.count;
}

static inline eng_object_t *eng_beobject_find(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return engine != NULL && id != 0 && engine->beobject_cid != 0
        ? (eng_object_t *)nmo_world_get_mut(engine->world, id, engine->beobject_cid)
        : NULL;
}

static inline eng_object_t *eng_beobject_held(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return engine != NULL && id != 0 && engine->beobject_cid != 0
        ? (eng_object_t *)nmo_world_storage_get_held(engine->world, id, engine->beobject_cid)
        : NULL;
}

static inline eng_object_t *eng_beobject_ensure(nmo_engine_t *engine, nmo_object_id_t id)
{
    return engine != NULL && id != 0 && engine->beobject_cid != 0
        ? (eng_object_t *)nmo_world_sparse_ensure(engine->world, id, engine->beobject_cid)
        : NULL;
}

static inline eng_object_t *eng_beobjects_slice(const nmo_engine_t *engine, uint32_t *out_count)
{
    void *data = NULL;
    uint32_t count = engine != NULL && engine->beobject_cid != 0
        ? nmo_world_sparse_slice(engine->world, engine->beobject_cid, &data, NULL, NULL)
        : 0u;
    if (out_count != NULL) *out_count = count;
    return (eng_object_t *)data;
}

static inline eng_attr_iter_t eng_attr_iter_init(const nmo_engine_t *engine)
{
    void *data = NULL;
    const nmo_object_id_t *owners = NULL;
    uint32_t count = engine != NULL && engine->world != NULL && engine->attributes.object_cid != 0
        ? nmo_world_sparse_slice(engine->world, engine->attributes.object_cid, &data, &owners, NULL)
        : 0u;
    return (eng_attr_iter_t){
        .engine = engine,
        .holders = (const eng_object_attributes_t *)data,
        .owners = owners,
        .holder_count = count,
    };
}

static inline eng_attribute_t *eng_attr_iter_next_all(eng_attr_iter_t *it)
{
    while (it->holder_index < it->holder_count) {
        const eng_object_attributes_t *holder = &it->holders[it->holder_index];
        if (it->item_index < holder->items.count) {
            return &NMO_ARRAY_DATA(eng_attribute_t, &holder->items)[it->item_index++];
        }
        it->holder_index++;
        it->item_index = 0u;
    }
    return NULL;
}

static inline eng_attribute_t *eng_attr_iter_next(eng_attr_iter_t *it)
{
    while (it->holder_index < it->holder_count) {
        const eng_object_attributes_t *holder = &it->holders[it->holder_index];
        if (it->item_index == 0u && !nmo_world_has(it->engine->world, it->owners[it->holder_index])) {
            it->holder_index++;
            continue;
        }
        if (it->item_index < holder->items.count) {
            return &NMO_ARRAY_DATA(eng_attribute_t, &holder->items)[it->item_index++];
        }
        it->holder_index++;
        it->item_index = 0u;
    }
    return NULL;
}

static inline size_t eng_attributes_total_count(const nmo_engine_t *engine)
{
    eng_attr_iter_t it = eng_attr_iter_init(engine);
    size_t total = 0;
    for (uint32_t i = 0; i < it.holder_count; i++) {
        if (nmo_world_has(engine->world, it.owners[i])) {
            total += it.holders[i].items.count;
        }
    }
    return total;
}

static inline eng_io_t *eng_node_io(nmo_engine_t *engine, const eng_node_t *node,
                                    bool output, int pos)
{
    uint32_t count = output ? node->output_count : node->input_count;
    if (pos < 0 || (uint32_t)pos >= count) {
        return NULL;
    }
    int32_t io = *eng_index(engine, (output ? node->first_output : node->first_input) + (uint32_t)pos);
    return io >= 0 ? &NMO_ARRAY_DATA(eng_io_t, &engine->ios)[io] : NULL;
}

static inline eng_param_t *eng_node_param(nmo_engine_t *engine, uint32_t first, uint32_t count,
                                          int pos)
{
    if (pos < 0 || (uint32_t)pos >= count) {
        return NULL;
    }
    int32_t param = *eng_index(engine, first + (uint32_t)pos);
    return param >= 0 ? &NMO_ARRAY_DATA(eng_param_t, &engine->params)[param] : NULL;
}

/* modules.c, the engine's composition: the one file that names the modules */
/* Set up every built-in module for a new engine and add its managers, the
   kernel's lifecycle managers and the CK managers the engine always has */
nmo_status_t eng_modules_register(nmo_engine_t *engine);

#endif /* ENG_ENGINE_INTERNAL_H */

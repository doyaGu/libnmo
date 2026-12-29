/**
 * @file nmo_engine_diagnostics.h
 * @brief Execution tracing, failure reporting, missing operations and state summaries.
 */

#ifndef NMO_ENGINE_DIAGNOSTICS_H
#define NMO_ENGINE_DIAGNOSTICS_H

#include "engine/nmo_engine.h"

#define NMO_ENGINE_DIAGNOSTICS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_DIAGNOSTICS_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/* Same-build differential testing. With EXEC_VERIFY_VM, bytes contains the
 * canonical state of the last successful step. Borrowed until the next step,
 * restore or destruction. The cumulative host counters are diagnostic only. */
typedef struct nmo_engine_vm_frame {
    const uint8_t *bytes;
    size_t size;
    uint64_t graphs, compiled, osr_exits, inline_calls, tails;
} nmo_engine_vm_frame_t;

NMO_API bool nmo_engine_vm_frame(const nmo_engine_t *engine, nmo_engine_vm_frame_t *out);

typedef enum nmo_engine_event_kind {
    NMO_ENGINE_EVENT_FRAME_BEGIN = 0,  /* frame, time */
    NMO_ENGINE_EVENT_FRAME_END,        /* frame, time */
    NMO_ENGINE_EVENT_ACTIVATE,         /* behavior: a script activated (value 1) or not (0) */
    NMO_ENGINE_EVENT_EXECUTE,          /* behavior executed; result is its return value */
    NMO_ENGINE_EVENT_LINK,             /* object: a link that activated its target now */
    NMO_ENGINE_EVENT_LINK_DELAYED,     /* object: a link that entered its graph's delayed list */
    NMO_ENGINE_EVENT_LINK_ARRIVED,     /* object: a delayed link whose delay ran out */
    NMO_ENGINE_EVENT_OPERATION,        /* object: a parameter operation ran; result is its status */
    NMO_ENGINE_EVENT_UNKNOWN_BLOCK,    /* behavior: a building block without a function executed */
    NMO_ENGINE_EVENT_INFINITE_LOOP,    /* behavior: a graph reached the iteration limit */
    NMO_ENGINE_EVENT_MESSAGE_SENT,     /* behavior: the sender block, if any; object: the
                                          recipient (0 for a broadcast); result: the type */
    NMO_ENGINE_EVENT_MESSAGE_RECEIVED, /* behavior: the block whose wait it ended;
                                          object: the object it reached; result: the type */
    NMO_ENGINE_EVENT_EFFECT,           /* behavior: a block whose effect (on the scene, a
                                          sound, ...) the engine does not simulate;
                                          object: its target */
    NMO_ENGINE_EVENT_FILE_LOADED,      /* behavior: the block that loaded it, if any;
                                          result: the loaded file (nmo_engine_load), or -1
                                          when it could not be loaded */
    /* Opt-in detailed events: a store into a parameter's value has completed.
     * object is the parameter stored into; behavior is always zero.
     * WRITE: a value was set, cleared, edited in place or produced by an
     *   operation; result is zero.
     * COPY: the parameter took another's value, also when an output forwards
     *   it to a destination; result holds the source ID's uint32 bit pattern
     *   (zero for a source without an ID, the object itself when an output
     *   publishes bytes already stored in it).
     * One event follows each completed store, even when the bytes are the
     * same, and precedes the events of the destinations it is forwarded to.
     * Stores committed as one batch (a route's outputs or points) are reported
     * after the whole batch, each parameter once. Copying an object reports
     * COPY, then WRITE if the value was redirected to a copied object.
     * Not reported: a store that failed (a failing operation function may
     * still have changed the output's bytes); storage without an ID; the
     * state a block keeps through a pointer into a local (LOD, lens flares);
     * and values set by creating, loading, retyping, resetting or restoring
     * objects, by giving a "This" parameter its owner, or cleared because the
     * object they name was deleted.
     * Callbacks may read the completed value. They must not change the engine
     * except to request its destruction. */
    NMO_ENGINE_EVENT_PARAMETER_WRITE,
    NMO_ENGINE_EVENT_PARAMETER_COPY,
    /* Only with EXEC_TRACE_VM. Behavior identifies the graph or child,
     * object the executing graph, result a nmo_engine_vm_dispatch_t. */
    NMO_ENGINE_EVENT_VM_DISPATCH,
} nmo_engine_event_kind_t;

typedef enum nmo_engine_vm_dispatch {
    NMO_ENGINE_VM_ENTER = 1,
    NMO_ENGINE_VM_FUSED_ENTER,
    NMO_ENGINE_VM_MASK_POP,
    NMO_ENGINE_VM_STACK_POP,
    NMO_ENGINE_VM_KEY_EVENT,
    NMO_ENGINE_VM_RESUME,
    /* Selecting only VM_DISPATCH preserves optimized execution. A
     * deferred graph has no child dispatch. A direct jump replaces a
     * queue pop. These key markers distinguish actual output pulses
     * from unchanged idle polls in this mode. */
    NMO_ENGINE_VM_DEFER,
    NMO_ENGINE_VM_JUMP,
    NMO_ENGINE_VM_KEY_PRESS,
    NMO_ENGINE_VM_KEY_RELEASE,
    NMO_ENGINE_VM_KEY_IDLE,
    /* VERIFY_VM also reports the keys in a deferred graph. Only the
     * second form uses the cached dependency check without polling. */
    NMO_ENGINE_VM_KEY_POLL,
    NMO_ENGINE_VM_KEY_SLEEP,
} nmo_engine_vm_dispatch_t;

/* Same-build diagnostics for VERIFY_VM. No VM pointers escape. Slots and
 * IO indices come from the loaded node independently of the packed code.
 * The low four bits of wake cover On, Off, Pressed, Released in that order.
 * Readers bits 0 and 1 cover the key source and private state respectively. */
typedef struct nmo_engine_vm_key_info {
    uint64_t enter, dispatch, instruction, route, exit;
    uint32_t ordinal, pc, next_pc, exit_pc, source, state, io[4];
    uint32_t source_width, state_width, first, mask, wake, readers;
    uint64_t active, ready, controls, keyboard, armed_keyboard;
    bool dirty, watches_keys;
    uint64_t program_epoch, live_epoch, program_visibility, live_visibility;
    uint32_t program_types, live_types, program_ops, live_ops;
} nmo_engine_vm_key_info_t;

NMO_API bool nmo_engine_vm_key_info(nmo_engine_t *engine, nmo_object_id_t key,
                                    nmo_engine_vm_key_info_t *out);

typedef struct nmo_engine_event {
    nmo_engine_event_kind_t kind;
    uint64_t frame;
    double time;                    /* engine time at the start of the frame, in ms */
    nmo_object_id_t behavior_id;    /* the behavior involved, or the graph of a link */
    nmo_object_id_t object_id;      /* the link or operation */
    int32_t result;
    uint32_t depth;                 /* nesting of the executing behavior, 0 for a script */
} nmo_engine_event_t;

typedef void (*nmo_engine_trace_fn)(const nmo_engine_event_t *event, void *user_data);

/** Report what the engine does to `fn`; NULL stops reporting. */
NMO_API void nmo_engine_set_trace(nmo_engine_t *engine, nmo_engine_trace_fn fn, void *user_data);

/** Select trace events by bit (1 << event kind). Failure checks are independent.
 * Calling nmo_engine_set_trace again restores control events.
 * Detailed parameter WRITE/COPY events require explicit mask bits. */
NMO_API void nmo_engine_set_trace_events(nmo_engine_t *engine, uint64_t events);

/** Observe sent messages and unknown blocks without enabling instruction tracing.
 * Replaces the trace callback. Setting a trace also clears this observer. */
NMO_API void nmo_engine_set_activity_observer(nmo_engine_t *engine, nmo_engine_trace_fn fn,
                                               void *user_data);

/** Total building block executions, including unknown blocks. */
NMO_API uint64_t nmo_engine_block_executions(const nmo_engine_t *engine);

/** Copy the first selected failure event; false when none (out_event may be NULL). */
NMO_API bool nmo_engine_failure(const nmo_engine_t *engine, nmo_engine_event_t *out_event);

/* ---- Operations without a function ---- */

/**
 * A parameter operation the engine was asked to run for types it has no
 * function for (none of the plugins' registrations matches them or their
 * parents): its output stays as it was, as CK's does. Names are the type
 * registry's ("?" when it has none); the inputs' are NULL for none.
 */
typedef struct nmo_engine_missing_operation {
    nmo_guid_t operation, result, input1, input2;
    const char *operation_name, *result_name, *input1_name, *input2_name;
    uint32_t count; /* the times it was asked for */
} nmo_engine_missing_operation_t;

/** Each signature asked for without a function since the engine was made, once. */
NMO_API const nmo_engine_missing_operation_t *nmo_engine_missing_operations(const nmo_engine_t *engine,
                                                                           size_t *out_count);

/** "execute", "link", ... */
NMO_API const char *nmo_engine_event_kind_name(nmo_engine_event_kind_t kind);

/**
 * Address-independent diagnostic summary of cross-frame engine state for
 * dual-live divergence checks (clock, RNG, object/ID counters, pending and
 * delayed scheduling queues, active scripts and physics joints).
 */
typedef struct nmo_engine_diagnostic_summary {
    uint64_t time_bits;              /* IEEE-754 binary64 bit pattern of engine->time */
    uint32_t random_state;           /* engine->random_state */
    nmo_object_id_t next_engine_id;  /* next runtime object ID */
    uint32_t live_object_count;      /* non-destroyed objects across loaded modules */
    uint32_t pending_message_count;  /* messages queued for end-of-frame dispatch */
    uint64_t pending_message_hash;   /* FNV-1a order hash of queued messages */
    uint32_t received_message_count; /* messages delivered in the last dispatch */
    uint64_t received_message_hash;  /* FNV-1a order hash of received messages */
    uint32_t delayed_link_count;     /* active delayed links across behavior graphs */
    uint64_t delayed_link_hash;      /* FNV-1a order hash of (graph_id, link_id, delay) */
    uint32_t wait_count;             /* active message waits */
    uint64_t wait_hash;              /* FNV-1a order hash of active waits */
    uint32_t active_script_count;    /* active scripts (CKBEHAVIOR_SCRIPT | CKBEHAVIOR_ACTIVE) */
    uint32_t active_behavior_count;  /* active behavior nodes */
    uint32_t joint_count;            /* live physics constraints / springs / forces */
} nmo_engine_diagnostic_summary_t;

/** Populate an address-independent diagnostic summary of the engine's live state. */
NMO_API bool nmo_engine_diagnostic_summary(const nmo_engine_t *engine,
                                           nmo_engine_diagnostic_summary_t *out);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_DIAGNOSTICS_H */

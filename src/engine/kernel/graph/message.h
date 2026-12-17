/**
 * @file kernel/graph/message.h
 * @brief The message manager: messages sent in a frame, the behaviors
 *        waiting for them, and what objects received.
 */

#ifndef ENG_KERNEL_GRAPH_MESSAGE_H
#define ENG_KERNEL_GRAPH_MESSAGE_H

#include "../base/base.h"
#include "core/nmo_array.h"

/* CK_MESSAGE_SENDINGTYPE */
#define ENG_MESSAGE_BROADCAST 1
#define ENG_MESSAGE_SINGLE 2
#define ENG_MESSAGE_GROUP 3

typedef struct eng_message {
    int32_t type;
    int32_t sending;              /* ENG_MESSAGE_* */
    nmo_object_id_t sender;
    nmo_object_id_t recipient;    /* single and group messages */
    nmo_class_id_t broadcast_cid; /* broadcast messages */
    int32_t sent_by;              /* the node that sent it, -1 for the host */
} eng_message_t;

struct nmo_engine_message {
    nmo_engine_t *engine;
    uint32_t slot; /* one-based index while live, next free index otherwise */
    eng_message_t header;
    size_t references, parameter_count, parameter_capacity;
    nmo_object_id_t *parameters;
};

/* A behavior waiting for a message (CKWaitingObject). */
typedef struct eng_wait {
    int32_t type;
    int32_t node;
    int32_t output;            /* io activated on arrival; -1 for none */
    nmo_object_id_t object;    /* the object the message has to reach */
    uint64_t ticket;           /* zero for the original output-pulse wait */
    uint64_t frame;            /* delivery order of ready tickets */
    uint32_t position;
    bool ready;
} eng_wait_t;

/* A message an object received in the last dispatch (CKBeObject last frame messages). */
typedef struct eng_received {
    nmo_object_id_t object;
    int32_t type;
    nmo_object_id_t sender;
    uint32_t message;
} eng_received_t;

/* CKMessageManager */
typedef struct eng_messages {
    nmo_array_t /* uint32_t */ sent; /* this frame */
    nmo_array_t /* eng_wait_t */ waits;
    nmo_array_t /* eng_received_t */ received;
    nmo_array_t listeners;               /* BeObject retention counts, including scriptless objects */
    nmo_array_t /* char * */ names;       /* the message types, by type */
    nmo_array_t /* nmo_engine_message_t * */ pages;
    uint32_t free_slot;
    bool dispatching;
} eng_messages_t;

/* Queues own references. Their indices cannot be recycled until all deliveries,
 * including detached batches in nested callbacks, have released the message.
 * The SDK exposes stable pointers, so only the page directory can move. */
enum { ENG_MESSAGES_PER_PAGE = 32 };

static inline nmo_engine_message_t *eng_message_at(const eng_messages_t *pool, uint32_t slot)
{
    const uint32_t index = slot - 1u;
    return &NMO_ARRAY_DATA(nmo_engine_message_t *, &pool->pages)
        [index / ENG_MESSAGES_PER_PAGE][index % ENG_MESSAGES_PER_PAGE];
}

void eng_free_messages(nmo_engine_t *engine);
nmo_status_t eng_send(nmo_engine_t *engine, const eng_message_t *message);
nmo_status_t eng_send_retained(nmo_engine_t *engine, const eng_message_t *header,
                                nmo_engine_message_t **out);
void eng_forget_messages_for_object(nmo_engine_t *engine, nmo_object_id_t object);
uint32_t eng_message_listener_count(const nmo_engine_t *engine, nmo_object_id_t object);
/* CKBeObject::GetLastFrameMessage: the `pos`th message `object` received; NULL when none */
const eng_received_t *eng_last_frame_message(const nmo_engine_t *engine, nmo_object_id_t object,
                                             int pos);
nmo_status_t eng_register_wait(nmo_engine_t *engine, int32_t type, int32_t node, int output_pos,
                               nmo_object_id_t object);
void eng_unregister_wait(nmo_engine_t *engine, int32_t type, int32_t node, int output_pos);
void eng_clear_ticketed_waits(nmo_engine_t *engine, int32_t node);
/* CKMessageManager::PostProcess: deliver this frame's messages. */
void eng_dispatch_messages(nmo_engine_t *engine);
/* CKMessageManager::OnCKReset: no waits and no messages. */
void eng_reset_messages(nmo_engine_t *engine);
/* The engine message type named `name`, made when there is none (AddMessageType). */
int32_t eng_message_type_add(nmo_engine_t *engine, const char *name);

#endif /* ENG_KERNEL_GRAPH_MESSAGE_H */

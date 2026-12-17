/**
 * @file message.c
 * @brief Messages: sending, waiting, and the delivery at the end of a frame.
 *
 * Follows CKMessageManager: SendMessage* queue a message for this frame,
 * RegisterWait/UnRegisterWait keep the waiting list, and PostProcess
 * delivers the frame's messages after the behaviors ran.
 */

#include "block_util.h"

#include "format/nmo_object.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_object_repository.h"
#include "type/nmo_type_query.h"

#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Message types
 * ============================================================================ */

void eng_free_messages(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->messages.names.count; i++) {
        eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(char *, &engine->messages.names)[i]);
    }
    nmo_array_dispose(&engine->messages.names);
    nmo_array_dispose(&engine->messages.sent);
    nmo_array_dispose(&engine->messages.waits);
    nmo_array_dispose(&engine->messages.received);
    nmo_array_dispose(&engine->messages.listeners);
    for (size_t i = 0; i < engine->messages.pages.count; ++i) {
        nmo_engine_message_t *page = NMO_ARRAY_DATA(nmo_engine_message_t *, &engine->messages.pages)[i];
        for (size_t j = 0; j < ENG_MESSAGES_PER_PAGE; ++j)
            nmo_free(engine->world_allocator, page[j].parameters);
        nmo_free(engine->world_allocator, page);
    }
    nmo_array_dispose(&engine->messages.pages);
    engine->messages.free_slot = 0;
}

int32_t nmo_engine_message_type_count(const nmo_engine_t *engine)
{
    return engine != NULL ? (int32_t)engine->messages.names.count : 0;
}

int32_t nmo_engine_register_message_type(nmo_engine_t *engine, const char *name)
{
    if (engine == NULL || engine->ending || name == NULL || name[0] == '\0') {
        return -1;
    }
    return eng_message_type_add(engine, name);
}

nmo_status_t nmo_engine_rename_message_type(nmo_engine_t *engine, int32_t type, const char *name)
{
    if (engine == NULL || engine->ending || nmo_engine_message_type_name(engine, type) == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    const char *replacement = name != NULL ? name : "";
    char *copy = eng_storage_strdup(engine->world_allocator, replacement);
    if (!copy) return NMO_ERR_NOMEM;
    eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(char *, &engine->messages.names)[type]);
    NMO_ARRAY_DATA(char *, &engine->messages.names)[type] = copy;
    return NMO_OK;
}

/* ============================================================================
 * Sending and waiting
 * ============================================================================ */

static nmo_engine_message_t *create_message(nmo_engine_t *engine, const eng_message_t *header)
{
    eng_messages_t *pool = &engine->messages;
    if (!pool->free_slot) {
        if (pool->pages.count >= UINT32_MAX / ENG_MESSAGES_PER_PAGE) return NULL;
        uint32_t first = (uint32_t)pool->pages.count * ENG_MESSAGES_PER_PAGE + 1u;
        nmo_engine_message_t *page = nmo_alloc_zeroed_array(engine->world_allocator,
            ENG_MESSAGES_PER_PAGE, sizeof(*page), _Alignof(nmo_engine_message_t));
        if (!page) return NULL;
        nmo_engine_message_t **entry = NULL;
        if (!NMO_ARRAY_PUSH(&pool->pages, engine->world_allocator, entry)) {
            nmo_free(engine->world_allocator, page);
            return NULL;
        }
        *entry = page;
        /* A page stays with its world. Reusing a slot only changes the
         * queue state, never the SDK owner binding. */
        for (uint32_t i = 0; i < ENG_MESSAGES_PER_PAGE; ++i) {
            page[i].engine = engine;
            if (i + 1 < ENG_MESSAGES_PER_PAGE) page[i].slot = first + i + 1;
        }
        pool->free_slot = first;
    }
    uint32_t slot = pool->free_slot;
    nmo_engine_message_t *message = eng_message_at(pool, slot);
    pool->free_slot = message->slot;
    *message = (nmo_engine_message_t){.engine = engine, .header = *header, .references = 1,
                                     .slot = slot};
    return message;
}

nmo_status_t nmo_engine_message_create(nmo_engine_t *engine, int32_t type,
                                       nmo_engine_message_route_t route, uint32_t recipient,
                                       nmo_object_id_t sender, nmo_engine_message_t **out)
{
    if (out == NULL) return NMO_ERR_INVALID_ARGUMENT;
    *out = NULL;
    if (engine == NULL || engine->ending) return NMO_ERR_INVALID_ARGUMENT;

    eng_message_t header = {.type = type, .sender = sender, .sent_by = -1};
    switch (route) {
    case NMO_ENGINE_MESSAGE_SINGLE:
        header.sending = ENG_MESSAGE_SINGLE;
        header.recipient = recipient;
        break;
    case NMO_ENGINE_MESSAGE_GROUP:
        header.sending = ENG_MESSAGE_GROUP;
        header.recipient = recipient;
        break;
    case NMO_ENGINE_MESSAGE_BROADCAST:
        header.sending = ENG_MESSAGE_BROADCAST;
        if (eng_is_child_class(engine, recipient, NMO_CID_BEOBJECT)) header.broadcast_cid = recipient;
        break;
    default:
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out = create_message(engine, &header);
    return *out != NULL ? NMO_OK : NMO_ERR_NOMEM;
}

void nmo_engine_message_retain(nmo_engine_message_t *message)
{
    if (message != NULL && message->references) ++message->references;
}

void nmo_engine_message_release(nmo_engine_message_t *message)
{
    if (message == NULL || !message->references || --message->references != 0) return;
    nmo_engine_t *engine = message->engine;
    ++engine->callback_depth;
    if (!engine->ending) {
        for (size_t i = 0; i < message->parameter_count; ++i) {
            nmo_object_id_t id = message->parameters[i];
            eng_param_t *param = eng_live_value_parameter(engine, id);
            if (param == NULL || !param->message_delete_after_use) continue;
            /* CKMessage::~CKMessage uses CK_DESTROY_TEMPOBJECT, so a
               recipient's destruction can retire its payload without a
               second sequence of deletion notifications. */
            if (!engine->dynamic.defer) {
                engine->lifecycle->destroy_object_now(engine, id);
            } else if (eng_reserve_parameter_retirements(engine, 1)) {
                size_t index = engine->dynamic.retired_values.count++;
                NMO_ARRAY_DATA(eng_retired_parameter_value_t, &engine->dynamic.retired_values)[index] =
                    (eng_retired_parameter_value_t){.temporary = true, .parameter = id};
            }
        }
    }
    nmo_allocator_t *allocator = engine->world_allocator;
    nmo_free(allocator, message->parameters);
    /* Parameter destruction can reenter the manager. Recycle only afterwards. */
    uint32_t slot = message->slot;
    *message = (nmo_engine_message_t){.engine = engine, .slot = engine->messages.free_slot};
    engine->messages.free_slot = slot;
    --engine->callback_depth;
    engine->lifecycle->finish_shutdown(engine);
}

nmo_status_t nmo_engine_message_send(nmo_engine_message_t *message)
{
    if (message == NULL || !message->references || message->header.type < 0 || message->engine->ending ||
        message->engine->shutdown_requested) return NMO_ERR_INVALID_ARGUMENT;
    nmo_engine_t *engine = message->engine;
    uint32_t *slot = NULL;
    if (!NMO_ARRAY_PUSH(&engine->messages.sent, engine->world_allocator, slot)) return NMO_ERR_NOMEM;
    nmo_engine_message_retain(message);
    *slot = message->slot;
    const eng_message_t *header = &message->header;
    ++engine->callback_depth;
    eng_emit(engine, NMO_ENGINE_EVENT_MESSAGE_SENT, header->sent_by,
             header->sending == ENG_MESSAGE_BROADCAST ? 0 : header->recipient, header->type);
    --engine->callback_depth;
    engine->lifecycle->finish_shutdown(engine);
    return NMO_OK;
}

nmo_status_t nmo_engine_message_add_parameter(nmo_engine_message_t *message,
                                              nmo_object_id_t id, bool delete_after_use)
{
    if (message == NULL || !message->references || message->engine->ending) return NMO_ERR_INVALID_ARGUMENT;
    nmo_engine_t *engine = message->engine;
    eng_param_t *param = eng_live_value_parameter(engine, id);
    if (param == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (message->parameter_count == message->parameter_capacity) {
        size_t capacity = message->parameter_capacity != 0 ? 2 * message->parameter_capacity : 4;
        if (capacity < message->parameter_capacity || capacity > SIZE_MAX / sizeof(id))
            return NMO_ERR_NOMEM;
        nmo_allocator_t *allocator = engine->world_allocator;
        nmo_object_id_t *data = nmo_alloc(allocator, capacity * sizeof(id), _Alignof(nmo_object_id_t));
        if (data == NULL) return NMO_ERR_NOMEM;
        if (message->parameter_count != 0)
            memcpy(data, message->parameters, message->parameter_count * sizeof(id));
        nmo_free(allocator, message->parameters);
        message->parameters = data;
        message->parameter_capacity = capacity;
    }
    param->message_delete_after_use = delete_after_use;
    message->parameters[message->parameter_count++] = id;
    return NMO_OK;
}

nmo_status_t nmo_engine_message_remove_parameter(nmo_engine_message_t *message, nmo_object_id_t id)
{
    if (message == NULL || message->parameter_count == 0 ||
        eng_live_value_parameter(message->engine, id) == NULL) return NMO_ERR_INVALID_ARGUMENT;
    for (size_t i = 0; i < message->parameter_count; ++i) {
        if (message->parameters[i] == id) {
            --message->parameter_count;
            memmove(&message->parameters[i], &message->parameters[i + 1],
                    (message->parameter_count - i) * sizeof(id));
            break;
        }
    }
    return NMO_OK;
}

size_t nmo_engine_message_parameter_count(const nmo_engine_message_t *message)
{
    return message != NULL ? message->parameter_count : 0;
}

nmo_object_id_t nmo_engine_message_parameter(const nmo_engine_message_t *message, size_t position)
{
    if (message == NULL || position >= message->parameter_count) return 0;
    nmo_object_id_t id = message->parameters[position];
    return eng_live_value_parameter(message->engine, id) != NULL ? id : 0;
}

nmo_status_t eng_send_retained(nmo_engine_t *engine, const eng_message_t *header,
                                nmo_engine_message_t **out)
{
    *out = NULL;
    if (header->type < 0 || engine->ending || engine->shutdown_requested)
        return NMO_ERR_INVALID_ARGUMENT;
    nmo_engine_message_t *message = create_message(engine, header);
    if (message == NULL) return NMO_ERR_NOMEM;
    nmo_status_t status = nmo_engine_message_send(message);
    if (status == NMO_OK) *out = message;
    else nmo_engine_message_release(message);
    return status;
}

nmo_status_t eng_send(nmo_engine_t *engine, const eng_message_t *header)
{
    nmo_engine_message_t *message;
    nmo_status_t status = eng_send_retained(engine, header, &message);
    nmo_engine_message_release(message);
    return status;
}

const eng_received_t *eng_last_frame_message(const nmo_engine_t *engine, nmo_object_id_t object,
                                             int pos)
{
    for (size_t i = 0; pos >= 0 && i < engine->messages.received.count; i++) {
        const eng_received_t *r = &NMO_ARRAY_DATA(eng_received_t, &engine->messages.received)[i];
        if (r->object == object && pos-- == 0) {
            return r;
        }
    }
    return NULL;
}

nmo_engine_message_t *nmo_engine_last_frame_message(const nmo_engine_t *engine,
                                                     nmo_object_id_t object, int position)
{
    const eng_received_t *received = engine != NULL ? eng_last_frame_message(engine, object, position) : NULL;
    return received != NULL ? eng_message_at(&engine->messages, received->message) : NULL;
}

nmo_status_t nmo_engine_send_message(nmo_engine_t *engine, int32_t type,
                                     nmo_object_id_t recipient, nmo_object_id_t sender)
{
    if (engine == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    eng_message_t message = {.type = type, .sending = ENG_MESSAGE_SINGLE, .sender = sender,
                             .recipient = recipient, .sent_by = -1};
    return eng_send(engine, &message);
}

nmo_status_t nmo_engine_broadcast_message(nmo_engine_t *engine, int32_t type,
                                          nmo_class_id_t class_id, nmo_object_id_t sender)
{
    if (engine == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    eng_message_t message = {.type = type, .sending = ENG_MESSAGE_BROADCAST, .sender = sender,
                             .broadcast_cid = class_id, .sent_by = -1};
    return eng_send(engine, &message);
}

nmo_status_t eng_register_wait(nmo_engine_t *engine, int32_t type, int32_t node, int output_pos,
                               nmo_object_id_t object)
{
    if (type < 0 || (size_t)type >= engine->messages.names.count) {
        return NMO_ERR_INVALID_ARGUMENT; /* CKERR_INVALIDMESSAGE */
    }
    eng_node_t *n = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node];
    eng_io_t *io = eng_node_io(engine, n, true, output_pos);
    int32_t output = io != NULL ? (int32_t)(io - NMO_ARRAY_DATA(eng_io_t, &engine->ios)) : -1;
    eng_set_node_wait_msg(engine, node, true);
    for (size_t i = 0; i < engine->messages.waits.count; i++) {
        const eng_wait_t *w = &NMO_ARRAY_DATA(eng_wait_t, &engine->messages.waits)[i];
        if (!w->ticket && w->type == type && w->node == node && w->output == output) {
            return NMO_ERR_ALREADY_EXISTS;
        }
    }
    eng_wait_t *slot = NULL;
    if (!NMO_ARRAY_PUSH(&engine->messages.waits, engine->world_allocator, slot)) {
        return NMO_ERR_NOMEM;
    }
    *slot = (eng_wait_t){.type = type, .node = node, .output = output, .object = object};
    return NMO_OK;
}

static void eng_remove_wait(nmo_engine_t *engine, size_t index)
{
    memmove(&NMO_ARRAY_DATA(eng_wait_t, &engine->messages.waits)[index], &NMO_ARRAY_DATA(eng_wait_t, &engine->messages.waits)[index + 1u],
            (engine->messages.waits.count - index - 1u) * sizeof(eng_wait_t));
    engine->messages.waits.count--;
}

void eng_unregister_wait(nmo_engine_t *engine, int32_t type, int32_t node, int output_pos)
{
    if (type < 0 || (size_t)type >= engine->messages.names.count) {
        return;
    }
    eng_node_t *n = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node];
    eng_io_t *io = output_pos != -1 ? eng_node_io(engine, n, true, output_pos) : NULL;
    int32_t output = io != NULL ? (int32_t)(io - NMO_ARRAY_DATA(eng_io_t, &engine->ios)) : -1;
    bool removed = false;
    for (size_t i = 0; i < engine->messages.waits.count;) {
        const eng_wait_t *w = &NMO_ARRAY_DATA(eng_wait_t, &engine->messages.waits)[i];
        if (!w->ticket && w->type == type && w->node == node &&
            (output < 0 || w->output == output)) {
            eng_remove_wait(engine, i);
            removed = true;
            if (output >= 0) {
                break;
            }
        } else {
            i++;
        }
    }
    if (!removed) {
        return;
    }
    for (size_t i = 0; i < engine->messages.waits.count; i++) {
        if (NMO_ARRAY_DATA(eng_wait_t, &engine->messages.waits)[i].node == node) {
            return;
        }
    }
    eng_set_node_wait_msg(engine, node, false);
}

static void clear_ticketed_waits(nmo_engine_t *engine, int32_t node, uint64_t ticket)
{
    bool removed = false, has_other = false;
    for (size_t i = 0; i < engine->messages.waits.count;) {
        const eng_wait_t *w = &NMO_ARRAY_DATA(eng_wait_t, &engine->messages.waits)[i];
        if (w->node == node && w->ticket && (!ticket || w->ticket == ticket)) {
            eng_remove_wait(engine, i);
            removed = true;
        } else {
            has_other |= w->node == node;
            ++i;
        }
    }
    if (removed && !has_other)
        eng_set_node_wait_msg(engine, node, false);
}

void eng_clear_ticketed_waits(nmo_engine_t *engine, int32_t node)
{
    clear_ticketed_waits(engine, node, 0);
}

void nmo_engine_block_cancel_message(nmo_engine_block_t *block, uint64_t ticket)
{
    if (ticket)
        clear_ticketed_waits(block->engine, block->node, ticket);
}

nmo_status_t nmo_engine_block_arm_message(nmo_engine_block_t *block, int32_t type,
                                          nmo_object_id_t object, uint64_t ticket)
{
    nmo_engine_t *engine = block->engine;
    if (!ticket || !nmo_engine_message_type_name(engine, type) ||
        !eng_is_child_class(engine, eng_object_class(engine, object), NMO_CID_BEOBJECT))
        return NMO_ERR_INVALID_ARGUMENT;
    for (size_t i = 0; i < engine->messages.waits.count; ++i) {
        const eng_wait_t *w = &NMO_ARRAY_DATA(eng_wait_t, &engine->messages.waits)[i];
        if (w->node == block->node && w->ticket == ticket)
            return NMO_ERR_ALREADY_EXISTS;
    }
    eng_wait_t *slot = NULL;
    if (!NMO_ARRAY_PUSH(&engine->messages.waits, engine->world_allocator, slot))
        return NMO_ERR_NOMEM;
    *slot = (eng_wait_t){.type = type, .node = block->node, .output = -1, .object = object,
                         .ticket = ticket};
    eng_set_node_wait_msg(engine, block->node, true);
    return NMO_OK;
}

uint64_t nmo_engine_block_take_message(nmo_engine_block_t *block)
{
    nmo_engine_t *engine = block->engine;
    size_t chosen = engine->messages.waits.count;
    for (size_t i = 0; i < engine->messages.waits.count; ++i) {
        const eng_wait_t *w = &NMO_ARRAY_DATA(eng_wait_t, &engine->messages.waits)[i];
        if (w->node != block->node || !w->ready)
            continue;
        if (chosen == engine->messages.waits.count) {
            chosen = i;
            continue;
        }
        const eng_wait_t *first = &NMO_ARRAY_DATA(eng_wait_t, &engine->messages.waits)[chosen];
        if (w->frame < first->frame || (w->frame == first->frame && w->position < first->position))
            chosen = i;
    }
    if (chosen == engine->messages.waits.count)
        return 0;
    uint64_t ticket = NMO_ARRAY_DATA(eng_wait_t, &engine->messages.waits)[chosen].ticket;
    eng_remove_wait(engine, chosen);
    for (size_t i = 0; i < engine->messages.waits.count; ++i)
        if (NMO_ARRAY_DATA(eng_wait_t, &engine->messages.waits)[i].node == block->node)
            return ticket;
    eng_set_node_wait_msg(engine, block->node, false);
    return ticket;
}

void nmo_engine_block_clear_messages(nmo_engine_block_t *block)
{
    eng_clear_ticketed_waits(block->engine, block->node);
}

static void release_pending(nmo_engine_t *engine)
{
    nmo_array_t pending = engine->messages.sent;
    engine->messages.sent = (nmo_array_t){0};
    uint32_t *items = NMO_ARRAY_DATA(uint32_t, &pending);
    for (size_t i = 0; i < pending.count; ++i)
        nmo_engine_message_release(eng_message_at(&engine->messages, items[i]));
    if (engine->messages.sent.data == NULL && engine->messages.sent.element_size == 0) {
        pending.count = 0;
        engine->messages.sent = pending;
    } else {
        nmo_array_dispose(&pending);
    }
}

static void release_received(nmo_engine_t *engine)
{
    nmo_array_t received = engine->messages.received;
    engine->messages.received = (nmo_array_t){0};
    eng_received_t *items = NMO_ARRAY_DATA(eng_received_t, &received);
    for (size_t i = 0; i < received.count; ++i)
        nmo_engine_message_release(eng_message_at(&engine->messages, items[i].message));
    if (engine->messages.received.data == NULL && engine->messages.received.element_size == 0) {
        received.count = 0;
        engine->messages.received = received;
    } else {
        nmo_array_dispose(&received);
    }
}

void eng_reset_messages(nmo_engine_t *engine)
{
    engine->messages.waits.count = 0;
    release_pending(engine);
    release_received(engine);
}

typedef struct message_listener {
    nmo_object_id_t object;
    uint32_t count;
} message_listener_t;

static size_t find_listener(const nmo_array_t *listeners, nmo_object_id_t object)
{
    const message_listener_t *entries = listeners->data;
    size_t first = 0, last = listeners->count;
    while (first < last) {
        size_t mid = first + (last - first) / 2u;
        if (entries[mid].object < object) first = mid + 1u;
        else last = mid;
    }
    return first;
}

void nmo_engine_block_set_waiting_for_messages(nmo_engine_block_t *block, nmo_object_id_t object,
                                               bool waiting)
{
    nmo_engine_t *engine = block->engine;
    if (!eng_is_child_class(engine, eng_object_class(engine, object), NMO_CID_BEOBJECT)) return;
    nmo_array_t *listeners = &engine->messages.listeners;
    size_t at = find_listener(listeners, object);
    message_listener_t *entry = nmo_array_get(listeners, at);
    if (entry != NULL && entry->object == object) {
        if (waiting) {
            if (entry->count != UINT32_MAX) ++entry->count;
        } else if (--entry->count == 0) {
            (void)nmo_array_remove(listeners, at, NULL);
        }
    } else if (waiting) {
        if (listeners->element_size == 0)
            (void)nmo_array_init(listeners, sizeof(message_listener_t), 0, engine->world_allocator);
        const message_listener_t added = {.object = object, .count = 1};
        (void)nmo_array_insert(listeners, at, &added);
    }
}

void eng_forget_messages_for_object(nmo_engine_t *engine, nmo_object_id_t object)
{
    nmo_array_t *listeners = &engine->messages.listeners;
    size_t at = find_listener(listeners, object);
    const message_listener_t *entry = nmo_array_get(listeners, at);
    if (entry != NULL && entry->object == object) (void)nmo_array_remove(listeners, at, NULL);

    for (size_t i = 0; i < engine->messages.received.count;) {
        eng_received_t *received = &NMO_ARRAY_DATA(eng_received_t, &engine->messages.received)[i];
        if (received->object != object) {
            ++i;
            continue;
        }
        nmo_engine_message_t *message = eng_message_at(&engine->messages, received->message);
        --engine->messages.received.count;
        memmove(received, received + 1, (engine->messages.received.count - i) * sizeof(*received));
        nmo_engine_message_release(message);
    }
}

/* ============================================================================
 * Delivery
 * ============================================================================ */

static void eng_add_received(nmo_engine_t *engine, nmo_object_id_t object,
                             nmo_engine_message_t *message)
{
    for (size_t i = 0; i < engine->messages.received.count; i++) {
        const eng_received_t *r = &NMO_ARRAY_DATA(eng_received_t, &engine->messages.received)[i];
        if (r->object == object && r->message == message->slot) return;
    }
    eng_received_t *slot = NULL;
    if (!NMO_ARRAY_PUSH(&engine->messages.received, engine->world_allocator, slot)) return;
    nmo_engine_message_retain(message);
    *slot = (eng_received_t){.object = object, .type = message->header.type,
                             .sender = message->header.sender, .message = message->slot};
}

static bool can_retain_message(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return (!engine->has_level_scene && engine->current_scene == 0) ||
           eng_current_scene_object_is_active(engine, id);
}

uint32_t eng_message_listener_count(const nmo_engine_t *engine, nmo_object_id_t object)
{
    const nmo_array_t *listeners = &engine->messages.listeners;
    const message_listener_t *entry = nmo_array_get(listeners, find_listener(listeners, object));
    return entry != NULL && entry->object == object ? entry->count : 0;
}

static bool eng_object_waits_for_messages(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return eng_message_listener_count(engine, id) != 0 && can_retain_message(engine, id);
}

/* CKMessageManager::AddMessageToObject */
static void eng_deliver_to(nmo_engine_t *engine, nmo_engine_message_t *message)
{
    nmo_object_id_t id = message->header.recipient;
    if (message->header.sending != ENG_MESSAGE_GROUP) {
        if (id != 0 && eng_object_waits_for_messages(engine, id)) {
            eng_add_received(engine, id, message);
        }
        return;
    }

    nmo_array_t /* nmo_object_id_t */ pending = {0};
    eng_map_t visited = {0};
    for (;;) {
        /* Ordinary retention stores each message once per object, including
         * shared leaves. Visiting each group once also handles cyclic input. */
        if (id != 0 && eng_map_get(&visited, id) < 0) {
            if (!eng_map_put(&visited, id, 1)) break;
            if (eng_object_waits_for_messages(engine, id)) {
                eng_add_received(engine, id, message);
            }
            for (int32_t i = nmo_engine_group_count(engine, id); i > 0; --i) {
                nmo_object_id_t *slot = NULL;
                if (!NMO_ARRAY_PUSH(&pending, engine->host_allocator, slot)) goto done;
                *slot = nmo_engine_group_object(engine, id, i - 1);
            }
        }
        if (pending.count == 0) break;
        id = NMO_ARRAY_DATA(nmo_object_id_t, &pending)[--pending.count];
    }
done:
    eng_map_release(&visited);
    nmo_array_dispose(&pending);
}

static bool eng_group_has(nmo_engine_t *engine, nmo_object_id_t group, nmo_object_id_t id)
{
    int32_t members = nmo_engine_group_count(engine, group);
    for (int32_t i = 0; i < members; i++) {
        if (nmo_engine_group_object(engine, group, i) == id) {
            return true;
        }
    }
    return false;
}

static bool eng_wait_matches(nmo_engine_t *engine, const eng_wait_t *wait,
                             const eng_message_t *message)
{
    switch (message->sending) {
    case ENG_MESSAGE_BROADCAST:
        return eng_is_child_class(engine, eng_object_class(engine, wait->object),
                                  message->broadcast_cid);
    case ENG_MESSAGE_SINGLE:
        return wait->object == message->recipient;
    case ENG_MESSAGE_GROUP:
        return wait->object == message->recipient ||
               eng_group_has(engine, message->recipient, wait->object);
    default:
        return false;
    }
}

void eng_dispatch_messages(nmo_engine_t *engine)
{
    engine->messages.dispatching = true;
    /* Last frame's messages are gone (RemoveAllLastFrameMessage) */
    release_received(engine);

    for (size_t m = 0; m < engine->messages.sent.count; m++) {
        uint32_t slot = NMO_ARRAY_DATA(uint32_t, &engine->messages.sent)[m];
        nmo_engine_message_t *payload = eng_message_at(&engine->messages, slot);
        eng_message_t message = payload->header;
        uint32_t position = (uint32_t)m;
        if (message.sending == ENG_MESSAGE_BROADCAST) {
            const nmo_array_t *listeners = &engine->messages.listeners;
            const message_listener_t *entries = listeners->data;
            for (size_t o = 0; o < listeners->count; o++) {
                nmo_object_id_t id = entries[o].object;
                if (can_retain_message(engine, id) &&
                    eng_is_child_class(engine, eng_object_class(engine, id), message.broadcast_cid)) {
                    eng_add_received(engine, id, payload);
                }
            }
        } else {
            eng_deliver_to(engine, payload);
        }

        for (size_t i = 0; i < engine->messages.waits.count;) {
            eng_wait_t wait = NMO_ARRAY_DATA(eng_wait_t, &engine->messages.waits)[i];
            if (wait.ready || wait.type != message.type || wait.object == 0 ||
                (wait.ticket && !eng_object_class(engine, wait.object)) ||
                !eng_wait_matches(engine, &wait, &message)) {
                i++;
                continue;
            }
            eng_add_received(engine, wait.object, payload);
            if (wait.ticket) {
                eng_wait_t *ready = &NMO_ARRAY_DATA(eng_wait_t, &engine->messages.waits)[i++];
                ready->ready = true;
                ready->frame = engine->frame;
                ready->position = position;
                eng_set_node_active(engine, wait.node, true);
                eng_emit(engine, NMO_ENGINE_EVENT_MESSAGE_RECEIVED, wait.node, wait.object,
                         message.type);
                continue;
            }
            if (wait.output >= 0 && eng_node_wait_msg(engine, wait.node)) {
                eng_set_io_active(engine, wait.output, true);
            }
            eng_set_node_wait_msg(engine, wait.node, false);
            eng_remove_wait(engine, i);
            eng_emit(engine, NMO_ENGINE_EVENT_MESSAGE_RECEIVED, wait.node, wait.object,
                     message.type);
        }
    }
    release_pending(engine);
    engine->messages.dispatching = false;
}

nmo_status_t nmo_engine_block_send_message_inputs(nmo_engine_block_t *block, int32_t type,
    nmo_engine_message_route_t route, uint32_t recipient, nmo_object_id_t sender, int first_input)
{
    if (block == NULL || first_input < 0) return NMO_ERR_INVALID_ARGUMENT;
    eng_message_t header = {.type = type, .sender = sender, .sent_by = block->node};
    switch (route) {
    case NMO_ENGINE_MESSAGE_SINGLE: header.sending = ENG_MESSAGE_SINGLE; header.recipient = recipient; break;
    case NMO_ENGINE_MESSAGE_GROUP: header.sending = ENG_MESSAGE_GROUP; header.recipient = recipient; break;
    case NMO_ENGINE_MESSAGE_BROADCAST: header.sending = ENG_MESSAGE_BROADCAST; header.broadcast_cid = recipient; break;
    default: return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_engine_message_t *message = NULL;
    nmo_status_t status = eng_send_retained(block->engine, &header, &message);
    if (status == NMO_OK) {
        for (int i = first_input; i < nmo_engine_block_input_parameter_count(block); i++) {
            nmo_object_id_t source = nmo_engine_block_input_source(block, i);
            if (source != 0) nmo_engine_message_add_parameter(message, source, false);
        }
        nmo_engine_message_release(message);
    }
    return status;
}

nmo_engine_message_t *nmo_engine_block_retain_received_message(const nmo_engine_block_t *block,
    nmo_object_id_t receiver, int position, int32_t type, nmo_object_id_t *sender)
{
    if (block == NULL) return NULL;
    const eng_received_t *entry = eng_last_frame_message(block->engine, receiver, position);
    if (entry == NULL || entry->type != type) return NULL;
    nmo_engine_message_t *message = eng_message_at(&block->engine->messages, entry->message);
    nmo_engine_message_retain(message);
    if (sender != NULL) *sender = nmo_world_has(block->engine->world, entry->sender) ? entry->sender : 0;
    return message;
}

void nmo_engine_block_copy_message_parameter(nmo_engine_block_t *block, int output,
    nmo_engine_message_t *message, size_t position)
{
    if (block == NULL || message == NULL || !message->references || message->engine != block->engine) return;
    eng_param_t *destination = block_output(block, output);
    nmo_object_id_t id = nmo_engine_message_parameter(message, position);
    eng_param_copy(block->engine, destination, eng_live_value_parameter(block->engine, id), true);
}

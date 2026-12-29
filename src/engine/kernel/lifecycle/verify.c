/* Same-platform comparison stream. Serialize logical values in slot order,
 * never allocation capacities, padding, host pointers or derived VM state. */
#include "../../engine_internal.h"
#include "engine/nmo_engine_diagnostics.h"

#include <stdlib.h>
#include <string.h>

bool nmo_engine_vm_frame(const nmo_engine_t *e, nmo_engine_vm_frame_t *out)
{
    if (!e || !out || !e->vm_host) return false;
    const eng_vm_host_t *h = e->vm_host;
    *out = (nmo_engine_vm_frame_t){
        h->verification_size ? h->verification : NULL, h->verification_size,
        h->graphs, h->compiled, h->osr_exits, h->inline_calls, h->tails
    };
    return true;
}

static bool subscribed(const eng_vm_host_t *h, const eng_vm_plan_t *plan, uint32_t slot)
{
    if (slot >= h->watched_count) return false;
    for (const eng_vm_reader_t *r = h->watched[slot]; r; r = r->next)
        if (r->dirty == &plan->sleep.dirty && r->slot == slot) return true;
    return false;
}

bool nmo_engine_vm_key_info(nmo_engine_t *e, nmo_object_id_t id, nmo_engine_vm_key_info_t *out)
{
    if (!e || !out || !(e->options.exec_flags & NMO_ENGINE_EXEC_VERIFY_VM) || !e->vm_host) return false;
    const eng_vm_host_t *h = e->vm_host;
    int32_t node = eng_map_get(&e->node_map, id);
    if ((size_t)node >= e->nodes.count || (size_t)node >= h->slot_count) return false;
    const eng_vm_slot_t *slot = &h->vm_cache[node];
    if (!slot->bound || slot->parent >= h->slot_count) return false;
    const eng_vm_plan_t *plan = h->vm_cache[slot->parent].plan;
    if (!plan || slot->ordinal >= plan->proto.child_count) return false;
    const nmo_vm_proto_t *p = &plan->proto;
    const eng_vm_child_t *c = &p->children[slot->ordinal];
    const eng_node_t *n = &NMO_ARRAY_DATA(eng_node_t, &e->nodes)[node];
    if (c->node.idx != (uint32_t)node || n->parent != (int32_t)slot->parent ||
        n->intrinsic != NMO_ENGINE_INTRINSIC_KEY_EVENT || n->input_count != 2 || n->output_count != 2 ||
        n->pin_count != 1 || n->pout_count != 1 || c->pc >= p->exit_pc || !c->inlined) return false;
    const eng_param_t *src = eng_param_real_source(e, eng_node_param(e, n->first_pin, n->pin_count, 0));
    const eng_param_t *dst = eng_node_param(e, n->first_pout, n->pout_count, 0);
    if (!src || !dst || !src->slot_plus_one || !dst->slot_plus_one) return false;
    uint32_t a = src->slot_plus_one - 1, b = dst->slot_plus_one - 1;
    *out = (nmo_engine_vm_key_info_t){
        .enter = p->code[0], .dispatch = p->code[1], .instruction = p->code[c->pc],
        .route = p->code[c->pc + 1], .exit = p->code[p->exit_pc],
        .ordinal = slot->ordinal, .pc = c->pc, .exit_pc = p->exit_pc,
        .next_pc = slot->ordinal + 1u < p->child_count ? c[1].pc : p->exit_pc,
        .source = a, .state = b, .source_width = src->value.size, .state_width = dst->value.size,
        .first = c->poll.first, .mask = c->poll.mask,
        .readers = subscribed(h, plan, a) | (subscribed(h, plan, b) << 1),
        .active = plan->active, .ready = plan->sleep.ready, .keyboard = h->keyboard_epoch,
        .armed_keyboard = plan->sleep.keyboard, .dirty = plan->sleep.dirty, .watches_keys = plan->sleep.keys,
        .program_epoch = p->key.vm_epoch, .live_epoch = h->vm_epoch,
        .program_visibility = p->key.visibility_version, .live_visibility = e->world->visibility_version,
        .program_types = p->key.type_registry_version, .live_types = e->types->registry_version,
        .program_ops = p->key.op_registry_version,
        .live_ops = e->operations_registry ? e->operations_registry->registry_version : 0
    };
    for (unsigned i = 0; i < 4; ++i) {
        uint32_t io = (uint32_t)*eng_index(e, (i < 2 ? n->first_input : n->first_output) + i % 2);
        if (io >= e->ios.count) return false;
        out->io[i] = io;
        if (io < h->io_count && h->io_watch[io].wake == slot->parent + 1u) out->wake |= 1u << i;
    }
    out->controls = eng_bitmap_word(&e->hot.io_active_bits, out->io[0]);
    return true;
}

static bool append(nmo_engine_t *e, size_t *pos, const void *data, size_t size)
{
    if (!size) return true;
    eng_vm_host_t *h = e->vm_host;
    if (!data || size > SIZE_MAX - *pos) return false;
    if (size + *pos > h->verification_capacity &&
        !nmo_reserve_items(e->host_allocator, &h->verification, *pos, &h->verification_capacity,
                           *pos + size, 1)) return false;
    memcpy((uint8_t *)h->verification + *pos, data, size);
    *pos += size;
    return true;
}

static bool append_bits(nmo_engine_t *e, size_t *pos, const eng_paged_table_t *table, size_t count)
{
    for (size_t i = 0; i < count; i += 64) {
        uint64_t word = *(const uint64_t *)eng_paged_ro(table, (uint32_t)(i >> 6));
        if (count - i < 64) word &= (UINT64_C(1) << (count - i)) - 1;
        if (!append(e, pos, &word, sizeof(word))) return false;
    }
    return true;
}

static int attribute_order(const void *left, const void *right)
{
    const eng_attribute_t *a = *(const eng_attribute_t *const *)left;
    const eng_attribute_t *b = *(const eng_attribute_t *const *)right;
    if (a->object != b->object) return a->object < b->object ? -1 : 1;
    return (a->type > b->type) - (a->type < b->type);
}

/* Attribute insertion order is independent of parameter slot order. Saved
 * parameters already appear in the slot stream, owned values do not. */
static bool append_attributes(nmo_engine_t *e, size_t *pos)
{
    eng_attr_iter_t it = eng_attr_iter_init(e);
    size_t count = 0;
    for (uint32_t i = 0; i < it.holder_count; ++i) count += it.holders[i].items.count;
    if (!append(e, pos, &count, sizeof(count))) return false;
    if (!count) return true;
    const eng_attribute_t **attrs = nmo_alloc_zeroed_array(e->host_allocator, count,
                                                           sizeof(*attrs), _Alignof(const eng_attribute_t *));
    if (!attrs) return false;
    for (size_t i = 0; i < count; ++i) attrs[i] = eng_attr_iter_next_all(&it);
    qsort(attrs, count, sizeof(*attrs), attribute_order);
    bool ok = true;
    for (size_t i = 0; i < count && ok; ++i) {
        const eng_attribute_t *a = attrs[i];
        ok = append(e, pos, &a->object, sizeof(a->object)) &&
             append(e, pos, &a->type, sizeof(a->type)) &&
             append(e, pos, &a->parameter, sizeof(a->parameter)) &&
             append(e, pos, &a->has_value, sizeof(a->has_value)) &&
             append(e, pos, &a->field_count, sizeof(a->field_count)) &&
             append(e, pos, a->fields, a->field_count * sizeof(*a->fields));
        if (ok && a->has_value && !a->parameter) {
            eng_value_t v = eng_param_view(e, &a->value);
            ok = append(e, pos, &a->value.type, sizeof(a->value.type)) &&
                 append(e, pos, &v.size, sizeof(v.size)) && append(e, pos, v.data, v.size);
        }
    }
    nmo_free(e->host_allocator, attrs);
    return ok;
}

nmo_status_t eng_vm_capture(nmo_engine_t *e)
{
    size_t pos = 0;
#define PUT_DATA(p, n) do { if (!append(e, &pos, (p), (n))) return NMO_ERR_NOMEM; } while (0)
#define PUT(x) PUT_DATA(&(x), sizeof(x))
    PUT(e->frame);
    PUT(e->time);
    PUT(e->delta);
    PUT(e->raw_delta);
    PUT(e->random_state);
    PUT(e->current_scene);
    PUT(e->nodes.count);
    PUT(e->ios.count);
    PUT(e->links.count);
    PUT(e->params.count);
    PUT(e->entity_slots.count);
    if (!append_bits(e, &pos, &e->hot.node_active_bits, e->nodes.count) ||
        !append_bits(e, &pos, &e->hot.node_wait_msg_bits, e->nodes.count) ||
        !append_bits(e, &pos, &e->hot.node_in_stack_bits, e->nodes.count) ||
        !append_bits(e, &pos, &e->hot.node_exec_last_bits, e->nodes.count) ||
        !append_bits(e, &pos, &e->hot.io_active_bits, e->ios.count)) return NMO_ERR_NOMEM;
    for (uint32_t i = 0; i < e->nodes.count; ++i) {
        const eng_node_t *n = &NMO_ARRAY_DATA(eng_node_t, &e->nodes)[i];
        PUT(n->id);
        PUT(n->flags);
        PUT(n->scene_active);
        PUT(n->reset_generation);
        PUT_DATA(eng_paged_ro(&e->hot.node_executions_hot, i), sizeof(uint64_t));
        PUT(n->delayed_count);
        if (n->delayed_count) PUT_DATA(eng_index(e, n->first_delayed), n->delayed_count * sizeof(int32_t));
        PUT(n->stack_count);
        if (n->stack_count) PUT_DATA(eng_index(e, n->first_stack), n->stack_count * sizeof(int32_t));
    }
    PUT(e->listed.count);
    for (size_t i = 0; i < e->listed.count; ++i) PUT(NMO_ARRAY_DATA(eng_listed_t, &e->listed)[i].id);
    PUT(e->activity_capacity);
    PUT(e->pending_objects.count);
    PUT_DATA(e->pending_objects.data, e->pending_objects.count * sizeof(nmo_object_id_t));
    for (uint32_t i = 0; i < e->links.count; ++i) {
        const eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &e->links)[i];
        int32_t delay = eng_link_delay(e, i);
        PUT(link->id);
        PUT(delay);
        PUT(link->in_delayed_list);
        PUT(link->delayed_graph);
    }
    for (size_t i = 0; i < e->params.count; ++i) {
        const eng_param_t *p = &NMO_ARRAY_DATA(eng_param_t, &e->params)[i];
        eng_value_t v = eng_param_view(e, p);
        PUT(p->id);
        PUT(p->type);
        PUT(p->source);
        PUT(v.size);
        PUT_DATA(v.data, v.size);
    }
    if (!append_attributes(e, &pos)) return NMO_ERR_NOMEM;
    for (size_t i = 0; i < eng_entity_count(e); ++i) {
        const eng_entity_t *entity = eng_entity_at(e, i);
        bool live = entity && !entity->destroyed;
        PUT(live);
        if (!live) continue;
        PUT(entity->id);
        PUT(entity->parent);
        PUT(entity->scene_active);
        PUT(entity->world);
        PUT(entity->local);
        const eng_entity_render_t *render = eng_entity_render_at(e, (int32_t)i);
        bool tracked = render && render->has_last_frame;
        PUT(tracked);
        if (tracked) PUT(render->last_frame);
    }
#undef PUT
#undef PUT_DATA
    e->vm_host->verification_size = pos;
    return NMO_OK;
}

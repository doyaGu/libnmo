/* The object kinds the modules add (kernel/object/object_kind.h) and the saved
   object state parts they make. */
#include "../../engine_internal.h"
#include "type/nmo_type_query.h"

nmo_object_id_t eng_state_source_ref(const eng_state_source_t *source, const nmo_ref_t *ref)
{
    return source->own_ids ? eng_module_file_object(source->module, ref->raw_id)
                           : eng_module_id(source->module, nmo_ref_runtime_id(ref));
}

const void *eng_state_source_ancestor(nmo_engine_t *engine, const eng_state_source_t *source,
                                      nmo_guid_t guid)
{
    return nmo_type_query_object_get_ancestor_state_by_guid(engine->types, source->decoded, guid);
}

#define ENG_KIND_MASK_CACHED 0x80000000u
#define ENG_KIND_INLINE_COUNT 64u

nmo_status_t eng_add_object_kind(nmo_engine_t *engine, const eng_object_kind_t *kind)
{
    if (engine == NULL || kind == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if ((kind->capture != NULL || kind->read != NULL) && kind->saved_size == 0) return NMO_ERR_INVALID_ARGUMENT;
    if (engine->started) return NMO_ERR_INVALID_STATE;
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        if (engine->object_kinds.data[i] == kind) return NMO_OK;
    }
    if (engine->object_kinds.count >= ENG_OBJECT_KIND_MAX) return NMO_ERR_LIMIT_EXCEEDED;
    const eng_object_kind_t **slot = NULL;
    if (!ENG_RUNTIME_PUSH(engine, engine->object_kinds, slot)) return NMO_ERR_NOMEM;
    *slot = kind;
    /* The classes' kinds change */
    memset(engine->object_kind_inline, 0, sizeof(engine->object_kind_inline));
    eng_map_release(&engine->object_kind_masks);
    engine->object_kind_masks.allocator = engine->world_allocator;
    return NMO_OK;
}

/* The kinds of a class, one bit per kind in the order they were added; kept per class, since
   the behavior manager asks for every object it processes each frame */
static uint32_t class_kinds(nmo_engine_t *engine, nmo_class_id_t class_id)
{
    if (class_id == 0) return 0;
    if ((uint32_t)class_id < ENG_KIND_INLINE_COUNT) {
        uint32_t entry = engine->object_kind_inline[class_id];
        if ((entry & ENG_KIND_MASK_CACHED) != 0) return entry & ~ENG_KIND_MASK_CACHED;
    } else {
        int32_t cached = eng_map_get(&engine->object_kind_masks, class_id);
        if (cached >= 0) return (uint32_t)cached;
    }
    uint32_t mask = 0;
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        if (eng_is_child_class(engine, class_id, engine->object_kinds.data[i]->class_id)) mask |= 1u << i;
    }
    if ((uint32_t)class_id < ENG_KIND_INLINE_COUNT) {
        engine->object_kind_inline[class_id] = mask | ENG_KIND_MASK_CACHED;
    } else {
        (void)eng_map_put(&engine->object_kind_masks, class_id, (int32_t)mask); /* uncached when out of memory */
    }
    return mask;
}

static bool kind_applies(nmo_engine_t *engine, const eng_object_kind_t *kind, nmo_class_id_t class_id)
{
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        if (engine->object_kinds.data[i] == kind) return (class_kinds(engine, class_id) & (1u << i)) != 0;
    }
    return false;
}

typedef nmo_status_t (*fill_part_fn)(nmo_engine_t *engine, const eng_object_kind_t *kind,
                                     const void *from, void *saved);

/* Whether the kind takes part in a capture (or a read): it has that hook */
static bool kind_fills(const eng_object_kind_t *kind, bool reading)
{
    return reading ? kind->read != NULL : kind->capture != NULL;
}

static nmo_status_t make_parts(nmo_engine_t *engine, nmo_class_id_t class_id, fill_part_fn fill,
                               bool reading, const void *from, eng_saved_parts_t *out)
{
    *out = (eng_saved_parts_t){0};
    uint32_t room = 0;
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind = engine->object_kinds.data[i];
        if (kind_fills(kind, reading) && kind_applies(engine, kind, class_id)) room++;
    }
    if (room == 0) return NMO_OK;
    out->data = eng_storage_calloc(engine->world_allocator, room, sizeof(*out->data));
    if (out->data == NULL) return NMO_ERR_NOMEM;
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind = engine->object_kinds.data[i];
        if (!kind_fills(kind, reading) || !kind_applies(engine, kind, class_id)) continue;
        void *saved = eng_storage_calloc(engine->world_allocator, 1, kind->saved_size);
        if (saved == NULL) return NMO_ERR_NOMEM;
        nmo_status_t status = fill(engine, kind, from, saved);
        if (status == NMO_OK) {
            out->data[out->count++] = (eng_saved_part_t){.kind = kind, .data = saved};
            continue;
        }
        if (kind->release != NULL) kind->release(saved);
        eng_storage_free(engine->world_allocator, saved);
        if (status != NMO_ERR_NOT_FOUND) return status;
    }
    return NMO_OK;
}

static nmo_status_t capture_part(nmo_engine_t *engine, const eng_object_kind_t *kind,
                                 const void *from, void *saved)
{
    return kind->capture(engine, *(const nmo_object_id_t *)from, saved);
}

static nmo_status_t read_part(nmo_engine_t *engine, const eng_object_kind_t *kind,
                              const void *from, void *saved)
{
    return kind->read(engine, from, saved);
}

nmo_status_t eng_object_kinds_capture(nmo_engine_t *engine, nmo_object_id_t id,
                                      nmo_class_id_t class_id, eng_saved_parts_t *out)
{
    return make_parts(engine, class_id, capture_part, false, &id, out);
}

nmo_status_t eng_object_kinds_read(nmo_engine_t *engine, const eng_state_source_t *source,
                                   eng_saved_parts_t *out)
{
    return make_parts(engine, source->decoded->class_id, read_part, true, source, out);
}

void eng_saved_parts_apply(nmo_engine_t *engine, nmo_object_id_t id, const eng_saved_parts_t *parts)
{
    for (uint32_t i = 0; i < parts->count; i++) {
        const eng_saved_part_t *part = &parts->data[i];
        if (part->kind->apply != NULL) part->kind->apply(engine, id, part->data);
    }
}

void eng_saved_parts_release(nmo_allocator_t *storage, eng_saved_parts_t *parts)
{
    for (uint32_t i = 0; i < parts->count; i++) {
        eng_saved_part_t *part = &parts->data[i];
        if (part->kind->release != NULL) part->kind->release(part->data);
        eng_storage_free(storage, part->data);
    }
    eng_storage_free(storage, parts->data);
    *parts = (eng_saved_parts_t){0};
}

void eng_object_kinds_prepare(nmo_engine_t *engine, eng_copy_prepare_t *prepare, nmo_class_id_t class_id,
                              nmo_object_id_t id)
{
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind = engine->object_kinds.data[i];
        if (kind->prepare_dependencies != NULL && kind_applies(engine, kind, class_id)) {
            kind->prepare_dependencies(engine, prepare, id, class_id);
        }
    }
}

nmo_status_t eng_object_kinds_copy(nmo_engine_t *engine, nmo_class_id_t class_id, nmo_object_id_t original,
                                   nmo_object_id_t copy, const eng_copy_t *set)
{
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind = engine->object_kinds.data[i];
        if (kind->copy == NULL || !kind_applies(engine, kind, class_id)) continue;
        nmo_status_t status = kind->copy(engine, original, copy, set);
        if (status != NMO_OK) return status;
    }
    return NMO_OK;
}

void eng_object_kinds_remap(nmo_engine_t *engine, nmo_class_id_t class_id, nmo_object_id_t original,
                            nmo_object_id_t copy, const eng_copy_t *set)
{
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind = engine->object_kinds.data[i];
        if (kind->remap_dependencies != NULL && kind_applies(engine, kind, class_id)) {
            kind->remap_dependencies(engine, original, copy, set);
        }
    }
}

void eng_object_kinds_pre_delete(nmo_engine_t *engine, nmo_class_id_t class_id, nmo_object_id_t id)
{
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind = engine->object_kinds.data[i];
        if (kind->pre_delete != NULL && kind_applies(engine, kind, class_id)) kind->pre_delete(engine, id);
    }
}

bool eng_object_kinds_prepare_create(nmo_engine_t *engine, nmo_class_id_t class_id)
{
    uint32_t mask = class_kinds(engine, class_id);
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind = engine->object_kinds.data[i];
        if ((mask & (1u << i)) && kind->prepare_create != NULL && !kind->prepare_create(engine)) return false;
    }
    return true;
}

void eng_object_kinds_created(nmo_engine_t *engine, nmo_class_id_t class_id, nmo_object_id_t id)
{
    uint32_t mask = class_kinds(engine, class_id);
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind = engine->object_kinds.data[i];
        if ((mask & (1u << i)) && kind->created != NULL) kind->created(engine, id);
    }
}

bool eng_object_kinds_automatic(nmo_engine_t *engine, nmo_object_id_t id)
{
    uint32_t mask = class_kinds(engine, eng_object_class(engine, id));
    for (size_t i = 0; mask != 0 && i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind = engine->object_kinds.data[i];
        if ((mask & (1u << i)) && kind->automatic != NULL && kind->automatic(engine, id)) return true;
    }
    return false;
}

nmo_status_t eng_object_kinds_process(nmo_engine_t *engine, nmo_object_id_t id, float delta)
{
    uint32_t mask = class_kinds(engine, eng_object_class(engine, id));
    for (size_t i = 0; mask != 0 && i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind = engine->object_kinds.data[i];
        if ((mask & (1u << i)) && kind->automatic != NULL && kind->process != NULL && kind->automatic(engine, id)) {
            nmo_status_t status = kind->process(engine, id, delta);
            if (status != NMO_OK) return status;
        }
    }
    return NMO_OK;
}

bool eng_object_kinds_local_box(nmo_engine_t *engine, nmo_object_id_t id, nmo_vector_t *min, nmo_vector_t *max)
{
    uint32_t mask = class_kinds(engine, eng_object_class(engine, id));
    for (size_t i = 0; mask != 0 && i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind = engine->object_kinds.data[i];
        if ((mask & (1u << i)) && kind->local_box != NULL && kind->local_box(engine, id, min, max)) return true;
    }
    return false;
}

void eng_free_object_kinds(nmo_engine_t *engine)
{
    memset(engine->object_kind_inline, 0, sizeof(engine->object_kind_inline));
    eng_map_release(&engine->object_kind_masks);
    eng_storage_free(engine->world_allocator, engine->object_kinds.data);
    engine->object_kinds.data = NULL;
    engine->object_kinds.count = 0;
}

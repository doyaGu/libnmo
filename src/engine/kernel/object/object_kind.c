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

#define ENG_KIND_CACHE_CLASS_LIMIT 4096u

static void invalidate_kind_cache(nmo_engine_t *engine)
{
    eng_storage_free(engine->world_allocator, engine->object_kind_bits);
    eng_storage_free(engine->world_allocator, engine->object_kind_cached);
    engine->object_kind_bits = NULL;
    engine->object_kind_cached = NULL;
    engine->object_kind_words = 0u;
    engine->object_kind_class_cap = 0u;
}

static bool ensure_kind_cache(nmo_engine_t *engine, uint32_t need_words, uint32_t class_id)
{
    if (need_words == 0u || class_id >= ENG_KIND_CACHE_CLASS_LIMIT) return false;
    if (need_words > engine->object_kind_words) {
        invalidate_kind_cache(engine);
    }
    if (class_id >= engine->object_kind_class_cap) {
        uint32_t old_cap = engine->object_kind_class_cap;
        uint32_t new_cap = old_cap != 0u ? old_cap : 128u;
        while (new_cap <= class_id) new_cap *= 2u;
        if (new_cap > ENG_KIND_CACHE_CLASS_LIMIT) new_cap = ENG_KIND_CACHE_CLASS_LIMIT;
        uint64_t *new_bits = eng_storage_calloc(
            engine->world_allocator, (size_t)new_cap * need_words, sizeof(uint64_t));
        uint8_t *new_cached = eng_storage_calloc(engine->world_allocator, new_cap, sizeof(uint8_t));
        if (new_bits == NULL || new_cached == NULL) {
            eng_storage_free(engine->world_allocator, new_bits);
            eng_storage_free(engine->world_allocator, new_cached);
            return false;
        }
        if (old_cap != 0u && engine->object_kind_bits != NULL && engine->object_kind_cached != NULL) {
            memcpy(new_bits, engine->object_kind_bits,
                   (size_t)old_cap * need_words * sizeof(uint64_t));
            memcpy(new_cached, engine->object_kind_cached, old_cap * sizeof(uint8_t));
        }
        eng_storage_free(engine->world_allocator, engine->object_kind_bits);
        eng_storage_free(engine->world_allocator, engine->object_kind_cached);
        engine->object_kind_bits = new_bits;
        engine->object_kind_cached = new_cached;
        engine->object_kind_words = need_words;
        engine->object_kind_class_cap = new_cap;
    }
    return true;
}

nmo_status_t eng_add_object_kind(nmo_engine_t *engine, const eng_object_kind_t *kind)
{
    if (engine == NULL || kind == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if ((kind->capture != NULL || kind->read != NULL) && kind->saved_size == 0) return NMO_ERR_INVALID_ARGUMENT;
    if (engine->started) return NMO_ERR_INVALID_STATE;
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        if (NMO_ARRAY_DATA(const eng_object_kind_t *, &engine->object_kinds)[i] == kind) return NMO_OK;
    }
    const eng_object_kind_t **slot = NULL;
    if (!NMO_ARRAY_PUSH(&engine->object_kinds, engine->world_allocator, slot)) return NMO_ERR_NOMEM;
    *slot = kind;
    size_t idx = engine->object_kinds.count - 1u;
    if (kind->local_box != NULL) {
        engine->object_kind_has_local_box = true;
        for (uint32_t c = 1u; c < 64u; c++) {
            if (eng_is_child_class(engine, (nmo_class_id_t)c, kind->class_id)) {
                engine->object_kind_local_box_classes |= (1ull << c);
            }
        }
    }
    if (idx < 64u) {
        uint64_t bit = 1ull << idx;
        if (kind->local_box != NULL) engine->object_kind_local_box_mask |= bit;
        if (kind->automatic != NULL) {
            engine->object_kind_automatic_mask |= bit;
            if (kind->process != NULL) engine->object_kind_process_mask |= bit;
        }
        if (kind->created != NULL) engine->object_kind_created_mask |= bit;
        if (kind->prepare_create != NULL) engine->object_kind_prepare_create_mask |= bit;
    }
    /* Invalidate and pre-size per-class cache so steady execution avoids lazy cache growth. */
    if (engine->object_kind_cached != NULL) {
        memset(engine->object_kind_cached, 0, engine->object_kind_class_cap);
    }
    uint32_t need_words = (uint32_t)((engine->object_kinds.count + 63u) / 64u);
    uint32_t warm_cid = kind->class_id < ENG_KIND_CACHE_CLASS_LIMIT ? (uint32_t)kind->class_id : 127u;
    (void)ensure_kind_cache(engine, need_words, warm_cid);
    return NMO_OK;
}

static inline uint32_t kind_lowest_bit(uint64_t word)
{
#if defined(__GNUC__) || defined(__clang__)
    return (uint32_t)__builtin_ctzll(word);
#else
    uint32_t i = 0u;
    while ((word & 1ull) == 0ull) {
        i++;
        word >>= 1;
    }
    return i;
#endif
}

/* Cached bitset of object kinds applying to `class_id`, or NULL (fallback to direct predicate scan
   when class_id >= ENG_KIND_CACHE_CLASS_LIMIT or out of memory). */
static const uint64_t *class_kinds(nmo_engine_t *engine, nmo_class_id_t class_id, uint32_t *out_words)
{
    if (class_id != 0u &&
        class_id < engine->object_kind_class_cap &&
        engine->object_kind_cached != NULL &&
        engine->object_kind_cached[class_id] != 0u) {
        *out_words = engine->object_kind_words;
        return engine->object_kind_bits + (size_t)class_id * engine->object_kind_words;
    }
    *out_words = 0u;
    if (class_id == 0 || engine->object_kinds.count == 0) return NULL;
    uint32_t need_words = (uint32_t)((engine->object_kinds.count + 63u) / 64u);
    if (!ensure_kind_cache(engine, need_words, (uint32_t)class_id)) return NULL;
    uint64_t *row = engine->object_kind_bits + (size_t)class_id * engine->object_kind_words;
    if (engine->object_kind_cached[class_id] == 0u) {
        memset(row, 0, (size_t)engine->object_kind_words * sizeof(uint64_t));
        for (size_t i = 0; i < engine->object_kinds.count; i++) {
            if (eng_is_child_class(engine, class_id, NMO_ARRAY_DATA(const eng_object_kind_t *, &engine->object_kinds)[i]->class_id)) {
                row[i / 64u] |= 1ull << (i % 64u);
            }
        }
        engine->object_kind_cached[class_id] = 1u;
    }
    *out_words = engine->object_kind_words;
    return row;
}

static bool class_has_kind(nmo_engine_t *engine, nmo_class_id_t class_id, size_t index,
                           const uint64_t *bits, uint32_t words)
{
    if (bits != NULL) {
        uint32_t w = (uint32_t)(index / 64u);
        return w < words && ((bits[w] >> (index % 64u)) & 1ull) != 0ull;
    }
    return class_id != 0 && eng_is_child_class(engine, class_id, NMO_ARRAY_DATA(const eng_object_kind_t *, &engine->object_kinds)[index]->class_id);
}

static bool kind_applies(nmo_engine_t *engine, const eng_object_kind_t *kind, nmo_class_id_t class_id)
{
    uint32_t words = 0u;
    const uint64_t *bits = class_kinds(engine, class_id, &words);
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        if (NMO_ARRAY_DATA(const eng_object_kind_t *, &engine->object_kinds)[i] == kind) {
            return class_has_kind(engine, class_id, i, bits, words);
        }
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
        const eng_object_kind_t *kind = NMO_ARRAY_DATA(const eng_object_kind_t *, &engine->object_kinds)[i];
        if (kind_fills(kind, reading) && kind_applies(engine, kind, class_id)) room++;
    }
    if (room == 0) return NMO_OK;
    out->data = eng_storage_calloc(engine->world_allocator, room, sizeof(*out->data));
    if (out->data == NULL) return NMO_ERR_NOMEM;
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind = NMO_ARRAY_DATA(const eng_object_kind_t *, &engine->object_kinds)[i];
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
        const eng_object_kind_t *kind = NMO_ARRAY_DATA(const eng_object_kind_t *, &engine->object_kinds)[i];
        if (kind->prepare_dependencies != NULL && kind_applies(engine, kind, class_id)) {
            kind->prepare_dependencies(engine, prepare, id, class_id);
        }
    }
}

nmo_status_t eng_object_kinds_copy(nmo_engine_t *engine, nmo_class_id_t class_id, nmo_object_id_t original,
                                   nmo_object_id_t copy, const eng_copy_t *set)
{
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind = NMO_ARRAY_DATA(const eng_object_kind_t *, &engine->object_kinds)[i];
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
        const eng_object_kind_t *kind = NMO_ARRAY_DATA(const eng_object_kind_t *, &engine->object_kinds)[i];
        if (kind->remap_dependencies != NULL && kind_applies(engine, kind, class_id)) {
            kind->remap_dependencies(engine, original, copy, set);
        }
    }
}

void eng_object_kinds_pre_delete(nmo_engine_t *engine, nmo_class_id_t class_id, nmo_object_id_t id)
{
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind = NMO_ARRAY_DATA(const eng_object_kind_t *, &engine->object_kinds)[i];
        if (kind->pre_delete != NULL && kind_applies(engine, kind, class_id)) kind->pre_delete(engine, id);
    }
}

bool eng_object_kinds_prepare_create(nmo_engine_t *engine, nmo_class_id_t class_id)
{
    uint32_t words = 0u;
    const uint64_t *bits = class_kinds(engine, class_id, &words);
    const eng_object_kind_t *const *kinds =
        NMO_ARRAY_DATA(const eng_object_kind_t *, &engine->object_kinds);
    if (bits != NULL && engine->object_kinds.count <= 64u) {
        uint64_t active = bits[0] & engine->object_kind_prepare_create_mask;
        while (active != 0ull) {
            uint32_t bit = kind_lowest_bit(active);
            active &= active - 1ull;
            if (!kinds[bit]->prepare_create(engine)) return false;
        }
        return true;
    }
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind = kinds[i];
        if (class_has_kind(engine, class_id, i, bits, words) && kind->prepare_create != NULL &&
            !kind->prepare_create(engine)) {
            return false;
        }
    }
    return true;
}

void eng_object_kinds_created(nmo_engine_t *engine, nmo_class_id_t class_id, nmo_object_id_t id)
{
    uint32_t words = 0u;
    const uint64_t *bits = class_kinds(engine, class_id, &words);
    const eng_object_kind_t *const *kinds =
        NMO_ARRAY_DATA(const eng_object_kind_t *, &engine->object_kinds);
    if (bits != NULL && engine->object_kinds.count <= 64u) {
        uint64_t active = bits[0] & engine->object_kind_created_mask;
        while (active != 0ull) {
            uint32_t bit = kind_lowest_bit(active);
            active &= active - 1ull;
            kinds[bit]->created(engine, id);
        }
        return;
    }
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind = kinds[i];
        if (class_has_kind(engine, class_id, i, bits, words) && kind->created != NULL) {
            kind->created(engine, id);
        }
    }
}

bool eng_object_kinds_automatic(nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_class_id_t class_id = eng_object_class(engine, id);
    uint32_t words = 0u;
    const uint64_t *bits = class_kinds(engine, class_id, &words);
    const eng_object_kind_t *const *kinds =
        NMO_ARRAY_DATA(const eng_object_kind_t *, &engine->object_kinds);
    if (bits != NULL && engine->object_kinds.count <= 64u) {
        uint64_t active = bits[0] & engine->object_kind_automatic_mask;
        while (active != 0ull) {
            uint32_t bit = kind_lowest_bit(active);
            active &= active - 1ull;
            if (kinds[bit]->automatic(engine, id)) return true;
        }
        return false;
    }
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind = kinds[i];
        if (class_has_kind(engine, class_id, i, bits, words) && kind->automatic != NULL &&
            kind->automatic(engine, id)) {
            return true;
        }
    }
    return false;
}

nmo_status_t eng_object_kinds_process(nmo_engine_t *engine, nmo_object_id_t id, float delta)
{
    nmo_class_id_t class_id = eng_object_class(engine, id);
    uint32_t words = 0u;
    const uint64_t *bits = class_kinds(engine, class_id, &words);
    const eng_object_kind_t *const *kinds =
        NMO_ARRAY_DATA(const eng_object_kind_t *, &engine->object_kinds);
    if (bits != NULL && engine->object_kinds.count <= 64u) {
        uint64_t active = bits[0] & engine->object_kind_process_mask;
        while (active != 0ull) {
            uint32_t bit = kind_lowest_bit(active);
            active &= active - 1ull;
            const eng_object_kind_t *kind = kinds[bit];
            if (kind->automatic(engine, id)) {
                nmo_status_t status = kind->process(engine, id, delta);
                if (status != NMO_OK) return status;
            }
        }
        return NMO_OK;
    }
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind = kinds[i];
        if (class_has_kind(engine, class_id, i, bits, words) && kind->automatic != NULL &&
            kind->process != NULL && kind->automatic(engine, id)) {
            nmo_status_t status = kind->process(engine, id, delta);
            if (status != NMO_OK) return status;
        }
    }
    return NMO_OK;
}

bool eng_object_kinds_local_box(nmo_engine_t *engine, nmo_object_id_t id, nmo_vector_t *min, nmo_vector_t *max)
{
    nmo_class_id_t class_id = eng_object_class(engine, id);
    uint32_t words = 0u;
    const uint64_t *bits = class_kinds(engine, class_id, &words);
    const eng_object_kind_t *const *kinds =
        NMO_ARRAY_DATA(const eng_object_kind_t *, &engine->object_kinds);
    if (bits != NULL && engine->object_kinds.count <= 64u) {
        uint64_t active = bits[0] & engine->object_kind_local_box_mask;
        while (active != 0ull) {
            uint32_t bit = kind_lowest_bit(active);
            active &= active - 1ull;
            if (kinds[bit]->local_box(engine, id, min, max)) return true;
        }
        return false;
    }
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind = kinds[i];
        if (class_has_kind(engine, class_id, i, bits, words) && kind->local_box != NULL &&
            kind->local_box(engine, id, min, max)) {
            return true;
        }
    }
    return false;
}

static const uint64_t *read_only_class_kinds(
    const nmo_engine_t *engine,
    nmo_class_id_t class_id,
    uint32_t *out_words)
{
    *out_words = 0u;
    if (class_id < engine->object_kind_class_cap &&
        engine->object_kind_cached != NULL &&
        engine->object_kind_cached[class_id] != 0u &&
        engine->object_kind_bits != NULL &&
        engine->object_kind_words > 0u) {
        *out_words = engine->object_kind_words;
        return engine->object_kind_bits + (size_t)class_id * engine->object_kind_words;
    }
    return NULL;
}

static bool read_only_kind_matches(
    const nmo_engine_t *engine,
    nmo_class_id_t class_id,
    const eng_object_kind_t *kind,
    size_t index,
    const uint64_t *bits,
    uint32_t words)
{
    if (bits != NULL) {
        uint32_t w = (uint32_t)(index / 64u);
        return w < words && ((bits[w] >> (index % 64u)) & 1ull) != 0ull;
    }
    return class_id == kind->class_id ||
           nmo_type_registry_is_class_derived_from(engine->types, class_id, kind->class_id);
}

nmo_status_t eng_object_kinds_export(const nmo_engine_t *engine, nmo_object_id_t id,
                                     nmo_class_id_t class_id, void *exported_state,
                                     const eng_export_context_t *ctx)
{
    if (engine == NULL || class_id == 0u || exported_state == NULL || ctx == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    uint32_t words = 0u;
    const uint64_t *bits = read_only_class_kinds(engine, class_id, &words);
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind =
            NMO_ARRAY_DATA(const eng_object_kind_t *, &engine->object_kinds)[i];
        if (kind->export_state == NULL ||
            !read_only_kind_matches(engine, class_id, kind, i, bits, words)) {
            continue;
        }
        nmo_status_t status = kind->export_state(engine, id, class_id, exported_state, ctx);
        if (status != NMO_OK) {
            return status;
        }
    }
    return NMO_OK;
}

void eng_object_kinds_export_dependencies(const nmo_engine_t *engine, nmo_object_id_t id,
                                          nmo_class_id_t class_id,
                                          const eng_export_dep_collector_t *deps)
{
    if (engine == NULL || class_id == 0u || deps == NULL) {
        return;
    }
    uint32_t words = 0u;
    const uint64_t *bits = read_only_class_kinds(engine, class_id, &words);
    for (size_t i = 0; i < engine->object_kinds.count; i++) {
        const eng_object_kind_t *kind =
            NMO_ARRAY_DATA(const eng_object_kind_t *, &engine->object_kinds)[i];
        if (kind->export_dependencies != NULL &&
            read_only_kind_matches(engine, class_id, kind, i, bits, words)) {
            kind->export_dependencies(engine, id, class_id, deps);
        }
    }
}

nmo_status_t eng_saved_parts_export_ic(const nmo_engine_t *engine, nmo_object_id_t id,
                                       nmo_class_id_t class_id, const eng_saved_parts_t *parts,
                                       void *dst_state, uint32_t *io_save_flags,
                                       const eng_export_context_t *ctx)
{
    if (engine == NULL || parts == NULL || dst_state == NULL ||
        io_save_flags == NULL || ctx == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    for (uint32_t i = 0u; i < parts->count; ++i) {
        const eng_saved_part_t *part = &parts->data[i];
        if (part->kind == NULL || part->kind->export_ic == NULL || part->data == NULL) {
            continue;
        }
        nmo_status_t st = part->kind->export_ic(
            engine, id, class_id, part->data, dst_state, io_save_flags, ctx);
        if (st != NMO_OK) {
            return st;
        }
    }
    return NMO_OK;
}

nmo_status_t eng_export_map_ref_array(const nmo_object_id_t *ids, size_t count,
                                      nmo_array_t *dst_refs,
                                      const eng_export_context_t *ctx)
{
    if (dst_refs == NULL || ctx == NULL || ctx->map_id == NULL ||
        (count > 0u && ids == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    size_t kept = 0u;
    for (size_t i = 0u; i < count; ++i) {
        if (ids[i] != 0u && ctx->map_id(ctx->user, ids[i]) != 0u) {
            kept++;
        }
    }

    nmo_status_t st = nmo_array_resize(dst_refs, kept);
    if (st != NMO_OK) {
        return st;
    }

    nmo_ref_t *out_refs = NMO_ARRAY_DATA(nmo_ref_t, dst_refs);
    size_t write_idx = 0u;
    for (size_t i = 0u; i < count; ++i) {
        nmo_object_id_t mapped = ids[i] != 0u ? ctx->map_id(ctx->user, ids[i]) : 0u;
        if (mapped != 0u) {
            out_refs[write_idx++] = nmo_ref_from_id(mapped);
        }
    }
    return NMO_OK;
}

void eng_free_object_kinds(nmo_engine_t *engine)
{
    invalidate_kind_cache(engine);
    nmo_array_dispose(&engine->object_kinds);
    engine->object_kinds.data = NULL;
    engine->object_kinds.count = 0;
}

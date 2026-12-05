// chunk_residue.c - Keep the content of a chunk that a schema does not model

#include "format/nmo_chunk_residue.h"
#include "core/nmo_utils.h"
#include "format/nmo_chunk_api.h"
#include "chunk_serialization_internal.h"

#include <stdlib.h>
#include <string.h>

#define ID_SEQUENCE_MARKER 0xFFFFFFFFu

/* ---------------------------------------------------------------------------
 * Access helpers
 * --------------------------------------------------------------------------- */

static const uint32_t *chunk_words(const nmo_chunk_t *chunk)
{
    return chunk->data.count > 0 ? NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data) : NULL;
}

static const uint32_t *array_words(const nmo_chunk_array_t *array)
{
    return array->count > 0 ? NMO_ARENA_ARRAY_DATA(uint32_t, array) : NULL;
}

/* ---------------------------------------------------------------------------
 * Digest
 * --------------------------------------------------------------------------- */

/* Mixes one value into the digest. Each step is a bijection of the digest and
 * of the value, so two inputs that differ in one value at the same place never
 * end with the same digest: a state that changed is never taken for one that
 * did not because of a single changed dword. */
static inline uint64_t digest_mix(uint64_t hash, uint64_t value)
{
    hash ^= value;
    hash *= 0x9E3779B97F4A7C15ull;
    hash ^= hash >> 29;
    return hash;
}

/* Eight dwords a step in four independent lanes, then two-dword and single-dword
 * tails: every lane step and the final fold are bijections in each operand, so
 * a single changed dword at any index still changes the final digest. */
static uint64_t digest_array(uint64_t hash, const nmo_chunk_array_t *array)
{
    const size_t count = array->count;
    hash = digest_mix(hash, (uint64_t)count);
    const uint32_t *words = count > 0 ? (const uint32_t *)array->data : NULL;
    size_t i = 0;
    if (count >= 8) {
        uint64_t h0 = hash;
        uint64_t h1 = digest_mix(hash, 0xA0761D6478BD642Full);
        uint64_t h2 = digest_mix(hash, 0xE7037ED1A0B428DBull);
        uint64_t h3 = digest_mix(hash, 0x8EBC6AF09C88C6E3ull);
        for (; i + 7 < count; i += 8) {
            uint64_t p0, p1, p2, p3;
            memcpy(&p0, words + i, sizeof(p0));
            memcpy(&p1, words + i + 2, sizeof(p1));
            memcpy(&p2, words + i + 4, sizeof(p2));
            memcpy(&p3, words + i + 6, sizeof(p3));
            h0 = digest_mix(h0, p0);
            h1 = digest_mix(h1, p1);
            h2 = digest_mix(h2, p2);
            h3 = digest_mix(h3, p3);
        }
        hash = digest_mix(digest_mix(digest_mix(h0, h1), h2), h3);
    }
    for (; i + 1 < count; i += 2) {
        uint64_t pair;
        memcpy(&pair, words + i, sizeof(pair));
        hash = digest_mix(hash, pair);
    }
    if (i < count) {
        hash = digest_mix(hash, words[i]);
    }
    return hash;
}

static uint64_t digest_chunk(uint64_t hash, const nmo_chunk_t *chunk)
{
    hash = digest_mix(hash, ((uint64_t)chunk->data_version << 32) | chunk->chunk_version);
    hash = digest_array(hash, &chunk->data);
    hash = digest_array(hash, &chunk->ids);
    hash = digest_array(hash, &chunk->chunk_refs);
    hash = digest_array(hash, &chunk->managers);
    hash = digest_mix(hash, (uint64_t)chunk->chunks.count);
    nmo_chunk_t *const *subs = chunk->chunks.count > 0
        ? (nmo_chunk_t *const *)chunk->chunks.data : NULL;
    for (size_t i = 0; i < chunk->chunks.count; ++i) {
        if (subs[i] != NULL) hash = digest_chunk(hash, subs[i]);
    }
    return hash;
}

uint64_t nmo_chunk_digest(const nmo_chunk_t *chunk)
{
    return chunk == NULL ? 0u : digest_chunk(14695981039346656037ull, chunk);
}

/* ---------------------------------------------------------------------------
 * Equivalence
 * --------------------------------------------------------------------------- */

/* A dword equals its copy with the upper bytes cleared. */
static bool same_with_padding(uint32_t original, uint32_t canonical)
{
    for (unsigned kept = 1; kept < 4; ++kept) {
        const uint32_t mask = 0xFFFFFFFFu >> (32 - 8 * kept);
        if ((original & mask) == canonical) return true;
    }
    return false;
}

/* Marks the dwords of a chunk that hold object ids, or with marks NULL only
 * checks that its id list stays inside its data. */
static bool mark_id_positions(const nmo_chunk_t *chunk, uint8_t *marks)
{
    const uint32_t *ids = array_words(&chunk->ids);
    const uint32_t *data = chunk_words(chunk);
    for (size_t i = 0; i < chunk->ids.count; ++i) {
        if (ids[i] != ID_SEQUENCE_MARKER) {
            if (ids[i] >= chunk->data.count) return false;
            if (marks != NULL) marks[ids[i]] = 1;
            continue;
        }
        if (++i >= chunk->ids.count || ids[i] >= chunk->data.count) return false;
        const size_t header = ids[i];
        const size_t count = data[header];
        if (count > chunk->data.count - header - 1u) return false;
        if (marks != NULL) {
            for (size_t k = 0; k < count; ++k) marks[header + 1u + k] = 1;
        }
    }
    return true;
}

/* Walks the dword ranges a chunk's id list covers, in the list's order. The
 * list must have passed mark_id_positions. */
typedef struct id_range_cursor {
    const nmo_chunk_t *chunk;
    size_t next;    /* next entry of the id list */
    size_t lo;      /* current range: [lo, hi) */
    size_t hi;
} id_range_cursor_t;

static bool id_range_next(id_range_cursor_t *cursor)
{
    const nmo_chunk_t *chunk = cursor->chunk;
    const uint32_t *ids = array_words(&chunk->ids);
    while (cursor->next < chunk->ids.count) {
        const uint32_t entry = ids[cursor->next++];
        if (entry != ID_SEQUENCE_MARKER) {
            cursor->lo = entry;
            cursor->hi = (size_t)entry + 1u;
            return true;
        }
        const size_t header = ids[cursor->next++];
        const size_t count = chunk_words(chunk)[header];
        if (count == 0) continue;
        cursor->lo = header + 1u;
        cursor->hi = header + 1u + count;
        return true;
    }
    return false;
}

/* Whether each range starts at or after the end of the one before, as a writer
 * that appends leaves them. */
static bool id_ranges_ordered(const nmo_chunk_t *chunk)
{
    id_range_cursor_t cursor = {chunk, 0, 0, 0};
    size_t end = 0;
    while (id_range_next(&cursor)) {
        if (cursor.lo < end) return false;
        end = cursor.hi;
    }
    return true;
}

/* A dword of the original that differs from the canonical one is still the
 * same value in these cases. */
static bool same_dword(uint32_t original, uint32_t canonical)
{
    /* A null id is 0xFFFFFFFF in a chunk written for a file and 0 in one
       written without (which does not track it either). */
    if (original == 0xFFFFFFFFu && canonical == 0u) return true;
    return same_with_padding(original, canonical);
}

static bool arrays_equal(const nmo_chunk_array_t *a, const nmo_chunk_array_t *b)
{
    return a->count == b->count &&
        (a->count == 0 || memcmp(a->data, b->data, a->count * sizeof(uint32_t)) == 0);
}

static bool span_equivalent(const uint32_t *da, const uint32_t *db,
                            size_t start, size_t end, bool whole_already_differed)
{
    if (start >= end) return true;
    if (!whole_already_differed &&
        memcmp(da + start, db + start, (end - start) * sizeof(uint32_t)) == 0) {
        return true;
    }
    /* Scan in 4 KB blocks so one padding-byte difference near the start of a
     * multi-megabyte payload still skips the rest at memcmp speed. */
    size_t i = start;
    while (i < end) {
        size_t block = end - i;
        if (block > 1024u) block = 1024u;
        if (memcmp(da + i, db + i, block * sizeof(uint32_t)) == 0) {
            i += block;
            continue;
        }
        const size_t block_end = i + block;
        for (; i < block_end; ++i) {
            if (da[i] != db[i] && !same_dword(da[i], db[i])) {
                return false;
            }
        }
    }
    return true;
}

static bool equivalent_impl(const nmo_chunk_t *a, const nmo_chunk_t *b, bool a_untracked)
{
    if (a == NULL || b == NULL) return a == b;
    if (a->data_version != b->data_version || a->chunk_version != b->chunk_version ||
        a->data.count != b->data.count || !arrays_equal(&a->chunk_refs, &b->chunk_refs) ||
        a->managers.count != b->managers.count ||
        (!a_untracked && (a->chunks.count != b->chunks.count || a->ids.count != b->ids.count))) {
        return false;
    }

    const size_t count = a->data.count;
    const nmo_chunk_t *id_owner = a_untracked ? b : a;
    bool equal = count == 0 || mark_id_positions(id_owner, NULL);
    if (equal && !a_untracked && a->ids.count > 0) {
        /* The id positions must agree; their values are not compared. */
        equal = arrays_equal(&a->ids, &b->ids);
    }
    const uint32_t *da = count > 0 ? chunk_words(a) : NULL;
    const uint32_t *db = count > 0 ? chunk_words(b) : NULL;
    if (equal && count > 0 && memcmp(da, db, count * sizeof(uint32_t)) != 0) {
        /* The dwords that differ must be ids, whose values are not compared,
         * or the same value written another way. */
        if (id_owner->ids.count == 0) {
            equal = span_equivalent(da, db, 0, count, true);
        } else if (id_ranges_ordered(id_owner)) {
            id_range_cursor_t ids = {id_owner, 0, 0, 0};
            size_t pos = 0;
            while (equal && id_range_next(&ids)) {
                if (ids.lo > pos) {
                    equal = span_equivalent(da, db, pos, ids.lo, false);
                }
                if (ids.hi > pos) pos = ids.hi;
            }
            if (equal && pos < count) {
                equal = span_equivalent(da, db, pos, count, pos == 0);
            }
        } else {
            uint8_t *marks = (uint8_t *)calloc(count, 1);
            if (marks == NULL) return false;
            (void)mark_id_positions(id_owner, marks);
            for (size_t i = 0; i < count && equal; ++i) {
                if (marks[i] || da[i] == db[i]) continue;
                equal = same_dword(da[i], db[i]);
            }
            free(marks);
        }
    }
    if (!equal) return false;
    /* A chunk read from a file holds its sub-chunks only inside its data. */
    if (a_untracked) return true;

    nmo_chunk_t *const *sa = a->chunks.count > 0 ? (nmo_chunk_t *const *)a->chunks.data : NULL;
    nmo_chunk_t *const *sb = b->chunks.count > 0 ? (nmo_chunk_t *const *)b->chunks.data : NULL;
    for (size_t i = 0; i < a->chunks.count; ++i) {
        if (!nmo_chunk_equivalent(sa[i], sb[i])) return false;
    }
    return true;
}

bool nmo_chunk_equivalent(const nmo_chunk_t *a, const nmo_chunk_t *b)
{
    return equivalent_impl(a, b, false);
}

bool nmo_chunk_equivalent_to_tracked(const nmo_chunk_t *untracked, const nmo_chunk_t *tracked)
{
    return equivalent_impl(untracked, tracked, true);
}

/* ---------------------------------------------------------------------------
 * Sections
 * --------------------------------------------------------------------------- */

typedef struct section {
    uint32_t id;
    size_t start;   /* position of the identifier dword */
    size_t end;     /* position after the last payload dword */
} section_t;

typedef struct section_list {
    section_t *items;
    size_t count;
} section_list_t;

/* Sections form the chain [id][next] payload ...; the last next is 0. */
static bool parse_sections(const nmo_chunk_t *chunk, nmo_arena_t *arena, section_list_t *out)
{
    out->items = NULL;
    out->count = 0;
    const uint32_t *data = chunk_words(chunk);
    const size_t total = chunk->data.count;
    size_t capacity = 0;
    size_t pos = 0;
    while (pos + 1 < total) {
        const uint32_t next = data[pos + 1];
        const size_t end = (next > pos + 1 && next <= total) ? next : total;
        if (out->count == capacity) {
            size_t new_capacity = 0;
            size_t alloc_bytes = 0;
            if (capacity == 0) {
                new_capacity = 16;
            } else if (!nmo_safe_mul_size(capacity, 2u, &new_capacity)) {
                return false;
            }
            if (!nmo_safe_mul_size(new_capacity, sizeof(section_t), &alloc_bytes)) {
                return false;
            }
            section_t *grown = nmo_arena_alloc(arena, alloc_bytes, _Alignof(section_t));
            if (grown == NULL) return false;
            if (out->count > 0) memcpy(grown, out->items, out->count * sizeof(section_t));
            out->items = grown;
            capacity = new_capacity;
        }
        out->items[out->count].id = data[pos];
        out->items[out->count].start = pos;
        out->items[out->count].end = end;
        out->count++;
        if (end >= total) break;
        pos = end;
    }
    return true;
}

static const section_t *find_section(const section_list_t *list, uint32_t id)
{
    for (size_t i = 0; i < list->count; ++i) {
        if (list->items[i].id == id) return &list->items[i];
    }
    return NULL;
}

static size_t payload_dwords(const section_t *s)
{
    return s->end - s->start - 2u;
}

/* ---------------------------------------------------------------------------
 * Residue fragments
 * --------------------------------------------------------------------------- */

typedef struct fragment {
    size_t source_start;     /* range of original copied */
    size_t source_end;
    uint32_t target_id;      /* section of the target the fragment extends; 0 = new section */
    bool whole_section;
} fragment_t;

static bool list_touches_range(const nmo_chunk_array_t *list, size_t start, size_t end)
{
    const uint32_t *values = array_words(list);
    for (size_t i = 0; i < list->count; ++i) {
        if (values[i] >= start && values[i] < end) return true;
    }
    return false;
}

/* Nothing in the range is a sub-chunk or a manager value. */
static bool fragment_is_plain(const nmo_chunk_t *original, size_t start, size_t end)
{
    return !list_touches_range(&original->chunk_refs, start, end) &&
           !list_touches_range(&original->managers, start, end);
}

typedef struct id_entry {
    size_t pos;
    bool sequence;
} id_entry_t;

/* Positions for one of a chunk's lists (ids, sub-chunks, manager values) */
typedef struct entry_list {
    id_entry_t *items;
    size_t count;
} entry_list_t;

static int compare_id_entries(const void *a, const void *b)
{
    const size_t pa = ((const id_entry_t *)a)->pos;
    const size_t pb = ((const id_entry_t *)b)->pos;
    return pa < pb ? -1 : (pa > pb ? 1 : 0);
}

/* ---------------------------------------------------------------------------
 * Translating ids
 * --------------------------------------------------------------------------- */

static void translate_one(uint32_t *word, const nmo_id_remap_t *map,
                          uint32_t unmapped_limit, bool *unresolved)
{
    if (*word == ID_SEQUENCE_MARKER) return;
    nmo_object_id_t mapped = 0;
    if (nmo_id_remap_lookup_id(map, *word, &mapped) == NMO_OK) {
        *word = mapped;
    } else if (*word < unmapped_limit) {
        *unresolved = true;
    }
}

nmo_status_t nmo_chunk_translate_ids_with_layout(
    nmo_chunk_t *chunk,
    const nmo_chunk_t *layout,
    const nmo_id_remap_t *map,
    uint32_t unmapped_limit,
    bool *out_unresolved)
{
    if (chunk == NULL || layout == NULL || map == NULL || out_unresolved == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (layout->chunks.count != chunk->chunks.count) return NMO_ERR_INVALID_STATE;
    uint32_t *data = chunk->data.count > 0 ? NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data) : NULL;
    const uint32_t *ids = array_words(&layout->ids);
    for (size_t i = 0; i < layout->ids.count; ++i) {
        if (ids[i] != ID_SEQUENCE_MARKER) {
            if (ids[i] >= chunk->data.count) return NMO_ERR_INVALID_STATE;
            translate_one(&data[ids[i]], map, unmapped_limit, out_unresolved);
            continue;
        }
        if (++i >= layout->ids.count || ids[i] >= chunk->data.count) return NMO_ERR_INVALID_STATE;
        const size_t header = ids[i];
        const size_t count = data[header];
        if (count > chunk->data.count - header - 1u) return NMO_ERR_INVALID_STATE;
        for (size_t k = 0; k < count; ++k) {
            translate_one(&data[header + 1u + k], map, unmapped_limit, out_unresolved);
        }
    }
    nmo_chunk_t **subs = chunk->chunks.count > 0 ? (nmo_chunk_t **)chunk->chunks.data : NULL;
    nmo_chunk_t **layout_subs =
        layout->chunks.count > 0 ? (nmo_chunk_t **)layout->chunks.data : NULL;
    for (size_t i = 0; i < chunk->chunks.count; ++i) {
        if (subs[i] == NULL || layout_subs[i] == NULL) {
            if (subs[i] != layout_subs[i]) return NMO_ERR_INVALID_STATE;
            continue;
        }
        nmo_status_t status = nmo_chunk_translate_ids_with_layout(
            subs[i], layout_subs[i], map, unmapped_limit, out_unresolved);
        if (status != NMO_OK) return status;
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_translate_ids(
    nmo_chunk_t *chunk,
    const nmo_id_remap_t *map,
    uint32_t unmapped_limit,
    bool *out_unresolved)
{
    return nmo_chunk_translate_ids_with_layout(chunk, chunk, map, unmapped_limit, out_unresolved);
}

/* ---------------------------------------------------------------------------
 * Merge
 * --------------------------------------------------------------------------- */

static uint32_t translate_id(const nmo_id_remap_t *map, uint32_t value)
{
    nmo_object_id_t mapped = 0;
    if (map != NULL && nmo_id_remap_lookup_id(map, value, &mapped) == NMO_OK) {
        return mapped;
    }
    return value;
}

/* Position of a dword of the target after its sections were rebuilt. */
static size_t map_position(const section_list_t *sections, const size_t *new_starts, size_t pos)
{
    for (size_t i = 0; i < sections->count; ++i) {
        if (pos >= sections->items[i].start && pos < sections->items[i].end) {
            return new_starts[i] + (pos - sections->items[i].start);
        }
    }
    return pos;
}

/* Adds the positions of list that fall in the fragment, moved to dest. */
static void collect_fragment_entries(const nmo_chunk_array_t *list, const fragment_t *frag,
                                     size_t dest, entry_list_t *out)
{
    const uint32_t *values = array_words(list);
    for (size_t k = 0; k < list->count; ++k) {
        bool sequence = false;
        if (values[k] == ID_SEQUENCE_MARKER) {
            if (++k >= list->count) break;
            sequence = true;
        }
        if (values[k] >= frag->source_start && values[k] < frag->source_end) {
            out->items[out->count++] =
                (id_entry_t){dest + (values[k] - frag->source_start), sequence};
        }
    }
}

/* Adds the positions of list, moved with the sections of the target. */
static void collect_moved_entries(const nmo_chunk_array_t *list, const section_list_t *sections,
                                  const size_t *new_starts, entry_list_t *out)
{
    const uint32_t *values = array_words(list);
    for (size_t k = 0; k < list->count; ++k) {
        bool sequence = false;
        if (values[k] == ID_SEQUENCE_MARKER) {
            if (++k >= list->count) break;
            sequence = true;
        }
        out->items[out->count++] =
            (id_entry_t){map_position(sections, new_starts, values[k]), sequence};
    }
}

/* Replaces list with the positions, in order, each sequence behind its marker. */
static nmo_status_t install_entries(nmo_chunk_t *target, nmo_chunk_array_t *list,
                                    entry_list_t *entries)
{
    qsort(entries->items, entries->count, sizeof(id_entry_t), compare_id_entries);
    nmo_status_t status = nmo_chunk_array_resize(list, target->arena, sizeof(uint32_t), 0);
    for (size_t k = 0; status == NMO_OK && k < entries->count; ++k) {
        if (entries->items[k].sequence) {
            const uint32_t marker = ID_SEQUENCE_MARKER;
            status = nmo_chunk_array_append(list, target->arena, sizeof(uint32_t), &marker);
        }
        const uint32_t position = (uint32_t)entries->items[k].pos;
        if (status == NMO_OK) {
            status = nmo_chunk_array_append(list, target->arena, sizeof(uint32_t), &position);
        }
    }
    return status;
}

/* Copies a fragment of the original to out[dest] and records where its object
   ids, sub-chunks and manager values land. */
static void copy_fragment(
    const fragment_t *frag,
    const nmo_chunk_t *original,
    const uint32_t *o_data,
    const nmo_id_remap_t *map,
    uint32_t *out,
    size_t dest,
    entry_list_t *id_entries,
    entry_list_t *ref_entries,
    entry_list_t *manager_entries)
{
    memcpy(out + dest, o_data + frag->source_start,
           (frag->source_end - frag->source_start) * sizeof(uint32_t));
    const uint32_t *ids = array_words(&original->ids);
    for (size_t k = 0; k < original->ids.count; ++k) {
        if (ids[k] != ID_SEQUENCE_MARKER) {
            if (ids[k] >= frag->source_start && ids[k] < frag->source_end) {
                const size_t np = dest + (ids[k] - frag->source_start);
                out[np] = translate_id(map, out[np]);
                id_entries->items[id_entries->count++] = (id_entry_t){np, false};
            }
            continue;
        }
        if (++k >= original->ids.count) break;
        const size_t header = ids[k];
        if (header < frag->source_start || header >= frag->source_end) continue;
        const size_t new_header = dest + (header - frag->source_start);
        const size_t count = out[new_header];
        if (count > frag->source_end - header - 1u) continue;
        for (size_t m = 0; m < count; ++m) {
            out[new_header + 1u + m] = translate_id(map, out[new_header + 1u + m]);
        }
        id_entries->items[id_entries->count++] = (id_entry_t){new_header, true};
    }
    collect_fragment_entries(&original->chunk_refs, frag, dest, ref_entries);
    collect_fragment_entries(&original->managers, frag, dest, manager_entries);
}

/* ---------------------------------------------------------------------------
 * Values the edit did not touch
 * --------------------------------------------------------------------------- */

static void mark_positions(const nmo_chunk_array_t *list, bool *skip, size_t size)
{
    const uint32_t *values = array_words(list);
    for (size_t i = 0; i < list->count; ++i) {
        if (values[i] == ID_SEQUENCE_MARKER) {
            ++i;  /* the position that follows is handled by the caller */
            continue;
        }
        if (values[i] < size) skip[values[i]] = true;
    }
}

/* The schema may write a value other than the one the file holds (it clamps
 * an enum, normalizes flags). When the edit did not change such a dword, that
 * is when the target still holds what the schema wrote at load, the file's
 * own value goes back in. Only sections of equal length are compared, so a
 * dword is always matched with the dword it was; a section the file made
 * longer than the schema wrote may have a different layout and is left to the
 * tail handling. Ids are left alone: they live in different id spaces. */
static size_t restore_untouched_values(
    nmo_chunk_t *target,
    const nmo_chunk_t *original,
    const nmo_chunk_t *canonical,
    const section_list_t *t_sections,
    const section_list_t *o_sections,
    const section_list_t *c_sections,
    nmo_arena_t *arena)
{
    const size_t c_total = canonical->data.count;
    bool *skip = c_total > 0 ? nmo_arena_alloc(arena, c_total, 1) : NULL;
    if (skip == NULL) return 0;
    memset(skip, 0, c_total);
    mark_positions(&canonical->ids, skip, c_total);
    mark_positions(&canonical->chunk_refs, skip, c_total);
    mark_positions(&canonical->managers, skip, c_total);
    /* Sequences: the count and every id after it. */
    const uint32_t *c_ids = array_words(&canonical->ids);
    const uint32_t *c_data = chunk_words(canonical);
    for (size_t i = 0; i + 1 < canonical->ids.count; ++i) {
        if (c_ids[i] != ID_SEQUENCE_MARKER) continue;
        const size_t header = c_ids[++i];
        if (header >= c_total) continue;
        const size_t end = header + 1u + c_data[header];
        for (size_t k = header; k < end && k < c_total; ++k) skip[k] = true;
    }

    uint32_t *t_data = target->data.count > 0 ? NMO_ARENA_ARRAY_DATA(uint32_t, &target->data) : NULL;
    const uint32_t *o_data = chunk_words(original);
    size_t restored = 0;
    for (size_t i = 0; i < c_sections->count; ++i) {
        const section_t *c = &c_sections->items[i];
        const section_t *t = find_section(t_sections, c->id);
        const section_t *o = find_section(o_sections, c->id);
        if (t == NULL || o == NULL || payload_dwords(t) != payload_dwords(c) ||
            payload_dwords(o) != payload_dwords(c)) {
            continue;
        }
        if (!fragment_is_plain(original, o->start, o->end)) continue;
        for (size_t k = 0; k < payload_dwords(c); ++k) {
            const size_t cp = c->start + 2u + k;
            if (skip[cp]) continue;
            const size_t tp = t->start + 2u + k;
            const size_t op = o->start + 2u + k;
            if (t_data[tp] == c_data[cp] && o_data[op] != c_data[cp]) {
                t_data[tp] = o_data[op];
                restored++;
            }
        }
    }
    return restored;
}

nmo_status_t nmo_chunk_merge_residue(
    nmo_chunk_t *target,
    const nmo_chunk_t *original,
    const nmo_chunk_t *canonical,
    const nmo_id_remap_t *original_to_target,
    nmo_arena_t *arena,
    nmo_chunk_residue_stats_t *out_stats)
{
    nmo_chunk_residue_stats_t stats = {0};
    if (out_stats != NULL) *out_stats = stats;
    if (target == NULL || original == NULL || canonical == NULL || arena == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (target->data_version != original->data_version ||
        canonical->data_version != original->data_version ||
        target->chunk_version != original->chunk_version ||
        canonical->chunk_version != original->chunk_version) {
        return NMO_OK;  /* different layouts: nothing carries over */
    }

    section_list_t t_sections, o_sections, c_sections;
    if (!parse_sections(target, arena, &t_sections) ||
        !parse_sections(original, arena, &o_sections) ||
        !parse_sections(canonical, arena, &c_sections)) {
        return NMO_ERR_NOMEM;
    }

    stats.values_restored = restore_untouched_values(
        target, original, canonical, &t_sections, &o_sections, &c_sections, arena);

    /* Collect the residue. */
    size_t frag_alloc_bytes = 0;
    if (o_sections.count > 0 &&
        !nmo_safe_mul_size(o_sections.count, sizeof(fragment_t), &frag_alloc_bytes)) {
        return NMO_ERR_NOMEM;
    }
    fragment_t *fragments = o_sections.count > 0
        ? nmo_arena_alloc(arena, frag_alloc_bytes, _Alignof(fragment_t))
        : NULL;
    if (o_sections.count > 0 && fragments == NULL) {
        return NMO_ERR_NOMEM;
    }
    size_t fragment_count = 0;
    for (size_t i = 0; i < o_sections.count; ++i) {
        const section_t *o = &o_sections.items[i];
        const section_t *c = find_section(&c_sections, o->id);
        const section_t *t = find_section(&t_sections, o->id);
        if (c == NULL) {
            if (t != NULL) continue;  /* the target wrote the section itself */
            fragments[fragment_count++] = (fragment_t){o->start, o->end, o->id, true};
        } else if (payload_dwords(o) > payload_dwords(c)) {
            if (t == NULL) continue;  /* the edit removed the section */
            const size_t tail_start = o->start + 2u + payload_dwords(c);
            fragments[fragment_count++] = (fragment_t){tail_start, o->end, o->id, false};
        }
    }
    if (fragment_count == 0) {
        if (out_stats != NULL) *out_stats = stats;
        return NMO_OK;
    }
    /* A chunk read from a file holds its object references as file indices
       and keeps no list of where they are (CKStateChunk writes none in file
       mode), so a piece carried over cannot have them translated. That only
       matters when an object's index changes: with every index kept, the
       piece's references still point where they did. */
    if (original_to_target != NULL && original->ids.count == 0 &&
        !nmo_id_remap_is_identity(original_to_target)) {
        stats.ids_unknown = fragment_count;
    }

    /* Rebuild the data: each section of the target with its tail, then the new sections. */
    const uint32_t *t_data = chunk_words(target);
    const uint32_t *o_data = chunk_words(original);
    size_t total_out = target->data.count;
    for (size_t i = 0; i < fragment_count; ++i) {
        const size_t frag_len = fragments[i].source_end - fragments[i].source_start;
        if (!nmo_safe_add_size(total_out, frag_len, &total_out)) {
            return NMO_ERR_NOMEM;
        }
    }
    size_t max_sections = 0;
    size_t id_cap = 0;
    size_t ref_cap = 0;
    size_t man_cap = 0;
    size_t out_bytes = 0;
    size_t sec_bytes = 0;
    size_t id_bytes = 0;
    size_t ref_bytes = 0;
    size_t man_bytes = 0;
    if (!nmo_safe_add_size(t_sections.count, fragment_count, &max_sections) ||
        !nmo_safe_add_size(target->ids.count, original->ids.count, &id_cap) ||
        !nmo_safe_add_size(id_cap, 2u, &id_cap) ||
        !nmo_safe_add_size(target->chunk_refs.count, original->chunk_refs.count, &ref_cap) ||
        !nmo_safe_add_size(ref_cap, 1u, &ref_cap) ||
        !nmo_safe_add_size(target->managers.count, original->managers.count, &man_cap) ||
        !nmo_safe_add_size(man_cap, 1u, &man_cap) ||
        !nmo_safe_mul_size(total_out, sizeof(uint32_t), &out_bytes) ||
        !nmo_safe_mul_size(max_sections, sizeof(size_t), &sec_bytes) ||
        !nmo_safe_mul_size(id_cap, sizeof(id_entry_t), &id_bytes) ||
        !nmo_safe_mul_size(ref_cap, sizeof(id_entry_t), &ref_bytes) ||
        !nmo_safe_mul_size(man_cap, sizeof(id_entry_t), &man_bytes)) {
        return NMO_ERR_NOMEM;
    }

    uint32_t *out = nmo_arena_alloc(arena, out_bytes, _Alignof(uint32_t));
    size_t *section_new_start = nmo_arena_alloc(arena, sec_bytes, _Alignof(size_t));
    size_t *output_starts = nmo_arena_alloc(arena, sec_bytes, _Alignof(size_t));
    uint8_t *frag_used = nmo_arena_alloc(arena, fragment_count, 1);
    entry_list_t id_entries = {nmo_arena_alloc(arena, id_bytes, _Alignof(id_entry_t)), 0};
    entry_list_t ref_entries = {nmo_arena_alloc(arena, ref_bytes, _Alignof(id_entry_t)), 0};
    entry_list_t manager_entries = {nmo_arena_alloc(arena, man_bytes, _Alignof(id_entry_t)), 0};
    if (out == NULL || section_new_start == NULL || output_starts == NULL ||
        frag_used == NULL || id_entries.items == NULL ||
        ref_entries.items == NULL || manager_entries.items == NULL) {
        return NMO_ERR_NOMEM;
    }
    memset(frag_used, 0, fragment_count);

    size_t out_pos = 0;
    size_t output_count = 0;

    for (size_t i = 0; i < t_sections.count; ++i) {
        const section_t *t = &t_sections.items[i];
        section_new_start[i] = out_pos;
        output_starts[output_count++] = out_pos;
        const size_t length = t->end - t->start;
        memcpy(out + out_pos, t_data + t->start, length * sizeof(uint32_t));
        out_pos += length;
        for (size_t f = 0; f < fragment_count; ++f) {
            const fragment_t *frag = &fragments[f];
            if (frag->whole_section || frag_used[f] || frag->target_id != t->id) continue;
            copy_fragment(frag, original, o_data, original_to_target, out, out_pos,
                          &id_entries, &ref_entries, &manager_entries);
            out_pos += frag->source_end - frag->source_start;
            frag_used[f] = 1u;
            stats.tails_kept++;
        }
    }
    for (size_t f = 0; f < fragment_count; ++f) {
        const fragment_t *frag = &fragments[f];
        if (!frag->whole_section || frag_used[f]) continue;
        output_starts[output_count++] = out_pos;
        copy_fragment(frag, original, o_data, original_to_target, out, out_pos,
                      &id_entries, &ref_entries, &manager_entries);
        out_pos += frag->source_end - frag->source_start;
        frag_used[f] = 1u;
        stats.sections_kept++;
    }

    /* Each section points at the next one; the last points at 0. */
    for (size_t k = 0; k < output_count; ++k) {
        out[output_starts[k] + 1] = k + 1 < output_count ? (uint32_t)output_starts[k + 1] : 0u;
    }

    /* The target's own positions move with their sections. */
    const size_t carried_refs = ref_entries.count;
    collect_moved_entries(&target->ids, &t_sections, section_new_start, &id_entries);
    collect_moved_entries(&target->chunk_refs, &t_sections, section_new_start, &ref_entries);
    collect_moved_entries(&target->managers, &t_sections, section_new_start, &manager_entries);

    /* Stage new buffers before committing to target so failure leaves target intact. */
    nmo_chunk_t staged = *target;
    memset(&staged.data, 0, sizeof(staged.data));
    memset(&staged.ids, 0, sizeof(staged.ids));
    memset(&staged.chunk_refs, 0, sizeof(staged.chunk_refs));
    memset(&staged.managers, 0, sizeof(staged.managers));
    memset(&staged.chunks, 0, sizeof(staged.chunks));
    staged.parser_state = NULL;

    nmo_status_t status = nmo_chunk_array_resize(&staged.data, target->arena, sizeof(uint32_t), out_pos);
    if (status != NMO_OK) return status;
    if (out_pos > 0) {
        memcpy(staged.data.data, out, out_pos * sizeof(uint32_t));
    }
    NMO_RETURN_IF_ERROR(install_entries(&staged, &staged.ids, &id_entries));
    NMO_RETURN_IF_ERROR(install_entries(&staged, &staged.chunk_refs, &ref_entries));
    NMO_RETURN_IF_ERROR(install_entries(&staged, &staged.managers, &manager_entries));
    if (staged.ids.count > 0) staged.chunk_options |= NMO_CHUNK_OPTION_IDS;
    if (staged.chunk_refs.count > 0) staged.chunk_options |= NMO_CHUNK_OPTION_CHN;
    if (staged.managers.count > 0) staged.chunk_options |= NMO_CHUNK_OPTION_MAN;
    /* Sub-chunks carried over join the chunk's list of sub-chunks, read from
       the data as a loaded chunk has them. */
    if (carried_refs > 0) {
        NMO_RETURN_IF_ERROR(nmo_chunk_rebuild_sub_chunks(&staged));
    }

    target->data = staged.data;
    target->ids = staged.ids;
    target->chunk_refs = staged.chunk_refs;
    target->managers = staged.managers;
    target->chunk_options = staged.chunk_options;
    if (carried_refs > 0) {
        target->chunks = staged.chunks;
    }
    nmo_chunk_close(target);

    if (out_stats != NULL) *out_stats = stats;
    NMO_RETURN_OK();
}

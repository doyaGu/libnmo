/**
 * @file document_mesh_optimize.c
 * @brief Document-level mesh optimization and deduplication.
 */

#include "mesh_optimize_internal.h"

#include "core/nmo_utils.h"
#include "document/nmo_document_edit.h"
#include "document_edit_internal.h"
#include "document_edit_journal_internal.h"
#include "document_internal.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_mesh_optimize.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_object_refs.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_ref.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_system.h"

#include <stdlib.h>
#include <string.h>

static bool opt_name_in_list(const char *name, const char *const *list, size_t count)
{
    if (name == NULL || list == NULL) return false;
    for (size_t i = 0u; i < count; ++i) {
        if (list[i] != NULL && strcmp(name, list[i]) == 0) return true;
    }
    return false;
}

static bool opt_id_set_contains(const nmo_object_id_t *sorted_ids, size_t count, nmo_object_id_t id)
{
    size_t lo = 0u, hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2u;
        if (sorted_ids[mid] < id) lo = mid + 1u;
        else hi = mid;
    }
    return lo < count && sorted_ids[lo] == id;
}

static int opt_cmp_object_id(const void *a, const void *b)
{
    nmo_object_id_t ia = *(const nmo_object_id_t *)a;
    nmo_object_id_t ib = *(const nmo_object_id_t *)b;
    return (ia < ib) ? -1 : (ia > ib ? 1 : 0);
}

static nmo_status_t opt_collect_group_members(
    nmo_object_t *const *all_objs,
    size_t obj_count,
    const char *const *group_names,
    size_t group_name_count,
    nmo_object_id_t **out_ids,
    size_t *out_count)
{
    *out_ids = NULL;
    *out_count = 0u;
    if (group_names == NULL || group_name_count == 0u) return NMO_OK;

    size_t total = 0u;
    for (size_t i = 0u; i < obj_count; ++i) {
        nmo_object_t *obj = all_objs[i];
        if (!obj || obj->class_id != NMO_CID_GROUP) continue;
        if (!opt_name_in_list(nmo_object_get_name(obj), group_names, group_name_count)) continue;
        const nmo_group_state_t *gs = (const nmo_group_state_t *)nmo_object_get_state(obj);
        if (gs != NULL) total += gs->object_ids.count;
    }
    if (total == 0u) return NMO_OK;

    nmo_object_id_t *ids = (nmo_object_id_t *)malloc(total * sizeof(*ids));
    if (!ids) return NMO_ERR_NOMEM;

    size_t n = 0u;
    for (size_t i = 0u; i < obj_count; ++i) {
        nmo_object_t *obj = all_objs[i];
        if (!obj || obj->class_id != NMO_CID_GROUP) continue;
        if (!opt_name_in_list(nmo_object_get_name(obj), group_names, group_name_count)) continue;
        const nmo_group_state_t *gs = (const nmo_group_state_t *)nmo_object_get_state(obj);
        if (!gs || gs->object_ids.data == NULL) continue;
        const nmo_ref_t *refs = (const nmo_ref_t *)gs->object_ids.data;
        for (size_t k = 0u; k < gs->object_ids.count; ++k) {
            nmo_object_id_t rid = nmo_ref_runtime_id(&refs[k]);
            if (rid != NMO_OBJECT_ID_NONE) ids[n++] = rid;
        }
    }
    if (n == 0u) {
        free(ids);
        return NMO_OK;
    }

    qsort(ids, n, sizeof(*ids), opt_cmp_object_id);
    size_t uniq = 1u;
    for (size_t i = 1u; i < n; ++i) {
        if (ids[i] != ids[uniq - 1u]) ids[uniq++] = ids[i];
    }
    *out_ids = ids;
    *out_count = uniq;
    return NMO_OK;
}

static nmo_3dentity_state_t *opt_get_3dentity_state(
    const nmo_type_registry_t *registry,
    const nmo_type_descriptor_t *ent_type,
    nmo_object_t *obj)
{
    if (!obj) return NULL;
    if (nmo_guid_is_null(nmo_object_get_type_guid(obj))) {
        if (obj->class_id == NMO_CID_3DENTITY || obj->class_id == NMO_CID_3DOBJECT) {
            return (nmo_3dentity_state_t *)nmo_object_get_state(obj);
        }
        return NULL;
    }
    if (!registry || !ent_type) return NULL;
    return (nmo_3dentity_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(
        registry, obj, ent_type->guid);
}

typedef struct opt_incoming_check {
    const nmo_type_registry_t *registry;
    const nmo_type_descriptor_t *ent_type;
    bool has_non_entity_ref;
} opt_incoming_check_t;

static bool opt_incoming_visitor(const nmo_object_refs_edge_t *edge, void *user)
{
    opt_incoming_check_t *chk = (opt_incoming_check_t *)user;
    if (edge == NULL || !edge->is_incoming) return true;
    if (opt_get_3dentity_state(chk->registry, chk->ent_type, edge->peer) == NULL) {
        chk->has_non_entity_ref = true;
        return false;
    }
    return true;
}

typedef struct opt_mesh_entry {
    nmo_object_t *obj;
    nmo_mesh_state_t *state;
    nmo_object_id_t id;
    uint32_t owner_count;
    bool keep_unique;
    bool all_owners_collider;
    bool has_non_entity_ref;
    bool has_skin;
    bool can_share_or_simplify;
    uint64_t hash;
    nmo_object_id_t canonical_id;
} opt_mesh_entry_t;

typedef struct opt_mesh_id_slot {
    nmo_object_id_t id;
    size_t index;
} opt_mesh_id_slot_t;

static int opt_cmp_mesh_id_slot(const void *a, const void *b)
{
    nmo_object_id_t ia = ((const opt_mesh_id_slot_t *)a)->id;
    nmo_object_id_t ib = ((const opt_mesh_id_slot_t *)b)->id;
    return (ia < ib) ? -1 : (ia > ib ? 1 : 0);
}

static ptrdiff_t opt_find_mesh_entry(
    const opt_mesh_id_slot_t *id_index, size_t count, nmo_object_id_t id)
{
    size_t lo = 0u, hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2u;
        if (id_index[mid].id < id) lo = mid + 1u;
        else hi = mid;
    }
    return (lo < count && id_index[lo].id == id) ? (ptrdiff_t)id_index[lo].index : -1;
}

static void opt_record_mesh_owner(
    opt_mesh_entry_t *entries,
    const opt_mesh_id_slot_t *id_index,
    size_t mesh_count,
    nmo_object_id_t mid,
    bool is_unique,
    bool is_collider,
    bool has_skin)
{
    ptrdiff_t idx = opt_find_mesh_entry(id_index, mesh_count, mid);
    if (idx < 0) return;
    entries[idx].owner_count++;
    if (is_unique) entries[idx].keep_unique = true;
    if (!is_collider) entries[idx].all_owners_collider = false;
    if (has_skin) entries[idx].has_skin = true;
}

nmo_status_t nmo_document_optimize_meshes(
    nmo_document_t *document,
    const nmo_document_optimize_options_t *options,
    nmo_document_optimize_stats_t *out_stats)
{
    if (out_stats != NULL) memset(out_stats, 0, sizeof(*out_stats));
    if (document == NULL) return NMO_ERR_INVALID_ARGUMENT;

    nmo_document_optimize_options_t opts = options != NULL
        ? *options
        : nmo_document_optimize_options_default();

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_arena_t *doc_arena = nmo_document_internal_arena(document);
    nmo_context_t *ctx = nmo_document_get_context(document);
    const nmo_type_registry_t *registry = ctx ? nmo_context_get_type_registry(ctx) : NULL;
    const nmo_type_descriptor_t *ent_type = registry
        ? nmo_type_query_find_by_class_id(registry, NMO_CID_3DENTITY)
        : NULL;
    if (!repo || !doc_arena) return NMO_ERR_INVALID_STATE;

    size_t obj_count = 0u;
    nmo_object_t **all_objs = NULL;
    NMO_RETURN_IF_ERROR(nmo_object_repository_get_all_checked(repo, &all_objs, &obj_count));
    if (obj_count == 0u) return NMO_OK;

    size_t mesh_count = 0u;
    for (size_t i = 0u; i < obj_count; ++i) {
        if (all_objs[i] && all_objs[i]->class_id == NMO_CID_MESH &&
            nmo_object_get_state(all_objs[i]) != NULL) {
            mesh_count++;
        }
    }
    if (mesh_count == 0u) return NMO_OK;

    nmo_status_t status = NMO_OK;
    nmo_object_id_t *unique_eids = NULL;
    size_t unique_eid_count = 0u;
    nmo_object_id_t *collider_eids = NULL;
    size_t collider_eid_count = 0u;
    opt_mesh_entry_t *entries = NULL;
    opt_mesh_id_slot_t *id_index = NULL;
    nmo_object_id_t *dup_ids = NULL;
    size_t *hash_table = NULL;
    nmo_document_edit_t *edit = NULL;

    status = opt_collect_group_members(
        all_objs, obj_count, opts.keep_unique_groups, opts.keep_unique_group_count,
        &unique_eids, &unique_eid_count);
    if (status != NMO_OK) goto cleanup;

    status = opt_collect_group_members(
        all_objs, obj_count, opts.collider_groups, opts.collider_group_count,
        &collider_eids, &collider_eid_count);
    if (status != NMO_OK) goto cleanup;

    entries = (opt_mesh_entry_t *)calloc(mesh_count, sizeof(*entries));
    id_index = (opt_mesh_id_slot_t *)malloc(mesh_count * sizeof(*id_index));
    if (!entries || !id_index) {
        status = NMO_ERR_NOMEM;
        goto cleanup;
    }

    size_t mi = 0u;
    for (size_t i = 0u; i < obj_count; ++i) {
        nmo_object_t *obj = all_objs[i];
        if (!obj || obj->class_id != NMO_CID_MESH) continue;
        nmo_mesh_state_t *ms = (nmo_mesh_state_t *)nmo_object_get_state(obj);
        if (!ms) continue;
        nmo_object_id_t id = nmo_object_get_id(obj);
        entries[mi].obj = obj;
        entries[mi].state = ms;
        entries[mi].id = id;
        entries[mi].all_owners_collider = (collider_eid_count > 0u);
        entries[mi].canonical_id = id;
        id_index[mi].id = id;
        id_index[mi].index = mi;
        mi++;
    }
    qsort(id_index, mesh_count, sizeof(*id_index), opt_cmp_mesh_id_slot);

    for (size_t i = 0u; i < obj_count; ++i) {
        nmo_object_t *obj = all_objs[i];
        nmo_3dentity_state_t *es = opt_get_3dentity_state(registry, ent_type, obj);
        if (!es) continue;
        nmo_object_id_t eid = nmo_object_get_id(obj);
        const bool is_unique = opt_id_set_contains(unique_eids, unique_eid_count, eid);
        const bool is_collider = opt_id_set_contains(collider_eids, collider_eid_count, eid);
        const bool has_skin = es->skin != NULL;

        nmo_object_id_t cur_mid = nmo_ref_runtime_id(&es->current_mesh);
        if (cur_mid != NMO_OBJECT_ID_NONE) {
            opt_record_mesh_owner(
                entries, id_index, mesh_count, cur_mid, is_unique, is_collider, has_skin);
        }
        for (uint32_t k = 0u; es->mesh_ids != NULL && k < es->mesh_count; ++k) {
            nmo_object_id_t mid = nmo_ref_runtime_id(&es->mesh_ids[k]);
            if (mid == NMO_OBJECT_ID_NONE || mid == cur_mid) continue;
            opt_record_mesh_owner(
                entries, id_index, mesh_count, mid, is_unique, is_collider, has_skin);
        }
    }

    for (size_t i = 0u; i < mesh_count; ++i) {
        opt_incoming_check_t chk = {
            .registry = registry,
            .ent_type = ent_type,
            .has_non_entity_ref = false,
        };
        nmo_status_t rstat = nmo_object_refs_iterate(
            document, entries[i].id, NMO_OBJECT_REFS_INCOMING, opt_incoming_visitor, &chk, NULL);
        if (rstat != NMO_OK || chk.has_non_entity_ref) {
            entries[i].has_non_entity_ref = true;
        }
        opt_mesh_entry_t *e = &entries[i];
        const nmo_beobject_state_t *be = &e->state->beobject;
        e->can_share_or_simplify = e->owner_count > 0u && !e->keep_unique &&
            !e->has_non_entity_ref && !e->has_skin && be->scripts.count == 0u &&
            be->attributes.count == 0u && be->legacy_attributes.count == 0u;
    }

    status = nmo_document_edit_begin(document, "optimize meshes", &edit);
    if (status != NMO_OK) goto cleanup;

    nmo_document_optimize_stats_t stats;
    memset(&stats, 0, sizeof(stats));
    bool any_edit = false;
    bool any_ref_edit = false;

    for (size_t i = 0u; i < mesh_count; ++i) {
        opt_mesh_entry_t *e = &entries[i];
        stats.meshes_visited++;
        if (e->has_skin) {
            uint32_t sw = nmo_mesh_optimize_count_material_switches(e->state->faces, e->state->face_count);
            stats.meshes_skipped++;
            stats.vertices_before += e->state->vertex_count;
            stats.vertices_after += e->state->vertex_count;
            stats.material_groups_before += e->state->material_group_count;
            stats.material_groups_after += e->state->material_group_count;
            stats.material_switches_before += sw;
            stats.material_switches_after += sw;
            continue;
        }

        nmo_mesh_optimize_options_t mopts = opts.mesh;
        mopts.collider_only = e->can_share_or_simplify &&
            (e->all_owners_collider || opts.mesh.collider_only);

        nmo_mesh_state_t before = *e->state;
        nmo_mesh_optimize_stats_t mstats;
        status = nmo_mesh_optimize(e->state, doc_arena, &mopts, &mstats);
        if (status != NMO_OK) {
            *e->state = before;
            goto rollback;
        }
        stats.vertices_before += mstats.vertices_before;
        stats.vertices_after += mstats.vertices_after;
        stats.material_groups_before += mstats.material_groups_before;
        stats.material_groups_after += mstats.material_groups_after;
        stats.material_switches_before += mstats.material_switches_before;
        stats.material_switches_after += mstats.material_switches_after;
        if (mstats.skipped) stats.meshes_skipped++;

        if (mstats.modified) {
            nmo_mesh_state_t after = *e->state;
            *e->state = before;
            status = nmo_document_edit_snapshot_bytes(edit, e->state, sizeof(*e->state));
            if (status == NMO_OK) {
                status = nmo_document_edit_snapshot_object_chunk(edit, e->id);
            }
            if (status != NMO_OK) goto rollback;
            *e->state = after;
            status = nmo_object_set_chunk(e->obj, NULL);
            if (status != NMO_OK) goto rollback;
            any_edit = true;
            if (mstats.material_groups_after != mstats.material_groups_before || mopts.collider_only) {
                any_ref_edit = true;
            }
            stats.meshes_modified++;
            if (mstats.normals_omitted) stats.meshes_normals_omitted++;
        }
    }

    if (opts.deduplicate_meshes && mesh_count > 1u) {
        size_t cap = nmo_mesh_optimize_table_capacity(mesh_count * 2u);
        size_t mask = cap - 1u;
        hash_table = (size_t *)calloc(cap, sizeof(size_t));
        dup_ids = (nmo_object_id_t *)malloc(mesh_count * sizeof(*dup_ids));
        if (!hash_table || !dup_ids) {
            status = NMO_ERR_NOMEM;
            goto rollback;
        }

        size_t dup_count = 0u;
        for (size_t i = 0u; i < mesh_count; ++i) {
            opt_mesh_entry_t *e = &entries[i];
            if (!e->can_share_or_simplify) {
                continue;
            }
            e->hash = nmo_mesh_content_hash(e->state);
            size_t slot = (size_t)e->hash & mask;
            for (;;) {
                size_t stored = hash_table[slot];
                if (stored == 0u) {
                    hash_table[slot] = i + 1u;
                    break;
                }
                opt_mesh_entry_t *canon = &entries[stored - 1u];
                if (canon->hash == e->hash &&
                    nmo_object_get_flags(canon->obj) == nmo_object_get_flags(e->obj) &&
                    nmo_mesh_optimize_states_equal(canon->state, e->state)) {
                    e->canonical_id = canon->id;
                    dup_ids[dup_count++] = e->id;
                    break;
                }
                slot = (slot + 1u) & mask;
            }
        }

        if (dup_count > 0u) {
            for (size_t i = 0u; i < obj_count; ++i) {
                nmo_object_t *obj = all_objs[i];
                nmo_3dentity_state_t *es = opt_get_3dentity_state(registry, ent_type, obj);
                if (!es) continue;

                bool ent_needs_edit = false;
                nmo_object_id_t cur_mid = nmo_ref_runtime_id(&es->current_mesh);
                nmo_object_id_t new_cur = cur_mid;
                if (cur_mid != NMO_OBJECT_ID_NONE) {
                    ptrdiff_t idx = opt_find_mesh_entry(id_index, mesh_count, cur_mid);
                    if (idx >= 0 && entries[idx].canonical_id != cur_mid) {
                        new_cur = entries[idx].canonical_id;
                        ent_needs_edit = true;
                    }
                }
                for (uint32_t k = 0u; es->mesh_ids != NULL && k < es->mesh_count; ++k) {
                    nmo_object_id_t mid = nmo_ref_runtime_id(&es->mesh_ids[k]);
                    if (mid == NMO_OBJECT_ID_NONE) continue;
                    ptrdiff_t idx = opt_find_mesh_entry(id_index, mesh_count, mid);
                    if (idx >= 0 && entries[idx].canonical_id != mid) {
                        ent_needs_edit = true;
                        break;
                    }
                }
                if (!ent_needs_edit) continue;

                status = nmo_document_edit_snapshot_bytes(edit, es, sizeof(*es));
                if (status == NMO_OK && es->mesh_ids != NULL && es->mesh_count > 0u) {
                    status = nmo_document_edit_snapshot_bytes(
                        edit, es->mesh_ids, (size_t)es->mesh_count * sizeof(nmo_ref_t));
                }
                if (status == NMO_OK) {
                    status = nmo_document_edit_snapshot_object_chunk(edit, nmo_object_get_id(obj));
                }
                if (status != NMO_OK) goto rollback;

                if (new_cur != cur_mid) es->current_mesh = nmo_ref_from_id(new_cur);
                for (uint32_t k = 0u; es->mesh_ids != NULL && k < es->mesh_count; ++k) {
                    nmo_object_id_t mid = nmo_ref_runtime_id(&es->mesh_ids[k]);
                    if (mid == NMO_OBJECT_ID_NONE) continue;
                    ptrdiff_t idx = opt_find_mesh_entry(id_index, mesh_count, mid);
                    if (idx >= 0 && entries[idx].canonical_id != mid) {
                        es->mesh_ids[k] = nmo_ref_from_id(entries[idx].canonical_id);
                    }
                }
                status = nmo_object_set_chunk(obj, NULL);
                if (status != NMO_OK) goto rollback;
                any_edit = true;
                any_ref_edit = true;
            }

            nmo_document_edit_mark(
                edit, NMO_DOCUMENT_EDIT_OBJECT_STATE | NMO_DOCUMENT_EDIT_REFERENCES);

            size_t destroyed = 0u;
            status = nmo_object_edit_destroy(edit, dup_ids, dup_count, 0u, &destroyed);
            if (status != NMO_OK) goto rollback;
            stats.meshes_deduplicated = destroyed;
            any_edit = true;
            any_ref_edit = true;
        }
    }

    if (any_edit) {
        nmo_document_edit_mark(
            edit,
            NMO_DOCUMENT_EDIT_OBJECT_STATE |
                (any_ref_edit ? NMO_DOCUMENT_EDIT_REFERENCES : 0u));
    }

    status = nmo_document_edit_commit(edit);
    edit = NULL;
    if (status != NMO_OK) goto cleanup;

    if (out_stats != NULL) *out_stats = stats;
    goto cleanup;

rollback:
    if (edit != NULL) {
        (void)nmo_document_edit_rollback(edit);
        edit = NULL;
    }

cleanup:
    free(hash_table);
    free(dup_ids);
    free(id_index);
    free(entries);
    free(collider_eids);
    free(unique_eids);
    return status;
}

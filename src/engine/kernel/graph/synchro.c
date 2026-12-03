/**
 * @file synchro.c
 * @brief Rendezvous and critical sections (CKSynchroObject,
 *        CKCriticalSectionObject), following CK2's CKSynchroObject.cpp.
 */

#include "../../engine_internal.h"
#include "synchro.h"
#include "engine/sdk/nmo_engine_object.h"

#include "object/builtin/nmo_synchro_schemas.h"
#include "object/nmo_ref.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

#include <stdlib.h>
#include <string.h>

typedef struct eng_synchros {
    nmo_component_id_t cid;
} eng_synchros_t;

static inline eng_synchros_t *synchros_state(const nmo_engine_t *engine)
{
    return (eng_synchros_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_SYNCHROS);
}

static void synchro_remove(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)user;
    (void)world;
    (void)id;
    eng_synchro_t *s = (eng_synchro_t *)data;
    nmo_array_dispose(&s->arrived);
    nmo_array_dispose(&s->passed);
}

size_t eng_synchro_count(const nmo_engine_t *engine)
{
    const eng_synchros_t *synchros = synchros_state(engine);
    if (synchros == NULL || synchros->cid == 0) return 0u;
    static const nmo_class_id_t classes[] = {
        NMO_CID_SYNCHRO,
        NMO_CID_CRITICALSECTION,
        NMO_CID_STATE,
    };
    size_t count = 0u;
    for (size_t i = 0; i < sizeof(classes) / sizeof(classes[0]); i++) {
        nmo_world_iter_t it;
        nmo_world_query_begin(engine->world,
                              &(nmo_world_query_desc_t){.class_id = classes[i], .derived = false},
                              &it);
        while (nmo_world_query_next(&it)) {
            for (uint32_t j = 0; j < it.count; j++) {
                if (nmo_world_get(engine->world, it.ids[j], synchros->cid) != NULL) {
                    count++;
                }
            }
        }
    }
    return count;
}

/* The saved references of `refs` (nmo_ref_t) as engine IDs, in the owner's module */
bool nmo_engine_global_state(nmo_engine_t *engine, nmo_object_id_t id, bool *active)
{
    if (engine == NULL || active == NULL) return false;
    const eng_synchro_t *state = eng_synchro(engine, id);
    if (state == NULL || !state->is_state) return false;
    *active = state->state_active;
    return true;
}

bool nmo_engine_set_global_state(nmo_engine_t *engine, nmo_object_id_t id, bool active)
{
    eng_synchro_t *state = engine != NULL ? eng_synchro(engine, id) : NULL;
    if (state == NULL || !state->is_state) return false;
    state->state_active = active;
    return true;
}

static bool synchro_load_refs(const nmo_engine_t *engine, nmo_object_id_t owner,
                              const nmo_array_t *refs, nmo_array_t *out)
{
    const nmo_ref_t *saved = (const nmo_ref_t *)refs->data;
    for (size_t i = 0; i < refs->count; i++) {
        nmo_object_id_t id = nmo_world_ref(engine->world, owner, &saved[i]);
        if (id == 0) {
            continue;
        }
        nmo_object_id_t *slot = NULL;
        if (!NMO_ARRAY_PUSH(out, engine->world_allocator, slot)) {
            return false;
        }
        *slot = id;
    }
    return true;
}

eng_synchro_t *eng_synchro(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_synchros_t *synchros = synchros_state(engine);
    if (synchros == NULL || synchros->cid == 0 || id == 0 || eng_destroyed(engine, id)) {
        return NULL;
    }
    eng_synchro_t *existing = nmo_world_get_mut(engine->world, id, synchros->cid);
    if (existing != NULL) {
        return existing;
    }
    nmo_world_row_t row;
    if (!nmo_world_resolve(engine->world, id, &row)) {
        return NULL;
    }
    const nmo_synchro_state_t *rendezvous = nmo_world_row_get(&row, NMO_CID_SYNCHRO);
    const nmo_criticalsection_state_t *section = nmo_world_row_get(&row, NMO_CID_CRITICALSECTION);
    const nmo_state_state_t *state = nmo_world_row_get(&row, NMO_CID_STATE);
    if (rendezvous == NULL && section == NULL && state == NULL) {
        return NULL;
    }
    eng_synchro_t synchro = {.id = id};
    if (state != NULL) {
        synchro.is_state = true;
        synchro.state_active = state->event_flag != 0;
    } else if (rendezvous != NULL) {
        synchro.max_waiters = rendezvous->max_waiters;
        if (!synchro_load_refs(engine, id, &rendezvous->arrived_ids, &synchro.arrived) ||
            !synchro_load_refs(engine, id, &rendezvous->passed_ids, &synchro.passed)) {
            nmo_array_dispose(&synchro.arrived);
            nmo_array_dispose(&synchro.passed);
            return NULL;
        }
    } else {
        synchro.in_section = nmo_world_ref(engine->world, id, &section->object_in_section);
    }
    eng_synchro_t *slot = nmo_world_sparse_ensure(engine->world, id, synchros->cid);
    if (slot == NULL) {
        nmo_array_dispose(&synchro.arrived);
        nmo_array_dispose(&synchro.passed);
        return NULL;
    }
    *slot = synchro;
    return slot;
}

static bool synchro_has(const nmo_object_id_t *ids, size_t count, nmo_object_id_t id)
{
    for (size_t i = 0; i < count; i++) {
        if (ids[i] == id) {
            return true;
        }
    }
    return false;
}

bool eng_rendezvous_pass(nmo_engine_t *engine, eng_synchro_t *synchro, nmo_object_id_t asker)
{
    if (synchro == NULL || asker == 0) {
        return false;
    }
    bool arrived = synchro_has(synchro->arrived.data, synchro->arrived.count, asker);
    if ((int32_t)synchro->arrived.count == synchro->max_waiters) {
        if (!arrived) {
            return false;
        }
    } else {
        if (arrived) {
            return false;
        }
        nmo_object_id_t *slot = NULL;
        if (!NMO_ARRAY_PUSH(&synchro->arrived, engine->world_allocator, slot)) {
            return false;
        }
        *slot = asker;
        if ((int32_t)synchro->arrived.count != synchro->max_waiters) {
            return false;
        }
    }
    if (!synchro_has(synchro->passed.data, synchro->passed.count, asker)) {
        nmo_object_id_t *slot = NULL;
        if (!NMO_ARRAY_PUSH(&synchro->passed, engine->world_allocator, slot)) {
            return false;
        }
        *slot = asker;
    }
    if ((int32_t)synchro->passed.count == synchro->max_waiters) {
        synchro->passed.count = 0; /* Reset */
        synchro->arrived.count = 0;
    }
    return true;
}

bool eng_critical_enter(eng_synchro_t *section, nmo_object_id_t asker)
{
    if (section == NULL || asker == 0 || section->in_section != 0) {
        return false;
    }
    section->in_section = asker;
    return true;
}

bool eng_critical_leave(eng_synchro_t *section, nmo_object_id_t asker)
{
    if (section == NULL || asker == 0 || section->in_section != asker) {
        return false;
    }
    section->in_section = 0;
    return true;
}

static size_t remove_participant(nmo_object_id_t *ids, size_t count, nmo_object_id_t id)
{
    size_t kept = 0;
    for (size_t i = 0; i < count; i++) {
        if (ids[i] != id) ids[kept++] = ids[i];
    }
    return kept;
}

static void synchros_forget_object(nmo_engine_t *engine, void *manager_state, nmo_object_id_t id)
{
    eng_synchros_t *synchros = (eng_synchros_t *)manager_state;
    if (synchros == NULL || synchros->cid == 0 || id == 0) return;
    static const nmo_class_id_t classes[] = {
        NMO_CID_SYNCHRO,
        NMO_CID_CRITICALSECTION,
    };
    for (size_t i = 0; i < sizeof(classes) / sizeof(classes[0]); i++) {
        nmo_world_iter_t it;
        nmo_world_query_begin(engine->world,
                              &(nmo_world_query_desc_t){.class_id = classes[i], .derived = false},
                              &it);
        while (nmo_world_query_next(&it)) {
            for (uint32_t j = 0; j < it.count; j++) {
                eng_synchro_t *state = nmo_world_get_mut(engine->world, it.ids[j], synchros->cid);
                if (state == NULL) continue;
                if (state->in_section == id) state->in_section = 0;
                state->arrived.count = remove_participant(state->arrived.data, state->arrived.count, id);
                state->passed.count = remove_participant(state->passed.data, state->passed.count, id);
            }
        }
    }
}

static void free_synchros(nmo_engine_t *engine, void *manager_state)
{
    (void)engine;
    (void)manager_state;
}

nmo_status_t nmo_engine_block_rendezvous(nmo_engine_block_t *block, nmo_object_id_t id,
    nmo_object_id_t target, int count_output, bool *passed)
{
    if (block == NULL || passed == NULL) return NMO_ERR_INVALID_ARGUMENT;
    eng_synchro_t *rendezvous = eng_synchro(block->engine, id);
    if (rendezvous == NULL) return NMO_ERR_NOT_FOUND;
    int32_t arrived = (int32_t)rendezvous->arrived.count;
    nmo_engine_block_set_output_value(block, count_output, &arrived, sizeof(arrived));
    rendezvous = eng_synchro(block->engine, id);
    *passed = eng_rendezvous_pass(block->engine, rendezvous, target);
    return NMO_OK;
}

nmo_status_t nmo_engine_critical_section(nmo_engine_t *engine, nmo_object_id_t id,
    nmo_object_id_t target, bool enter, bool *passed)
{
    if (engine == NULL || passed == NULL) return NMO_ERR_INVALID_ARGUMENT;
    eng_synchro_t *section = eng_synchro(engine, id);
    if (section == NULL) return NMO_ERR_NOT_FOUND;
    *passed = enter ? eng_critical_enter(section, target) : eng_critical_leave(section, target);
    return NMO_OK;
}

static void synchros_reset_level(nmo_engine_t *engine, void *manager_state)
{
    eng_synchros_t *synchros = (eng_synchros_t *)manager_state;
    static const nmo_class_id_t classes[] = {
        NMO_CID_SYNCHRO,
        NMO_CID_CRITICALSECTION,
        NMO_CID_STATE,
    };
    for (size_t i = 0; i < sizeof(classes) / sizeof(classes[0]); i++) {
        nmo_class_id_t cls = classes[i];
        nmo_world_iter_t it;
        nmo_world_query_begin(engine->world,
                              &(nmo_world_query_desc_t){.class_id = cls, .derived = false}, &it);
        while (nmo_world_query_next(&it)) {
            for (uint32_t j = 0; j < it.count; j++) {
                nmo_object_id_t id = it.ids[j];
                nmo_world_row_t row = nmo_world_iter_row(&it, j);
                if (cls == NMO_CID_SYNCHRO) {
                    nmo_synchro_state_t *saved = nmo_world_row_get(&row, NMO_CID_SYNCHRO);
                    if (saved != NULL) {
                        saved->arrived_ids.count = 0;
                        saved->passed_ids.count = 0;
                    }
                } else if (cls == NMO_CID_CRITICALSECTION) {
                    nmo_criticalsection_state_t *saved =
                        nmo_world_row_get(&row, NMO_CID_CRITICALSECTION);
                    if (saved != NULL) saved->object_in_section = nmo_ref_from_id(0);
                } else {
                    nmo_state_state_t *saved = nmo_world_row_get(&row, NMO_CID_STATE);
                    if (saved != NULL) saved->event_flag = 0;
                }
                eng_synchro_t *cached = synchros->cid != 0
                    ? nmo_world_get_mut(engine->world, id, synchros->cid)
                    : NULL;
                if (cached != NULL) {
                    cached->arrived.count = 0;
                    cached->passed.count = 0;
                    cached->in_section = 0;
                    cached->state_active = false;
                }
            }
        }
    }
}

static void synchros_init(nmo_engine_t *engine, void *manager_state)
{
    eng_synchros_t *synchros = (eng_synchros_t *)manager_state;
    const nmo_component_desc_t desc = {
        .kind = NMO_COMPONENT_SPARSE,
        .size = sizeof(eng_synchro_t),
        .align = _Alignof(eng_synchro_t),
        .hooks = {.user = engine, .remove = synchro_remove},
    };
    (void)nmo_world_register_component(engine->world, &desc, &synchros->cid);
}

static const eng_engine_hooks_t synchros_engine_hooks = {
    .order = ENG_STAGE_SYNCHRO,
    .forget_object = synchros_forget_object,
    .reset_level = synchros_reset_level,
};

static const eng_synchro_t *synchro_find_readonly(const nmo_engine_t *engine, nmo_object_id_t id)
{
    const eng_synchros_t *synchros = synchros_state(engine);
    if (synchros == NULL || synchros->cid == 0u || id == 0u) {
        return NULL;
    }
    return (const eng_synchro_t *)nmo_world_get(engine->world, id, synchros->cid);
}

static nmo_status_t synchro_export_state(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    void *exported_state,
    const eng_export_context_t *ctx)
{
    (void)class_id;
    const eng_synchro_t *s = synchro_find_readonly(engine, id);
    if (s == NULL) {
        return NMO_OK;
    }

    nmo_synchro_state_t *dst = (nmo_synchro_state_t *)exported_state;
    dst->max_waiters = s->max_waiters;
    nmo_status_t st = eng_export_map_ref_array(
        NMO_ARRAY_DATA(nmo_object_id_t, &s->arrived), s->arrived.count, &dst->arrived_ids, ctx);
    if (st != NMO_OK) {
        return st;
    }
    return eng_export_map_ref_array(
        NMO_ARRAY_DATA(nmo_object_id_t, &s->passed), s->passed.count, &dst->passed_ids, ctx);
}

static nmo_status_t criticalsection_export_state(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    void *exported_state,
    const eng_export_context_t *ctx)
{
    (void)class_id;
    const eng_synchro_t *s = synchro_find_readonly(engine, id);
    if (s == NULL) {
        return NMO_OK;
    }

    nmo_criticalsection_state_t *dst = (nmo_criticalsection_state_t *)exported_state;
    nmo_object_id_t mapped =
        s->in_section != 0u ? ctx->map_id(ctx->user, s->in_section) : NMO_OBJECT_ID_NONE;
    dst->object_in_section = nmo_ref_from_id(mapped);
    return NMO_OK;
}

static nmo_status_t state_export_state(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    void *exported_state,
    const eng_export_context_t *ctx)
{
    (void)class_id;
    (void)ctx;
    const eng_synchro_t *s = synchro_find_readonly(engine, id);
    if (s == NULL || !s->is_state) {
        return NMO_OK;
    }

    nmo_state_state_t *dst = (nmo_state_state_t *)exported_state;
    dst->event_flag = s->state_active ? 1 : 0;
    return NMO_OK;
}

const eng_manager_desc_t eng_synchros_desc = {
    .name = "synchros",
    .state_size = sizeof(eng_synchros_t),
    .slot = ENG_MANAGER_SLOT_SYNCHROS,
    .init = synchros_init,
    .engine_hooks = &synchros_engine_hooks,
    .destroy = free_synchros,
};

const eng_object_kind_t eng_synchro_kind = {
    .name = "synchro",
    .class_id = NMO_CID_SYNCHRO,
    .export_state = synchro_export_state,
};

const eng_object_kind_t eng_criticalsection_kind = {
    .name = "critical section",
    .class_id = NMO_CID_CRITICALSECTION,
    .export_state = criticalsection_export_state,
};

const eng_object_kind_t eng_state_kind = {
    .name = "state",
    .class_id = NMO_CID_STATE,
    .export_state = state_export_state,
};

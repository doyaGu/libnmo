#include "../../engine_internal.h"
#include "visibility.h"
#include "object/nmo_class_ids.h"
#include "engine/sdk/nmo_engine_portal.h"
#include "object/builtin/nmo_place_schemas.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

typedef struct eng_portals {
    nmo_component_id_t cid;
} eng_portals_t;

static inline eng_portals_t *portals_state(const nmo_engine_t *engine)
{
    return (eng_portals_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_PORTALS);
}

static void portal_remove(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)user;
    (void)world;
    (void)id;
    eng_place_portals_t *place = (eng_place_portals_t *)data;
    nmo_array_dispose(&place->links);
    place->viewport = (nmo_rect_t){0};
}

static eng_place_portals_t *place_portals_find(const nmo_engine_t *engine, nmo_object_id_t place)
{
    const eng_portals_t *portals = portals_state(engine);
    return portals != NULL && portals->cid != 0 && place != 0
        ? (eng_place_portals_t *)nmo_world_get(engine->world, place, portals->cid)
        : NULL;
}

static const nmo_place_state_t *place_state(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return eng_entity_index(engine,id) >= 0 ? nmo_world_get(engine->world, id, NMO_CID_PLACE) : NULL;
}

bool nmo_engine_portal_mark(nmo_engine_t *engine, nmo_object_id_t entity)
{
    int32_t index = engine != NULL ? eng_entity_index(engine, entity) : -1;
    if (index < 0) return false;
    eng_entity_at(engine, index)->entity_flags |= CK_3DENTITY_PORTAL;
    return true;
}

bool nmo_engine_portal_link(nmo_engine_t *engine, nmo_object_id_t first,
                            nmo_object_id_t second, nmo_object_id_t portal)
{
    return engine != NULL && eng_place_add_portal(engine, first, second, portal);
}

bool nmo_engine_portal_fit(nmo_engine_t *engine, nmo_object_id_t portal,
                           nmo_object_id_t first, nmo_object_id_t second)
{
    int32_t index = engine != NULL ? eng_entity_index(engine, portal) : -1;
    eng_matrix_t matrix;
    if (index < 0 || !eng_place_best_fit(engine, first, second, &matrix)) return false;
    eng_entity_set_world_matrix(engine, index, &matrix, false);
    return true;
}

const eng_portal_list_t *eng_place_portals(nmo_engine_t *engine, nmo_object_id_t place)
{
    eng_portals_t *portals = portals_state(engine);
    const nmo_place_state_t *state = place_state(engine,place);
    if (portals == NULL || portals->cid == 0 || state == NULL) return NULL;
    eng_place_portals_t *existing = nmo_world_get_mut(engine->world, place, portals->cid);
    if (existing != NULL) return &existing->links;
    eng_portal_list_t links = {0};
    if (!NMO_ARRAY_RESERVE(eng_portal_link_t, &links, state->portals.count, engine->world_allocator)) return NULL;
    const nmo_place_portal_entry_t *saved = state->portals.data;
    for (size_t i = 0; i < state->portals.count; i++) {
        eng_portal_link_t link = {nmo_ref_runtime_id(&saved[i].place),nmo_ref_runtime_id(&saved[i].portal)};
        if (place_state(engine,link.place) != NULL && (link.portal == 0 || eng_entity_index(engine,link.portal) >= 0)) NMO_ARRAY_DATA(eng_portal_link_t, &links)[links.count++] = link;
    }
    eng_place_portals_t *entry = nmo_world_sparse_ensure(engine->world, place, portals->cid);
    if (entry == NULL) { nmo_array_dispose(&links); return NULL; }
    *entry = (eng_place_portals_t){.id = place,.links = links}; return &entry->links;
}

nmo_rect_t eng_place_viewport_clip(const nmo_engine_t *engine, nmo_object_id_t place)
{
    const eng_place_portals_t *entry = place_portals_find(engine, place);
    return entry != NULL ? entry->viewport : (nmo_rect_t){0};
}

void eng_place_set_viewport_clip(nmo_engine_t *engine, nmo_object_id_t place, nmo_rect_t rect)
{
    eng_portals_t *portals = portals_state(engine);
    if (portals != NULL && eng_place_portals(engine,place) != NULL) {
        eng_place_portals_t *entry = nmo_world_get_mut(engine->world, place, portals->cid);
        if (entry != NULL) entry->viewport = rect;
    }
}

bool eng_place_add_portal(nmo_engine_t *engine, nmo_object_id_t from, nmo_object_id_t to, nmo_object_id_t portal)
{
    eng_portals_t *portals = portals_state(engine);
    if (portals == NULL || portals->cid == 0 || from == to || (portal != 0 && (eng_entity_index(engine,portal) < 0 || (eng_entity_at(engine, eng_entity_index(engine,portal))->entity_flags & CK_3DENTITY_PORTAL) == 0))) return false;
    if (eng_place_portals(engine,from) == NULL || eng_place_portals(engine,to) == NULL) return false;
    eng_place_portals_t *pa = nmo_world_get_mut(engine->world, from, portals->cid);
    eng_place_portals_t *pb = nmo_world_get_mut(engine->world, to, portals->cid);
    if (pa == NULL || pb == NULL) return false;
    eng_portal_list_t *a = &pa->links, *b = &pb->links;
    const eng_portal_link_t *a_links = NMO_ARRAY_DATA(eng_portal_link_t, a);
    for (size_t i = 0; i < a->count; i++) if (a_links[i].place == to && (a_links[i].portal == 0 || a_links[i].portal == portal)) return true;
    if (!NMO_ARRAY_RESERVE(eng_portal_link_t, a, a->count+1, engine->world_allocator) || !NMO_ARRAY_RESERVE(eng_portal_link_t, b, b->count+1, engine->world_allocator)) return false;
    NMO_ARRAY_DATA(eng_portal_link_t, a)[a->count++] = (eng_portal_link_t){to,portal};
    NMO_ARRAY_DATA(eng_portal_link_t, b)[b->count++] = (eng_portal_link_t){from,portal}; /* Native code appends even to an asymmetric loaded list. */
    return true;
}

void eng_copy_place_portals(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target,
    const nmo_object_id_t *originals, const nmo_object_id_t *copies, size_t count, bool include)
{
    eng_portals_t *portals = portals_state(engine);
    const eng_portal_list_t *links = eng_place_portals(engine,source);
    if (portals == NULL || links == NULL) return;
    eng_portal_list_t saved = {0};
    if (include) {
        if (!NMO_ARRAY_RESERVE(eng_portal_link_t, &saved, links->count, engine->world_allocator)) return;
        const eng_portal_link_t *src_links = NMO_ARRAY_DATA(eng_portal_link_t, links);
        eng_portal_link_t *dst_links = NMO_ARRAY_DATA(eng_portal_link_t, &saved);
        for (size_t i = 0; i < links->count; i++) {
            eng_portal_link_t link = src_links[i];
            for (size_t j = 0; j < count; j++) { if (link.place == originals[j]) link.place = copies[j]; if (link.portal == originals[j]) link.portal = copies[j]; }
            dst_links[saved.count++] = link;
        }
    }
    if (eng_place_portals(engine,target) == NULL) { nmo_array_dispose(&saved); return; }
    eng_place_portals_t *entry = nmo_world_get_mut(engine->world, target, portals->cid);
    if (entry == NULL) { nmo_array_dispose(&saved); return; }
    eng_portal_list_t *copy = &entry->links;
    nmo_array_dispose(copy); *copy = saved;
}

static void portals_forget_object(nmo_engine_t *engine, void *manager_state, nmo_object_id_t id)
{
    eng_portals_t *portals = (eng_portals_t *)manager_state;
    if (portals == NULL || portals->cid == 0 || id == 0) return;
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world,
                          &(nmo_world_query_desc_t){.class_id = NMO_CID_PLACE, .derived = true},
                          &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            nmo_object_id_t pid = it.ids[i];
            if (pid == id) continue;
            eng_place_portals_t *place = nmo_world_get_mut(engine->world, pid, portals->cid);
            if (place == NULL) continue;
            size_t kept = 0;
            for (size_t j = 0; j < place->links.count; j++) {
                if (NMO_ARRAY_DATA(eng_portal_link_t, &place->links)[j].place != id && NMO_ARRAY_DATA(eng_portal_link_t, &place->links)[j].portal != id) {
                    NMO_ARRAY_DATA(eng_portal_link_t, &place->links)[kept++] = NMO_ARRAY_DATA(eng_portal_link_t, &place->links)[j];
                }
            }
            place->links.count = kept;
        }
    }
}

static void free_portals(nmo_engine_t *engine, void *manager_state)
{
    (void)engine;
    (void)manager_state;
}

/* The copy state of a place's portals (its kind's copy) */
static nmo_status_t portals_copy_state(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy,
                                      const eng_copy_t *set)
{
    eng_copy_place_portals(engine, original, copy, set->originals, set->copies, set->count,
                           (eng_copy_class_dependencies(set, NMO_CID_PLACE) & 1u) != 0);
    return NMO_OK;
}

static void portals_init(nmo_engine_t *engine, void *manager_state)
{
    eng_portals_t *portals = (eng_portals_t *)manager_state;
    const nmo_component_desc_t desc = {
        .kind = NMO_COMPONENT_SPARSE,
        .size = sizeof(eng_place_portals_t),
        .align = _Alignof(eng_place_portals_t),
        .hooks = {.user = engine, .remove = portal_remove},
    };
    (void)nmo_world_register_component(engine->world, &desc, &portals->cid);
}

static const eng_engine_hooks_t portals_engine_hooks = {
    .order = ENG_STAGE_PORTAL,
    .forget_object = portals_forget_object,
};

const eng_manager_desc_t eng_portals_desc = {
    .name = "portals",
    .state_size = sizeof(eng_portals_t),
    .slot = ENG_MANAGER_SLOT_PORTALS,
    .engine_hooks = &portals_engine_hooks,
    .destroy = free_portals,
    .init = portals_init,
};

/* RCKPlace::PrepareDependencies: its portals */
static void place_prepare_dependencies(nmo_engine_t *engine, eng_copy_prepare_t *prepare,
                                       nmo_object_id_t id, nmo_class_id_t class_id)
{
    (void)class_id;
    if ((eng_copy_prepare_dependencies(prepare, NMO_CID_PLACE) & 1u) == 0) return;
    for (size_t i = 0; ; i++) {
        const eng_portal_list_t *links = eng_place_portals(engine, id);
        if (links == NULL || i >= links->count) break;
        eng_copy_prepare_object(prepare, NMO_ARRAY_DATA(eng_portal_link_t, links)[i].portal);
    }
}

static nmo_status_t place_export_state(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    void *exported_state,
    const eng_export_context_t *ctx)
{
    (void)class_id;
    const eng_place_portals_t *pp = place_portals_find(engine, id);
    if (pp == NULL) {
        return NMO_OK;
    }

    nmo_place_state_t *dst = (nmo_place_state_t *)exported_state;
    const eng_portal_link_t *links = NMO_ARRAY_DATA(eng_portal_link_t, &pp->links);
    size_t kept = 0u;
    for (size_t i = 0u; i < pp->links.count; ++i) {
        if (links[i].place != 0u && ctx->map_id(ctx->user, links[i].place) != 0u &&
            (links[i].portal == 0u || ctx->map_id(ctx->user, links[i].portal) != 0u)) {
            kept++;
        }
    }

    nmo_status_t st = nmo_array_resize(&dst->portals, kept);
    if (st != NMO_OK) {
        return st;
    }
    nmo_place_portal_entry_t *out_portals =
        NMO_ARRAY_DATA(nmo_place_portal_entry_t, &dst->portals);
    size_t write_idx = 0u;
    for (size_t i = 0u; i < pp->links.count; ++i) {
        nmo_object_id_t mapped_place =
            links[i].place != 0u ? ctx->map_id(ctx->user, links[i].place) : 0u;
        nmo_object_id_t mapped_portal =
            links[i].portal != 0u ? ctx->map_id(ctx->user, links[i].portal) : 0u;
        if (mapped_place == 0u || (links[i].portal != 0u && mapped_portal == 0u)) {
            continue;
        }
        out_portals[write_idx++] = (nmo_place_portal_entry_t){
            .place = nmo_ref_from_id(mapped_place),
            .portal = nmo_ref_from_id(mapped_portal),
        };
    }
    dst->has_portals = kept > 0u ? 1u : 0u;
    return NMO_OK;
}

static void place_export_dependencies(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const eng_export_dep_collector_t *deps)
{
    (void)class_id;
    if ((deps->class_mask(deps->user, NMO_CID_PLACE) & 1u) == 0u) {
        return;
    }
    const eng_place_portals_t *pp = place_portals_find(engine, id);
    if (pp != NULL) {
        const eng_portal_link_t *links = NMO_ARRAY_DATA(eng_portal_link_t, &pp->links);
        for (size_t i = 0u; i < pp->links.count; ++i) {
            deps->add_id(deps->user, links[i].portal);
        }
        return;
    }
    const nmo_place_state_t *state = place_state(engine, id);
    if (state != NULL) {
        const nmo_place_portal_entry_t *saved =
            NMO_ARRAY_DATA(nmo_place_portal_entry_t, &state->portals);
        for (size_t i = 0u; i < state->portals.count; ++i) {
            deps->add_ref(deps->user, &saved[i].portal);
        }
    }
}

const eng_object_kind_t eng_place_kind = {
    .name = "place",
    .class_id = NMO_CID_PLACE,
    .prepare_dependencies = place_prepare_dependencies,
    .copy = portals_copy_state,
    .export_state = place_export_state,
    .export_dependencies = place_export_dependencies,
};

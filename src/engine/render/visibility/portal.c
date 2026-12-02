#include "../../engine_internal.h"
#include "visibility.h"
#include "object/nmo_class_ids.h"
#include "engine/sdk/nmo_engine_portal.h"
#include "object/builtin/nmo_place_schemas.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

typedef struct eng_portals {
    ENG_VEC(eng_place_portals_t) places;
    eng_map_t map;
} eng_portals_t;

static inline eng_portals_t *portals_state(const nmo_engine_t *engine)
{
    return (eng_portals_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_PORTALS);
}

static const nmo_place_state_t *place_state(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return eng_entity_index(engine,id) >= 0 ? nmo_world_get(engine->world, id, NMO_CID_PLACE) : NULL;
}

bool nmo_engine_portal_mark(nmo_engine_t *engine, nmo_object_id_t entity)
{
    int32_t index = engine != NULL ? eng_entity_index(engine, entity) : -1;
    if (index < 0) return false;
    engine->entities.data[index].entity_flags |= CK_3DENTITY_PORTAL;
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
    if (portals == NULL || state == NULL) return NULL;
    int32_t index = eng_map_get(&portals->map,place);
    if (index >= 0) return &portals->places.data[index].links;
    eng_portal_list_t links = {0};
    if (!ENG_RUNTIME_RESERVE(engine, links, state->portals.count)) return NULL;
    const nmo_place_portal_entry_t *saved = state->portals.data;
    for (size_t i = 0; i < state->portals.count; i++) {
        eng_portal_link_t link = {nmo_ref_runtime_id(&saved[i].place),nmo_ref_runtime_id(&saved[i].portal)};
        if (place_state(engine,link.place) != NULL && (link.portal == 0 || eng_entity_index(engine,link.portal) >= 0)) links.data[links.count++] = link;
    }
    eng_place_portals_t *entry = NULL; index = (int32_t)portals->places.count;
    if (!ENG_RUNTIME_PUSH(engine, portals->places,entry)) { eng_storage_free(engine->world_allocator, links.data); return NULL; }
    if (!eng_map_put(&portals->map,place,index)) { portals->places.count--; eng_storage_free(engine->world_allocator, links.data); return NULL; }
    *entry = (eng_place_portals_t){.id = place,.links = links}; return &entry->links;
}

nmo_rect_t eng_place_viewport_clip(const nmo_engine_t *engine, nmo_object_id_t place)
{
    const eng_portals_t *portals = portals_state(engine);
    if (portals == NULL) return (nmo_rect_t){0};
    int32_t index = eng_map_get(&portals->map,place);
    return index >= 0 ? portals->places.data[index].viewport : (nmo_rect_t){0};
}

void eng_place_set_viewport_clip(nmo_engine_t *engine, nmo_object_id_t place, nmo_rect_t rect)
{
    eng_portals_t *portals = portals_state(engine);
    if (portals != NULL && eng_place_portals(engine,place) != NULL) portals->places.data[eng_map_get(&portals->map,place)].viewport = rect;
}

bool eng_place_add_portal(nmo_engine_t *engine, nmo_object_id_t from, nmo_object_id_t to, nmo_object_id_t portal)
{
    eng_portals_t *portals = portals_state(engine);
    if (portals == NULL || from == to || (portal != 0 && (eng_entity_index(engine,portal) < 0 || (engine->entities.data[eng_entity_index(engine,portal)].entity_flags & CK_3DENTITY_PORTAL) == 0))) return false;
    if (eng_place_portals(engine,from) == NULL || eng_place_portals(engine,to) == NULL) return false;
    eng_portal_list_t *a = &portals->places.data[eng_map_get(&portals->map,from)].links, *b = &portals->places.data[eng_map_get(&portals->map,to)].links;
    for (size_t i = 0; i < a->count; i++) if (a->data[i].place == to && (a->data[i].portal == 0 || a->data[i].portal == portal)) return true;
    if (!ENG_RUNTIME_RESERVE(engine, *a, a->count+1) || !ENG_RUNTIME_RESERVE(engine, *b, b->count+1)) return false;
    a->data[a->count++] = (eng_portal_link_t){to,portal};
    b->data[b->count++] = (eng_portal_link_t){from,portal}; /* Native code appends even to an asymmetric loaded list. */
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
        if (!ENG_RUNTIME_RESERVE(engine, saved, links->count)) return;
        for (size_t i = 0; i < links->count; i++) {
            eng_portal_link_t link = links->data[i];
            for (size_t j = 0; j < count; j++) { if (link.place == originals[j]) link.place = copies[j]; if (link.portal == originals[j]) link.portal = copies[j]; }
            saved.data[saved.count++] = link;
        }
    }
    if (eng_place_portals(engine,target) == NULL) { eng_storage_free(engine->world_allocator, saved.data); return; }
    eng_portal_list_t *copy = &portals->places.data[eng_map_get(&portals->map,target)].links;
    eng_storage_free(engine->world_allocator, copy->data); *copy = saved;
}

static void portals_forget_object(nmo_engine_t *engine, void *manager_state, nmo_object_id_t id)
{
    (void)engine;
    eng_portals_t *portals = (eng_portals_t *)manager_state;
    if (portals == NULL || id == 0) return;
    for (size_t i = 0; i < portals->places.count; i++) {
        eng_place_portals_t *place = &portals->places.data[i];
        if (place->id == id) continue;
        size_t kept = 0;
        for (size_t j = 0; j < place->links.count; j++) if (place->links.data[j].place != id && place->links.data[j].portal != id) place->links.data[kept++] = place->links.data[j];
        place->links.count = kept;
    }
}

static void free_portals(nmo_engine_t *engine, void *manager_state)
{
    eng_portals_t *portals = (eng_portals_t *)manager_state;
    if (portals == NULL) return;
    for (size_t i = 0; i < portals->places.count; i++) eng_storage_free(engine->world_allocator, portals->places.data[i].links.data);
    eng_storage_free(engine->world_allocator, portals->places.data); eng_map_release(&portals->map);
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
    portals->map.allocator = engine->world_allocator;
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
        eng_copy_prepare_object(prepare, links->data[i].portal);
    }
}

/* A destroyed place's portals and viewport clip go */
static void place_pre_delete(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_portals_t *portals = portals_state(engine);
    if (portals == NULL) return;
    for (size_t i = 0; i < portals->places.count; i++) {
        eng_place_portals_t *place = &portals->places.data[i];
        if (place->id != id) continue;
        eng_storage_free(engine->world_allocator, place->links.data);
        place->links = (eng_portal_list_t){0};
        place->viewport = (nmo_rect_t){0};
    }
}

const eng_object_kind_t eng_place_kind = {
    .name = "place",
    .class_id = NMO_CID_PLACE,
    .prepare_dependencies = place_prepare_dependencies,
    .pre_delete = place_pre_delete,
    .copy = portals_copy_state,
};

#include "../../engine_internal.h"
#include "visibility.h"
#include "../context/context.h"
#include "../view/view.h"
#include "../../objects/mesh/mesh.h"
#include "engine/sdk/nmo_engine_portal.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"

#include <math.h>

typedef struct portal_visit {
    nmo_object_id_t place, from;
    size_t level, link;
    nmo_rect_t extents;
    bool entered;
} portal_visit_t;
typedef struct portal_manager {
    bool active;
    int32_t depth;
    nmo_object_id_t behavior, cameras, trans_group;
    const nmo_engine_portal_callbacks_t *callbacks;
    nmo_array_t /* nmo_object_id_t */ places, path, current, rendered, trans;
    nmo_array_t /* portal_visit_t */ visits;
    eng_matrix_t projection;
} portal_manager_t;

static void reset(nmo_engine_t *engine, void *data);
static void destroy(nmo_engine_t *engine, void *data);
static void render(nmo_engine_t *engine, void *data, eng_render_stage_t stage, const eng_render_args_t *args);
static const eng_manager_desc_t portal_manager = {.name = "Portals Manager",.state_size = sizeof(portal_manager_t),.slot = ENG_MANAGER_SLOT_PORTAL_VISIBILITY,.reset = reset,.destroy = destroy,.render = render};

static bool contains(const nmo_array_t *ids, nmo_object_id_t id)
{
    const nmo_object_id_t *items = NMO_ARRAY_DATA(nmo_object_id_t, ids);
    for (size_t i = 0; i < ids->count; i++) if (items[i] == id) return true;
    return false;
}

static void append(nmo_allocator_t *allocator, nmo_array_t *ids, nmo_object_id_t id, bool unique)
{
    if (unique && contains(ids,id)) return;
    nmo_object_id_t *slot = NULL; if (NMO_ARRAY_PUSH(ids, allocator, slot)) *slot = id;
}

static void collect_places(nmo_engine_t *engine, nmo_allocator_t *allocator, nmo_array_t *ids)
{
    ids->count = 0;
    for (size_t i = 0; i < eng_entity_count(engine); i++) {
        nmo_object_id_t id = eng_entity_at(engine, i)->id;
        if (!eng_entity_at(engine, i)->destroyed && nmo_world_class(engine->world, id) == NMO_CID_PLACE) append(allocator, ids,id,false);
    }
}

static bool connected(nmo_engine_t *engine, nmo_object_id_t place)
{
    const eng_portal_list_t *links = eng_place_portals(engine,place); return links != NULL && links->count != 0;
}

static nmo_object_id_t group(nmo_engine_t *engine, nmo_object_id_t id)
{
    return !eng_destroyed(engine, id) && nmo_world_class(engine->world, id) == NMO_CID_GROUP ? id : 0;
}

static void show_group(nmo_engine_t *engine, nmo_object_id_t id, int show)
{
    int32_t count = nmo_engine_group_count(engine,id);
    for (int32_t i = 0; i < count; i++) eng_show(engine,nmo_engine_group_object(engine,id,i),show);
}

static bool bounds(nmo_engine_t *engine, nmo_object_id_t id, eng_vector_t *min, eng_vector_t *max)
{
    return eng_entity_hierarchical_box(engine,eng_entity_index(engine,id),min,max);
}

static bool overlap(eng_vector_t a, eng_vector_t b, eng_vector_t c, eng_vector_t d)
{
    return a.x <= d.x && c.x <= b.x && a.y <= d.y && c.y <= b.y && a.z <= d.z && c.z <= b.z;
}

static bool clip(nmo_rect_t *rect, nmo_rect_t through)
{
    if (!(rect->left < through.right && rect->right >= through.left && rect->top < through.bottom && rect->bottom >= through.top)) return false;
    rect->left = fmaxf(rect->left,through.left); rect->right = fminf(rect->right,through.right);
    rect->top = fmaxf(rect->top,through.top); rect->bottom = fminf(rect->bottom,through.bottom); return true;
}

/* Mutating a Collection does not call DataChanged; the native manager only
 * notifies Current Places and Rendered Places, once after each camera. */
static void output(nmo_engine_t *engine, portal_manager_t *manager,
                   nmo_engine_portal_output_t which, const nmo_array_t *ids, bool notify)
{
    if (manager->callbacks == NULL || manager->callbacks->write_places == NULL) return;
    int32_t index = eng_map_get(&engine->node_map,manager->behavior);
    if (index < 0 || eng_destroyed(engine, manager->behavior)) return;
    nmo_engine_block_t block = {engine, index};
    manager->callbacks->write_places(&block, which,
        NMO_ARRAY_DATA(nmo_object_id_t, ids), ids->count, notify);
}

static void show_trans(nmo_engine_t *engine, portal_manager_t *manager, nmo_object_id_t place, nmo_rect_t extents)
{
    eng_vector_t min, max; if (!bounds(engine,place,&min,&max)) return;
    int32_t count = nmo_engine_group_count(engine,manager->trans_group);
    for (int32_t i = 0; i < count; i++) {
        nmo_object_id_t id = nmo_engine_group_object(engine,manager->trans_group,i); eng_vector_t low, high; nmo_rect_t screen;
        if (nmo_engine_object_is_visible(engine,id) || !bounds(engine,id,&low,&high) || !overlap(min,max,low,high)) continue;
        if (eng_project_box(&manager->projection,&low,&high,&screen) && clip(&screen,extents)) { eng_show(engine,id,1); append(engine->world_allocator, &manager->trans,id,false); }
    }
}

static void visit(nmo_engine_t *engine, portal_manager_t *manager, nmo_object_id_t root)
{
    portal_visit_t *slot = NULL; manager->visits.count = 0;
    if (!NMO_ARRAY_PUSH(&manager->visits, engine->world_allocator, slot)) return;
    *slot = (portal_visit_t){.place = root,.extents = {0,0,1,1}};
    while (manager->visits.count != 0) {
        portal_visit_t *current = &NMO_ARRAY_DATA(portal_visit_t, &manager->visits)[manager->visits.count-1];
        if (!current->entered) {
            if (contains(&manager->path,current->place)) { manager->visits.count--; continue; }
            current->from = manager->path.count != 0 ? NMO_ARRAY_DATA(nmo_object_id_t, &manager->path)[manager->path.count-1] : 0;
            size_t before = manager->path.count; append(engine->world_allocator, &manager->path,current->place,false);
            if (manager->path.count == before) { manager->visits.count--; continue; }
            if (manager->cameras == 0) {
                nmo_rect_t rect = eng_place_viewport_clip(engine,current->place);
                if (rect.left == rect.right || rect.top == rect.bottom) rect = current->extents;
                else { rect.left = fminf(rect.left,current->extents.left); rect.top = fminf(rect.top,current->extents.top); rect.right = fmaxf(rect.right,current->extents.right); rect.bottom = fmaxf(rect.bottom,current->extents.bottom); }
                eng_place_set_viewport_clip(engine,current->place,rect);
            }
            eng_show(engine,current->place,1); append(engine->world_allocator, &manager->rendered,current->place,true); show_trans(engine,manager,current->place,current->extents);
            if (manager->depth > 0 && current->level == (size_t)manager->depth-1) {
                manager->visits.count--; continue; /* Original DLL leaves this place on the caller stack. */
            }
            current->entered = true;
        }
        const eng_portal_list_t *links = eng_place_portals(engine,current->place);
        if (links == NULL || current->link >= links->count) { manager->visits.count--; if (manager->path.count != 0) manager->path.count--; continue; }
        eng_portal_link_t link = NMO_ARRAY_DATA(eng_portal_link_t, links)[current->link++];
        if (link.place == current->from || eng_entity_index(engine,link.place) < 0) continue;
        nmo_rect_t extents = current->extents;
        if (link.portal != 0) {
            int32_t entity = eng_entity_index(engine,link.portal);
            if (entity < 0 || !nmo_engine_object_is_active(engine,link.portal) || !eng_in_scene(engine,link.portal)) continue;
            eng_vector_t min = {-1,-1,-1}, max = {1,1,1};
            if (eng_entity_has_mesh(engine,entity)) eng_entity_local_box(engine,entity,&min,&max);
            eng_matrix_t projection; eng_matrix_multiply4(&projection,&manager->projection,&eng_entity_at(engine, entity)->world);
            if (!eng_project_box(&projection,&min,&max,&extents) || !clip(&extents,current->extents)) continue;
        }
        size_t level = current->level+1;
        if (NMO_ARRAY_PUSH(&manager->visits, engine->world_allocator, slot)) *slot = (portal_visit_t){.place = link.place,.level = level,.extents = extents};
    }
}

static void camera(nmo_engine_t *engine, portal_manager_t *manager, nmo_object_id_t id)
{
    eng_vector_t origin; if (!eng_camera_view_projection(engine,id,&manager->projection,&origin)) return;
    bool inside = false;
    for (size_t i = 0; i < manager->places.count; i++) {
        nmo_object_id_t place = NMO_ARRAY_DATA(nmo_object_id_t, &manager->places)[i]; eng_vector_t min, max;
        if (!connected(engine,place) || !bounds(engine,place,&min,&max)) continue;
        if (origin.x >= min.x && origin.x <= max.x && origin.y >= min.y && origin.y <= max.y && origin.z >= min.z && origin.z <= max.z) {
            append(engine->world_allocator, &manager->current,place,false); inside = true; visit(engine,manager,place);
        }
    }
    if (!inside) {
        for (size_t i = 0; i < manager->places.count; i++) if (connected(engine,NMO_ARRAY_DATA(nmo_object_id_t, &manager->places)[i])) { eng_show(engine,NMO_ARRAY_DATA(nmo_object_id_t, &manager->places)[i],1); append(engine->world_allocator, &manager->rendered,NMO_ARRAY_DATA(nmo_object_id_t, &manager->places)[i],false); }
        int32_t count = nmo_engine_group_count(engine,manager->trans_group);
        for (int32_t i = 0; i < count; i++) { nmo_object_id_t object = nmo_engine_group_object(engine,manager->trans_group,i); eng_show(engine,object,1); append(engine->world_allocator, &manager->trans,object,false); }
    }
    output(engine,manager,NMO_ENGINE_PORTAL_OUTPUT_CURRENT,&manager->current,true);
    output(engine,manager,NMO_ENGINE_PORTAL_OUTPUT_RENDERED,&manager->rendered,true);
    output(engine,manager,NMO_ENGINE_PORTAL_OUTPUT_TRANSPARENT,&manager->trans,false);
}

static void render(nmo_engine_t *engine, void *data, eng_render_stage_t stage, const eng_render_args_t *args)
{
    (void)args; portal_manager_t *manager = data;
    if (stage != ENG_RENDER_PREPARE || !manager->active || !engine->started) return;
    manager->current.count = manager->rendered.count = manager->trans.count = manager->path.count = 0;
    for (int i = 0; i < 3; i++) output(engine,manager,(nmo_engine_portal_output_t)i,&manager->current,false);
    int32_t node = eng_map_get(&engine->node_map,manager->behavior); manager->trans_group = 0;
    if (node >= 0 && !eng_destroyed(engine, manager->behavior) &&
        manager->callbacks != NULL && manager->callbacks->transparent_group != NULL) {
        nmo_engine_block_t block = {engine, node};
        manager->trans_group = group(engine, manager->callbacks->transparent_group(&block));
        int32_t count = nmo_engine_group_count(engine,manager->trans_group);
        for (int32_t i = 0; i < count; i++) if (eng_entity_index(engine,nmo_engine_group_object(engine,manager->trans_group,i)) < 0) { manager->trans_group = 0; break; }
    }
    collect_places(engine,engine->world_allocator,&manager->places);
    for (size_t i = 0; i < manager->places.count; i++) if (connected(engine,NMO_ARRAY_DATA(nmo_object_id_t, &manager->places)[i])) { eng_show(engine,NMO_ARRAY_DATA(nmo_object_id_t, &manager->places)[i],2); eng_place_set_viewport_clip(engine,NMO_ARRAY_DATA(nmo_object_id_t, &manager->places)[i],(nmo_rect_t){0}); }
    show_group(engine,manager->trans_group,2);
    if (manager->cameras != 0) {
        int32_t count = nmo_engine_group_count(engine,manager->cameras);
        for (int32_t i = 0; i < count; i++) camera(engine,manager,nmo_engine_group_object(engine,manager->cameras,i));
    } else camera(engine,manager,eng_render_camera(engine));
}

static void reset(nmo_engine_t *engine, void *data)
{
    portal_manager_t *manager = data;
    if (manager->active) {
        collect_places(engine,engine->world_allocator,&manager->places);
        for (size_t i = 0; i < manager->places.count; i++) if (connected(engine,NMO_ARRAY_DATA(nmo_object_id_t, &manager->places)[i])) { eng_show(engine,NMO_ARRAY_DATA(nmo_object_id_t, &manager->places)[i],1); eng_place_set_viewport_clip(engine,NMO_ARRAY_DATA(nmo_object_id_t, &manager->places)[i],(nmo_rect_t){0}); }
        show_group(engine,manager->trans_group,1);
    }
    manager->active = false; manager->depth = 0; manager->behavior = manager->cameras = manager->trans_group = 0;
    manager->callbacks = NULL;
}

static void destroy(nmo_engine_t *engine, void *data)
{
    (void)engine;
    portal_manager_t *manager = data;
    nmo_array_dispose(&manager->places);
    nmo_array_dispose(&manager->path);
    nmo_array_dispose(&manager->current);
    nmo_array_dispose(&manager->rendered);
    nmo_array_dispose(&manager->trans);
    nmo_array_dispose(&manager->visits);
}

static void generate(nmo_engine_t *engine)
{
    nmo_array_t /* nmo_object_id_t */ places = {0}; collect_places(engine,engine->host_allocator,&places);
    const nmo_object_id_t *place_ids = NMO_ARRAY_DATA(nmo_object_id_t, &places);
    for (size_t i = 0; i < places.count; i++) {
        eng_vector_t min, max; if (!bounds(engine,place_ids[i],&min,&max)) continue;
        for (size_t j = 0; j < places.count; j++) {
            eng_vector_t low, high; if (i == j || !bounds(engine,place_ids[j],&low,&high)) continue;
            eng_vector_t expanded = {max.x+.1f,max.y+.1f,max.z+.1f}, other = {high.x+.1f,high.y+.1f,high.z+.1f};
            if (!overlap(min,expanded,low,other)) continue;
            const eng_portal_list_t *links = eng_place_portals(engine,place_ids[j]); bool exists = false;
            for (size_t k = 0; links != NULL && k < links->count; k++) if (NMO_ARRAY_DATA(eng_portal_link_t, links)[k].place == place_ids[i]) { exists = true; break; }
            eng_matrix_t fit; if (exists || !eng_place_best_fit(engine,place_ids[i],place_ids[j],&fit)) continue;
            const char *a = nmo_engine_object_name(engine,place_ids[i]), *b = nmo_engine_object_name(engine,place_ids[j]); char *name = nmo_alloc_printf(engine->host_allocator,"Portal %s-%s",a != NULL ? a : "",b != NULL ? b : "");
            nmo_object_id_t id = name != NULL ? eng_create_object(engine,NMO_CID_3DENTITY,name) : 0; eng_storage_free(engine->host_allocator, name);
            int32_t entity = eng_entity_index(engine,id); if (entity < 0) continue;
            eng_entity_at(engine, entity)->entity_flags |= CK_3DENTITY_PORTAL; eng_entity_set_world_matrix(engine,entity,&fit,false);
            eng_place_add_portal(engine,place_ids[i],place_ids[j],id); nmo_engine_activate_object(engine,id,true);
        }
    }
    nmo_array_dispose(&places);
}

nmo_status_t nmo_engine_portal_manager_register(nmo_engine_t *engine)
{
    return eng_add_manager(engine, &portal_manager, NULL);
}

nmo_status_t nmo_engine_portal_manager_bind(nmo_engine_block_t *block,
                                             nmo_object_id_t cameras,
                                             int32_t depth,
                                             const nmo_engine_portal_callbacks_t *callbacks)
{
    if (block == NULL || callbacks == NULL) return NMO_ERR_INVALID_ARGUMENT;
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    portal_manager_t *manager = eng_manager_slot_state(engine, ENG_MANAGER_SLOT_PORTAL_VISIBILITY);
    if (manager == NULL) return NMO_ERR_INVALID_STATE;

    manager->cameras = group(engine, cameras);
    manager->behavior = nmo_engine_block_id(block);
    manager->callbacks = callbacks;
    manager->depth = depth;
    return NMO_OK;
}

nmo_status_t nmo_engine_portal_write_output(nmo_engine_block_t *block, int pos,
                                            const nmo_object_id_t *ids, size_t count,
                                            bool notify)
{
    if (block == NULL || block->engine == NULL || (ids == NULL && count != 0)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_engine_t *engine = block->engine;
    if (block->node < 0 || (size_t)block->node >= engine->nodes.count) {
        return NMO_ERR_NOT_FOUND;
    }
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[block->node];
    eng_param_t *param = eng_node_param(engine, node->first_pout, node->pout_count, pos);
    if (param == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    if (count > UINT32_MAX / sizeof(*ids)) return NMO_ERR_INVALID_ARGUMENT;
    if (!eng_param_resize(engine, param, count * sizeof(*ids))) {
        return NMO_ERR_NOMEM;
    }
    if (count != 0) {
        void *dst = eng_param_bytes_mut(engine, param);
        if (!dst) return NMO_ERR_NOMEM;
        memcpy(dst, ids, count * sizeof(*ids));
    }
    if (notify) {
        return eng_param_copy(engine, param, param, false);
    }
    eng_trace_param_write(engine, param->id);
    return NMO_OK;
}

void nmo_engine_portal_manager_set_enabled(nmo_engine_t *engine, bool enabled, bool generate_portals)
{
    portal_manager_t *manager = eng_manager_slot_state(engine, ENG_MANAGER_SLOT_PORTAL_VISIBILITY);
    if (manager == NULL) return;
    if (enabled && generate_portals) generate(engine);
    manager->active = enabled;
    if (!enabled) {
        collect_places(engine, engine->world_allocator, &manager->places);
        for (size_t i = 0; i < manager->places.count; ++i) {
            nmo_object_id_t place = NMO_ARRAY_DATA(nmo_object_id_t, &manager->places)[i];
            if (connected(engine, place)) eng_show(engine, place, 1);
        }
    }
}

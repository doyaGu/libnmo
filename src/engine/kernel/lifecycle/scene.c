/**
 * @file scene.c
 * @brief Initial conditions of the level scene's objects (CKScene's object
 *        initial values), of what the engine models.
 */

#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_object.h"
#include "engine/sdk/nmo_engine_scene.h"
#include "format/nmo_chunk.h"


#include "format/nmo_object.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_id_remap.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_curve_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_object_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/nmo_deserialize_context.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_statesave_ids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Initial conditions (CKScene::SetObjectInitialValue, GetObjectInitialValue)
 * ============================================================================ */

void eng_release_behavior_snapshot(eng_behavior_snapshot_t *saved)
{
    if (saved == NULL || --saved->refs != 0) return;
    for (uint32_t i = 0; i < saved->child_count; ++i) {
        eng_release_behavior_snapshot(saved->children[i]);
    }
    for (uint32_t i = 0; i < saved->local_count; ++i) {
        eng_saved_local_t *local = &saved->locals[i];
        eng_storage_free(saved->storage, local->data);
        if (local->custom != NULL) nmo_arena_destroy(local->custom->arena);
    }
    eng_storage_free(saved->storage, saved->children);
    eng_storage_free(saved->storage, saved->locals);
    eng_storage_free(saved->storage, saved);
}

static bool save_local_value(nmo_engine_t *engine, eng_saved_local_t *entry,
                             const eng_param_t *param)
{
    *entry = (eng_saved_local_t){.id = param->id, .type = param->type, .size = eng_param_value(engine, param)->size,
                                 .myself = param->myself, .setting = param->setting};
    if (entry->myself) return true;
    const nmo_saver_manager_t *manager = nmo_type_registry_get_type_manager(engine->types, entry->type);
    if (entry->size != 0) {
        entry->data = eng_storage_calloc(engine->world_allocator, 1, entry->size);
        if (entry->data == NULL) return false;
        memcpy(entry->data, eng_param_value(engine, param)->data, entry->size);
    }
    if (manager != NULL && manager->serialize != NULL) {
        nmo_arena_t *arena = nmo_arena_create(engine->world_allocator, 4096);
        nmo_chunk_t *chunk = arena != NULL ? nmo_chunk_create(arena) : NULL;
        nmo_status_t status = chunk != NULL ? nmo_chunk_start_write(chunk) : NMO_ERR_NOMEM;
        if (status == NMO_OK) {
            eng_enter_callback_scope(engine);
            nmo_type_registry_enter_callback(engine->types);
            status = manager->serialize(entry->data, chunk, manager->context);
            nmo_type_registry_leave_callback(engine->types);
            eng_leave_callback_scope(engine);
        }
        if (status != NMO_OK || engine->shutdown_requested) {
            nmo_arena_destroy(arena);
            return false;
        }
        nmo_chunk_close(chunk);
        entry->custom = chunk;
        eng_storage_free(engine->world_allocator, entry->data);
        entry->data = NULL;
    } else {
        entry->has_value = true;
    }
    return true;
}

eng_behavior_snapshot_t *eng_capture_behavior(nmo_engine_t *engine, int32_t index)
{
    const eng_node_t node = NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index];
    eng_behavior_snapshot_t *saved = eng_storage_calloc(engine->world_allocator, 1, sizeof(*saved));
    if (saved == NULL) return NULL;
    saved->storage = engine->world_allocator;
    saved->id = node.id;
    saved->visibility = eng_object_visibility(engine, node.id);
    saved->refs = 1;
    if (node.child_count != 0) {
        saved->children = eng_storage_calloc(saved->storage, node.child_count, sizeof(*saved->children));
        if (saved->children == NULL) goto failed;
        for (uint32_t i = 0; i < node.child_count; ++i) {
            int32_t child = *eng_index(engine, node.first_child + i);
            saved->children[i] = eng_capture_behavior(engine, child);
            if (saved->children[i] == NULL) goto failed;
            saved->child_count++;
        }
    }
    /* CKBehavior::Save(non-file) saves graph locals, but skips BB locals. */
    if ((node.flags & CKBEHAVIOR_BUILDINGBLOCK) == 0 && node.local_count != 0) {
        saved->locals = eng_storage_calloc(saved->storage, node.local_count, sizeof(*saved->locals));
        if (saved->locals == NULL) goto failed;
        for (uint32_t i = 0; i < node.local_count; ++i) {
            int32_t local = *eng_index(engine, node.first_local + i);
            if (local < 0) continue;
            const eng_param_t *param = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[local];
            if (eng_destroyed(engine, param->id)) continue;
            eng_saved_local_t *entry = &saved->locals[saved->local_count++];
            if (!save_local_value(engine, entry, param)) goto failed;
        }
    }
    return saved;

failed:
    eng_release_behavior_snapshot(saved);
    return NULL;
}

/* A saver manager reads a private copy. Its cursor and writes belong to this
 * reload, and its output is published only after successful deserialization. */
static void apply_custom_local(nmo_engine_t *engine, const eng_saved_local_t *saved, int32_t index)
{
    const nmo_saver_manager_t *manager = nmo_type_registry_get_type_manager(engine->types, saved->type);
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(engine->types, saved->type);
    if (manager == NULL || manager->deserialize == NULL || type == NULL || type->size == 0) return;
    uint8_t *bytes = nmo_alloc_zeroed_array(engine->host_allocator, 1, type->size, 0);
    if (bytes == NULL) return;
    const eng_param_t *previous = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[index];
    if (eng_param_value(engine, previous)->size == type->size && nmo_guid_equals(previous->type, saved->type)) {
        memcpy(bytes, eng_param_value(engine, previous)->data, type->size);
    }
    nmo_arena_t *arena = nmo_arena_create(engine->host_allocator, 4096);
    nmo_chunk_t *chunk = arena != NULL ? nmo_chunk_clone(saved->custom, arena) : NULL;
    nmo_status_t status = chunk != NULL ? nmo_chunk_start_read(chunk) : NMO_ERR_NOMEM;
    if (status == NMO_OK) {
        eng_enter_callback_scope(engine);
        nmo_type_registry_enter_callback(engine->types);
        status = manager->deserialize(bytes, chunk, manager->context);
        nmo_type_registry_leave_callback(engine->types);
        eng_leave_callback_scope(engine);
    }
    if (status == NMO_OK && !engine->shutdown_requested &&
        !eng_destroyed(engine, saved->id) &&
        eng_map_get(&engine->param_map, saved->id) == index) {
        eng_param_t *param = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[index];
        void *dst = eng_param_resize(engine, param, type->size) ? eng_param_bytes_mut(engine, param) : NULL;
        if (dst) {
            memcpy(dst, bytes, type->size);
            param->type = saved->type;
            param->type_desc = type;
        }
    }
    nmo_arena_destroy(arena);
    nmo_free(engine->host_allocator, bytes);
}

static void eng_apply_behavior(nmo_engine_t *engine, nmo_object_id_t id,
                                const eng_behavior_snapshot_t *saved)
{
    eng_bump_vm_epoch(engine);
    int32_t node = eng_map_get(&engine->node_map, id);
    if (node < 0 || eng_destroyed(engine, id)) return;
    eng_set_object_visibility(engine, id, saved->visibility);
    for (uint32_t i = 0; i < saved->child_count; ++i) {
        eng_apply_behavior(engine, saved->children[i]->id, saved->children[i]);
    }
    for (uint32_t i = 0; i < saved->local_count; ++i) {
        const eng_saved_local_t *entry = &saved->locals[i];
        if (eng_destroyed(engine, entry->id)) continue;
        int32_t local = eng_map_get(&engine->param_map, entry->id);
        if (local < 0) continue;
        eng_param_t *param = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[local];
        param->setting = entry->setting;
        param->disabled = false;
        param->message_delete_after_use = false;
        param->myself = entry->myself;
        if (param->myself) {
            int32_t owner = eng_map_get(&engine->node_map, param->myself_of);
            eng_set_myself(engine, param, owner >= 0 ? NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[owner].owner : 0);
        } else if (entry->custom != NULL) {
            apply_custom_local(engine, entry, local);
        } else if (entry->has_value && eng_param_resize(engine, param, entry->size)) {
            if (entry->size) {
                void *dst = eng_param_bytes_mut(engine, param);
                if (!dst) return;
                memcpy(dst, entry->data, entry->size);
            }
            param->type = entry->type;
            param->type_desc = nmo_type_registry_find_by_guid(engine->types, entry->type);
        }
    }
    eng_block_callback(engine, node, NMO_ENGINE_MSG_READSTATE);
}

static void eng_release_ic(nmo_allocator_t *storage, eng_ic_t *ic)
{
    eng_release_behavior_snapshot(ic->behavior);
    if (ic->legacy_attributes != NULL) {
        eng_legacy_attribute_ic_t *attributes = ic->legacy_attributes;
        nmo_beobject_vtable.destroy(&attributes->state, NULL, NULL);
        nmo_arena_destroy(attributes->arena);
    }
    if (ic->has_array) eng_array_release(&ic->array);
    eng_saved_parts_release(storage, &ic->parts);
    eng_storage_free(storage, ic->curve_points.ids);
}

/* Take ownership of the value only after its replacement can be stored. */
static nmo_status_t eng_store_ic(eng_ics_t *ics, const eng_ic_t *value)
{
    int32_t index = eng_map_get(&ics->map, value->id);
    eng_ic_t *ic = NULL;
    if (index >= 0) {
        ic = &NMO_ARRAY_DATA(eng_ic_t, &ics->list)[index];
        eng_release_ic(ics->map.allocator, ic);
    } else if (NMO_ARRAY_PUSH(&ics->list, ics->map.allocator, ic)) {
        if (!eng_map_put(&ics->map, value->id, (int32_t)(ics->list.count - 1u))) {
            ics->list.count--;
            return NMO_ERR_NOMEM;
        }
    } else {
        return NMO_ERR_NOMEM;
    }
    *ic = *value;
    return NMO_OK;
}

nmo_status_t eng_move_scene_ic(eng_scene_t *source, eng_scene_t *target, nmo_object_id_t id)
{
    int32_t index = eng_map_get(&source->ics.map, id);
    if (index < 0) return NMO_OK;
    eng_ic_t *value = &NMO_ARRAY_DATA(eng_ic_t, &source->ics.list)[index];
    nmo_status_t status = eng_store_ic(&target->ics, value);
    if (status == NMO_OK) *value = (eng_ic_t){.id = id};
    return status;
}

static nmo_status_t remap_behavior_snapshot(nmo_engine_t *engine, eng_behavior_snapshot_t *snapshot,
                                             nmo_object_id_t from, nmo_object_id_t to)
{
    for (uint32_t i = 0; i < snapshot->local_count; i++) {
        eng_saved_local_t *local = &snapshot->locals[i];
        if (local->custom != NULL) {
            nmo_id_remap_entry_t entry = {.old_id = from, .new_id = to};
            const nmo_id_remap_t remap = {.entries = &entry, .count = 1, .needs_scan = 1};
            nmo_status_t status = nmo_chunk_remap_object_ids(local->custom, &remap);
            if (status != NMO_OK) return status;
        }
        if (!local->has_value || local->data == NULL) continue;
        const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(engine->types, local->type);
        bool collection = nmo_guid_equals(local->type, CKPGUID_OBJECTARRAY);
        if (!collection && (local->size != sizeof(from) || type == NULL || type->object_class_id == 0)) continue;
        for (size_t offset = 0; offset + sizeof(from) <= local->size; offset += sizeof(from)) {
            nmo_object_id_t value;
            memcpy(&value, local->data + offset, sizeof(value));
            if (value == from) memcpy(local->data + offset, &to, sizeof(to));
        }
    }
    for (uint32_t i = 0; i < snapshot->child_count; i++) {
        nmo_status_t status = remap_behavior_snapshot(engine, snapshot->children[i], from, to);
        if (status != NMO_OK) return status;
    }
    return NMO_OK;
}

nmo_status_t eng_remap_scene_ic(nmo_engine_t *engine, eng_scene_t *scene, nmo_object_id_t id,
                                 nmo_object_id_t from, nmo_object_id_t to)
{
    if (from == 0 || to == 0 || from == to) return NMO_OK;
    int32_t index = eng_map_get(&scene->ics.map, id);
    if (index < 0) return NMO_OK;
    eng_ic_t *entry = &NMO_ARRAY_DATA(eng_ic_t, &scene->ics.list)[index];
    eng_behavior_snapshot_t *snapshot = entry->behavior;
    if (snapshot == NULL) return NMO_OK;
    nmo_status_t status = remap_behavior_snapshot(engine, snapshot, from, to);
    if (status == NMO_OK) entry->from_file = false;
    return status;
}

bool eng_reserve_scene_ic(eng_scene_t *scene, nmo_object_id_t id)
{
    eng_ics_t *ics = &scene->ics;
    int32_t index = eng_map_get(&ics->map, id);
    return index >= 0 ||
        (NMO_ARRAY_RESERVE(eng_ic_t, &ics->list, ics->list.count + 1u, ics->map.allocator) &&
         eng_map_put(&ics->map, id, -1));
}

bool eng_store_scene_behavior_ic(eng_scene_t *scene, nmo_object_id_t id,
                                  eng_behavior_snapshot_t *snapshot)
{
    eng_ic_t value = {.id = id, .behavior = snapshot};
    if (eng_store_ic(&scene->ics, &value) != NMO_OK) return false;
    snapshot->refs++;
    return true;
}

/* An object an initial value names: one saved without the file's context names it by the ID it
   was saved with (CKFile's remap of every chunk at load), one saved with it by the document's */
static nmo_object_id_t eng_ic_ref(const eng_module_t *module, bool own_ids, const nmo_ref_t *ref)
{
    return own_ids ? eng_module_file_object(module, ref->raw_id)
                   : eng_module_id(module, nmo_ref_runtime_id(ref));
}

/* The repository a chunk of `module`'s objects decodes against: its document's (a world module's
   origin's), NULL for none */
static const nmo_object_repository_t *chunk_repository(const eng_module_t *module)
{
    const eng_module_t *document = eng_module_document(module);
    return document != NULL ? document->repo : NULL;
}

/* Non-file parameter payloads name objects by their saved file IDs. Translate
 * the tracked slots (including nested chunks) to the engine's ID namespace. */
static nmo_status_t capture_custom_local(nmo_allocator_t *storage, nmo_allocator_t *host_allocator,
                                         const eng_module_t *module, const nmo_chunk_t *payload,
                                         nmo_chunk_t **out)
{
    if (payload == NULL || (payload->chunk_options & NMO_CHUNK_OPTION_FILE) != 0) return NMO_OK;
    nmo_arena_t *arena = nmo_arena_create(storage, 4096);
    if (arena == NULL) return NMO_ERR_NOMEM;
    nmo_chunk_t *copy = nmo_chunk_clone(payload, arena);
    nmo_status_t status = copy != NULL ? NMO_OK : NMO_ERR_NOMEM;
    const nmo_object_repository_t *repo = chunk_repository(module);
    size_t count = repo != NULL ? nmo_object_repository_get_count(repo) : 0u;
    nmo_id_remap_entry_t *entries =
        count != 0 ? nmo_alloc_zeroed_array(host_allocator, count, sizeof(*entries), 0) : NULL;
    if (count != 0 && entries == NULL) status = NMO_ERR_NOMEM;
    if (status == NMO_OK) {
        size_t filled = 0;
        for (size_t i = 0; i < count; i++) {
            const nmo_object_t *object = nmo_object_repository_read_at(repo, i);
            if (object == NULL) continue;
            entries[filled++] = (nmo_id_remap_entry_t){.old_id = object->file_id != 0 ? object->file_id : object->id,
                .new_id = eng_module_id(module, object->id)};
        }
        const nmo_id_remap_t remap = {.entries = entries, .count = filled, .needs_scan = 1};
        status = nmo_chunk_remap_object_ids(copy, &remap);
    }
    nmo_free(host_allocator, entries);
    if (status == NMO_OK) *out = copy;
    else nmo_arena_destroy(arena);
    return status;
}

static nmo_status_t eng_decode_ic_local(nmo_engine_t *engine, const eng_module_t *module,
                                        nmo_chunk_t *chunk, nmo_deserialize_context_t *context,
                                        eng_saved_local_t *entry)
{
    nmo_parameterlocal_state_t local = {0};
    nmo_status_t status = nmo_parameterlocal_vtable.create(&local, NULL, context);
    if (status != NMO_OK) return status;
    bool own_ids = (chunk->chunk_options & NMO_CHUNK_OPTION_FILE) == 0;
    status = nmo_chunk_start_read(chunk);
    if (status == NMO_OK)
        status = nmo_parameterlocal_deserialize(&local, chunk, NULL, context);
    if (status == NMO_OK) {
        const nmo_parameter_state_t *base = &local.base;
        const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(engine->types, base->type_guid);
        entry->type = base->type_guid;
        entry->myself = local.is_myself != 0;
        entry->setting = local.is_setting != 0;
        if (base->has_state && !entry->myself) {
            if (base->mode == CKPARAM_MODE_OBJECT) {
                uint32_t id = eng_ic_ref(module, own_ids, &base->object_ref);
                entry->size = sizeof(id);
                entry->data = eng_storage_calloc(engine->world_allocator, 1, entry->size);
                if (entry->data != NULL) memcpy(entry->data, &id, entry->size);
                else status = NMO_ERR_NOMEM;
                entry->has_value = status == NMO_OK;
            } else if (nmo_guid_equals(base->type_guid, CKPGUID_OBJECTARRAY) &&
                       (base->mode == CKPARAM_MODE_SUBCHUNK || base->mode == CKPARAM_MODE_BUFFER)) {
                entry->has_value = eng_collection_state_bytes(engine->world_allocator, module, base, own_ids, false, &entry->data, &entry->size);
                if (!entry->has_value) status = NMO_ERR_NOMEM;
            } else if (base->mode == CKPARAM_MODE_SUBCHUNK &&
                       nmo_guid_equals(base->type_guid, CKPGUID_2DCURVE)) {
                entry->has_value = eng_curve_value(engine->world_allocator, base,
                                                   &entry->data, &entry->size);
                if (!entry->has_value) status = NMO_ERR_NOMEM;
            } else if (base->mode == CKPARAM_MODE_SUBCHUNK &&
                       nmo_type_registry_get_type_manager(engine->types, base->type_guid) != NULL) {
                status = capture_custom_local(engine->world_allocator, engine->host_allocator, module,
                                              base->subchunk, &entry->custom);
            } else if (base->mode == CKPARAM_MODE_BUFFER || base->mode == CKPARAM_MODE_MANAGER) {
                entry->has_value = eng_parameter_state_bytes(engine->world_allocator, module, 0, base, type != NULL ? type->size : 0,
                                                             &entry->data, &entry->size);
                if (!entry->has_value) status = NMO_ERR_NOMEM;
            }
        }
    }
    nmo_parameterlocal_vtable.destroy(&local, NULL, context);
    return status;
}

static nmo_status_t eng_decode_behavior_ic(nmo_engine_t *engine, const eng_module_t *module,
                                           nmo_object_id_t id, nmo_chunk_t *chunk,
                                           nmo_deserialize_context_t *context,
                                           eng_behavior_snapshot_t **out)
{
    nmo_behavior_state_t decoded = {0};
    nmo_status_t status = nmo_behavior_vtable.create(&decoded, NULL, context);
    if (status != NMO_OK) return status;
    bool own_ids = (chunk->chunk_options & NMO_CHUNK_OPTION_FILE) == 0;
    status = nmo_behavior_deserialize(&decoded, chunk, NULL, context);
    eng_behavior_snapshot_t *saved = status == NMO_OK ? eng_storage_calloc(engine->world_allocator, 1, sizeof(*saved)) : NULL;
    if (status == NMO_OK && saved == NULL) status = NMO_ERR_NOMEM;
    if (saved != NULL) {
        saved->storage = engine->world_allocator;
        saved->id = id;
        saved->refs = 1;
        uint32_t visibility = decoded.base.base.visibility_flags;
        if ((visibility & NMO_CKOBJECT_VISIBLE) != 0) saved->visibility |= CK_OBJECT_VISIBLE;
        if ((visibility & NMO_CKOBJECT_HIERARCHICAL) != 0) saved->visibility |= CK_OBJECT_HIERACHICALHIDE;
        const nmo_array_t *children = &decoded.sub_behaviors;
        const nmo_array_t *locals = &decoded.local_parameters;
        if (children->count > 0) saved->children = eng_storage_calloc(saved->storage, children->count, sizeof(*saved->children));
        if (locals->count > 0) saved->locals = eng_storage_calloc(saved->storage, locals->count, sizeof(*saved->locals));
        if ((children->count > 0 && saved->children == NULL) ||
            (locals->count > 0 && saved->locals == NULL)) status = NMO_ERR_NOMEM;
        const nmo_behavior_ref_t *refs = children->data;
        for (size_t i = 0; status == NMO_OK && i < children->count; ++i) {
            nmo_object_id_t child = eng_ic_ref(module, own_ids, &refs[i].ref);
            if (refs[i].chunk == NULL || eng_map_get(&engine->node_map, child) < 0) continue;
            status = eng_decode_behavior_ic(engine, module, child, refs[i].chunk, context,
                                            &saved->children[saved->child_count]);
            if (status == NMO_OK) saved->child_count++;
        }
        refs = locals->data;
        for (size_t i = 0; status == NMO_OK && i < locals->count; ++i) {
            nmo_object_id_t local = eng_ic_ref(module, own_ids, &refs[i].ref);
            if (refs[i].chunk == NULL || eng_map_get(&engine->param_map, local) < 0) continue;
            eng_saved_local_t *entry = &saved->locals[saved->local_count++];
            entry->id = local;
            status = eng_decode_ic_local(engine, module, refs[i].chunk, context, entry);
        }
    }
    nmo_behavior_vtable.destroy(&decoded, NULL, context);
    if (status == NMO_OK) *out = saved;
    else eng_release_behavior_snapshot(saved);
    return status;
}

static nmo_status_t eng_load_behavior_ic(nmo_engine_t *engine, eng_ics_t *ics, nmo_object_id_t id,
                                         const nmo_chunk_t *chunk)
{
    nmo_arena_t *arena = nmo_arena_create(engine->host_allocator, 4096);
    if (arena == NULL) return NMO_ERR_NOMEM;
    const eng_module_t *module = eng_module_of(engine, id, NULL);
    const nmo_type_runtime_t runtime = {.types = engine->types, .ops = engine->operations_registry};
    nmo_deserialize_context_t context = nmo_deserialize_context_create(
        arena, (void *)chunk_repository(module), &runtime, 0);
    nmo_chunk_t *saved = nmo_chunk_clone(chunk, arena);
    eng_ic_t ic = {.id = id, .from_file = true};
    nmo_status_t status = saved != NULL
        ? eng_decode_behavior_ic(engine, module, id, saved, &context, &ic.behavior) : NMO_ERR_NOMEM;
    if (status == NMO_OK) status = eng_store_ic(ics, &ic);
    if (status != NMO_OK) eng_release_ic(engine->world_allocator, &ic);
    nmo_arena_destroy(arena);
    return status;
}

nmo_status_t eng_load_scene_ic(nmo_engine_t *engine, eng_ics_t *ics, nmo_object_id_t id,
                               const nmo_chunk_t *chunk)
{
    if (eng_map_get(&engine->node_map, id) >= 0) return eng_load_behavior_ic(engine, ics, id, chunk);
    nmo_class_id_t class_id = nmo_world_class(engine->world, id);
    if (class_id == 0) return NMO_OK;
    bool attributes_only = eng_entity_index(engine, id) < 0 &&
                           class_id != NMO_CID_DATAARRAY && class_id != NMO_CID_MATERIAL;
    if (attributes_only && !eng_is_child_class(engine, class_id, NMO_CID_BEOBJECT)) return NMO_OK;
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_class_id(
        engine->types, attributes_only ? NMO_CID_BEOBJECT : class_id);
    if (type == NULL || type->vtable == NULL || type->vtable->deserialize == NULL) {
        return NMO_ERR_NOT_SUPPORTED;
    }
    nmo_arena_t *arena = nmo_arena_create(engine->world_allocator, 4096);
    if (arena == NULL) return NMO_ERR_NOMEM;
    nmo_chunk_t *saved = nmo_chunk_clone(chunk, arena);
    if (attributes_only && saved != NULL && nmo_chunk_start_read(saved) == NMO_OK &&
        nmo_chunk_seek_identifier(saved, CK_STATESAVE_ATTRIBUTES) == NMO_ERR_NOT_FOUND) {
        nmo_arena_destroy(arena);
        return NMO_OK;
    }
    /* Decoded as its document decodes it: the document's ID, the type's whole state */
    nmo_object_id_t local = 0;
    const eng_module_t *module = eng_module_of(engine, id, &local);
    nmo_object_t decoded = {.id = local, .class_id = type->class_id,
                            .type_guid = type->guid,
                            .state_size = attributes_only ? sizeof(nmo_beobject_state_t) : type->size};
    decoded.state = nmo_arena_alloc(arena, decoded.state_size, NMO_MAX_ALIGN);
    nmo_status_t status = decoded.state != NULL && saved != NULL ? NMO_OK : NMO_ERR_NOMEM;
    const nmo_type_runtime_t runtime = {.types = engine->types, .ops = engine->operations_registry};
    nmo_deserialize_context_t context = nmo_deserialize_context_create(
        arena, (void *)chunk_repository(module), &runtime, 0);
    context.object = &decoded;
    bool created = false;
    if (status == NMO_OK) {
        memset(decoded.state, 0, decoded.state_size);
        status = type->vtable->create != NULL ? type->vtable->create(decoded.state, type, &context) : NMO_OK;
        created = status == NMO_OK;
    }
    /* read before the reader marks it as read in the file's mode */
    bool own_ids = saved != NULL && (saved->chunk_options & NMO_CHUNK_OPTION_FILE) == 0;
    if (status == NMO_OK) status = nmo_chunk_start_read(saved);
    if (status == NMO_OK) status = type->vtable->deserialize(decoded.state, saved, type, &context);
    eng_ic_t ic = {.id = id, .from_file = true, .attributes_only = attributes_only};
    if (status == NMO_OK && own_ids) {
        nmo_beobject_state_t *be = attributes_only ? decoded.state :
            nmo_type_query_object_get_ancestor_state_by_guid(engine->types, &decoded, CKPGUID_BEOBJECT);
        if (be != NULL && be->legacy_attributes.count != 0) {
            eng_legacy_attribute_ic_t *attributes = nmo_arena_alloc(arena, sizeof(*attributes),
                                                                    _Alignof(eng_legacy_attribute_ic_t));
            if (attributes == NULL) {
                status = NMO_ERR_NOMEM;
            } else {
                *attributes = (eng_legacy_attribute_ic_t){.arena = arena, .refs = ENG_SAVED_REFS_EMBEDDED_FILE_ID};
                attributes->state.legacy_attr_old_version = be->legacy_attr_old_version;
                /* Strings and subchunks already belong to this arena. Transfer the
                 * records to its storage as the decoder may have used the C heap. */
                status = nmo_array_clone(&be->legacy_attributes, &attributes->state.legacy_attributes,
                                         engine->world_allocator);
                if (status == NMO_OK) {
                    be->legacy_attributes.count = 0;
                    ic.legacy_attributes = attributes;
                } else {
                    nmo_array_dispose(&attributes->state.legacy_attributes);
                }
            }
        }
    }
    if (status == NMO_OK && !attributes_only) {
        const nmo_curvepoint_state_t *point = nmo_type_query_object_get_ancestor_state_by_guid(engine->types,&decoded,CKPGUID_CURVEPOINT);
        if (point != NULL) {
            ic.curvepoint_mask = (point->has_tcb_chunk || (point->has_default_data && point->defaultdata_is_modern) ? ENG_CURVEPOINT_TCB : 0) |
                (point->has_default_data ? ENG_CURVEPOINT_LINEAR : 0);
            ic.curvepoint_properties = (eng_curvepoint_properties_t){point->bias,point->tension,point->continuity,point->linear};
        }
    }
    if (status == NMO_OK && !attributes_only) {
        const nmo_curve_state_t *curve = nmo_type_query_object_get_ancestor_state_by_guid(engine->types,&decoded,CKPGUID_CURVE);
        if (curve != NULL) {
            ic.curve_mask = curve->has_curveonly_chunk ? ENG_CURVE_PROPERTIES_ALL :
                (curve->has_open_chunk ? ENG_CURVE_OPEN : 0) | (curve->has_steps_chunk ? ENG_CURVE_STEPS : 0) |
                (curve->has_fitting_chunk ? ENG_CURVE_FITTING : 0);
            ic.curve_properties = (eng_curve_properties_t){(int32_t)curve->opened,(int32_t)curve->step_count,curve->fitting_coeff};
            ic.has_curve_points = curve->has_curveonly_chunk || curve->has_controlpoints_chunk;
            if (ic.has_curve_points && curve->control_point_count != 0) {
                ic.curve_points.ids = eng_storage_calloc(engine->world_allocator, curve->control_point_count, sizeof(*ic.curve_points.ids));
                if (ic.curve_points.ids == NULL) status = NMO_ERR_NOMEM;
                else for (uint32_t i = 0; i < curve->control_point_count; i++) {
                    ic.curve_points.ids[ic.curve_points.count++] = eng_ic_ref(module, own_ids, &curve->control_point_ids[i]);
                }
            }
        }
    }
    if (status == NMO_OK && !attributes_only) {
        const nmo_object_state_t *base = nmo_type_query_object_get_ancestor_state_by_guid(
            engine->types, &decoded, CKPGUID_OBJECT);
        ic.visibility = base != NULL && (base->visibility_flags & NMO_CKOBJECT_VISIBLE) ? 0x40 : 0;
        if (base != NULL && (base->visibility_flags & NMO_CKOBJECT_HIERARCHICAL)) ic.visibility |= 0x200;
        const nmo_3dentity_state_t *entity = nmo_type_query_object_get_ancestor_state_by_guid(
            engine->types, &decoded, CKPGUID_3DENTITY);
        if (entity != NULL) {
            /* CKPlace's non-file Load stops at CKBeObject; it leaves 3D flags alone. */
            ic.has_entity_flags = !nmo_type_registry_is_class_derived_from(engine->types,class_id,NMO_CID_PLACE) && (entity->has_entityndata_chunk || entity->has_flags_chunk);
            ic.entity_flags = entity->entity_flags;
            ic.has_matrix = entity->has_entityndata_chunk || entity->has_matrix_chunk;
            memcpy(ic.world, entity->world_matrix, sizeof(ic.world));
            ic.has_parent = entity->has_entityndata_chunk || entity->has_parent_chunk;
            ic.parent = eng_ic_ref(module, own_ids, &entity->parent);
        }
        if (class_id == NMO_CID_DATAARRAY &&
            nmo_chunk_seek_identifier(saved, CK_STATESAVE_DATAARRAYFORMAT) == NMO_OK) {
            ic.has_array = true;
            status = eng_array_from_state(engine, module, id, ENG_SAVED_REFS_DOCUMENT, decoded.state,
                                          &ic.array);
        }
    }
    if (status == NMO_OK && !attributes_only) {
        /* The modules' members: cameras, materials, lights, 3D sprites (kernel/object/object_kind.h) */
        const eng_state_source_t source = {.id = id, .decoded = &decoded, .chunk = saved,
                                           .module = module, .own_ids = own_ids};
        status = eng_object_kinds_read(engine, &source, &ic.parts);
    }
    if (status == NMO_OK && (!attributes_only || ic.legacy_attributes != NULL)) status = eng_store_ic(ics, &ic);
    if (created && type->vtable->destroy != NULL) type->vtable->destroy(decoded.state, type, &context);
    if (ic.legacy_attributes == NULL) nmo_arena_destroy(arena);
    if (status != NMO_OK) eng_release_ic(engine->world_allocator, &ic);
    return status;
}

nmo_status_t eng_load_ic(nmo_engine_t *engine, nmo_object_id_t id, const nmo_chunk_t *chunk)
{
    return eng_load_scene_ic(engine, &eng_current_scene(engine)->ics, id, chunk);
}

/* CKSaveObjectState: what the engine models of the object, into `value`; false when there is no
   such object (or out of memory). Every object has a state: CKObject::Save writes at least its
   visibility, so a 2D entity, sound or texture gets one too. */
static bool eng_capture_state(nmo_engine_t *engine, nmo_object_id_t id, eng_ic_t *out)
{
    int32_t node = eng_map_get(&engine->node_map, id);
    if (node >= 0 && !eng_destroyed(engine, id)) {
        memset(out, 0, sizeof(*out));
        out->id = id;
        out->behavior = eng_capture_behavior(engine, node);
        return out->behavior != NULL;
    }
    const eng_array_t *array = eng_find_array(engine, id);
    float world[16];
    bool has_matrix = nmo_engine_entity_world_matrix(engine, id, world);
    uint32_t class_id = nmo_world_class(engine->world, id);
    if (class_id == 0 && array == NULL && !has_matrix) return false;
    memset(out, 0, sizeof(*out));
    eng_ic_t *ic = out;
    ic->id = id;
    ic->has_array = array != NULL && eng_array_clone(engine, &ic->array, array, false);
    if (array != NULL && !ic->has_array) return false;
    ic->has_matrix = has_matrix;
    ic->has_parent = has_matrix;
    if (has_matrix) {
        memcpy(ic->world, world, sizeof(world));
        int32_t entity = eng_entity_index(engine, id);
        ic->has_entity_flags = !nmo_type_registry_is_class_derived_from(engine->types,class_id,NMO_CID_PLACE);
        ic->entity_flags = eng_entity_at(engine, entity)->entity_flags;
        int32_t parent = entity >= 0 ? eng_entity_at(engine, entity)->parent : -1;
        ic->parent = parent >= 0 ? eng_entity_at(engine, parent)->id : 0;
    }
    ic->visibility = eng_object_visibility(engine, id);
    if (eng_curve_get_properties(engine,id,&ic->curve_properties)) ic->curve_mask = ENG_CURVE_PROPERTIES_ALL;
    if (ic->curve_mask != 0) {
        const eng_curve_points_t *points = eng_curve_points(engine,id);
        if (points == NULL || !eng_curve_clone_points(engine->world_allocator, &ic->curve_points, points)) { eng_release_ic(engine->world_allocator, ic); return false; }
        ic->has_curve_points = true;
    }
    if (eng_curvepoint_get_properties(engine,id,&ic->curvepoint_properties)) ic->curvepoint_mask = ENG_CURVEPOINT_PROPERTIES_ALL;
    /* The modules' members: cameras, materials, lights, 3D sprites, 2D entities, animations,
       grids (kernel/object/object_kind.h) */
    if (eng_object_kinds_capture(engine, id, class_id, &ic->parts) != NMO_OK) {
        eng_release_ic(engine->world_allocator, ic);
        return false;
    }
    return true;
}

bool eng_capture_scene_ic(nmo_engine_t *engine, eng_scene_t *scene, nmo_object_id_t id)
{
    eng_ic_t value;
    if (!eng_capture_state(engine, id, &value)) return false;
    if (eng_store_ic(&scene->ics, &value) == NMO_OK) return true;
    eng_release_ic(engine->world_allocator, &value);
    return false;
}

void eng_save_ic(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_capture_scene_ic(engine, eng_current_scene(engine), id);
}

void eng_remove_ic(eng_ics_t *ics, nmo_object_id_t id)
{
    int32_t index = eng_map_get(&ics->map, id);
    if (index >= 0) {
        eng_ic_t *ic = &NMO_ARRAY_DATA(eng_ic_t, &ics->list)[index];
        eng_release_ic(ics->map.allocator, ic);
        memset(ic, 0, sizeof(*ic));
    }
}

/* CKReadObjectState of a saved state (an IC, or Save State's) onto object `id` */
static void eng_apply_state(nmo_engine_t *engine, nmo_object_id_t id, const eng_ic_t *ic)
{
    if (ic->behavior != NULL) {
        eng_behavior_snapshot_t *saved = ic->behavior;
        /* A callback can replace the slot while its previous snapshot is read. */
        saved->refs++;
        eng_apply_behavior(engine, id, saved);
        eng_release_behavior_snapshot(saved);
        return;
    }
    if (ic->legacy_attributes != NULL) {
        const eng_module_t *module = eng_module_of(engine, id, NULL);
        eng_legacy_attribute_ic_t *saved = ic->legacy_attributes;
        if (module != NULL) eng_load_object_attributes(engine, module, id, &saved->state, saved->refs);
    }
    if (ic->attributes_only) return;
    eng_array_t *array = ic->has_array ? eng_find_array(engine, id) : NULL;
    eng_array_t copy;
    memset(&copy, 0, sizeof(copy));
    if (array != NULL && eng_array_clone(engine, &copy, &ic->array, false)) {
        if (eng_retire_array(engine, array)) {
            copy.id = array->id;
            *array = copy;
        } else {
            eng_array_release(&copy);
        }
    }
    eng_set_object_visibility(engine, id, ic->visibility);
    int32_t entity_flags_index = ic->has_entity_flags ? eng_entity_index(engine,id) : -1;
    if (entity_flags_index >= 0) {
        eng_entity_at(engine, entity_flags_index)->entity_flags = ic->entity_flags;
        if ((ic->entity_flags & CK_3DENTITY_UPDATELASTFRAME) != 0u) {
            eng_entity_note_last_frame(engine, entity_flags_index);
        }
    }
    if (ic->has_parent) {
        /* CK3dEntity::Load: the parent (keeping where it is), then the world matrix */
        int32_t entity = eng_entity_index(engine, id);
        if (entity >= 0) {
            eng_entity_set_parent(engine, entity,
                                  ic->parent != 0 ? eng_entity_index(engine, ic->parent) : -1, true);
        }
    }
    if (ic->has_matrix) nmo_engine_set_entity_world_matrix(engine, id, ic->world, true);
    /* The modules' members (kernel/object/object_kind.h) */
    eng_saved_parts_apply(engine, id, &ic->parts);
    eng_curve_properties_t curve;
    if (ic->has_curve_points) eng_curve_set_points(engine,id,&ic->curve_points);
    if (ic->curve_mask != 0 && eng_curve_get_properties(engine,id,&curve)) {
        if (ic->curve_mask & ENG_CURVE_OPEN) curve.opened = ic->curve_properties.opened;
        if (ic->curve_mask & ENG_CURVE_STEPS) curve.step_count = ic->curve_properties.step_count;
        if (ic->curve_mask & ENG_CURVE_FITTING) curve.fitting_coeff = ic->curve_properties.fitting_coeff;
        eng_curve_set_properties(engine,id,&curve);
    }
    eng_curvepoint_properties_t point;
    if (ic->curvepoint_mask != 0 && eng_curvepoint_get_properties(engine,id,&point)) {
        if (ic->curvepoint_mask & ENG_CURVEPOINT_TCB) {
            point.bias = ic->curvepoint_properties.bias;
            point.tension = ic->curvepoint_properties.tension;
            point.continuity = ic->curvepoint_properties.continuity;
        }
        if (ic->curvepoint_mask & ENG_CURVEPOINT_LINEAR) point.linear = ic->curvepoint_properties.linear;
        eng_curvepoint_set_properties(engine,id,&point);
    }
}

void eng_restore_ic(nmo_engine_t *engine, nmo_object_id_t id)
{
    const eng_scene_t *scene = eng_current_scene(engine);
    if (eng_in_scene(engine, id) && eng_has_scene_ic(scene, id)) {
        int32_t index = eng_map_get(&scene->ics.map, id);
        eng_ic_t ic = NMO_ARRAY_DATA(eng_ic_t, &scene->ics.list)[index]; /* applying may store others */
        eng_apply_state(engine, id, &ic);
    }
}

uint32_t eng_save_state(nmo_engine_t *engine, nmo_object_id_t id, uint32_t handle)
{
    eng_ic_t value;
    if (!eng_capture_state(engine, id, &value)) return 0;
    eng_ic_t *slot = handle != 0 && handle <= engine->saved_states.count ? &NMO_ARRAY_DATA(eng_ic_t, &engine->saved_states)[handle - 1] : NULL;
    if (slot != NULL) {
        eng_release_ic(engine->world_allocator, slot);
    } else if (NMO_ARRAY_PUSH(&engine->saved_states, engine->world_allocator, slot)) {
        handle = (uint32_t)engine->saved_states.count;
    } else {
        eng_release_ic(engine->world_allocator, &value);
        return 0;
    }
    *slot = value;
    return handle;
}

bool eng_read_state(nmo_engine_t *engine, nmo_object_id_t id, uint32_t handle)
{
    if (handle == 0 || handle > engine->saved_states.count) {
        return false;
    }
    eng_ic_t state = NMO_ARRAY_DATA(eng_ic_t, &engine->saved_states)[handle - 1];
    eng_apply_state(engine, id, &state);
    return true;
}

void eng_free_ics(eng_ics_t *ics)
{
    for (size_t i = 0; i < ics->list.count; i++) {
        eng_release_ic(ics->map.allocator, &NMO_ARRAY_DATA(eng_ic_t, &ics->list)[i]);
    }
    nmo_array_dispose(&ics->list);
    eng_map_release(&ics->map);
}

void eng_free_saved_states(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->saved_states.count; i++) {
        eng_release_ic(engine->world_allocator, &NMO_ARRAY_DATA(eng_ic_t, &engine->saved_states)[i]);
    }
    nmo_array_dispose(&engine->saved_states);
}

void nmo_engine_save_initial_condition(nmo_engine_t *engine, nmo_object_id_t object)
{
    if (engine != NULL && eng_in_scene(engine, object)) eng_save_ic(engine, object);
}

void nmo_engine_restore_initial_condition(nmo_engine_t *engine, nmo_object_id_t object)
{
    if (engine != NULL) eng_restore_ic(engine, object);
}

/* Walk the hierarchy in depth-first order, without including the root. */
static void apply_descendant_ics(nmo_engine_t *engine, int32_t entity, bool save)
{
    for (int32_t child = eng_entity_at(engine, entity)->first_child; child >= 0;
         child = eng_entity_at(engine, child)->next_sibling) {
        nmo_object_id_t id = eng_entity_at(engine, child)->id;
        if (save) nmo_engine_save_initial_condition(engine, id);
        else nmo_engine_restore_initial_condition(engine, id);
        apply_descendant_ics(engine, child, save);
    }
}

void nmo_engine_apply_descendant_initial_conditions(nmo_engine_t *engine, nmo_object_id_t root, bool save)
{
    int32_t entity = engine != NULL ? eng_entity_index(engine, root) : -1;
    if (entity >= 0) apply_descendant_ics(engine, entity, save);
}

uint32_t nmo_engine_object_save_state(nmo_engine_t *engine, nmo_object_id_t object, uint32_t handle)
{
    return engine != NULL ? eng_save_state(engine, object, handle) : 0;
}

bool nmo_engine_object_read_state(nmo_engine_t *engine, nmo_object_id_t object, uint32_t handle)
{
    return engine != NULL && eng_read_state(engine, object, handle);
}

/* Dynamic objects back to their initial conditions (nmo_engine_restore_*) */
/* The 3D entity classes whose hierarchy TT Restore Dynamic IC takes (the DLL's list) */
static bool restore_hierarchy_class(int32_t class_id)
{
    switch (class_id) {
    case NMO_CID_3DENTITY: case NMO_CID_CAMERA: case NMO_CID_TARGETCAMERA: case NMO_CID_CURVEPOINT:
    case NMO_CID_SPRITE3D: case NMO_CID_LIGHT: case NMO_CID_TARGETLIGHT: case NMO_CID_CHARACTER:
    case NMO_CID_3DOBJECT: case NMO_CID_BODYPART: case NMO_CID_CURVE:
        return true;
    default:
        return false;
    }
}

static bool is_dynamic(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return eng_map_get(&engine->dynamic.object_map, id) >= 0;
}

static nmo_object_id_t current_mesh_of(nmo_engine_t *engine, nmo_object_id_t id)
{
    const nmo_3dentity_state_t *state = nmo_world_get(engine->world, id, NMO_CID_3DENTITY);
    return state != NULL ? nmo_world_ref(engine->world, id, &state->current_mesh) : 0;
}

/* The object's initial value read back, a dynamic one's current mesh kept; false without one */
static bool restore_dynamic(nmo_engine_t *engine, nmo_object_id_t id, bool keep_mesh)
{
    if (!eng_in_scene(engine, id) || !eng_has_scene_ic(eng_current_scene(engine), id)) {
        return false;
    }
    nmo_object_id_t mesh = keep_mesh && is_dynamic(engine, id) ? current_mesh_of(engine, id) : 0;
    eng_restore_ic(engine, id);
    if (mesh != 0) {
        eng_entity_set_current_mesh(engine, id, mesh);
    }
    return true;
}

bool nmo_engine_restore_dynamic_condition(nmo_engine_t *engine, nmo_object_id_t id)
{
    bool restore_children = restore_hierarchy_class(nmo_world_class(engine->world, id));
    restore_dynamic(engine, id, restore_children);
    return restore_children && eng_entity_index(engine, id) >= 0;
}

void nmo_engine_restore_first_child_conditions(nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t entity = eng_entity_index(engine, id);
    if (entity < 0) return;
    int32_t count = 0;
    for (int32_t c = eng_entity_at(engine, entity)->first_child; c >= 0; c = eng_entity_at(engine, c)->next_sibling) {
        count++;
    }
    for (int32_t i = 0; i < count; i++) {
        int32_t first = eng_entity_at(engine, entity)->first_child;
        if (first < 0) {
            break;
        }
        nmo_object_id_t child = eng_entity_at(engine, first)->id;
        bool dynamic = is_dynamic(engine, child);
        if (!restore_dynamic(engine, child, true)) {
            break;
        }
        if (dynamic) {
            eng_entity_set_parent(engine, eng_entity_index(engine, child), entity, true);
        }
    }
}

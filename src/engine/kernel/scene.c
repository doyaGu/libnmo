/**
 * @file scene.c
 * @brief Initial conditions of the level scene's objects (CKScene's object
 *        initial values), of what the engine models.
 */

#include "../engine_internal.h"
#include "engine/nmo_engine_object.h"
#include "engine/nmo_engine_scene.h"
#include "format/nmo_chunk.h"

#include "object/builtin/nmo_targetlight_schemas.h"

#include "format/nmo_object.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_id_remap.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_curve_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_light_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_object_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_sprite3d_schemas.h"
#include "object/builtin/nmo_targetcamera_schemas.h"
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

typedef struct eng_saved_local {
    nmo_object_id_t id;
    nmo_guid_t type;
    uint32_t size;
    uint8_t *data;
    nmo_chunk_t *custom;
    bool myself;
    bool setting;
    bool has_value;
} eng_saved_local_t;

typedef struct eng_behavior_snapshot {
    nmo_allocator_t *storage;
    nmo_object_id_t id;
    int32_t visibility;
    unsigned refs;
    uint32_t child_count, local_count;
    struct eng_behavior_snapshot **children;
    eng_saved_local_t *locals;
} eng_behavior_snapshot_t;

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
    *entry = (eng_saved_local_t){.id = param->id, .type = param->type, .size = param->size,
                                 .myself = param->myself, .setting = param->setting};
    if (entry->myself) return true;
    const nmo_saver_manager_t *manager = nmo_type_registry_get_type_manager(engine->types, entry->type);
    if (entry->size != 0) {
        entry->data = eng_storage_calloc(engine->region_storage, 1, entry->size);
        if (entry->data == NULL) return false;
        memcpy(entry->data, param->data, entry->size);
    }
    if (manager != NULL && manager->serialize != NULL) {
        nmo_arena_t *arena = nmo_arena_create(engine->runtime_allocator, 4096);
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
        eng_storage_free(engine->region_storage, entry->data);
        entry->data = NULL;
    } else {
        entry->has_value = true;
    }
    return true;
}

eng_behavior_snapshot_t *eng_capture_behavior(nmo_engine_t *engine, int32_t index)
{
    const eng_node_t node = engine->nodes.data[index];
    eng_behavior_snapshot_t *saved = eng_storage_calloc(engine->region_storage, 1, sizeof(*saved));
    if (saved == NULL) return NULL;
    saved->storage = engine->region_storage;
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
            const eng_param_t *param = &engine->params.data[local];
            if (eng_map_get(&engine->destroyed, param->id) >= 0) continue;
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
    uint8_t *bytes = calloc(1, type->size);
    if (bytes == NULL) return;
    const eng_param_t *previous = &engine->params.data[index];
    if (previous->size == type->size && nmo_guid_equals(previous->type, saved->type)) {
        memcpy(bytes, previous->data, type->size);
    }
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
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
        eng_map_get(&engine->destroyed, saved->id) < 0 &&
        eng_map_get(&engine->param_map, saved->id) == index) {
        eng_param_t *param = &engine->params.data[index];
        if (eng_param_resize(param, type->size)) {
            memcpy(param->data, bytes, type->size);
            param->type = saved->type;
            param->type_desc = type;
        }
    }
    nmo_arena_destroy(arena);
    free(bytes);
}

static void eng_apply_behavior(nmo_engine_t *engine, nmo_object_id_t id,
                                const eng_behavior_snapshot_t *saved)
{
    int32_t node = eng_map_get(&engine->node_map, id);
    if (node < 0 || eng_map_get(&engine->destroyed, id) >= 0) return;
    eng_set_object_visibility(engine, id, saved->visibility);
    for (uint32_t i = 0; i < saved->child_count; ++i) {
        eng_apply_behavior(engine, saved->children[i]->id, saved->children[i]);
    }
    for (uint32_t i = 0; i < saved->local_count; ++i) {
        const eng_saved_local_t *entry = &saved->locals[i];
        if (eng_map_get(&engine->destroyed, entry->id) >= 0) continue;
        int32_t local = eng_map_get(&engine->param_map, entry->id);
        if (local < 0) continue;
        eng_param_t *param = &engine->params.data[local];
        param->setting = entry->setting;
        param->disabled = false;
        param->message_delete_after_use = false;
        param->myself = entry->myself;
        if (param->myself) {
            int32_t owner = eng_map_get(&engine->node_map, param->myself_of);
            eng_set_myself(engine, param, owner >= 0 ? engine->nodes.data[owner].owner : 0);
        } else if (entry->custom != NULL) {
            apply_custom_local(engine, entry, local);
        } else if (entry->has_value && eng_param_resize(param, entry->size)) {
            param->type = entry->type;
            param->type_desc = nmo_type_registry_find_by_guid(engine->types, entry->type);
            if (entry->size != 0) memcpy(param->data, entry->data, entry->size);
        }
    }
    eng_block_callback(engine, node, NMO_ENGINE_MSG_READSTATE);
}

typedef struct eng_legacy_attribute_ic {
    nmo_beobject_state_t state;
    nmo_arena_t *arena;
    eng_saved_refs_t refs;
} eng_legacy_attribute_ic_t;

static void eng_release_ic(nmo_allocator_t *storage, eng_ic_t *ic)
{
    eng_release_behavior_snapshot(ic->behavior);
    if (ic->legacy_attributes != NULL) {
        eng_legacy_attribute_ic_t *attributes = ic->legacy_attributes;
        nmo_beobject_vtable.destroy(&attributes->state, NULL, NULL);
        nmo_arena_destroy(attributes->arena);
    }
    if (ic->has_array) eng_array_release(&ic->array);
    eng_grid_release_snapshot(ic->grid);
    eng_storage_free(storage, ic->curve_points.ids);
}

/* Take ownership of the value only after its replacement can be stored. */
static nmo_status_t eng_store_ic(eng_ics_t *ics, const eng_ic_t *value)
{
    int32_t index = eng_map_get(&ics->map, value->id);
    eng_ic_t *ic = NULL;
    if (index >= 0) {
        ic = &ics->list.data[index];
        eng_release_ic(ics->map.allocator, ic);
    } else if (ENG_STORAGE_PUSH(ics->map.allocator, ics->list, ic)) {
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
    eng_ic_t *value = &source->ics.list.data[index];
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
    eng_behavior_snapshot_t *snapshot = scene->ics.list.data[index].behavior;
    return snapshot != NULL ? remap_behavior_snapshot(engine, snapshot, from, to) : NMO_OK;
}

bool eng_reserve_scene_ic(eng_scene_t *scene, nmo_object_id_t id)
{
    eng_ics_t *ics = &scene->ics;
    int32_t index = eng_map_get(&ics->map, id);
    return index >= 0 ||
        (eng_storage_reserve(ics->map.allocator, (void **)&ics->list.data, &ics->list.capacity, ics->list.count + 1u,
                          sizeof(*ics->list.data)) && eng_map_put(&ics->map, id, -1));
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

/* Non-file parameter payloads name objects by their saved file IDs. Translate
 * the tracked slots (including nested chunks) to the engine's ID namespace. */
static nmo_status_t capture_custom_local(nmo_allocator_t *storage, const eng_module_t *module, const nmo_chunk_t *payload,
                                          nmo_chunk_t **out)
{
    if (payload == NULL || (payload->chunk_options & NMO_CHUNK_OPTION_FILE) != 0) return NMO_OK;
    nmo_arena_t *arena = nmo_arena_create(storage, 4096);
    if (arena == NULL) return NMO_ERR_NOMEM;
    nmo_chunk_t *copy = nmo_chunk_clone(payload, arena);
    nmo_status_t status = copy != NULL ? NMO_OK : NMO_ERR_NOMEM;
    size_t count = module->repo != NULL ? nmo_object_repository_get_count(module->repo) : 0u;
    nmo_id_remap_entry_t *entries = count != 0 ? malloc(count * sizeof(*entries)) : NULL;
    if (count != 0 && entries == NULL) status = NMO_ERR_NOMEM;
    if (status == NMO_OK) {
        size_t filled = 0;
        for (size_t i = 0; i < count; i++) {
            const nmo_object_t *object = nmo_object_repository_get_by_index(module->repo, i);
            if (object == NULL) continue;
            entries[filled++] = (nmo_id_remap_entry_t){.old_id = object->file_id != 0 ? object->file_id : object->id,
                .new_id = eng_module_id(module, object->id)};
        }
        const nmo_id_remap_t remap = {.entries = entries, .count = filled, .needs_scan = 1};
        status = nmo_chunk_remap_object_ids(copy, &remap);
    }
    free(entries);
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
                entry->data = eng_storage_calloc(engine->region_storage, 1, entry->size);
                if (entry->data != NULL) memcpy(entry->data, &id, entry->size);
                else status = NMO_ERR_NOMEM;
                entry->has_value = status == NMO_OK;
            } else if (nmo_guid_equals(base->type_guid, CKPGUID_OBJECTARRAY) &&
                       (base->mode == CKPARAM_MODE_SUBCHUNK || base->mode == CKPARAM_MODE_BUFFER)) {
                entry->has_value = eng_collection_state_bytes(engine->region_storage, module, base, own_ids, &entry->data, &entry->size);
                if (!entry->has_value) status = NMO_ERR_NOMEM;
            } else if (base->mode == CKPARAM_MODE_SUBCHUNK &&
                       nmo_type_registry_get_type_manager(engine->types, base->type_guid) != NULL) {
                status = capture_custom_local(engine->region_storage, module, base->subchunk, &entry->custom);
            } else if (base->mode == CKPARAM_MODE_BUFFER || base->mode == CKPARAM_MODE_MANAGER) {
                entry->has_value = eng_parameter_state_bytes(engine->region_storage, module, base, type != NULL ? type->size : 0,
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
    eng_behavior_snapshot_t *saved = status == NMO_OK ? eng_storage_calloc(engine->region_storage, 1, sizeof(*saved)) : NULL;
    if (status == NMO_OK && saved == NULL) status = NMO_ERR_NOMEM;
    if (saved != NULL) {
        saved->storage = engine->region_storage;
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
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    if (arena == NULL) return NMO_ERR_NOMEM;
    const eng_module_t *module = eng_module_of(engine, id, NULL);
    const nmo_type_runtime_t runtime = {.types = engine->types, .ops = engine->operations_registry};
    nmo_deserialize_context_t context = nmo_deserialize_context_create(arena, module->repo, &runtime, 0);
    nmo_chunk_t *saved = nmo_chunk_clone(chunk, arena);
    eng_ic_t ic = {.id = id};
    nmo_status_t status = saved != NULL
        ? eng_decode_behavior_ic(engine, module, id, saved, &context, &ic.behavior) : NMO_ERR_NOMEM;
    if (status == NMO_OK) status = eng_store_ic(ics, &ic);
    if (status != NMO_OK) eng_release_ic(engine->region_storage, &ic);
    nmo_arena_destroy(arena);
    return status;
}

nmo_status_t eng_load_scene_ic(nmo_engine_t *engine, eng_ics_t *ics, nmo_object_id_t id,
                               const nmo_chunk_t *chunk)
{
    if (eng_map_get(&engine->node_map, id) >= 0) return eng_load_behavior_ic(engine, ics, id, chunk);
    nmo_object_t *object = eng_find_object(engine, id);
    if (object == NULL) return NMO_OK;
    bool attributes_only = eng_entity_index(engine, id) < 0 &&
                           object->class_id != NMO_CID_DATAARRAY && object->class_id != NMO_CID_MATERIAL;
    if (attributes_only && !eng_is_child_class(engine, object->class_id, NMO_CID_BEOBJECT)) return NMO_OK;
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_class_id(
        engine->types, attributes_only ? NMO_CID_BEOBJECT : object->class_id);
    if (type == NULL || type->vtable == NULL || type->vtable->deserialize == NULL) {
        return NMO_ERR_NOT_SUPPORTED;
    }
    nmo_arena_t *arena = nmo_arena_create(engine->region_storage, 4096);
    if (arena == NULL) return NMO_ERR_NOMEM;
    nmo_chunk_t *saved = nmo_chunk_clone(chunk, arena);
    if (attributes_only && saved != NULL && nmo_chunk_start_read(saved) == NMO_OK &&
        nmo_chunk_seek_identifier(saved, CK_STATESAVE_ATTRIBUTES) == NMO_ERR_NOT_FOUND) {
        nmo_arena_destroy(arena);
        return NMO_OK;
    }
    nmo_object_t decoded = {.id = object->id, .class_id = type->class_id,
                            .type_guid = type->guid,
                            .state_size = attributes_only ? sizeof(nmo_beobject_state_t) : object->state_size};
    decoded.state = nmo_arena_alloc(arena, decoded.state_size, NMO_MAX_ALIGN);
    nmo_status_t status = decoded.state != NULL && saved != NULL ? NMO_OK : NMO_ERR_NOMEM;
    const eng_module_t *module = eng_module_of(engine, id, NULL);
    const nmo_type_runtime_t runtime = {.types = engine->types, .ops = engine->operations_registry};
    nmo_deserialize_context_t context = nmo_deserialize_context_create(arena, module->repo, &runtime, 0);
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
    eng_ic_t ic = {.id = id, .attributes_only = attributes_only};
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
                                         engine->region_storage);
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
                ic.curve_points.ids = eng_storage_calloc(engine->region_storage, curve->control_point_count, sizeof(*ic.curve_points.ids));
                if (ic.curve_points.ids == NULL) status = NMO_ERR_NOMEM;
                else for (uint32_t i = 0; i < curve->control_point_count; i++) {
                    ic.curve_points.ids[ic.curve_points.count++] = eng_ic_ref(module, own_ids, &curve->control_point_ids[i]);
                }
            }
        }
    }
    if (status == NMO_OK && !attributes_only) {
        const nmo_sprite3d_state_t *sprite = nmo_type_query_object_get_ancestor_state_by_guid(engine->types,&decoded,CKPGUID_SPRITE3D);
        if (sprite != NULL && nmo_chunk_seek_identifier(saved,CK_STATESAVE_SPRITE3DDATA) == NMO_OK) {
            ic.has_sprite3d = true;
            eng_sprite3d_from_state(engine,id,sprite,&ic.sprite3d);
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
            ic.has_entity_flags = !nmo_type_registry_is_class_derived_from(engine->types,object->class_id,NMO_CID_PLACE) && (entity->has_entityndata_chunk || entity->has_flags_chunk);
            ic.entity_flags = entity->entity_flags;
            ic.has_matrix = entity->has_entityndata_chunk || entity->has_matrix_chunk;
            memcpy(ic.world, entity->world_matrix, sizeof(ic.world));
            ic.has_parent = entity->has_entityndata_chunk || entity->has_parent_chunk;
            ic.parent = eng_ic_ref(module, own_ids, &entity->parent);
        }
        const nmo_targetcamera_state_t *target_camera = nmo_type_query_object_get_ancestor_state_by_guid(engine->types,&decoded,CKPGUID_TARGETCAMERA);
        if (target_camera != NULL && nmo_chunk_seek_identifier(saved,CK_STATESAVE_TCAMERATARGET) == NMO_OK) {
            ic.has_camera_target = true;
            ic.camera_target = eng_ic_ref(module, own_ids, &target_camera->target);
        }
        const nmo_camera_state_t *camera = nmo_type_query_object_get_ancestor_state_by_guid(
            engine->types, &decoded, CKPGUID_CAMERA);
        if (camera != NULL) {
            ic.has_projection_type = camera->has_cameraonly_chunk || camera->has_proj_chunk;
            ic.projection_type = camera->projection_type;
            ic.has_orthographic_zoom = camera->has_cameraonly_chunk || camera->has_ortho_chunk;
            ic.orthographic_zoom = camera->orthographic_zoom;
            ic.has_fov = camera->has_cameraonly_chunk || camera->has_fov_chunk;
            ic.fov = camera->fov;
            ic.has_planes = camera->has_cameraonly_chunk || camera->has_planes_chunk;
            ic.near_plane = camera->near_plane;
            ic.far_plane = camera->far_plane;
        }
        const nmo_light_state_t *light = nmo_type_query_object_get_ancestor_state_by_guid(
            engine->types, &decoded, CKPGUID_LIGHT);
        if (light != NULL && light->has_light_data_chunk) {
            ic.has_light = true;
            eng_light_t *l = &ic.light;
            memset(l, 0, sizeof(*l));
            l->id = id;
            l->color[0] = light->light_data.diffuse.r;
            l->color[1] = light->light_data.diffuse.g;
            l->color[2] = light->light_data.diffuse.b;
            l->color[3] = light->light_data.diffuse.a;
            l->active = (light->flags & NMO_LIGHT_FLAG_ACTIVE) != 0;
            l->type = (int32_t)light->light_data.type;
            l->range = light->light_data.range;
            l->attenuation[0] = light->light_data.attenuation0;
            l->attenuation[1] = light->light_data.attenuation1;
            l->attenuation[2] = light->light_data.attenuation2;
            l->hot_spot = light->light_data.inner_spot_cone;
            l->fall_off = light->light_data.outer_spot_cone;
            l->fall_off_shape = light->light_data.falloff;
            l->specular = (light->flags & NMO_LIGHT_FLAG_SPECULAR) != 0;
            const nmo_targetlight_state_t *target_light = nmo_type_query_object_get_ancestor_state_by_guid(
                engine->types, &decoded, CKPGUID_TARGETLIGHT);
            if (target_light != NULL && target_light->has_target) {
                l->target = eng_ic_ref(module, own_ids, &target_light->target);
            }
        }
        if (object->class_id == NMO_CID_MATERIAL) {
            const nmo_material_state_t *material = decoded.state;
            ic.has_material = material->has_material_data != 0;
            if (ic.has_material) eng_material_from_state(engine, id, material, &ic.material);
        }
        if (object->class_id == NMO_CID_DATAARRAY &&
            nmo_chunk_seek_identifier(saved, CK_STATESAVE_DATAARRAYFORMAT) == NMO_OK) {
            ic.has_array = true;
            status = eng_array_from_state(engine, module, id, decoded.state, &ic.array);
        }
    }
    if (status == NMO_OK && (!attributes_only || ic.legacy_attributes != NULL)) status = eng_store_ic(ics, &ic);
    if (created && type->vtable->destroy != NULL) type->vtable->destroy(decoded.state, type, &context);
    if (ic.legacy_attributes == NULL) nmo_arena_destroy(arena);
    if (status != NMO_OK) eng_release_ic(engine->region_storage, &ic);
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
    if (node >= 0 && eng_map_get(&engine->destroyed, id) < 0) {
        memset(out, 0, sizeof(*out));
        out->id = id;
        out->behavior = eng_capture_behavior(engine, node);
        return out->behavior != NULL;
    }
    const eng_array_t *array = eng_find_array(engine, id);
    float world[16];
    bool has_matrix = nmo_engine_entity_world_matrix(engine, id, world);
    uint32_t projection_type = 0;
    bool has_projection_type = eng_camera_projection_type(engine,id,&projection_type);
    float orthographic_zoom = 0.0f;
    bool has_orthographic_zoom = eng_camera_orthographic_zoom(engine,id,&orthographic_zoom);
    float fov = 0.0f;
    bool has_fov = eng_camera_fov(engine,id,&fov);
    float near_plane = 0.0f, far_plane = 0.0f;
    bool has_planes = eng_camera_planes(engine, id, &near_plane, &far_plane);
    nmo_object_t *object = eng_find_object(engine, id);
    uint32_t class_id = object != NULL ? nmo_object_get_class_id(object) : 0u;
    const eng_material_t *material = class_id == NMO_CID_MATERIAL ? eng_material(engine, id) : NULL;
    const eng_light_t *light = has_matrix ? eng_light(engine, id) : NULL;
    const eng_sprite3d_t *sprite = has_matrix ? eng_sprite3d(engine,id) : NULL;
    if (object == NULL && array == NULL && !has_matrix) return false;
    memset(out, 0, sizeof(*out));
    eng_ic_t *ic = out;
    ic->id = id;
    ic->has_array = array != NULL && eng_array_clone(engine, &ic->array, array, false);
    if (array != NULL && !ic->has_array) return false;
    if (class_id == NMO_CID_GRID) {
        ic->grid = eng_grid_capture(engine, id);
        if (ic->grid == NULL) {
            eng_release_ic(engine->region_storage, ic);
            return false;
        }
    }
    ic->has_matrix = has_matrix;
    ic->has_parent = has_matrix;
    if (has_matrix) {
        memcpy(ic->world, world, sizeof(world));
        int32_t entity = eng_entity_index(engine, id);
        ic->has_entity_flags = !nmo_type_registry_is_class_derived_from(engine->types,class_id,NMO_CID_PLACE);
        ic->entity_flags = engine->entities.data[entity].entity_flags;
        int32_t parent = entity >= 0 ? engine->entities.data[entity].parent : -1;
        ic->parent = parent >= 0 ? engine->entities.data[parent].id : 0;
    }
    ic->has_camera_target = has_matrix && nmo_type_registry_is_class_derived_from(engine->types,class_id,NMO_CID_TARGETCAMERA);
    if (ic->has_camera_target) ic->camera_target = eng_camera_target(engine,id);
    ic->has_projection_type = has_projection_type;
    ic->projection_type = projection_type;
    ic->has_orthographic_zoom = has_orthographic_zoom;
    ic->orthographic_zoom = orthographic_zoom;
    ic->has_fov = has_fov;
    ic->fov = fov;
    ic->has_planes = has_planes;
    ic->near_plane = near_plane;
    ic->far_plane = far_plane;
    if (material != NULL) {
        ic->has_material = true;
        ic->material = material->desc;
    }
    if (light != NULL) {
        ic->has_light = true;
        ic->light = *light;
    }
    if (sprite != NULL) { ic->has_sprite3d = true; ic->sprite3d = *sprite; }
    const eng_2d_t *entity_2d = eng_2d_entity(engine, id);
    if (entity_2d != NULL) {
        ic->has_entity_2d = true;
        ic->entity_2d = *entity_2d;
    }
    ic->has_animation_step = eng_animation_current_step(engine, id, &ic->animation_step);
    ic->visibility = eng_object_visibility(engine, id);
    if (eng_curve_get_properties(engine,id,&ic->curve_properties)) ic->curve_mask = ENG_CURVE_PROPERTIES_ALL;
    if (ic->curve_mask != 0) {
        const eng_curve_points_t *points = eng_curve_points(engine,id);
        if (points == NULL || !eng_curve_clone_points(engine->region_storage, &ic->curve_points, points)) { eng_release_ic(engine->region_storage, ic); return false; }
        ic->has_curve_points = true;
    }
    if (eng_curvepoint_get_properties(engine,id,&ic->curvepoint_properties)) ic->curvepoint_mask = ENG_CURVEPOINT_PROPERTIES_ALL;
    return true;
}

bool eng_capture_scene_ic(nmo_engine_t *engine, eng_scene_t *scene, nmo_object_id_t id)
{
    eng_ic_t value;
    if (!eng_capture_state(engine, id, &value)) return false;
    if (eng_store_ic(&scene->ics, &value) == NMO_OK) return true;
    eng_release_ic(engine->region_storage, &value);
    return false;
}

void eng_save_ic(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_capture_scene_ic(engine, eng_current_scene(engine), id);
}

bool eng_has_scene_ic(const eng_scene_t *scene, nmo_object_id_t id)
{
    int32_t index = eng_map_get(&scene->ics.map, id);
    return index >= 0 && scene->ics.list.data[index].id == id;
}

void eng_remove_ic(eng_ics_t *ics, nmo_object_id_t id)
{
    int32_t index = eng_map_get(&ics->map, id);
    if (index >= 0) {
        eng_ic_t *ic = &ics->list.data[index];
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
    if (ic->grid != NULL) eng_grid_restore(engine, id, ic->grid);
    int32_t entity_flags_index = ic->has_entity_flags ? eng_entity_index(engine,id) : -1;
    if (entity_flags_index >= 0) engine->entities.data[entity_flags_index].entity_flags = ic->entity_flags;
    if (ic->has_parent) {
        /* CK3dEntity::Load: the parent (keeping where it is), then the world matrix */
        int32_t entity = eng_entity_index(engine, id);
        if (entity >= 0) {
            eng_entity_set_parent(engine, entity,
                                  ic->parent != 0 ? eng_entity_index(engine, ic->parent) : -1, true);
        }
    }
    if (ic->has_matrix) nmo_engine_set_entity_world_matrix(engine, id, ic->world, true);
    /* CKCamera, CKMaterial and CKLight's own members */
    if (ic->has_camera_target) eng_restore_camera_target(engine,id,ic->camera_target);
    if (ic->has_projection_type) eng_set_camera_projection_type(engine,id,ic->projection_type);
    if (ic->has_orthographic_zoom) eng_set_camera_orthographic_zoom(engine,id,ic->orthographic_zoom);
    if (ic->has_fov) eng_set_camera_fov(engine,id,ic->fov);
    if (ic->has_planes) {
        eng_set_camera_planes(engine, id, ic->near_plane, ic->far_plane);
    }
    eng_material_t *material = ic->has_material ? eng_material(engine, id) : NULL;
    if (material != NULL) {
        material->desc = ic->material;
    }
    eng_light_t *light = ic->has_light ? eng_light(engine, id) : NULL;
    if (light != NULL) {
        nmo_object_id_t target = ic->light.target;
        *light = ic->light;
        light->target = 0;
        eng_set_light_target(engine, id, target); /* the IC's target, with its flags */
    }
    eng_sprite3d_t *sprite = ic->has_sprite3d ? eng_sprite3d(engine,id) : NULL;
    if (sprite != NULL) *sprite = ic->sprite3d;
    if (ic->has_entity_2d) {
        eng_2d_t *entity_2d = eng_2d_entity(engine, id);
        if (entity_2d != NULL) {
            nmo_object_id_t old_parent = entity_2d->parent;
            *entity_2d = ic->entity_2d;
            entity_2d->id = id;
            nmo_object_id_t parent = eng_find_object(engine, entity_2d->parent) != NULL
                ? entity_2d->parent : 0;
            entity_2d->parent = old_parent;
            if (eng_find_object(engine, entity_2d->material) == NULL) entity_2d->material = 0;
            eng_2d_set_parent(engine, id, parent);
        }
    }
    if (ic->has_animation_step) eng_animation_set_current_step(engine, id, ic->animation_step);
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
        eng_ic_t ic = scene->ics.list.data[index]; /* applying may store others */
        eng_apply_state(engine, id, &ic);
    }
}

uint32_t eng_save_state(nmo_engine_t *engine, nmo_object_id_t id, uint32_t handle)
{
    eng_ic_t value;
    if (!eng_capture_state(engine, id, &value)) return 0;
    eng_ic_t *slot = handle != 0 && handle <= engine->saved_states.count ? &engine->saved_states.data[handle - 1] : NULL;
    if (slot != NULL) {
        eng_release_ic(engine->region_storage, slot);
    } else if (ENG_RUNTIME_PUSH(engine, engine->saved_states, slot)) {
        handle = (uint32_t)engine->saved_states.count;
    } else {
        eng_release_ic(engine->region_storage, &value);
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
    eng_ic_t state = engine->saved_states.data[handle - 1];
    eng_apply_state(engine, id, &state);
    return true;
}

void eng_free_ics(eng_ics_t *ics)
{
    for (size_t i = 0; i < ics->list.count; i++) {
        eng_release_ic(ics->map.allocator, &ics->list.data[i]);
    }
    eng_storage_free(ics->map.allocator, ics->list.data);
    eng_map_release(&ics->map);
}

void eng_free_saved_states(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->saved_states.count; i++) {
        eng_release_ic(engine->region_storage, &engine->saved_states.data[i]);
    }
    eng_storage_free(engine->region_storage, engine->saved_states.data);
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
    for (int32_t child = engine->entities.data[entity].first_child; child >= 0;
         child = engine->entities.data[child].next_sibling) {
        nmo_object_id_t id = engine->entities.data[child].id;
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

/**
 * @file document_edit_scene.c
 * @brief Scene edits.
 */

#include "object/nmo_scene_edit.h"
#include "document_internal.h"
#include "document_edit_journal_internal.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "object/builtin/nmo_level_schemas.h"
#include "format/nmo_chunk_api.h"

#include "document_edit_internal.h"

typedef struct scene_object_descs_snapshot {
    nmo_array_t *object_descs;
    size_t previous_count;
    nmo_object_id_t object_id;
} scene_object_descs_snapshot_t;

static nmo_status_t rollback_scene_object_desc_append(
    nmo_document_edit_t *edit,
    void *payload)
{
    (void)edit;
    scene_object_descs_snapshot_t *snapshot =
        (scene_object_descs_snapshot_t *)payload;
    if (snapshot == NULL || snapshot->object_descs == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    size_t count = nmo_array_size(snapshot->object_descs);
    if (count == snapshot->previous_count) {
        return NMO_OK;
    }
    if (count != snapshot->previous_count + 1u) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_scene_object_desc_t *desc =
        NMO_ARRAY_GET(
            nmo_scene_object_desc_t,
            snapshot->object_descs,
            snapshot->previous_count);
    if (desc == NULL ||
        nmo_ref_runtime_id(&desc->ref) != snapshot->object_id) {
        return NMO_ERR_INVALID_STATE;
    }

    return nmo_array_resize(snapshot->object_descs, snapshot->previous_count);
}

nmo_status_t nmo_scene_edit_add_object(
    nmo_document_edit_t *edit,
    nmo_object_id_t scene_id,
    nmo_object_id_t object_id,
    uint32_t flags)
{
    const uint32_t allowed_flags =
        NMO_SCENE_MEMBERSHIP_ACTIVE | NMO_SCENE_MEMBERSHIP_START_ACTIVE;
    if (edit == NULL || edit->finished || scene_id == 0 || object_id == 0 ||
        (flags & ~allowed_flags) != 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    document_edit_checkpoint_t checkpoint = document_edit_checkpoint(edit);
    nmo_object_repository_t *repo = nmo_document_internal_repository(edit->document);
    if (repo == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_object_t *scene_object = nmo_object_repository_find_by_id(repo, scene_id);
    if (scene_object == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    const nmo_type_registry_t *registry = document_edit_type_registry(edit);
    nmo_scene_state_t *scene_state =
        (nmo_scene_state_t *)document_edit_object_state(
            registry, scene_object, NMO_CID_SCENE, CKPGUID_SCENE);
    if (scene_state == NULL) {
        return document_edit_session_object_derives(registry, scene_object, NMO_CID_SCENE)
            ? NMO_ERR_INVALID_STATE
            : NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_object_t *target_object = nmo_object_repository_find_by_id(repo, object_id);
    if (target_object == NULL) {
        return NMO_ERR_NOT_FOUND;
    }

    const nmo_scene_object_desc_t *descs =
        NMO_ARRAY_DATA(nmo_scene_object_desc_t, &scene_state->object_descs);
    size_t existing_count = nmo_array_size(&scene_state->object_descs);
    for (size_t i = 0; i < existing_count; ++i) {
        if (nmo_ref_runtime_id(&descs[i].ref) == object_id) {
            return NMO_ERR_ALREADY_EXISTS;
        }
    }
    nmo_status_t arena_mark_result =
        document_edit_checkpoint_mark_arena(edit, &checkpoint);
    if (arena_mark_result != NMO_OK) {
        return arena_mark_result;
    }

    scene_object_descs_snapshot_t *snapshot =
        (scene_object_descs_snapshot_t *)nmo_document_edit_alloc(
            edit, sizeof(*snapshot), _Alignof(scene_object_descs_snapshot_t));
    if (snapshot == NULL) {
        return document_edit_abort_arena_status(
            edit, checkpoint, NMO_ERR_NOMEM);
    }
    snapshot->object_descs = &scene_state->object_descs;
    snapshot->previous_count = existing_count;
    snapshot->object_id = object_id;

    nmo_status_t push_result =
        document_edit_push_rollback_or_abort(
            edit, checkpoint, rollback_scene_object_desc_append, snapshot);
    if (push_result != NMO_OK) {
        return document_edit_abort_arena_status(
            edit, checkpoint, push_result);
    }

    uint32_t scene_flags = 0;
    if ((flags & NMO_SCENE_MEMBERSHIP_ACTIVE) != 0u) {
        scene_flags |= CK_SCENEOBJECT_ACTIVE;
    }
    if ((flags & NMO_SCENE_MEMBERSHIP_START_ACTIVE) != 0u) {
        scene_flags |= CK_SCENEOBJECT_START_ACTIVATE;
    }

    nmo_status_t reserve_result =
        document_edit_array_reserve(edit, &scene_state->object_descs, 1u);
    if (reserve_result != NMO_OK) {
        return document_edit_abort_arena_status(
            edit, checkpoint, reserve_result);
    }

    nmo_scene_object_desc_t scene_desc = {0};
    scene_desc.ref = nmo_ref_from_id(object_id);
    scene_desc.flags = scene_flags;
    nmo_status_t append_result =
        nmo_array_append(&scene_state->object_descs, &scene_desc);
    if (append_result != NMO_OK) {
        return document_edit_abort_arena_status(
            edit, checkpoint, append_result);
    }

    nmo_document_edit_mark(
        edit,
        NMO_DOCUMENT_EDIT_OBJECT_STATE | NMO_DOCUMENT_EDIT_REFERENCES);
    return document_edit_checkpoint_release_arena(edit, &checkpoint);
}

nmo_status_t nmo_scene_edit_set_level_scene(
    nmo_document_edit_t *edit,
    nmo_object_id_t level_id,
    nmo_object_id_t scene_id)
{
    if (edit == NULL || edit->finished || level_id == 0u || scene_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_object_repository_t *repo = nmo_document_internal_repository(edit->document);
    nmo_arena_t *arena = nmo_document_internal_arena(edit->document);
    const nmo_type_registry_t *registry = document_edit_type_registry(edit);
    if (repo == NULL || arena == NULL || registry == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    nmo_object_t *level_object = nmo_object_repository_find_by_id(repo, level_id);
    nmo_object_t *scene_object = nmo_object_repository_find_by_id(repo, scene_id);
    nmo_level_state_t *level = level_object != NULL
        ? (nmo_level_state_t *)document_edit_object_state(
              registry, level_object, NMO_CID_LEVEL, CKPGUID_LEVEL)
        : NULL;
    const nmo_scene_state_t *scene = scene_object != NULL
        ? (const nmo_scene_state_t *)document_edit_object_state(
              registry, scene_object, NMO_CID_SCENE, CKPGUID_SCENE)
        : NULL;
    if (level == NULL || scene == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    /* the old scene chunk stays in the arena for the undo */
    NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(
        edit, &level->level_scene_chunk, sizeof(level->level_scene_chunk)));
    NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(
        edit, &level->level_scene_id_positions, sizeof(level->level_scene_id_positions)));
    NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(
        edit, &level->level_scene_id_count, sizeof(level->level_scene_id_count)));
    NMO_RETURN_IF_ERROR(nmo_level_scene_set(level, arena, scene));
    nmo_document_edit_mark(edit, NMO_DOCUMENT_EDIT_OBJECT_STATE | NMO_DOCUMENT_EDIT_REFERENCES);
    return NMO_OK;
}

/*
 * Put object `object_id` in every scene object `of_id` is in, the level's own
 * scene too. With `flags`, an object not in a scene yet joins it with them;
 * without, it is in each as `of_id` is (flags and initial value), in it
 * already or not.
 */
static nmo_status_t scene_edit_join_scenes_of(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    nmo_object_id_t of_id,
    const uint32_t *flags)
{
    if (edit == NULL || edit->finished || object_id == 0u || of_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_object_repository_t *repo = nmo_document_internal_repository(edit->document);
    nmo_arena_t *arena = nmo_document_internal_arena(edit->document);
    const nmo_type_registry_t *registry = document_edit_type_registry(edit);
    if (repo == NULL || arena == NULL || registry == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    size_t count = nmo_object_repository_get_count(repo);
    for (size_t i = 0u; i < count; ++i) {
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        if (object == NULL) {
            continue;
        }
        if (nmo_object_get_class_id(object) == NMO_CID_LEVEL) {
            /* the level's own scene, a chunk: replaced, its old one kept for the undo */
            nmo_level_state_t *level = (nmo_level_state_t *)document_edit_object_state(
                registry, object, NMO_CID_LEVEL, CKPGUID_LEVEL);
            if (level == NULL) {
                continue;
            }
            NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(
                edit, &level->level_scene_chunk, sizeof(level->level_scene_chunk)));
            NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(
                edit, &level->level_scene_id_positions, sizeof(level->level_scene_id_positions)));
            NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(
                edit, &level->level_scene_id_count, sizeof(level->level_scene_id_count)));
            nmo_status_t status =
                nmo_level_scene_join(level, arena, object_id, of_id, flags);
            if (status != NMO_OK && status != NMO_ERR_NOT_FOUND) {
                return status;
            }
            if (status == NMO_OK) {
                nmo_document_edit_mark(edit, NMO_DOCUMENT_EDIT_OBJECT_STATE |
                                                  NMO_DOCUMENT_EDIT_REFERENCES);
            }
            continue;
        }
        nmo_scene_state_t *scene = (nmo_scene_state_t *)document_edit_object_state(
            registry, object, NMO_CID_SCENE, CKPGUID_SCENE);
        if (scene == NULL) {
            continue;
        }
        nmo_scene_object_desc_t *descs =
            NMO_ARRAY_DATA(nmo_scene_object_desc_t, &scene->object_descs);
        size_t existing = nmo_array_size(&scene->object_descs);
        const nmo_scene_object_desc_t *of = NULL;
        nmo_scene_object_desc_t *present = NULL;
        for (size_t k = 0u; k < existing; ++k) {
            nmo_object_id_t id = nmo_ref_runtime_id(&descs[k].ref);
            if (id == object_id) {
                present = &descs[k];
            }
            if (id == of_id) {
                of = &descs[k];
            }
        }
        if (of == NULL || (present != NULL && flags != NULL)) {
            continue;
        }
        nmo_scene_object_desc_t entry = {.ref = nmo_ref_from_id(object_id)};
        if (flags != NULL) {
            entry.flags = *flags;
        } else {
            entry.flags = of->flags;
            entry.initial_value =
                of->initial_value != NULL ? nmo_chunk_clone(of->initial_value, arena) : NULL;
            entry.reserved = of->reserved != NULL ? nmo_chunk_clone(of->reserved, arena) : NULL;
            if ((of->initial_value != NULL && entry.initial_value == NULL) ||
                (of->reserved != NULL && entry.reserved == NULL)) {
                return NMO_ERR_NOMEM;
            }
        }
        if (present != NULL) {
            /* the old entry comes back on undo; its chunks stay until then */
            NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(edit, present, sizeof(*present)));
            *present = entry;
            nmo_document_edit_mark(edit, NMO_DOCUMENT_EDIT_OBJECT_STATE |
                                              NMO_DOCUMENT_EDIT_REFERENCES);
            continue;
        }
        scene_object_descs_snapshot_t *snapshot =
            (scene_object_descs_snapshot_t *)nmo_document_edit_alloc(
                edit, sizeof(*snapshot), _Alignof(scene_object_descs_snapshot_t));
        if (snapshot == NULL) {
            return NMO_ERR_NOMEM;
        }
        snapshot->object_descs = &scene->object_descs;
        snapshot->previous_count = existing;
        snapshot->object_id = object_id;
        /* storage the append may outgrow stays until the edit ends */
        NMO_RETURN_IF_ERROR(document_edit_array_reserve(edit, &scene->object_descs, 1u));
        NMO_RETURN_IF_ERROR(document_edit_push_rollback(
            edit, rollback_scene_object_desc_append, snapshot));
        NMO_RETURN_IF_ERROR(nmo_array_append(&scene->object_descs, &entry));
        nmo_document_edit_mark(edit, NMO_DOCUMENT_EDIT_OBJECT_STATE |
                                          NMO_DOCUMENT_EDIT_REFERENCES);
    }
    return NMO_OK;
}

nmo_status_t nmo_scene_edit_copy_membership(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    nmo_object_id_t like_id)
{
    return scene_edit_join_scenes_of(edit, object_id, like_id, NULL);
}

nmo_status_t nmo_scene_edit_add_to_scenes_of(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    nmo_object_id_t owner_id)
{
    /* CKSceneObjectDesc::Init */
    const uint32_t flags = CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET;
    return scene_edit_join_scenes_of(edit, object_id, owner_id, &flags);
}

nmo_status_t nmo_scene_edit_set_object_flags(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    uint32_t flags)
{
    if (edit == NULL || edit->finished || object_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_object_repository_t *repo = nmo_document_internal_repository(edit->document);
    nmo_arena_t *arena = nmo_document_internal_arena(edit->document);
    const nmo_type_registry_t *registry = document_edit_type_registry(edit);
    if (repo == NULL || arena == NULL || registry == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    size_t count = nmo_object_repository_get_count(repo);
    for (size_t i = 0u; i < count; ++i) {
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        if (object == NULL) {
            continue;
        }
        if (nmo_object_get_class_id(object) == NMO_CID_LEVEL) {
            nmo_level_state_t *level = (nmo_level_state_t *)document_edit_object_state(
                registry, object, NMO_CID_LEVEL, CKPGUID_LEVEL);
            if (level == NULL) {
                continue;
            }
            NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(
                edit, &level->level_scene_chunk, sizeof(level->level_scene_chunk)));
            NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(
                edit, &level->level_scene_id_positions, sizeof(level->level_scene_id_positions)));
            NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(
                edit, &level->level_scene_id_count, sizeof(level->level_scene_id_count)));
            nmo_status_t status =
                nmo_level_scene_set_object_flags(level, arena, object_id, flags);
            if (status != NMO_OK && status != NMO_ERR_NOT_FOUND) {
                return status;
            }
            if (status == NMO_OK) {
                nmo_document_edit_mark(edit, NMO_DOCUMENT_EDIT_OBJECT_STATE |
                                                  NMO_DOCUMENT_EDIT_REFERENCES);
            }
            continue;
        }
        nmo_scene_state_t *scene = (nmo_scene_state_t *)document_edit_object_state(
            registry, object, NMO_CID_SCENE, CKPGUID_SCENE);
        if (scene == NULL) {
            continue;
        }
        nmo_scene_object_desc_t *descs =
            NMO_ARRAY_DATA(nmo_scene_object_desc_t, &scene->object_descs);
        size_t existing = nmo_array_size(&scene->object_descs);
        for (size_t k = 0u; k < existing; ++k) {
            if (nmo_ref_runtime_id(&descs[k].ref) == object_id) {
                NMO_RETURN_IF_ERROR(
                    nmo_document_edit_snapshot_bytes(edit, &descs[k].flags, sizeof(descs[k].flags)));
                descs[k].flags = flags;
                nmo_document_edit_mark(edit, NMO_DOCUMENT_EDIT_OBJECT_STATE);
                break;
            }
        }
    }
    return NMO_OK;
}

/* Undo for the environment fields of a scene */
static nmo_status_t document_edit_snapshot_scene_environment(
    nmo_document_edit_t *edit,
    nmo_scene_state_t *scene_state)
{
    void *const fields[] = {
        &scene_state->background_color, &scene_state->ambient_light_color,
        &scene_state->fog_mode,         &scene_state->fog_color,
        &scene_state->fog_start,        &scene_state->fog_end,
        &scene_state->fog_density,
    };
    const size_t sizes[] = {
        sizeof(scene_state->background_color), sizeof(scene_state->ambient_light_color),
        sizeof(scene_state->fog_mode),         sizeof(scene_state->fog_color),
        sizeof(scene_state->fog_start),        sizeof(scene_state->fog_end),
        sizeof(scene_state->fog_density),
    };
    for (size_t i = 0u; i < sizeof(fields) / sizeof(fields[0]); ++i) {
        nmo_status_t status = nmo_document_edit_snapshot_bytes(edit, fields[i], sizes[i]);
        if (status != NMO_OK) {
            return status;
        }
    }
    return NMO_OK;
}

nmo_status_t nmo_scene_edit_set_environment(
    nmo_document_edit_t *edit,
    nmo_object_id_t scene_id,
    const nmo_scene_environment_settings_t *settings)
{
    if (edit == NULL || edit->finished || scene_id == 0u ||
        settings == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_object_repository_t *repo =
        nmo_document_internal_repository(edit->document);
    if (repo == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_object_t *scene_object = nmo_object_repository_find_by_id(repo, scene_id);
    if (scene_object == NULL) {
        return NMO_ERR_NOT_FOUND;
    }

    const nmo_type_registry_t *registry = document_edit_type_registry(edit);
    nmo_scene_state_t *scene_state =
        (nmo_scene_state_t *)document_edit_object_state(
            registry, scene_object, NMO_CID_SCENE, CKPGUID_SCENE);
    if (scene_state == NULL) {
        return document_edit_session_object_derives(registry, scene_object, NMO_CID_SCENE)
            ? NMO_ERR_INVALID_STATE
            : NMO_ERR_INVALID_ARGUMENT;
    }

    /* the fields set, not the whole state: its list of objects moves when an
       add grows it, and that add keeps its own undo */
    nmo_status_t status = document_edit_snapshot_scene_environment(edit, scene_state);
    if (status != NMO_OK) {
        return status;
    }

    if (settings->has_background_color) {
        scene_state->background_color = document_edit_pack_argb(
            settings->background_color[0],
            settings->background_color[1],
            settings->background_color[2],
            settings->background_color[3]);
    }
    if (settings->has_ambient_light) {
        scene_state->ambient_light_color = document_edit_pack_argb(
            settings->ambient_light[0],
            settings->ambient_light[1],
            settings->ambient_light[2],
            settings->ambient_light[3]);
    }
    if (settings->has_fog) {
        scene_state->fog_mode = settings->fog_mode;
        scene_state->fog_color = document_edit_pack_argb(
            settings->fog_color[0],
            settings->fog_color[1],
            settings->fog_color[2],
            settings->fog_color[3]);
        scene_state->fog_start = settings->fog_start;
        scene_state->fog_end = settings->fog_end;
        scene_state->fog_density = settings->fog_density;
    }

    nmo_document_edit_mark(edit, NMO_DOCUMENT_EDIT_OBJECT_STATE);
    return NMO_OK;
}

nmo_status_t nmo_scene_edit_set_active_camera(
    nmo_document_edit_t *edit,
    nmo_object_id_t scene_id,
    nmo_object_id_t camera_id)
{
    if (edit == NULL || edit->finished || scene_id == 0u ||
        camera_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_object_repository_t *repo =
        nmo_document_internal_repository(edit->document);
    if (repo == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_object_t *scene_object = nmo_object_repository_find_by_id(repo, scene_id);
    if (scene_object == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    const nmo_type_registry_t *registry = document_edit_type_registry(edit);
    nmo_scene_state_t *scene_state =
        (nmo_scene_state_t *)document_edit_object_state(
            registry, scene_object, NMO_CID_SCENE, CKPGUID_SCENE);
    if (scene_state == NULL) {
        return document_edit_session_object_derives(registry, scene_object, NMO_CID_SCENE)
            ? NMO_ERR_INVALID_STATE
            : NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_object_t *camera_object =
        nmo_object_repository_find_by_id(repo, camera_id);
    if (camera_object == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    if (!document_edit_session_object_derives(registry, camera_object, NMO_CID_CAMERA)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_status_t status = nmo_document_edit_snapshot_bytes(
        edit, &scene_state->starting_camera, sizeof(scene_state->starting_camera));
    if (status != NMO_OK) {
        return status;
    }

    scene_state->starting_camera = nmo_ref_from_id(camera_id);
    nmo_document_edit_mark(
        edit,
        NMO_DOCUMENT_EDIT_OBJECT_STATE | NMO_DOCUMENT_EDIT_REFERENCES);
    return NMO_OK;
}

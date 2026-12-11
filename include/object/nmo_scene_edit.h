#ifndef NMO_SCENE_EDIT_H
#define NMO_SCENE_EDIT_H

#include "document/nmo_document_edit.h"
#include "object/nmo_object_enum_defs.h"

#include <stdbool.h>
#include <stdint.h>

#define NMO_SCENE_EDIT_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_SCENE_EDIT_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef enum nmo_scene_membership_flags {
    NMO_SCENE_MEMBERSHIP_ACTIVE = 1u << 0,
    NMO_SCENE_MEMBERSHIP_START_ACTIVE = 1u << 1
} nmo_scene_membership_flags_t;

typedef struct nmo_scene_environment_settings {
    bool has_background_color;
    float background_color[4];
    bool has_ambient_light;
    float ambient_light[4];
    bool has_fog;
    VXFOG_MODE fog_mode;
    float fog_color[4];
    float fog_start;
    float fog_end;
    float fog_density;
} nmo_scene_environment_settings_t;

NMO_API nmo_status_t nmo_scene_edit_add_object(
    nmo_document_edit_t *edit,
    nmo_object_id_t scene_id,
    nmo_object_id_t object_id,
    uint32_t flags);

/* Put object `object_id` in every scene object `like_id` is in, as it is
 * there (its flags: whether it starts active; its initial value), the
 * level's own scene too: a copy that is to start as its original does. */
NMO_API nmo_status_t nmo_scene_edit_copy_membership(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    nmo_object_id_t like_id);

/* Put object `object_id` in every scene object `owner_id` is in, the level's
 * own scene too, as CK adds a new script to its owner's scenes
 * (CKBeObject::AddToSelfScenes): starting active and reset, in a scene it is
 * not in yet. */
NMO_API nmo_status_t nmo_scene_edit_add_to_scenes_of(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    nmo_object_id_t owner_id);

/* Update `object_id`'s scene descriptor flags (CK_SCENEOBJECT_*) in every
 * scene it belongs to, including the level's own scene. */
NMO_API nmo_status_t nmo_scene_edit_set_object_flags(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    uint32_t flags);

/* Make level `level_id`'s own scene, the one it launches with, a copy of
 * scene `scene_id` as it is now: its objects and their flags, background,
 * ambient light, fog and starting camera. */
NMO_API nmo_status_t nmo_scene_edit_set_level_scene(
    nmo_document_edit_t *edit,
    nmo_object_id_t level_id,
    nmo_object_id_t scene_id);

NMO_API nmo_status_t nmo_scene_edit_set_environment(
    nmo_document_edit_t *edit,
    nmo_object_id_t scene_id,
    const nmo_scene_environment_settings_t *settings);

NMO_API nmo_status_t nmo_scene_edit_set_active_camera(
    nmo_document_edit_t *edit,
    nmo_object_id_t scene_id,
    nmo_object_id_t camera_id);

#ifdef __cplusplus
}
#endif

#endif /* NMO_SCENE_EDIT_H */

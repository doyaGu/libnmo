#ifndef NMO_ENTITY_EDIT_H
#define NMO_ENTITY_EDIT_H

#include "core/nmo_error.h"
#include "object/nmo_object_enum_defs.h"
#include "nmo_types.h"

#define NMO_ENTITY_EDIT_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENTITY_EDIT_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_document_edit nmo_document_edit_t;

typedef struct nmo_entity_camera_settings {
    float fov;
    float near_plane;
    float far_plane;
} nmo_entity_camera_settings_t;

typedef struct nmo_entity_light_settings {
    float diffuse[4];
    float range;
    VXLIGHT_TYPE type;
} nmo_entity_light_settings_t;

NMO_API nmo_status_t nmo_entity_edit_set_camera_settings(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    const nmo_entity_camera_settings_t *settings);

NMO_API nmo_status_t nmo_entity_edit_set_parent(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    nmo_object_id_t parent_id);

/* Show or hide a 3D entity (VX_MOVEABLE_VISIBLE, CK3dEntity::Show). */
NMO_API nmo_status_t nmo_entity_edit_set_visible(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    bool visible);

NMO_API nmo_status_t nmo_entity_edit_set_world_matrix(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    const float matrix[16]);

NMO_API nmo_status_t nmo_entity_edit_set_camera_target(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    nmo_object_id_t target_id);

NMO_API nmo_status_t nmo_entity_edit_set_light_settings(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    const nmo_entity_light_settings_t *settings);

NMO_API nmo_status_t nmo_entity_edit_set_light_target(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    nmo_object_id_t target_id);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENTITY_EDIT_H */

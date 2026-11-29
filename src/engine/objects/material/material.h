/**
 * @file objects/material/material.h
 * @brief Materials in their run time state: the file's, then the changes
 *        blocks make, and the material effect ports (objects/material/materials.c).
 */

#ifndef ENG_OBJECTS_MATERIAL_MATERIAL_H
#define ENG_OBJECTS_MATERIAL_MATERIAL_H

#include "../../kernel/base/base.h"
#include "../../kernel/entity3d/transform.h"
#include "engine/nmo_engine_render.h"

#include "object/builtin/nmo_material_schemas.h"

typedef struct eng_effect_port {
    nmo_guid_t type;
    const char *name;
} eng_effect_port_t;
/* A CKMaterial once a block changed it or the host asked for it: the file's, then the changes */
typedef struct eng_material {
    nmo_object_id_t id;
    nmo_engine_material_t desc;
} eng_material_t;

/* The material module's state (the engine's materials) */
typedef struct eng_materials {
    ENG_VEC(eng_material_t) materials;
    eng_map_t material_map;
    ENG_VEC(eng_effect_port_t) custom_effect_ports;
} eng_materials_t;

const eng_effect_port_t *eng_material_effect_port(const nmo_engine_t *engine, int32_t index);
/* The material as it is now, made from the file's the first time; NULL for no CKMaterial */
eng_material_t *eng_material(nmo_engine_t *engine, nmo_object_id_t id);
/* Decode a material's saved members, including references in its module. */
void eng_material_from_state(const nmo_engine_t *engine, nmo_object_id_t id,
                              const nmo_material_state_t *state, nmo_engine_material_t *out);
/* A material made at run time (CreateObject(CKCID_MATERIAL)), with CKMaterial's defaults */
eng_material_t *eng_material_new(nmo_engine_t *engine, nmo_object_id_t id);
/* A texture with a transparent color: RCKTexture::SetAsCurrent tests alpha > 0 with it */
bool eng_texture_keyed(const nmo_engine_t *engine, nmo_object_id_t texture);

/* The module's manager, which src/engine/modules.c adds to every engine */
extern const eng_manager_desc_t eng_materials_desc;

/* The module's object kind, which src/engine/modules.c adds to every engine */
extern const eng_object_kind_t eng_material_kind;

#endif /* ENG_OBJECTS_MATERIAL_MATERIAL_H */

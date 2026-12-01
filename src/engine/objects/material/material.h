/**
 * @file objects/material/material.h
 * @brief Materials as the world keeps them, the effect parameter values blocks
 *        set, and the material effect ports (objects/material/materials.c).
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
/* The run time value of a material's texture generation effect parameter (a CKParameter of the
   material's, VXEFFECT_TEXGEN's or VXEFFECT_TEXGENREF's), once a block set it */
typedef struct eng_material_texgen {
    nmo_object_id_t material;
    int32_t texgen;
    nmo_object_id_t referential;
} eng_material_texgen_t;

/* The material module's state: the effect parameter values blocks set and the effect ports */
typedef struct eng_materials {
    ENG_VEC(eng_material_texgen_t) texgens;
    eng_map_t texgen_map;
    ENG_VEC(eng_effect_port_t) custom_effect_ports;
} eng_materials_t;

const eng_effect_port_t *eng_material_effect_port(const nmo_engine_t *engine, int32_t index);
/* The world's CKMaterial, to read; NULL for no material (or a destroyed one) */
const nmo_material_state_t *eng_material(const nmo_engine_t *engine, nmo_object_id_t id);
/* The same, to write; a material written at run time saves its material data */
nmo_material_state_t *eng_material_mut(nmo_engine_t *engine, nmo_object_id_t id);
/* The material's texture (its first); 0 for none or a destroyed one */
nmo_object_id_t eng_material_texture(const nmo_engine_t *engine, nmo_object_id_t id);
/* Sets the material's texture (its first); false for no material */
bool eng_material_set_texture(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t texture);
/* A block set the material's texture generation effect parameter (0 for none) */
bool eng_material_set_texgen(nmo_engine_t *engine, nmo_object_id_t id, int32_t texgen,
                             nmo_object_id_t referential);
/* Decode a material's saved members, including references in its module. */
void eng_material_from_state(const nmo_engine_t *engine, nmo_object_id_t id,
                              const nmo_material_state_t *state, nmo_engine_material_t *out);
/* A texture with a transparent color: RCKTexture::SetAsCurrent tests alpha > 0 with it */
bool eng_texture_keyed(const nmo_engine_t *engine, nmo_object_id_t texture);

/* The module's manager, which src/engine/modules.c adds to every engine */
extern const eng_manager_desc_t eng_materials_desc;

/* The module's object kind, which src/engine/modules.c adds to every engine */
extern const eng_object_kind_t eng_material_kind;

#endif /* ENG_OBJECTS_MATERIAL_MATERIAL_H */

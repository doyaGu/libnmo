/**
 * @file engine_render_material.h
 * @brief Materials in their run time state: the file's, then the changes
 *        blocks make, and the material effect ports (render/materials.c).
 */

#ifndef ENG_RENDER_MATERIAL_H
#define ENG_RENDER_MATERIAL_H

#include "engine_render.h"

#include "object/builtin/nmo_material_schemas.h"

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

#endif /* ENG_RENDER_MATERIAL_H */

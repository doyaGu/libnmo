/**
 * @file transform_internal.h
 * @brief Internal helpers shared across the 3D entity transform translation units.
 */

#ifndef ENG_KERNEL_ENTITY3D_TRANSFORM_INTERNAL_H
#define ENG_KERNEL_ENTITY3D_TRANSFORM_INTERNAL_H

#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_curve.h"

#include "format/nmo_object.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_curve_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_ref.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define ENG_EPSILON 1.1920929e-7f /* FLT_EPSILON, VxMath's EPSILON */

static inline float eng_vector_dot(const eng_vector_t *a, const eng_vector_t *b)
{
    return a->x * b->x + a->y * b->y + a->z * b->z;
}

static inline eng_vector_t eng_matrix_row(const eng_matrix_t *m, int row)
{
    eng_vector_t v = {m->m[row][0], m->m[row][1], m->m[row][2]};
    return v;
}

static inline void eng_matrix_set_row(eng_matrix_t *m, int row, const eng_vector_t *v)
{
    m->m[row][0] = v->x;
    m->m[row][1] = v->y;
    m->m[row][2] = v->z;
}

eng_entity_t *eng_entity_at(nmo_engine_t *engine, int32_t index);
eng_matrix_t eng_entity_inverse(nmo_engine_t *engine, int32_t index);
void eng_entity_unlink(nmo_engine_t *engine, int32_t index);
void eng_entity_link(nmo_engine_t *engine, int32_t index, int32_t parent_index);
void eng_entity_local_changed(nmo_engine_t *engine, int32_t index, bool keep_children);
const nmo_mesh_state_t *eng_entity_mesh(nmo_engine_t *engine, int32_t index,
                                        nmo_object_id_t *out_mesh,
                                        nmo_mesh_state_t *runtime);

#endif /* ENG_KERNEL_ENTITY3D_TRANSFORM_INTERNAL_H */

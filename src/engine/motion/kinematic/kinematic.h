#ifndef ENG_MOTION_KINEMATIC_KINEMATIC_H
#define ENG_MOTION_KINEMATIC_KINEMATIC_H

#include "../../kernel/entity3d/transform.h"

bool eng_kinematic_set_effectors(nmo_engine_t *engine, nmo_object_id_t chain,
    nmo_object_id_t start, nmo_object_id_t end);
bool eng_kinematic_effectors(const nmo_engine_t *engine, nmo_object_id_t chain,
    nmo_object_id_t *start, nmo_object_id_t *end);

/* CKKinematicChain::IKSetEffectorPos in world space. Only the connected
 * BodyPart hierarchy from start to end participates; the pivot and local
 * translations remain fixed. Failed constraint steps restore the pose. */
bool eng_kinematic_set_position(nmo_engine_t *engine, nmo_object_id_t start,
    nmo_object_id_t end, const eng_vector_t *position);

/* The module's object kind, which src/engine/modules.c adds to every engine */
extern const eng_object_kind_t eng_kinematic_chain_kind;

#endif /* ENG_MOTION_KINEMATIC_KINEMATIC_H */

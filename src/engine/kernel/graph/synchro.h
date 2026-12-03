/**
 * @file kernel/graph/synchro.h
 * @brief CKSynchroObject and CKCriticalSectionObject as they are at run time:
 *        who arrived at a rendezvous and who passed it, who is in a critical
 *        section. Made from the saved state the first time a block asks.
 */

#ifndef ENG_KERNEL_GRAPH_SYNCHRO_H
#define ENG_KERNEL_GRAPH_SYNCHRO_H

#include "../base/base.h"

typedef struct eng_synchro {
    nmo_object_id_t id;
    int32_t max_waiters;                  /* CKSynchroObject::m_MaxWaiters */
    nmo_array_t /* nmo_object_id_t */ arrived;     /* m_Arrived, in arrival order */
    nmo_array_t /* nmo_object_id_t */ passed;      /* m_Passed */
    nmo_object_id_t in_section;           /* CKCriticalSectionObject::m_ObjectInSection */
    bool is_state;                        /* a CKStateObject */
    bool state_active;                    /* CKStateObject::IsStateActive */
} eng_synchro_t;

/* The synchro module's state is managed via ENG_MANAGER_SLOT_SYNCHROS in synchro.c. */

/* kernel/graph/synchro.c */
/* Number of instantiated runtime synchro/section/state entries. */
size_t eng_synchro_count(const nmo_engine_t *engine);
/* The synchro, critical section or state object `id` now; NULL when it is none of them. */
eng_synchro_t *eng_synchro(nmo_engine_t *engine, nmo_object_id_t id);
/* CKSynchroObject::CanIPassRendezVous: `asker` arrives; true once all the waiters have. */
bool eng_rendezvous_pass(nmo_engine_t *engine, eng_synchro_t *synchro, nmo_object_id_t asker);
/* CKCriticalSectionObject::EnterCriticalSection and LeaveCriticalSection */
bool eng_critical_enter(eng_synchro_t *section, nmo_object_id_t asker);
bool eng_critical_leave(eng_synchro_t *section, nmo_object_id_t asker);

/* The module's manager, which src/engine/modules.c adds to every engine */
extern const eng_manager_desc_t eng_synchros_desc;

/* The module's object kinds, which src/engine/modules.c adds to every engine */
extern const eng_object_kind_t eng_synchro_kind;
extern const eng_object_kind_t eng_criticalsection_kind;
extern const eng_object_kind_t eng_state_kind;

#endif /* ENG_KERNEL_GRAPH_SYNCHRO_H */

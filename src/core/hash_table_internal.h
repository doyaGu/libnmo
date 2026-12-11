#ifndef NMO_HASH_TABLE_INTERNAL_H
#define NMO_HASH_TABLE_INTERNAL_H

#include "core/nmo_hash_table.h"

/* For reversible edits of tables with plain keys and values. Take transfers
 * ownership without disposal. Restore reuses capacity in reverse edit order,
 * skipping the optional tombstone cleanup that can allocate on insertion. */
nmo_status_t nmo_hash_table_take_entry(nmo_hash_table_t *table, const void *key, void *value);
nmo_status_t nmo_hash_table_restore_entry(
    nmo_hash_table_t *table, const void *key, const void *value);

#endif

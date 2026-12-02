/** @file database.h Registration of the TT database building blocks. */

#ifndef NMO_BB_TT_DATABASE_H
#define NMO_BB_TT_DATABASE_H

#include "engine/nmo_engine.h"

typedef struct tt_database tt_database_t;

nmo_status_t tt_database_register_manager(nmo_engine_t *runtime);
tt_database_t *tt_database_active(nmo_engine_t *runtime);
nmo_status_t tt_database_set_file(tt_database_t *database, const char *name, bool scrambled);
void tt_database_clear(tt_database_t *database);
nmo_status_t tt_database_register_array(tt_database_t *database, const char *name);
nmo_status_t tt_database_load_array(tt_database_t *database, const char *array_name,
                                    bool auto_register);
nmo_status_t tt_database_save(const tt_database_t *database);

nmo_status_t bb_tt_register_database(nmo_engine_t *engine);

#endif /* NMO_BB_TT_DATABASE_H */

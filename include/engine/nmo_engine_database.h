/** @file nmo_engine_database.h Access to runtime data-array databases. */

#ifndef NMO_ENGINE_DATABASE_H
#define NMO_ENGINE_DATABASE_H

#include "engine/nmo_engine.h"

#define NMO_ENGINE_DATABASE_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_DATABASE_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_engine_database nmo_engine_database_t;

/** Install the runtime database manager for .tdb files. */
NMO_API nmo_status_t nmo_engine_database_register_manager(nmo_engine_t *engine);
/**
 * Borrow the active database, or NULL when unavailable. Use it for the
 * current synchronous operation on the engine thread. An input evaluation
 * may change manager activity while the operation uses the selected database.
 */
NMO_API nmo_engine_database_t *nmo_engine_database_active(nmo_engine_t *engine);

/** Select the host file name and whether to scramble it. An empty name keeps both settings. */
NMO_API nmo_status_t nmo_engine_database_set_file(nmo_engine_database_t *database,
                                                 const char *name, bool scrambled);
/** Forget the file and all registered array names. */
NMO_API void nmo_engine_database_clear(nmo_engine_database_t *database);
/** Add a name to the save list, in insertion order. A duplicate returns NMO_ERR_ALREADY_EXISTS. */
NMO_API nmo_status_t nmo_engine_database_register_array(nmo_engine_database_t *database,
                                                       const char *name);
/**
 * Load the named array through the host resolver. A matched chunk replaces
 * the array shape before decoding its contents. Auto-registration also takes
 * effect at that point, so a later format error can leave partial changes.
 * Returns NMO_ERR_CANT_OPEN_FILE, NMO_ERR_INVALID_FORMAT or NMO_ERR_NOT_FOUND
 * for an unreadable file, invalid data or a missing array respectively.
 */
NMO_API nmo_status_t nmo_engine_database_load_array(nmo_engine_database_t *database,
                                                   const char *name, bool auto_register);
/**
 * Write the registered arrays through the host writer. Returns
 * NMO_ERR_NOT_FOUND for a missing registered array or NMO_ERR_CANT_WRITE_FILE
 * when no write can be made.
 */
NMO_API nmo_status_t nmo_engine_database_save(const nmo_engine_database_t *database);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_DATABASE_H */

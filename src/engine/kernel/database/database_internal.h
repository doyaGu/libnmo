/** @file database_internal.h Region-owned database manager state. */

#ifndef NMO_ENGINE_DATABASE_INTERNAL_H
#define NMO_ENGINE_DATABASE_INTERNAL_H

#include "../../engine_internal.h"
#include "engine/nmo_engine_database.h"

struct nmo_engine_database {
    nmo_engine_t *engine;
    char *file;
    bool crypted;
    ENG_VEC(char *) arrays;
};

#endif /* NMO_ENGINE_DATABASE_INTERNAL_H */

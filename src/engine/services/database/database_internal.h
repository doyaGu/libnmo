/** @file database_internal.h Region-owned database manager state. */

#ifndef ENG_SERVICES_DATABASE_DATABASE_INTERNAL_H
#define ENG_SERVICES_DATABASE_DATABASE_INTERNAL_H

#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_database.h"

struct nmo_engine_database {
    nmo_engine_t *engine;
    char *file;
    bool crypted;
    ENG_VEC(char *) arrays;
};

#endif /* ENG_SERVICES_DATABASE_DATABASE_INTERNAL_H */

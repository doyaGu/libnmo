/**
 * @file bb_fixture.h
 * @brief The engine fixture with every block pack registered, for the block tests.
 */

#ifndef NMO_TEST_BB_FIXTURE_H
#define NMO_TEST_BB_FIXTURE_H

#include "engine_fixture.h"

#include "bb/nmo_bb_physics.h"
#include "bb/nmo_bb_terratools.h"
#include "bb/nmo_bb_virtools.h"

static inline nmo_status_t fixture_register_packs(nmo_engine_t *engine)
{
    nmo_status_t status = nmo_bb_virtools_register(engine);
    if (status == NMO_OK) {
        status = nmo_bb_physics_register(engine);
    }
    return status == NMO_OK ? nmo_bb_terratools_register(engine) : status;
}

static inline void fixture_commit(engine_fixture_t *f, const nmo_engine_options_t *options)
{
    fixture_make_engine(f, options, fixture_register_packs);
}

#endif /* NMO_TEST_BB_FIXTURE_H */

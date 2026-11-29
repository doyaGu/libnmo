/**
 * @file engine_modules.h
 * @brief The engine's composition (src/engine/modules.c): the one place that
 *        names the engine's modules and adds them to an engine.
 */

#ifndef ENG_MODULES_H
#define ENG_MODULES_H

#include "engine_base.h"

/* Set up every built-in module for a new engine and add its managers, the
   kernel's lifecycle managers and the CK managers the engine always has */
nmo_status_t eng_modules_register(nmo_engine_t *engine);

#endif /* ENG_MODULES_H */

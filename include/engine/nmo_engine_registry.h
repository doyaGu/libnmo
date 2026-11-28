/** @file nmo_engine_registry.h Typed access to the engine's registry. */

#ifndef NMO_ENGINE_REGISTRY_H
#define NMO_ENGINE_REGISTRY_H

#include "engine/nmo_engine.h"

#define NMO_ENGINE_REGISTRY_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_REGISTRY_API_TIER NMO_API_TIER_ADVANCED_C
#define NMO_ENGINE_REGISTRY_TEXT_SIZE 256

#ifdef __cplusplus
extern "C" {
#endif

NMO_API bool nmo_engine_registry_read_int(const nmo_engine_t *engine, nmo_engine_registry_root_t root,
    const char *section, const char *name, int32_t *out);
NMO_API bool nmo_engine_registry_read_float(const nmo_engine_t *engine, nmo_engine_registry_root_t root,
    const char *section, const char *name, float *out);
/** Read a decimal integer or the bits of a value written as a floating-point entry. */
NMO_API bool nmo_engine_registry_read_word(const nmo_engine_t *engine, nmo_engine_registry_root_t root,
    const char *section, const char *name, uint32_t *out);
NMO_API void nmo_engine_registry_write_int(nmo_engine_t *engine, const char *section,
    const char *name, int32_t value);
NMO_API void nmo_engine_registry_write_float(nmo_engine_t *engine, const char *section,
    const char *name, float value);

/** Report a missing entry or an unsupported parameter column at the point it occurs. */
typedef void (*nmo_engine_registry_array_error_fn)(void *user, const char *entry, nmo_status_t status);
/** Read cell values from Local Machine. Continue across missing entries. */
NMO_API void nmo_engine_registry_read_array(nmo_engine_t *engine, const char *section,
    nmo_object_id_t array, const char *name, nmo_engine_registry_array_error_fn on_error, void *user);
/** Write cell values to Current User. Completed writes survive a later column or path error. */
NMO_API nmo_status_t nmo_engine_registry_write_array(nmo_engine_t *engine, const char *section,
    nmo_object_id_t array);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_REGISTRY_H */

/**
 * @file nmo_type_keyboard.h
 * @brief Keyboard Key values: DirectInput scan codes and their names.
 */

#ifndef NMO_TYPE_KEYBOARD_H
#define NMO_TYPE_KEYBOARD_H

#include "nmo_types.h"

#define NMO_TYPE_KEYBOARD_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_TYPE_KEYBOARD_API_TIER NMO_API_TIER_PUBLIC_PROTOCOL

#ifdef __cplusplus
extern "C" {
#endif

/** Name of a Keyboard Key value (a DirectInput scan code): "Space", "F1", "Up", ...; NULL if none. */
NMO_API const char *nmo_type_keyboard_key_name(uint32_t key);

/** The scan code a key name spells, as nmo_type_keyboard_key_name() writes it; 0 if none. */
NMO_API uint32_t nmo_type_keyboard_key_from_name(const char *name);

#ifdef __cplusplus
}
#endif

#endif /* NMO_TYPE_KEYBOARD_H */

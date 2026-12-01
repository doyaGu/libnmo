/** @file media.h Media module's manager service interface. */

#ifndef ENG_IO_MEDIA_MEDIA_H
#define ENG_IO_MEDIA_MEDIA_H

#include "../../kernel/object/manager.h"

#define ENG_FONT_MANAGER_GUID NMO_GUID_INIT(0x64fb5810, 0x73262d3b)

typedef struct eng_font_manager_interface {
    eng_manager_interface_t base;
    bool (*coordinates)(nmo_engine_t *engine, void *state, int32_t font, float out[256][6]);
} eng_font_manager_interface_t;

static inline bool eng_font_coordinates(nmo_engine_t *engine, int32_t font, float out[256][6])
{
    void *state = NULL;
    const eng_font_manager_interface_t *service = (const eng_font_manager_interface_t *)
        eng_active_manager_interface(engine, (nmo_guid_t)ENG_FONT_MANAGER_GUID, &state);
    return service != NULL && service->coordinates != NULL &&
           service->coordinates(engine, state, font, out);
}

#endif /* ENG_IO_MEDIA_MEDIA_H */

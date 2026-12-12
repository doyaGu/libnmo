/**
 * @file render_font.c
 * @brief The TrueType file of a font face from the system's font folders.
 *
 * The one place the renderer looks at the host's file system: a host with
 * its fonts elsewhere (or none) gives the renderer a loader of its own.
 */

#include "render_text.h"

#include "platform/nmo_platform.h"

unsigned char *render_font_system(void *user_data, const char *face, bool bold, bool italic)
{
    (void)user_data;
    return nmo_system_font_file(face, bold, italic);
}

/* Text the engine formats */
#include "../../engine_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

/* A new heap string from a printf format, sized exactly. */
char *eng_text_printf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int length = vsnprintf(NULL, 0, format, args);
    va_end(args);
    if (length < 0) {
        return NULL;
    }
    char *text = (char *)malloc((size_t)length + 1u);
    if (text != NULL) {
        va_start(args, format);
        vsnprintf(text, (size_t)length + 1u, format, args);
        va_end(args);
    }
    return text;
}

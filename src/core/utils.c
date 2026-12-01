#include "core/nmo_utils.h"

#include "core/nmo_hex.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char *nmo_text_copy(const char *text, size_t length) {
    if (length == SIZE_MAX || (length > 0 && text == NULL)) {
        return NULL;
    }
    char *copy = (char *)malloc(length + 1u);
    if (copy != NULL) {
        if (length > 0) {
            memcpy(copy, text, length);
        }
        copy[length] = '\0';
    }
    return copy;
}

char *nmo_text_printf(const char *format, ...) {
    if (format == NULL) {
        return NULL;
    }
    va_list args;
    va_start(args, format);
#if defined(_MSC_VER)
    int length = _vscprintf(format, args);
#else
    int length = vsnprintf(NULL, 0, format, args);
#endif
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

char *nmo_text_strdup_or_empty(const char *value) {
    const char *src = value ? value : "";
    return nmo_text_copy(src, strlen(src));
}

char *nmo_text_escape_bytes(const char *value) {
    if (!value) {
        return nmo_text_strdup_or_empty("");
    }

    size_t len = strlen(value);
    if (len > (SIZE_MAX - 1u) / 4u) {
        return NULL;
    }
    size_t max_len = len * 4u + 1u;
    char *out = (char *)malloc(max_len);
    if (!out) {
        return nmo_text_strdup_or_empty("");
    }

    size_t pos = 0;
    const unsigned char *p = (const unsigned char *)value;
    for (; *p; ++p) {
        unsigned char c = *p;
        if (c >= 0x20 && c <= 0x7E) {
            out[pos++] = (char)c;
        } else {
            if (pos + 4 >= max_len) {
                break;
            }
            out[pos++] = '\\';
            out[pos++] = 'x';
            char hex[2];
            nmo_hex_write_byte(hex, (uint8_t)c, true);
            out[pos++] = hex[0];
            out[pos++] = hex[1];
        }
    }
    out[pos] = '\0';
    return out;
}

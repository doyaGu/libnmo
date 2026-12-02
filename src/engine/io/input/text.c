/** @file input_text.c Scan-code translation and caret editing for text input. */

#include "engine/sdk/nmo_engine_input_text.h"

#include <string.h>

#define IS_NO_NUMPAD 1

#define IS_NO_ARROWS 2

/*
 * VxScanCodeToAscii for a US keyboard: the character a scan code types,
 * shifted when a Shift key is down; 0 for none.
 */
static char scan_code_to_ascii(const nmo_engine_t *engine, uint32_t key)
{
    static const char plain[0x3A] = {
        [0x02] = '1', [0x03] = '2', [0x04] = '3', [0x05] = '4', [0x06] = '5', [0x07] = '6',
        [0x08] = '7', [0x09] = '8', [0x0A] = '9', [0x0B] = '0', [0x0C] = '-', [0x0D] = '=',
        [0x0F] = '\t', [0x10] = 'q', [0x11] = 'w', [0x12] = 'e', [0x13] = 'r', [0x14] = 't',
        [0x15] = 'y', [0x16] = 'u', [0x17] = 'i', [0x18] = 'o', [0x19] = 'p', [0x1A] = '[',
        [0x1B] = ']', [0x1E] = 'a', [0x1F] = 's', [0x20] = 'd', [0x21] = 'f', [0x22] = 'g',
        [0x23] = 'h', [0x24] = 'j', [0x25] = 'k', [0x26] = 'l', [0x27] = ';', [0x28] = '\'',
        [0x29] = '`', [0x2B] = '\\', [0x2C] = 'z', [0x2D] = 'x', [0x2E] = 'c', [0x2F] = 'v',
        [0x30] = 'b', [0x31] = 'n', [0x32] = 'm', [0x33] = ',', [0x34] = '.', [0x35] = '/',
        [0x39] = ' ',
    };
    static const char shifted[0x3A] = {
        [0x02] = '!', [0x03] = '@', [0x04] = '#', [0x05] = '$', [0x06] = '%', [0x07] = '^',
        [0x08] = '&', [0x09] = '*', [0x0A] = '(', [0x0B] = ')', [0x0C] = '_', [0x0D] = '+',
        [0x0F] = '\t', [0x10] = 'Q', [0x11] = 'W', [0x12] = 'E', [0x13] = 'R', [0x14] = 'T',
        [0x15] = 'Y', [0x16] = 'U', [0x17] = 'I', [0x18] = 'O', [0x19] = 'P', [0x1A] = '{',
        [0x1B] = '}', [0x1E] = 'A', [0x1F] = 'S', [0x20] = 'D', [0x21] = 'F', [0x22] = 'G',
        [0x23] = 'H', [0x24] = 'J', [0x25] = 'K', [0x26] = 'L', [0x27] = ':', [0x28] = '"',
        [0x29] = '~', [0x2B] = '|', [0x2C] = 'Z', [0x2D] = 'X', [0x2E] = 'C', [0x2F] = 'V',
        [0x30] = 'B', [0x31] = 'N', [0x32] = 'M', [0x33] = '<', [0x34] = '>', [0x35] = '?',
        [0x39] = ' ',
    };
    if (key >= sizeof(plain)) {
        return 0;
    }
    bool shift = nmo_engine_is_key_down(engine, 0x2A) || nmo_engine_is_key_down(engine, 0x36);
    return shift ? shifted[key] : plain[key];
}

/* The caret taken out of the text (RemoveCaret); the caret is 0 after */
void nmo_engine_remove_text_caret(char *str, int *caret, int len)
{
    if (str == NULL || caret == NULL) return;
    if (len <= 0 || *caret < 0 || *caret >= len) {
        *caret = 0;
        return;
    }
    memmove(str + *caret, str + *caret + 1, (size_t)(len - *caret));
    str[len - 1] = '\0';
    *caret = 0;
}

/* PageUp: the caret to the start */
static void is_page_up(char *str, int *caret)
{
    memmove(str + 1, str, (size_t)*caret);
    str[0] = '\b';
    *caret = 0;
}

/* Home: the caret to the start of its line (of the text, on one line) */
static bool is_home(bool multi, char *str, int *caret)
{
    if (*caret <= 0 || str[*caret - 1] == '\n') {
        *caret = 0;
        return false;
    }
    if (!multi) {
        is_page_up(str, caret);
        return true;
    }
    int pos = *caret - 1;
    while (pos > 0 && str[pos] != '\n') {
        pos--;
    }
    char *line = str;
    int start = 0;
    if (str[pos] == '\n') {
        line = str + pos + 1;
        *caret -= pos + 1;
        start = pos + 1;
    }
    memmove(line + 1, line, (size_t)*caret);
    *line = '\b';
    *caret = start;
    return true;
}

/* PageDown: the caret to the end */
static bool is_page_down(int length, char *str, int *caret, int max)
{
    if (*caret >= length - 1) {
        return false;
    }
    nmo_engine_remove_text_caret(str, caret, length);
    str[length] = '\0';
    if (length - 1 == max) {
        char c = str[length - 2];
        str[length - 2] = '\b';
        str[length - 1] = c;
        *caret = length - 2;
    } else {
        str[length - 1] = '\b';
        *caret = length - 1;
    }
    return true;
}

/* End: the caret to the end of its line (of the text, on one line) */
static bool is_end(int length, bool multi, char *str, int *caret, int max)
{
    char *newline = multi ? strchr(str + *caret, '\n') : NULL;
    if (newline == NULL) {
        return is_page_down(length, str, caret, max);
    }
    if (newline == str + *caret) return false;
    memmove(str + *caret, str + *caret + 1, (size_t)(newline - (str + *caret) - 1));
    *caret = (int)(newline - str) - 1;
    str[*caret] = '\b';
    return true;
}

/* A character typed at the caret, the text kept to `size` characters */
static void is_add(char c, char *str, int *caret, int *length, int size)
{
    if (*length - 1 == size && *caret == *length - 2) {
        if (c != '\n') {
            str[*caret + 1] = c;
        }
        return;
    }
    if (*length == size && *caret == *length - 1) {
        if (c == '\n') {
            return;
        }
        str[*caret + 1] = c;
        str[*caret + 2] = '\0';
    } else {
        int end = *length - 1 == size ? size : *length;
        memmove(str + *caret + 1, str + *caret, (size_t)(end - *caret));
        str[(*caret)++] = c;
        str[end + 1] = '\0';
    }
    if (*length <= size) {
        ++*length;
    }
}

/*
 * The text edited at the caret by the keys pressed this frame, each one put
 * in output `key_pos`: arrows and Home/End/Page keys (unless Disable
 * Keyboard Section leaves them out), Backspace, Delete, the keypad,
 * Return on several lines, and the characters the keys type. The End Key
 * on several lines ends the editing, and with `enter_ends` Enter on one.
 */
nmo_engine_text_edit_result_t nmo_engine_edit_text(nmo_engine_t *engine,
    char *str, int *caret, int *length, int size,
    const nmo_engine_text_edit_options_t *options, uint32_t *out_key)
{
    if (out_key != NULL) *out_key = 0;
    if (engine == NULL || str == NULL || caret == NULL || length == NULL || size < 1 ||
        *length < 0 || *length - 1 > size || *caret < 0 || *caret > *length ||
        (*length > size && *caret == *length)) {
        return NMO_ENGINE_TEXT_UNCHANGED;
    }
    bool multi = options != NULL && options->multiline;
    uint32_t end_key = options != NULL ? options->end_key : 0u;
    int disabled = options != NULL ? options->disabled : 0;
    bool enter_ends = options != NULL && options->enter_ends;
    bool changed = false;
    int count = nmo_engine_key_buffer_count(engine);
    for (int i = 0; i < count; i++) {
        uint32_t key = 0;
        bool pressed = false;
        if (!nmo_engine_key_buffer_get(engine, i, &key, &pressed) || !pressed) {
            continue;
        }
        if (out_key != NULL) *out_key = key;
        if (multi ? (end_key != 0 && key == end_key)
                  : (enter_ends && (key == 0x1C || key == 0x9C))) {
            return NMO_ENGINE_TEXT_ENDED;
        }
        /* The keypad's characters, unless Disable Keyboard Section leaves it out */
        static const struct {
            uint32_t key;
            char c;
        } keypad[] = {{0x37, '*'}, {0x47, '7'}, {0x48, '8'}, {0x49, '9'}, {0x4A, '-'},
                      {0x4B, '4'}, {0x4C, '5'}, {0x4D, '6'}, {0x4E, '+'}, {0x4F, '1'},
                      {0x50, '2'}, {0x51, '3'}, {0x52, '0'}, {0x53, '.'}, {0x8D, '='},
                      {0x9C, '\n'}, {0xB3, ','}, {0xB5, '/'}};
        size_t k = 0;
        while (k < sizeof(keypad) / sizeof(keypad[0]) && keypad[k].key != key) {
            k++;
        }
        if (k < sizeof(keypad) / sizeof(keypad[0])) {
            if ((disabled & IS_NO_NUMPAD) == 0) {
                is_add(keypad[k].c, str, caret, length, size);
                changed = true;
            }
            continue;
        }
        bool arrows = (disabled & IS_NO_ARROWS) == 0;
        switch (key) {
        case 0x0E: /* Backspace */
            if (*caret > 0) {
                if (*length - 1 == size && *caret == *length - 2) {
                    str[*caret + 1] = '\0';
                } else {
                    memmove(str + *caret - 1, str + *caret, (size_t)(*length - *caret));
                    --*caret;
                    str[*length - 1] = '\0';
                }
                --*length;
                changed = true;
            }
            break;
        case 0xD3: /* Delete */
            if (*length > 1) {
                if (*length - 1 == size && *caret == *length - 2) {
                    str[*caret + 1] = '\0';
                } else if (*caret < *length - 1) {
                    memmove(str + *caret + 1, str + *caret + 2, (size_t)(*length - *caret - 2));
                    str[*length - 1] = '\0';
                } else {
                    break;
                }
                --*length;
                changed = true;
            }
            break;
        case 0x1C: /* Return types a line break on several lines */
            if (multi) {
                is_add('\n', str, caret, length, size);
                changed = true;
            }
            break;
        case 0xC9: /* Page Up */
            if (arrows && *caret > 0) {
                is_page_up(str, caret);
                changed = true;
            }
            break;
        case 0xC7:
            if (arrows) {
                changed = is_home(multi, str, caret);
            }
            break;
        case 0xD1: /* Page Down */
            if (arrows) {
                changed = is_page_down(*length, str, caret, size);
            }
            break;
        case 0xCF:
            if (arrows) {
                changed = is_end(*length, multi, str, caret, size);
            }
            break;
        case 0xCB: /* Left */
            if (arrows && *caret > 0) {
                str[*caret] = str[*caret - 1];
                str[--*caret] = '\b';
                changed = true;
            }
            break;
        case 0xCD: /* Right */
            if (arrows && *caret < *length - 1 && *caret + 1 < size) {
                str[*caret] = str[*caret + 1];
                str[++*caret] = '\b';
                changed = true;
            }
            break;
        default: {
            char c = scan_code_to_ascii(engine, key);
            if (c != 0 && c != 27) {
                is_add(c, str, caret, length, size);
                changed = true;
            }
            break;
        }
        }
    }
    return changed ? NMO_ENGINE_TEXT_CHANGED : NMO_ENGINE_TEXT_UNCHANGED;
}

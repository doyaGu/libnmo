/**
 * @file nmo_json_util.h
 * @brief Reusable yyjson helpers for safe UTF-8 / lossless text and hex emission.
 */

#ifndef NMO_JSON_UTIL_H
#define NMO_JSON_UTIL_H

#include "nmo_types.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NMO_JSON_UTIL_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_JSON_UTIL_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct yyjson_mut_doc yyjson_mut_doc;
typedef struct yyjson_mut_val yyjson_mut_val;
typedef struct yyjson_val yyjson_val;
typedef struct yyjson_doc yyjson_doc;

/* Preserve valid UTF-8; otherwise map legacy single-byte text as Latin-1.
 * The caller owns the returned string. */
NMO_API char *nmo_text_utf8_dup(const char *str);
NMO_API yyjson_mut_val *nmo_json_make_str_safe(yyjson_mut_doc *doc, const char *str);
NMO_API bool nmo_json_add_str_safe(yyjson_mut_doc *doc, yyjson_mut_val *obj,
                                   const char *key, const char *str);
NMO_API bool nmo_json_add_str_safe_to_arr(yyjson_mut_doc *doc, yyjson_mut_val *arr,
                                          const char *str);

/* `str` as a JSON value that keeps its bytes: the string when it is UTF-8,
 * else {"text": its bytes read as Latin-1, "raw_hex": its bytes, "raw_len"}
 * (names Virtools saves in the system code page). */
NMO_API yyjson_mut_val *nmo_json_make_text_lossless(yyjson_mut_doc *doc, const char *str);

/* The bytes a value of nmo_json_make_text_lossless() holds, malloc'd and
 * NUL-ended (free()): a string's, or an object's "raw_hex". NULL for any
 * other value, or one whose bytes hold a NUL. */
NMO_API char *nmo_json_text_lossless_dup(yyjson_val *val);

/* JSON read back as nmo_json_make_text_lossless() wrote it: each
 * {"text", "raw_hex"} object is the string of its bytes again, so a reader
 * sees a name as the file has it. A string holding bytes that are not UTF-8
 * (as patches were written before) reads too. NULL when it is not JSON. */
NMO_API yyjson_doc *nmo_json_read_lossless(const char *json, size_t len);
/* The same for a document already read (taken over: the one returned, maybe
 * another, is the caller's to free) */
NMO_API yyjson_doc *nmo_json_doc_decode_lossless(yyjson_doc *doc);
NMO_API bool nmo_json_add_int_safe(yyjson_mut_doc *doc, yyjson_mut_val *obj,
                                   const char *key, int64_t val);
NMO_API bool nmo_json_add_uint_safe(yyjson_mut_doc *doc, yyjson_mut_val *obj,
                                    const char *key, uint64_t val);
NMO_API bool nmo_json_add_real_safe(yyjson_mut_doc *doc, yyjson_mut_val *obj,
                                    const char *key, double val);
NMO_API bool nmo_json_add_bool_safe(yyjson_mut_doc *doc, yyjson_mut_val *obj,
                                    const char *key, bool val);
NMO_API bool nmo_json_add_null_safe(yyjson_mut_doc *doc, yyjson_mut_val *obj,
                                    const char *key);
NMO_API bool nmo_json_add_val_safe(yyjson_mut_doc *doc, yyjson_mut_val *obj,
                                   const char *key, yyjson_mut_val *val);
NMO_API bool nmo_json_add_data_hex(yyjson_mut_doc *doc, yyjson_mut_val *obj,
                                   const void *bytes, size_t data_size,
                                   size_t max_bytes, bool uppercase);

#ifdef __cplusplus
}
#endif

#endif /* NMO_JSON_UTIL_H */

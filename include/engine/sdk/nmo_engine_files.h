/** @file nmo_engine_files.h File operations provided by the host. */

#ifndef NMO_ENGINE_FILES_H
#define NMO_ENGINE_FILES_H

#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_FILES_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_FILES_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef enum nmo_engine_file_operation {
    NMO_ENGINE_FILE_REMOVE,
    NMO_ENGINE_DIRECTORY_CREATE,
    NMO_ENGINE_DIRECTORY_REMOVE,
    NMO_ENGINE_DIRECTORY_CHANGE
} nmo_engine_file_operation_t;

/* File names are evaluated only when the host provides the requested operation. */
NMO_API bool nmo_engine_block_copy_file(nmo_engine_block_t *block, int source, int destination, bool overwrite);
NMO_API bool nmo_engine_block_apply_file_operation(nmo_engine_block_t *block,
                                                   nmo_engine_file_operation_t operation, int input);
NMO_API bool nmo_engine_file_exists(nmo_engine_t *engine, const char *name);
NMO_API bool nmo_engine_block_list_directory(nmo_engine_block_t *block, int search, nmo_object_id_t array);
NMO_API const char *nmo_engine_environment_variable(nmo_engine_t *engine, const char *name);
NMO_API const char *nmo_engine_current_directory(const nmo_engine_t *engine);
NMO_API nmo_status_t nmo_engine_replace_path(nmo_engine_t *engine, int32_t category, const char *directory,
                                            const char *old_path, const char *new_path);
/** Read raw bytes through the host file resolver (without search path fallback). Free with nmo_free(nmo_engine_host_allocator(engine), ...). */
NMO_API unsigned char *nmo_engine_read_file(nmo_engine_t *engine, const char *name, size_t *out_size);
/** Write raw bytes through the host file writer callback. */
NMO_API nmo_status_t nmo_engine_write_file(nmo_engine_t *engine, const char *name,
                                           const void *data, size_t size);
/** Read bytes through the resolver and data paths. Free with nmo_free(nmo_engine_host_allocator(engine), ...). */
NMO_API unsigned char *nmo_engine_read_data_file(nmo_engine_t *engine, const char *name, size_t *size);
/** Return whether the file opened. A non-null result is owned and has CRLF converted to LF. */
NMO_API bool nmo_engine_load_text_file(nmo_engine_t *engine, const char *name, char **out);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_FILES_H */

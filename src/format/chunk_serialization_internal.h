#ifndef NMO_CHUNK_SERIALIZATION_INTERNAL_H
#define NMO_CHUNK_SERIALIZATION_INTERNAL_H

#include "format/nmo_chunk.h"
#include "format/nmo_data.h"

struct nmo_chunk_file_context;

/* Validate the storage metadata and measure the VERSION1 envelope without
 * allocating or dereferencing its payload. Shared by file-section planning. */
nmo_status_t nmo_chunk_measure_version1(const nmo_chunk_t *chunk, size_t *out_size);

/* Write a chunk in VERSION1 wire format directly into a caller-provided buffer. */
nmo_status_t nmo_chunk_write_version1_into(const nmo_chunk_t *chunk,
                                           uint8_t *dst,
                                           size_t dst_size,
                                           size_t *out_written);

/* Measure data section total size and optional per-entry chunk wire sizes. */
nmo_status_t nmo_data_section_measure_entries(const nmo_data_section_t *section,
                                              uint32_t file_version,
                                              size_t *out_manager_sizes,
                                              size_t *out_object_sizes,
                                              size_t *out_total_size);

/* Serialize a data section directly into output using pre-measured entry sizes. */
nmo_status_t nmo_data_section_write_direct(const nmo_data_section_t *section,
                                           uint32_t file_version,
                                           const size_t *manager_sizes,
                                           const size_t *object_sizes,
                                           uint8_t *output,
                                           size_t output_size);

/* Clone a canonical (no file_context) serialized chunk into arena and encode
 * its tracked IDs with file_ctx. Returns NULL when the chunk used non-ID
 * file_context features or any ID failed to translate (caller falls back). */
nmo_chunk_t *nmo_chunk_clone_to_file_mode(const nmo_chunk_t *canonical,
                                          const struct nmo_chunk_file_context *file_ctx,
                                          nmo_arena_t *arena);

/* Reads the chunk's sub-chunks from its data again, as parsing does, in place
 * of the ones it lists. For a chunk whose data gained sub-chunks it did not
 * write itself. */
nmo_status_t nmo_chunk_rebuild_sub_chunks(nmo_chunk_t *chunk);

#endif

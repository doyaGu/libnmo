/**
 * @file interface_chunk_internal.h
 * @brief Internal helpers shared across CKBehavior interface chunk units.
 */

#ifndef NMO_INTERFACE_CHUNK_INTERNAL_H
#define NMO_INTERFACE_CHUNK_INTERNAL_H

#include "format/nmo_interface_chunk.h"
#include "format/nmo_chunk_api.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ================================================================
 * Section identifiers for v >= 0x0D sectioned layout
 *
 * CK2's CKBehavior::SaveInterfaceData writes each header and body
 * section behind its own identifier.  SeekIdentifier jumps to the
 * position in the identifier chain, so reads are non-sequential.
 * ================================================================ */

/* Values from Dev.exe reverse-engineering (VirtoolsScriptDeobfuscation).
 * InterfaceDataSectionId(layoutIndex, base) = base + layoutIndex. */
#define DEV_SECTION_HEADER           0xB0010000u
#define DEV_SECTION_OPERATIONS       0xB0020000u
#define DEV_SECTION_LINKS            0xB0030000u
#define DEV_SECTION_LOCAL_PARAMS     0xB0040000u
#define DEV_SECTION_GRAPH_INPUTS     0xB0050000u
#define DEV_SECTION_GRAPH_OUTPUTS    0xB0060000u
#define DEV_SECTION_SCRIPT_HEADER    0xB0070000u
#define DEV_SECTION_COMMENTS         0xB0080000u
#define DEV_SECTION_SHARED_PARAMS    0xB0090000u
#define DEV_SECTION_UNKNOWN_FLAG     0xB00A0000u
#define DEV_SECTION_TOP_MARKER       0xB0000001u
#define DEV_SECTION_SCRIPT_MARKER    0xB0000002u
#define DEV_SECTION_GRAPH_MARKER     0xB0000000u
#define DEV_LEGACY_TOP_MARKER        1u
#define DEV_LEGACY_SCRIPT_MARKER     2u
#define DEV_LEGACY_GRAPH_MARKER      3u
#define DEV_UNKNOWN_FLAG_VALUE       0

#define interface_is_sectioned(data) \
    (((data)->format_flags & NMO_INTERFACE_FORMAT_SECTIONED) != 0u)
#define interface_root_is_graph(data) \
    (((data)->format_flags & NMO_INTERFACE_FORMAT_ROOT_GRAPH) != 0u)

static inline bool nmo_interface_version_is_supported(uint32_t version) {
    return version >= NMO_INTERFACE_VERSION_MIN &&
           version <= NMO_INTERFACE_VERSION_MAX;
}

static inline uint32_t nmo_interface_behavior_section_id(size_t behavior_index, uint32_t base) {
    return (uint32_t)behavior_index + base;
}

static inline bool nmo_interface_extra_sub_has_id2(int32_t value1) {
    return value1 == 2 || value1 == 3 ||
           value1 == 8 || value1 == 9 ||
           value1 == 10 || value1 == 11;
}

uint64_t nmo_interface_snapshot_pixel_hash(
    const nmo_image_desc_t *desc,
    const void *pixels,
    size_t size);

nmo_status_t nmo_interface_optional_seek_identifier(
    nmo_chunk_t *chunk,
    uint32_t id,
    bool *found);

nmo_status_t nmo_interface_parse_parameters(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    uint32_t version,
    nmo_interface_param_set_t *params);

nmo_status_t nmo_interface_parse_graph_io(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    nmo_interface_graph_io_t *out);

nmo_status_t nmo_interface_parse_graph_io_section(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    bool outputs,
    nmo_interface_graph_io_t *out);

nmo_status_t nmo_interface_parse_links(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    nmo_interface_body_t *body,
    bool split_type_and_highlight);

nmo_status_t nmo_interface_parse_operations(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    nmo_interface_body_t *body);

nmo_status_t nmo_interface_parse_comments(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    uint32_t version,
    nmo_interface_body_t *body);

nmo_status_t nmo_interface_parse_extra_data(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    nmo_interface_extra_t *out);

#endif /* NMO_INTERFACE_CHUNK_INTERNAL_H */

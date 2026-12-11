/**
 * @file nmo_sprite_schemas.h
 * @brief Public API for CKSprite schema-based serialization
 *
 * Provides schema definitions and (de)serialization functions for CKSprite.
 * CKSprite extends CK2dEntity with bitmap data for textured 2D elements.
 * 
 * Based on reverse-engineered RCKSprite Load/Save (docs/CK2_3D_reverse_notes.md):
 * - Inherits CK2dEntity serialization (calls parent Load/Save)
 * - Identifiers:
 *   - 0x80000: sprite reference (clone data from another sprite)
 *   - 0x20000: transparent color + boolean flag
 *   - 0x10000: current slot index
 *   - 0x20000000: save options + CKBitmapProperties (v7+)
 *   - Bitmap sections, as CKBitmapData::DumpToChunk writes them: 0x200000 movie
 *     file name, 0x10000000 reader-encoded slots, 0x800000 raw slots, 0x400000
 *     slot file names, 0x40000 obsolete tagged slots (see nmo_bitmap_slots.h)
 */

#ifndef NMO_CKSPRITE_SCHEMAS_H
#define NMO_CKSPRITE_SCHEMAS_H

#include "nmo_types.h"
#include "object/builtin/nmo_2dentity_schemas.h"
#include "object/builtin/nmo_bitmap_slots.h"
#include "object/nmo_ref.h"
#include "object/nmo_object_struct_defs.h"
#include "object/nmo_object_type_common.h"
#include "object/nmo_statesave_ids.h"

#define NMO_SPRITE_SCHEMAS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_SPRITE_SCHEMAS_API_TIER NMO_API_TIER_PUBLIC_PROTOCOL

#ifdef __cplusplus
extern "C" {
#endif

/* Forward declarations */
typedef struct nmo_arena nmo_arena_t;
typedef struct nmo_chunk nmo_chunk_t;

typedef struct nmo_type_descriptor nmo_type_descriptor_t;

/* =============================================================================
 * CKSprite STATE STRUCTURES
 * ============================================================================= */

/**
 * @brief CKSprite state
 * 
 * Represents a 2D sprite with bitmap texture.
 * 
 * Reference: RCKSprite structure in docs/CK2_3D_reverse_notes.md
 * - Inherits CK2dEntity (position, size, hierarchy)
 * - m_BitmapData: pixel data, palette, video format
 * - Transparency: color key for alpha blending
 * - Slot: animation frame index (for sprite sheets)
 * - Reference: can clone data from another sprite
 */
typedef struct nmo_sprite_state {
    nmo_2dentity_state_t entity;      /**< Parent CK2dEntity state */
    
    /* Sprite reference (optional) */
    bool has_sprite_ref;                /**< True if cloning from another sprite */
    nmo_ref_t sprite_ref;               /**< Sprite to clone from (identifier 0x80000) */
    
    /* Bitmap slots (not present if sprite_ref is used) */
    bool has_bitmap_data;               /**< True if the sprite holds its own bitmap */
    nmo_bitmap_slots_t bitmap;          /**< Slots and file names of the bitmap */
    
    /* Video format (identifier 0x40000000), written by later engines */
    bool has_video_format;              /**< True if the section is present */
    uint32_t video_format;              /**< VX_PIXELFORMAT (1 = 32-bit ARGB in the samples) */

    /* Transparency (identifier 0x20000) */
    bool has_transparency;              /**< True if transparency is set */
    bool is_transparent;                /**< Transparency enabled flag */
    uint32_t transparent_color;         /**< Color key (ARGB) */
    
    /* Current slot (identifier 0x10000) */
    bool has_slot;                      /**< True if slot is specified */
    uint32_t current_slot;              /**< Animation frame index */
    
    /* Save options (identifier 0x20000000) */
    bool has_save_options;              /**< True if save options are present */
    uint32_t save_options;              /**< Bitmap save flags */
    uint8_t *bitmap_properties;         /**< CKBitmapProperties blob (v7+) */
    size_t bitmap_properties_size;      /**< Size of properties blob */
    
} nmo_sprite_state_t;

/* =============================================================================
 * CHUNK IDENTIFIERS
 * ============================================================================= */

/** Identifiers RCKSprite passes to CKBitmapData::DumpToChunk and ReadFromChunk */
#define NMO_CKSPRITE_BITMAP_IDS \
    ((nmo_bitmap_slot_ids_t){ \
        .movie = 0x200000u, \
        .reader = 0x10000000u, \
        .raw = 0x800000u, \
        .filenames = 0x400000u, \
        .bitmap2 = 0x40000u, \
    })

/* =============================================================================
 * FUNCTION POINTER TYPES
 * ============================================================================= */

/**
 * @brief CKSprite deserialize function pointer type
 * 
 * @param out_chunk Chunk containing CKSprite data
 * @param arena     Arena for allocations
 * @param out_state Output structure to fill
 * @return Result indicating success or error
 */
typedef nmo_status_t (*nmo_sprite_deserialize_fn)(
    nmo_chunk_t *out_chunk,
    nmo_arena_t *arena,
    nmo_sprite_state_t *out_state);

/**
 * @brief CKSprite serialize function pointer type
 * 
 * @param in_state  Input state structure
 * @param out_chunk Chunk to write to
 * @param arena     Arena for temporary allocations
 * @return Result indicating success or error
 */
typedef nmo_status_t (*nmo_sprite_serialize_fn)(
    const nmo_sprite_state_t *in_state,
    nmo_chunk_t *out_chunk,
    nmo_arena_t *arena);

/* =============================================================================
 * SCHEMA REGISTRATION
 * ============================================================================= */

/**
 * @brief Deserialize CKSprite from chunk (public API)
 * 
 * @param instance State of the class to fill
 * @param chunk    Chunk to read
 * @param type     Type descriptor of the class
 * @param context  Deserialize context (nmo_deserialize_context_t *)
 * @return Result indicating success or error
 */
NMO_API nmo_status_t nmo_sprite_deserialize(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context);

/**
 * @brief Serialize CKSprite to chunk (public API)
 * 
 * @param instance  State of the class to write
 * @param out_chunk Chunk to write to
 * @param type      Type descriptor of the class
 * @param context   Serialize context (nmo_serialize_context_t *)
 * @return Result indicating success or error
 */
NMO_API nmo_status_t nmo_sprite_serialize(
    const void *instance,
    nmo_chunk_t *out_chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_sprite_prepare_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_sprite_remap_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_DECLARE_OBJECT_SCHEMA(nmo_sprite_vtable, nmo_register_sprite_type)

#ifdef __cplusplus
}
#endif

#endif /* NMO_CKSPRITE_SCHEMAS_H */

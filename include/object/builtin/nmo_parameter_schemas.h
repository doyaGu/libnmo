/**
 * @file nmo_parameter_schemas.h
 * @brief Public API for CKParameter family schema-based serialization
 *
 * Provides schema definitions and (de)serialization functions for CKParameter.
 * 
 * CKParameter is the base class for parameters that hold typed data values.
 * It stores a GUID-identified type and a variable-sized buffer.
 * 
 * Based on official Virtools SDK:
 * - CKParameter (reference/src/CKParameter.cpp:245-450)
 */

#ifndef NMO_CKPARAMETER_SCHEMAS_H
#define NMO_CKPARAMETER_SCHEMAS_H

#include "nmo_types.h"
#include "core/nmo_array.h"
#include "core/nmo_guid.h"
#include "object/builtin/nmo_object_schemas.h"
#include "object/nmo_ref.h"
#include "object/nmo_object_type_common.h"
#include "object/nmo_object_enum_defs.h"

#define NMO_PARAMETER_SCHEMAS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_PARAMETER_SCHEMAS_API_TIER NMO_API_TIER_PUBLIC_PROTOCOL

#ifdef __cplusplus
extern "C" {
#endif

/* Forward declarations */
typedef struct nmo_arena nmo_arena_t;
typedef struct nmo_chunk nmo_chunk_t;
typedef struct nmo_object nmo_object_t;
typedef struct nmo_type_registry nmo_type_registry_t;

typedef struct nmo_type_descriptor nmo_type_descriptor_t;

/* =============================================================================
 * CKParameter STATE STRUCTURES
 * ============================================================================= */

/**
 * @brief Parameter data storage mode
 * 
 * CKParameter supports multiple ways to store data:
 * - MODE_BUFFER: Raw buffer (most common)
 * - MODE_OBJECT: Object reference (CK_ID)
 * - MODE_MANAGER: Manager-specific int value
 * - MODE_SUBCHUNK: Custom sub-chunk (SaveLoadFunction)
 * - MODE_NONE: No data (ParameterOut or ParameterOperation placeholder)
 */
typedef CK_PARAMETER_MODE nmo_parameter_mode_t;

/**
 * @brief CKParameter state
 * 
 * Represents a parameter with typed data.
 * The actual data is stored in one of several formats based on mode.
 * 
 * Reference: reference/src/CKParameter.cpp:245-450
 */
typedef struct nmo_parameter_state {
    /* Base CKObject state */
    nmo_object_state_t base;

    /* Parameter type identification */
    nmo_guid_t type_guid;              /**< Parameter type GUID */
    
    /* Storage mode and data */
    nmo_parameter_mode_t mode;       /**< How data is stored */

    /* Whether parameter state was present in chunk */
    bool has_state;
    
    /* Buffer mode (MODE_BUFFER) */
    nmo_array_t buffer_data;           /**< Parameter data buffer (uint8_t) */
    
    /* Object mode (MODE_OBJECT) */
    nmo_ref_t object_ref;              /**< Referenced object */
    
    /* Manager mode (MODE_MANAGER) */
    nmo_guid_t manager_guid;           /**< Manager GUID */
    uint32_t manager_value;            /**< Manager-specific value */
    
    /* Sub-chunk mode (MODE_SUBCHUNK) */
    nmo_chunk_t *subchunk;             /**< Sub-chunk payload */
} nmo_parameter_state_t;

#define CK_PARAM_IDENTIFIER         0x00000040u
#define CK_PARAM_OBJARRAY_ID        0x00000050u
#define CK_PARAM_2DCURVE_ID         0x0000000eu
#define CK_PARAM_2DCURVE_NEW_DATA   0x00000100u
#define CK_PARAM_2DCURVE_PT_SAVED   0x10000000u
#define CK_PARAM_STRUCT_ID          0x12348765u

/** Control point of a serializable CKPGUID_2DCURVE parameter payload. */
typedef struct nmo_curve2d_point {
    float x;
    float y;
    float in_x;
    float in_y;
    float out_x;
    float out_y;
    float tension;
    float continuity;
    float bias;
    uint32_t flags; /**< Bit 0 = use tangents, bit 1 = linear segment. */
} nmo_curve2d_point_t;

/** Member entry encoded into a CKStructSaver parameter sub-chunk. */
typedef struct nmo_parameter_struct_member {
    nmo_guid_t type_guid;
    /** Any nmo_parameter_mode_t lane (BUFFER, OBJECT, NONE, MANAGER, SUBCHUNK). */
    nmo_parameter_mode_t mode;
    const void *buffer_data;
    size_t buffer_size;
    nmo_object_id_t object_id;
    nmo_guid_t manager_guid;
    uint32_t manager_value;
    const nmo_chunk_t *subchunk;
} nmo_parameter_struct_member_t;

/** Object ID mapping callback used when remapping parameter sub-chunks. */
typedef nmo_object_id_t (*nmo_parameter_id_map_fn)(void *user, nmo_object_id_t id);

static inline nmo_object_id_t nmo_parameter_object_id(
    const nmo_parameter_state_t *state)
{
    return state != NULL
        ? nmo_ref_runtime_id(&state->object_ref)
        : NMO_OBJECT_ID_NONE;
}

static inline void nmo_parameter_set_object_id(
    nmo_parameter_state_t *state,
    nmo_object_id_t id)
{
    if (state != NULL) state->object_ref = nmo_ref_from_id(id);
}

/* =============================================================================
 * PUBLIC API
 * ============================================================================= */

NMO_API nmo_status_t nmo_parameter_deserialize(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_parameter_serialize(
    const void *instance,
    nmo_chunk_t *out_chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_parameter_prepare_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_parameter_remap_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_DECLARE_OBJECT_SCHEMA(nmo_parameter_vtable, nmo_register_parameter_type)

/* =============================================================================
 * PARAMETER STATE HELPERS
 * ============================================================================= */

/**
 * @brief Extract mutable base parameter state from a raw state pointer and class ID.
 *
 * Handles CKParameter, CKParameterOut, and CKParameterLocal class IDs.
 * Returns NULL for other class IDs or NULL raw state.
 */
NMO_API nmo_parameter_state_t *nmo_parameter_state_from_raw(
    nmo_class_id_t class_id,
    void *raw_state);

/**
 * @brief Get mutable parameter state from any parameter object class.
 *
 * Handles CKParameter, CKParameterOut, and CKParameterLocal class hierarchy.
 * Returns NULL if object is not a parameter type or has no state.
 */
NMO_API nmo_parameter_state_t *nmo_parameter_get_mutable_state(nmo_object_t *obj);

/**
 * @brief Get const parameter state from any parameter object class.
 */
NMO_API const nmo_parameter_state_t *nmo_parameter_get_state(const nmo_object_t *obj);

/**
 * @brief Type GUID the engine uses for a parameter after load.
 *
 * CKParameter::Load maps four legacy type GUIDs (old message, attribute,
 * time and id) to the current ones. The state keeps the GUID the file holds,
 * because the buffer that goes with it is still in the old layout; use this
 * to look the type up the way the engine does.
 */
NMO_API nmo_guid_t nmo_parameter_effective_type_guid(
    const nmo_parameter_state_t *state);

/**
 * @brief Get a parameter's buffer value as a string.
 *
 * @param obj       Parameter object (CKParameter, CKParameterOut, CKParameterLocal)
 * @param registry  Type registry for type resolution
 * @param out_buf   Output buffer for string representation
 * @param buf_size  Size of output buffer
 * @return NMO_OK on success
 */
NMO_API nmo_status_t nmo_parameter_get_value(
    const nmo_object_t *obj,
    const nmo_type_registry_t *registry,
    char *out_buf,
    size_t buf_size);

/**
 * @brief Encode a CKPGUID_OBJECTARRAY ID list into @p state as a sub-chunk.
 *
 * Allocates the sub-chunk in @p arena and resets buffer/object/manager lanes.
 *
 * @param state Mutable parameter state to update.
 * @param arena Arena owning the constructed sub-chunk.
 * @param ids   Object ID array (may be NULL when @p count == 0).
 * @param count Number of entries in @p ids.
 * @return NMO_OK on success, or an error code on invalid args or allocation failure.
 */
NMO_API nmo_status_t nmo_parameter_set_object_array(
    nmo_parameter_state_t *state,
    nmo_arena_t *arena,
    const nmo_object_id_t *ids,
    size_t count);

/**
 * @brief Encode CK2dCurve control points into @p state as a sub-chunk.
 *
 * Allocates the wrapped sub-chunk pair in @p arena and sets @c type_guid to
 * @c CKPGUID_2DCURVE.
 *
 * @param state         Mutable parameter state to update.
 * @param arena         Arena owning the constructed sub-chunks.
 * @param points        Control point array (may be NULL when @p count == 0).
 * @param count         Number of control points.
 * @param fitting_coeff Fitting coefficient (defaults to 10.0f when <= 0).
 * @return NMO_OK on success, or an error code on invalid args or allocation failure.
 */
NMO_API nmo_status_t nmo_parameter_set_2d_curve(
    nmo_parameter_state_t *state,
    nmo_arena_t *arena,
    const nmo_curve2d_point_t *points,
    size_t count,
    float fitting_coeff);

/**
 * @brief Encode a CKStructSaver member tuple into @p state as a sub-chunk.
 *
 * @param state            Mutable parameter state to update.
 * @param arena            Arena owning the constructed sub-chunks.
 * @param struct_type_guid Parameter type GUID assigned to @p state.
 * @param members          Member descriptor array (may be NULL when @p member_count == 0).
 * @param member_count     Number of entries in @p members.
 * @return NMO_OK on success, or an error code on invalid args or allocation failure.
 */
NMO_API nmo_status_t nmo_parameter_set_struct(
    nmo_parameter_state_t *state,
    nmo_arena_t *arena,
    nmo_guid_t struct_type_guid,
    const nmo_parameter_struct_member_t *members,
    size_t member_count);

/**
 * @brief Decode a CKStructSaver sub-chunk parameter into member descriptors.
 *
 * Allocates @p out_members and decoded payloads in @p arena without modifying
 * @p state->subchunk. Returns @c NMO_ERR_NOT_FOUND when @p state does not carry
 * a CKStructSaver sub-chunk.
 */
NMO_API nmo_status_t nmo_parameter_read_struct(
    const nmo_parameter_state_t *state,
    nmo_arena_t *arena,
    nmo_parameter_struct_member_t **out_members,
    size_t *out_count);

/**
 * @brief Remap object IDs and detach borrowed file contexts inside @p state->subchunk.
 *
 * Handles synthesized or file-loaded CKPGUID_OBJECTARRAY, CKStructSaver, and
 * trackable runtime/file sub-chunks. No-op when @p state->mode != CKPARAM_MODE_SUBCHUNK
 * or @p state->subchunk == NULL.
 */
NMO_API nmo_status_t nmo_parameter_remap_subchunk(
    nmo_parameter_state_t *state,
    nmo_arena_t *arena,
    nmo_parameter_id_map_fn id_map,
    void *id_map_user);

#ifdef __cplusplus
}
#endif

#endif /* NMO_CKPARAMETER_SCHEMAS_H */

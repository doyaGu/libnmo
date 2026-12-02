/**
 * @file nmo_virtools_loader.h
 * @brief Load Virtools data (param types, operations, BBs) from JSON files
 *
 * Reads JSON files produced by VirtoolsDataExporter and registers the data
 * into the appropriate registries. Requires yyjson (via nmo_json target).
 *
 * This is the runtime equivalent of CK2's plugin initialization:
 * - Parameter types   -> nmo_type_registry_t
 * - Operation types   -> nmo_type_registry_t (NMO_TYPE_CATEGORY_OPERATION)
 * - BB prototypes     -> nmo_behavior_registry_t
 */

#ifndef NMO_VIRTOOLS_LOADER_H
#define NMO_VIRTOOLS_LOADER_H

#include "nmo_types.h"
#include "core/nmo_error.h"

#define NMO_VIRTOOLS_LOADER_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_VIRTOOLS_LOADER_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_type_registry nmo_type_registry_t;
typedef struct nmo_operation_registry nmo_operation_registry_t;
typedef struct nmo_bb_registry nmo_behavior_registry_t;
typedef struct nmo_extension_registry nmo_extension_registry_t;

/**
 * @brief Load parameter types from JSON file.
 *
 * Reads virtools_parameter_types.json and registers types into the registry.
 * Types already registered (e.g. core builtin types) are skipped.
 * Enum/flags/struct metadata is also registered.
 *
 * @param registry  Type registry
 * @param path      JSON file path
 * @return NMO_OK on success, error status on parse failure
 */
NMO_API nmo_status_t nmo_virtools_load_param_types(
    nmo_type_registry_t *registry, const char *path);

/**
 * @brief Load operation types from JSON file.
 *
 * Reads virtools_operation_types.json and registers:
 * - Operation GUID→name as NMO_TYPE_CATEGORY_OPERATION in type_registry
 * - Full signatures (p1/p2/result type) in operation_registry (function=NULL)
 *
 * @param type_registry  Type registry (for GUID→name)
 * @param op_registry    Operation registry (for signatures, may be NULL to skip)
 * @param path           JSON file path
 * @return NMO_OK on success
 */
NMO_API nmo_status_t nmo_virtools_load_operations(
    nmo_type_registry_t *type_registry,
    nmo_operation_registry_t *op_registry,
    const char *path);

/**
 * @brief Load the functions the original's plug-ins register for operations.
 *
 * Reads virtools_operation_functions.json and gives each operation already
 * registered in type_registry the functions listed for it, as its engine
 * record's `functions`: the types of their results and inputs, CKPGUID_NONE
 * for an input a function does not take, each set of types once. A function
 * of an operation the registry does not have is left out.
 *
 * @param type_registry  Type registry holding the operations
 * @param path           JSON file path
 * @return NMO_OK on success
 */
NMO_API nmo_status_t nmo_virtools_load_operation_functions(
    nmo_type_registry_t *type_registry,
    const char *path);

/**
 * @brief Load building block prototypes from JSON file.
 *
 * Reads virtools_building_blocks.json (or _ext.json) and registers
 * BB prototypes into the BB registry.
 *
 * @param bb_registry  BB registry
 * @param path         JSON file path
 * @return NMO_OK on success
 */
NMO_API nmo_status_t nmo_virtools_load_building_blocks(
    nmo_behavior_registry_t *bb_registry, const char *path);

/**
 * @brief Load building block local layouts from JSON file.
 *
 * Reads virtools_building_block_layouts.json: for the blocks it lists, the
 * locals and settings in the order their prototypes declare them, which
 * replace those of the prototypes already registered.
 *
 * @param bb_registry  BB registry
 * @param path         JSON file path
 * @return NMO_OK on success
 */
NMO_API nmo_status_t nmo_virtools_load_building_block_layouts(
    nmo_behavior_registry_t *bb_registry, const char *path);

/**
 * @brief Give the registered building blocks the plugins their DLLs declare them under.
 *
 * Reads virtools_plugins.json: each registered prototype whose DLL gives a
 * behavior plugin takes the first one as its plugin_guid, as CK2 declares a
 * DLL's blocks under its first behavior plugin info.
 *
 * @param bb_registry  BB registry
 * @param path         JSON file path
 * @return NMO_OK on success
 */
NMO_API nmo_status_t nmo_virtools_load_building_block_plugins(
    nmo_behavior_registry_t *bb_registry, const char *path);

/**
 * @brief Load Virtools plugin metadata from JSON file.
 *
 * Reads virtools_plugins.json and registers plugin-level metadata into the
 * extension registry. These entries are metadata-only: they have no init()
 * callback and do not load external DLL code.
 *
 * @param ext_registry  Extension registry
 * @param path          JSON file path
 * @return NMO_OK on success
 */
NMO_API nmo_status_t nmo_virtools_load_plugins(
    nmo_extension_registry_t *ext_registry, const char *path);

/**
 * @brief Load all Virtools data from a directory.
 *
 * Looks for virtools_parameter_types.json, virtools_operation_types.json,
 * and virtools_building_blocks.json (+ _ext.json, then the local layouts of
 * virtools_building_block_layouts.json and the blocks' plugins from
 * virtools_plugins.json) in the given directory.
 * Missing files are silently skipped.
 *
 * @param type_registry  Type registry (for param types + operation names)
 * @param op_registry    Operation registry (for operation signatures, may be NULL)
 * @param bb_registry    BB registry (for building blocks)
 * @param data_dir       Directory containing JSON files
 * @return NMO_OK if at least one file loaded successfully
 */
NMO_API nmo_status_t nmo_virtools_load_data_dir(
    nmo_type_registry_t *type_registry,
    nmo_operation_registry_t *op_registry,
    nmo_behavior_registry_t *bb_registry,
    const char *data_dir);

/**
 * @brief Bitflags selecting Virtools JSON catalog artifacts.
 */
typedef enum nmo_virtools_catalog_flag {
    NMO_VIRTOOLS_CATALOG_NONE            = 0u,
    NMO_VIRTOOLS_CATALOG_PARAM_TYPES     = 1u << 0,
    NMO_VIRTOOLS_CATALOG_OPERATIONS      = 1u << 1,
    NMO_VIRTOOLS_CATALOG_OP_FUNCTIONS    = 1u << 2,
    NMO_VIRTOOLS_CATALOG_BUILDING_BLOCKS = 1u << 3,
    NMO_VIRTOOLS_CATALOG_BB_EXT          = 1u << 4,
    NMO_VIRTOOLS_CATALOG_BB_LAYOUTS      = 1u << 5,
    NMO_VIRTOOLS_CATALOG_BB_PLUGINS      = 1u << 6,
    NMO_VIRTOOLS_CATALOG_PLUGINS         = 1u << 7,
    NMO_VIRTOOLS_CATALOG_REQUIRED_DEFAULT =
        NMO_VIRTOOLS_CATALOG_PARAM_TYPES |
        NMO_VIRTOOLS_CATALOG_OPERATIONS |
        NMO_VIRTOOLS_CATALOG_OP_FUNCTIONS |
        NMO_VIRTOOLS_CATALOG_BUILDING_BLOCKS |
        NMO_VIRTOOLS_CATALOG_BB_EXT |
        NMO_VIRTOOLS_CATALOG_BB_LAYOUTS |
        NMO_VIRTOOLS_CATALOG_BB_PLUGINS,
    NMO_VIRTOOLS_CATALOG_ALL =
        NMO_VIRTOOLS_CATALOG_REQUIRED_DEFAULT |
        NMO_VIRTOOLS_CATALOG_PLUGINS
} nmo_virtools_catalog_flag_t;

/**
 * @brief Detailed readiness and cross-reference report for Virtools catalogs.
 */
typedef struct nmo_virtools_catalog_report {
    uint32_t requested_mask;
    uint32_t loaded_mask;
    uint32_t missing_mask;
    uint32_t failed_mask;
    uint32_t mismatched_mask;
    size_t operation_functions_applied;
    size_t unmatched_operation_functions;
    size_t building_block_layouts_applied;
    size_t unmatched_building_block_layouts;
    size_t building_block_plugins_assigned;
    size_t unmatched_building_block_plugin_dlls;
    size_t plugins_registered;
    nmo_status_t first_error;
} nmo_virtools_catalog_report_t;

/**
 * @brief Return a human-readable name for a single catalog flag bit.
 */
NMO_API const char *nmo_virtools_catalog_flag_name(
    nmo_virtools_catalog_flag_t flag);

/**
 * @brief Load Virtools JSON catalogs strictly and verify required artifacts.
 *
 * Unlike nmo_virtools_load_data_dir(), this fails if any artifact selected by
 * @p required_mask is missing, malformed, or fails cross-reference checks,
 * and fails if any existing catalog artifact is malformed. Passing 0 for
 * @p required_mask defaults to the catalogs implied by non-NULL registries.
 *
 * @param type_registry  Type registry (optional if only BB/plugin flags used)
 * @param op_registry    Operation registry (optional)
 * @param bb_registry    BB registry (optional if only type/plugin flags used)
 * @param ext_registry   Extension registry (optional; PLUGINS still validated when NULL)
 * @param data_dir       Directory containing JSON catalog files
 * @param required_mask  Bitmask of @ref nmo_virtools_catalog_flag_t (0 = default for registries)
 * @param out_report     Optional diagnostic report populated on both success and failure
 * @return NMO_OK on full readiness, or explicit error status otherwise
 */
NMO_API nmo_status_t nmo_virtools_load_data_dir_strict(
    nmo_type_registry_t *type_registry,
    nmo_operation_registry_t *op_registry,
    nmo_behavior_registry_t *bb_registry,
    nmo_extension_registry_t *ext_registry,
    const char *data_dir,
    uint32_t required_mask,
    nmo_virtools_catalog_report_t *out_report);

/**
 * @brief Validate a Virtools catalog directory using temporary local registries.
 *
 * Performs a full parse and cross-reference readiness check without mutating
 * caller state. Passing 0 for @p required_mask validates
 * @ref NMO_VIRTOOLS_CATALOG_ALL.
 *
 * @param data_dir       Directory containing JSON catalog files
 * @param required_mask  Bitmask of @ref nmo_virtools_catalog_flag_t (0 = NMO_VIRTOOLS_CATALOG_ALL)
 * @param out_report     Optional diagnostic report populated on both success and failure
 * @return NMO_OK if all required catalogs are present and consistent
 */
NMO_API nmo_status_t nmo_virtools_validate_data_dir(
    const char *data_dir,
    uint32_t required_mask,
    nmo_virtools_catalog_report_t *out_report);

#ifdef __cplusplus
}
#endif

#endif /* NMO_VIRTOOLS_LOADER_H */

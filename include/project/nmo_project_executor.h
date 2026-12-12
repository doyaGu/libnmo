#ifndef NMO_PROJECT_EXECUTOR_H
#define NMO_PROJECT_EXECUTOR_H

#include "core/nmo_allocator.h"
#include "core/nmo_error.h"
#include "nmo_types.h"
#include "object/nmo_context.h"
#include "project/nmo_project_validator.h"

#include <stdbool.h>
#include <stddef.h>

#define NMO_PROJECT_EXECUTOR_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_PROJECT_EXECUTOR_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_project_plan nmo_project_plan_t;

typedef struct nmo_project_report_name_list {
    char **names;
    size_t count;
} nmo_project_report_name_list_t;

typedef struct nmo_project_report_diff {
    nmo_project_report_name_list_t created;
} nmo_project_report_diff_t;

typedef struct nmo_project_report_object_evidence {
    uint32_t plan_handle;
    nmo_object_id_t object_id;
    nmo_class_id_t class_id;
    char *name;
} nmo_project_report_object_evidence_t;

typedef struct nmo_project_report_asset_binding_evidence {
    char *owner_name;
    char *asset_name;
    char *kind;
} nmo_project_report_asset_binding_evidence_t;

typedef struct nmo_project_report_material_texture_slot_evidence {
    char *material_name;
    uint32_t slot;
    char *texture_name;
    char *source_path;
} nmo_project_report_material_texture_slot_evidence_t;

typedef struct nmo_project_report_material_channel_evidence {
    char *material_name;
    bool has_diffuse;
    bool has_ambient;
    bool has_specular;
    bool has_emissive;
    bool has_specular_power;
} nmo_project_report_material_channel_evidence_t;

typedef struct nmo_project_report_script_evidence {
    char *name;
    size_t step_count;
    bool validation_ok;
} nmo_project_report_script_evidence_t;

typedef struct nmo_project_report_sound_binding_evidence {
    char *name;
    char *file;
    char *attached_object_name;
} nmo_project_report_sound_binding_evidence_t;

typedef struct nmo_project_report_animation_controller_evidence {
    uint32_t type;
    uint32_t data_size;
} nmo_project_report_animation_controller_evidence_t;

typedef struct nmo_project_report_animation_morph_key_evidence {
    float time_step;
    uint32_t data_size;
} nmo_project_report_animation_morph_key_evidence_t;

typedef struct nmo_project_report_animation_binding_evidence {
    char *name;
    char *target_name;
    uint32_t format;
    bool has_length;
    float length;
    nmo_project_report_animation_controller_evidence_t *controllers;
    size_t controller_count;
    nmo_project_report_animation_morph_key_evidence_t *morph_keys;
    size_t morph_key_count;
} nmo_project_report_animation_binding_evidence_t;

typedef struct nmo_project_report_evidence {
    nmo_project_report_object_evidence_t *objects;
    size_t object_count;
    nmo_project_report_asset_binding_evidence_t *asset_bindings;
    size_t asset_binding_count;
    nmo_project_report_material_texture_slot_evidence_t *material_texture_slots;
    size_t material_texture_slot_count;
    nmo_project_report_material_channel_evidence_t *material_channels;
    size_t material_channel_count;
    nmo_project_report_script_evidence_t *scripts;
    size_t script_count;
    nmo_project_report_sound_binding_evidence_t *sound_bindings;
    size_t sound_binding_count;
    nmo_project_report_animation_binding_evidence_t *animation_bindings;
    size_t animation_binding_count;
    bool post_save_validate_checked;
    bool post_save_validate_ok;
    bool post_load_checked;
    bool post_load_ok;
} nmo_project_report_evidence_t;

typedef struct nmo_project_report {
    bool ok;
    bool dry_run;
    nmo_project_report_diff_t document_diff;
    nmo_project_report_diff_t scene_diff;
    nmo_project_report_diff_t object_diff;
    nmo_project_report_diff_t asset_diff;
    nmo_project_report_diff_t script_diff;
    nmo_project_report_diff_t group_diff;
    nmo_project_report_diff_t manager_diff;
    nmo_project_validation_report_t validation;
    nmo_project_report_evidence_t evidence;
    char *output_path;
    nmo_allocator_t *allocator;
} nmo_project_report_t;

NMO_API void nmo_project_report_init(nmo_project_report_t *report);
NMO_API void nmo_project_report_init_with_allocator(
    nmo_project_report_t *report,
    nmo_allocator_t *allocator);
NMO_API void nmo_project_report_dispose(nmo_project_report_t *report);

NMO_API bool nmo_project_report_diff_has_created_scene(
    const nmo_project_report_t *report,
    const char *name);

NMO_API bool nmo_project_report_diff_has_created_object(
    const nmo_project_report_t *report,
    const char *name);

NMO_API bool nmo_project_report_diff_has_created_asset(
    const nmo_project_report_t *report,
    const char *name);

NMO_API size_t nmo_project_report_evidence_object_count(
    const nmo_project_report_t *report);

NMO_API size_t nmo_project_report_evidence_asset_binding_count(
    const nmo_project_report_t *report);

NMO_API size_t nmo_project_report_evidence_material_texture_slot_count(
    const nmo_project_report_t *report);

NMO_API size_t nmo_project_report_evidence_material_channel_count(
    const nmo_project_report_t *report);

NMO_API size_t nmo_project_report_evidence_script_count(
    const nmo_project_report_t *report);

NMO_API size_t nmo_project_report_evidence_sound_binding_count(
    const nmo_project_report_t *report);

NMO_API size_t nmo_project_report_evidence_animation_binding_count(
    const nmo_project_report_t *report);

NMO_API const nmo_project_report_object_evidence_t *
nmo_project_report_find_object_evidence_by_name(
    const nmo_project_report_t *report,
    const char *name);

NMO_API const nmo_project_report_object_evidence_t *
nmo_project_report_find_object_evidence_by_handle(
    const nmo_project_report_t *report,
    uint32_t plan_handle);

NMO_API const nmo_project_report_asset_binding_evidence_t *
nmo_project_report_find_asset_binding_evidence(
    const nmo_project_report_t *report,
    const char *asset_name);

NMO_API const nmo_project_report_material_texture_slot_evidence_t *
nmo_project_report_find_material_texture_slot_evidence(
    const nmo_project_report_t *report,
    const char *material_name,
    uint32_t slot);

NMO_API const nmo_project_report_material_channel_evidence_t *
nmo_project_report_find_material_channel_evidence(
    const nmo_project_report_t *report,
    const char *material_name);

NMO_API const nmo_project_report_script_evidence_t *
nmo_project_report_find_script_evidence(
    const nmo_project_report_t *report,
    const char *name);

NMO_API const nmo_project_report_sound_binding_evidence_t *
nmo_project_report_find_sound_binding_evidence(
    const nmo_project_report_t *report,
    const char *name);

NMO_API const nmo_project_report_animation_binding_evidence_t *
nmo_project_report_find_animation_binding_evidence(
    const nmo_project_report_t *report,
    const char *name);

NMO_API nmo_status_t nmo_project_executor_execute_dry_run(
    const nmo_project_plan_t *plan,
    nmo_project_report_t *report);

NMO_API nmo_status_t nmo_project_executor_execute_to_file(
    const nmo_project_plan_t *plan,
    const char *output_path,
    nmo_project_report_t *report);

typedef struct nmo_save_options nmo_save_options_t;
typedef struct nmo_document_optimize_options nmo_document_optimize_options_t;
typedef struct nmo_document_optimize_stats nmo_document_optimize_stats_t;

/* As nmo_project_executor_execute_to_file(), in context `ctx`: its type, block
 * and operation catalogs, as the caller opened it (with its data directory).
 * nmo_project_executor_execute_to_file() makes a context of its own, which
 * finds the catalogs only through $NMO_DATA_DIR. */
/** Parse a UTF-8 project manifest and publish the resulting file atomically. */
NMO_API nmo_status_t nmo_project_generate_json(
    nmo_context_t *ctx, const char *json, size_t size, const char *output_path);

NMO_API nmo_status_t nmo_project_executor_execute_to_file_in(
    nmo_context_t *ctx,
    const nmo_project_plan_t *plan,
    const char *output_path,
    nmo_project_report_t *report);

/* Extended variant accepting optional save options (compression level, durability,
 * NMO_SAVE_CLUSTER_MESHES, etc.) and optional mesh optimization pass options. */
NMO_API nmo_status_t nmo_project_executor_execute_to_file_ex(
    nmo_context_t *ctx,
    const nmo_project_plan_t *plan,
    const char *output_path,
    const nmo_save_options_t *save_options,
    const nmo_document_optimize_options_t *optimize_options,
    nmo_document_optimize_stats_t *out_optimize_stats,
    nmo_project_report_t *report);

#ifdef __cplusplus
}
#endif

#endif /* NMO_PROJECT_EXECUTOR_H */

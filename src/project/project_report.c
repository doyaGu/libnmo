#include "project_executor_internal.h"

#include <string.h>

nmo_allocator_t *project_report_allocator(
    const nmo_project_report_t *report,
    nmo_allocator_t *fallback)
{
    if (report && report->allocator) {
        return report->allocator;
    }
    *fallback = nmo_allocator_default();
    return fallback;
}

char *project_executor_strdup(nmo_allocator_t *alloc, const char *src)
{
    if (!src) {
        return NULL;
    }
    return nmo_strdup(alloc, src);
}

void *project_report_grow_array(
    nmo_allocator_t *alloc,
    void *ptr,
    size_t count,
    size_t elem_size,
    size_t *out_next_count)
{
    size_t next_count = 0u;
    if (!nmo_array_checked_count(count, 1u, elem_size, &next_count)) {
        return NULL;
    }
    void *next = nmo_realloc_copy(
        alloc, ptr, count * elem_size, next_count * elem_size, 0u);
    if (next != NULL) {
        *out_next_count = next_count;
    }
    return next;
}

static void project_report_name_list_dispose(
    nmo_allocator_t *alloc,
    nmo_project_report_name_list_t *list)
{
    if (!list) {
        return;
    }
    for (size_t i = 0u; i < list->count; ++i) {
        nmo_free(alloc, list->names[i]);
    }
    nmo_free(alloc, list->names);
    memset(list, 0, sizeof(*list));
}

static void project_report_diff_dispose(
    nmo_allocator_t *alloc,
    nmo_project_report_diff_t *diff)
{
    if (!diff) {
        return;
    }
    project_report_name_list_dispose(alloc, &diff->created);
}

void project_report_evidence_dispose(
    nmo_allocator_t *alloc,
    nmo_project_report_evidence_t *evidence)
{
    if (!evidence) {
        return;
    }
    for (size_t i = 0u; i < evidence->object_count; ++i) {
        nmo_free(alloc, evidence->objects[i].name);
    }
    nmo_free(alloc, evidence->objects);
    for (size_t i = 0u; i < evidence->asset_binding_count; ++i) {
        nmo_free(alloc, evidence->asset_bindings[i].owner_name);
        nmo_free(alloc, evidence->asset_bindings[i].asset_name);
        nmo_free(alloc, evidence->asset_bindings[i].kind);
    }
    nmo_free(alloc, evidence->asset_bindings);
    for (size_t i = 0u; i < evidence->material_texture_slot_count; ++i) {
        nmo_free(alloc, evidence->material_texture_slots[i].material_name);
        nmo_free(alloc, evidence->material_texture_slots[i].texture_name);
        nmo_free(alloc, evidence->material_texture_slots[i].source_path);
    }
    nmo_free(alloc, evidence->material_texture_slots);
    for (size_t i = 0u; i < evidence->material_channel_count; ++i) {
        nmo_free(alloc, evidence->material_channels[i].material_name);
    }
    nmo_free(alloc, evidence->material_channels);
    for (size_t i = 0u; i < evidence->script_count; ++i) {
        nmo_free(alloc, evidence->scripts[i].name);
    }
    nmo_free(alloc, evidence->scripts);
    for (size_t i = 0u; i < evidence->sound_binding_count; ++i) {
        nmo_free(alloc, evidence->sound_bindings[i].name);
        nmo_free(alloc, evidence->sound_bindings[i].file);
        nmo_free(alloc, evidence->sound_bindings[i].attached_object_name);
    }
    nmo_free(alloc, evidence->sound_bindings);
    for (size_t i = 0u; i < evidence->animation_binding_count; ++i) {
        nmo_free(alloc, evidence->animation_bindings[i].name);
        nmo_free(alloc, evidence->animation_bindings[i].target_name);
        nmo_free(alloc, evidence->animation_bindings[i].controllers);
        nmo_free(alloc, evidence->animation_bindings[i].morph_keys);
    }
    nmo_free(alloc, evidence->animation_bindings);
    memset(evidence, 0, sizeof(*evidence));
}

static bool project_report_name_matches(const char *actual, const char *expected)
{
    return actual && expected && strcmp(actual, expected) == 0;
}

typedef enum project_report_evidence_kind {
    PROJECT_REPORT_EVIDENCE_OBJECTS,
    PROJECT_REPORT_EVIDENCE_ASSET_BINDINGS,
    PROJECT_REPORT_EVIDENCE_MATERIAL_TEXTURE_SLOTS,
    PROJECT_REPORT_EVIDENCE_MATERIAL_CHANNELS,
    PROJECT_REPORT_EVIDENCE_SCRIPTS,
    PROJECT_REPORT_EVIDENCE_SOUND_BINDINGS,
    PROJECT_REPORT_EVIDENCE_ANIMATION_BINDINGS,
} project_report_evidence_kind_t;

typedef struct project_report_evidence_slice {
    const void *items;
    size_t count;
    size_t stride;
} project_report_evidence_slice_t;

typedef bool (*project_report_evidence_match_fn)(
    const void *item,
    const void *ctx);

typedef struct project_report_string_field_query {
    size_t field_offset;
    const char *name;
} project_report_string_field_query_t;

typedef struct project_report_handle_query {
    uint32_t plan_handle;
} project_report_handle_query_t;

typedef struct project_report_material_slot_query {
    const char *material_name;
    uint32_t slot;
} project_report_material_slot_query_t;

static project_report_evidence_slice_t project_report_evidence_slice(
    const nmo_project_report_evidence_t *evidence,
    project_report_evidence_kind_t kind)
{
    if (!evidence) {
        return (project_report_evidence_slice_t){0};
    }
    switch (kind) {
    case PROJECT_REPORT_EVIDENCE_OBJECTS:
        return (project_report_evidence_slice_t){
            evidence->objects,
            evidence->object_count,
            sizeof(evidence->objects[0]),
        };
    case PROJECT_REPORT_EVIDENCE_ASSET_BINDINGS:
        return (project_report_evidence_slice_t){
            evidence->asset_bindings,
            evidence->asset_binding_count,
            sizeof(evidence->asset_bindings[0]),
        };
    case PROJECT_REPORT_EVIDENCE_MATERIAL_TEXTURE_SLOTS:
        return (project_report_evidence_slice_t){
            evidence->material_texture_slots,
            evidence->material_texture_slot_count,
            sizeof(evidence->material_texture_slots[0]),
        };
    case PROJECT_REPORT_EVIDENCE_MATERIAL_CHANNELS:
        return (project_report_evidence_slice_t){
            evidence->material_channels,
            evidence->material_channel_count,
            sizeof(evidence->material_channels[0]),
        };
    case PROJECT_REPORT_EVIDENCE_SCRIPTS:
        return (project_report_evidence_slice_t){
            evidence->scripts,
            evidence->script_count,
            sizeof(evidence->scripts[0]),
        };
    case PROJECT_REPORT_EVIDENCE_SOUND_BINDINGS:
        return (project_report_evidence_slice_t){
            evidence->sound_bindings,
            evidence->sound_binding_count,
            sizeof(evidence->sound_bindings[0]),
        };
    case PROJECT_REPORT_EVIDENCE_ANIMATION_BINDINGS:
        return (project_report_evidence_slice_t){
            evidence->animation_bindings,
            evidence->animation_binding_count,
            sizeof(evidence->animation_bindings[0]),
        };
    }
    return (project_report_evidence_slice_t){0};
}

static size_t project_report_evidence_count(
    const nmo_project_report_t *report,
    project_report_evidence_kind_t kind)
{
    return project_report_evidence_slice(
        report ? &report->evidence : NULL, kind).count;
}

static const void *project_report_evidence_find(
    project_report_evidence_slice_t slice,
    project_report_evidence_match_fn match,
    const void *ctx)
{
    if (!slice.items || !match) {
        return NULL;
    }
    const unsigned char *items = (const unsigned char *)slice.items;
    for (size_t i = 0u; i < slice.count; ++i) {
        const void *item = items + i * slice.stride;
        if (match(item, ctx)) {
            return item;
        }
    }
    return NULL;
}

static bool project_report_match_string_field(
    const void *item,
    const void *ctx)
{
    const project_report_string_field_query_t *query =
        (const project_report_string_field_query_t *)ctx;
    if (!item || !query) {
        return false;
    }
    const char *const *field =
        (const char *const *)((const unsigned char *)item +
                              query->field_offset);
    return project_report_name_matches(*field, query->name);
}

static bool project_report_match_object_handle(
    const void *item,
    const void *ctx)
{
    const nmo_project_report_object_evidence_t *object =
        (const nmo_project_report_object_evidence_t *)item;
    const project_report_handle_query_t *query =
        (const project_report_handle_query_t *)ctx;
    return object && query && object->plan_handle == query->plan_handle;
}

static bool project_report_match_material_texture_slot(
    const void *item,
    const void *ctx)
{
    const nmo_project_report_material_texture_slot_evidence_t *slot =
        (const nmo_project_report_material_texture_slot_evidence_t *)item;
    const project_report_material_slot_query_t *query =
        (const project_report_material_slot_query_t *)ctx;
    return slot && query && slot->slot == query->slot &&
           project_report_name_matches(slot->material_name,
                                       query->material_name);
}

static const void *project_report_find_in_evidence(
    const nmo_project_report_t *report,
    project_report_evidence_kind_t kind,
    project_report_evidence_match_fn match,
    const void *ctx)
{
    return project_report_evidence_find(
        project_report_evidence_slice(report ? &report->evidence : NULL, kind),
        match,
        ctx);
}

static const void *project_report_find_string_field(
    const nmo_project_report_t *report,
    project_report_evidence_kind_t kind,
    size_t field_offset,
    const char *name)
{
    const project_report_string_field_query_t query = {
        .field_offset = field_offset,
        .name = name,
    };
    return project_report_find_in_evidence(
        report, kind, project_report_match_string_field, &query);
}

size_t nmo_project_report_evidence_object_count(
    const nmo_project_report_t *report)
{
    return project_report_evidence_count(
        report, PROJECT_REPORT_EVIDENCE_OBJECTS);
}

size_t nmo_project_report_evidence_asset_binding_count(
    const nmo_project_report_t *report)
{
    return project_report_evidence_count(
        report, PROJECT_REPORT_EVIDENCE_ASSET_BINDINGS);
}

size_t nmo_project_report_evidence_material_texture_slot_count(
    const nmo_project_report_t *report)
{
    return project_report_evidence_count(
        report, PROJECT_REPORT_EVIDENCE_MATERIAL_TEXTURE_SLOTS);
}

size_t nmo_project_report_evidence_material_channel_count(
    const nmo_project_report_t *report)
{
    return project_report_evidence_count(
        report, PROJECT_REPORT_EVIDENCE_MATERIAL_CHANNELS);
}

size_t nmo_project_report_evidence_script_count(
    const nmo_project_report_t *report)
{
    return project_report_evidence_count(
        report, PROJECT_REPORT_EVIDENCE_SCRIPTS);
}

size_t nmo_project_report_evidence_sound_binding_count(
    const nmo_project_report_t *report)
{
    return project_report_evidence_count(
        report, PROJECT_REPORT_EVIDENCE_SOUND_BINDINGS);
}

size_t nmo_project_report_evidence_animation_binding_count(
    const nmo_project_report_t *report)
{
    return project_report_evidence_count(
        report, PROJECT_REPORT_EVIDENCE_ANIMATION_BINDINGS);
}

const nmo_project_report_object_evidence_t *
nmo_project_report_find_object_evidence_by_name(
    const nmo_project_report_t *report,
    const char *name)
{
    if (!report || !name) {
        return NULL;
    }
    return (const nmo_project_report_object_evidence_t *)
        project_report_find_string_field(
            report,
            PROJECT_REPORT_EVIDENCE_OBJECTS,
            offsetof(nmo_project_report_object_evidence_t, name),
            name);
}

const nmo_project_report_object_evidence_t *
nmo_project_report_find_object_evidence_by_handle(
    const nmo_project_report_t *report,
    uint32_t plan_handle)
{
    if (!report) {
        return NULL;
    }
    const project_report_handle_query_t query = {
        .plan_handle = plan_handle,
    };
    return (const nmo_project_report_object_evidence_t *)
        project_report_find_in_evidence(
            report,
            PROJECT_REPORT_EVIDENCE_OBJECTS,
            project_report_match_object_handle,
            &query);
}

const nmo_project_report_asset_binding_evidence_t *
nmo_project_report_find_asset_binding_evidence(
    const nmo_project_report_t *report,
    const char *asset_name)
{
    if (!report || !asset_name) {
        return NULL;
    }
    return (const nmo_project_report_asset_binding_evidence_t *)
        project_report_find_string_field(
            report,
            PROJECT_REPORT_EVIDENCE_ASSET_BINDINGS,
            offsetof(nmo_project_report_asset_binding_evidence_t, asset_name),
            asset_name);
}

const nmo_project_report_material_texture_slot_evidence_t *
nmo_project_report_find_material_texture_slot_evidence(
    const nmo_project_report_t *report,
    const char *material_name,
    uint32_t slot)
{
    if (!report || !material_name) {
        return NULL;
    }
    const project_report_material_slot_query_t query = {
        .material_name = material_name,
        .slot = slot,
    };
    return (const nmo_project_report_material_texture_slot_evidence_t *)
        project_report_find_in_evidence(
            report,
            PROJECT_REPORT_EVIDENCE_MATERIAL_TEXTURE_SLOTS,
            project_report_match_material_texture_slot,
            &query);
}

const nmo_project_report_material_channel_evidence_t *
nmo_project_report_find_material_channel_evidence(
    const nmo_project_report_t *report,
    const char *material_name)
{
    if (!report || !material_name) {
        return NULL;
    }
    return (const nmo_project_report_material_channel_evidence_t *)
        project_report_find_string_field(
            report,
            PROJECT_REPORT_EVIDENCE_MATERIAL_CHANNELS,
            offsetof(nmo_project_report_material_channel_evidence_t,
                     material_name),
            material_name);
}

const nmo_project_report_script_evidence_t *
nmo_project_report_find_script_evidence(
    const nmo_project_report_t *report,
    const char *name)
{
    if (!report || !name) {
        return NULL;
    }
    return (const nmo_project_report_script_evidence_t *)
        project_report_find_string_field(
            report,
            PROJECT_REPORT_EVIDENCE_SCRIPTS,
            offsetof(nmo_project_report_script_evidence_t, name),
            name);
}

const nmo_project_report_sound_binding_evidence_t *
nmo_project_report_find_sound_binding_evidence(
    const nmo_project_report_t *report,
    const char *name)
{
    if (!report || !name) {
        return NULL;
    }
    return (const nmo_project_report_sound_binding_evidence_t *)
        project_report_find_string_field(
            report,
            PROJECT_REPORT_EVIDENCE_SOUND_BINDINGS,
            offsetof(nmo_project_report_sound_binding_evidence_t, name),
            name);
}

const nmo_project_report_animation_binding_evidence_t *
nmo_project_report_find_animation_binding_evidence(
    const nmo_project_report_t *report,
    const char *name)
{
    if (!report || !name) {
        return NULL;
    }
    return (const nmo_project_report_animation_binding_evidence_t *)
        project_report_find_string_field(
            report,
            PROJECT_REPORT_EVIDENCE_ANIMATION_BINDINGS,
            offsetof(nmo_project_report_animation_binding_evidence_t, name),
            name);
}

void project_report_dispose_diffs(nmo_project_report_t *report)
{
    if (!report) {
        return;
    }
    nmo_allocator_t fallback;
    nmo_allocator_t *alloc = project_report_allocator(report, &fallback);
    project_report_diff_dispose(alloc, &report->document_diff);
    project_report_diff_dispose(alloc, &report->scene_diff);
    project_report_diff_dispose(alloc, &report->object_diff);
    project_report_diff_dispose(alloc, &report->asset_diff);
    project_report_diff_dispose(alloc, &report->script_diff);
    project_report_diff_dispose(alloc, &report->group_diff);
    project_report_diff_dispose(alloc, &report->manager_diff);
}

bool project_report_created_contains(
    const nmo_project_report_diff_t *diff,
    const char *name)
{
    if (!diff || !name) {
        return false;
    }
    for (size_t i = 0u; i < diff->created.count; ++i) {
        if (diff->created.names[i] &&
            strcmp(diff->created.names[i], name) == 0) {
            return true;
        }
    }
    return false;
}

bool project_report_get_object_by_handle(
    const nmo_project_plan_t *plan,
    uint32_t handle,
    nmo_project_object_desc_t *out_object)
{
    if (!plan || handle == 0u || !out_object) {
        return false;
    }
    for (size_t i = 0u; i < nmo_project_plan_object_count(plan); ++i) {
        nmo_project_object_desc_t object = {0};
        if (nmo_project_plan_get_object(plan, i, &object) != NMO_OK) {
            return false;
        }
        if (object.handle == handle) {
            *out_object = object;
            return true;
        }
    }
    return false;
}

void project_report_set_generated_object_ids(
    nmo_project_report_t *report,
    const nmo_project_runtime_object_t *objects,
    size_t object_count)
{
    if (!report || !objects) {
        return;
    }
    for (size_t i = 0u; i < report->evidence.object_count; ++i) {
        for (size_t j = 0u; j < object_count; ++j) {
            if (report->evidence.objects[i].plan_handle == objects[j].plan_handle) {
                report->evidence.objects[i].object_id = objects[j].object_id;
                break;
            }
        }
    }
}

nmo_status_t project_report_reset_for_execute(nmo_project_report_t *report)
{
    if (!report) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "project report is required");
    }

    nmo_allocator_t fallback;
    nmo_allocator_t *alloc = project_report_allocator(report, &fallback);
    report->ok = false;
    report->dry_run = false;
    project_report_dispose_diffs(report);
    project_report_evidence_dispose(alloc, &report->evidence);
    nmo_project_validation_report_dispose(&report->validation);
    nmo_project_validation_report_init(&report->validation);
    nmo_free(alloc, report->output_path);
    report->output_path = NULL;
    NMO_RETURN_OK();
}

void project_report_clear_rolled_back_results(nmo_project_report_t *report)
{
    if (!report) {
        return;
    }
    report->ok = false;
    project_report_dispose_diffs(report);
    for (size_t i = 0u; i < report->evidence.object_count; ++i) {
        report->evidence.objects[i].object_id = 0u;
    }
}

void nmo_project_report_init(nmo_project_report_t *report)
{
    nmo_project_report_init_with_allocator(report, NULL);
}

void nmo_project_report_init_with_allocator(
    nmo_project_report_t *report,
    nmo_allocator_t *allocator)
{
    if (!report) {
        return;
    }

    memset(report, 0, sizeof(*report));
    report->allocator = allocator;
    nmo_project_validation_report_init(&report->validation);
}

void nmo_project_report_dispose(nmo_project_report_t *report)
{
    if (!report) {
        return;
    }

    nmo_allocator_t fallback;
    nmo_allocator_t *alloc = project_report_allocator(report, &fallback);
    project_report_dispose_diffs(report);
    project_report_evidence_dispose(alloc, &report->evidence);
    nmo_project_validation_report_dispose(&report->validation);
    nmo_free(alloc, report->output_path);
    memset(report, 0, sizeof(*report));
}

bool nmo_project_report_diff_has_created_scene(
    const nmo_project_report_t *report,
    const char *name)
{
    return report && project_report_created_contains(&report->scene_diff, name);
}

bool nmo_project_report_diff_has_created_object(
    const nmo_project_report_t *report,
    const char *name)
{
    return report && project_report_created_contains(&report->object_diff, name);
}

bool nmo_project_report_diff_has_created_asset(
    const nmo_project_report_t *report,
    const char *name)
{
    return report && project_report_created_contains(&report->asset_diff, name);
}

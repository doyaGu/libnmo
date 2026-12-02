#include "project_executor_internal.h"

#include <stdio.h>
#include <string.h>

static nmo_status_t project_report_add_created(
    nmo_allocator_t *alloc,
    nmo_project_report_diff_t *diff,
    const char *name)
{
    if (!alloc || !diff || !name) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "report diff and created name are required");
    }

    char *copy = project_executor_strdup(alloc, name);
    if (!copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project report name");
    }

    size_t next_count = 0u;
    char **next_names = (char **)project_report_grow_array(
        alloc, diff->created.names, diff->created.count, sizeof(*next_names), &next_count);
    if (!next_names) {
        nmo_free(alloc, copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project report names");
    }

    diff->created.names = next_names;
    diff->created.names[diff->created.count] = copy;
    diff->created.count = next_count;
    NMO_RETURN_OK();
}

static nmo_status_t project_report_format_asset_name(
    const char *owner_name,
    const char *suffix,
    char *out_name,
    size_t out_size)
{
    int len = snprintf(out_name, out_size, "%s_%s", owner_name, suffix);
    if (len < 0 || (size_t)len >= out_size) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "generated asset evidence name is too long");
    }
    NMO_RETURN_OK();
}

static nmo_status_t project_report_format_obj_material_name(
    const char *owner_name,
    const char *obj_material_name,
    const char *suffix,
    char *out_name,
    size_t out_size)
{
    int len = snprintf(out_name,
                       out_size,
                       "%s_%s_%s",
                       owner_name,
                       obj_material_name,
                       suffix);
    if (len < 0 || (size_t)len >= out_size) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "generated OBJ material evidence name is too long");
    }
    NMO_RETURN_OK();
}

static nmo_status_t project_report_format_texture_name(
    const char *base_name,
    uint32_t slot,
    char *out_name,
    size_t out_size)
{
    int len = slot == 0u
        ? snprintf(out_name, out_size, "%s_Texture", base_name)
        : snprintf(out_name, out_size, "%s_Texture%u", base_name, slot);
    if (len < 0 || (size_t)len >= out_size) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "generated texture evidence name is too long");
    }
    NMO_RETURN_OK();
}

static nmo_status_t project_report_format_external_texture_name(
    const char *texture_path,
    char *out_name,
    size_t out_size)
{
    const char *stem = NULL;
    size_t stem_length = 0u;
    nmo_project_texture_file_stem(texture_path, &stem, &stem_length);
    if (stem_length >= out_size) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "generated texture evidence name is too long");
    }
    memcpy(out_name, stem, stem_length);
    out_name[stem_length] = '\0';
    NMO_RETURN_OK();
}

static nmo_status_t project_report_add_object_evidence(
    nmo_allocator_t *alloc,
    nmo_project_report_evidence_t *evidence,
    uint32_t plan_handle,
    nmo_object_id_t object_id,
    nmo_class_id_t class_id,
    const char *name)
{
    if (!alloc || !evidence || !name) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "object evidence and name are required");
    }

    char *name_copy = project_executor_strdup(alloc, name);
    if (!name_copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate object evidence name");
    }

    size_t next_count = 0u;
    nmo_project_report_object_evidence_t *next_objects =
        (nmo_project_report_object_evidence_t *)project_report_grow_array(
            alloc, evidence->objects, evidence->object_count, sizeof(*next_objects), &next_count);
    if (!next_objects) {
        nmo_free(alloc, name_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate object evidence");
    }

    evidence->objects = next_objects;
    nmo_project_report_object_evidence_t *item =
        &evidence->objects[evidence->object_count];
    item->plan_handle = plan_handle;
    item->object_id = object_id;
    item->class_id = class_id;
    item->name = name_copy;
    evidence->object_count = next_count;
    NMO_RETURN_OK();
}

static nmo_status_t project_report_add_asset_binding_evidence(
    nmo_allocator_t *alloc,
    nmo_project_report_evidence_t *evidence,
    const char *owner_name,
    const char *asset_name,
    const char *kind)
{
    if (!alloc || !evidence || !owner_name || !asset_name || !kind) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "asset binding evidence fields are required");
    }

    char *owner_copy = project_executor_strdup(alloc, owner_name);
    char *asset_copy = project_executor_strdup(alloc, asset_name);
    char *kind_copy = project_executor_strdup(alloc, kind);
    if (!owner_copy || !asset_copy || !kind_copy) {
        nmo_free(alloc, owner_copy);
        nmo_free(alloc, asset_copy);
        nmo_free(alloc, kind_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate asset binding evidence");
    }

    size_t next_count = 0u;
    nmo_project_report_asset_binding_evidence_t *next_bindings =
        (nmo_project_report_asset_binding_evidence_t *)project_report_grow_array(
            alloc,
            evidence->asset_bindings,
            evidence->asset_binding_count,
            sizeof(*next_bindings),
            &next_count);
    if (!next_bindings) {
        nmo_free(alloc, owner_copy);
        nmo_free(alloc, asset_copy);
        nmo_free(alloc, kind_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate asset binding evidence");
    }

    evidence->asset_bindings = next_bindings;
    nmo_project_report_asset_binding_evidence_t *item =
        &evidence->asset_bindings[evidence->asset_binding_count];
    item->owner_name = owner_copy;
    item->asset_name = asset_copy;
    item->kind = kind_copy;
    evidence->asset_binding_count = next_count;
    NMO_RETURN_OK();
}

static nmo_status_t project_report_add_material_texture_slot_evidence(
    nmo_allocator_t *alloc,
    nmo_project_report_evidence_t *evidence,
    const char *material_name,
    uint32_t slot,
    const char *texture_name,
    const char *source_path)
{
    if (!alloc || !evidence || !material_name || !texture_name) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "material texture slot evidence fields are required");
    }

    char *material_copy = project_executor_strdup(alloc, material_name);
    char *texture_copy = project_executor_strdup(alloc, texture_name);
    char *source_copy = source_path ? project_executor_strdup(alloc, source_path) : NULL;
    if (!material_copy || !texture_copy || (source_path && !source_copy)) {
        nmo_free(alloc, material_copy);
        nmo_free(alloc, texture_copy);
        nmo_free(alloc, source_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate material texture slot evidence");
    }

    size_t next_count = 0u;
    nmo_project_report_material_texture_slot_evidence_t *next_slots =
        (nmo_project_report_material_texture_slot_evidence_t *)project_report_grow_array(
            alloc,
            evidence->material_texture_slots,
            evidence->material_texture_slot_count,
            sizeof(*next_slots),
            &next_count);
    if (!next_slots) {
        nmo_free(alloc, material_copy);
        nmo_free(alloc, texture_copy);
        nmo_free(alloc, source_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate material texture slot evidence");
    }

    evidence->material_texture_slots = next_slots;
    nmo_project_report_material_texture_slot_evidence_t *item =
        &evidence->material_texture_slots[evidence->material_texture_slot_count];
    item->material_name = material_copy;
    item->slot = slot;
    item->texture_name = texture_copy;
    item->source_path = source_copy;
    evidence->material_texture_slot_count = next_count;
    NMO_RETURN_OK();
}

static nmo_status_t project_report_add_material_channel_evidence(
    nmo_allocator_t *alloc,
    nmo_project_report_evidence_t *evidence,
    const char *material_name,
    bool has_diffuse,
    bool has_ambient,
    bool has_specular,
    bool has_emissive,
    bool has_specular_power)
{
    if (!alloc || !evidence || !material_name) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "material channel evidence fields are required");
    }

    char *material_copy = project_executor_strdup(alloc, material_name);
    if (!material_copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate material channel evidence");
    }

    size_t next_count = 0u;
    nmo_project_report_material_channel_evidence_t *next_channels =
        (nmo_project_report_material_channel_evidence_t *)project_report_grow_array(
            alloc,
            evidence->material_channels,
            evidence->material_channel_count,
            sizeof(*next_channels),
            &next_count);
    if (!next_channels) {
        nmo_free(alloc, material_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate material channel evidence");
    }

    evidence->material_channels = next_channels;
    nmo_project_report_material_channel_evidence_t *item =
        &evidence->material_channels[evidence->material_channel_count];
    item->material_name = material_copy;
    item->has_diffuse = has_diffuse;
    item->has_ambient = has_ambient;
    item->has_specular = has_specular;
    item->has_emissive = has_emissive;
    item->has_specular_power = has_specular_power;
    evidence->material_channel_count = next_count;
    NMO_RETURN_OK();
}

static nmo_status_t project_report_add_script_evidence(
    nmo_allocator_t *alloc,
    nmo_project_report_evidence_t *evidence,
    const char *name,
    size_t step_count,
    bool validation_ok)
{
    if (!alloc || !evidence || !name) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "script evidence and name are required");
    }

    char *name_copy = project_executor_strdup(alloc, name);
    if (!name_copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate script evidence name");
    }

    size_t next_count = 0u;
    nmo_project_report_script_evidence_t *next_scripts =
        (nmo_project_report_script_evidence_t *)project_report_grow_array(
            alloc,
            evidence->scripts,
            evidence->script_count,
            sizeof(*next_scripts),
            &next_count);
    if (!next_scripts) {
        nmo_free(alloc, name_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate script evidence");
    }

    evidence->scripts = next_scripts;
    nmo_project_report_script_evidence_t *item =
        &evidence->scripts[evidence->script_count];
    item->name = name_copy;
    item->step_count = step_count;
    item->validation_ok = validation_ok;
    evidence->script_count = next_count;
    NMO_RETURN_OK();
}

static nmo_status_t project_report_add_sound_binding_evidence(
    nmo_allocator_t *alloc,
    nmo_project_report_evidence_t *evidence,
    const char *name,
    const char *file,
    const char *attached_object_name)
{
    if (!alloc || !evidence || !name) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "sound binding evidence fields are required");
    }

    char *name_copy = project_executor_strdup(alloc, name);
    char *file_copy = file ? project_executor_strdup(alloc, file) : NULL;
    char *attached_copy = attached_object_name
        ? project_executor_strdup(alloc, attached_object_name)
        : NULL;
    if (!name_copy || (file && !file_copy) ||
        (attached_object_name && !attached_copy)) {
        nmo_free(alloc, name_copy);
        nmo_free(alloc, file_copy);
        nmo_free(alloc, attached_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate sound binding evidence");
    }

    size_t next_count = 0u;
    nmo_project_report_sound_binding_evidence_t *next_bindings =
        (nmo_project_report_sound_binding_evidence_t *)project_report_grow_array(
            alloc,
            evidence->sound_bindings,
            evidence->sound_binding_count,
            sizeof(*next_bindings),
            &next_count);
    if (!next_bindings) {
        nmo_free(alloc, name_copy);
        nmo_free(alloc, file_copy);
        nmo_free(alloc, attached_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate sound binding evidence");
    }

    evidence->sound_bindings = next_bindings;
    nmo_project_report_sound_binding_evidence_t *item =
        &evidence->sound_bindings[evidence->sound_binding_count];
    item->name = name_copy;
    item->file = file_copy;
    item->attached_object_name = attached_copy;
    evidence->sound_binding_count = next_count;
    NMO_RETURN_OK();
}

static nmo_status_t project_report_add_animation_binding_evidence(
    nmo_allocator_t *alloc,
    nmo_project_report_evidence_t *evidence,
    const char *name,
    const char *target_name,
    uint32_t format,
    bool has_length,
    float length,
    const nmo_objanim_controller_t *controllers,
    size_t controller_count,
    const nmo_objanim_morph_key_t *morph_keys,
    size_t morph_key_count)
{
    if (!alloc || !evidence || !name || !target_name) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "animation binding evidence fields are required");
    }

    char *name_copy = project_executor_strdup(alloc, name);
    char *target_copy = project_executor_strdup(alloc, target_name);
    nmo_project_report_animation_controller_evidence_t *controller_copy = NULL;
    nmo_project_report_animation_morph_key_evidence_t *morph_key_copy = NULL;
    if (controller_count > 0u) {
        if (!controllers ||
            controller_count > SIZE_MAX / sizeof(*controller_copy)) {
            nmo_free(alloc, name_copy);
            nmo_free(alloc, target_copy);
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "invalid animation controller evidence");
        }
        controller_copy =
            (nmo_project_report_animation_controller_evidence_t *)nmo_alloc_zeroed_array(
                alloc, controller_count, sizeof(*controller_copy), 0u);
        if (!controller_copy) {
            nmo_free(alloc, name_copy);
            nmo_free(alloc, target_copy);
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate animation controller evidence");
        }
        for (size_t i = 0u; i < controller_count; ++i) {
            controller_copy[i].type = controllers[i].type;
            controller_copy[i].data_size = controllers[i].data_size;
        }
    }
    if (morph_key_count > 0u) {
        if (!morph_keys ||
            morph_key_count > SIZE_MAX / sizeof(*morph_key_copy)) {
            nmo_free(alloc, name_copy);
            nmo_free(alloc, target_copy);
            nmo_free(alloc, controller_copy);
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "invalid animation morph key evidence");
        }
        morph_key_copy =
            (nmo_project_report_animation_morph_key_evidence_t *)nmo_alloc_zeroed_array(
                alloc, morph_key_count, sizeof(*morph_key_copy), 0u);
        if (!morph_key_copy) {
            nmo_free(alloc, name_copy);
            nmo_free(alloc, target_copy);
            nmo_free(alloc, controller_copy);
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate animation morph key evidence");
        }
        for (size_t i = 0u; i < morph_key_count; ++i) {
            morph_key_copy[i].time_step = morph_keys[i].time_step;
            morph_key_copy[i].data_size = morph_keys[i].data_size;
        }
    }
    if (!name_copy || !target_copy) {
        nmo_free(alloc, name_copy);
        nmo_free(alloc, target_copy);
        nmo_free(alloc, controller_copy);
        nmo_free(alloc, morph_key_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate animation binding evidence");
    }

    size_t next_count = 0u;
    nmo_project_report_animation_binding_evidence_t *next_bindings =
        (nmo_project_report_animation_binding_evidence_t *)project_report_grow_array(
            alloc,
            evidence->animation_bindings,
            evidence->animation_binding_count,
            sizeof(*next_bindings),
            &next_count);
    if (!next_bindings) {
        nmo_free(alloc, name_copy);
        nmo_free(alloc, target_copy);
        nmo_free(alloc, controller_copy);
        nmo_free(alloc, morph_key_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate animation binding evidence");
    }

    evidence->animation_bindings = next_bindings;
    nmo_project_report_animation_binding_evidence_t *item =
        &evidence->animation_bindings[evidence->animation_binding_count];
    item->name = name_copy;
    item->target_name = target_copy;
    item->format = format;
    item->has_length = has_length;
    item->length = length;
    item->controllers = controller_copy;
    item->controller_count = controller_count;
    item->morph_keys = morph_key_copy;
    item->morph_key_count = morph_key_count;
    evidence->animation_binding_count = next_count;
    NMO_RETURN_OK();
}

static nmo_status_t project_report_record_texture_slots(
    nmo_allocator_t *alloc,
    nmo_project_report_t *report,
    const char *owner_name,
    const char *material_name,
    const char *texture_base,
    bool texture_external,
    const bool has_slots[4],
    const char *const slot_paths[4],
    const char *const slot_source_paths[4],
    const char *fallback_path,
    const char *fallback_source_path,
    const char *binding_kind)
{
    for (uint32_t slot = 0u; slot < 4u; ++slot) {
        const char *texture_path = has_slots[slot] ? slot_paths[slot] : NULL;
        const char *source_path = has_slots[slot] ? slot_source_paths[slot] : NULL;
        if (!texture_path && slot == 0u && fallback_path) {
            texture_path = fallback_path;
            source_path = fallback_source_path;
        }
        if (!texture_path) {
            continue;
        }
        char texture_name[256];
        if (texture_external) {
            NMO_RETURN_IF_ERROR(project_report_format_external_texture_name(
                texture_path, texture_name, sizeof(texture_name)));
        } else {
            NMO_RETURN_IF_ERROR(project_report_format_texture_name(
                texture_base, slot, texture_name, sizeof(texture_name)));
        }
        if (!project_report_created_contains(&report->asset_diff, texture_name)) {
            NMO_RETURN_IF_ERROR(project_report_add_created(
                alloc, &report->asset_diff, texture_name));
        }
        if (binding_kind != NULL && owner_name != NULL) {
            NMO_RETURN_IF_ERROR(project_report_add_asset_binding_evidence(
                alloc, &report->evidence, owner_name, texture_name, binding_kind));
        }
        NMO_RETURN_IF_ERROR(project_report_add_material_texture_slot_evidence(
            alloc, &report->evidence, material_name, slot,
            texture_name, source_path));
    }
    NMO_RETURN_OK();
}

static nmo_status_t project_report_populate_object_asset(
    nmo_allocator_t *alloc,
    nmo_project_report_t *report,
    const nmo_project_plan_t *plan,
    const nmo_project_asset_desc_t *asset,
    const nmo_project_object_desc_t *object)
{
    char asset_name[256];
    if (asset->has_primitive_mesh || asset->has_external_mesh) {
        NMO_RETURN_IF_ERROR(project_report_format_asset_name(
            object->name, "Mesh", asset_name, sizeof(asset_name)));
        NMO_RETURN_IF_ERROR(project_report_add_created(
            alloc, &report->asset_diff, asset_name));
        NMO_RETURN_IF_ERROR(project_report_add_asset_binding_evidence(
            alloc, &report->evidence, object->name, asset_name,
            asset->has_external_mesh ? "external_mesh" : "primitive_mesh"));
    }
    if (asset->has_material_color ||
        asset->has_material_diffuse ||
        asset->has_material_ambient ||
        asset->has_material_specular ||
        asset->has_material_emissive ||
        asset->has_material_specular_power ||
        asset->has_material_render_flags ||
        asset->has_material_texture) {
        NMO_RETURN_IF_ERROR(project_report_format_asset_name(
            object->name, "Material", asset_name, sizeof(asset_name)));
        NMO_RETURN_IF_ERROR(project_report_add_created(
            alloc, &report->asset_diff, asset_name));
        NMO_RETURN_IF_ERROR(project_report_add_asset_binding_evidence(
            alloc, &report->evidence, object->name, asset_name, "material"));
        NMO_RETURN_IF_ERROR(project_report_add_material_channel_evidence(
            alloc, &report->evidence, asset_name,
            asset->has_material_color || asset->has_material_diffuse,
            asset->has_material_ambient,
            asset->has_material_specular,
            asset->has_material_emissive,
            asset->has_material_specular_power));
    }
    if (asset->has_material_texture) {
        char material_name[256];
        NMO_RETURN_IF_ERROR(project_report_format_asset_name(
            object->name, "Material", material_name, sizeof(material_name)));
        NMO_RETURN_IF_ERROR(project_report_record_texture_slots(
            alloc, report, object->name, material_name, object->name,
            asset->material_texture_external,
            asset->has_material_texture_slots,
            asset->material_texture_paths,
            asset->material_texture_source_paths,
            asset->material_texture_path,
            asset->material_texture_source_path,
            "texture"));
    }

    size_t obj_material_count =
        nmo_project_plan_obj_material_count(plan, asset->object_handle);
    for (size_t material_index = 0u;
         material_index < obj_material_count;
         ++material_index) {
        nmo_project_material_spec_t material = {0};
        NMO_RETURN_IF_ERROR(nmo_project_plan_get_obj_material(
            plan, asset->object_handle, material_index, &material));
        NMO_RETURN_IF_ERROR(project_report_format_obj_material_name(
            object->name, material.obj_material_name, "Material",
            asset_name, sizeof(asset_name)));
        NMO_RETURN_IF_ERROR(project_report_add_created(
            alloc, &report->asset_diff, asset_name));
        NMO_RETURN_IF_ERROR(project_report_add_asset_binding_evidence(
            alloc, &report->evidence, object->name, asset_name, "obj_material"));
        NMO_RETURN_IF_ERROR(project_report_add_material_channel_evidence(
            alloc, &report->evidence, asset_name,
            material.has_color || material.has_diffuse,
            material.has_ambient,
            material.has_specular,
            material.has_emissive,
            material.has_specular_power));

        bool material_has_texture = material.has_texture;
        for (uint32_t slot = 0u; slot < 4u; ++slot) {
            material_has_texture =
                material_has_texture || material.has_texture_slots[slot];
        }
        if (material_has_texture) {
            char texture_base[256];
            int len = snprintf(texture_base, sizeof(texture_base), "%s_%s",
                               object->name, material.obj_material_name);
            if (len < 0 || (size_t)len >= sizeof(texture_base)) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                 "generated OBJ texture evidence base name is too long");
            }
            NMO_RETURN_IF_ERROR(project_report_record_texture_slots(
                alloc, report, object->name, asset_name, texture_base,
                material.texture_external,
                material.has_texture_slots,
                material.texture_paths,
                material.texture_source_paths,
                material.texture_path,
                material.texture_source_path,
                "obj_material_texture"));
        }
    }
    NMO_RETURN_OK();
}

nmo_status_t project_report_populate_diff(
    nmo_project_report_t *report,
    const nmo_project_plan_t *plan)
{
    nmo_allocator_t fallback;
    nmo_allocator_t *alloc = project_report_allocator(report, &fallback);
    const char *document_name = nmo_project_plan_document_name(plan);
    if (document_name) {
        NMO_RETURN_IF_ERROR(project_report_add_created(
            alloc, &report->document_diff, document_name));
    }

    if (nmo_project_plan_document_kind(plan) != NMO_PROJECT_DOCUMENT_OBJECTS) {
        for (size_t i = 0u; i < nmo_project_plan_scene_count(plan); ++i) {
            nmo_project_scene_desc_t scene = {0};
            NMO_RETURN_IF_ERROR(nmo_project_plan_get_scene(plan, i, &scene));
            NMO_RETURN_IF_ERROR(project_report_add_created(
                alloc, &report->scene_diff, scene.name));
        }
    }

    for (size_t i = 0u; i < nmo_project_plan_object_count(plan); ++i) {
        nmo_project_object_desc_t object = {0};
        NMO_RETURN_IF_ERROR(nmo_project_plan_get_object(plan, i, &object));
        NMO_RETURN_IF_ERROR(project_report_add_created(
            alloc, &report->object_diff, object.name));
        NMO_RETURN_IF_ERROR(project_report_add_object_evidence(
            alloc, &report->evidence, object.handle, 0u,
            object.class_id, object.name));
        if (object.has_sound) {
            nmo_project_object_desc_t attached = {0};
            const char *attached_name = NULL;
            if (object.has_sound_attached_object &&
                project_report_get_object_by_handle(
                    plan, object.sound_attached_object_handle, &attached)) {
                attached_name = attached.name;
            }
            NMO_RETURN_IF_ERROR(project_report_add_sound_binding_evidence(
                alloc, &report->evidence, object.name,
                object.sound_file_path, attached_name));
        }
        if (object.has_animation) {
            nmo_project_object_desc_t target = {0};
            if (!project_report_get_object_by_handle(
                    plan, object.animation_target_handle, &target)) {
                NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                                 "animation target object handle not found");
            }
            NMO_RETURN_IF_ERROR(project_report_add_animation_binding_evidence(
                alloc, &report->evidence, object.name, target.name,
                (uint32_t)object.animation_format,
                object.has_animation_length, object.animation_length,
                object.animation_controllers, object.animation_controller_count,
                object.animation_morph_keys, object.animation_morph_key_count));
        }
    }

    for (size_t i = 0u; i < nmo_project_plan_shared_material_count(plan); ++i) {
        nmo_project_material_spec_t material = {0};
        NMO_RETURN_IF_ERROR(nmo_project_plan_get_shared_material(plan, i, &material));
        NMO_RETURN_IF_ERROR(project_report_add_created(
            alloc, &report->asset_diff, material.obj_material_name));
        NMO_RETURN_IF_ERROR(project_report_add_material_channel_evidence(
            alloc, &report->evidence, material.obj_material_name,
            material.has_color || material.has_diffuse,
            material.has_ambient,
            material.has_specular,
            material.has_emissive,
            material.has_specular_power));
        NMO_RETURN_IF_ERROR(project_report_record_texture_slots(
            alloc, report, NULL, material.obj_material_name,
            material.obj_material_name, material.texture_external,
            material.has_texture_slots, material.texture_paths,
            material.texture_source_paths, material.texture_path,
            material.texture_source_path, NULL));
    }

    for (size_t i = 0u; i < nmo_project_plan_asset_count(plan); ++i) {
        nmo_project_asset_desc_t asset = {0};
        NMO_RETURN_IF_ERROR(nmo_project_plan_get_asset(plan, i, &asset));
        nmo_project_object_desc_t object = {0};
        if (!project_report_get_object_by_handle(
                plan, asset.object_handle, &object) ||
            !object.name) {
            NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                             "asset target object handle not found");
        }
        NMO_RETURN_IF_ERROR(project_report_populate_object_asset(
            alloc, report, plan, &asset, &object));
    }

    for (size_t i = 0u; i < nmo_project_plan_script_count(plan); ++i) {
        nmo_project_script_desc_t script = {0};
        NMO_RETURN_IF_ERROR(nmo_project_plan_get_script(plan, i, &script));
        NMO_RETURN_IF_ERROR(project_report_add_created(
            alloc, &report->script_diff, script.name));
        NMO_RETURN_IF_ERROR(project_report_add_script_evidence(
            alloc, &report->evidence, script.name,
            script.step_count, report->validation.ok));
    }

    for (size_t i = 0u; i < nmo_project_plan_group_count(plan); ++i) {
        nmo_project_group_desc_t group = {0};
        NMO_RETURN_IF_ERROR(nmo_project_plan_get_group(plan, i, &group));
        NMO_RETURN_IF_ERROR(project_report_add_created(
            alloc, &report->group_diff, group.name));
    }

    NMO_RETURN_OK();
}

#include "project_internal.h"

#include "edit/nmo_edit_plan.h"
#include "core/nmo_guid.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_scene_edit.h"
#include "project/nmo_script_authoring.h"
#include "document/nmo_document_edit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static nmo_status_t project_find_runtime_object(
    const nmo_project_runtime_object_t *objects,
    size_t object_count,
    uint32_t plan_handle,
    nmo_object_id_t *out_object_id)
{
    if (!objects || !out_object_id || plan_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "runtime object map and output object id are required");
    }

    *out_object_id = 0u;
    for (size_t i = 0u; i < object_count; ++i) {
        if (objects[i].plan_handle == plan_handle) {
            *out_object_id = objects[i].object_id;
            NMO_RETURN_OK();
        }
    }

    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "project object handle has no generated runtime object");
}

static char *project_script_make_node_name(
    const char *script_name,
    const char *suffix);

static nmo_edit_handle_ref_t project_script_handle_ref(
    size_t operation_index,
    const char *handle_name)
{
    return (nmo_edit_handle_ref_t){
        .has_ref = true,
        .operation_index = operation_index,
        .handle_name = handle_name,
    };
}

static char *project_script_make_debug_name(const char *script_name)
{
    return project_script_make_node_name(script_name, "_DebugOutput");
}

static char *project_script_make_node_name(
    const char *script_name,
    const char *suffix)
{
    size_t name_len = script_name ? strlen(script_name) : 0u;
    size_t suffix_len = strlen(suffix);
    char *name = (char *)malloc(name_len + suffix_len + 1u);
    if (!name) {
        return NULL;
    }
    if (name_len != 0u) {
        memcpy(name, script_name, name_len);
    }
    memcpy(name + name_len, suffix, suffix_len + 1u);
    return name;
}

/* Link the script's Start to the first input of the plan's node `node_op`. */
static nmo_status_t project_script_link_start(
    nmo_edit_plan_t *edit_plan,
    nmo_object_id_t behavior_id,
    nmo_object_id_t start_id,
    size_t node_op)
{
    nmo_edit_handle_ref_t entry_ref = project_script_handle_ref(node_op, "input#1");
    return nmo_edit_plan_add_behavior_link(
        edit_plan, behavior_id, start_id, NULL, 0u, &entry_ref, 0u);
}

static nmo_status_t project_script_add_debug_output(
    nmo_document_t *document,
    nmo_object_id_t behavior_id,
    nmo_object_id_t start_id,
    const char *script_name,
    const char *message)
{
    nmo_edit_plan_t *edit_plan = NULL;
    nmo_edit_report_t edit_report;
    char *node_name = NULL;
    nmo_status_t status = nmo_edit_report_init(&edit_report);
    if (status != NMO_OK) {
        return status;
    }

    node_name = project_script_make_debug_name(script_name);
    if (!node_name) {
        nmo_edit_report_dispose(&edit_report);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate debug output node name");
    }

    status = nmo_edit_plan_create(&edit_plan);
    if (status == NMO_OK) {
        status = nmo_edit_plan_add_node(
            edit_plan,
            behavior_id,
            NMO_GUID(0x18655B3Fu, 0x68291DC3u),
            node_name);
    }
    if (status == NMO_OK) {
        nmo_edit_handle_ref_t input_ref =
            project_script_handle_ref(0u, "input_param:String");
        status = nmo_edit_plan_add_set_parameter_value(
            edit_plan, 0u, &input_ref, message, NULL);
    }
    if (status == NMO_OK) {
        status = project_script_link_start(edit_plan, behavior_id, start_id, 0u);
    }
    if (status == NMO_OK) {
        status = nmo_edit_executor_execute(document, edit_plan, NULL, &edit_report);
    }

    nmo_edit_plan_destroy(edit_plan);
    nmo_edit_report_dispose(&edit_report);
    free(node_name);
    return status;
}

static nmo_status_t project_script_add_triggered_debug_output(
    nmo_document_t *document,
    nmo_object_id_t behavior_id,
    nmo_object_id_t start_id,
    const char *script_name,
    const char *message,
    const char *trigger_suffix,
    nmo_guid_t trigger_guid,
    const char *trigger_output_handle,
    const char *trigger_param_handle,
    const char *trigger_param_value)
{
    nmo_edit_plan_t *edit_plan = NULL;
    nmo_edit_report_t edit_report;
    char *trigger_name = NULL;
    char *debug_name = NULL;
    nmo_status_t status = nmo_edit_report_init(&edit_report);
    if (status != NMO_OK) {
        return status;
    }

    trigger_name = project_script_make_node_name(script_name, trigger_suffix);
    debug_name = project_script_make_debug_name(script_name);
    if (!trigger_name || !debug_name) {
        status = NMO_ERR_NOMEM;
        goto cleanup;
    }

    status = nmo_edit_plan_create(&edit_plan);
    if (status == NMO_OK) {
        status = nmo_edit_plan_add_node(
            edit_plan,
            behavior_id,
            trigger_guid,
            trigger_name);
    }
    if (status == NMO_OK) {
        status = nmo_edit_plan_add_node(
            edit_plan,
            behavior_id,
            NMO_GUID(0x18655B3Fu, 0x68291DC3u),
            debug_name);
    }
    if (status == NMO_OK) {
        if (trigger_param_handle && trigger_param_value) {
            nmo_edit_handle_ref_t trigger_param_ref =
                project_script_handle_ref(0u, trigger_param_handle);
            status = nmo_edit_plan_add_set_parameter_value(
                edit_plan, 0u, &trigger_param_ref, trigger_param_value, NULL);
        }
    }
    if (status == NMO_OK) {
        nmo_edit_handle_ref_t input_ref =
            project_script_handle_ref(1u, "input_param:String");
        status = nmo_edit_plan_add_set_parameter_value(
            edit_plan, 0u, &input_ref, message, NULL);
    }
    if (status == NMO_OK) {
        nmo_edit_handle_ref_t trigger_output_ref =
            project_script_handle_ref(0u, trigger_output_handle);
        nmo_edit_handle_ref_t input_ref =
            project_script_handle_ref(1u, "input:In");
        status = nmo_edit_plan_add_behavior_link(
            edit_plan, behavior_id,
            0u, &trigger_output_ref,
            0u, &input_ref,
            0u);
    }
    if (status == NMO_OK) {
        status = project_script_link_start(edit_plan, behavior_id, start_id, 0u);
    }
    if (status == NMO_OK) {
        status = nmo_edit_executor_execute(document, edit_plan, NULL, &edit_report);
    }

cleanup:
    nmo_edit_plan_destroy(edit_plan);
    nmo_edit_report_dispose(&edit_report);
    free(trigger_name);
    free(debug_name);
    if (status == NMO_ERR_NOMEM) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate script template node name");
    }
    return status;
}

static nmo_status_t project_script_add_timer_debug_output(
    nmo_document_t *document,
    nmo_object_id_t behavior_id,
    nmo_object_id_t start_id,
    const char *script_name,
    const char *message)
{
    return project_script_add_triggered_debug_output(
        document,
        behavior_id,
        start_id,
        script_name,
        message,
        "_Timer",
        NMO_GUID(0xA2A5A63Au, 0xE4E7E8E5u),
        "output:Out",
        NULL,
        NULL);
}

static nmo_status_t project_script_add_input_key_debug_output(
    nmo_document_t *document,
    nmo_object_id_t behavior_id,
    nmo_object_id_t start_id,
    const char *script_name,
    const char *message)
{
    return project_script_add_triggered_debug_output(
        document,
        behavior_id,
        start_id,
        script_name,
        message,
        "_KeyWaiter",
        NMO_GUID(0x016D010Bu, 0x017D010Bu),
        "output:Out",
        "input_param:Key",
        "32");
}

static nmo_status_t project_script_add_object_trigger_debug_output(
    nmo_document_t *document,
    nmo_object_id_t behavior_id,
    nmo_object_id_t start_id,
    const char *script_name,
    const char *message)
{
    return project_script_add_triggered_debug_output(
        document,
        behavior_id,
        start_id,
        script_name,
        message,
        "_TriggerEvent",
        NMO_GUID(0x3C3F7044u, 0x0E917D1Au),
        "output:Activate",
        NULL,
        NULL);
}

/* A new script of `owner_id` made as `e:graph(owner)` makes one: the
 * add_graph step, then the input that starts it ("Start"), which the engine
 * activates when the script starts. */
static nmo_status_t project_script_create_root(
    nmo_document_t *document,
    nmo_object_id_t owner_id,
    const char *name,
    nmo_object_id_t *out_behavior_id,
    nmo_object_id_t *out_start_id)
{
    nmo_edit_plan_t *edit_plan = NULL;
    nmo_edit_report_t edit_report;
    nmo_status_t status = nmo_edit_report_init(&edit_report);
    if (status != NMO_OK) {
        return status;
    }
    status = nmo_edit_plan_create(&edit_plan);
    if (status == NMO_OK) {
        status = nmo_edit_plan_add_graph(edit_plan, owner_id, NULL, name);
    }
    if (status == NMO_OK) {
        nmo_edit_handle_ref_t script_ref = project_script_handle_ref(0u, "node");
        status = nmo_edit_plan_add_io_ex(
            edit_plan, 0u, &script_ref, NMO_SCRIPT_EDIT_IO_INPUT, "Start");
    }
    if (status == NMO_OK) {
        status = nmo_edit_executor_execute(document, edit_plan, NULL, &edit_report);
    }
    if (status == NMO_OK && edit_report.operation_count < 2u) {
        status = NMO_ERR_INVALID_STATE;
    }
    if (status == NMO_OK) {
        *out_behavior_id = edit_report.operations[0].result_id;
        *out_start_id = edit_report.operations[1].result_id;
    }
    nmo_edit_plan_destroy(edit_plan);
    nmo_edit_report_dispose(&edit_report);
    return status;
}

static nmo_status_t project_script_deactivate_at_start(
    nmo_document_t *document,
    nmo_object_id_t behavior_id)
{
    const uint32_t flags = CK_SCENEOBJECT_START_DEACTIVATE | CK_SCENEOBJECT_START_RESET;
    nmo_document_edit_t *edit = NULL;
    NMO_RETURN_IF_ERROR(nmo_document_edit_begin(document, "project script activity", &edit));

    nmo_status_t status = nmo_scene_edit_set_object_flags(edit, behavior_id, flags);
    if (status == NMO_OK) {
        const nmo_object_field_edit_t fields[] = {
            {"has_single_activity", "true"},
            {"single_activity_flags", "24"},
        };
        status = nmo_object_edit_set_fields(edit, behavior_id, fields, 2u, NULL);
    }
    if (status == NMO_OK) {
        status = nmo_document_edit_commit(edit);
    } else {
        nmo_document_edit_rollback(edit);
    }
    return status;
}

nmo_status_t nmo_project_author_scripts(
    nmo_document_t *document,
    const nmo_project_plan_t *plan,
    const nmo_project_runtime_object_t *objects,
    size_t object_count)
{
    if (!document || !plan) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "document and plan are required");
    }

    size_t script_count = nmo_project_plan_script_count(plan);
    for (size_t i = 0u; i < script_count; ++i) {
        nmo_project_script_desc_t script = {0};
        nmo_object_id_t owner_id = 0u;
        nmo_object_id_t behavior_id = 0u;
        nmo_object_id_t start_id = 0u;
        NMO_RETURN_IF_ERROR(nmo_project_plan_get_script(plan, i, &script));
        NMO_RETURN_IF_ERROR(project_find_runtime_object(
            objects,
            object_count,
            script.object_handle,
            &owner_id));
        NMO_RETURN_IF_ERROR(project_script_create_root(
            document,
            owner_id,
            script.name,
            &behavior_id,
            &start_id));
        if (!script.active) {
            NMO_RETURN_IF_ERROR(project_script_deactivate_at_start(document, behavior_id));
        }

        for (size_t j = 0u; j < script.step_count; ++j) {
            nmo_project_script_step_desc_t step = {0};
            NMO_RETURN_IF_ERROR(nmo_project_plan_get_script_step(
                plan,
                script.handle,
                j,
                &step));
            switch (step.kind) {
            case NMO_PROJECT_SCRIPT_STEP_GRAPH:
                NMO_RETURN_IF_ERROR(project_script_build_graph(document, behavior_id, step.message));
                break;
            case NMO_PROJECT_SCRIPT_STEP_DEBUG_OUTPUT:
            case NMO_PROJECT_SCRIPT_STEP_ON_START_DEBUG_OUTPUT:
            case NMO_PROJECT_SCRIPT_STEP_SCENE_ON_START_DEBUG_OUTPUT:
                NMO_RETURN_IF_ERROR(project_script_add_debug_output(
                    document,
                    behavior_id,
                    start_id,
                    script.name,
                    step.message));
                break;
            case NMO_PROJECT_SCRIPT_STEP_TIMER_DEBUG_OUTPUT:
                NMO_RETURN_IF_ERROR(project_script_add_timer_debug_output(
                    document,
                    behavior_id,
                    start_id,
                    script.name,
                    step.message));
                break;
            case NMO_PROJECT_SCRIPT_STEP_INPUT_KEY_DEBUG_OUTPUT:
                NMO_RETURN_IF_ERROR(project_script_add_input_key_debug_output(
                    document,
                    behavior_id,
                    start_id,
                    script.name,
                    step.message));
                break;
            case NMO_PROJECT_SCRIPT_STEP_OBJECT_TRIGGER_DEBUG_OUTPUT:
                NMO_RETURN_IF_ERROR(project_script_add_object_trigger_debug_output(
                    document,
                    behavior_id,
                    start_id,
                    script.name,
                    step.message));
                break;
            case NMO_PROJECT_SCRIPT_STEP_SCENE_START_THEN_TIMER_DEBUG_OUTPUT:
                NMO_RETURN_IF_ERROR(project_script_add_timer_debug_output(
                    document,
                    behavior_id,
                    start_id,
                    script.name,
                    step.message));
                break;
            default:
                NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                 "unsupported project script step");
            }
        }
    }

    NMO_RETURN_OK();
}

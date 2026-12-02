#include "project_plan_internal.h"

#include <stdlib.h>

void project_plan_free_script_steps(
    project_script_step_record_t *steps,
    size_t step_count)
{
    if (!steps) {
        return;
    }

    for (size_t i = 0u; i < step_count; ++i) {
        free(steps[i].message);
    }
    free(steps);
}

project_script_record_t *project_plan_find_script(
    nmo_project_plan_t *plan,
    uint32_t script_handle)
{
    if (!plan || script_handle == 0u) {
        return NULL;
    }

    for (size_t i = 0u; i < plan->script_count; ++i) {
        if (plan->scripts[i].handle == script_handle) {
            return &plan->scripts[i];
        }
    }
    return NULL;
}

const project_script_record_t *project_plan_find_script_const(
    const nmo_project_plan_t *plan,
    uint32_t script_handle)
{
    return project_plan_find_script((nmo_project_plan_t *)plan, script_handle);
}


nmo_status_t nmo_project_plan_add_object_script(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const char *name,
    uint32_t *out_script_handle)
{
    if (!plan || object_handle == 0u || !name || name[0] == '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan, object handle, and non-empty script name are required");
    }
    if (!project_plan_has_object_handle(plan, object_handle)) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "script target object handle not found");
    }

    NMO_RETURN_IF_ERROR(project_plan_grow_array(
        (void **)&plan->scripts, &plan->script_capacity, plan->script_count,
        sizeof(*plan->scripts), 4u, "failed to allocate project script"));

    char *name_copy = project_plan_strdup(name);
    if (!name_copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project script name");
    }

    uint32_t handle = plan->next_script_handle++;
    project_script_record_t *script = &plan->scripts[plan->script_count++];
    script->handle = handle;
    script->object_handle = object_handle;
    script->name = name_copy;
    script->active = true;

    if (out_script_handle) {
        *out_script_handle = handle;
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_script_set_active(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    bool active)
{
    if (!plan || script_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and script handle are required");
    }
    project_script_record_t *script = project_plan_find_script(plan, script_handle);
    if (!script) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "project script handle not found");
    }
    script->active = active;
    NMO_RETURN_OK();
}

size_t nmo_project_plan_script_count(const nmo_project_plan_t *plan)
{
    return plan ? plan->script_count : 0u;
}

nmo_status_t nmo_project_plan_get_script(
    const nmo_project_plan_t *plan,
    size_t index,
    nmo_project_script_desc_t *out_script)
{
    if (!plan || !out_script) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and out_script are required");
    }
    if (index >= plan->script_count) {
        NMO_RETURN_ERROR(NMO_ERR_OUT_OF_BOUNDS, NMO_SEVERITY_ERROR,
                         "script index out of bounds");
    }

    const project_script_record_t *script = &plan->scripts[index];
    out_script->handle = script->handle;
    out_script->object_handle = script->object_handle;
    out_script->name = script->name;
    out_script->active = script->active;
    out_script->step_count = script->step_count;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_get_script_step(
    const nmo_project_plan_t *plan,
    uint32_t script_handle,
    size_t index,
    nmo_project_script_step_desc_t *out_step)
{
    if (!plan || !out_step) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and out_step are required");
    }

    const project_script_record_t *script =
        project_plan_find_script_const(plan, script_handle);
    if (!script) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "script handle not found");
    }
    if (index >= script->step_count) {
        NMO_RETURN_ERROR(NMO_ERR_OUT_OF_BOUNDS, NMO_SEVERITY_ERROR,
                         "script step index out of bounds");
    }

    out_step->kind = script->steps[index].kind;
    out_step->message = script->steps[index].message;
    NMO_RETURN_OK();
}

static nmo_status_t project_plan_script_add_step(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    nmo_project_script_step_kind_t kind,
    const char *message)
{
    if (!plan || script_handle == 0u || !message) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan, script handle, and message are required");
    }

    project_script_record_t *script =
        project_plan_find_script(plan, script_handle);
    if (!script) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "script handle not found");
    }

    NMO_RETURN_IF_ERROR(project_plan_grow_array(
        (void **)&script->steps, &script->step_capacity, script->step_count,
        sizeof(*script->steps), 4u, "failed to allocate project script step"));

    char *message_copy = project_plan_strdup(message);
    if (!message_copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project script message");
    }

    project_script_step_record_t *step = &script->steps[script->step_count++];
    step->kind = kind;
    step->message = message_copy;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_script_add_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan, script_handle, NMO_PROJECT_SCRIPT_STEP_DEBUG_OUTPUT, message);
}

nmo_status_t nmo_project_plan_script_add_on_start_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan, script_handle, NMO_PROJECT_SCRIPT_STEP_ON_START_DEBUG_OUTPUT,
        message);
}

nmo_status_t nmo_project_plan_script_add_scene_on_start_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan, script_handle,
        NMO_PROJECT_SCRIPT_STEP_SCENE_ON_START_DEBUG_OUTPUT, message);
}

nmo_status_t nmo_project_plan_script_add_timer_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan, script_handle, NMO_PROJECT_SCRIPT_STEP_TIMER_DEBUG_OUTPUT,
        message);
}

nmo_status_t nmo_project_plan_script_add_input_key_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan, script_handle, NMO_PROJECT_SCRIPT_STEP_INPUT_KEY_DEBUG_OUTPUT,
        message);
}

nmo_status_t nmo_project_plan_script_add_object_trigger_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan, script_handle,
        NMO_PROJECT_SCRIPT_STEP_OBJECT_TRIGGER_DEBUG_OUTPUT, message);
}

nmo_status_t nmo_project_plan_script_add_scene_start_then_timer_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan, script_handle,
        NMO_PROJECT_SCRIPT_STEP_SCENE_START_THEN_TIMER_DEBUG_OUTPUT, message);
}

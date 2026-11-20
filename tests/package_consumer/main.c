/**
 * @file main.c
 * @brief Exercises the installed core, edit, Lua and project libraries.
 */

#include "nmo.h"
#include "nmo_lua.h"
#include "nmo_project.h"
#include "edit/nmo_behavior_execute.h"

#include <stdio.h>

static nmo_status_t verify_edit(nmo_behavior_execution_t *execution, void *user_data) {
    if (nmo_behavior_execution_context(execution) != user_data ||
        nmo_behavior_execution_transaction(execution) == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    return NMO_OK;
}

int main(void) {
    const uint32_t header_version = ((uint32_t)NMO_VERSION_MAJOR << 16)
        | ((uint32_t)NMO_VERSION_MINOR << 8)
        | (uint32_t)NMO_VERSION_PATCH;
    if (nmo_version_int() != header_version) {
        fprintf(stderr, "headers do not match library %s\n", nmo_version());
        return 1;
    }

    nmo_context_desc_t desc = {.data_dir = LIBNMO_DATA_DIR};
    nmo_context_t *ctx = nmo_context_create(&desc);
    if (ctx == NULL) {
        fprintf(stderr, "nmo_context_create failed\n");
        return 1;
    }
    nmo_behavior_execute_options_t options = nmo_behavior_execute_options_default();
    options.dry_run = true;
    nmo_status_t status = nmo_behavior_execute_new(ctx, NULL, &options, verify_edit, ctx);
    nmo_context_release(ctx);
    if (status != NMO_OK) {
        fprintf(stderr, "fresh document edit failed: %s\n", nmo_error_string(status));
        return 1;
    }

    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    if (runtime == NULL) {
        fprintf(stderr, "nmo_lua_runtime_create failed\n");
        return 1;
    }
    nmo_lua_runtime_destroy(runtime);

    nmo_project_plan_t *plan = NULL;
    if (nmo_project_plan_create(&plan) != NMO_OK || plan == NULL) {
        fprintf(stderr, "nmo_project_plan_create failed\n");
        return 1;
    }
    nmo_project_plan_destroy(plan);

    printf("libnmo %s\n", nmo_version());
    return 0;
}

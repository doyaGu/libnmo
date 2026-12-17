#include "nmo_cmd_behavior_run_report.h"
#include "behavior/nmo_script_model.h"

#include <stdlib.h>
#include <string.h>

bool run_vm_frame(FILE *stream, bool record, const nmo_engine_t *engine)
{
    nmo_engine_vm_frame_t state;
    if (!nmo_engine_vm_frame(engine, &state) || !state.size) return false;
    uint64_t size = state.size;
    if (record) return fwrite(&size, sizeof(size), 1, stream) == 1 &&
                       fwrite(state.bytes, 1, state.size, stream) == state.size;
    uint8_t buffer[16384];
    if (fread(&size, sizeof(size), 1, stream) != 1 || size != state.size) {
        fprintf(stderr, "VM frame %llu has a missing or different length\n",
                (unsigned long long)nmo_engine_frame(engine));
        return false;
    }
    for (size_t pos = 0; pos < state.size;) {
        size_t count = state.size - pos;
        if (count > sizeof(buffer)) count = sizeof(buffer);
        size_t got = fread(buffer, 1, count, stream);
        if (got != count || memcmp(buffer, state.bytes + pos, count)) {
            size_t i = 0;
            while (i < got && buffer[i] == state.bytes[pos + i]) ++i;
            fprintf(stderr, "VM mismatch at frame %llu, byte %zu of %zu\n",
                    (unsigned long long)nmo_engine_frame(engine), pos + i, state.size);
            return false;
        }
        pos += count;
    }
    return true;
}

/* "Name#id" from the script model of the file the engine runs it from; NULL on OOM. */
char *run_label_dup(const nmo_engine_t *engine, nmo_object_id_t id)
{
    size_t length = nmo_engine_label(engine, id, NULL, 0);
    char *label = (char *)malloc(length + 1u);
    if (label != NULL) {
        nmo_engine_label(engine, id, label, length + 1u);
    }
    return label;
}

bool run_add_failure(nmo_cli_record_t *rec, const nmo_engine_t *engine)
{
    nmo_engine_event_t event;
    bool failed = nmo_engine_failure(engine, &event);
    if (!nmo_cli_record_bool(rec, "failed", "Failed", failed)) {
        return false;
    }
    if (!failed) {
        return true;
    }
    nmo_cli_record_t *failure = nmo_cli_record_object(rec, "failure");
    char *behavior = event.behavior_id != 0 ? run_label_dup(engine, event.behavior_id) : NULL;
    char *object = event.object_id != 0 ? run_label_dup(engine, event.object_id) : NULL;
    bool ok = failure != NULL && (event.behavior_id == 0 || behavior != NULL) &&
              (event.object_id == 0 || object != NULL) &&
              nmo_cli_record_str(failure, "kind", "Failure kind", nmo_engine_event_kind_name(event.kind)) &&
              nmo_cli_record_uint(failure, "frame", "Failure frame", event.frame) &&
              nmo_cli_record_real(failure, "time_ms", NULL, event.time, "%.3f") &&
              nmo_cli_record_uint(failure, "behavior_id", NULL, event.behavior_id) &&
              nmo_cli_record_uint(failure, "object_id", NULL, event.object_id) &&
              nmo_cli_record_int(failure, "result", "Failure result", event.result);
    if (ok && behavior != NULL) {
        ok = nmo_cli_record_str(failure, "behavior", "Failure behavior", behavior);
    }
    if (ok && object != NULL) {
        ok = nmo_cli_record_str(failure, "object", "Failure object", object);
    }
    free(behavior);
    free(object);
    return ok;
}

bool run_add_unknown(nmo_cli_record_t *rec, const nmo_engine_t *engine,
                     const run_progress_t *progress)
{
    nmo_cli_record_array_t *list =
        nmo_cli_record_array(rec, "unknown_blocks", "Building blocks without a function");
    if (list == NULL) {
        return false;
    }
    nmo_cli_record_array_omit_empty(list);
    for (size_t i = 0; i < progress->unknown_count; i++) {
        const run_unknown_t *u = &progress->unknown[i];
        const nmo_script_node_t *node = nmo_engine_script_node(engine, u->first_behavior);
        const char *name = node != NULL && node->prototype_name != NULL ? node->prototype_name
                                                                         : "?";
        char guid[NMO_GUID_STRING_SIZE];
        nmo_guid_format(u->prototype, guid, sizeof(guid));
        nmo_cli_record_t *item = nmo_cli_record_new();
        bool ok = item != NULL && nmo_cli_record_str(item, "prototype", NULL, name) &&
                  nmo_cli_record_guid(item, "guid", NULL, u->prototype) &&
                  nmo_cli_record_uint(item, "executions", NULL, u->count) &&
                  nmo_cli_record_set_summary_fmt(item, "  %s %s: %llu execution%s", name, guid,
                                                 (unsigned long long)u->count,
                                                 u->count == 1 ? "" : "s");
        if (!ok || !nmo_cli_record_array_add(list, item)) {
            if (!ok) {
                nmo_cli_record_free(item);
            }
            return false;
        }
    }
    return true;
}

/* The operations asked for with no function for their types: their outputs never changed */
bool run_add_missing_operations(nmo_cli_record_t *rec, const nmo_engine_t *engine)
{
    nmo_cli_record_array_t *list =
        nmo_cli_record_array(rec, "missing_operations", "Operations without a function");
    if (list == NULL) {
        return false;
    }
    nmo_cli_record_array_omit_empty(list);
    size_t count = 0;
    const nmo_engine_missing_operation_t *missing = nmo_engine_missing_operations(engine, &count);
    for (size_t i = 0; i < count; i++) {
        const nmo_engine_missing_operation_t *m = &missing[i];
        nmo_cli_record_t *item = nmo_cli_record_new();
        bool ok = item != NULL && nmo_cli_record_str(item, "operation", NULL, m->operation_name) &&
                  nmo_cli_record_guid(item, "guid", NULL, m->operation) &&
                  nmo_cli_record_str(item, "result", NULL, m->result_name) &&
                  (m->input1_name == NULL || nmo_cli_record_str(item, "input1", NULL, m->input1_name)) &&
                  (m->input2_name == NULL || nmo_cli_record_str(item, "input2", NULL, m->input2_name)) &&
                  nmo_cli_record_uint(item, "runs", NULL, m->count) &&
                  nmo_cli_record_set_summary_fmt(item, "  %s: %s <- %s, %s: %u run%s", m->operation_name,
                                                 m->result_name, m->input1_name != NULL ? m->input1_name : "None",
                                                 m->input2_name != NULL ? m->input2_name : "None", m->count,
                                                 m->count == 1u ? "" : "s");
        if (!ok || !nmo_cli_record_array_add(list, item)) {
            if (!ok) {
                nmo_cli_record_free(item);
            }
            return false;
        }
    }
    return true;
}

bool run_add_active_scripts(nmo_cli_record_t *rec, const nmo_engine_t *engine)
{
    nmo_cli_record_array_t *list =
        nmo_cli_record_array(rec, "active_scripts", "Active scripts");
    if (list == NULL) {
        return false;
    }
    /* The scripts of every file the engine runs, loaded ones too */
    int32_t count = nmo_engine_script_count(engine);
    for (int32_t i = 0; i < count; i++) {
        nmo_object_id_t id = nmo_engine_script_id(engine, i);
        if (!nmo_engine_behavior_is_active(engine, id)) {
            continue;
        }
        const char *name = nmo_engine_object_name(engine, id);
        char *label = run_label_dup(engine, id);
        nmo_cli_record_t *item = nmo_cli_record_new();
        bool ok = label != NULL && item != NULL &&
                  nmo_cli_record_uint(item, "id", NULL, id) &&
                  nmo_cli_record_str(item, "name", NULL, name != NULL ? name : "") &&
                  nmo_cli_record_set_summary_fmt(item, "  %s", label);
        free(label);
        if (!ok || !nmo_cli_record_array_add(list, item)) {
            if (!ok) {
                nmo_cli_record_free(item);
            }
            return false;
        }
    }
    return true;
}

#ifdef NMO_HAS_PHYSICS_IVP
static bool run_control_ivp(yyjson_mut_doc *doc, yyjson_mut_val *root,
                            const nmo_physics_ivp_t *physics, uint32_t mode)
{
    bool bits_mode = mode >= 2u;
    yyjson_mut_val *rows = yyjson_mut_obj_add_arr(doc, root, bits_mode ? "ivp_bits" : "ivp");
    if (rows == NULL) return false;
    for (size_t i = 0; i < nmo_physics_ivp_body_count(physics); ++i) {
        nmo_physics_ivp_body_state_t body;
        if (!nmo_physics_ivp_body_state_at(physics, i, &body)) return false;
        yyjson_mut_val *row = yyjson_mut_arr_add_arr(doc, rows);
        if (!row || !yyjson_mut_arr_add_uint(doc, row, body.entity) ||
            !yyjson_mut_arr_add_bool(doc, row, body.present) ||
            !yyjson_mut_arr_add_uint(doc, row, body.movement) ||
            !yyjson_mut_arr_add_bool(doc, row, body.fixed)) return false;
        const double *vectors[] = {body.position, body.orientation, body.velocity, body.angular_velocity};
        const size_t lengths[] = {3, 4, 3, 3};
        for (size_t v = 0; v < 4; ++v) {
            for (size_t k = 0; k < lengths[v]; ++k) {
                if (bits_mode) {
                    uint64_t bits = 0;
                    memcpy(&bits, &vectors[v][k], sizeof(bits));
                    if (!yyjson_mut_arr_add_uint(doc, row, bits)) return false;
                } else {
                    if (!yyjson_mut_arr_add_real(doc, row, vectors[v][k])) return false;
                }
            }
        }
    }
    return true;
}

static bool run_control_diag(yyjson_mut_doc *doc, yyjson_mut_val *root,
                             const nmo_engine_t *engine, const nmo_physics_ivp_t *physics,
                             const float *view)
{
    nmo_engine_diagnostic_summary_t eng;
    nmo_physics_ivp_diagnostic_t ivp = {0};
    if (!nmo_engine_diagnostic_summary(engine, &eng)) return false;
    if (physics != NULL && !nmo_physics_ivp_diagnostic(physics, &ivp)) return false;
    yyjson_mut_val *diag = yyjson_mut_obj_add_obj(doc, root, "diag");
    if (diag == NULL) return false;
    bool ok = yyjson_mut_obj_add_uint(doc, diag, "engine_time_bits", eng.time_bits) &&
              yyjson_mut_obj_add_bool(doc, diag, "ivp_has_env", ivp.has_env) &&
              yyjson_mut_obj_add_uint(doc, diag, "ivp_time_bits", ivp.time_bits) &&
              yyjson_mut_obj_add_uint(doc, diag, "ivp_next_psi_time_bits", ivp.next_psi_time_bits) &&
              yyjson_mut_obj_add_int(doc, diag, "ivp_movement_check_countdown",
                                     ivp.movement_check_countdown) &&
              yyjson_mut_obj_add_uint(doc, diag, "engine_random_state", eng.random_state) &&
              yyjson_mut_obj_add_uint(doc, diag, "next_engine_id", eng.next_engine_id) &&
              yyjson_mut_obj_add_uint(doc, diag, "live_objects", eng.live_object_count) &&
              yyjson_mut_obj_add_uint(doc, diag, "pending_messages", eng.pending_message_count) &&
              yyjson_mut_obj_add_uint(doc, diag, "pending_message_hash", eng.pending_message_hash) &&
              yyjson_mut_obj_add_uint(doc, diag, "received_messages", eng.received_message_count) &&
              yyjson_mut_obj_add_uint(doc, diag, "received_message_hash", eng.received_message_hash) &&
              yyjson_mut_obj_add_uint(doc, diag, "delayed_links", eng.delayed_link_count) &&
              yyjson_mut_obj_add_uint(doc, diag, "delayed_link_hash", eng.delayed_link_hash) &&
              yyjson_mut_obj_add_uint(doc, diag, "waits", eng.wait_count) &&
              yyjson_mut_obj_add_uint(doc, diag, "wait_hash", eng.wait_hash) &&
              yyjson_mut_obj_add_uint(doc, diag, "active_scripts", eng.active_script_count) &&
              yyjson_mut_obj_add_uint(doc, diag, "active_behaviors", eng.active_behavior_count) &&
              yyjson_mut_obj_add_uint(doc, diag, "joint_count", eng.joint_count) &&
              yyjson_mut_obj_add_uint(doc, diag, "ivp_joint_count", ivp.joint_count) &&
              yyjson_mut_obj_add_uint(doc, diag, "liquid_count", ivp.liquid_count);
    if (!ok) return false;
    if (view != NULL) {
        yyjson_mut_val *cam = yyjson_mut_obj_add_arr(doc, diag, "camera_matrix_bits");
        if (cam == NULL) return false;
        for (int k = 0; k < 16; ++k) {
            uint32_t bits = 0;
            memcpy(&bits, &view[k], sizeof(bits));
            if (!yyjson_mut_arr_add_uint(doc, cam, bits)) return false;
        }
    } else if (!yyjson_mut_obj_add_null(doc, diag, "camera_matrix_bits")) {
        return false;
    }
    return true;
}

bool run_report_ivp(yyjson_mut_doc *doc, yyjson_mut_val *root, yyjson_mut_val *gameplay,
                    const run_gameplay_t *progress, const nmo_engine_t *engine,
                    const nmo_physics_ivp_t *physics, const float *view, uint32_t mode)
{
    return yyjson_mut_obj_add_uint(doc, gameplay, "death_messages", progress->death_messages) &&
           run_control_ivp(doc, root, physics, mode) &&
           (mode < 2u || run_control_diag(doc, root, engine, physics, view));
}
#endif

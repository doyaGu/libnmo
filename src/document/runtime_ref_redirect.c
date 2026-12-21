/**
 * @file runtime_ref_redirect.c
 * @brief Points references at replacement objects, parameter sub-chunks included
 */

#include "nmo_runtime_kernel.h"

#include "core/nmo_arena.h"
#include "format/nmo_chunk_api.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

typedef struct runtime_redirect {
    const nmo_object_id_t *from;
    const nmo_object_id_t *to;
    size_t count;
    bool seen;
    /* A reference to one of `from` that cannot follow it */
    bool stuck;
} runtime_redirect_t;

static nmo_object_id_t runtime_redirect_id(void *user, nmo_object_id_t id)
{
    runtime_redirect_t *redirect = user;
    for (size_t i = 0; id != NMO_OBJECT_ID_NONE && i < redirect->count; ++i) {
        if (redirect->from[i] == id) {
            redirect->seen = true;
            return redirect->to[i];
        }
    }
    return id;
}

/* The same ID back; records whether it is one being redirected */
static nmo_object_id_t runtime_redirect_probe(void *user, nmo_object_id_t id)
{
    (void)runtime_redirect_id(user, id);
    return id;
}

static void runtime_redirect_mismatched(void *user, nmo_object_id_t id)
{
    runtime_redirect_t *redirect = user;
    for (size_t i = 0; id != NMO_OBJECT_ID_NONE && i < redirect->count; ++i) {
        if (redirect->from[i] == id) {
            redirect->stuck = true;
        }
    }
}

/* A parameter's sub-chunk through a redirect. Reading it rewrites it, so it
 * is read from a copy, and rewritten only when it refers to an object being
 * redirected, never by a probe. */
static nmo_status_t runtime_redirect_subchunk(
    nmo_parameter_state_t *param,
    runtime_redirect_t *redirect,
    bool probe)
{
    nmo_arena_t *scratch = nmo_arena_create(NULL, 16u * 1024u);
    if (scratch == NULL) {
        return NMO_ERR_NOMEM;
    }
    runtime_redirect_t seen = {redirect->from, redirect->from, redirect->count, false, false};
    nmo_parameter_state_t view = *param;
    view.subchunk = nmo_chunk_clone(param->subchunk, scratch);
    nmo_status_t status = view.subchunk != NULL ? NMO_OK : NMO_ERR_NOMEM;
    if (status == NMO_OK) {
        status = nmo_parameter_remap_subchunk(&view, scratch, runtime_redirect_probe, &seen);
    }
    if (status == NMO_OK && seen.seen) {
        redirect->seen = true;
        if (!probe) {
            view = *param;
            view.subchunk = nmo_chunk_clone(param->subchunk, scratch);
            status = view.subchunk != NULL ? NMO_OK : NMO_ERR_NOMEM;
            if (status == NMO_OK) {
                status = nmo_parameter_remap_subchunk(
                    &view, param->subchunk->arena, runtime_redirect_id, redirect);
            }
            if (status == NMO_OK) {
                param->subchunk = view.subchunk;
            }
        }
    }
    nmo_arena_destroy(scratch);
    return status;
}

/* Every reference of the instance through a redirect */
static nmo_status_t runtime_redirect(
    const nmo_type_descriptor_t *type,
    void *instance,
    runtime_redirect_t *redirect,
    bool probe)
{
    NMO_RETURN_IF_ERROR(nmo_runtime_map_refs_but_subchunks(
        type, instance, probe ? runtime_redirect_probe : runtime_redirect_id,
        runtime_redirect_mismatched, redirect));
    const nmo_type_descriptor_ext_t *layout = type->ext;
    const bool has_layout = layout != NULL && layout->hierarchy != NULL &&
                            layout->hierarchy_depth > 0;
    const size_t level_count = has_layout ? layout->hierarchy_depth : 1u;
    for (size_t level = 0u; level < level_count; ++level) {
        const nmo_type_descriptor_t *current = has_layout ? layout->hierarchy[level] : type;
        const uint32_t offset = has_layout && layout->state_offsets != NULL ? layout->state_offsets[level] : 0u;
        if (current == NULL || !nmo_guid_equals(current->guid, CKPGUID_PARAMETER)) {
            continue;
        }
        nmo_parameter_state_t *param = (nmo_parameter_state_t *)((uint8_t *)instance + offset);
        if (param->mode == CKPARAM_MODE_SUBCHUNK && param->subchunk != NULL) {
            NMO_RETURN_IF_ERROR(runtime_redirect_subchunk(param, redirect, probe));
        }
    }
    return NMO_OK;
}

nmo_status_t nmo_runtime_refs_hold(
    const nmo_type_descriptor_t *type,
    void *instance,
    const nmo_object_id_t *from,
    size_t count,
    bool *out_holds)
{
    if (out_holds == NULL || (count != 0u && from == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_holds = false;
    if (type == NULL || instance == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    runtime_redirect_t probe = {from, from, count, false, false};
    nmo_status_t status = count != 0u ? runtime_redirect(type, instance, &probe, true) : NMO_OK;
    *out_holds = status == NMO_OK && (probe.seen || probe.stuck);
    return status;
}

nmo_status_t nmo_runtime_redirect_refs(
    const nmo_type_descriptor_t *type,
    void *instance,
    const nmo_object_id_t *from,
    const nmo_object_id_t *to,
    size_t count)
{
    if (count != 0u && (from == NULL || to == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (type == NULL || instance == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    runtime_redirect_t redirect = {from, to, count, false, false};
    nmo_status_t status = count != 0u ? runtime_redirect(type, instance, &redirect, false) : NMO_OK;
    return status == NMO_OK && redirect.stuck ? NMO_ERR_VALIDATION_FAILED : status;
}

/**
 * @file store.c
 * @brief engine_store.h over libnmo's internal runtime, session and behavior
 *        interfaces. The only engine file that includes them.
 */

#include "../engine_store.h"

#include "../../behavior/behavior_internal.h"
#include "../../runtime/runtime_internal.h"
#include "../../session/session_internal.h"

nmo_session_t *eng_store_session_borrowing_context(nmo_context_t *ctx, nmo_allocator_t *allocator)
{
    return nmo_session_create_borrowing_context(ctx, allocator);
}

nmo_status_t eng_store_load_file(nmo_session_t *session, const char *path,
                                 const nmo_load_options_t *options)
{
    return nmo_session_load_file(session, path, options, NULL);
}

nmo_status_t eng_store_borrow_document(nmo_session_t *session, nmo_document_t **out_document)
{
    return nmo_session_borrow_document(session, out_document);
}

nmo_status_t eng_store_create_object(nmo_session_t *session, nmo_class_id_t class_id, const char *name,
                                     nmo_object_id_t *out_id)
{
    return nmo_session_create_object(session, class_id, name, NMO_GUID(0u, 0u), out_id, NULL);
}

nmo_status_t eng_store_copy_objects(nmo_session_t *session, const nmo_object_id_t *ids, size_t count)
{
    return nmo_session_copy_objects(session, ids, count, 0u, NULL);
}

void eng_store_destroy_object_state(nmo_session_t *session, nmo_object_t *object)
{
    nmo_runtime_destroy_object_state(session, object);
}

nmo_object_repository_t *eng_store_session_repository(const nmo_session_t *session)
{
    return nmo_session_get_repository(session);
}

nmo_object_repository_t *eng_store_workspace_repository(const nmo_workspace_t *workspace)
{
    return nmo_workspace_internal_repository(workspace);
}

nmo_context_t *eng_store_workspace_context(const nmo_workspace_t *workspace)
{
    return nmo_workspace_internal_context(workspace);
}

const nmo_file_state_t *eng_store_file_state(const nmo_document_t *document)
{
    return nmo_document_internal_file_state(document);
}

nmo_status_t eng_store_message_names(nmo_workspace_t *workspace, nmo_arena_t *arena,
                                     const char ***out_names, uint32_t *out_count)
{
    return nmo_workspace_internal_message_names(workspace, arena, out_names, out_count);
}

nmo_status_t eng_store_attribute_types(nmo_workspace_t *workspace,
                                       struct nmo_attributemanager_state *out_state)
{
    return nmo_workspace_internal_attribute_types(workspace, out_state);
}

nmo_status_t eng_store_script_model(nmo_workspace_t *workspace, nmo_allocator_t *allocator,
                                    nmo_script_model_t **out_model)
{
    return nmo_script_model_build_with_allocator(workspace, allocator, out_model);
}

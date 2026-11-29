/**
 * @file engine_store.h
 * @brief The libnmo operations the engine runs on that libnmo does not
 *        publish: opening and filling the sessions of the documents the
 *        engine runs, making, copying and freeing their objects, and reading
 *        the file data the engine's managers start from (src/engine/store/).
 *
 * libnmo is the database the engine interprets and executes. Everything
 * else the engine reads and writes goes through libnmo's public headers;
 * these are the operations that still need its internals, so the rest of
 * the engine includes no private libnmo runtime, session or behavior header
 * (tests/layering_audit.cmake checks it). The header itself uses public
 * types only.
 */

#ifndef NMO_ENGINE_STORE_H
#define NMO_ENGINE_STORE_H

#include "core/nmo_allocator.h"
#include "core/nmo_arena.h"
#include "behavior/nmo_script_model.h"
#include "session/nmo_deserializer.h"
#include "format/nmo_file_state.h"
#include "format/nmo_object.h"
#include "runtime/nmo_document.h"
#include "runtime/nmo_workspace.h"

typedef struct nmo_session nmo_session_t;
struct nmo_attributemanager_state;

/* A session whose objects live in `allocator`, under a context its world already pins */
nmo_session_t *eng_store_session_borrowing_context(nmo_context_t *ctx, nmo_allocator_t *allocator);
/* Read the file at `path` into `session` */
nmo_status_t eng_store_load_file(nmo_session_t *session, const char *path,
                                 const nmo_load_options_t *options);
/* The session's document, borrowed: destroy it to let go */
nmo_status_t eng_store_borrow_document(nmo_session_t *session, nmo_document_t **out_document);
/* Make an object of `class_id` named `name` (no type GUID) in the session */
nmo_status_t eng_store_create_object(nmo_session_t *session, nmo_class_id_t class_id, const char *name,
                                     nmo_object_id_t *out_id);
/* Copy the session's objects `ids` into it, as CKContext::CopyObjects does */
nmo_status_t eng_store_copy_objects(nmo_session_t *session, const nmo_object_id_t *ids, size_t count);
/* Free what the session keeps for an object taken out of its repository */
void eng_store_destroy_object_state(nmo_session_t *session, nmo_object_t *object);
nmo_object_repository_t *eng_store_session_repository(const nmo_session_t *session);
nmo_object_repository_t *eng_store_workspace_repository(const nmo_workspace_t *workspace);
nmo_context_t *eng_store_workspace_context(const nmo_workspace_t *workspace);
/* The file state the document was loaded with */
const nmo_file_state_t *eng_store_file_state(const nmo_document_t *document);
/* The file's message type names (Message Manager data), by type, in `arena` */
nmo_status_t eng_store_message_names(nmo_workspace_t *workspace, nmo_arena_t *arena,
                                     const char ***out_names, uint32_t *out_count);
/* The file's attribute types (Attribute Manager data), by type */
nmo_status_t eng_store_attribute_types(nmo_workspace_t *workspace,
                                       struct nmo_attributemanager_state *out_state);
/* The workspace's behavior graphs as a script model, allocated from `allocator` */
nmo_status_t eng_store_script_model(nmo_workspace_t *workspace, nmo_allocator_t *allocator,
                                    nmo_script_model_t **out_model);

#endif /* NMO_ENGINE_STORE_H */

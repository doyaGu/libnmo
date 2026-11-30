/**
 * @file object_source.c
 * @brief The object source over a document: its repository, its context's
 *        registries and its message names.
 */

#include "document/nmo_object_source.h"

#include "document_internal.h"
#include "format/nmo_object.h"
#include "object/nmo_context.h"
#include "object/nmo_object_repository.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_system.h"

#include <stdint.h>

static const nmo_object_t *document_object(void *user, nmo_object_id_t id)
{
    nmo_object_repository_t *repo = nmo_document_internal_repository(user);
    return repo != NULL && id != 0 ? nmo_object_repository_find_by_id(repo, id) : NULL;
}

static nmo_class_id_t document_class_of(void *user, nmo_object_id_t id)
{
    const nmo_object_t *object = document_object(user, id);
    return object != NULL ? nmo_object_get_class_id(object) : 0u;
}

static const void *document_state(void *user, nmo_object_id_t id)
{
    const nmo_object_t *object = document_object(user, id);
    return object != NULL ? nmo_object_get_state(object) : NULL;
}

/* The object's own type decides, its explicit type GUID first, as the document's queries do */
static const void *document_layer(void *user, nmo_object_id_t id,
                                  const nmo_type_descriptor_t *layer)
{
    const nmo_object_t *object = document_object(user, id);
    const nmo_type_registry_t *types = nmo_document_internal_type_registry(user);
    if (object == NULL || layer == NULL || types == NULL ||
        !nmo_type_query_object_is_derived_from_class(types, object, layer->class_id)) {
        return NULL;
    }
    /* The query only reads the object */
    nmo_object_t *readable = (nmo_object_t *)(uintptr_t)object;
    return nmo_type_query_object_get_ancestor_state_by_guid(types, readable, layer->guid);
}

static const char *document_name(void *user, nmo_object_id_t id)
{
    const nmo_object_t *object = document_object(user, id);
    return object != NULL ? nmo_object_get_name(object) : NULL;
}

static bool document_next(void *user, size_t *cursor, nmo_object_id_t *out_id)
{
    nmo_object_repository_t *repo = nmo_document_internal_repository(user);
    size_t count = repo != NULL ? nmo_object_repository_get_count(repo) : 0u;
    while (*cursor < count) {
        const nmo_object_t *object = nmo_object_repository_get_by_index(repo, (*cursor)++);
        if (object != NULL) {
            *out_id = nmo_object_get_id(object);
            return true;
        }
    }
    return false;
}

static nmo_status_t document_message_name(void *user, uint32_t index, char *buffer, size_t size)
{
    return nmo_document_internal_message_name(user, index, buffer, size);
}

nmo_status_t nmo_document_object_source(const nmo_document_t *document, nmo_object_source_t *out)
{
    if (document == NULL || out == NULL) return NMO_ERR_INVALID_ARGUMENT;
    nmo_context_t *ctx = nmo_document_get_context(document);
    const nmo_type_registry_t *types = ctx != NULL ? nmo_context_get_type_registry(ctx) : NULL;
    if (types == NULL || nmo_document_internal_repository(document) == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    *out = (nmo_object_source_t){
        /* Only read: the document is held as `void *` for the callbacks */
        .user = (void *)(uintptr_t)document,
        .types = types,
        .behaviors = nmo_context_get_bb_registry(ctx),
        .class_of = document_class_of,
        .state = document_state,
        .layer = document_layer,
        .name = document_name,
        .next = document_next,
        .message_name = document_message_name,
    };
    return NMO_OK;
}

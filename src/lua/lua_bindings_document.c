#include "lua_bindings_internal.h"

#include "document/nmo_document_compare.h"
#include "document/nmo_document_file_state.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_save.h"
#include "document/nmo_document_stats.h"
#include "lua/nmo_lua_runtime.h"
#include "object/nmo_object_index.h"
#include "object/nmo_object_query.h"
#include "../document/nmo_session_pipeline.h"
#include "lauxlib.h"

static void nmo_lua_document_push_guid_string(lua_State *state, nmo_guid_t guid)
{
    char guid_buffer[32];
    if (nmo_guid_is_null(guid)) {
        lua_pushnil(state);
        return;
    }

    if (nmo_guid_format(guid, guid_buffer, sizeof(guid_buffer)) <= 0) {
        lua_pushnil(state);
        return;
    }

    lua_pushstring(state, guid_buffer);
}

static void nmo_lua_document_push_compare_stats(
    lua_State *state,
    const nmo_comparison_result_stats_t *stats)
{
    lua_createtable(state, 0, 8);
    nmo_lua_set_boolean_field(state, "match", stats->match);
    nmo_lua_set_integer_field(
        state, "objects_compared", (lua_Integer)stats->objects_compared);
    nmo_lua_set_integer_field(
        state, "objects_matched", (lua_Integer)stats->objects_matched);
    nmo_lua_set_integer_field(
        state, "managers_compared", (lua_Integer)stats->managers_compared);
    nmo_lua_set_integer_field(
        state, "managers_matched", (lua_Integer)stats->managers_matched);
    nmo_lua_set_integer_field(state, "diff_count", (lua_Integer)stats->diff_count);
    nmo_lua_set_boolean_field(state, "diff_overflow", stats->diff_overflow);
}

static void nmo_lua_document_push_runtime_load_stats(
    lua_State *state,
    const nmo_runtime_load_stats_t *stats)
{
    size_t i = 0u;
    lua_createtable(state, 0, 5);
    nmo_lua_set_integer_field(
        state, "total_objects", (lua_Integer)stats->total_objects);
    nmo_lua_set_integer_field(state, "flags", (lua_Integer)stats->flags);

    lua_createtable(state, 0, 6);
    nmo_lua_set_integer_field(
        state, "total", (lua_Integer)stats->references.total);
    nmo_lua_set_integer_field(
        state, "resolved", (lua_Integer)stats->references.resolved);
    nmo_lua_set_integer_field(
        state, "unresolved", (lua_Integer)stats->references.unresolved);
    nmo_lua_set_integer_field(
        state, "ambiguous", (lua_Integer)stats->references.ambiguous);
    nmo_lua_set_integer_field(
        state,
        "unresolved_preview_count",
        (lua_Integer)stats->references.unresolved_preview_count);
    lua_createtable(state, (int)stats->references.unresolved_preview_count, 0);
    for (i = 0u; i < stats->references.unresolved_preview_count &&
                 i < (sizeof(stats->references.unresolved_preview) /
                       sizeof(stats->references.unresolved_preview[0]));
         ++i) {
        lua_createtable(state, 0, 2);
        nmo_lua_set_integer_field(
            state,
            "id",
            (lua_Integer)stats->references.unresolved_preview[i].id);
        nmo_lua_set_integer_field(
            state,
            "class_id",
            (lua_Integer)stats->references.unresolved_preview[i].class_id);
        lua_rawseti(state, -2, (lua_Integer)i + 1);
    }
    lua_setfield(state, -2, "unresolved_preview");
    lua_setfield(state, -2, "references");

    lua_createtable(state, 0, 4);
    nmo_lua_set_integer_field(
        state, "class_entries", (lua_Integer)stats->indexes.class_entries);
    nmo_lua_set_integer_field(
        state, "name_entries", (lua_Integer)stats->indexes.name_entries);
    nmo_lua_set_integer_field(
        state, "guid_entries", (lua_Integer)stats->indexes.guid_entries);
    nmo_lua_set_integer_field(
        state, "memory_usage", (lua_Integer)stats->indexes.memory_usage);
    lua_setfield(state, -2, "indexes");

    lua_createtable(state, 0, 2);
    nmo_lua_set_integer_field(
        state, "invoked", (lua_Integer)stats->object_postload.invoked);
    nmo_lua_set_integer_field(
        state, "errors", (lua_Integer)stats->object_postload.errors);
    lua_setfield(state, -2, "object_postload");

    nmo_lua_set_integer_field(
        state, "manager_errors", (lua_Integer)stats->manager_errors);
}

static void nmo_lua_document_push_plugin_diagnostics(
    lua_State *state,
    const nmo_plugin_diagnostics_t *diag)
{
    size_t i = 0u;
    lua_createtable(state, 0, 5);
    nmo_lua_set_integer_field(state, "entry_count", (lua_Integer)diag->entry_count);
    nmo_lua_set_integer_field(state, "missing_count", (lua_Integer)diag->missing_count);
    nmo_lua_set_integer_field(state, "outdated_count", (lua_Integer)diag->outdated_count);
    nmo_lua_set_boolean_field(
        state, "extension_registry_available", diag->extension_registry_available);

    lua_createtable(state, (int)diag->entry_count, 0);
    for (i = 0u; i < diag->entry_count; ++i) {
        const nmo_plugin_dependency_status_t *entry = &diag->entries[i];
        lua_createtable(state, 0, 7);
        nmo_lua_document_push_guid_string(state, entry->guid);
        lua_setfield(state, -2, "guid");
        nmo_lua_set_integer_field(state, "category", (lua_Integer)entry->category);
        nmo_lua_set_integer_field(
            state, "required_version", (lua_Integer)entry->required_version);
        nmo_lua_set_integer_field(
            state, "resolved_version", (lua_Integer)entry->resolved_version);
        nmo_lua_set_optional_string_field(state, "resolved_name", entry->resolved_name);
        nmo_lua_set_integer_field(
            state, "status_flags", (lua_Integer)entry->status_flags);
        lua_rawseti(state, -2, (lua_Integer)i + 1);
    }
    lua_setfield(state, -2, "entries");
}

static void nmo_lua_document_push_included_files(lua_State *state,
                                                 const nmo_included_file_t *files,
                                                 size_t count)
{
    size_t i = 0u;
    lua_createtable(state, (int)count, 0);
    for (i = 0u; i < count; ++i) {
        const nmo_included_file_t *entry = &files[i];
        const nmo_object_id_t *owner_ids =
            (const nmo_object_id_t *)entry->owner_ids.data;
        size_t owner_count = entry->owner_ids.count;
        size_t owner_index = 0u;

        lua_createtable(state, 0, 5);
        nmo_lua_set_optional_string_field(state, "name", entry->name);
        nmo_lua_set_integer_field(state, "size", (lua_Integer)entry->size);
        nmo_lua_set_integer_field(
            state, "attributes", (lua_Integer)entry->attributes);
        if (entry->data != NULL && entry->size > 0u) {
            lua_pushlstring(state, (const char *)entry->data, entry->size);
        } else {
            lua_pushnil(state);
        }
        lua_setfield(state, -2, "data");

        lua_createtable(state, (int)owner_count, 0);
        for (owner_index = 0u; owner_index < owner_count; ++owner_index) {
            lua_pushinteger(state, (lua_Integer)owner_ids[owner_index]);
            lua_rawseti(state, -2, (lua_Integer)owner_index + 1);
        }
        lua_setfield(state, -2, "owner_ids");
        lua_rawseti(state, -2, (lua_Integer)i + 1);
    }
}

static uint32_t nmo_lua_document_check_included_file_index(lua_State *state, int index)
{
    lua_Integer lua_index = luaL_checkinteger(state, index);
    if (lua_index < 1) {
        luaL_error(state, "included file index must be 1-based");
        return 0u;
    }
    if ((uint64_t)lua_index > (uint64_t)UINT32_MAX) {
        luaL_error(state, "included file index is too large");
        return 0u;
    }
    return (uint32_t)(lua_index - 1);
}

static int nmo_lua_document_load_file(lua_State *state)
{
    nmo_context_t *context = NULL;
    const char *path = NULL;
    nmo_document_t *document = NULL;
    nmo_status_t status =
        nmo_lua_check_context_handle(state, 1, &context, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid context handle");
    }

    path = luaL_checkstring(state, 2);
    status = nmo_document_load_file(context, path, NULL, NULL, &document);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to load document");
    }

    status = nmo_lua_push_document_handle(state, document);
    if (status != NMO_OK) {
        nmo_document_release(document);
        return nmo_lua_raise_last_error(state, status, "Failed to push document handle");
    }
    return 1;
}

static int nmo_lua_document_save_file(lua_State *state)
{
    nmo_document_t *document = NULL;
    const char *path = NULL;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    path = luaL_checkstring(state, 2);
    status = nmo_document_save_file(document, path, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to save document");
    }
    return 0;
}

static int nmo_lua_document_stats(lua_State *state)
{
    nmo_document_t *document = NULL;
    nmo_file_stats_t stats = {0};
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    status = nmo_document_stats_collect(document, &stats);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to collect document stats");
    }

    nmo_lua_push_file_stats(state, &stats);
    return 1;
}

static int nmo_lua_document_compare(lua_State *state)
{
    nmo_document_t *left = NULL;
    nmo_document_t *right = NULL;
    nmo_comparison_result_t result = {0};
    nmo_comparison_result_stats_t stats = {0};
    nmo_compare_flags_t flags = (nmo_compare_flags_t)luaL_optinteger(
        state, 3, NMO_COMPARE_DEFAULT);
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &left, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid left document handle");
    }
    status = nmo_lua_check_document_handle(state, 2, &right, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid right document handle");
    }

    nmo_comparison_result_init(&result);
    status = nmo_document_compare(left, right, flags, &result);
    if (status == NMO_OK) {
        status = nmo_comparison_result_collect_stats(&result, &stats);
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to compare documents");
    }

    nmo_lua_document_push_compare_stats(state, &stats);
    return 1;
}

static int nmo_lua_document_file_info(lua_State *state)
{
    nmo_document_t *document = NULL;
    nmo_file_info_t info = {0};
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    info = nmo_document_get_file_info(document);
    lua_createtable(state, 0, 9);
    nmo_lua_set_integer_field(state, "file_version", (lua_Integer)info.file_version);
    nmo_lua_set_integer_field(state, "file_version2", (lua_Integer)info.file_version2);
    nmo_lua_set_integer_field(state, "ck_version", (lua_Integer)info.ck_version);
    nmo_lua_set_integer_field(
        state, "product_version", (lua_Integer)info.product_version);
    nmo_lua_set_integer_field(
        state, "product_build", (lua_Integer)info.product_build);
    nmo_lua_set_integer_field(state, "file_size", (lua_Integer)info.file_size);
    nmo_lua_set_integer_field(state, "object_count", (lua_Integer)info.object_count);
    nmo_lua_set_integer_field(state, "manager_count", (lua_Integer)info.manager_count);
    nmo_lua_set_integer_field(state, "write_mode", (lua_Integer)info.write_mode);
    return 1;
}

static int nmo_lua_document_is_partial_load(lua_State *state)
{
    nmo_document_t *document = NULL;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    lua_pushboolean(state, nmo_document_is_partial_load(document) ? 1 : 0);
    return 1;
}

static int nmo_lua_document_has_materialized_load_state(lua_State *state)
{
    nmo_document_t *document = NULL;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    lua_pushboolean(state,
                    nmo_document_has_materialized_load_state(document) ? 1 : 0);
    return 1;
}

static int nmo_lua_document_runtime_load_stats(lua_State *state)
{
    nmo_document_t *document = NULL;
    nmo_runtime_load_stats_t stats = {0};
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    status = nmo_document_get_runtime_load_stats(document, &stats);
    if (status == NMO_ERR_NOT_FOUND) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state,
                                        status,
                                        "Failed to get runtime load stats");
    }

    nmo_lua_document_push_runtime_load_stats(state, &stats);
    return 1;
}

static int nmo_lua_document_plugin_diagnostics(lua_State *state)
{
    nmo_document_t *document = NULL;
    const nmo_plugin_diagnostics_t *diag = NULL;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    diag = nmo_document_get_plugin_diagnostics(document);
    if (diag == NULL) {
        lua_pushnil(state);
        return 1;
    }

    nmo_lua_document_push_plugin_diagnostics(state, diag);
    return 1;
}

static int nmo_lua_document_included_files(lua_State *state)
{
    nmo_document_t *document = NULL;
    uint32_t count = 0u;
    nmo_included_file_t *files = NULL;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    files = nmo_document_get_included_files(document, &count);
    if (files == NULL || count == 0u) {
        lua_createtable(state, 0, 0);
        return 1;
    }

    nmo_lua_document_push_included_files(state, files, count);
    return 1;
}

/* Commit `edit` if `status` is NMO_OK, else roll it back. */
static nmo_status_t lua_document_edit_finish(nmo_document_edit_t *edit, nmo_status_t status)
{
    if (status == NMO_OK) {
        return nmo_document_edit_commit(edit);
    }
    nmo_document_edit_rollback(edit);
    return status;
}

static int nmo_lua_document_add_included_file(lua_State *state)
{
    nmo_document_t *document = NULL;
    nmo_session_t *session = NULL;
    const char *name = NULL;
    size_t data_size = 0u;
    const char *data = NULL;
    nmo_arena_t *arena = NULL;
    nmo_object_id_t *owner_ids = NULL;
    size_t owner_count = 0u;
    nmo_included_file_metadata_t meta = {0};
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    session = nmo_document_internal_session(document);
    if (session == NULL) {
        return nmo_lua_raise_last_error(state, NMO_ERR_INVALID_STATE, "Document is detached");
    }

    name = luaL_checkstring(state, 2);
    data = luaL_checklstring(state, 3, &data_size);
    if (data_size > UINT32_MAX) {
        return nmo_lua_raise_last_error(state,
                                        NMO_ERR_INVALID_ARGUMENT,
                                        "Included file payload is too large");
    }

    if (!lua_isnoneornil(state, 4)) {
        int owner_index = lua_absindex(state, 4);
        if (!lua_istable(state, owner_index)) {
            return luaL_error(state, "included file owners must be a table");
        }

        owner_count = (size_t)lua_rawlen(state, owner_index);
        if (owner_count > 0u) {
            arena = nmo_arena_create(NULL, 0);
            if (arena == NULL) {
                return nmo_lua_raise_last_error(state,
                                                NMO_ERR_NOMEM,
                                                "Failed to allocate included file owner arena");
            }

            status = nmo_lua_collect_object_id_array(state,
                                                     4,
                                                     session,
                                                     arena,
                                                     &owner_ids,
                                                     &owner_count);
            if (status != NMO_OK) {
                nmo_arena_destroy(arena);
                return nmo_lua_raise_last_error(state,
                                                status,
                                                "Failed to collect included file owners");
            }
            meta.owner_ids = owner_ids;
            meta.owner_count = (uint32_t)owner_count;
        }
    }

    nmo_document_edit_t *edit = NULL;
    status = nmo_document_edit_begin(document, "add included file", &edit);
    if (status == NMO_OK) {
        status = lua_document_edit_finish(
            edit, nmo_document_edit_add_included_file(edit, name, data, (uint32_t)data_size,
                                                      owner_count > 0u ? &meta : NULL));
    }
    if (arena != NULL) {
        nmo_arena_destroy(arena);
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to add included file");
    }

    return 0;
}

static int nmo_lua_document_replace_included_file(lua_State *state)
{
    nmo_document_t *document = NULL;
    uint32_t file_index = 0u;
    size_t data_size = 0u;
    const char *data = NULL;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    file_index = nmo_lua_document_check_included_file_index(state, 2);
    data = luaL_checklstring(state, 3, &data_size);
    if (data_size > UINT32_MAX) {
        return nmo_lua_raise_last_error(state,
                                        NMO_ERR_INVALID_ARGUMENT,
                                        "Included file payload is too large");
    }

    nmo_document_edit_t *edit = NULL;
    status = nmo_document_edit_begin(document, "replace included file", &edit);
    if (status == NMO_OK) {
        status = lua_document_edit_finish(
            edit, nmo_document_edit_replace_included_file(edit, file_index, data,
                                                          (uint32_t)data_size));
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state,
                                        status,
                                        "Failed to replace included file");
    }

    return 0;
}

static int nmo_lua_document_set_included_file_owners(lua_State *state)
{
    nmo_document_t *document = NULL;
    nmo_session_t *session = NULL;
    uint32_t file_index = 0u;
    nmo_arena_t *arena = NULL;
    nmo_object_id_t *owner_ids = NULL;
    size_t owner_count = 0u;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    session = nmo_document_internal_session(document);
    if (session == NULL) {
        return nmo_lua_raise_last_error(state, NMO_ERR_INVALID_STATE, "Document is detached");
    }

    file_index = nmo_lua_document_check_included_file_index(state, 2);
    if (!lua_isnoneornil(state, 3)) {
        int owner_index = lua_absindex(state, 3);
        if (!lua_istable(state, owner_index)) {
            return luaL_error(state, "included file owners must be a table");
        }
        owner_count = (size_t)lua_rawlen(state, owner_index);
        if (owner_count > 0u) {
            arena = nmo_arena_create(NULL, 0);
            if (arena == NULL) {
                return nmo_lua_raise_last_error(state,
                                                NMO_ERR_NOMEM,
                                                "Failed to allocate included file owner arena");
            }

            status = nmo_lua_collect_object_id_array(state,
                                                     3,
                                                     session,
                                                     arena,
                                                     &owner_ids,
                                                     &owner_count);
            if (status != NMO_OK) {
                nmo_arena_destroy(arena);
                return nmo_lua_raise_last_error(state,
                                                status,
                                                "Failed to collect included file owners");
            }
        }
    }

    nmo_document_edit_t *edit = NULL;
    status = nmo_document_edit_begin(document, "set included file owners", &edit);
    if (status == NMO_OK) {
        status = lua_document_edit_finish(
            edit, nmo_document_edit_set_included_file_owners(edit, file_index, owner_ids,
                                                             (uint32_t)owner_count));
    }
    if (arena != NULL) {
        nmo_arena_destroy(arena);
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state,
                                        status,
                                        "Failed to set included file owners");
    }

    return 0;
}

static int nmo_lua_document_remove_included_file(lua_State *state)
{
    nmo_document_t *document = NULL;
    uint32_t file_index = 0u;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    file_index = nmo_lua_document_check_included_file_index(state, 2);
    nmo_document_edit_t *edit = NULL;
    status = nmo_document_edit_begin(document, "remove included file", &edit);
    if (status == NMO_OK) {
        status = lua_document_edit_finish(
            edit, nmo_document_edit_remove_included_file(edit, file_index));
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state,
                                        status,
                                        "Failed to remove included file");
    }

    return 0;
}

static int nmo_lua_document_apply_edit_flags(lua_State *state)
{
    nmo_document_t *document = NULL;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    uint32_t flags = (uint32_t)luaL_checkinteger(state, 2);
    status = nmo_document_apply_edit_flags(document, flags);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to apply document edit flags");
    }

    return 0;
}

static int nmo_lua_document_create(lua_State *state)
{
    nmo_context_t *context = NULL;
    nmo_status_t status = nmo_lua_check_context_handle(state, 1, &context, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid context handle");
    }

    nmo_document_t *document = nmo_document_create(context, NULL);
    if (document == NULL) {
        return nmo_lua_raise_last_error(state, NMO_ERR_NOMEM, "Failed to create document");
    }
    status = nmo_lua_push_document_handle(state, document);
    if (status != NMO_OK) {
        nmo_document_release(document);
        return nmo_lua_raise_last_error(state, status, "Failed to push document handle");
    }
    return 1;
}

static void nmo_lua_document_push_index_stats(lua_State *state,
                                             const nmo_index_stats_t *stats)
{
    lua_createtable(state, 0, 5);
    nmo_lua_set_integer_field(
        state, "total_objects", (lua_Integer)stats->total_objects);
    nmo_lua_set_integer_field(
        state, "class_index_entries", (lua_Integer)stats->class_index_entries);
    nmo_lua_set_integer_field(
        state, "name_index_entries", (lua_Integer)stats->name_index_entries);
    nmo_lua_set_integer_field(
        state, "guid_index_entries", (lua_Integer)stats->guid_index_entries);
    nmo_lua_set_integer_field(state, "memory_usage", (lua_Integer)stats->memory_usage);
}

static int nmo_lua_document_rebuild_indexes(lua_State *state)
{
    nmo_document_t *document = NULL;
    uint32_t flags = 0u;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }
    nmo_session_t *session = nmo_document_internal_session(document);

    status = nmo_lua_check_optional_flags_arg(state, 2, 0u, &flags);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid index rebuild flags");
    }

    status = nmo_session_rebuild_indexes(session, flags);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to rebuild document indexes");
    }

    return 0;
}

static int nmo_lua_document_object_index_stats(lua_State *state)
{
    nmo_document_t *document = NULL;
    nmo_index_stats_t stats = {0};
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }
    nmo_session_t *session = nmo_document_internal_session(document);

    status = nmo_session_get_object_index_stats(session, &stats);
    if (status == NMO_ERR_NOT_FOUND) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to get document index stats");
    }

    nmo_lua_document_push_index_stats(state, &stats);
    return 1;
}

static int nmo_lua_document_invalidate_object_query(lua_State *state)
{
    nmo_document_t *document = NULL;
    uint32_t flags = 0u;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }
    nmo_session_t *session = nmo_document_internal_session(document);

    status = nmo_lua_check_optional_flags_arg(state, 2, NMO_OBJECT_QUERY_INDEX_ALL, &flags);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid query index flags");
    }

    nmo_session_invalidate_object_query(session, flags);
    return 0;
}

static void nmo_lua_document_push_behavior_interface_diagnostics(
    lua_State *state,
    const nmo_behavior_interface_diagnostics_t *diag)
{
    lua_createtable(state, 0, 12);
    nmo_lua_set_boolean_field(state, "attempted", diag->attempted);
    nmo_lua_set_boolean_field(state, "available", diag->available);
    nmo_lua_set_integer_field(state, "status", (lua_Integer)diag->status);
    nmo_lua_set_integer_field(
        state, "attempted_count", (lua_Integer)diag->attempted_count);
    nmo_lua_set_integer_field(state, "parsed_count", (lua_Integer)diag->parsed_count);
    nmo_lua_set_integer_field(state, "failed_count", (lua_Integer)diag->failed_count);
    nmo_lua_set_integer_field(
        state, "skipped_no_arena_count", (lua_Integer)diag->skipped_no_arena_count);
    nmo_lua_set_integer_field(
        state, "allocation_failure_count",
        (lua_Integer)diag->allocation_failure_count);
    nmo_lua_set_integer_field(
        state, "first_error_object_id", (lua_Integer)diag->first_error_object_id);
    nmo_lua_set_integer_field(
        state, "first_error_file_id", (lua_Integer)diag->first_error_file_id);
    nmo_lua_set_integer_field(
        state,
        "first_error_chunk_version",
        (lua_Integer)diag->first_error_chunk_version);
    nmo_lua_set_integer_field(
        state,
        "first_error_data_version",
        (lua_Integer)diag->first_error_data_version);
    nmo_lua_set_integer_field(
        state,
        "first_error_reader_offset",
        (lua_Integer)diag->first_error_reader_offset);
    nmo_lua_set_integer_field(
        state, "first_error_chunk_dwords", (lua_Integer)diag->first_error_chunk_dwords);
}

static int nmo_lua_document_behavior_interface_diagnostics(lua_State *state)
{
    nmo_document_t *document = NULL;
    nmo_behavior_interface_diagnostics_t diag = {0};
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }
    nmo_session_t *session = nmo_document_internal_session(document);

    nmo_session_get_behavior_interface_diagnostics(session, &diag);
    nmo_lua_document_push_behavior_interface_diagnostics(state, &diag);
    return 1;
}

static int nmo_lua_open_document_module(lua_State *state)
{
    static const nmo_lua_function_entry_t functions[] = {
        { "create", nmo_lua_document_create },
        { "load_file", nmo_lua_document_load_file },
        { "save_file", nmo_lua_document_save_file },
        { "stats", nmo_lua_document_stats },
        { "compare", nmo_lua_document_compare },
        { "file_info", nmo_lua_document_file_info },
        { "is_partial_load", nmo_lua_document_is_partial_load },
        { "has_materialized_load_state", nmo_lua_document_has_materialized_load_state },
        { "runtime_load_stats", nmo_lua_document_runtime_load_stats },
        { "plugin_diagnostics", nmo_lua_document_plugin_diagnostics },
        { "included_files", nmo_lua_document_included_files },
        { "add_included_file", nmo_lua_document_add_included_file },
        { "replace_included_file", nmo_lua_document_replace_included_file },
        { "set_included_file_owners", nmo_lua_document_set_included_file_owners },
        { "remove_included_file", nmo_lua_document_remove_included_file },
        { "apply_edit_flags", nmo_lua_document_apply_edit_flags },
        { "rebuild_indexes", nmo_lua_document_rebuild_indexes },
        { "object_index_stats", nmo_lua_document_object_index_stats },
        { "invalidate_object_query", nmo_lua_document_invalidate_object_query },
        { "behavior_interface_diagnostics", nmo_lua_document_behavior_interface_diagnostics },
    };
    static const nmo_lua_integer_entry_t compare_flags[] = {
        { "default", (lua_Integer)NMO_COMPARE_DEFAULT },
        { "structure", (lua_Integer)NMO_COMPARE_STRUCTURE },
        { "names", (lua_Integer)NMO_COMPARE_NAMES },
        { "strict", (lua_Integer)NMO_COMPARE_STRICT },
    };
    static const nmo_lua_integer_entry_t index_build_flags[] = {
        { "class", (lua_Integer)NMO_INDEX_BUILD_CLASS },
        { "name", (lua_Integer)NMO_INDEX_BUILD_NAME },
        { "guid", (lua_Integer)NMO_INDEX_BUILD_GUID },
        { "all", (lua_Integer)NMO_INDEX_BUILD_ALL },
    };
    static const nmo_lua_integer_entry_t query_index_flags[] = {
        { "membership", (lua_Integer)NMO_OBJECT_QUERY_INDEX_MEMBERSHIP },
        { "names", (lua_Integer)NMO_OBJECT_QUERY_INDEX_NAMES },
        { "text", (lua_Integer)NMO_OBJECT_QUERY_INDEX_TEXT },
        { "type_guid", (lua_Integer)NMO_OBJECT_QUERY_INDEX_TYPE_GUID },
        { "all", (lua_Integer)NMO_OBJECT_QUERY_INDEX_ALL },
    };
    static const nmo_lua_integer_entry_t edit_flags[] = {
        { "object_state", (lua_Integer)NMO_DOCUMENT_EDIT_OBJECT_STATE },
        { "references", (lua_Integer)NMO_DOCUMENT_EDIT_REFERENCES },
        { "behavior_graph", (lua_Integer)NMO_DOCUMENT_EDIT_BEHAVIOR_GRAPH },
        { "names", (lua_Integer)NMO_DOCUMENT_EDIT_NAMES },
        { "resources", (lua_Integer)NMO_DOCUMENT_EDIT_RESOURCES },
    };
    const size_t function_count = sizeof(functions) / sizeof(functions[0]);

    lua_createtable(state, 0, (int)(function_count + 4u));
    nmo_lua_set_functions(state, functions, function_count);

    nmo_lua_push_integer_table(
        state, compare_flags, sizeof(compare_flags) / sizeof(compare_flags[0]));
    lua_setfield(state, -2, "compare_flags");
    nmo_lua_push_integer_table(
        state, edit_flags, sizeof(edit_flags) / sizeof(edit_flags[0]));
    lua_setfield(state, -2, "edit_flags");
    nmo_lua_push_integer_table(
        state, index_build_flags, sizeof(index_build_flags) / sizeof(index_build_flags[0]));
    lua_setfield(state, -2, "index_build_flags");
    nmo_lua_push_integer_table(
        state, query_index_flags, sizeof(query_index_flags) / sizeof(query_index_flags[0]));
    lua_setfield(state, -2, "query_index_flags");

    return 1;
}

nmo_status_t nmo_lua_register_document_bindings(nmo_lua_runtime_t *runtime)
{
    const nmo_lua_module_t module = {
        .name = "nmo.document",
        .open_fn = nmo_lua_open_document_module
    };

    return nmo_lua_runtime_register_module(runtime, &module);
}

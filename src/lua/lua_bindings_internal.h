#ifndef NMO_LUA_BINDINGS_INTERNAL_H
#define NMO_LUA_BINDINGS_INTERNAL_H

#include "format/nmo_object.h"
#include "format/nmo_interface_view.h"
#include "edit/nmo_edit_plan.h"
#include "edit/nmo_script_edit.h"
#include "core/nmo_arena.h"
#include "document/nmo_document.h"
#include "lua/nmo_lua_bindings.h"
#include "lua/nmo_lua_handles.h"
#include "lua/nmo_lua_module.h"
#include "object/nmo_object_query.h"
#include "object/nmo_object_repository.h"
#include "document/nmo_document_edit.h"
#include "object/nmo_context.h"
#include "../document/document_internal.h"
#include "lua_pushers_generated.h"

typedef struct nmo_lua_object_handle_data {
    nmo_document_t *document;
    nmo_object_id_t object_id;
    uint64_t generation;
} nmo_lua_object_handle_data_t;

typedef struct nmo_lua_script_edit_tx_handle_data {
    nmo_document_t *document;
    nmo_script_edit_tx_t *tx;
    nmo_edit_plan_t *plan;
    nmo_edit_report_t report;
    bool has_report;
    bool finished;
    bool executed;
    bool dry_run_report;
    uint32_t validation_flags;
} nmo_lua_script_edit_tx_handle_data_t;

extern const nmo_lua_handle_descriptor_t NMO_LUA_CONTEXT_HANDLE_DESCRIPTOR;
extern const nmo_lua_handle_descriptor_t NMO_LUA_DOCUMENT_HANDLE_DESCRIPTOR;
extern const nmo_lua_handle_descriptor_t NMO_LUA_OBJECT_HANDLE_DESCRIPTOR;
extern const nmo_lua_handle_descriptor_t NMO_LUA_RUNTIME_HANDLE_DESCRIPTOR;
extern const nmo_lua_handle_descriptor_t NMO_LUA_SCRIPT_EDIT_TX_HANDLE_DESCRIPTOR;
extern const nmo_lua_handle_descriptor_t NMO_LUA_EDIT_PLAN_HANDLE_DESCRIPTOR;

typedef struct nmo_lua_function_entry {
    const char *name;
    lua_CFunction fn;
} nmo_lua_function_entry_t;

typedef struct nmo_lua_integer_entry {
    const char *name;
    lua_Integer value;
} nmo_lua_integer_entry_t;

void nmo_lua_set_functions(lua_State *state,
                           const nmo_lua_function_entry_t *entries,
                           size_t count);
void nmo_lua_set_integers(lua_State *state,
                          const nmo_lua_integer_entry_t *entries,
                          size_t count);
void nmo_lua_push_integer_table(lua_State *state,
                                const nmo_lua_integer_entry_t *entries,
                                size_t count);
void nmo_lua_set_integer_field(lua_State *state,
                               const char *field_name,
                               lua_Integer value);
void nmo_lua_set_number_field(lua_State *state,
                              const char *field_name,
                              lua_Number value);
void nmo_lua_set_string_field(lua_State *state,
                              const char *field_name,
                              const char *value);
void nmo_lua_set_boolean_field(lua_State *state,
                               const char *field_name,
                               bool value);
void nmo_lua_set_optional_string_field(lua_State *state,
                                       const char *field_name,
                                       const char *value);

int nmo_lua_raise_last_error(lua_State *state,
                             nmo_status_t status,
                             const char *fallback_message);

nmo_status_t nmo_lua_push_context_handle(lua_State *state, nmo_context_t *context);
nmo_status_t nmo_lua_push_document_handle(lua_State *state, nmo_document_t *document);
nmo_status_t nmo_lua_push_object_handle(lua_State *state,
                                        nmo_document_t *document,
                                        nmo_lua_handle_scope_t *document_scope,
                                        nmo_object_id_t object_id);
nmo_status_t nmo_lua_push_script_edit_tx_handle(lua_State *state,
                                                nmo_document_t *document,
                                                nmo_edit_plan_t *plan,
                                                nmo_lua_handle_scope_t *document_scope);

nmo_status_t nmo_lua_check_context_handle(lua_State *state,
                                          int index,
                                          nmo_context_t **out_context,
                                          nmo_lua_handle_scope_t **out_scope);
nmo_status_t nmo_lua_check_document_handle(lua_State *state,
                                           int index,
                                           nmo_document_t **out_document,
                                           nmo_lua_handle_scope_t **out_scope);
nmo_status_t nmo_lua_check_object_handle(lua_State *state,
                                         int index,
                                         nmo_lua_object_handle_data_t **out_handle,
                                         nmo_object_t **out_object);
nmo_status_t nmo_lua_check_script_edit_tx_handle(lua_State *state,
                                                 int index,
                                                 nmo_lua_script_edit_tx_handle_data_t **out_handle);

/*
 * An object an edit plan step names: an object id, or
 * { operation = N, handle = "..." } for what step N (1-based) of the plan makes.
 * The handle name is the Lua string's, valid while it stays on the stack.
 */
typedef struct nmo_lua_edit_ref {
    nmo_object_id_t id;
    nmo_edit_handle_ref_t ref;
} nmo_lua_edit_ref_t;

nmo_lua_edit_ref_t nmo_lua_check_edit_ref(lua_State *state, int index);

/* The attributes table nmo.script.attributes() gives and plan.set_attributes()
   takes: kind ("behavior", "io", "input") and the fields of that kind. */
int nmo_lua_check_script_edit_attributes(lua_State *state, int index,
                                         nmo_script_edit_attributes_t *out);

/* The handle reference to pass a builder: NULL for a plain id. */
static inline const nmo_edit_handle_ref_t *nmo_lua_edit_ref_handle(const nmo_lua_edit_ref_t *ref)
{
    return ref->ref.has_ref ? &ref->ref : NULL;
}

nmo_status_t nmo_lua_collect_object_id_array(lua_State *state,
                                             int index,
                                             nmo_document_t *document,
                                             nmo_arena_t *arena,
                                             nmo_object_id_t **out_ids,
                                             size_t *out_count);

nmo_status_t nmo_lua_check_optional_flags_arg(lua_State *state,
                                              int index,
                                              uint32_t default_flags,
                                              uint32_t *out_flags);

nmo_status_t nmo_lua_parse_object_query(lua_State *state,
                                        int index,
                                        nmo_object_query_t *out_query,
                                        char **out_owned_name);
void nmo_lua_push_object_query_name_modes(lua_State *state);

void nmo_lua_push_edit_report(lua_State *state, const nmo_edit_report_t *report);
void nmo_lua_push_pending_edit_plan_report(lua_State *state,
                                           const nmo_edit_plan_t *plan);

nmo_status_t nmo_lua_check_edit_plan_handle(lua_State *state,
                                            int index,
                                            nmo_edit_plan_t **out_plan);

int nmo_lua_parse_manager_entry_options(lua_State *state,
                                        int index,
                                        nmo_manager_entry_options_t *out_options);
int nmo_lua_parse_parameter_write_options(lua_State *state,
                                          int index,
                                          nmo_parameter_write_options_t *out_options,
                                          bool *out_has_options);

int nmo_lua_plan_fold(lua_State *state);
int nmo_lua_plan_set_probe_selector_analysis(lua_State *state);

void nmo_lua_script_push_catalog(lua_State *state, nmo_context_t *ctx);
int nmo_lua_script_paths(lua_State *state);
int nmo_lua_script_objects_named(lua_State *state);
int nmo_lua_script_attribute_types(lua_State *state);
int nmo_lua_script_stored(lua_State *state);
int nmo_lua_script_attributes(lua_State *state);
int nmo_lua_script_layouts(lua_State *state);

#endif /* NMO_LUA_BINDINGS_INTERNAL_H */


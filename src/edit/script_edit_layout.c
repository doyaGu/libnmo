/**
 * @file script_edit_layout.c
 * @brief Editor layouts of copied behaviors: an original's of the file
 *        (copy_interface), or one carried from another file (set_interface).
 */

#include "script_edit_internal.h"
#include "../behavior/behavior_internal.h"
#include "core/nmo_arena.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_id_remap.h"
#include "format/nmo_interface_chunk.h"
#include "object/nmo_class_ids.h"

#include <stdlib.h>
#include <string.h>

/* Pair the objects of the subtree of `source_id` with those of its copy
 * `target_id` (made by copying it: the same nodes, IOs, parameters, links and
 * operations in the same order). */
static nmo_status_t script_edit_pair_copy(nmo_script_edit_tx_t *tx, nmo_object_id_t source_id,
                                          nmo_object_id_t target_id, nmo_id_remap_t *pairs)
{
    const nmo_type_registry_t *registry = nmo_workspace_internal_type_registry(tx->workspace);
    nmo_object_repository_t *repo = nmo_workspace_internal_repository(tx->workspace);
    const nmo_behavior_state_t *from = script_edit_find_behavior_state_in_repo(registry, repo,
                                                                               source_id, NULL);
    const nmo_behavior_state_t *to = script_edit_find_behavior_state_in_repo(registry, repo,
                                                                             target_id, NULL);
    if (from == NULL || to == NULL) {
        return NMO_OK;
    }
    NMO_RETURN_IF_ERROR(nmo_id_remap_add(pairs, source_id, target_id));
    const nmo_array_t *lists[][2] = {
        {&from->inputs, &to->inputs},
        {&from->outputs, &to->outputs},
        {&from->in_parameters, &to->in_parameters},
        {&from->out_parameters, &to->out_parameters},
        {&from->sub_behavior_links, &to->sub_behavior_links},
    };
    for (size_t l = 0; l < sizeof(lists) / sizeof(lists[0]); ++l) {
        size_t count = lists[l][0]->count < lists[l][1]->count ? lists[l][0]->count
                                                               : lists[l][1]->count;
        for (size_t i = 0; i < count; ++i) {
            NMO_RETURN_IF_ERROR(nmo_id_remap_add(pairs,
                                                 nmo_behavior_ref_array_get_id(lists[l][0], i),
                                                 nmo_behavior_ref_array_get_id(lists[l][1], i)));
        }
    }
    if (nmo_behavior_target_parameter_id(from) != 0u && nmo_behavior_target_parameter_id(to) != 0u) {
        NMO_RETURN_IF_ERROR(nmo_id_remap_add(pairs, nmo_behavior_target_parameter_id(from),
                                             nmo_behavior_target_parameter_id(to)));
    }
    size_t locals = from->local_parameters.count < to->local_parameters.count
        ? from->local_parameters.count
        : to->local_parameters.count;
    for (size_t i = 0; i < locals; ++i) {
        NMO_RETURN_IF_ERROR(nmo_id_remap_add(
            pairs, nmo_behavior_ref_array_get_id(&from->local_parameters, i),
            nmo_behavior_ref_array_get_id(&to->local_parameters, i)));
    }
    size_t ops = from->operations.count < to->operations.count ? from->operations.count
                                                               : to->operations.count;
    for (size_t i = 0; i < ops; ++i) {
        nmo_object_id_t a = nmo_behavior_ref_array_get_id(&from->operations, i);
        nmo_object_id_t b = nmo_behavior_ref_array_get_id(&to->operations, i);
        NMO_RETURN_IF_ERROR(nmo_id_remap_add(pairs, a, b));
        const nmo_parameteroperation_state_t *op_a =
            script_edit_find_operation_state_in_repo(registry, repo, a, NULL);
        const nmo_parameteroperation_state_t *op_b =
            script_edit_find_operation_state_in_repo(registry, repo, b, NULL);
        if (op_a != NULL && op_b != NULL) {
            NMO_RETURN_IF_ERROR(nmo_id_remap_add(pairs, nmo_parameteroperation_in1_id(op_a),
                                                 nmo_parameteroperation_in1_id(op_b)));
            NMO_RETURN_IF_ERROR(nmo_id_remap_add(pairs, nmo_parameteroperation_in2_id(op_a),
                                                 nmo_parameteroperation_in2_id(op_b)));
            NMO_RETURN_IF_ERROR(nmo_id_remap_add(pairs, nmo_parameteroperation_out_id(op_a),
                                                 nmo_parameteroperation_out_id(op_b)));
        }
    }
    size_t subs = from->sub_behaviors.count < to->sub_behaviors.count ? from->sub_behaviors.count
                                                                      : to->sub_behaviors.count;
    for (size_t i = 0; i < subs; ++i) {
        NMO_RETURN_IF_ERROR(script_edit_pair_copy(
            tx, nmo_behavior_ref_array_get_id(&from->sub_behaviors, i),
            nmo_behavior_ref_array_get_id(&to->sub_behaviors, i), pairs));
    }
    return NMO_OK;
}

/* An id of a layout: the one `user` (a remap) maps it to, or itself */
static nmo_object_id_t script_edit_layout_map_id(nmo_object_id_t id, void *user)
{
    nmo_object_id_t mapped = 0u;
    if (id != 0u && id != NMO_OBJECT_ID_INVALID &&
        nmo_id_remap_lookup_id((const nmo_id_remap_t *)user, id, &mapped) == NMO_OK &&
        mapped != 0u) {
        return mapped;
    }
    return id;
}

/* An id of a layout carried from another file: the copy `user` (a remap)
   pairs it with, or NMO_OBJECT_ID_INVALID, which the save drops as it drops
   an entry naming a removed object (an id of the other file must never name
   an object of this one) */
static nmo_object_id_t script_edit_layout_map_or_drop(nmo_object_id_t id, void *user)
{
    nmo_object_id_t mapped = 0u;
    if (id == 0u || id == NMO_OBJECT_ID_INVALID) {
        return id;
    }
    if (nmo_id_remap_lookup_id((const nmo_id_remap_t *)user, id, &mapped) == NMO_OK &&
        mapped != 0u) {
        return mapped;
    }
    return NMO_OBJECT_ID_INVALID;
}

/* Give behavior `to` its layout: parsed `data`, or `chunk` (its ids in its id
   table), both naming runtime ids; with neither, only the mark that it has
   one. Every copied layout is written here. */
static nmo_status_t script_edit_put_layout(nmo_script_edit_tx_t *tx, nmo_behavior_state_t *to,
                                           nmo_chunk_t *chunk, nmo_interface_data_t *data)
{
    NMO_RETURN_IF_ERROR(nmo_workspace_edit_snapshot_behavior_state(tx->edit, to));
    to->has_interface = true;
    to->interface_chunk = data != NULL ? NULL : chunk;
    to->interface_data = data;
    to->interface_ids_are_runtime = data != NULL || chunk != NULL;
    return NMO_OK;
}

/* A layout without an id table (as a file saves one): its parsed form,
   copied, its ids mapped by `map` */
static nmo_status_t script_edit_put_layout_data(nmo_script_edit_tx_t *tx, nmo_behavior_state_t *to,
                                                const nmo_interface_data_t *data,
                                                nmo_object_id_t (*map)(nmo_object_id_t, void *),
                                                const nmo_id_remap_t *remap)
{
    nmo_interface_data_t *layout = NULL;
    NMO_RETURN_IF_ERROR(nmo_interface_data_copy(
        nmo_workspace_internal_document_arena(tx->workspace), &layout, data));
    nmo_interface_data_map_ids(layout, map, (void *)remap);
    return script_edit_put_layout(tx, to, NULL, layout);
}

/* A layout with an id table (Virtools Dev's), copied, its ids mapped by
   `remap`: an id it does not hold kept, or with `drop_unmapped` made
   NMO_OBJECT_ID_INVALID (dropped when saved). A NULL chunk: only the mark. */
static nmo_status_t script_edit_put_layout_chunk(nmo_script_edit_tx_t *tx, nmo_behavior_state_t *to,
                                                 const nmo_chunk_t *chunk,
                                                 const nmo_id_remap_t *remap, bool drop_unmapped)
{
    nmo_chunk_t *layout = NULL;
    if (chunk != NULL) {
        layout = nmo_chunk_clone(chunk, nmo_workspace_internal_document_arena(tx->workspace));
        if (layout == NULL) {
            return NMO_ERR_NOMEM;
        }
        NMO_RETURN_IF_ERROR(drop_unmapped
                                ? nmo_chunk_remap_object_ids_or(layout, remap,
                                                                NMO_OBJECT_ID_INVALID, NULL)
                                : nmo_chunk_remap_object_ids(layout, remap));
        nmo_chunk_set_file_context(layout, NULL);
    }
    return script_edit_put_layout(tx, to, layout, NULL);
}

/* Whether a layout is kept parsed only: it has no id table (as a file libnmo
   saved has it), so its ids are in its parsed form */
static bool script_edit_layout_is_parsed(const nmo_behavior_state_t *from)
{
    return from->interface_data != NULL &&
           (from->interface_chunk == NULL || from->interface_chunk->ids.count == 0u);
}

/* Give each behavior of the copy the editor layout of its original:
   `authored` maps the file's authored ids, `pairs` the original's runtime
   ids, to the ids the copy's layout names */
static nmo_status_t script_edit_copy_layouts(nmo_script_edit_tx_t *tx, nmo_object_id_t source_id,
                                             nmo_object_id_t target_id,
                                             const nmo_id_remap_t *authored,
                                             const nmo_id_remap_t *pairs)
{
    const nmo_type_registry_t *registry = nmo_workspace_internal_type_registry(tx->workspace);
    nmo_object_repository_t *repo = nmo_workspace_internal_repository(tx->workspace);
    const nmo_behavior_state_t *from = script_edit_find_behavior_state_in_repo(registry, repo,
                                                                               source_id, NULL);
    nmo_behavior_state_t *to = script_edit_find_behavior_state_in_repo(registry, repo, target_id,
                                                                       NULL);
    if (from == NULL || to == NULL) {
        return NMO_OK;
    }
    if (script_edit_layout_is_parsed(from)) {
        NMO_RETURN_IF_ERROR(script_edit_put_layout_data(
            tx, to, from->interface_data, script_edit_layout_map_id,
            from->interface_ids_are_runtime ? pairs : authored));
    } else if (from->has_interface || from->interface_chunk != NULL) {
        /* its ids are the authored ones; made runtime ids, the original's
           objects' the copy's (the save writes file indices) */
        NMO_RETURN_IF_ERROR(
            script_edit_put_layout_chunk(tx, to, from->interface_chunk, authored, false));
    }
    size_t subs = from->sub_behaviors.count < to->sub_behaviors.count ? from->sub_behaviors.count
                                                                      : to->sub_behaviors.count;
    for (size_t i = 0; i < subs; ++i) {
        NMO_RETURN_IF_ERROR(script_edit_copy_layouts(
            tx, nmo_behavior_ref_array_get_id(&from->sub_behaviors, i),
            nmo_behavior_ref_array_get_id(&to->sub_behaviors, i), authored, pairs));
    }
    return NMO_OK;
}

NMO_API nmo_status_t nmo_script_edit_copy_interface(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t target_id,
    nmo_object_id_t source_id)
{
    return nmo_script_edit_copy_interface_ex(tx, target_id, source_id, NULL, 0u);
}

NMO_API nmo_status_t nmo_script_edit_copy_interface_ex(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t target_id,
    nmo_object_id_t source_id,
    const nmo_object_id_t *others,
    size_t other_count)
{
    if (!tx || !tx->edit || target_id == 0u || source_id == 0u ||
        (other_count > 0u && others == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_arena_t *arena = nmo_workspace_internal_document_arena(tx->workspace);
    nmo_id_remap_t *pairs = nmo_id_remap_create(arena);
    nmo_id_remap_t *authored = nmo_id_remap_create(arena);
    if (pairs == NULL || authored == NULL) {
        return NMO_ERR_NOMEM;
    }
    /* the other subtrees first: this one's pairs win where they overlap */
    for (size_t i = 0u; i < other_count; ++i) {
        NMO_RETURN_IF_ERROR(script_edit_pair_copy(tx, others[2u * i + 1u], others[2u * i],
                                                  pairs));
    }
    NMO_RETURN_IF_ERROR(script_edit_pair_copy(tx, source_id, target_id, pairs));
    /* every authored id of the file -> the runtime id the copy's layout names */
    nmo_object_repository_t *repo = nmo_workspace_internal_repository(tx->workspace);
    size_t count = nmo_object_repository_get_count(repo);
    for (size_t i = 0; i < count; ++i) {
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        if (object == NULL || object->file_id == 0u) {
            continue;
        }
        nmo_object_id_t runtime_id = object->id;
        nmo_object_id_t copy_id = 0u;
        if (nmo_id_remap_lookup_id(pairs, runtime_id, &copy_id) == NMO_OK && copy_id != 0u) {
            runtime_id = copy_id;
        }
        NMO_RETURN_IF_ERROR(nmo_id_remap_add(authored, object->file_id, runtime_id));
    }
    NMO_RETURN_IF_ERROR(script_edit_copy_layouts(tx, source_id, target_id, authored, pairs));
    nmo_script_edit_mark(tx, NMO_WORKSPACE_EDIT_OBJECT_STATE | NMO_WORKSPACE_EDIT_REFERENCES);
    return script_edit_note_changed_id(tx, target_id);
}

/* ---------------------------------------------------------------------------
 * Layouts carried from another file
 * ------------------------------------------------------------------------- */

typedef struct script_edit_id_list {
    nmo_object_id_t *ids;
    size_t count;
    size_t capacity;
} script_edit_id_list_t;

static nmo_status_t script_edit_id_list_push(script_edit_id_list_t *list, nmo_object_id_t id)
{
    if (id == 0u) {
        return NMO_OK;
    }
    if (list->count == list->capacity) {
        size_t capacity = list->capacity * 2u + 64u;
        nmo_object_id_t *ids = (nmo_object_id_t *)realloc(list->ids, capacity * sizeof(*ids));
        if (ids == NULL) {
            return NMO_ERR_NOMEM;
        }
        list->ids = ids;
        list->capacity = capacity;
    }
    list->ids[list->count++] = id;
    return NMO_OK;
}

static nmo_status_t script_edit_id_list_push_refs(script_edit_id_list_t *list,
                                                  const nmo_array_t *refs)
{
    for (size_t i = 0; i < refs->count; ++i) {
        NMO_RETURN_IF_ERROR(script_edit_id_list_push(list, nmo_behavior_ref_array_get_id(refs, i)));
    }
    return NMO_OK;
}

/* The objects of the subtree of `behavior_id`, in the order
   script_edit_pair_copy() pairs an original's with its copy's (none left
   out): the same list of an original and of its copy pair them in turn. */
static nmo_status_t script_edit_subtree_ids(const nmo_type_registry_t *registry,
                                            nmo_object_repository_t *repo,
                                            nmo_object_id_t behavior_id,
                                            script_edit_id_list_t *list)
{
    const nmo_behavior_state_t *behavior =
        script_edit_find_behavior_state_in_repo(registry, repo, behavior_id, NULL);
    if (behavior == NULL) {
        return NMO_OK;
    }
    NMO_RETURN_IF_ERROR(script_edit_id_list_push(list, behavior_id));
    const nmo_array_t *lists[] = {&behavior->inputs, &behavior->outputs, &behavior->in_parameters,
                                  &behavior->out_parameters, &behavior->sub_behavior_links};
    for (size_t l = 0; l < sizeof(lists) / sizeof(lists[0]); ++l) {
        NMO_RETURN_IF_ERROR(script_edit_id_list_push_refs(list, lists[l]));
    }
    NMO_RETURN_IF_ERROR(script_edit_id_list_push(list, nmo_behavior_target_parameter_id(behavior)));
    NMO_RETURN_IF_ERROR(script_edit_id_list_push_refs(list, &behavior->local_parameters));
    for (size_t i = 0; i < behavior->operations.count; ++i) {
        nmo_object_id_t op_id = nmo_behavior_ref_array_get_id(&behavior->operations, i);
        NMO_RETURN_IF_ERROR(script_edit_id_list_push(list, op_id));
        const nmo_parameteroperation_state_t *op =
            script_edit_find_operation_state_in_repo(registry, repo, op_id, NULL);
        if (op != NULL) {
            NMO_RETURN_IF_ERROR(script_edit_id_list_push(list, nmo_parameteroperation_in1_id(op)));
            NMO_RETURN_IF_ERROR(script_edit_id_list_push(list, nmo_parameteroperation_in2_id(op)));
            NMO_RETURN_IF_ERROR(script_edit_id_list_push(list, nmo_parameteroperation_out_id(op)));
        }
    }
    for (size_t i = 0; i < behavior->sub_behaviors.count; ++i) {
        NMO_RETURN_IF_ERROR(script_edit_subtree_ids(
            registry, repo, nmo_behavior_ref_array_get_id(&behavior->sub_behaviors, i), list));
    }
    return NMO_OK;
}

/* The layouts a set_interface step carries, one record a behavior of the
   subtree (the root, then each sub-behavior's subtree in turn): a u32 form,
   a u32 size, that many bytes (a serialized chunk), padded to 4 bytes. */
enum {
    SCRIPT_EDIT_LAYOUT_NONE = 0,   /* no layout */
    SCRIPT_EDIT_LAYOUT_CHUNK = 1,  /* a chunk naming its ids in its id table (empty: only the mark) */
    SCRIPT_EDIT_LAYOUT_PARSED = 2, /* the parsed form, written as a chunk, its ids in its data */
};

typedef struct script_edit_byte_list {
    uint8_t *data;
    size_t size;
    size_t capacity;
} script_edit_byte_list_t;

static nmo_status_t script_edit_bytes_append(script_edit_byte_list_t *list, const void *data,
                                             size_t size)
{
    size_t padded = (size + 3u) & ~(size_t)3u;
    if (list->size + padded > list->capacity) {
        size_t capacity = (list->size + padded) * 2u + 256u;
        uint8_t *grown = (uint8_t *)realloc(list->data, capacity);
        if (grown == NULL) {
            return NMO_ERR_NOMEM;
        }
        list->data = grown;
        list->capacity = capacity;
    }
    if (size > 0u) {
        memcpy(list->data + list->size, data, size);
    }
    memset(list->data + list->size + size, 0, padded - size);
    list->size += padded;
    return NMO_OK;
}

static nmo_status_t script_edit_bytes_append_u32(script_edit_byte_list_t *list, uint32_t value)
{
    const uint8_t bytes[4] = {(uint8_t)value, (uint8_t)(value >> 8), (uint8_t)(value >> 16),
                              (uint8_t)(value >> 24)};
    return script_edit_bytes_append(list, bytes, sizeof(bytes));
}

static nmo_status_t script_edit_bytes_append_record(script_edit_byte_list_t *list, uint32_t form,
                                                    const void *data, size_t size)
{
    if (size > UINT32_MAX) {
        return NMO_ERR_OUT_OF_BOUNDS;
    }
    NMO_RETURN_IF_ERROR(script_edit_bytes_append_u32(list, form));
    NMO_RETURN_IF_ERROR(script_edit_bytes_append_u32(list, (uint32_t)size));
    return script_edit_bytes_append(list, data, size);
}

/* The record of the layout of `behavior_id` and those of its sub-behaviors,
   their ids runtime ids (`authored` maps the file's to them) */
static nmo_status_t script_edit_export_layout(const nmo_type_registry_t *registry,
                                              nmo_object_repository_t *repo, nmo_arena_t *arena,
                                              const nmo_id_remap_t *authored,
                                              nmo_object_id_t behavior_id,
                                              script_edit_byte_list_t *out)
{
    const nmo_behavior_state_t *from =
        script_edit_find_behavior_state_in_repo(registry, repo, behavior_id, NULL);
    if (from == NULL) {
        return NMO_OK;
    }
    void *bytes = NULL;
    size_t size = 0u;
    if (script_edit_layout_is_parsed(from)) {
        nmo_interface_data_t *layout = NULL;
        NMO_RETURN_IF_ERROR(nmo_interface_data_copy(arena, &layout, from->interface_data));
        if (!from->interface_ids_are_runtime) {
            nmo_interface_data_map_ids(layout, script_edit_layout_map_id, (void *)authored);
        }
        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        if (chunk == NULL) {
            return NMO_ERR_NOMEM;
        }
        NMO_RETURN_IF_ERROR(nmo_interface_chunk_write(chunk, layout, NULL));
        NMO_RETURN_IF_ERROR(nmo_chunk_serialize_version1(chunk, &bytes, &size, arena));
        NMO_RETURN_IF_ERROR(
            script_edit_bytes_append_record(out, SCRIPT_EDIT_LAYOUT_PARSED, bytes, size));
    } else if (from->has_interface || from->interface_chunk != NULL) {
        if (from->interface_chunk != NULL) {
            nmo_chunk_t *chunk = nmo_chunk_clone(from->interface_chunk, arena);
            if (chunk == NULL) {
                return NMO_ERR_NOMEM;
            }
            if (!from->interface_ids_are_runtime) {
                NMO_RETURN_IF_ERROR(nmo_chunk_remap_object_ids(chunk, authored));
            }
            /* its ids runtime ids now, in its id table: a chunk of a file
               (as libnmo saves one) would serialize without that table */
            nmo_chunk_set_file_context(chunk, NULL);
            chunk->chunk_options &= ~NMO_CHUNK_OPTION_FILE;
            NMO_RETURN_IF_ERROR(nmo_chunk_serialize_version1(chunk, &bytes, &size, arena));
        }
        NMO_RETURN_IF_ERROR(
            script_edit_bytes_append_record(out, SCRIPT_EDIT_LAYOUT_CHUNK, bytes, size));
    } else {
        NMO_RETURN_IF_ERROR(script_edit_bytes_append_record(out, SCRIPT_EDIT_LAYOUT_NONE, NULL, 0u));
    }
    for (size_t i = 0; i < from->sub_behaviors.count; ++i) {
        NMO_RETURN_IF_ERROR(script_edit_export_layout(
            registry, repo, arena, authored,
            nmo_behavior_ref_array_get_id(&from->sub_behaviors, i), out));
    }
    return NMO_OK;
}

NMO_API nmo_status_t nmo_script_edit_export_layouts(nmo_workspace_t *workspace,
                                                    nmo_object_id_t behavior_id,
                                                    uint8_t **out_layouts, size_t *out_size,
                                                    nmo_object_id_t **out_labels,
                                                    size_t *out_label_count)
{
    if (workspace == NULL || behavior_id == 0u || out_layouts == NULL || out_size == NULL ||
        out_labels == NULL || out_label_count == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_layouts = NULL;
    *out_size = 0u;
    *out_labels = NULL;
    *out_label_count = 0u;
    const nmo_type_registry_t *registry = nmo_workspace_internal_type_registry(workspace);
    nmo_object_repository_t *repo = nmo_workspace_internal_repository(workspace);
    if (registry == NULL || repo == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    if (script_edit_find_behavior_state_in_repo(registry, repo, behavior_id, NULL) == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "the layouts of a behavior are exported, and #%u is none", behavior_id);
    }
    /* the layouts parsed, as the file's are once it is browsed: one without
       an id table (as libnmo saves one) is carried in its parsed form */
    NMO_RETURN_IF_ERROR(nmo_workspace_internal_ensure_behavior_acceleration(workspace));
    nmo_arena_t *arena = nmo_arena_create(NULL, 64u * 1024u);
    if (arena == NULL) {
        return NMO_ERR_NOMEM;
    }
    nmo_status_t status = NMO_OK;
    nmo_id_remap_t *authored = nmo_id_remap_create(arena);
    if (authored == NULL) {
        status = NMO_ERR_NOMEM;
    }
    /* every authored id of the file -> its runtime id */
    size_t count = nmo_object_repository_get_count(repo);
    for (size_t i = 0; status == NMO_OK && i < count; ++i) {
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        if (object != NULL && object->file_id != 0u) {
            status = nmo_id_remap_add(authored, object->file_id, object->id);
        }
    }
    script_edit_byte_list_t layouts = {0};
    script_edit_id_list_t labels = {0};
    if (status == NMO_OK) {
        status = script_edit_export_layout(registry, repo, arena, authored, behavior_id, &layouts);
    }
    if (status == NMO_OK) {
        status = script_edit_subtree_ids(registry, repo, behavior_id, &labels);
    }
    nmo_arena_destroy(arena);
    if (status != NMO_OK) {
        free(layouts.data);
        free(labels.ids);
        return status;
    }
    *out_layouts = layouts.data;
    *out_size = layouts.size;
    *out_labels = labels.ids;
    *out_label_count = labels.count;
    return NMO_OK;
}

typedef struct script_edit_layout_reader {
    const uint8_t *data;
    size_t size;
    size_t offset;
} script_edit_layout_reader_t;

static bool script_edit_layout_read_u32(script_edit_layout_reader_t *reader, uint32_t *out)
{
    if (reader->size - reader->offset < 4u) {
        return false;
    }
    const uint8_t *p = reader->data + reader->offset;
    *out = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    reader->offset += 4u;
    return true;
}

/* The objects a carried layout names, through the pairs: is it a building
   block, a script, a behavior at all (the parser asks, as it asks a loaded
   file) */
typedef struct script_edit_layout_lookup {
    const nmo_type_registry_t *registry;
    nmo_object_repository_t *repo;
    const nmo_id_remap_t *pairs;
} script_edit_layout_lookup_t;

static const nmo_behavior_state_t *script_edit_layout_lookup_behavior(nmo_object_id_t label,
                                                                     void *user)
{
    const script_edit_layout_lookup_t *lookup = (const script_edit_layout_lookup_t *)user;
    nmo_object_id_t id = 0u;
    if (label == 0u || nmo_id_remap_lookup_id(lookup->pairs, label, &id) != NMO_OK || id == 0u) {
        return NULL;
    }
    return script_edit_find_behavior_state_in_repo(lookup->registry, lookup->repo, id, NULL);
}

static bool script_edit_layout_is_building_block(nmo_object_id_t id, void *user)
{
    const nmo_behavior_state_t *behavior = script_edit_layout_lookup_behavior(id, user);
    return behavior != NULL && (behavior->flags & CKBEHAVIOR_BUILDINGBLOCK) != 0u;
}

static bool script_edit_layout_is_script(nmo_object_id_t id, void *user)
{
    const nmo_behavior_state_t *behavior = script_edit_layout_lookup_behavior(id, user);
    return behavior == NULL || (behavior->flags & CKBEHAVIOR_SCRIPT) != 0u;
}

static bool script_edit_layout_is_known(nmo_object_id_t id, void *user)
{
    return script_edit_layout_lookup_behavior(id, user) != NULL;
}

/* Give `behavior_id` and each behavior in it the next record of `reader` */
static nmo_status_t script_edit_apply_layout(nmo_script_edit_tx_t *tx,
                                             nmo_object_id_t behavior_id,
                                             script_edit_layout_reader_t *reader,
                                             const nmo_id_remap_t *pairs)
{
    const nmo_type_registry_t *registry = nmo_workspace_internal_type_registry(tx->workspace);
    nmo_object_repository_t *repo = nmo_workspace_internal_repository(tx->workspace);
    nmo_arena_t *arena = nmo_workspace_internal_document_arena(tx->workspace);
    nmo_behavior_state_t *to =
        script_edit_find_behavior_state_in_repo(registry, repo, behavior_id, NULL);
    if (to == NULL) {
        return NMO_OK;
    }
    uint32_t form = 0u, size = 0u;
    if (!script_edit_layout_read_u32(reader, &form) || !script_edit_layout_read_u32(reader, &size) ||
        reader->size - reader->offset < size) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "the layouts end before the copy's behaviors do");
    }
    const uint8_t *bytes = reader->data + reader->offset;
    reader->offset += ((size_t)size + 3u) & ~(size_t)3u;
    if (reader->offset > reader->size) {
        reader->offset = reader->size;
    }
    if (form == SCRIPT_EDIT_LAYOUT_CHUNK || form == SCRIPT_EDIT_LAYOUT_PARSED) {
        nmo_chunk_t *chunk = NULL;
        if (size > 0u) {
            NMO_RETURN_IF_ERROR(nmo_chunk_deserialize(bytes, size, arena, &chunk));
        }
        if (form == SCRIPT_EDIT_LAYOUT_CHUNK) {
            NMO_RETURN_IF_ERROR(script_edit_put_layout_chunk(tx, to, chunk, pairs, true));
        } else if (chunk != NULL) {
            script_edit_layout_lookup_t lookup = {registry, repo, pairs};
            nmo_interface_parse_ctx_t ctx;
            memset(&ctx, 0, sizeof(ctx));
            ctx.is_building_block = script_edit_layout_is_building_block;
            ctx.is_script = script_edit_layout_is_script;
            ctx.is_known = script_edit_layout_is_known;
            ctx.user_data = &lookup;
            nmo_interface_data_t data;
            memset(&data, 0, sizeof(data));
            NMO_RETURN_IF_ERROR(nmo_interface_chunk_parse(chunk, arena, &ctx, &data));
            NMO_RETURN_IF_ERROR(script_edit_put_layout_data(
                tx, to, &data, script_edit_layout_map_or_drop, pairs));
        }
    } else if (form != SCRIPT_EDIT_LAYOUT_NONE) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "a layout record of unknown form %u", form);
    }
    for (size_t i = 0; i < to->sub_behaviors.count; ++i) {
        NMO_RETURN_IF_ERROR(script_edit_apply_layout(
            tx, nmo_behavior_ref_array_get_id(&to->sub_behaviors, i), reader, pairs));
    }
    return NMO_OK;
}

/* Pair `labels` with the objects of the subtree of `behavior_id` in turn;
   fails when they are not as many (the subtree is not shaped as the one the
   labels list) */
static nmo_status_t script_edit_pair_labels(nmo_script_edit_tx_t *tx, nmo_object_id_t behavior_id,
                                            const nmo_object_id_t *labels, size_t label_count,
                                            nmo_id_remap_t *pairs)
{
    script_edit_id_list_t ids = {0};
    nmo_status_t status = script_edit_subtree_ids(
        nmo_workspace_internal_type_registry(tx->workspace),
        nmo_workspace_internal_repository(tx->workspace), behavior_id, &ids);
    if (status == NMO_OK && ids.count != label_count) {
        free(ids.ids);
        NMO_RETURN_ERROR(NMO_ERR_VALIDATION_FAILED, NMO_SEVERITY_ERROR,
                         "#%u is not shaped as the original its layouts are of: %zu objects, "
                         "the original %zu",
                         behavior_id, ids.count, label_count);
    }
    for (size_t i = 0; status == NMO_OK && i < ids.count; ++i) {
        status = nmo_id_remap_add(pairs, labels[i], ids.ids[i]);
    }
    free(ids.ids);
    return status;
}

NMO_API nmo_status_t nmo_script_edit_set_interface(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t target_id,
    const uint8_t *layouts,
    size_t layout_size,
    const nmo_object_id_t *labels,
    size_t label_count,
    const nmo_script_edit_layout_copy_t *others,
    size_t other_count)
{
    if (tx == NULL || tx->edit == NULL || target_id == 0u || (layout_size > 0u && layouts == NULL) ||
        (label_count > 0u && labels == NULL) || (other_count > 0u && others == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_id_remap_t *pairs = nmo_id_remap_create(nmo_workspace_internal_document_arena(tx->workspace));
    if (pairs == NULL) {
        return NMO_ERR_NOMEM;
    }
    /* the other copies first: this one's pairs win where they overlap */
    for (size_t i = 0u; i < other_count; ++i) {
        NMO_RETURN_IF_ERROR(script_edit_pair_labels(tx, others[i].target_id, others[i].labels,
                                                    others[i].label_count, pairs));
    }
    NMO_RETURN_IF_ERROR(script_edit_pair_labels(tx, target_id, labels, label_count, pairs));
    script_edit_layout_reader_t reader = {layouts, layout_size, 0u};
    NMO_RETURN_IF_ERROR(script_edit_apply_layout(tx, target_id, &reader, pairs));
    if (reader.offset != reader.size) {
        NMO_RETURN_ERROR(NMO_ERR_VALIDATION_FAILED, NMO_SEVERITY_ERROR,
                         "#%u has fewer behaviors than the original its layouts are of",
                         target_id);
    }
    nmo_script_edit_mark(tx, NMO_WORKSPACE_EDIT_OBJECT_STATE | NMO_WORKSPACE_EDIT_REFERENCES);
    return script_edit_note_changed_id(tx, target_id);
}

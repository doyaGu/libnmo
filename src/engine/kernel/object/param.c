/**
 * @file param.c
 * @brief Parameter values: real sources, operations, and output propagation.
 */

#include "../../engine_internal.h"
#include "type/nmo_type_query.h"
#include "../../services/operations/operations.h"
#include "../../../type/builtin_operation_table.h"

#include "type/nmo_object_guids.h"
#include "type/nmo_operations.h"
#include "type/nmo_type_guids.h"

#include <stdlib.h>
#include <string.h>

eng_param_t *eng_param_real_source(nmo_engine_t *engine, eng_param_t *param)
{
    /* Shared inputs pass to the input they share; a direct source holds the value */
    for (size_t steps = 0; param != NULL && param->kind == ENG_PARAM_INPUT; steps++) {
        if (param->source < 0 || steps > engine->params.count) {
            return NULL;
        }
        param = &engine->params.data[param->source];
    }
    if (param != NULL && param->array_value && eng_destroyed(engine, param->id)) return NULL;
    return param;
}

void eng_param_update(nmo_engine_t *engine, eng_param_t *param)
{
    if (param != NULL && param->operation >= 0) {
        eng_operation_run(engine, &engine->operations.data[param->operation]);
    }
}

bool eng_demand_word(nmo_engine_t *engine, eng_param_t *pin, eng_scalar_word_t *sample)
{
    eng_param_t *source = eng_param_real_source(engine, pin);
    eng_param_update(engine, source);
    if (engine->failed) return false;
    sample->bits = 0;
    if (source && eng_param_value(engine, source)->data)
        memcpy(sample, eng_param_value(engine, source)->data, eng_param_value(engine, source)->size < sizeof(*sample) ? eng_param_value(engine, source)->size : sizeof(*sample));
    return true;
}

static void remap_object_value(nmo_engine_t *engine, eng_param_t *param,
                               nmo_object_id_t from, nmo_object_id_t to, nmo_class_id_t class_id)
{
    if (param->type_desc == NULL || param->type_desc->object_class_id == 0 ||
        !eng_is_child_class(engine, param->type_desc->object_class_id, class_id)) return;
    eng_param_update(engine, param);
    if (eng_param_value(engine, param)->size != sizeof(from) || eng_param_value(engine, param)->data == NULL) return;
    nmo_object_id_t value;
    memcpy(&value, eng_param_value(engine, param)->data, sizeof(value));
    if (value == from) eng_param_write(engine, param, &to, sizeof(to));
}

void eng_remap_object_outputs(nmo_engine_t *engine, nmo_object_id_t from, nmo_object_id_t to,
                               nmo_class_id_t class_id)
{
    if (from == 0 || to == 0 || from == to) return;
    for (size_t i = 0; i < engine->params.count; i++) {
        eng_param_t *param = &engine->params.data[i];
        if (param->kind == ENG_PARAM_OUTPUT && !eng_destroyed(engine, param->id)) {
            remap_object_value(engine, param, from, to, class_id);
        }
    }
    /* The engine stores a CKBeObject attribute's parameter alongside the attribute. */
    for (size_t i = 0; i < engine->attributes.values.count; i++) {
        eng_attribute_t *attribute = &engine->attributes.values.data[i];
        if (attribute->has_value && attribute->parameter == 0 &&
            !eng_destroyed(engine, attribute->object)) {
            remap_object_value(engine, &attribute->value, from, to, class_id);
        }
    }
}

eng_param_t *eng_live_value_parameter(const nmo_engine_t *engine, nmo_object_id_t id)
{
    if (id == 0 || eng_destroyed(engine, id)) return NULL;
    int32_t index = eng_map_get(&engine->param_map, id);
    if (index < 0 || engine->params.data[index].kind == ENG_PARAM_INPUT) return NULL;
    return &engine->params.data[index];
}

/* CKParameter::CheckPostDeletion updates the buffer directly. An output's
 * destinations are checked independently, without a DataChanged write. */
static void clear_dead_object_values(nmo_engine_t *engine, const nmo_type_descriptor_t *type,
                                   uint8_t *data, size_t size)
{
    if (type == NULL || data == NULL) return;
    size_t count = 0;
    if (nmo_guid_equals(type->guid, CKPGUID_OBJECTARRAY)) {
        count = size / sizeof(nmo_object_id_t);
    } else if (type->object_class_id != 0 && size == sizeof(nmo_object_id_t)) {
        count = 1;
    }
    for (size_t i = 0; i < count; i++) {
        uint8_t *bytes = data + i * sizeof(nmo_object_id_t);
        nmo_object_id_t id;
        memcpy(&id, bytes, sizeof(id));
        if (id != 0 && !nmo_world_has(engine->world, id)) memset(bytes, 0, sizeof(id));
    }
}

static nmo_engine_param_delete_hooks_t *parameter_delete_hooks(const nmo_engine_t *engine, nmo_guid_t type)
{
    for (size_t i = 0; i < engine->param_delete_hooks.count; i++) {
        nmo_engine_param_delete_hooks_t *hooks = &engine->param_delete_hooks.data[i];
        if (nmo_guid_equals(hooks->type, type)) return hooks;
    }
    return NULL;
}

/* CK2 leaves the existing bytes in place when it unregisters the type.
 * Invalidate the live type and drop its old function pointers before unload. */
void eng_retire_parameter_type(const nmo_type_descriptor_t *type, void *user_data)
{
    nmo_engine_t *engine = user_data;
    for (size_t i = 0; i < engine->params.count; i++) {
        eng_param_t *param = &engine->params.data[i];
        if (param->type_desc == type) {
            param->type_desc = NULL;
            param->type = NMO_GUID_NULL;
        }
    }
    for (size_t i = 0; i < engine->attributes.values.count; i++) {
        eng_attribute_t *attr = &engine->attributes.values.data[i];
        if (attr->has_value && attr->value.type_desc == type) {
            attr->value.type_desc = NULL;
            attr->value.type = NMO_GUID_NULL;
        }
    }
    nmo_engine_param_delete_hooks_t *entry = parameter_delete_hooks(engine, type->guid);
    if (entry != NULL) {
        *entry = engine->param_delete_hooks.data[--engine->param_delete_hooks.count];
    }
    eng_retire_array_parameter_type(engine, type->guid);
    engine->op_lookups.count = 0;
}

static void call_parameter_hook(nmo_engine_t *engine, nmo_engine_param_delete_fn callback,
                                  nmo_object_id_t id, uint8_t *data, size_t size, void *user_data)
{
    eng_enter_callback_scope(engine);
    nmo_type_registry_enter_callback(engine->types);
    callback(engine, id, data, size, user_data);
    nmo_type_registry_leave_callback(engine->types);
    eng_leave_callback_scope(engine);
}

nmo_status_t nmo_engine_register_param_delete_hooks(nmo_engine_t *engine,
                                                    const nmo_engine_param_delete_hooks_t *hooks)
{
    if (engine == NULL || hooks == NULL || nmo_guid_is_null(hooks->type) ||
        (hooks->copy_value == NULL && hooks->delete_value == NULL &&
         hooks->check_references == NULL)) return NMO_ERR_INVALID_ARGUMENT;
    if (engine->started || engine->ending) return NMO_ERR_INVALID_STATE;
    if (nmo_type_registry_find_by_guid(engine->types, hooks->type) == NULL) return NMO_ERR_NOT_FOUND;
    nmo_engine_param_delete_hooks_t *registered = parameter_delete_hooks(engine, hooks->type);
    if (registered == NULL && !ENG_RUNTIME_PUSH(engine, engine->param_delete_hooks, registered)) return NMO_ERR_NOMEM;
    *registered = *hooks;
    return NMO_OK;
}

void eng_param_copy_bytes(nmo_engine_t *engine, nmo_object_id_t destination,
                          void *destination_value, size_t destination_size,
                          nmo_object_id_t source, const void *source_value,
                          size_t source_size, nmo_guid_t type)
{
    const nmo_engine_param_delete_hooks_t *hooks = parameter_delete_hooks(engine, type);
    if (hooks != NULL && hooks->copy_value != NULL) {
        eng_enter_callback_scope(engine);
        nmo_type_registry_enter_callback(engine->types);
        hooks->copy_value(engine, destination, destination_value, destination_size,
                          source, source_value, source_size, hooks->user_data);
        nmo_type_registry_leave_callback(engine->types);
        eng_leave_callback_scope(engine);
    } else if (source_size != 0) {
        memcpy(destination_value, source_value, source_size);
    }
}

void eng_check_parameter_value(nmo_engine_t *engine, nmo_object_id_t id, nmo_guid_t type,
                                const nmo_type_descriptor_t *desc, uint8_t *data, size_t size)
{
    const nmo_engine_param_delete_hooks_t *hooks = parameter_delete_hooks(engine, type);
    if (hooks != NULL && hooks->check_references != NULL) {
        call_parameter_hook(engine, hooks->check_references, id, data, size, hooks->user_data);
    } else {
        clear_dead_object_values(engine, desc, data, size);
    }
}

void eng_notify_value_delete(nmo_engine_t *engine, nmo_guid_t type, uint8_t *data, size_t size)
{
    const nmo_engine_param_delete_hooks_t *hooks = parameter_delete_hooks(engine, type);
    if (hooks != NULL && hooks->delete_value != NULL) {
        call_parameter_hook(engine, hooks->delete_value, 0, data, size, hooks->user_data);
    }
}

bool eng_defer_parameter_retirement(nmo_engine_t *engine, nmo_guid_t type, bool temporary)
{
    if (!engine->dynamic.defer) return false;
    const nmo_engine_param_delete_hooks_t *hooks = parameter_delete_hooks(engine, type);
    return hooks != NULL && (hooks->delete_value != NULL || (temporary && hooks->check_references != NULL));
}

bool eng_reserve_parameter_retirements(nmo_engine_t *engine, size_t additional)
{
    if (additional == 0) return true;
    eng_dynamic_t *dynamic = &engine->dynamic;
    if (additional > SIZE_MAX / sizeof(*dynamic->retired_values.data) - dynamic->retired_values.count) return false;
    size_t needed = dynamic->retired_values.count + additional;
    if (needed <= dynamic->retired_values.capacity) return true;
    size_t capacity = needed < 16 ? 16 : needed;
    if (dynamic->retired_values.capacity <= SIZE_MAX / sizeof(*dynamic->retired_values.data) / 2u &&
        capacity < dynamic->retired_values.capacity * 2u) capacity = dynamic->retired_values.capacity * 2u;
    eng_retired_parameter_value_t *data = nmo_alloc(engine->runtime_allocator,
        capacity * sizeof(*data), _Alignof(eng_retired_parameter_value_t));
    if (data == NULL) return false;
    if (dynamic->retired_values.count != 0) {
        memcpy(data, dynamic->retired_values.data, dynamic->retired_values.count * sizeof(*data));
    }
    nmo_free(engine->runtime_allocator, dynamic->retired_values.data);
    dynamic->retired_values.data = data;
    dynamic->retired_values.capacity = capacity;
    return true;
}

void eng_retire_parameter_storage(nmo_engine_t *engine, nmo_guid_t type, uint8_t *data, size_t size,
                                  bool temporary)
{
    if (eng_defer_parameter_retirement(engine, type, temporary)) {
        size_t index = engine->dynamic.retired_values.count++;
        engine->dynamic.retired_values.data[index] = (eng_retired_parameter_value_t){
            .type = type, .data = data, .size = size, .temporary = temporary};
        return;
    }
    eng_notify_value_delete(engine, type, data, size);
    eng_storage_free(engine->region_storage, data);
}

void eng_notify_parameter_delete(nmo_engine_t *engine, nmo_object_id_t id)
{
    if (engine->param_delete_hooks.count == 0) return;
    int32_t index = eng_map_get(&engine->param_map, id);
    if (index < 0) return;
    eng_param_t *param = &engine->params.data[index];
    if (param->kind == ENG_PARAM_INPUT || param->delete_notified) return;
    const nmo_engine_param_delete_hooks_t *hooks = parameter_delete_hooks(engine, param->type);
    if (hooks == NULL || hooks->delete_value == NULL) return;
    param->delete_notified = true;
    call_parameter_hook(engine, hooks->delete_value, id, eng_param_value(engine, param)->data, eng_param_value(engine, param)->size, hooks->user_data);
}

void eng_prune_deleted_parameter_refs(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->params.count; i++) {
        eng_param_t *param = &engine->params.data[i];
        if (param->id == 0 || eng_destroyed(engine, param->id)) continue;
        if (param->source >= 0 &&
            eng_destroyed(engine, engine->params.data[param->source].id)) {
            param->source = -1;
        }
        uint32_t kept = 0;
        for (uint32_t j = 0; j < param->destination_count; j++) {
            int32_t target = *eng_index(engine, param->first_destination + j);
            if (target >= 0 && !eng_destroyed(engine, engine->params.data[target].id)) {
                *eng_index(engine, param->first_destination + kept++) = target;
            }
        }
        param->destination_count = kept;
        if (param->kind != ENG_PARAM_INPUT) {
            eng_check_parameter_value(engine, param->id, param->type, param->type_desc, eng_param_value(engine, param)->data, eng_param_value(engine, param)->size);
        }
    }
    for (size_t i = 0; i < engine->attributes.values.count; i++) {
        eng_attribute_t *attr = &engine->attributes.values.data[i];
        if (attr->has_value && attr->parameter == 0 && !eng_destroyed(engine, attr->object)) {
            eng_check_parameter_value(engine, 0, attr->value.type, attr->value.type_desc,
                                      eng_param_value(engine, &attr->value)->data, eng_param_value(engine, &attr->value)->size);
        }
    }
}

bool eng_types_compatible(nmo_engine_t *engine, const eng_param_t *a, const eng_param_t *b)
{
    if (nmo_guid_equals(a->type, b->type)) {
        return true;
    }
    if (a->type_desc == NULL || b->type_desc == NULL) {
        /* A type the registry does not know: allow a copy between equal sizes */
        return eng_param_value(engine, a)->size == eng_param_value(engine, b)->size;
    }
    return nmo_type_is_compatible(engine->types, a->type_desc->id, b->type_desc->id);
}

void eng_param_release_data(nmo_engine_t *engine, eng_param_t *param)
{
    if (eng_param_value(engine, param)->allocator != NULL) nmo_free(eng_param_value(engine, param)->allocator, eng_param_value(engine, param)->data);
    else free(eng_param_value(engine, param)->data);
    eng_param_value(engine, param)->data = NULL;
    eng_param_value(engine, param)->size = 0;
}

bool eng_param_resize(nmo_engine_t *engine, eng_param_t *param, size_t size)
{
    if (size == eng_param_value(engine, param)->size) return true;
    if (size > UINT32_MAX) return false;
    if (size == 0) {
        eng_param_release_data(engine, param);
        return true;
    }
    uint32_t old_size = eng_param_value(engine, param)->size;
    uint8_t *data;
    if (eng_param_value(engine, param)->allocator == NULL && param->deletion_shortcuts == NULL) {
        data = realloc(eng_param_value(engine, param)->data, size);
        if (data == NULL) return false;
    } else {
        nmo_allocator_t *allocator = eng_param_value(engine, param)->allocator;
        data = allocator != NULL ? nmo_alloc(allocator, size, NMO_MAX_ALIGN) : malloc(size);
        if (data == NULL) return false;
        /* A callback can grow a source after its array split was prepared.
         * Keep the old value until every replacement can hold the new size. */
        if (size > old_size && param->deletion_shortcuts != NULL &&
            !eng_reserve_array_shortcut_values(param->deletion_shortcuts, size)) {
            if (allocator != NULL) nmo_free(allocator, data);
            else free(data);
            return false;
        }
        size_t retained = size < old_size ? size : old_size;
        if (retained != 0) memcpy(data, eng_param_value(engine, param)->data, retained);
        eng_param_release_data(engine, param);
    }
    if (size > old_size) memset(data + old_size, 0, size - old_size);
    eng_param_value(engine, param)->data = data;
    eng_param_value(engine, param)->size = (uint32_t)size;
    return true;
}

#ifdef NMO_KERNEL_PROBE_COPIES
/* Enabled only in the parameter probe's separately compiled translation unit. */
extern void nmo_kernel_probe_copy(nmo_engine_t *, const eng_param_t *, const eng_param_t *, nmo_status_t);
extern void nmo_kernel_probe_active_copy(void);
#endif

nmo_status_t eng_param_copy_value(nmo_engine_t *engine, eng_param_t *dest,
                                  eng_param_t *source, bool update_source)
{
    if (dest == NULL || source == NULL || dest->kind == ENG_PARAM_INPUT || dest->myself) {
#ifdef NMO_KERNEL_PROBE_COPIES
        if (dest != NULL && source == NULL)
            nmo_kernel_probe_copy(engine, source, dest, NMO_ERR_INVALID_ARGUMENT);
#endif
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (!eng_types_compatible(engine, dest, source)) {
#ifdef NMO_KERNEL_PROBE_COPIES
        nmo_kernel_probe_copy(engine, source, dest, NMO_ERR_NOT_SUPPORTED);
#endif
        return NMO_ERR_NOT_SUPPORTED; /* CKERR_INVALIDPARAMETERTYPE */
    }
    /* Updating an operation output can publish to other parameters. */
    if (update_source) {
        eng_param_update(engine, source);
    }
    if (dest != source) {
        if (!eng_param_resize(engine, dest, eng_param_value(engine, source)->size)) {
            return NMO_ERR_NOMEM;
        }
        eng_param_copy_bytes(engine, dest->id, eng_param_value(engine, dest)->data, eng_param_value(engine, dest)->size,
                             source->id, eng_param_value(engine, source)->data, eng_param_value(engine, source)->size, dest->type);
    }
#ifdef NMO_KERNEL_PROBE_COPIES
    nmo_kernel_probe_copy(engine, source, dest, NMO_OK);
#endif
    return NMO_OK;
}

typedef struct eng_publish_frame {
    eng_param_t *source;
    uint32_t next;
} eng_publish_frame_t;

/* Output CopyValue publishes its own destinations before the next sibling.
 * Protect only the active path so shared destinations still receive each write. */
static nmo_status_t eng_param_data_changed(nmo_engine_t *engine, eng_param_t *param)
{
    if (param->kind != ENG_PARAM_OUTPUT || param->destination_count == 0) return NMO_OK;

    eng_publish_frame_t local[16] = {{param, 0}};
    eng_publish_frame_t *frames = local, *heap = NULL;
    size_t depth = 1, capacity = 0;
    nmo_status_t status = NMO_OK;
    while (depth != 0) {
        eng_publish_frame_t *frame = &frames[depth - 1];
        eng_param_t *source = frame->source;
        if (frame->next == source->destination_count) {
            depth--;
            continue;
        }
        int32_t index = engine->indexes.data[source->first_destination + frame->next++];
        if (index < 0 || (size_t)index >= engine->params.count) continue;
        eng_param_t *dest = &engine->params.data[index];
        bool forward = dest->kind == ENG_PARAM_OUTPUT && dest->destination_count != 0;
        if (forward) {
            size_t ancestor = 0;
            while (ancestor < depth && frames[ancestor].source != dest) ancestor++;
            if (ancestor < depth) continue;
        }
        if (eng_param_copy_value(engine, dest, source, false) != NMO_OK || !forward) continue;
        if (depth >= sizeof(local) / sizeof(*local)) {
            bool promote = heap == NULL;
            if (!eng_vec_reserve((void **)&heap, &capacity, depth + 1, sizeof(*heap))) {
                status = NMO_ERR_NOMEM;
                break;
            }
            if (promote) memcpy(heap, local, depth * sizeof(*heap));
            frames = heap;
        }
        frames[depth++] = (eng_publish_frame_t){dest, 0};
    }
    free(heap);
    return status;
}

nmo_status_t eng_param_copy(nmo_engine_t *engine, eng_param_t *dest, eng_param_t *source,
                            bool update_source)
{
#ifdef NMO_KERNEL_PROBE_COPIES
    if (update_source) nmo_kernel_probe_active_copy();
#endif
    nmo_status_t status = eng_param_copy_value(engine, dest, source, update_source);
    return status == NMO_OK ? eng_param_data_changed(engine, dest) : status;
}

nmo_status_t eng_param_write(nmo_engine_t *engine, eng_param_t *param, const void *data,
                             size_t size)
{
    if (param == NULL || param->kind == ENG_PARAM_INPUT || param->myself) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    /* CKParameter::SetValue keeps the size unless a size is given */
    if (size == 0) {
        size = eng_param_value(engine, param)->size;
    }
    if (!eng_param_resize(engine, param, size)) {
        return NMO_ERR_NOMEM;
    }
    if (size > 0 && data != NULL) {
        memmove(eng_param_value(engine, param)->data, data, size);
    }
    return eng_param_data_changed(engine, param);
}

nmo_status_t eng_param_clear(nmo_engine_t *engine, eng_param_t *param)
{
    if (param == NULL || param->kind == ENG_PARAM_INPUT || param->myself) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    eng_param_release_data(engine, param);
    return eng_param_data_changed(engine, param);
}

/* ============================================================================
 * Operations
 * ============================================================================ */

static bool eng_is_none_type(const eng_param_t *param)
{
    return param == NULL || nmo_guid_is_null(param->type) ||
           nmo_guid_equals(param->type, CKPGUID_NONE);
}

/* GetParameterGuidParentGuid: the type a parameter type derives from; NULL for none. */
static const nmo_type_descriptor_t *eng_type_parent(const nmo_engine_t *engine,
                                                    const nmo_type_descriptor_t *type)
{
    return type != NULL && !nmo_guid_is_null(type->base_type)
               ? nmo_type_registry_find_by_guid(engine->types, type->base_type)
               : NULL;
}

bool nmo_engine_parameter_type_is_derived_from(const nmo_engine_t *engine,
                                               nmo_guid_t type, nmo_guid_t base)
{
    if (engine == NULL) {
        return false;
    }
    if (nmo_guid_equals(type, base)) {
        return true;
    }
    const nmo_type_descriptor_t *derived =
        nmo_type_registry_find_by_guid(engine->types, type);
    const nmo_type_descriptor_t *parent =
        nmo_type_registry_find_by_guid(engine->types, base);
    return derived != NULL && parent != NULL &&
           nmo_type_get_derivation_depth(engine->types, derived->id, parent->id) > 0;
}

static nmo_guid_t eng_type_guid(const nmo_type_descriptor_t *type)
{
    return type != NULL ? type->guid : NMO_GUID(0u, 0u);
}

/* The function registered for exactly these types: the engine's own, else the registry's. */
static bool eng_operation_exact(nmo_engine_t *engine, nmo_guid_t guid,
                                const nmo_type_descriptor_t *tr, const nmo_type_descriptor_t *t1,
                                const nmo_type_descriptor_t *t2, eng_op_lookup_t *found)
{
    found->builtin = engine->builtin_operations->find(guid, eng_type_guid(tr), eng_type_guid(t1),
                                           eng_type_guid(t2));
    if (found->builtin != NULL) {
        return true;
    }
    const nmo_operation_tree_cell_t *cell = NULL;
    if (t1 != NULL && tr != NULL &&
        nmo_operation_registry_find_typed(engine->operations_registry, &guid, t1, t2, tr, NULL,
                                          &cell) == NMO_OK &&
        cell != NULL && cell->desc.function != NULL) {
        found->cell = cell;
        return true;
    }
    return false;
}

bool eng_operation_available(nmo_engine_t *engine, nmo_guid_t operation, nmo_guid_t result,
                             nmo_guid_t input1, nmo_guid_t input2)
{
    const nmo_type_descriptor_t *tr = nmo_type_registry_find_by_guid(engine->types, result);
    const nmo_type_descriptor_t *t1 =
        nmo_guid_is_null(input1) ? NULL : nmo_type_registry_find_by_guid(engine->types, input1);
    const nmo_type_descriptor_t *t2 =
        nmo_guid_is_null(input2) ? NULL : nmo_type_registry_find_by_guid(engine->types, input2);
    if (tr == NULL || (!nmo_guid_is_null(input1) && t1 == NULL) || (!nmo_guid_is_null(input2) && t2 == NULL)) {
        return false;
    }
    eng_op_lookup_t found = {operation, t1, t2, tr, NULL, NULL, false};
    return eng_operation_exact(engine, operation, tr, t1, t2, &found) ||
           engine->builtin_operations->find_text(operation, result, input1, input2) != NULL;
}

static const char *eng_guid_name(const nmo_engine_t *engine, nmo_guid_t guid)
{
    if (nmo_guid_is_null(guid)) {
        return NULL;
    }
    const char *name = nmo_type_registry_guid_to_name(engine->types, guid);
    return name != NULL && name[0] != '\0' ? name : "?";
}

/* An operation asked for without a function: noted once a signature, counted */
static void eng_note_missing_operation(nmo_engine_t *engine, nmo_guid_t operation, nmo_guid_t result,
                                       nmo_guid_t input1, nmo_guid_t input2)
{
    for (size_t i = 0; i < engine->missing_operations.count; i++) {
        nmo_engine_missing_operation_t *known = &engine->missing_operations.data[i];
        if (nmo_guid_equals(known->operation, operation) && nmo_guid_equals(known->result, result) &&
            nmo_guid_equals(known->input1, input1) && nmo_guid_equals(known->input2, input2)) {
            known->count++;
            return;
        }
    }
    nmo_engine_missing_operation_t *slot = NULL;
    if (!ENG_RUNTIME_PUSH(engine, engine->missing_operations, slot)) {
        return;
    }
    *slot = (nmo_engine_missing_operation_t){operation, result, input1, input2,
                                             eng_guid_name(engine, operation), eng_guid_name(engine, result),
                                             eng_guid_name(engine, input1), eng_guid_name(engine, input2), 1u};
}

const nmo_engine_missing_operation_t *nmo_engine_missing_operations(const nmo_engine_t *engine,
                                                                   size_t *out_count)
{
    if (out_count != NULL) {
        *out_count = engine != NULL ? engine->missing_operations.count : 0u;
    }
    return engine != NULL ? engine->missing_operations.data : NULL;
}

typedef struct eng_type_triple {
    const nmo_type_descriptor_t *tr, *t1, *t2;
} eng_type_triple_t;

/* The type triples a lookup found nothing for: a triple fails the same way each time */
typedef ENG_VEC(eng_type_triple_t) eng_type_triples_t;

/*
 * CKParameterManager::GetOperationFunction: the function registered for
 * exactly these types, else for their parents, in CK's order: all three,
 * both operands, the first operand and the result, the first operand, the
 * second and the result, the second, then the result alone.
 */
static bool eng_operation_lookup(nmo_engine_t *engine, nmo_guid_t guid,
                                 const nmo_type_descriptor_t *tr, const nmo_type_descriptor_t *t1,
                                 const nmo_type_descriptor_t *t2, eng_type_triples_t *failed,
                                 eng_op_lookup_t *found)
{
    for (size_t i = 0; i < failed->count; i++) {
        const eng_type_triple_t *known = &failed->data[i];
        if (known->tr == tr && known->t1 == t1 && known->t2 == t2) {
            return false;
        }
    }
    if (eng_operation_exact(engine, guid, tr, t1, t2, found)) {
        return true;
    }
    const nmo_type_descriptor_t *pr = eng_type_parent(engine, tr);
    const nmo_type_descriptor_t *p1 = eng_type_parent(engine, t1);
    const nmo_type_descriptor_t *p2 = eng_type_parent(engine, t2);
    const nmo_type_descriptor_t *tries[7][3] = {
        {pr, p1, p2}, {tr, p1, p2}, {pr, p1, t2}, {tr, p1, t2},
        {pr, t1, p2}, {tr, t1, p2}, {pr, t1, t2},
    };
    const bool allowed[7] = {
        p1 && p2 && pr, p1 && p2, p1 && pr, p1 != NULL, p2 && pr, p2 != NULL, pr != NULL,
    };
    for (int i = 0; i < 7; i++) {
        if (allowed[i] &&
            eng_operation_lookup(engine, guid, tries[i][0], tries[i][1], tries[i][2], failed,
                                 found)) {
            return true;
        }
    }
    eng_type_triple_t *slot = NULL;
    if (ENG_VEC_PUSH(*failed, slot)) {
        *slot = (eng_type_triple_t){tr, t1, t2};
    }
    return false;
}

/*
 * Find the function of `guid` for the operand and result types, swapping
 * the operands as the Op block does; what was found for these types is kept.
 */
static eng_op_lookup_t eng_operation_find(nmo_engine_t *engine, nmo_guid_t guid,
                                          const eng_param_t *in1, const eng_param_t *in2,
                                          const eng_param_t *out)
{
    const nmo_type_descriptor_t *t1 = eng_is_none_type(in1) ? NULL : in1->type_desc;
    const nmo_type_descriptor_t *t2 = eng_is_none_type(in2) ? NULL : in2->type_desc;
    const nmo_type_descriptor_t *tr = out->type_desc;
    eng_op_lookup_t found = {guid, t1, t2, tr, NULL, NULL, false};
    if (tr == NULL || engine->operations_registry == NULL) return found;
    for (size_t i = 0; i < engine->op_lookups.count; i++) {
        const eng_op_lookup_t *known = &engine->op_lookups.data[i];
        if (known->t1 == t1 && known->t2 == t2 && known->tr == tr &&
            nmo_guid_equals(known->guid, guid)) {
            return *known;
        }
    }
    eng_type_triples_t failed = {0};
    if (!eng_operation_lookup(engine, guid, tr, t1, t2, &failed, &found) && t2 != NULL) {
        found.swap = eng_operation_lookup(engine, guid, tr, t2, t1, &failed, &found);
    }
    free(failed.data);
    if (found.builtin == NULL && found.cell == NULL) {
        found.builtin = engine->builtin_operations->find_text(guid, out->type, eng_type_guid(t1), eng_type_guid(t2));
    }
    eng_op_lookup_t *known = NULL;
    if (ENG_RUNTIME_PUSH(engine, engine->op_lookups, known)) {
        *known = found;
    }
    /* A nested operand update can grow the lookup cache. */
    return found;
}

/* The data a registry function reads for an operand: a source-less one reads zeros, as CK's do */
static const void *eng_operand_data(const nmo_engine_t *engine, const eng_param_t *src, const nmo_type_descriptor_t *type,
                                    void **zeros)
{
    if (src != NULL || type == NULL) {
        return src != NULL ? eng_param_value(engine, src)->data : NULL;
    }
    *zeros = calloc(1, type->size > 0 ? type->size : 1);
    return *zeros;
}

nmo_status_t eng_publish_word(nmo_engine_t *engine, eng_param_t *out, uint32_t result)
{
    /* The native function writes one word in place, including when its
     * binding is inherited by a type with additional storage. */
    size_t needed = out->type_desc->size;
    if (needed < sizeof(result)) needed = sizeof(result);
    if (eng_param_value(engine, out)->size < needed && !eng_param_resize(engine, out, needed)) return NMO_ERR_NOMEM;
    memcpy(eng_param_value(engine, out)->data, &result, sizeof(result));
    return eng_param_data_changed(engine, out);
}

static nmo_status_t eng_parameter_binary_bool(nmo_engine_t *engine, eng_param_t *left, eng_param_t *right,
                                              eng_param_t *out, nmo_operation_fn fn)
{
    eng_param_update(engine, left);
    if (engine->failed) return NMO_ERR_VALIDATION_FAILED;
    /* A right-hand publication can overwrite the left operand's storage. */
    const bool left_value = eng_param_bool_byte(engine, left);
    bool value = left_value;
    const bool short_circuit = (fn == nmo_builtin_bool_and && !left_value) ||
                               (fn == nmo_builtin_bool_or && left_value);
    if (!short_circuit) {
        eng_param_update(engine, right);
        if (engine->failed) return NMO_ERR_VALIDATION_FAILED;
        const bool right_value = eng_param_bool_byte(engine, right);
        nmo_status_t status = fn(&left_value, left ? left->type_desc : NULL,
                                 &right_value, right ? right->type_desc : NULL, &value, out->type_desc, NULL);
        if (status != NMO_OK) return status;
    }
    return eng_publish_word(engine, out, value);
}

/* Only the stock bindings observed with disconnected inputs accept them.
 * Other callbacks still require real sources, including aliases of these functions. */
static nmo_status_t eng_missing_operand(nmo_engine_t *engine, const eng_op_lookup_t *binding,
                                        eng_param_t *left, eng_param_t *right, eng_param_t *out)
{
    if (!binding->cell || !nmo_guid_equals(out->type, CKPGUID_BOOL)) return NMO_ERR_INVALID_STATE;
    const nmo_operation_fn fn = binding->cell->desc.function;
    const nmo_guid_t first = eng_type_guid(binding->t1), second = eng_type_guid(binding->t2);
    if (nmo_guid_equals(first, CKPGUID_BOOL)) {
        if (binding->t2 == NULL && fn == nmo_builtin_bool_not && nmo_guid_equals(binding->guid, NMO_OP_GUID_NOT))
            return eng_publish_word(engine, out, 1);
        if (nmo_guid_equals(second, CKPGUID_BOOL) &&
            ((fn == nmo_builtin_bool_and && nmo_guid_equals(binding->guid, NMO_OP_GUID_AND)) ||
             (fn == nmo_builtin_bool_or && nmo_guid_equals(binding->guid, NMO_OP_GUID_OR)) ||
             (fn == nmo_builtin_bool_xor && nmo_guid_equals(binding->guid, NMO_OP_GUID_XOR)) ||
             (fn == nmo_builtin_bool_equal && nmo_guid_equals(binding->guid, NMO_OP_GUID_EQUAL)) ||
             (fn == nmo_builtin_bool_not_equal && nmo_guid_equals(binding->guid, NMO_OP_GUID_NOT_EQUAL))))
            return eng_parameter_binary_bool(engine, left, right, out, fn);
    }
    if (nmo_guid_equals(first, CKPGUID_INT) && nmo_guid_equals(second, CKPGUID_INT) &&
        ((fn == nmo_builtin_dword_equal && nmo_guid_equals(binding->guid, NMO_OP_GUID_EQUAL)) ||
         (fn == nmo_builtin_dword_not_equal && nmo_guid_equals(binding->guid, NMO_OP_GUID_NOT_EQUAL)))) {
        /* Evaluate the connected source for its effects. A missing pointer
         * compares unequal to every live DWORD, including one holding zero. */
        eng_param_update(engine, left ? left : right);
        if (engine->failed) return NMO_ERR_VALIDATION_FAILED;
        return eng_publish_word(engine, out, fn == nmo_builtin_dword_equal ? left == right : left != right);
    }
    return NMO_ERR_INVALID_STATE;
}

typedef union {
    int32_t integer;
    float real;
} eng_order_scalar_t;

static void eng_order_sample(const nmo_engine_t *engine, const eng_param_t *source, bool floating, eng_order_scalar_t *sample)
{
    if (floating) {
        eng_param_read_floats(engine, source, &sample->real, 1);
    } else {
        sample->integer = eng_param_read_int(engine, source);
    }
}

static nmo_status_t eng_parameter_order(nmo_engine_t *engine, eng_param_t *left, eng_param_t *right,
                                        eng_param_t *out, nmo_operation_fn fn, bool floating)
{
    eng_order_scalar_t a = {0}, b = {0};
    eng_param_update(engine, left);
    if (engine->failed) return NMO_ERR_VALIDATION_FAILED;
    /* Capture each operand as its active read returns. A right-hand
     * publication can replace the word in left before the comparison. */
    if (left != NULL) eng_order_sample(engine, left, floating, &a);
    eng_param_update(engine, right);
    if (engine->failed) return NMO_ERR_VALIDATION_FAILED;
    if (right != NULL) eng_order_sample(engine, right, floating, &b);
    bool result;
    nmo_status_t status = fn(&a, left != NULL ? left->type_desc : NULL, &b,
                             right != NULL ? right->type_desc : NULL, &result, out->type_desc, NULL);
    if (status != NMO_OK) return status;
    return eng_publish_word(engine, out, result);
}

static nmo_status_t eng_parameter_extremum(nmo_engine_t *engine, eng_param_t *left_pin, eng_param_t *right,
                                           eng_param_t *out, nmo_operation_fn fn, bool floating)
{
    eng_param_update(engine, right);
    if (engine->failed) return NMO_ERR_VALIDATION_FAILED;
    eng_order_scalar_t a = {0}, b = {0}, result;
    if (!floating && right) b.integer = eng_param_read_int(engine, right);
    eng_param_t *left = eng_param_real_source(engine, left_pin);
    eng_param_update(engine, left);
    if (engine->failed) return NMO_ERR_VALIDATION_FAILED;
    /* INT captured the right value on return. FLOAT kept its source storage
     * and loads both words after any nested publication by the left getter. */
    if (floating && right) eng_param_read_floats(engine, right, &b.real, 1);
    if (left) eng_order_sample(engine, left, floating, &a);
    nmo_status_t status = fn(&a, left ? left->type_desc : NULL, &b, right ? right->type_desc : NULL,
                             &result, out->type_desc, NULL);
    if (status != NMO_OK) return status;
    uint32_t bits;
    memcpy(&bits, &result, sizeof(bits));
    return eng_publish_word(engine, out, bits);
}

nmo_status_t eng_operation_execute(nmo_engine_t *engine, nmo_guid_t guid, eng_param_t *in1,
                                   eng_param_t *in2, eng_param_t *out, bool parameter_operation)
{
    if (engine->failed) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    if (out == NULL) {
        return parameter_operation ? NMO_ERR_INVALID_STATE : NMO_ERR_NOT_FOUND;
    }
    if (!parameter_operation && (out->type_desc == NULL || engine->operations_registry == NULL)) {
        return NMO_ERR_NOT_FOUND;
    }
    eng_op_lookup_t binding = eng_operation_find(engine, guid, in1, in2, out);
    if (binding.builtin == NULL && binding.cell == NULL) {
        eng_note_missing_operation(engine, guid, out->type, eng_type_guid(binding.t1), eng_type_guid(binding.t2));
        if (!parameter_operation) return NMO_ERR_NOT_FOUND;
        /* DoOperation attempts one active CopyValue, then returns NOTINITIALIZED
         * regardless of the copy result. Input 2 does not participate. */
        if (in1 != NULL) {
            (void)eng_param_copy(engine, out, eng_param_real_source(engine, in1), true);
        }
        return NMO_ERR_INVALID_STATE;
    }
    /* The operands are the values the inputs read, brought up to date */
    eng_param_t *src1 = eng_is_none_type(in1) ? NULL : eng_param_real_source(engine, in1);
    eng_param_t *src2 = eng_is_none_type(in2) ? NULL : eng_param_real_source(engine, in2);
    if (parameter_operation &&
        ((!eng_is_none_type(in1) && src1 == NULL) || (!eng_is_none_type(in2) && src2 == NULL))) {
        return eng_missing_operand(engine, &binding, src1, src2, out);
    }
    nmo_status_t special;
    if (engine->builtin_operations->run_special(engine, &binding, in1, in2, src1, src2, out, &special)) {
        return special;
    }
    if (binding.cell != NULL) {
        nmo_operation_fn fn = binding.cell->desc.function;
        eng_param_t *left = binding.swap ? src2 : src1;
        eng_param_t *right = binding.swap ? src1 : src2;
        bool floating;
        if (nmo_builtin_is_scalar_extremum(fn, &floating)) {
            return eng_parameter_extremum(engine, binding.swap ? in2 : in1, right, out, fn, floating);
        }
        const bool float_order = nmo_builtin_is_float_order(fn);
        if (float_order || nmo_builtin_is_int_order(fn)) {
            return eng_parameter_order(engine, left, right, out, fn, float_order);
        }
        if (fn == nmo_builtin_bool_and || fn == nmo_builtin_bool_or || fn == nmo_builtin_bool_xor ||
            fn == nmo_builtin_bool_equal || fn == nmo_builtin_bool_not_equal) {
            return eng_parameter_binary_bool(engine, left, right, out, fn);
        }
    }
    eng_param_update(engine, src1);
    if (engine->failed) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    eng_param_update(engine, src2);
    if (engine->failed) {
        return NMO_ERR_VALIDATION_FAILED;
    }

    const nmo_type_descriptor_t *t1 = binding.t1, *t2 = binding.t2;
    if (binding.swap) {
        eng_param_t *t = src1;
        src1 = src2;
        src2 = t;
        const nmo_type_descriptor_t *tt = t1;
        t1 = t2;
        t2 = tt;
    }
    if (binding.builtin != NULL) {
        return binding.builtin(engine, src1, src2, out);
    }
    const nmo_operation_tree_cell_t *cell = binding.cell;
    if (out->type_desc->size > eng_param_value(engine, out)->size && !eng_param_resize(engine, out, out->type_desc->size)) {
        return NMO_ERR_NOMEM;
    }
    void *zeros1 = NULL, *zeros2 = NULL;
    const void *data1 = eng_operand_data(engine, src1, t1, &zeros1);
    const void *data2 = eng_operand_data(engine, src2, t2, &zeros2);
    /* These stock scalar callbacks write a C bool. The bound parameter
     * operation publishes the result as a full CKBOOL. */
    const nmo_operation_fn fn = eng_is_none_type(in2)
        ? nmo_bound_inverse(nmo_bound_trigonometry(cell->desc.function)) : cell->desc.function;
    const bool publish_ckbool =
        fn == nmo_builtin_bool_not || fn == nmo_builtin_dword_equal || fn == nmo_builtin_dword_not_equal;
    bool bool_result = false;
    nmo_status_t status = (t1 != NULL && data1 == NULL) || (t2 != NULL && data2 == NULL)
                              ? NMO_ERR_NOMEM
                              : fn(data1, t1, data2, t2, publish_ckbool ? (void *)&bool_result : eng_param_value(engine, out)->data,
                                   out->type_desc, cell->desc.user_data);
    free(zeros1);
    free(zeros2);
    if (status != NMO_OK) return status;
    if (publish_ckbool) return eng_publish_word(engine, out, bool_result);
    return eng_param_data_changed(engine, out);
}

nmo_status_t eng_operation_run(nmo_engine_t *engine, eng_operation_t *op)
{
    if (op->running) {
        eng_emit(engine, NMO_ENGINE_EVENT_OPERATION, -1, op->id, NMO_ERR_INVALID_STATE);
        return NMO_ERR_INVALID_STATE;
    }
    op->running = true;
    eng_param_t *in1 = op->in1 >= 0 ? &engine->params.data[op->in1] : NULL;
    eng_param_t *in2 = op->in2 >= 0 ? &engine->params.data[op->in2] : NULL;
    eng_param_t *out = op->out >= 0 ? &engine->params.data[op->out] : NULL;
    nmo_status_t status = eng_operation_execute(engine, op->guid, in1, in2, out, true);
    op->running = false;
    eng_emit(engine, NMO_ENGINE_EVENT_OPERATION, -1, op->id, (int32_t)status);
    return status;
}

bool eng_set_myself(nmo_engine_t *engine, eng_param_t *param, nmo_object_id_t owner)
{
    const nmo_type_descriptor_t *type = nmo_type_query_find_by_class_id(
        engine->types, eng_object_class(engine, owner));
    if (type == NULL) {
        type = nmo_type_registry_find_by_guid(engine->types, CKPGUID_BEOBJECT);
    }
    if (!eng_param_resize(engine, param, sizeof(owner))) return false;
    param->type = type != NULL ? type->guid : CKPGUID_BEOBJECT;
    param->type_desc = type;
    memcpy(eng_param_value(engine, param)->data, &owner, sizeof(owner));
    return true;
}

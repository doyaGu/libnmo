/**
 * @file attributes.c
 * @brief The attribute manager: object attributes at run time.
 *
 * The engine copies the attributes of every behavioral object of a document:
 * the attribute type (an index into the engine's attribute types, the same an
 * Attribute parameter holds) and the value of its parameter. Blocks then set
 * and remove attributes on that copy, as CKBeObject's SetAttribute and
 * RemoveAttribute do; the document does not change.
 */

#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_attribute.h"
#include "engine/sdk/nmo_engine_attribute.h"

#include "format/nmo_chunk_api.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

#include <stdlib.h>
#include <string.h>

static void object_attributes_remove(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)world;
    (void)id;
    nmo_engine_t *engine = (nmo_engine_t *)user;
    eng_object_attributes_t *holder = (eng_object_attributes_t *)data;
    for (size_t i = 0; i < holder->items.count; i++) {
        eng_attribute_t *item = &NMO_ARRAY_DATA(eng_attribute_t, &holder->items)[i];
        eng_param_release_data(engine, &item->value);
        eng_storage_free(engine->world_allocator, item->fields);
        eng_storage_free(engine->world_allocator, item->field_types);
    }
    if (holder->items.count > 0u) {
        engine->attributes.version++;
    }
    nmo_array_dispose(&holder->items);
    *holder = (eng_object_attributes_t){0};
}

nmo_status_t eng_register_attribute_components(nmo_engine_t *engine)
{
    const nmo_component_desc_t desc = {
        .kind = NMO_COMPONENT_SPARSE,
        .size = sizeof(eng_object_attributes_t),
        .align = _Alignof(eng_object_attributes_t),
        .hooks = {.user = engine, .remove = object_attributes_remove},
    };
    return nmo_world_register_component(engine->world, &desc, &engine->attributes.object_cid);
}

/* A parameter holding a value of `type`: zeroes, or the saved state's bytes (of `module`) when given. */
static bool attribute_value_init(nmo_engine_t *engine, const eng_module_t *module,
                                 eng_param_t *value, nmo_guid_t type,
                                 const nmo_parameter_state_t *state)
{
    memset(value, 0, sizeof(*value));
    value->kind = ENG_PARAM_PLAIN;
    value->type = type;
    value->type_desc = nmo_type_registry_find_by_guid(engine->types, type);
    value->source = -1;
    value->operation = -1;
    if (nmo_guid_equals(type, CKPGUID_2DCURVE)) {
        return eng_curve_value(engine->world_allocator, state, &eng_param_value(engine, value)->data, &eng_param_value(engine, value)->size);
    }
    if (state != NULL) {
        return eng_parameter_state_bytes(engine->world_allocator, module, 0, state,
                                         value->type_desc != NULL ? value->type_desc->size : 0u,
                                         &eng_param_value(engine, value)->data, &eng_param_value(engine, value)->size);
    }
    size_t size = eng_type_size(engine, type);
    eng_param_value(engine, value)->data = size > 0 ? eng_storage_calloc(engine->world_allocator, 1, size) : NULL;
    eng_param_value(engine, value)->size = eng_param_value(engine, value)->data != NULL ? (uint32_t)size : 0u;
    return size == 0 || eng_param_value(engine, value)->data != NULL;
}

static bool attribute_populate_struct_fields(
    nmo_engine_t *engine,
    const nmo_parameter_state_t *state,
    eng_attribute_t *attribute)
{
    if (state == NULL || state->mode != CKPARAM_MODE_SUBCHUNK || state->subchunk == NULL) {
        return true;
    }
    nmo_arena_t *scratch = nmo_arena_create(engine->host_allocator, 4096u);
    if (scratch == NULL) {
        return false;
    }
    nmo_parameter_struct_member_t *members = NULL;
    size_t count = 0u;
    nmo_status_t st = nmo_parameter_read_struct(state, scratch, &members, &count);
    if (st == NMO_OK && count > 0u) {
        bool all_scalar = true;
        for (size_t i = 0u; i < count; ++i) {
            if (members[i].mode != CKPARAM_MODE_BUFFER ||
                members[i].buffer_data == NULL ||
                members[i].buffer_size != sizeof(int32_t)) {
                all_scalar = false;
                break;
            }
        }
        if (all_scalar) {
            int32_t *fields = (int32_t *)eng_storage_calloc(
                engine->world_allocator, count, sizeof(*fields));
            nmo_guid_t *field_types = (nmo_guid_t *)eng_storage_calloc(
                engine->world_allocator, count, sizeof(*field_types));
            if (fields == NULL || field_types == NULL) {
                eng_storage_free(engine->world_allocator, fields);
                eng_storage_free(engine->world_allocator, field_types);
                nmo_arena_destroy(scratch);
                return false;
            }
            for (size_t i = 0u; i < count; ++i) {
                memcpy(&fields[i], members[i].buffer_data, sizeof(fields[i]));
                field_types[i] = members[i].type_guid;
            }
            attribute->fields = fields;
            attribute->field_types = field_types;
            attribute->field_count = (uint32_t)count;
        }
    }
    nmo_arena_destroy(scratch);
    return st != NMO_ERR_NOMEM;
}

static nmo_status_t attribute_add(nmo_engine_t *engine, const eng_module_t *module,
                                  nmo_object_id_t object, int32_t type, nmo_guid_t value_type,
                                  const nmo_parameter_state_t *state, nmo_object_id_t parameter)
{
    if (parameter != 0) {
        nmo_status_t status = eng_load_parameter_object(engine, parameter);
        if (status == NMO_ERR_NOMEM) return status;
        if (status != NMO_OK) parameter = 0;
    }
    eng_object_attributes_t *holder = engine->attributes.object_cid != 0
        ? (eng_object_attributes_t *)nmo_world_sparse_ensure(engine->world, object, engine->attributes.object_cid)
        : NULL;
    eng_attribute_t *attribute = NULL;
    if (holder == NULL || !NMO_ARRAY_PUSH(&holder->items, engine->world_allocator, attribute)) {
        return NMO_ERR_NOMEM;
    }
    attribute->object = object;
    attribute->type = type;
    attribute->parameter = parameter;
    attribute->fields = NULL;
    attribute->field_types = NULL;
    attribute->field_count = 0;
    attribute->has_value = parameter != 0 || !nmo_guid_is_null(value_type);
    if (parameter == 0 && attribute->has_value &&
        !attribute_value_init(engine, module, &attribute->value, value_type, state)) {
        holder->items.count--;
        return NMO_ERR_NOMEM;
    }
    if (attribute->has_value && !attribute_populate_struct_fields(engine, state, attribute)) {
        if (parameter == 0) {
            eng_param_release_data(engine, &attribute->value);
        }
        holder->items.count--;
        return NMO_ERR_NOMEM;
    }
    engine->attributes.version++;
    return NMO_OK;
}

static const nmo_parameter_state_t *attribute_parameter_state(
    const nmo_engine_t *engine, const eng_module_t *module, eng_saved_refs_t refs,
    const nmo_ref_t *ref)
{
    nmo_object_id_t parameter = eng_resolve_saved_ref(module, refs, ref), holder = 0;
    return eng_parameter_saved_state(engine, parameter, &module, &holder);
}

/* Older files declare the type on the object itself. RegisterNewAttributeType
 * keeps the first declaration for a name, with a 63-character name limit. */
static int32_t register_legacy_attribute(nmo_engine_t *engine,
                                         const nmo_beobject_legacy_attribute_t *saved,
                                         nmo_class_id_t compatible)
{
    char name[64] = {0};
    strncpy(name, saved->name, sizeof(name) - 1u);
    size_t slot = engine->attributes.types.count;
    for (size_t i = 0; i < engine->attributes.types.count; i++) {
        const eng_attribute_type_t *type = &NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types)[i];
        if (!type->present && slot == engine->attributes.types.count) slot = i;
        if (type->present && type->name != NULL && strcmp(type->name, name) == 0) return (int32_t)i;
    }
    char *copy = eng_storage_strdup(engine->world_allocator, name);
    if (copy == NULL) return -1;
    eng_attribute_type_t *type = NULL;
    if (slot == engine->attributes.types.count && !NMO_ARRAY_PUSH(&engine->attributes.types, engine->world_allocator, type)) {
        eng_storage_free(engine->world_allocator, copy);
        return -1;
    }
    type = &NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types)[slot];
    eng_storage_free(engine->world_allocator, type->name);
    *type = (eng_attribute_type_t){.present = true, .flags = CK_ATTRIBUT_USER, .name = copy,
        .parameter_type = saved->parameter_guid, .compatible_class_id = compatible};
    engine->attributes.type_version++;
    engine->attributes.version++;
    return (int32_t)slot;
}

static nmo_status_t apply_legacy_attribute_chunk(nmo_engine_t *engine, const eng_module_t *module,
                                                eng_saved_refs_t refs, eng_attribute_t *attribute,
                                                const nmo_chunk_t *chunk, nmo_object_id_t parameter)
{
    nmo_arena_t *arena = nmo_arena_create(engine->host_allocator, 4096);
    if (arena == NULL) return NMO_ERR_NOMEM;
    nmo_chunk_t *read = nmo_chunk_clone(chunk, arena);
    nmo_parameter_state_t state = {0};
    nmo_status_t status = read != NULL ? nmo_parameter_vtable.create(&state, NULL, NULL) : NMO_ERR_NOMEM;
    if (status == NMO_OK) status = nmo_chunk_start_read(read);
    if (status == NMO_OK) status = nmo_parameter_deserialize(&state, read, NULL, NULL);
    if (status == NMO_OK && state.has_state) {
        nmo_object_id_t target = 0;
        if (state.mode == CKPARAM_MODE_OBJECT) {
            /* decoded from the chunk: the IDs of the holder's document, not live ones */
            eng_saved_refs_t chunk_refs = refs == ENG_SAVED_REFS_LIVE ? ENG_SAVED_REFS_DOCUMENT : refs;
            target = eng_resolve_saved_ref(module, chunk_refs, &state.object_ref);
            state.object_ref = nmo_ref_from_id(0);
        }
        eng_param_t replacement;
        if (!attribute_value_init(engine, module, &replacement, state.type_guid, &state)) {
            status = NMO_ERR_NOMEM;
        } else {
            if (state.mode == CKPARAM_MODE_OBJECT && eng_param_value(engine, &replacement)->size == sizeof(target)) {
                memcpy(eng_param_value(engine, &replacement)->data, &target, sizeof(target));
            }
            /* A saved parameter ID can resolve to a live CKParameterOut.
             * Loading that parameter also makes its connected value visible. */
            eng_param_t *live = eng_live_value_parameter(engine,
                attribute->parameter != 0 ? attribute->parameter : parameter);
            if (live != NULL && !live->myself) {
                live->type = replacement.type;
                live->type_desc = replacement.type_desc;
                status = eng_param_write(engine, live, eng_param_value(engine, &replacement)->data, eng_param_value(engine, &replacement)->size);
            }
            if (attribute->parameter != 0) {
                eng_param_release_data(engine, &replacement);
            } else {
                eng_param_release_data(engine, &attribute->value);
                attribute->value = replacement;
                attribute->has_value = true;
            }
        }
    }
    nmo_parameter_vtable.destroy(&state, NULL, NULL);
    nmo_arena_destroy(arena);
    return status;
}

static nmo_status_t load_legacy_attributes(nmo_engine_t *engine, const eng_module_t *module,
                                           nmo_object_id_t object, const nmo_beobject_state_t *state,
                                           eng_saved_refs_t refs)
{
    const nmo_beobject_legacy_attribute_t *attributes = state->legacy_attributes.data;
    for (size_t i = 0; i < state->legacy_attributes.count; i++) {
        const nmo_beobject_legacy_attribute_t *saved = &attributes[i];
        nmo_class_id_t compatible = state->legacy_attr_old_version ? NMO_CID_BEOBJECT : saved->compatible_class_id;
        if (saved->name == NULL ||
            !nmo_type_registry_is_class_derived_from(engine->types, compatible, NMO_CID_OBJECT)) {
            continue;
        }
        int32_t type = register_legacy_attribute(engine, saved, compatible);
        if (type < 0) return NMO_ERR_NOMEM;
        const eng_attribute_type_t *registered = &NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types)[type];
        const nmo_parameter_state_t *value =
            attribute_parameter_state(engine, module, refs, &saved->parameter);
        nmo_object_id_t parameter = eng_resolve_saved_ref(module, refs, &saved->parameter);
        eng_attribute_t *existing = eng_attribute_find(engine, object, type);
        if (existing == NULL) {
            if (!nmo_type_registry_is_class_derived_from(
                    engine->types, eng_object_class(engine, object), registered->compatible_class_id)) continue;
            nmo_status_t status = attribute_add(engine, module, object, type,
                value != NULL ? value->type_guid : registered->parameter_type, value, parameter);
            if (status != NMO_OK) return status;
            existing = eng_attribute_find(engine, object, type);
        } else if (value != NULL && parameter != existing->parameter) {
            nmo_status_t status = eng_load_parameter_object(engine, parameter);
            if (status == NMO_ERR_NOMEM) return status;
            if (status == NMO_OK) {
                nmo_object_id_t previous = existing->parameter;
                eng_param_release_data(engine, &existing->value);
                existing->value = (eng_param_t){0};
                existing->parameter = parameter;
                existing->has_value = true;
                if (previous != 0) {
                    engine->lifecycle->destroy_objects(engine, &previous, 1, NULL);
                    existing = eng_attribute_find(engine, object, type);
                }
            }
        }
        if (saved->chunk != NULL && existing != NULL && existing->has_value) {
            nmo_status_t status = apply_legacy_attribute_chunk(engine, module, refs, existing, saved->chunk, parameter);
            if (status != NMO_OK) return status;
        }
    }
    return NMO_OK;
}

nmo_status_t eng_load_object_attributes(nmo_engine_t *engine, const eng_module_t *module,
                                       nmo_object_id_t object, const nmo_beobject_state_t *state,
                                       eng_saved_refs_t refs)
{
    if (!state->has_attributes_section && state->attributes.count == 0) {
        return load_legacy_attributes(engine, module, object, state, refs);
    }
    const nmo_beobject_attribute_t *attributes = state->attributes.data;
    for (size_t i = 0; i < state->attributes.count; i++) {
        const nmo_beobject_attribute_t *saved = &attributes[i];
        int32_t type = eng_module_attribute_type(module, (int32_t)saved->type_id);
        if (eng_attribute_find(engine, object, type) != NULL) continue;
        const nmo_parameter_state_t *value =
            attribute_parameter_state(engine, module, refs, &saved->parameter);
        nmo_status_t status = attribute_add(engine, module, object, type,
                                           value != NULL ? value->type_guid : NMO_GUID_NULL, value,
                                           eng_resolve_saved_ref(module, refs, &saved->parameter));
        if (status != NMO_OK) return status;
    }
    return NMO_OK;
}

nmo_status_t eng_load_attributes(nmo_engine_t *engine, const eng_range_t *range)
{
    /* Every object of the range in its document's order, not class by class */
    nmo_world_query_desc_t desc = eng_range_query(engine, range, 0, false);
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world, &desc, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            nmo_world_row_t row = nmo_world_iter_row(&it, i);
            const nmo_beobject_state_t *be = nmo_world_row_get(&row, NMO_CID_BEOBJECT);
            if (be == NULL) {
                continue;
            }
            nmo_status_t status = eng_load_object_attributes(engine, &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[range->module],
                                                             it.ids[i], be, ENG_SAVED_REFS_LIVE);
            if (status != NMO_OK) return status;
        }
    }
    return NMO_OK;
}

void eng_notify_attribute_deletions(nmo_engine_t *engine)
{
    eng_attr_iter_t it = eng_attr_iter_init(engine);
    for (const eng_attribute_t *attr; (attr = eng_attr_iter_next_all(&it)) != NULL;) {
        if (attr->has_value && attr->parameter == 0) {
            eng_notify_value_delete(engine, attr->value.type, eng_param_value(engine, &attr->value)->data, eng_param_value(engine, &attr->value)->size);
        }
    }
}

void eng_free_attributes(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->attributes.types.count; i++) {
        eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types)[i].name);
    }
    nmo_array_dispose(&engine->attributes.types);
}

eng_attribute_t *eng_attribute_find(const nmo_engine_t *engine, nmo_object_id_t object,
                                    int32_t type)
{
    eng_object_attributes_t *holder =
        engine != NULL && object != 0 && engine->attributes.object_cid != 0
            ? (eng_object_attributes_t *)nmo_world_get_mut(engine->world, object, engine->attributes.object_cid)
            : NULL;
    if (holder == NULL) return NULL;
    for (size_t i = 0; i < holder->items.count; i++) {
        if (NMO_ARRAY_DATA(eng_attribute_t, &holder->items)[i].type == type) {
            return &NMO_ARRAY_DATA(eng_attribute_t, &holder->items)[i];
        }
    }
    return NULL;
}

const eng_param_t *eng_attribute_read_parameter(const nmo_engine_t *engine, const eng_attribute_t *attribute)
{
    if (attribute == NULL || !attribute->has_value) return NULL;
    return attribute->parameter != 0 ? eng_live_value_parameter(engine, attribute->parameter) : &attribute->value;
}

eng_param_t *eng_attribute_parameter(const nmo_engine_t *engine, eng_attribute_t *attribute)
{
    return (eng_param_t *)eng_attribute_read_parameter(engine, attribute);
}

static void copy_attribute_value(nmo_engine_t *engine, nmo_object_id_t from, size_t from_index,
                                 nmo_object_id_t to)
{
    eng_object_attributes_t *from_holder =
        (eng_object_attributes_t *)nmo_world_get_mut(engine->world, from, engine->attributes.object_cid);
    eng_object_attributes_t *to_holder =
        (eng_object_attributes_t *)nmo_world_get_mut(engine->world, to, engine->attributes.object_cid);
    if (from_holder == NULL || to_holder == NULL || from_index >= from_holder->items.count ||
        to_holder->items.count == 0) {
        return;
    }
    eng_attribute_t *original = &NMO_ARRAY_DATA(eng_attribute_t, &from_holder->items)[from_index];
    eng_attribute_t *copy = &NMO_ARRAY_DATA(eng_attribute_t, &to_holder->items)[to_holder->items.count - 1u];
    eng_param_t *source = eng_attribute_parameter(engine, original);
    if (source != NULL && copy->has_value && copy->parameter == 0) {
        eng_param_copy(engine, &copy->value, source, false);
    }
    if (original->fields != NULL) {
        copy->fields = eng_storage_calloc(
            engine->world_allocator, original->field_count, sizeof(*copy->fields));
        if (copy->fields != NULL) {
            memcpy(copy->fields, original->fields,
                   original->field_count * sizeof(*copy->fields));
            copy->field_count = original->field_count;
            if (original->field_types != NULL) {
                copy->field_types = eng_storage_calloc(
                    engine->world_allocator, original->field_count, sizeof(*copy->field_types));
                if (copy->field_types != NULL) {
                    memcpy(copy->field_types, original->field_types,
                           original->field_count * sizeof(*copy->field_types));
                }
            }
        }
    }
}

/* CKCopyAllAttributes stops at the first duplicate or refused type. */
void eng_merge_attributes(nmo_engine_t *engine, nmo_object_id_t from, nmo_object_id_t to)
{
    if (from == 0 || to == 0 || from == to || engine->attributes.object_cid == 0) return;
    const eng_object_attributes_t *from_holder =
        (const eng_object_attributes_t *)nmo_world_get(engine->world, from, engine->attributes.object_cid);
    size_t count = from_holder != NULL ? from_holder->items.count : 0u;
    for (size_t i = 0; i < count; i++) {
        from_holder = (const eng_object_attributes_t *)nmo_world_get(engine->world, from, engine->attributes.object_cid);
        if (from_holder == NULL || i >= from_holder->items.count) break;
        if (!nmo_engine_object_set_attribute(engine, to, NMO_ARRAY_DATA(eng_attribute_t, &from_holder->items)[i].type)) return;
        copy_attribute_value(engine, from, i, to);
    }
}

/*
 * CKBeObject::Copy at run time: `to` has `from`'s attributes, with the values
 * the engine has for them now, in place of the ones it was loaded with.
 */
static bool remove_attribute(nmo_engine_t *engine, eng_object_attributes_t *holder, size_t index,
                             bool check_survivors);

void eng_copy_attributes(nmo_engine_t *engine, nmo_object_id_t from, nmo_object_id_t to,
                          const nmo_object_id_t *originals, const nmo_object_id_t *copies, size_t copy_count)
{
    if (from == to || engine->attributes.object_cid == 0) {
        return;
    }
    for (;;) {
        eng_object_attributes_t *to_holder =
            (eng_object_attributes_t *)nmo_world_get_mut(engine->world, to, engine->attributes.object_cid);
        if (to_holder == NULL || to_holder->items.count == 0) break;
        if (!remove_attribute(engine, to_holder, 0u, false)) return;
    }
    eng_object_attributes_t *from_holder =
        (eng_object_attributes_t *)nmo_world_get_mut(engine->world, from, engine->attributes.object_cid);
    size_t count = from_holder != NULL ? from_holder->items.count : 0u;
    for (size_t i = 0; i < count; i++) {
        from_holder = (eng_object_attributes_t *)nmo_world_get_mut(engine->world, from, engine->attributes.object_cid);
        if (from_holder == NULL || i >= from_holder->items.count) break;
        eng_attribute_t *original = &NMO_ARRAY_DATA(eng_attribute_t, &from_holder->items)[i];
        int32_t type = original->type;
        eng_param_t *value = eng_attribute_parameter(engine, original);
        nmo_guid_t value_type = value != NULL ? value->type : NMO_GUID_NULL;
        nmo_object_id_t parameter = original->parameter;
        for (size_t j = 0; parameter != 0 && j < copy_count; j++) {
            if (originals[j] == parameter) {
                parameter = copies[j];
                break;
            }
        }
        if (attribute_add(engine, NULL, to, type, value_type, NULL, parameter) != NMO_OK) {
            return;
        }
        copy_attribute_value(engine, from, i, to);
    }
}

bool eng_struct_field(nmo_engine_t *engine, nmo_object_id_t holder, const uint8_t *data,
                      uint32_t size, uint32_t field, int32_t *out)
{
    if (data == NULL || size / 4u <= field) {
        return false;
    }
    nmo_object_id_t local;
    memcpy(&local, data + 4u * field, 4);
    const eng_module_t *module = local != 0 ? eng_module_of(engine, holder, NULL) : NULL;
    nmo_object_id_t id = module != NULL ? eng_module_id(module, local) : 0;
    if (id == 0) {
        return false;
    }
    int32_t param = eng_map_get(&engine->param_map, id);
    if (param >= 0) {
        *out = eng_param_read_int(engine, &NMO_ARRAY_DATA(eng_param_t, &engine->params)[param]);
        return true;
    }
    return eng_struct_field_bytes(engine, holder, data, size, field, out, 4);
}

bool eng_struct_field_bytes(nmo_engine_t *engine, nmo_object_id_t holder, const uint8_t *data,
                            uint32_t size, uint32_t field, void *out, uint32_t out_size)
{
    if (data == NULL || size / 4u <= field) {
        return false;
    }
    nmo_object_id_t local;
    memcpy(&local, data + 4u * field, 4);
    const eng_module_t *module = local != 0 ? eng_module_of(engine, holder, NULL) : NULL;
    nmo_object_id_t id = module != NULL ? eng_module_id(module, local) : 0;
    if (id == 0) {
        return false;
    }
    int32_t param = eng_map_get(&engine->param_map, id);
    if (param >= 0) {
        const eng_param_t *p = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[param];
        if (eng_param_value(engine, p)->data == NULL || eng_param_value(engine, p)->size < out_size) {
            return false;
        }
        memcpy(out, eng_param_value(engine, p)->data, out_size);
        return true;
    }
    nmo_object_id_t state_holder = 0;
    const nmo_parameter_state_t *state = eng_parameter_saved_state(engine, id, &module, &state_holder);
    uint8_t *bytes = NULL;
    uint32_t count = 0;
    bool found = state != NULL &&
                 eng_parameter_state_bytes(engine->host_allocator, module, state_holder, state,
                                           out_size, &bytes, &count) &&
                 count >= out_size;
    if (found) {
        memcpy(out, bytes, out_size);
    }
    eng_storage_free(engine->host_allocator, bytes);
    return found;
}

bool nmo_engine_object_has_attribute(const nmo_engine_t *engine, nmo_object_id_t object,
                                     int32_t type)
{
    return engine != NULL && eng_attribute_find(engine, object, type) != NULL;
}

nmo_status_t nmo_engine_object_attribute_value(const nmo_engine_t *engine, nmo_object_id_t object,
                                               int32_t type, const void **out_data,
                                               size_t *out_size, nmo_guid_t *out_type)
{
    const eng_param_t *value = engine != NULL
        ? eng_attribute_read_parameter(engine, eng_attribute_find(engine, object, type)) : NULL;
    if (value == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    if (out_data != NULL) {
        *out_data = eng_param_value(engine, value)->data;
    }
    if (out_size != NULL) {
        *out_size = eng_param_value(engine, value)->size;
    }
    if (out_type != NULL) {
        *out_type = value->type;
    }
    return NMO_OK;
}

/*
 * CKBeObject::SetAttribute: a new attribute of a type the object's class may
 * have, with a parameter of the attribute's type when it has one.
 */
bool nmo_engine_object_set_attribute(nmo_engine_t *engine, nmo_object_id_t object, int32_t type)
{
    if (engine == NULL || type < 0 || eng_attribute_find(engine, object, type) != NULL) {
        return false;
    }
    if ((size_t)type >= engine->attributes.types.count ||
        !NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types)[type].present) {
        return false;
    }
    const eng_attribute_type_t *desc = &NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types)[type];
    nmo_class_id_t class_id = nmo_world_class(engine->world, object);
    if (class_id == 0) {
        return false;
    }
    if (desc->compatible_class_id > 0 &&
        !nmo_type_registry_is_class_derived_from(engine->types, class_id,
                                                 (uint32_t)desc->compatible_class_id)) {
        return false;
    }
    return attribute_add(engine, NULL, object, type, desc->parameter_type, NULL, 0) == NMO_OK;
}

static bool remove_attribute(nmo_engine_t *engine, eng_object_attributes_t *holder, size_t index,
                             bool check_survivors)
{
    eng_attribute_t removed = NMO_ARRAY_DATA(eng_attribute_t, &holder->items)[index];
    nmo_object_id_t owner = removed.object;
    if (removed.has_value && removed.parameter == 0 &&
        eng_defer_parameter_retirement(engine, removed.value.type, false) &&
        !eng_reserve_parameter_retirements(engine, 1)) return false;
    bool queued = check_survivors && removed.parameter != 0 && engine->lifecycle->should_defer_deletion(engine);
    if (queued && engine->lifecycle->destroy_objects(engine, &removed.parameter, 1, NULL) != NMO_OK) return false;
    if (queued) {
        holder = (eng_object_attributes_t *)nmo_world_storage_get_held(
            engine->world, owner, engine->attributes.object_cid);
        if (holder == NULL) return false;
        if (index >= holder->items.count || NMO_ARRAY_DATA(eng_attribute_t, &holder->items)[index].type != removed.type) {
            size_t found = SIZE_MAX;
            for (size_t i = 0; i < holder->items.count; i++) {
                if (NMO_ARRAY_DATA(eng_attribute_t, &holder->items)[i].type == removed.type) {
                    found = i;
                    break;
                }
            }
            if (found == SIZE_MAX) return false;
            index = found;
        }
        removed = NMO_ARRAY_DATA(eng_attribute_t, &holder->items)[index];
    }
    memmove(&NMO_ARRAY_DATA(eng_attribute_t, &holder->items)[index], &NMO_ARRAY_DATA(eng_attribute_t, &holder->items)[index + 1u],
            (holder->items.count - index - 1u) * sizeof(eng_attribute_t));
    holder->items.count--;
    engine->attributes.version++;
    if (removed.has_value && removed.parameter == 0) {
        eng_retire_parameter_storage(engine, removed.value.type, eng_param_value(engine, &removed.value)->data, eng_param_value(engine, &removed.value)->size,
                                     false);
    }
    if (check_survivors && removed.parameter != 0 && !queued) {
        if (engine->lifecycle->destroy_objects(engine, &removed.parameter, 1, NULL) != NMO_OK) {
            holder = (eng_object_attributes_t *)nmo_world_storage_get_held(
                engine->world, owner, engine->attributes.object_cid);
            if (holder != NULL && index <= holder->items.count) {
                memmove(&NMO_ARRAY_DATA(eng_attribute_t, &holder->items)[index + 1u], &NMO_ARRAY_DATA(eng_attribute_t, &holder->items)[index],
                        (holder->items.count - index) * sizeof(eng_attribute_t));
                NMO_ARRAY_DATA(eng_attribute_t, &holder->items)[index] = removed;
                holder->items.count++;
                engine->attributes.version++;
            }
            return false;
        }
    } else if (check_survivors && removed.has_value && removed.parameter == 0) {
        engine->lifecycle->check_after_attribute_deletion(engine);
    }
    eng_storage_free(engine->world_allocator, removed.fields);
    eng_storage_free(engine->world_allocator, removed.field_types);
    return true;
}

bool nmo_engine_object_remove_attribute(nmo_engine_t *engine, nmo_object_id_t object,
                                        int32_t type)
{
    eng_object_attributes_t *holder =
        engine != NULL && object != 0 && engine->attributes.object_cid != 0
            ? (eng_object_attributes_t *)nmo_world_get_mut(engine->world, object, engine->attributes.object_cid)
            : NULL;
    if (holder == NULL) return false;
    for (size_t i = 0; i < holder->items.count; i++) {
        if (NMO_ARRAY_DATA(eng_attribute_t, &holder->items)[i].type == type) {
            return remove_attribute(engine, holder, i, true);
        }
    }
    return false;
}

void eng_retire_object_attributes(nmo_engine_t *engine, nmo_object_id_t object)
{
    if (engine == NULL || object == 0 || engine->attributes.object_cid == 0) return;
    for (;;) {
        eng_object_attributes_t *holder = (eng_object_attributes_t *)nmo_world_storage_get_held(
            engine->world, object, engine->attributes.object_cid);
        if (holder == NULL || holder->items.count == 0) break;
        remove_attribute(engine, holder, holder->items.count - 1u, false);
    }
}

nmo_object_id_t nmo_engine_attribute_holder(const nmo_engine_t *engine, int32_t type, int32_t index)
{
    if (engine == NULL || index < 0) return 0;
    eng_attr_iter_t it = eng_attr_iter_init(engine);
    for (const eng_attribute_t *attribute; (attribute = eng_attr_iter_next(&it)) != NULL;) {
        if (attribute->type == type && eng_in_scene(engine, attribute->object) && index-- == 0) {
            return attribute->object;
        }
    }
    return 0;
}

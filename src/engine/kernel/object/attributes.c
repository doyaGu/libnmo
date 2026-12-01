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

#include "../graph/block_util.h"
#include "engine/nmo_engine_attribute.h"

#include "format/nmo_chunk_api.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

#include <stdlib.h>
#include <string.h>

/* A parameter holding a value of `type`: zeroes, or the saved state's bytes (of `module`) when given. */
static bool attribute_value_init(nmo_engine_t *engine, const eng_module_t *module,
                                 eng_param_t *value, nmo_guid_t type,
                                 const nmo_parameter_state_t *state)
{
    memset(value, 0, sizeof(*value));
    eng_param_value(engine, value)->allocator = engine->region_storage;
    value->kind = ENG_PARAM_PLAIN;
    value->type = type;
    value->type_desc = nmo_type_registry_find_by_guid(engine->types, type);
    value->source = -1;
    value->operation = -1;
    if (nmo_guid_equals(type, CKPGUID_2DCURVE)) {
        return eng_curve_value(eng_param_value(engine, value)->allocator, state, &eng_param_value(engine, value)->data, &eng_param_value(engine, value)->size);
    }
    if (state != NULL) {
        return eng_parameter_state_bytes(eng_param_value(engine, value)->allocator, module, 0, state,
                                         value->type_desc != NULL ? value->type_desc->size : 0u,
                                         &eng_param_value(engine, value)->data, &eng_param_value(engine, value)->size);
    }
    size_t size = eng_type_size(engine, type);
    eng_param_value(engine, value)->data = size > 0 ? eng_storage_calloc(eng_param_value(engine, value)->allocator, 1, size) : NULL;
    eng_param_value(engine, value)->size = eng_param_value(engine, value)->data != NULL ? (uint32_t)size : 0u;
    return size == 0 || eng_param_value(engine, value)->data != NULL;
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
    eng_attribute_t *attribute = NULL;
    if (!ENG_RUNTIME_PUSH(engine, engine->attributes.values, attribute)) {
        return NMO_ERR_NOMEM;
    }
    attribute->object = object;
    attribute->type = type;
    attribute->parameter = parameter;
    attribute->fields = NULL;
    attribute->field_count = 0;
    attribute->has_value = parameter != 0 || !nmo_guid_is_null(value_type);
    if (parameter == 0 && attribute->has_value &&
        !attribute_value_init(engine, module, &attribute->value, value_type, state)) {
        engine->attributes.values.count--;
        return NMO_ERR_NOMEM;
    }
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
        const eng_attribute_type_t *type = &engine->attributes.types.data[i];
        if (!type->present && slot == engine->attributes.types.count) slot = i;
        if (type->present && type->name != NULL && strcmp(type->name, name) == 0) return (int32_t)i;
    }
    char *copy = eng_storage_strdup(engine->region_storage, name);
    if (copy == NULL) return -1;
    eng_attribute_type_t *type = NULL;
    if (slot == engine->attributes.types.count && !ENG_RUNTIME_PUSH(engine, engine->attributes.types, type)) {
        eng_storage_free(engine->region_storage, copy);
        return -1;
    }
    type = &engine->attributes.types.data[slot];
    eng_storage_free(engine->region_storage, type->name);
    *type = (eng_attribute_type_t){.present = true, .flags = CK_ATTRIBUT_USER, .name = copy,
        .parameter_type = saved->parameter_guid, .compatible_class_id = compatible};
    return (int32_t)slot;
}

static nmo_status_t apply_legacy_attribute_chunk(nmo_engine_t *engine, const eng_module_t *module,
                                                eng_saved_refs_t refs, eng_attribute_t *attribute,
                                                const nmo_chunk_t *chunk, nmo_object_id_t parameter)
{
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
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
        const eng_attribute_type_t *registered = &engine->attributes.types.data[type];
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
            existing = &engine->attributes.values.data[engine->attributes.values.count - 1u];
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
            nmo_status_t status = eng_load_object_attributes(engine, &engine->modules.data[range->module],
                                                             it.ids[i], be, ENG_SAVED_REFS_LIVE);
            if (status != NMO_OK) return status;
        }
    }
    return NMO_OK;
}

void eng_notify_attribute_deletions(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->attributes.values.count; i++) {
        const eng_attribute_t *attr = &engine->attributes.values.data[i];
        if (attr->has_value && attr->parameter == 0) {
            eng_notify_value_delete(engine, attr->value.type, eng_param_value(engine, &attr->value)->data, eng_param_value(engine, &attr->value)->size);
        }
    }
}

void eng_free_attributes(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->attributes.values.count; i++) {
        eng_param_release_data(engine, &engine->attributes.values.data[i].value);
        eng_storage_free(engine->region_storage, engine->attributes.values.data[i].fields);
    }
    eng_storage_free(engine->region_storage, engine->attributes.values.data);
    for (size_t i = 0; i < engine->attributes.types.count; i++) {
        eng_storage_free(engine->region_storage, engine->attributes.types.data[i].name);
    }
    eng_storage_free(engine->region_storage, engine->attributes.types.data);
}

eng_attribute_t *eng_attribute_find(const nmo_engine_t *engine, nmo_object_id_t object,
                                    int32_t type)
{
    for (size_t i = 0; i < engine->attributes.values.count; i++) {
        eng_attribute_t *attribute = &engine->attributes.values.data[i];
        if (attribute->object == object && attribute->type == type) {
            return attribute;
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

static void copy_attribute_value(nmo_engine_t *engine, size_t from)
{
    eng_attribute_t *original = &engine->attributes.values.data[from];
    eng_attribute_t *copy = &engine->attributes.values.data[engine->attributes.values.count - 1u];
    eng_param_t *source = eng_attribute_parameter(engine, original);
    if (source != NULL && copy->has_value && copy->parameter == 0) {
        eng_param_copy(engine, &copy->value, source, false);
    }
    if (original->fields != NULL) {
        copy->fields = eng_storage_calloc(engine->region_storage, original->field_count, sizeof(*copy->fields));
        if (copy->fields != NULL) {
            memcpy(copy->fields, original->fields, original->field_count * sizeof(*copy->fields));
            copy->field_count = original->field_count;
        }
    }
}

/* CKCopyAllAttributes stops at the first duplicate or refused type. */
void eng_merge_attributes(nmo_engine_t *engine, nmo_object_id_t from, nmo_object_id_t to)
{
    if (from == 0 || to == 0 || from == to) return;
    size_t count = engine->attributes.values.count;
    for (size_t i = 0; i < count; i++) {
        const eng_attribute_t *attribute = &engine->attributes.values.data[i];
        if (attribute->object != from) continue;
        if (!nmo_engine_object_set_attribute(engine, to, attribute->type)) return;
        copy_attribute_value(engine, i);
    }
}

/*
 * CKBeObject::Copy at run time: `to` has `from`'s attributes, with the values
 * the engine has for them now, in place of the ones it was loaded with.
 */
static bool remove_attribute(nmo_engine_t *engine, eng_attribute_t *attribute, bool check_survivors);

void eng_copy_attributes(nmo_engine_t *engine, nmo_object_id_t from, nmo_object_id_t to,
                          const nmo_object_id_t *originals, const nmo_object_id_t *copies, size_t copy_count)
{
    if (from == to) {
        return;
    }
    for (size_t i = 0; i < engine->attributes.values.count;) {
        if (engine->attributes.values.data[i].object == to) {
            if (!remove_attribute(engine, &engine->attributes.values.data[i], false)) return;
        } else {
            i++;
        }
    }
    size_t count = engine->attributes.values.count;
    for (size_t i = 0; i < count; i++) {
        const eng_attribute_t *original = &engine->attributes.values.data[i];
        if (original->object != from) {
            continue;
        }
        int32_t type = original->type;
        eng_param_t *value = eng_attribute_parameter(engine, &engine->attributes.values.data[i]);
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
        copy_attribute_value(engine, i);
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
        *out = eng_param_read_int(engine, &engine->params.data[param]);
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
        const eng_param_t *p = &engine->params.data[param];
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
                 eng_parameter_state_bytes(NULL, module, state_holder, state, out_size, &bytes, &count) &&
                 count >= out_size;
    if (found) {
        memcpy(out, bytes, out_size);
    }
    free(bytes);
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
        !engine->attributes.types.data[type].present) {
        return false;
    }
    const eng_attribute_type_t *desc = &engine->attributes.types.data[type];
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

static bool remove_attribute(nmo_engine_t *engine, eng_attribute_t *attribute, bool check_survivors)
{
    eng_attribute_t removed = *attribute;
    if (removed.has_value && removed.parameter == 0 &&
        eng_defer_parameter_retirement(engine, removed.value.type, false) &&
        !eng_reserve_parameter_retirements(engine, 1)) return false;
    bool queued = check_survivors && removed.parameter != 0 && engine->lifecycle->should_defer_deletion(engine);
    if (queued && engine->lifecycle->destroy_objects(engine, &removed.parameter, 1, NULL) != NMO_OK) return false;
    size_t index = (size_t)(attribute - engine->attributes.values.data);
    memmove(attribute, attribute + 1,
            (engine->attributes.values.count - index - 1u) * sizeof(eng_attribute_t));
    engine->attributes.values.count--;
    if (removed.has_value && removed.parameter == 0) {
        eng_retire_parameter_storage(engine, removed.value.type, eng_param_value(engine, &removed.value)->data, eng_param_value(engine, &removed.value)->size,
                                     false);
    }
    if (check_survivors && removed.parameter != 0 && !queued) {
        if (engine->lifecycle->destroy_objects(engine, &removed.parameter, 1, NULL) != NMO_OK) {
            memmove(attribute + 1, attribute,
                    (engine->attributes.values.count - index) * sizeof(eng_attribute_t));
            *attribute = removed;
            engine->attributes.values.count++;
            return false;
        }
    } else if (check_survivors && removed.has_value && removed.parameter == 0) {
        engine->lifecycle->check_after_attribute_deletion(engine);
    }
    eng_storage_free(engine->region_storage, removed.fields);
    return true;
}

bool nmo_engine_object_remove_attribute(nmo_engine_t *engine, nmo_object_id_t object,
                                        int32_t type)
{
    eng_attribute_t *attribute = engine != NULL ? eng_attribute_find(engine, object, type) : NULL;
    if (attribute == NULL) return false;
    return remove_attribute(engine, attribute, true);
}

void eng_retire_object_attributes(nmo_engine_t *engine, nmo_object_id_t object)
{
    for (size_t i = engine->attributes.values.count; i > 0; i--) {
        eng_attribute_t *attr = &engine->attributes.values.data[i - 1];
        if (attr->object == object) remove_attribute(engine, attr, false);
    }
}

nmo_object_id_t nmo_engine_attribute_holder(const nmo_engine_t *engine, int32_t type, int32_t index)
{
    for (size_t i = 0; engine != NULL && index >= 0 && i < engine->attributes.values.count; i++) {
        const eng_attribute_t *attribute = &engine->attributes.values.data[i];
        if (attribute->type == type && eng_in_scene(engine, attribute->object) && index-- == 0) {
            return attribute->object;
        }
    }
    return 0;
}

void nmo_engine_block_read_attribute(nmo_engine_block_t *block, nmo_object_id_t object,
    int32_t type, int output)
{
    if (block == NULL) return;
    nmo_engine_t *engine = block->engine;
    eng_param_t *value = eng_attribute_parameter(engine, eng_attribute_find(engine, object, type));
    eng_param_t *destination = block_output(block, output);
    if (destination != NULL && value != NULL) eng_param_copy(engine, destination, value, false);
}

void nmo_engine_block_write_attribute(nmo_engine_block_t *block, nmo_object_id_t object,
    int32_t type, int input)
{
    if (block == NULL) return;
    nmo_engine_t *engine = block->engine;
    nmo_engine_object_set_attribute(engine, object, type);
    eng_param_t *value = eng_attribute_parameter(engine, eng_attribute_find(engine, object, type));
    if (value == NULL) return;
    eng_param_t *source = input_source(block, input, false);
    if (source != NULL) eng_param_copy(engine, value, source, true);
}

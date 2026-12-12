/* CK structures either reference member parameters by ID or hold a CKStructSaver
 * tuple. Keep the former identities and store edited tuples as owned value bytes
 * so publication, copies and checkpoints use the normal parameter paths. */
#include "block_util.h"
#include "format/nmo_chunk.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_param_guids.h"
#include "object/nmo_manager_guids.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/nmo_object_enum_defs.h"

#include <string.h>

static size_t member_count(const nmo_type_descriptor_t *type)
{
    if (!type || !(type->engine.parameter_flags & CKPARAMETERTYPE_STRUCT) ||
        !type->engine.members || type->engine.member_count > UINT32_MAX / sizeof(nmo_object_id_t)) return 0;
    return type->engine.member_count;
}

bool eng_is_packed_struct(const nmo_type_descriptor_t *type, const uint8_t *data, uint32_t size)
{
    /* nmo_chunk_serialize writes version and length before the first section.
     * A plug-in can also supply opaque bytes larger than the ID array. */
    size_t count = member_count(type);
    if (!data || !count || size <= count * sizeof(nmo_object_id_t) || size < 3 * sizeof(uint32_t))
        return false;
    uint32_t section;
    memcpy(&section, data + 2 * sizeof(uint32_t), sizeof(section));
    return section == CK_PARAM_STRUCT_ID;
}

nmo_guid_t nmo_engine_block_struct_member_type(const nmo_engine_block_t *block,
                                                nmo_guid_t type, uint32_t member)
{
    const nmo_type_descriptor_t *desc = block
        ? nmo_type_registry_find_by_guid(block->engine->types, type) : NULL;
    return member < member_count(desc) ? desc->engine.members[member].type : NMO_GUID_NULL;
}

static bool has_member_ids(const eng_value_t *value, size_t count)
{
    if (!value->data || value->size != count * sizeof(nmo_object_id_t)) return false;
    for (uint32_t i = 0; i < value->size; ++i) if (value->data[i]) return true;
    return false;
}

static nmo_object_id_t map_member(void *user, nmo_object_id_t id)
{
    return eng_module_id(user, id);
}

static nmo_status_t read_tuple(const nmo_engine_t *engine, const eng_param_t *param, nmo_arena_t *arena,
                               nmo_parameter_struct_member_t **fields)
{
    const eng_value_t *value = eng_param_value(engine, param);
    const size_t count = member_count(param->type_desc);
    nmo_parameter_state_t state = {.type_guid = param->type, .mode = CKPARAM_MODE_SUBCHUNK};
    if (eng_is_packed_struct(param->type_desc, value->data, value->size)) {
        NMO_RETURN_IF_ERROR(nmo_chunk_deserialize(value->data, value->size, arena, &state.subchunk));
    } else {
        const eng_module_t *module = NULL;
        nmo_object_id_t holder;
        const nmo_parameter_state_t *saved = eng_parameter_saved_state(engine, param->id, &module, &holder);
        if (!saved || !nmo_guid_equals(saved->type_guid, param->type) ||
            saved->mode != CKPARAM_MODE_SUBCHUNK || !saved->subchunk) return NMO_ERR_NOT_FOUND;
        state.subchunk = nmo_chunk_clone(saved->subchunk, arena);
        if (!state.subchunk) return NMO_ERR_NOMEM;
        if (!holder && module)
            NMO_RETURN_IF_ERROR(nmo_parameter_remap_subchunk(&state, arena, map_member, (void *)module));
    }
    size_t actual;
    NMO_RETURN_IF_ERROR(nmo_parameter_read_struct(&state, arena, fields, &actual));
    if (actual != count) return NMO_ERR_VALIDATION_FAILED;
    for (size_t i = 0; i < count; ++i) {
        if (!nmo_guid_equals((*fields)[i].type_guid, param->type_desc->engine.members[i].type))
            return NMO_ERR_VALIDATION_FAILED;
    }
    return NMO_OK;
}

nmo_guid_t eng_type_value_guid(const nmo_engine_t *engine, const void *data, size_t size)
{
    uint32_t id;
    if (!data || size < sizeof(id)) return NMO_GUID_NULL;
    memcpy(&id, data, sizeof(id));
    const nmo_type_descriptor_t *desc = id <= INT32_MAX
        ? nmo_type_registry_get_by_id(engine->types, (nmo_type_id_t)id) : NULL;
    return desc ? desc->guid : NMO_GUID_NULL;
}

static const void *field_data(const nmo_engine_t *engine,
                              const nmo_parameter_struct_member_t *field,
                              size_t *size, uint32_t *word)
{
    *size = sizeof(uint32_t);
    if (field->mode == CKPARAM_MODE_OBJECT) return &field->object_id;
    if (field->mode == CKPARAM_MODE_MANAGER) return &field->manager_value;
    if (nmo_guid_equals(field->type_guid, CKPGUID_PARAMETERTYPE) &&
        field->buffer_size == sizeof(nmo_guid_t) && field->buffer_data) {
        nmo_guid_t guid;
        memcpy(&guid, field->buffer_data, sizeof(guid));
        const nmo_type_descriptor_t *desc = nmo_type_registry_find_by_guid(engine->types, guid);
        *word = desc ? (uint32_t)desc->id : UINT32_MAX;
        return word;
    }
    *size = field->buffer_size;
    return field->buffer_data;
}

nmo_status_t eng_read_struct_words(nmo_engine_t *engine, const eng_param_t *source,
                                   int32_t *fields, uint32_t count, bool *handled)
{
    const size_t members = member_count(source->type_desc);
    *handled = members && !has_member_ids(eng_param_value(engine, source), members);
    if (!*handled) return NMO_OK;
    nmo_arena_t *arena = nmo_arena_create(engine->host_allocator, 4096);
    if (!arena) return NMO_ERR_NOMEM;
    nmo_parameter_struct_member_t *tuple = NULL;
    nmo_status_t status = read_tuple(engine, source, arena, &tuple);
    if (status == NMO_OK) {
        for (uint32_t i = 0; i < count && i < members; ++i) {
            size_t size;
            uint32_t word;
            const void *data = field_data(engine, &tuple[i], &size, &word);
            if (data && size >= sizeof(*fields)) memcpy(&fields[i], data, sizeof(*fields));
        }
    }
    nmo_arena_destroy(arena);
    return status;
}

static nmo_status_t snapshot_struct(const nmo_engine_t *engine, nmo_object_id_t owner,
                                    const nmo_type_descriptor_t *type, const uint8_t *data,
                                    uint32_t size, nmo_arena_t *arena, nmo_chunk_t **chunk,
                                    unsigned depth);

/* The disk representation of a member is independent of the live value's
 * storage. Never evaluate an operation while exporting a snapshot. */
static nmo_status_t snapshot_field(const nmo_engine_t *engine, nmo_arena_t *arena,
                                   nmo_parameter_struct_member_t *field,
                                   const eng_param_t *source, unsigned depth)
{
    const nmo_type_descriptor_t *type =
        nmo_type_registry_find_by_guid(engine->types, field->type_guid);
    const eng_value_t *value = eng_param_value(engine, source);
    if (member_count(type)) {
        nmo_chunk_t *nested = NULL;
        nmo_status_t rc = snapshot_struct(engine, source->id, type, value->data,
                                           value->size, arena, &nested, depth + 1);
        if (rc == NMO_ERR_NOT_FOUND) return NMO_OK;
        if (rc != NMO_OK) return rc;
        field->mode = CKPARAM_MODE_SUBCHUNK;
        field->subchunk = nested;
    } else if (nmo_guid_equals(field->type_guid, CKPGUID_PARAMETERTYPE)) {
        nmo_guid_t *guid = nmo_arena_alloc(arena, sizeof(*guid), _Alignof(nmo_guid_t));
        if (!guid) return NMO_ERR_NOMEM;
        *guid = eng_type_value_guid(engine, value->data, value->size);
        field->mode = CKPARAM_MODE_BUFFER;
        field->buffer_data = guid;
        field->buffer_size = sizeof(*guid);
    } else if (value->size == sizeof(uint32_t) &&
               (nmo_guid_equals(field->type_guid, CKPGUID_MESSAGE) ||
                nmo_guid_equals(field->type_guid, CKPGUID_ATTRIBUTE))) {
        field->mode = CKPARAM_MODE_MANAGER;
        field->manager_guid = nmo_guid_equals(field->type_guid, CKPGUID_MESSAGE)
            ? NMO_MANAGER_GUID_MESSAGE : NMO_MANAGER_GUID_ATTRIBUTE;
        memcpy(&field->manager_value, value->data, sizeof(field->manager_value));
    } else if (type && type->object_class_id && value->size == sizeof(field->object_id)) {
        field->mode = CKPARAM_MODE_OBJECT;
        memcpy(&field->object_id, value->data, value->size);
    } else if (field->mode == CKPARAM_MODE_MANAGER && value->size == sizeof(field->manager_value)) {
        memcpy(&field->manager_value, value->data, value->size);
    } else {
        /* Another input operation may overwrite or resize this source. */
        void *bytes = value->size ? nmo_arena_alloc(arena, value->size, _Alignof(uint32_t)) : NULL;
        if (value->size && !bytes) return NMO_ERR_NOMEM;
        if (value->size) memcpy(bytes, value->data, value->size);
        field->mode = CKPARAM_MODE_BUFFER;
        field->buffer_data = bytes;
        field->buffer_size = value->size;
    }
    return NMO_OK;
}

static nmo_status_t snapshot_struct(const nmo_engine_t *engine, nmo_object_id_t owner,
                                    const nmo_type_descriptor_t *type, const uint8_t *data,
                                    uint32_t size, nmo_arena_t *arena, nmo_chunk_t **chunk,
                                    unsigned depth)
{
    const size_t count = member_count(type);
    if (!count) return NMO_ERR_NOT_FOUND;
    if (depth > 32) return NMO_ERR_LIMIT_EXCEEDED;
    if (eng_is_packed_struct(type, data, size))
        return nmo_chunk_deserialize(data, size, arena, chunk);

    const eng_value_t raw = {.data = (uint8_t *)data, .size = size};
    nmo_parameter_struct_member_t *fields = NULL;
    if (has_member_ids(&raw, count)) {
        if (count > SIZE_MAX / sizeof(*fields)) return NMO_ERR_LIMIT_EXCEEDED;
        fields = nmo_arena_alloc(arena, count * sizeof(*fields),
                                 _Alignof(nmo_parameter_struct_member_t));
        if (!fields) return NMO_ERR_NOMEM;
        const eng_module_t *module = owner ? eng_module_of(engine, owner, NULL) : NULL;
        for (size_t i = 0; i < count; ++i) {
            fields[i] = (nmo_parameter_struct_member_t){
                .type_guid = type->engine.members[i].type, .mode = CKPARAM_MODE_NONE};
            nmo_object_id_t local;
            memcpy(&local, data + i * sizeof(local), sizeof(local));
            if (!local) continue;
            const eng_param_t *member = eng_live_value_parameter(engine, eng_module_id(module, local));
            if (!member || !nmo_guid_equals(member->type, fields[i].type_guid))
                return NMO_ERR_VALIDATION_FAILED;
            NMO_RETURN_IF_ERROR(snapshot_field(engine, arena, &fields[i], member, depth));
        }
    } else {
        /* Untouched top-level tuples are already projected by the caller.
         * Attribute snapshots can carry a more specific set of field GUIDs. */
        if (!depth) return NMO_ERR_NOT_FOUND;
        const eng_param_t *source = owner ? eng_live_value_parameter(engine, owner) : NULL;
        if (!source || !nmo_guid_equals(type->guid, source->type)) return NMO_ERR_NOT_FOUND;
        NMO_RETURN_IF_ERROR(read_tuple(engine, source, arena, &fields));
    }
    nmo_parameter_state_t state = {0};
    NMO_RETURN_IF_ERROR(nmo_parameter_set_struct(&state, arena, type->guid, fields, count));
    *chunk = state.subchunk;
    return NMO_OK;
}

nmo_status_t eng_struct_snapshot(const nmo_engine_t *engine, nmo_object_id_t owner,
                                 const nmo_type_descriptor_t *type, const uint8_t *data,
                                 uint32_t size, nmo_arena_t *arena, nmo_chunk_t **chunk)
{
    return snapshot_struct(engine, owner, type, data, size, arena, chunk, 0);
}

static nmo_status_t transfer_tuple(nmo_engine_block_t *block, eng_param_t *param,
                                   bool pack, nmo_arena_t *arena)
{
    nmo_engine_t *engine = block->engine;
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[block->node];
    const size_t count = member_count(param->type_desc);
    nmo_parameter_struct_member_t *fields = NULL;
    nmo_status_t rc = read_tuple(engine, param, arena, &fields);
    if (rc == NMO_ERR_NOT_FOUND) {
        if (!pack) return NMO_OK;
        if (count > SIZE_MAX / sizeof(*fields)) return NMO_ERR_LIMIT_EXCEEDED;
        fields = nmo_arena_alloc(arena, count * sizeof(*fields), _Alignof(nmo_parameter_struct_member_t));
        if (!fields) return NMO_ERR_NOMEM;
        for (size_t i = 0; i < count; ++i)
            fields[i] = (nmo_parameter_struct_member_t){.type_guid = param->type_desc->engine.members[i].type,
                                                        .mode = CKPARAM_MODE_NONE};
    } else if (rc != NMO_OK) return rc;

    bool changed = false;
    for (size_t i = 0; i < count; ++i) {
        if (pack) {
            eng_param_t *pin = eng_node_param(engine, node->first_pin, node->pin_count, (int)i);
            eng_param_t *source = eng_param_real_source(engine, pin);
            if (!source) continue;
            const eng_param_t dest = {.type = fields[i].type_guid,
                .type_desc = nmo_type_registry_find_by_guid(engine->types, fields[i].type_guid)};
            if (!eng_types_compatible(engine, &dest, source)) continue;
            eng_param_update(engine, source);
            if (engine->failed) return NMO_ERR_INVALID_STATE;
            NMO_RETURN_IF_ERROR(snapshot_field(engine, arena, &fields[i], source, 0));
            changed = true;
        } else {
            eng_param_t *out = eng_node_param(engine, node->first_pout, node->pout_count, (int)i);
            if (!out || !nmo_guid_equals(out->type, fields[i].type_guid)) continue;
            size_t size;
            uint32_t word;
            const void *data = field_data(engine, &fields[i], &size, &word);
            if (fields[i].mode == CKPARAM_MODE_SUBCHUNK && member_count(out->type_desc)) {
                void *nested = NULL;
                NMO_RETURN_IF_ERROR(nmo_chunk_serialize(fields[i].subchunk, &nested, &size, arena));
                data = nested;
            }
            if (data && size) NMO_RETURN_IF_ERROR(eng_param_write(engine, out, data, size));
        }
    }
    if (!changed) return NMO_OK;
    nmo_parameter_state_t state = {0};
    NMO_RETURN_IF_ERROR(nmo_parameter_set_struct(&state, arena, param->type, fields, count));
    void *bytes = NULL;
    size_t size;
    NMO_RETURN_IF_ERROR(nmo_chunk_serialize(state.subchunk, &bytes, &size, arena));
    return eng_param_write(engine, param, bytes, size);
}

static nmo_status_t transfer_members(nmo_engine_block_t *block, eng_param_t *param, bool pack)
{
    nmo_engine_t *engine = block->engine;
    if (!param) return NMO_OK;
    size_t count = member_count(param->type_desc);
    if (!count) return NMO_ERR_NOT_SUPPORTED;
    const eng_value_t *value = eng_param_value(engine, param);
    if (!has_member_ids(value, count)) {
        nmo_arena_t *arena = nmo_arena_create(engine->host_allocator, 4096);
        if (!arena) return NMO_ERR_NOMEM;
        nmo_status_t rc = transfer_tuple(block, param, pack, arena);
        nmo_arena_destroy(arena);
        return rc;
    }
    const nmo_object_id_t holder = param->id;
    const nmo_type_engine_member_t *members = param->type_desc->engine.members;
    const eng_module_t *module = eng_module_of(engine, holder, NULL);
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[block->node];
    /* Loading a member can relocate engine->params. Keep only IDs and indexes
     * across that call and reacquire both sides before copying. */
    for (size_t i = 0; i < count; ++i) {
        param = eng_live_value_parameter(engine, holder);
        if (!param) return NMO_ERR_NOT_FOUND;
        value = eng_param_value(engine, param);
        if (value->size != count * sizeof(nmo_object_id_t)) return NMO_ERR_INVALID_STATE;
        nmo_object_id_t local;
        memcpy(&local, value->data + i * sizeof(local), sizeof(local));
        nmo_object_id_t id = eng_module_id(module, local);
        if (!id || id == holder) continue;
        if (!eng_live_value_parameter(engine, id)) {
            nmo_status_t rc = eng_load_parameter_object(engine, id);
            if (rc == NMO_ERR_NOT_FOUND) continue;
            if (rc != NMO_OK) return rc;
        }
        eng_param_t *field = eng_live_value_parameter(engine, id);
        eng_param_t *other = pack
            ? eng_param_real_source(engine, eng_node_param(engine, node->first_pin, node->pin_count, (int)i))
            : eng_node_param(engine, node->first_pout, node->pout_count, (int)i);
        if (!other || !field || !nmo_guid_equals(field->type, members[i].type)) continue;
        nmo_status_t rc = eng_param_copy(engine, pack ? field : other, pack ? other : field, true);
        if (rc != NMO_OK && rc != NMO_ERR_NOT_SUPPORTED) return rc;
    }
    return NMO_OK;
}

nmo_status_t nmo_engine_block_pack_struct(nmo_engine_block_t *block, int output)
{
    if (!block) return NMO_ERR_INVALID_ARGUMENT;
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &block->engine->nodes)[block->node];
    eng_param_t *param = eng_node_param(block->engine, node->first_pout, node->pout_count, output);
    return param ? transfer_members(block, param, true) : NMO_ERR_NOT_FOUND;
}

nmo_status_t nmo_engine_block_unpack_struct(nmo_engine_block_t *block, int input)
{
    if (!block) return NMO_ERR_INVALID_ARGUMENT;
    if (input < 0 || input >= nmo_engine_block_input_parameter_count(block))
        return NMO_ERR_NOT_FOUND;
    nmo_object_id_t id = nmo_engine_block_read_input_source(block, input);
    return transfer_members(block, eng_live_value_parameter(block->engine, id), false);
}

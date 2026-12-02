/**
 * @file virtools_loader.c
 * @brief Load Virtools data from JSON files into registries
 *
 * Uses yyjson for parsing.
 */

#include "extension/nmo_virtools_loader.h"
#include "extension/nmo_behavior_registry.h"
#include "type/nmo_type_system.h"
#include "type/nmo_dynamic_types.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_operation_system.h"
#include "extension/nmo_extension_registry.h"
#include "extension/nmo_extension_abi.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "core/nmo_guid.h"
#include "core/nmo_error.h"
#include "core/nmo_utils.h"
#include "core/nmo_arena.h"
#include "type/nmo_operations.h"

#include "yyjson.h"

#include <stdio.h>
#include <string.h>
#include "../platform/platform.h"

/* ============================================================================
 * Helpers
 * ============================================================================ */

/* yyjson flags are static const objects, so this cannot be a static
 * initializer in C. */
#define NMO_VIRTOOLS_JSON_READ_FLAGS YYJSON_READ_ALLOW_BOM

static nmo_guid_t read_guid(yyjson_val *arr) {
    if (!arr || !yyjson_is_arr(arr) || yyjson_arr_size(arr) != 2)
        return NMO_GUID_NULL;
    uint32_t d1 = (uint32_t)yyjson_get_uint(yyjson_arr_get(arr, 0));
    uint32_t d2 = (uint32_t)yyjson_get_uint(yyjson_arr_get(arr, 1));
    return nmo_guid_create(d1, d2);
}

static const char *get_str(yyjson_val *obj, const char *key) {
    yyjson_val *v = yyjson_obj_get(obj, key);
    return (v && yyjson_is_str(v)) ? yyjson_get_str(v) : NULL;
}

static int get_int(yyjson_val *obj, const char *key) {
    yyjson_val *v = yyjson_obj_get(obj, key);
    return (v && yyjson_is_int(v)) ? (int)yyjson_get_sint(v) : 0;
}

static uint32_t get_uint(yyjson_val *obj, const char *key) {
    yyjson_val *v = yyjson_obj_get(obj, key);
    return (v && yyjson_is_num(v)) ? (uint32_t)yyjson_get_uint(v) : 0;
}

static nmo_guid_t get_guid(yyjson_val *obj, const char *key) {
    return read_guid(yyjson_obj_get(obj, key));
}

static bool is_unbased_uint32_primitive_guid(nmo_guid_t guid) {
    return nmo_guid_equals(guid, CKPGUID_COPYDEPENDENCIES) ||
           nmo_guid_equals(guid, CKPGUID_DELETEDEPENDENCIES) ||
           nmo_guid_equals(guid, CKPGUID_REPLACEDEPENDENCIES) ||
           nmo_guid_equals(guid, CKPGUID_SAVEDEPENDENCIES) ||
           nmo_guid_equals(guid, CKPGUID_MESSAGE) ||
           nmo_guid_equals(guid, CKPGUID_ATTRIBUTE) ||
           nmo_guid_equals(guid, CKPGUID_OBJECTARRAY) ||
           nmo_guid_equals(guid, CKPGUID_2DCURVE);
}

/* ============================================================================
 * Parameter types
 * ============================================================================ */

static uint16_t category_from_str(const char *cat) {
    if (!cat) return NMO_TYPE_CATEGORY_SCALAR;
    if (strcmp(cat, "enum") == 0) return NMO_TYPE_CATEGORY_ENUM;
    if (strcmp(cat, "flags") == 0) return NMO_TYPE_CATEGORY_FLAGS;
    if (strcmp(cat, "struct") == 0) return NMO_TYPE_CATEGORY_STRUCT;
    if (strcmp(cat, "object_ref") == 0) return NMO_TYPE_CATEGORY_OBJECT_REF;
    return NMO_TYPE_CATEGORY_SCALAR;
}

static nmo_status_t register_enum_metadata(nmo_type_registry_t *registry, nmo_type_id_t tid, yyjson_val *values) {
    if (!values || !yyjson_is_arr(values)) NMO_RETURN_OK();
    size_t count = yyjson_arr_size(values);
    if (count == 0) NMO_RETURN_OK();

    /* Allocate descriptors on the stack for small enums, heap for large */
    nmo_enum_descriptor_t *descs = (nmo_enum_descriptor_t *)calloc(count, sizeof(*descs));
    if (!descs) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "Failed to allocate enum metadata descriptors");
    }

    size_t idx = 0;
    yyjson_val *item;
    yyjson_arr_iter iter;
    yyjson_arr_iter_init(values, &iter);
    while ((item = yyjson_arr_iter_next(&iter)) != NULL) {
        descs[idx].name = get_str(item, "name");
        descs[idx].value = get_int(item, "value");
        idx++;
    }

    nmo_specialized_metadata_t meta;
    memset(&meta, 0, sizeof(meta));
    meta.type_id = tid;
    meta.metadata_type = NMO_METADATA_TYPE_ENUM;
    meta.enum_meta.values = descs;
    meta.enum_meta.value_count = count;
    nmo_status_t status = nmo_type_registry_register_metadata(registry, &meta);
    free(descs);
    return status;
}

/* The engine's names for the values of an enum the library registered itself
   ("Equal" for CKEQUAL), which enum values are written with. A name the type
   already has, or one standing for another value, is left as it is. */
static void add_enum_value_aliases(nmo_type_registry_t *registry, nmo_guid_t guid, yyjson_val *values) {
    if (!values || !yyjson_is_arr(values)) return;

    yyjson_val *item;
    yyjson_arr_iter iter;
    yyjson_arr_iter_init(values, &iter);
    while ((item = yyjson_arr_iter_next(&iter)) != NULL) {
        const char *name = get_str(item, "name");
        if (name != NULL && name[0] != '\0') {
            (void)nmo_type_registry_add_enum_value_alias(
                registry, guid, name, get_int(item, "value"));
        }
    }
}

static nmo_status_t register_flags_metadata(nmo_type_registry_t *registry, nmo_type_id_t tid, yyjson_val *values) {
    if (!values || !yyjson_is_arr(values)) NMO_RETURN_OK();
    size_t count = yyjson_arr_size(values);
    if (count == 0) NMO_RETURN_OK();

    nmo_flags_descriptor_t *descs = (nmo_flags_descriptor_t *)calloc(count, sizeof(*descs));
    if (!descs) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "Failed to allocate flags metadata descriptors");
    }

    size_t idx = 0;
    yyjson_val *item;
    yyjson_arr_iter iter;
    yyjson_arr_iter_init(values, &iter);
    while ((item = yyjson_arr_iter_next(&iter)) != NULL) {
        descs[idx].name = get_str(item, "name");
        descs[idx].mask = (uint64_t)get_uint(item, "value");
        idx++;
    }

    nmo_specialized_metadata_t meta;
    memset(&meta, 0, sizeof(meta));
    meta.type_id = tid;
    meta.metadata_type = NMO_METADATA_TYPE_FLAGS;
    meta.flags_meta.bits = descs;
    meta.flags_meta.bit_count = count;
    nmo_status_t status = nmo_type_registry_register_metadata(registry, &meta);
    free(descs);
    return status;
}

static nmo_status_t register_struct_metadata(nmo_type_registry_t *registry, nmo_type_id_t tid, yyjson_val *members) {
    if (!members || !yyjson_is_arr(members)) NMO_RETURN_OK();
    size_t count = yyjson_arr_size(members);
    if (count == 0) NMO_RETURN_OK();

    nmo_struct_descriptor_t *descs = (nmo_struct_descriptor_t *)calloc(count, sizeof(*descs));
    if (!descs) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "Failed to allocate struct metadata descriptors");
    }

    size_t idx = 0;
    uint32_t offset = 0;
    yyjson_val *item;
    yyjson_arr_iter iter;
    yyjson_arr_iter_init(members, &iter);
    while ((item = yyjson_arr_iter_next(&iter)) != NULL) {
        descs[idx].name = get_str(item, "name");
        descs[idx].type_guid = get_guid(item, "type_guid");
        const nmo_type_descriptor_t *field_type =
            nmo_type_registry_find_by_guid(registry, descs[idx].type_guid);
        if (field_type) {
            uint32_t align = field_type->alignment > 0 ? field_type->alignment : 1u;
            offset = (uint32_t)nmo_align((size_t)offset, (size_t)align);
            descs[idx].offset = offset;
            descs[idx].size = field_type->size;
            offset += field_type->size;
        }
        idx++;
    }

    nmo_specialized_metadata_t meta;
    memset(&meta, 0, sizeof(meta));
    meta.type_id = tid;
    meta.metadata_type = NMO_METADATA_TYPE_STRUCT;
    meta.struct_meta.fields = descs;
    meta.struct_meta.field_count = count;
    nmo_status_t status = nmo_type_registry_register_metadata(registry, &meta);
    free(descs);
    return status;
}

/* What the engine's table records for a type: its DefaultSize, DerivedFrom,
   dwFlags and Saver_Manager, and the members it registered an enum, flags or
   structure with, in their order. */
static nmo_status_t set_engine_desc(nmo_type_registry_t *registry, nmo_type_id_t tid,
                                    yyjson_val *item) {
    nmo_type_engine_desc_t engine;
    memset(&engine, 0, sizeof(engine));
    engine.known = true;
    engine.default_size = get_uint(item, "size");
    engine.derived_from = get_guid(item, "derived_from");
    engine.parameter_flags = get_uint(item, "flags");
    engine.saver_manager = get_guid(item, "saver_manager");

    const char *cat = get_str(item, "category");
    const bool structure = cat != NULL && strcmp(cat, "struct") == 0;
    const bool listed = structure || (cat != NULL && (strcmp(cat, "enum") == 0 ||
                                                      strcmp(cat, "flags") == 0));
    yyjson_val *list = listed ? yyjson_obj_get(item, structure ? "members" : "values") : NULL;
    const size_t count = (list && yyjson_is_arr(list)) ? yyjson_arr_size(list) : 0;
    nmo_type_engine_member_t *members = NULL;
    if (count > 0) {
        members = (nmo_type_engine_member_t *)calloc(count, sizeof(*members));
        if (!members) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "Failed to allocate the engine's members");
        }
        size_t idx = 0;
        yyjson_val *member;
        yyjson_arr_iter iter;
        yyjson_arr_iter_init(list, &iter);
        while ((member = yyjson_arr_iter_next(&iter)) != NULL) {
            members[idx].name = get_str(member, "name");
            if (structure) {
                members[idx].type = get_guid(member, "type_guid");
            } else {
                members[idx].value = (int32_t)get_int(member, "value");
            }
            idx++;
        }
        engine.members = members;
        engine.member_count = count;
    }

    nmo_status_t status = nmo_type_registry_set_engine_desc(registry, tid, &engine);
    free(members);
    return status;
}

/* The JSON file at a UTF-8 path, as yyjson_read_file would read it */
static yyjson_doc *virtools_read_json(const char *path, yyjson_read_err *err) {
    FILE *file = nmo_platform_fopen(path, "rb");
    if (file == NULL) {
        err->code = YYJSON_READ_ERROR_FILE_OPEN;
        err->msg = "file opening failed";
        err->pos = 0;
        return NULL;
    }
    yyjson_doc *doc = yyjson_read_fp(file, NMO_VIRTOOLS_JSON_READ_FLAGS, NULL, err);
    fclose(file);
    return doc;
}

static yyjson_doc *virtools_open_json(
    const char *path,
    nmo_status_t *out_status,
    bool *out_missing)
{
    if (out_missing) {
        *out_missing = false;
    }
    yyjson_read_err err;
    yyjson_doc *doc = virtools_read_json(path, &err);
    if (!doc) {
        if (err.code == YYJSON_READ_ERROR_FILE_OPEN) {
            if (out_missing) {
                *out_missing = true;
            }
            if (out_status) {
                *out_status = NMO_ERR_NOT_FOUND;
            }
        } else if (out_status) {
            *out_status = NMO_ERR_CANT_READ_FILE;
        }
        return NULL;
    }
    if (out_status) {
        *out_status = NMO_OK;
    }
    return doc;
}

static nmo_status_t load_param_types_internal(
    nmo_type_registry_t *registry,
    const char *path,
    bool *out_missing,
    bool *out_mismatched)
{
    if (out_missing) {
        *out_missing = false;
    }
    if (out_mismatched) {
        *out_mismatched = false;
    }
    if (!registry || !path)
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "null arg");

    nmo_status_t open_status = NMO_OK;
    yyjson_doc *doc = virtools_open_json(path, &open_status, out_missing);
    if (!doc)
        NMO_RETURN_ERROR(open_status == NMO_ERR_NOT_FOUND ? NMO_ERR_NOT_FOUND : NMO_ERR_CANT_READ_FILE,
                         NMO_SEVERITY_ERROR, "failed to read %s", path);

    yyjson_val *root = yyjson_doc_get_root(doc);
    if (!yyjson_is_arr(root)) {
        yyjson_doc_free(doc);
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "expected JSON array");
    }

    size_t seen = yyjson_arr_size(root);
    size_t valid = 0;

    yyjson_val *item;
    yyjson_arr_iter iter;
    yyjson_arr_iter_init(root, &iter);
    while ((item = yyjson_arr_iter_next(&iter)) != NULL) {
        nmo_guid_t guid = get_guid(item, "guid");
        if (nmo_guid_is_null(guid)) continue;
        valid++;

        /* A type the library registered itself keeps its definition, but not
           its place in the derivation tree, which only the engine's table has:
           every enum and flags type derives from Integer there. */
        const nmo_type_id_t existing_id = nmo_type_registry_guid_to_type_id(registry, guid);
        if (existing_id != NMO_TYPE_ID_INVALID) {
            nmo_type_descriptor_t *existing =
                (nmo_type_descriptor_t *)nmo_type_registry_find_by_guid(registry, guid);
            const nmo_guid_t derived_from = get_guid(item, "derived_from");
            /* Nor the engine's name for a class ("3D Entity" for CK3dEntity),
               which class id values are written with. */
            /* Nor, for the other types, the engine's name ("Integer" for int), by which
               scripts name them; a name another type has already stays that type's. */
            const char *engine_name = get_str(item, "name");
            if (existing != NULL && engine_name != NULL && engine_name[0] != '\0' &&
                (existing->name == NULL || strcmp(engine_name, existing->name) != 0) &&
                (existing->class_id != 0 ||
                 nmo_type_registry_find_by_name(registry, engine_name) == NULL)) {
                (void)nmo_type_registry_add_name_alias(registry, existing_id, engine_name);
            }
            const char *cat = get_str(item, "category");
            if (existing != NULL && (existing->category & NMO_TYPE_CATEGORY_ENUM) &&
                cat != NULL && strcmp(cat, "enum") == 0) {
                add_enum_value_aliases(registry, guid, yyjson_obj_get(item, "values"));
            }
            if (existing != NULL && nmo_guid_is_null(existing->base_type) &&
                !nmo_guid_is_null(derived_from) &&
                !nmo_guid_equals(derived_from, existing->guid) &&
                nmo_type_registry_guid_to_type_id(registry, derived_from) != NMO_TYPE_ID_INVALID) {
                existing->base_type = derived_from;
            }
            nmo_status_t engine_status = set_engine_desc(registry, existing_id, item);
            if (engine_status != NMO_OK) {
                yyjson_doc_free(doc);
                return engine_status;
            }
            continue;
        }

        nmo_type_descriptor_t desc;
        memset(&desc, 0, sizeof(desc));
        desc.guid = guid;
        desc.name = get_str(item, "name");
        char generated_name[64];
        if (!desc.name || desc.name[0] == '\0') {
            snprintf(generated_name, sizeof(generated_name),
                     "Virtools Type 0x%08X-0x%08X", guid.d1, guid.d2);
            desc.name = generated_name;
        }
        desc.size = get_uint(item, "size");
        desc.category = category_from_str(get_str(item, "category"));
        desc.class_id = get_uint(item, "class_id");
        desc.base_type = get_guid(item, "derived_from");
        desc.valid = true;

        if (nmo_guid_is_null(desc.base_type) &&
            desc.category == NMO_TYPE_CATEGORY_SCALAR &&
            desc.size == sizeof(uint32_t) &&
            is_unbased_uint32_primitive_guid(desc.guid)) {
            desc.base_type = CKPGUID_UINT32;
        }

        /* A type that refers to objects is not a class's schema (class_id): the file's
           class id is the class its values refer to, so its object_class_id is not taken
           from it. The types CK2 itself gives a class are registered with theirs (Script,
           the class schemas). */
        if ((desc.category == NMO_TYPE_CATEGORY_OBJECT_REF) ||
            (desc.category == NMO_TYPE_CATEGORY_SCALAR &&
             desc.class_id != 0 &&
             desc.size == sizeof(nmo_object_id_t))) {
            desc.category = NMO_TYPE_CATEGORY_OBJECT_REF;
            desc.class_id = 0;
        }

        nmo_status_t register_status = nmo_type_registry_register(registry, &desc);
        if (register_status == NMO_ERR_ALREADY_EXISTS) {
            continue;
        }
        if (register_status != NMO_OK) {
            yyjson_doc_free(doc);
            return register_status;
        }

        /* Register metadata for enum/flags/struct */
        nmo_type_id_t tid = nmo_type_registry_guid_to_type_id(registry, guid);
        if (tid != NMO_TYPE_ID_INVALID) {
            nmo_status_t engine_status = set_engine_desc(registry, tid, item);
            if (engine_status != NMO_OK) {
                yyjson_doc_free(doc);
                return engine_status;
            }
            const char *cat = get_str(item, "category");
            nmo_status_t metadata_status = NMO_OK;
            if (cat && strcmp(cat, "enum") == 0) {
                metadata_status = register_enum_metadata(
                    registry, tid, yyjson_obj_get(item, "values"));
            } else if (cat && strcmp(cat, "flags") == 0) {
                metadata_status = register_flags_metadata(
                    registry, tid, yyjson_obj_get(item, "values"));
            } else if (cat && strcmp(cat, "struct") == 0) {
                metadata_status = register_struct_metadata(
                    registry, tid, yyjson_obj_get(item, "members"));
            }
            if (metadata_status == NMO_ERR_ALREADY_EXISTS) {
                continue;
            }
            if (metadata_status != NMO_OK) {
                yyjson_doc_free(doc);
                return metadata_status;
            }
        }
    }

    yyjson_doc_free(doc);
    if (out_mismatched && seen > 0 && valid == 0) {
        *out_mismatched = true;
    }
    return NMO_OK;
}

nmo_status_t nmo_virtools_load_param_types(nmo_type_registry_t *registry, const char *path) {
    nmo_status_t status = load_param_types_internal(registry, path, NULL, NULL);
    return status == NMO_ERR_NOT_FOUND ? NMO_ERR_CANT_READ_FILE : status;
}

/* ============================================================================
 * Operation types
 * ============================================================================ */

static nmo_status_t load_operations_internal(
    nmo_type_registry_t *type_registry,
    nmo_operation_registry_t *op_registry,
    const char *path,
    bool *out_missing,
    bool *out_mismatched)
{
    if (out_missing) {
        *out_missing = false;
    }
    if (out_mismatched) {
        *out_mismatched = false;
    }
    if (!type_registry || !path)
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "null arg");

    nmo_status_t open_status = NMO_OK;
    yyjson_doc *doc = virtools_open_json(path, &open_status, out_missing);
    if (!doc)
        NMO_RETURN_ERROR(open_status == NMO_ERR_NOT_FOUND ? NMO_ERR_NOT_FOUND : NMO_ERR_CANT_READ_FILE,
                         NMO_SEVERITY_ERROR, "failed to read %s", path);

    yyjson_val *root = yyjson_doc_get_root(doc);
    if (!yyjson_is_arr(root)) {
        yyjson_doc_free(doc);
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "expected JSON array");
    }

    size_t seen = yyjson_arr_size(root);
    size_t valid = 0;
    yyjson_val *item;
    yyjson_arr_iter iter;
    yyjson_arr_iter_init(root, &iter);
    while ((item = yyjson_arr_iter_next(&iter)) != NULL) {
        nmo_guid_t guid = get_guid(item, "guid");
        if (nmo_guid_is_null(guid)) continue;
        valid++;

        const char *name = get_str(item, "name");

        /* Register GUID→name in type_registry */
        nmo_type_descriptor_t desc;
        memset(&desc, 0, sizeof(desc));
        desc.guid = guid;
        desc.name = name;
        desc.category = NMO_TYPE_CATEGORY_OPERATION;
        desc.valid = true;
        nmo_type_registry_register(type_registry, &desc);

        /* Register signatures in operation_registry (function=NULL) */
        if (!op_registry) continue;
        yyjson_val *sigs = yyjson_obj_get(item, "signatures");
        if (!yyjson_is_arr(sigs)) continue;

        yyjson_val *sig;
        yyjson_arr_iter sig_iter;
        yyjson_arr_iter_init(sigs, &sig_iter);
        while ((sig = yyjson_arr_iter_next(&sig_iter)) != NULL) {
            nmo_guid_t p1 = get_guid(sig, "p1_guid");
            nmo_guid_t p2 = get_guid(sig, "p2_guid");
            nmo_guid_t result = get_guid(sig, "result_guid");
            if (nmo_guid_is_null(p1) || nmo_guid_is_null(result)) continue;

            nmo_operation_desc_t op;
            memset(&op, 0, sizeof(op));
            op.operation_guid = guid;
            op.p1_type_guid = p1;
            op.p2_type_guid = p2;
            op.result_type_guid = result;
            op.function = NULL; /* signature-only, no implementation */
            op.name = name;
            /* Detect unary: p2 is CKPGUID_NONE {0x1CA1B823, 0x41A80E45} */
            if (p2.d1 == 0x1CA1B823 && p2.d2 == 0x41A80E45)
                op.flags = NMO_OP_UNARY;
            nmo_operation_registry_register(op_registry, &op, type_registry);
        }
    }

    yyjson_doc_free(doc);
    if (out_mismatched && seen > 0 && valid == 0) {
        *out_mismatched = true;
    }
    return NMO_OK;
}

nmo_status_t nmo_virtools_load_operations(
    nmo_type_registry_t *type_registry,
    nmo_operation_registry_t *op_registry,
    const char *path)
{
    nmo_status_t status = load_operations_internal(
        type_registry, op_registry, path, NULL, NULL);
    return status == NMO_ERR_NOT_FOUND ? NMO_ERR_CANT_READ_FILE : status;
}

/* "0xD1-0xD2" into a GUID; a JSON null or anything else is no GUID */
static nmo_guid_t text_guid(yyjson_val *value)
{
    unsigned d1 = 0, d2 = 0;
    const char *text = yyjson_get_str(value);
    if (text == NULL || sscanf(text, "0x%x-0x%x", &d1, &d2) != 2) {
        return NMO_GUID(0u, 0u);
    }
    return NMO_GUID(d1, d2);
}

/* An operation's engine record with one more function, unless it has one of
   those types already (a second registration replaces the first) */
static nmo_status_t add_operation_function(nmo_type_registry_t *registry, nmo_type_id_t tid,
                                           const nmo_type_engine_function_t *function)
{
    const nmo_type_descriptor_t *op = nmo_type_registry_get_by_id(registry, tid);
    if (op == NULL) {
        return NMO_OK;
    }
    const nmo_type_engine_desc_t *before = &op->engine;
    for (size_t i = 0; i < before->function_count; i++) {
        const nmo_type_engine_function_t *f = &before->functions[i];
        if (nmo_guid_equals(f->result, function->result) &&
            nmo_guid_equals(f->input1, function->input1) &&
            nmo_guid_equals(f->input2, function->input2)) {
            return NMO_OK;
        }
    }
    nmo_type_engine_function_t *functions = (nmo_type_engine_function_t *)malloc(
        sizeof(*functions) * (before->function_count + 1));
    if (functions == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "Failed to allocate an operation's functions");
    }
    if (before->function_count > 0) {
        memcpy(functions, before->functions, sizeof(*functions) * before->function_count);
    }
    functions[before->function_count] = *function;
    nmo_type_engine_desc_t engine = *before;
    engine.functions = functions;
    engine.function_count = before->function_count + 1;
    nmo_status_t status = nmo_type_registry_set_engine_desc(registry, tid, &engine);
    free(functions);
    return status;
}

static nmo_status_t load_operation_functions_internal(
    nmo_type_registry_t *type_registry,
    const char *path,
    size_t *out_applied,
    size_t *out_unmatched,
    bool *out_missing,
    bool *out_mismatched)
{
    if (out_applied) *out_applied = 0;
    if (out_unmatched) *out_unmatched = 0;
    if (out_missing) *out_missing = false;
    if (out_mismatched) *out_mismatched = false;
    if (!type_registry || !path)
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "null arg");

    nmo_status_t open_status = NMO_OK;
    yyjson_doc *doc = virtools_open_json(path, &open_status, out_missing);
    if (!doc)
        NMO_RETURN_ERROR(open_status == NMO_ERR_NOT_FOUND ? NMO_ERR_NOT_FOUND : NMO_ERR_CANT_READ_FILE,
                         NMO_SEVERITY_ERROR, "failed to read %s", path);

    yyjson_val *list = yyjson_obj_get(yyjson_doc_get_root(doc), "functions");
    if (!yyjson_is_arr(list)) {
        yyjson_doc_free(doc);
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "expected an object with a list of functions");
    }
    const nmo_guid_t none = NMO_GUID(0x1CB10760u, 0x419F50C5u);
    nmo_status_t status = NMO_OK;
    size_t applied = 0;
    size_t unmatched = 0;
    yyjson_val *item;
    yyjson_arr_iter iter;
    yyjson_arr_iter_init(list, &iter);
    while (status == NMO_OK && (item = yyjson_arr_iter_next(&iter)) != NULL) {
        nmo_type_id_t tid = nmo_type_registry_guid_to_type_id(
            type_registry, text_guid(yyjson_obj_get(item, "operation_guid")));
        if (tid == NMO_TYPE_ID_INVALID) {
            unmatched++;
            continue;
        }
        nmo_type_engine_function_t function = {
            text_guid(yyjson_obj_get(item, "result_guid")),
            text_guid(yyjson_obj_get(item, "input1_guid")),
            text_guid(yyjson_obj_get(item, "input2_guid"))};
        if (nmo_guid_is_null(function.input1)) {
            function.input1 = none;
        }
        if (nmo_guid_is_null(function.input2)) {
            function.input2 = none;
        }
        status = add_operation_function(type_registry, tid, &function);
        if (status == NMO_OK) {
            applied++;
        }
    }
    size_t entry_count = yyjson_arr_size(list);
    yyjson_doc_free(doc);
    if (out_applied) *out_applied = applied;
    if (out_unmatched) *out_unmatched = unmatched;
    if (out_mismatched && applied == 0 && (unmatched > 0 || entry_count > 0)) {
        *out_mismatched = true;
    }
    return status;
}

nmo_status_t nmo_virtools_load_operation_functions(nmo_type_registry_t *type_registry,
                                                   const char *path)
{
    nmo_status_t status = load_operation_functions_internal(
        type_registry, path, NULL, NULL, NULL, NULL);
    return status == NMO_ERR_NOT_FOUND ? NMO_ERR_CANT_READ_FILE : status;
}

/* ============================================================================
 * Building blocks
 * ============================================================================ */

static uint32_t read_json_string_array(yyjson_val *arr, const char ***out) {
    *out = NULL;
    if (!arr || !yyjson_is_arr(arr)) return 0;
    uint32_t n = (uint32_t)yyjson_arr_size(arr);
    if (n == 0) return 0;
    const char **ptrs = (const char **)calloc(n, sizeof(const char *));
    if (!ptrs) return 0;
    yyjson_arr_iter iter;
    yyjson_arr_iter_init(arr, &iter);
    for (uint32_t i = 0; i < n; i++) {
        yyjson_val *v = yyjson_arr_iter_next(&iter);
        ptrs[i] = (v && yyjson_is_str(v)) ? yyjson_get_str(v) : "";
    }
    *out = ptrs;
    return n;
}

static uint32_t read_json_param_array(yyjson_val *arr, nmo_behavior_param_desc_t **out) {
    *out = NULL;
    if (!arr || !yyjson_is_arr(arr)) return 0;
    uint32_t n = (uint32_t)yyjson_arr_size(arr);
    if (n == 0) return 0;
    nmo_behavior_param_desc_t *descs = (nmo_behavior_param_desc_t *)calloc(n, sizeof(*descs));
    if (!descs) return 0;
    yyjson_arr_iter iter;
    yyjson_arr_iter_init(arr, &iter);
    for (uint32_t i = 0; i < n; i++) {
        yyjson_val *p = yyjson_arr_iter_next(&iter);
        descs[i].name = get_str(p, "name");
        descs[i].type_guid = get_guid(p, "type_guid");
        descs[i].default_value = get_str(p, "default_value");
    }
    *out = descs;
    return n;
}

static nmo_status_t load_building_blocks_internal(
    nmo_behavior_registry_t *bb_registry,
    const char *path,
    bool *out_missing,
    bool *out_mismatched)
{
    if (out_missing) *out_missing = false;
    if (out_mismatched) *out_mismatched = false;
    if (!bb_registry || !path)
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "null arg");

    nmo_status_t open_status = NMO_OK;
    yyjson_doc *doc = virtools_open_json(path, &open_status, out_missing);
    if (!doc)
        NMO_RETURN_ERROR(open_status == NMO_ERR_NOT_FOUND ? NMO_ERR_NOT_FOUND : NMO_ERR_CANT_READ_FILE,
                         NMO_SEVERITY_ERROR, "failed to read %s", path);

    yyjson_val *root = yyjson_doc_get_root(doc);
    if (!yyjson_is_arr(root)) {
        yyjson_doc_free(doc);
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "expected JSON array");
    }

    size_t seen = yyjson_arr_size(root);
    size_t valid = 0;
    yyjson_val *item;
    yyjson_arr_iter iter;
    yyjson_arr_iter_init(root, &iter);
    while ((item = yyjson_arr_iter_next(&iter)) != NULL) {
        nmo_guid_t guid = get_guid(item, "guid");
        if (nmo_guid_is_null(guid)) continue;
        valid++;

        /* Read IO names */
        const char **inputs = NULL, **outputs = NULL;
        uint32_t in_count = read_json_string_array(yyjson_obj_get(item, "inputs"), &inputs);
        uint32_t out_count = read_json_string_array(yyjson_obj_get(item, "outputs"), &outputs);

        /* Read parameter descs */
        nmo_behavior_param_desc_t *ip = NULL, *op = NULL, *lp = NULL, *st = NULL;
        uint32_t ip_n = read_json_param_array(yyjson_obj_get(item, "input_params"), &ip);
        uint32_t op_n = read_json_param_array(yyjson_obj_get(item, "output_params"), &op);
        uint32_t lp_n = read_json_param_array(yyjson_obj_get(item, "local_params"), &lp);
        uint32_t st_n = read_json_param_array(yyjson_obj_get(item, "settings"), &st);

        nmo_behavior_proto_t proto;
        memset(&proto, 0, sizeof(proto));
        proto.guid = guid;
        proto.name = get_str(item, "name");
        proto.description = get_str(item, "description");
        proto.category = get_str(item, "category");
        proto.dll = get_str(item, "dll");
        proto.version = get_uint(item, "version");
        proto.compatible_class_id = (int32_t)get_int(item, "compatible_class_id");
        proto.behavior_flags = get_uint(item, "behavior_flags");
        proto.inputs = inputs;
        proto.input_count = in_count;
        proto.outputs = outputs;
        proto.output_count = out_count;
        proto.input_params = ip;
        proto.input_param_count = ip_n;
        proto.output_params = op;
        proto.output_param_count = op_n;
        proto.local_params = lp;
        proto.local_param_count = lp_n;
        proto.settings = st;
        proto.setting_count = st_n;

        nmo_behavior_registry_add(bb_registry, &proto); /* deep-copies all data */

        /* Free temp arrays (strings point into yyjson doc, still valid) */
        free(inputs);
        free(outputs);
        free(ip);
        free(op);
        free(lp);
        free(st);
    }

    yyjson_doc_free(doc);
    if (out_mismatched && seen > 0 && valid == 0) {
        *out_mismatched = true;
    }
    return NMO_OK;
}

nmo_status_t nmo_virtools_load_building_blocks(nmo_behavior_registry_t *bb_registry, const char *path) {
    nmo_status_t status = load_building_blocks_internal(bb_registry, path, NULL, NULL);
    return status == NMO_ERR_NOT_FOUND ? NMO_ERR_CANT_READ_FILE : status;
}

/*
 * The local layouts of building blocks whose prototypes declare their locals
 * and settings in another order than all the locals, then the settings (or
 * declare others than the exported data lists): each entry gives a block's
 * locals in declaration order, each with "setting" true or false, and
 * replaces the registered prototype's locals and settings.
 */
static nmo_status_t load_building_block_layouts_internal(
    nmo_behavior_registry_t *bb_registry,
    const char *path,
    size_t *out_applied,
    size_t *out_unmatched,
    bool *out_missing,
    bool *out_mismatched)
{
    if (out_applied) *out_applied = 0;
    if (out_unmatched) *out_unmatched = 0;
    if (out_missing) *out_missing = false;
    if (out_mismatched) *out_mismatched = false;
    if (!bb_registry || !path)
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "null arg");

    nmo_status_t open_status = NMO_OK;
    yyjson_doc *doc = virtools_open_json(path, &open_status, out_missing);
    if (!doc)
        NMO_RETURN_ERROR(open_status == NMO_ERR_NOT_FOUND ? NMO_ERR_NOT_FOUND : NMO_ERR_CANT_READ_FILE,
                         NMO_SEVERITY_ERROR, "failed to read %s", path);
    yyjson_val *root = yyjson_doc_get_root(doc);
    if (!yyjson_is_arr(root)) {
        yyjson_doc_free(doc);
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "expected JSON array");
    }

    nmo_status_t status = NMO_OK;
    size_t applied = 0;
    size_t unmatched = 0;
    yyjson_val *item;
    yyjson_arr_iter iter;
    yyjson_arr_iter_init(root, &iter);
    while (status == NMO_OK && (item = yyjson_arr_iter_next(&iter)) != NULL) {
        const nmo_behavior_proto_t *known = nmo_behavior_registry_find(bb_registry, get_guid(item, "guid"));
        yyjson_val *locals = yyjson_obj_get(item, "locals");
        if (!known || !locals || !yyjson_is_arr(locals)) {
            unmatched++;
            continue;
        }

        nmo_behavior_param_desc_t *all = NULL;
        uint32_t n = read_json_param_array(locals, &all);
        nmo_behavior_param_desc_t *lp = n > 0 ? (nmo_behavior_param_desc_t *)calloc(n, sizeof(*lp)) : NULL;
        nmo_behavior_param_desc_t *st = n > 0 ? (nmo_behavior_param_desc_t *)calloc(n, sizeof(*st)) : NULL;
        uint8_t *order = n > 0 ? (uint8_t *)calloc(n, 1) : NULL;
        if (n > 0 && (!all || !lp || !st || !order)) {
            status = NMO_ERR_NOMEM;
        } else {
            uint32_t lp_n = 0, st_n = 0;
            for (uint32_t i = 0; i < n; i++) {
                yyjson_val *setting = yyjson_obj_get(yyjson_arr_get(locals, i), "setting");
                order[i] = setting && yyjson_is_true(setting) ? 1u : 0u;
                if (order[i]) st[st_n++] = all[i];
                else lp[lp_n++] = all[i];
            }
            nmo_behavior_proto_t proto = *known;
            proto.local_params = lp;
            proto.local_param_count = lp_n;
            proto.settings = st;
            proto.setting_count = st_n;
            proto.local_order = order;
            proto.local_order_count = n;
            status = nmo_behavior_registry_add(bb_registry, &proto); /* deep-copies all data */
            if (status == NMO_OK) {
                applied++;
            }
        }
        free(all);
        free(lp);
        free(st);
        free(order);
    }

    size_t entry_count = yyjson_arr_size(root);
    yyjson_doc_free(doc);
    if (out_applied) *out_applied = applied;
    if (out_unmatched) *out_unmatched = unmatched;
    if (out_mismatched && (unmatched > 0 || (applied == 0 && entry_count > 0))) {
        *out_mismatched = true;
    }
    return status;
}

nmo_status_t nmo_virtools_load_building_block_layouts(nmo_behavior_registry_t *bb_registry, const char *path) {
    nmo_status_t status = load_building_block_layouts_internal(
        bb_registry, path, NULL, NULL, NULL, NULL);
    return status == NMO_ERR_NOT_FOUND ? NMO_ERR_CANT_READ_FILE : status;
}

/* ============================================================================
 * Plugin metadata
 * ============================================================================ */

typedef struct block_plugin_dll {
    const char *dll;
    nmo_guid_t plugin;
    bool used;
} block_plugin_dll_t;

typedef struct block_plugin_scan {
    block_plugin_dll_t *dlls;
    size_t dll_count;
    nmo_guid_t *blocks;
    size_t block_count;
    size_t block_capacity;
    size_t matched_blocks;
    bool failed;
} block_plugin_scan_t;

static block_plugin_dll_t *block_plugin_find_dll(
    block_plugin_dll_t *dlls, size_t count, const char *dll) {
    for (size_t i = 0; dll != NULL && i < count; i++) {
        if (strcmp(dlls[i].dll, dll) == 0) return &dlls[i];
    }
    return NULL;
}

static int block_plugin_collect(const nmo_behavior_proto_t *proto, void *user_data) {
    block_plugin_scan_t *scan = (block_plugin_scan_t *)user_data;
    block_plugin_dll_t *owner = block_plugin_find_dll(scan->dlls, scan->dll_count, proto->dll);
    if (owner == NULL) return 0;
    owner->used = true;
    scan->matched_blocks++;
    if (nmo_guid_equals(owner->plugin, proto->plugin_guid)) return 0;
    if (scan->block_count == scan->block_capacity) {
        size_t capacity = scan->block_capacity ? scan->block_capacity * 2 : 64;
        nmo_guid_t *grown = (nmo_guid_t *)realloc(scan->blocks, capacity * sizeof(*grown));
        if (grown == NULL) {
            scan->failed = true;
            return 1;
        }
        scan->blocks = grown;
        scan->block_capacity = capacity;
    }
    scan->blocks[scan->block_count++] = proto->guid;
    return 0;
}

static nmo_status_t load_building_block_plugins_internal(
    nmo_behavior_registry_t *bb_registry,
    const char *path,
    size_t *out_assigned,
    size_t *out_unmatched_dlls,
    bool *out_missing,
    bool *out_mismatched)
{
    if (out_assigned) *out_assigned = 0;
    if (out_unmatched_dlls) *out_unmatched_dlls = 0;
    if (out_missing) *out_missing = false;
    if (out_mismatched) *out_mismatched = false;
    if (!bb_registry || !path)
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "null arg");

    nmo_status_t open_status = NMO_OK;
    yyjson_doc *doc = virtools_open_json(path, &open_status, out_missing);
    if (!doc)
        NMO_RETURN_ERROR(open_status == NMO_ERR_NOT_FOUND ? NMO_ERR_NOT_FOUND : NMO_ERR_CANT_READ_FILE,
                         NMO_SEVERITY_ERROR, "failed to read %s", path);
    yyjson_val *root = yyjson_doc_get_root(doc);
    if (!yyjson_is_arr(root)) {
        yyjson_doc_free(doc);
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "expected JSON array");
    }

    /* Each DLL's first behavior plugin, in the order the data lists them */
    size_t entry_count = yyjson_arr_size(root);
    block_plugin_dll_t *dlls = entry_count > 0
        ? (block_plugin_dll_t *)calloc(entry_count, sizeof(*dlls)) : NULL;
    if (entry_count > 0 && dlls == NULL) {
        yyjson_doc_free(doc);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "plugin table alloc failed");
    }
    size_t dll_count = 0;
    yyjson_val *item;
    yyjson_arr_iter iter;
    yyjson_arr_iter_init(root, &iter);
    while ((item = yyjson_arr_iter_next(&iter)) != NULL) {
        const char *dll = get_str(item, "dll");
        nmo_guid_t guid = get_guid(item, "guid");
        if (get_uint(item, "category") != NMO_PLUGIN_BEHAVIOR_DLL || dll == NULL || dll[0] == '\0' ||
            nmo_guid_is_null(guid) || block_plugin_find_dll(dlls, dll_count, dll) != NULL) {
            continue;
        }
        dlls[dll_count].dll = dll;
        dlls[dll_count].plugin = guid;
        dlls[dll_count].used = false;
        dll_count++;
    }

    block_plugin_scan_t scan = {dlls, dll_count, NULL, 0, 0, 0, false};
    nmo_behavior_registry_foreach(bb_registry, block_plugin_collect, &scan);
    nmo_status_t status = scan.failed ? NMO_ERR_NOMEM : NMO_OK;
    for (size_t i = 0; status == NMO_OK && i < scan.block_count; i++) {
        const nmo_behavior_proto_t *known = nmo_behavior_registry_find(bb_registry, scan.blocks[i]);
        if (known == NULL) continue;
        nmo_behavior_proto_t updated = *known;
        updated.plugin_guid = block_plugin_find_dll(dlls, dll_count, known->dll)->plugin;
        status = nmo_behavior_registry_add(bb_registry, &updated);
    }

    size_t unmatched_dlls = 0;
    for (size_t i = 0; i < dll_count; i++) {
        if (!dlls[i].used) {
            unmatched_dlls++;
        }
    }

    if (out_assigned) *out_assigned = scan.matched_blocks;
    if (out_unmatched_dlls) *out_unmatched_dlls = unmatched_dlls;
    if (out_mismatched && entry_count > 0 && (dll_count == 0 || scan.matched_blocks == 0)) {
        *out_mismatched = true;
    }

    free(scan.blocks);
    free(dlls);
    yyjson_doc_free(doc);
    if (status != NMO_OK)
        NMO_RETURN_ERROR(status, NMO_SEVERITY_ERROR, "registering block plugins failed");
    return NMO_OK;
}

nmo_status_t nmo_virtools_load_building_block_plugins(nmo_behavior_registry_t *bb_registry, const char *path) {
    nmo_status_t status = load_building_block_plugins_internal(
        bb_registry, path, NULL, NULL, NULL, NULL);
    return status == NMO_ERR_NOT_FOUND ? NMO_ERR_CANT_READ_FILE : status;
}

static nmo_status_t load_plugins_internal(
    nmo_extension_registry_t *ext_registry,
    const char *path,
    size_t *out_count,
    bool *out_missing,
    bool *out_mismatched)
{
    if (out_count) *out_count = 0;
    if (out_missing) *out_missing = false;
    if (out_mismatched) *out_mismatched = false;
    if (!path)
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "null arg");

    nmo_status_t open_status = NMO_OK;
    yyjson_doc *doc = virtools_open_json(path, &open_status, out_missing);
    if (!doc)
        NMO_RETURN_ERROR(open_status == NMO_ERR_NOT_FOUND ? NMO_ERR_NOT_FOUND : NMO_ERR_CANT_READ_FILE,
                         NMO_SEVERITY_ERROR, "failed to read %s", path);

    yyjson_val *root = yyjson_doc_get_root(doc);
    if (!yyjson_is_arr(root)) {
        yyjson_doc_free(doc);
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "expected JSON array");
    }

    size_t seen = yyjson_arr_size(root);
    size_t valid = 0;
    yyjson_val *item;
    yyjson_arr_iter iter;
    yyjson_arr_iter_init(root, &iter);
    while ((item = yyjson_arr_iter_next(&iter)) != NULL) {
        nmo_guid_t guid = get_guid(item, "guid");
        if (nmo_guid_is_null(guid)) continue;
        valid++;

        if (ext_registry == NULL ||
            nmo_extension_registry_find(ext_registry, guid) != NULL) {
            continue;
        }

        const char *name = get_str(item, "name");
        if (name == NULL || name[0] == '\0') {
            name = get_str(item, "description");
        }
        if (name == NULL || name[0] == '\0') {
            name = get_str(item, "dll");
        }

        nmo_extension_plugin_t plugin;
        memset(&plugin, 0, sizeof(plugin));
        plugin.abi_version = NMO_EXTENSION_ABI_VERSION;
        plugin.struct_size = sizeof(plugin);
        plugin.guid = guid;
        plugin.version = get_uint(item, "version");
        plugin.category = (nmo_plugin_category_t)get_uint(item, "category");
        plugin.name = name;
        plugin.init = NULL;
        plugin.shutdown = NULL;

        nmo_status_t status =
            nmo_extension_registry_register_static(ext_registry, &plugin, 1);
        if (status != NMO_OK) {
            yyjson_doc_free(doc);
            return status;
        }
    }

    yyjson_doc_free(doc);
    if (out_count) *out_count = valid;
    if (out_mismatched && seen > 0 && valid == 0) {
        *out_mismatched = true;
    }
    return NMO_OK;
}

nmo_status_t nmo_virtools_load_plugins(nmo_extension_registry_t *ext_registry, const char *path) {
    if (!ext_registry || !path)
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "null arg");
    nmo_status_t status = load_plugins_internal(ext_registry, path, NULL, NULL, NULL);
    return status == NMO_ERR_NOT_FOUND ? NMO_ERR_CANT_READ_FILE : status;
}

/* ============================================================================
 * Load all from directory
 * ============================================================================ */

const char *nmo_virtools_catalog_flag_name(nmo_virtools_catalog_flag_t flag) {
    switch (flag) {
    case NMO_VIRTOOLS_CATALOG_PARAM_TYPES:     return "parameter_types";
    case NMO_VIRTOOLS_CATALOG_OPERATIONS:      return "operation_types";
    case NMO_VIRTOOLS_CATALOG_OP_FUNCTIONS:    return "operation_functions";
    case NMO_VIRTOOLS_CATALOG_BUILDING_BLOCKS: return "building_blocks";
    case NMO_VIRTOOLS_CATALOG_BB_EXT:          return "building_blocks_ext";
    case NMO_VIRTOOLS_CATALOG_BB_LAYOUTS:      return "building_block_layouts";
    case NMO_VIRTOOLS_CATALOG_BB_PLUGINS:      return "building_block_plugins";
    case NMO_VIRTOOLS_CATALOG_PLUGINS:         return "plugins";
    default:                                   return "unknown";
    }
}

nmo_status_t nmo_virtools_load_data_dir(
    nmo_type_registry_t *type_registry,
    nmo_operation_registry_t *op_registry,
    nmo_behavior_registry_t *bb_registry,
    const char *data_dir)
{
    if (!data_dir)
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "null data_dir");

    size_t dir_len = strlen(data_dir);
    size_t path_cap = dir_len + 64; /* enough for any filename */
    char *path = (char *)malloc(path_cap);
    if (!path)
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "path alloc failed");
    int loaded = 0;

    if (type_registry) {
        snprintf(path, path_cap, "%s/virtools_parameter_types.json", data_dir);
        if (nmo_virtools_load_param_types(type_registry, path) == NMO_OK)
            loaded++;

        snprintf(path, path_cap, "%s/virtools_operation_types.json", data_dir);
        if (nmo_virtools_load_operations(type_registry, op_registry, path) == NMO_OK) {
            loaded++;
            /* And the functions the plug-ins register for them */
            snprintf(path, path_cap, "%s/virtools_operation_functions.json", data_dir);
            nmo_virtools_load_operation_functions(type_registry, path); /* optional */
        }
    }

    if (bb_registry) {
        snprintf(path, path_cap, "%s/virtools_building_blocks.json", data_dir);
        if (nmo_virtools_load_building_blocks(bb_registry, path) == NMO_OK)
            loaded++;

        /* Also try extended BBs */
        snprintf(path, path_cap, "%s/virtools_building_blocks_ext.json", data_dir);
        nmo_virtools_load_building_blocks(bb_registry, path); /* optional */

        /* Then the blocks' local layouts as their DLLs declare them */
        snprintf(path, path_cap, "%s/virtools_building_block_layouts.json", data_dir);
        nmo_virtools_load_building_block_layouts(bb_registry, path); /* optional */

        /* And the plugins their DLLs declare them under */
        snprintf(path, path_cap, "%s/virtools_plugins.json", data_dir);
        nmo_virtools_load_building_block_plugins(bb_registry, path); /* optional */
    }

    free(path);

    if (loaded == 0)
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_WARNING, "no Virtools data files found in %s", data_dir);

    return NMO_OK;
}

static void record_catalog_result(
    nmo_virtools_catalog_report_t *report,
    uint32_t flag,
    nmo_status_t status,
    bool missing,
    bool mismatched)
{
    if (status == NMO_OK) {
        report->loaded_mask |= flag;
        if (mismatched) {
            report->mismatched_mask |= flag;
            if (report->first_error == NMO_OK && (report->requested_mask & flag) != 0u) {
                report->first_error = NMO_ERR_VALIDATION_FAILED;
            }
        }
        return;
    }
    if (missing) {
        report->missing_mask |= flag;
        if (report->first_error == NMO_OK && (report->requested_mask & flag) != 0) {
            report->first_error = status;
        }
    } else {
        report->failed_mask |= flag;
        if (report->first_error == NMO_OK) {
            report->first_error = status;
        }
    }
}

nmo_status_t nmo_virtools_load_data_dir_strict(
    nmo_type_registry_t *type_registry,
    nmo_operation_registry_t *op_registry,
    nmo_behavior_registry_t *bb_registry,
    nmo_extension_registry_t *ext_registry,
    const char *data_dir,
    uint32_t required_mask,
    nmo_virtools_catalog_report_t *out_report)
{
    nmo_virtools_catalog_report_t report;
    memset(&report, 0, sizeof(report));

    if (!data_dir) {
        report.first_error = NMO_ERR_INVALID_ARGUMENT;
        if (out_report) *out_report = report;
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "null data_dir");
    }

    uint32_t effective_mask = required_mask;
    if (effective_mask == 0u) {
        if (type_registry) {
            effective_mask |= NMO_VIRTOOLS_CATALOG_PARAM_TYPES |
                              NMO_VIRTOOLS_CATALOG_OPERATIONS |
                              NMO_VIRTOOLS_CATALOG_OP_FUNCTIONS;
        }
        if (bb_registry) {
            effective_mask |= NMO_VIRTOOLS_CATALOG_BUILDING_BLOCKS |
                              NMO_VIRTOOLS_CATALOG_BB_EXT |
                              NMO_VIRTOOLS_CATALOG_BB_LAYOUTS |
                              NMO_VIRTOOLS_CATALOG_BB_PLUGINS;
        }
        if (ext_registry) {
            effective_mask |= NMO_VIRTOOLS_CATALOG_PLUGINS;
        }
    }
    if (effective_mask == 0u) {
        report.first_error = NMO_ERR_INVALID_ARGUMENT;
        if (out_report) *out_report = report;
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "no registries or catalog flags specified");
    }
    report.requested_mask = effective_mask;

    size_t dir_len = strlen(data_dir);
    size_t path_cap = dir_len + 64;
    char *path = (char *)malloc(path_cap);
    if (!path) {
        report.failed_mask = effective_mask;
        report.first_error = NMO_ERR_NOMEM;
        if (out_report) *out_report = report;
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "path alloc failed");
    }

    bool missing = false;
    bool mismatched = false;
    nmo_status_t st = NMO_OK;

    if (type_registry) {
        snprintf(path, path_cap, "%s/virtools_parameter_types.json", data_dir);
        st = load_param_types_internal(type_registry, path, &missing, &mismatched);
        record_catalog_result(&report, NMO_VIRTOOLS_CATALOG_PARAM_TYPES, st, missing, mismatched);

        snprintf(path, path_cap, "%s/virtools_operation_types.json", data_dir);
        st = load_operations_internal(type_registry, op_registry, path, &missing, &mismatched);
        record_catalog_result(&report, NMO_VIRTOOLS_CATALOG_OPERATIONS, st, missing, mismatched);

        snprintf(path, path_cap, "%s/virtools_operation_functions.json", data_dir);
        st = load_operation_functions_internal(
            type_registry, path, &report.operation_functions_applied,
            &report.unmatched_operation_functions, &missing, &mismatched);
        record_catalog_result(&report, NMO_VIRTOOLS_CATALOG_OP_FUNCTIONS, st, missing, mismatched);
    } else {
        uint32_t need_type = effective_mask &
            (NMO_VIRTOOLS_CATALOG_PARAM_TYPES | NMO_VIRTOOLS_CATALOG_OPERATIONS |
             NMO_VIRTOOLS_CATALOG_OP_FUNCTIONS);
        if (need_type != 0u) {
            report.failed_mask |= need_type;
            if (report.first_error == NMO_OK) report.first_error = NMO_ERR_INVALID_ARGUMENT;
        }
    }

    if (bb_registry) {
        snprintf(path, path_cap, "%s/virtools_building_blocks.json", data_dir);
        st = load_building_blocks_internal(bb_registry, path, &missing, &mismatched);
        record_catalog_result(&report, NMO_VIRTOOLS_CATALOG_BUILDING_BLOCKS, st, missing, mismatched);

        snprintf(path, path_cap, "%s/virtools_building_blocks_ext.json", data_dir);
        st = load_building_blocks_internal(bb_registry, path, &missing, &mismatched);
        record_catalog_result(&report, NMO_VIRTOOLS_CATALOG_BB_EXT, st, missing, mismatched);

        snprintf(path, path_cap, "%s/virtools_building_block_layouts.json", data_dir);
        st = load_building_block_layouts_internal(
            bb_registry, path, &report.building_block_layouts_applied,
            &report.unmatched_building_block_layouts, &missing, &mismatched);
        record_catalog_result(&report, NMO_VIRTOOLS_CATALOG_BB_LAYOUTS, st, missing, mismatched);

        snprintf(path, path_cap, "%s/virtools_plugins.json", data_dir);
        st = load_building_block_plugins_internal(
            bb_registry, path, &report.building_block_plugins_assigned,
            &report.unmatched_building_block_plugin_dlls, &missing, &mismatched);
        record_catalog_result(&report, NMO_VIRTOOLS_CATALOG_BB_PLUGINS, st, missing, mismatched);
    } else {
        uint32_t need_bb = effective_mask &
            (NMO_VIRTOOLS_CATALOG_BUILDING_BLOCKS | NMO_VIRTOOLS_CATALOG_BB_EXT |
             NMO_VIRTOOLS_CATALOG_BB_LAYOUTS | NMO_VIRTOOLS_CATALOG_BB_PLUGINS);
        if (need_bb != 0u) {
            report.failed_mask |= need_bb;
            if (report.first_error == NMO_OK) report.first_error = NMO_ERR_INVALID_ARGUMENT;
        }
    }

    if (ext_registry != NULL || (effective_mask & NMO_VIRTOOLS_CATALOG_PLUGINS) != 0u) {
        snprintf(path, path_cap, "%s/virtools_plugins.json", data_dir);
        st = load_plugins_internal(ext_registry, path, &report.plugins_registered, &missing, &mismatched);
        record_catalog_result(&report, NMO_VIRTOOLS_CATALOG_PLUGINS, st, missing, mismatched);
    }

    free(path);

    nmo_status_t final_status = NMO_OK;
    if (report.failed_mask != 0u) {
        final_status = report.first_error != NMO_OK ? report.first_error : NMO_ERR_CANT_READ_FILE;
    } else if ((report.missing_mask & effective_mask) != 0u) {
        final_status = NMO_ERR_NOT_FOUND;
        if (report.first_error == NMO_OK) report.first_error = final_status;
    } else if ((report.mismatched_mask & effective_mask) != 0u) {
        final_status = NMO_ERR_VALIDATION_FAILED;
        if (report.first_error == NMO_OK) report.first_error = final_status;
    }

    if (out_report) *out_report = report;
    if (final_status != NMO_OK) {
        NMO_RETURN_ERROR(final_status, NMO_SEVERITY_ERROR,
                         "Virtools data catalog check failed (missing=0x%x failed=0x%x mismatched=0x%x)",
                         report.missing_mask, report.failed_mask, report.mismatched_mask);
    }
    return NMO_OK;
}

nmo_status_t nmo_virtools_validate_data_dir(
    const char *data_dir,
    uint32_t required_mask,
    nmo_virtools_catalog_report_t *out_report)
{
    nmo_virtools_catalog_report_t report;
    memset(&report, 0, sizeof(report));

    if (!data_dir) {
        report.first_error = NMO_ERR_INVALID_ARGUMENT;
        if (out_report) *out_report = report;
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "null data_dir");
    }

    uint32_t mask = required_mask != 0u ? required_mask : NMO_VIRTOOLS_CATALOG_ALL;
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    if (!arena) {
        report.requested_mask = mask;
        report.failed_mask = mask;
        report.first_error = NMO_ERR_NOMEM;
        if (out_report) *out_report = report;
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "arena alloc failed");
    }

    nmo_type_registry_t *type_reg = nmo_type_registry_create(arena);
    nmo_operation_registry_t *op_reg = nmo_operation_registry_create(arena);
    nmo_behavior_registry_t *bb_reg = nmo_behavior_registry_create(arena);
    nmo_status_t status = NMO_ERR_NOMEM;
    if (type_reg && op_reg && bb_reg) {
        status = nmo_register_builtin_types(type_reg);
        if (status == NMO_OK) {
            status = nmo_virtools_load_data_dir_strict(
                type_reg, op_reg, bb_reg, NULL, data_dir, mask, &report);
        } else {
            report.requested_mask = mask;
            report.failed_mask = mask;
            report.first_error = status;
        }
    } else {
        report.requested_mask = mask;
        report.failed_mask = mask;
        report.first_error = NMO_ERR_NOMEM;
    }

    if (bb_reg) nmo_behavior_registry_destroy(bb_reg);
    if (op_reg) nmo_operation_registry_destroy(op_reg);
    if (type_reg) nmo_type_registry_destroy(type_reg);
    nmo_arena_destroy(arena);

    if (out_report) *out_report = report;
    return status;
}

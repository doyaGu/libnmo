/**
 * @file kernel/object/attributes.h
 * @brief The attribute manager: attribute types, and the attributes objects
 *        have at run time.
 */

#ifndef ENG_KERNEL_OBJECT_ATTRIBUTES_H
#define ENG_KERNEL_OBJECT_ATTRIBUTES_H

#include "../graph/graph.h"

#include "module.h"
#include "object/builtin/nmo_beobject_schemas.h"

/* An attribute type of the engine, from a document's Attribute Manager */
typedef struct eng_attribute_type {
    bool present;
    uint32_t flags; /* CK_ATTRIBUT_FLAGS */
    char *name;
    nmo_guid_t parameter_type; /* null for an attribute without a value */
    int32_t compatible_class_id;
} eng_attribute_type_t;

/* An attribute an object has at run time, and its parameter's value */
typedef struct eng_attribute {
    nmo_object_id_t object;
    int32_t type;
    bool has_value;
    nmo_object_id_t parameter; /* existing parameter identity, or zero for owned inline storage */
    eng_param_t value;
    /* A structure value's fields set at run time (a manager's SetValue on its
       sub-parameters, which the engine does not make): read in place of them; NULL when none */
    int32_t *fields;
    nmo_guid_t *field_types; /* Per-field parameter type GUIDs when captured from a struct */
    uint32_t field_count;
} eng_attribute_t;

typedef struct eng_object_attributes {
    nmo_array_t /* eng_attribute_t */ items;
} eng_object_attributes_t;

typedef struct eng_attributes {
    nmo_array_t /* eng_attribute_type_t */ types;
    nmo_component_id_t object_cid;
    uint64_t version;      /* bumped on any attribute membership or type change */
    uint64_t type_version; /* bumped when an attribute type is added/updated */
} eng_attributes_t;

typedef struct eng_attr_iter {
    const nmo_engine_t *engine;
    const eng_object_attributes_t *holders;
    const nmo_object_id_t *owners;
    uint32_t holder_count;
    uint32_t holder_index;
    uint32_t item_index;
} eng_attr_iter_t;

nmo_status_t eng_register_attribute_components(nmo_engine_t *engine);

nmo_status_t eng_load_attributes(nmo_engine_t *engine, const eng_range_t *range);
/* Object `object`'s attributes from a BeObject state: its live state (ENG_SAVED_REFS_LIVE) or
   one decoded from a chunk of `module`'s document */
nmo_status_t eng_load_object_attributes(nmo_engine_t *engine, const eng_module_t *module,
                                       nmo_object_id_t object, const nmo_beobject_state_t *state,
                                       eng_saved_refs_t refs);
void eng_merge_attributes(nmo_engine_t *engine, nmo_object_id_t from, nmo_object_id_t to);
void eng_notify_attribute_deletions(nmo_engine_t *engine);
void eng_retire_object_attributes(nmo_engine_t *engine, nmo_object_id_t object);
void eng_free_attributes(nmo_engine_t *engine);
/* The attribute of that type the object has; NULL when it has none */
eng_attribute_t *eng_attribute_find(const nmo_engine_t *engine, nmo_object_id_t object,
                                    int32_t type);
eng_param_t *eng_attribute_parameter(const nmo_engine_t *engine, eng_attribute_t *attribute);
const eng_param_t *eng_attribute_read_parameter(const nmo_engine_t *engine, const eng_attribute_t *attribute);
/* A field of a structure value (its sub-parameters' IDs, one a field, local to the module of
   `holder`): the int its parameter holds in `*out`; false when the field has no parameter */
bool eng_struct_field(nmo_engine_t *engine, nmo_object_id_t holder, const uint8_t *data,
                      uint32_t size, uint32_t field, int32_t *out);
/* The same field's whole value (a color's 16 bytes, say): its first `out_size` bytes */
bool eng_struct_field_bytes(nmo_engine_t *engine, nmo_object_id_t holder, const uint8_t *data,
                            uint32_t size, uint32_t field, void *out, uint32_t out_size);

#endif /* ENG_KERNEL_OBJECT_ATTRIBUTES_H */

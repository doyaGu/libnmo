#include "type_registry_internal.h"

#include <stddef.h>
#include <string.h>

void nmo_type_registry_get_stats(
    const nmo_type_registry_t *registry,
    size_t *total_types,
    size_t *builtin_types,
    size_t *plugin_types) {
    
    if (!registry) {
        if (total_types) *total_types = 0;
        if (builtin_types) *builtin_types = 0;
        if (plugin_types) *plugin_types = 0;
        return;
    }
    
    // Count valid types
    size_t count = 0;
    for (size_t i = 0; i < registry->types.count; i++) {
        nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, i);
        if (type != NULL && type->valid) {
            count++;
        }
    }
    
    if (total_types) *total_types = count;
    if (builtin_types) *builtin_types = registry->builtin_count;
    if (plugin_types) *plugin_types = registry->plugin_count;
}

/* ============================================================================
 * Field Annotation API Implementation
 * ============================================================================ */

const char* nmo_field_semantic_name(nmo_field_semantic_t semantic) {
    switch (semantic) {
        case NMO_SEMANTIC_NONE:       return "none";
        case NMO_SEMANTIC_POSITION:   return "position";
        case NMO_SEMANTIC_ROTATION:   return "rotation";
        case NMO_SEMANTIC_SCALE:      return "scale";
        case NMO_SEMANTIC_DIRECTION:  return "direction";
        case NMO_SEMANTIC_NORMAL:     return "normal";
        case NMO_SEMANTIC_COLOR:      return "color";
        case NMO_SEMANTIC_ALPHA:      return "alpha";
        case NMO_SEMANTIC_UV:         return "uv";
        case NMO_SEMANTIC_ID:         return "id";
        case NMO_SEMANTIC_OBJECT_REF: return "object_ref";
        case NMO_SEMANTIC_MANAGER_REF:return "manager_ref";
        case NMO_SEMANTIC_TIME:       return "time";
        case NMO_SEMANTIC_DURATION:   return "duration";
        case NMO_SEMANTIC_NAME:       return "name";
        case NMO_SEMANTIC_PATH:       return "path";
        case NMO_SEMANTIC_USER_DATA:  return "user_data";
        default:                      return "unknown";
    }
}

const char* nmo_field_units_name(nmo_field_units_t units) {
    switch (units) {
        case NMO_UNITS_NONE:          return "none";
        case NMO_UNITS_DEGREES:       return "degrees";
        case NMO_UNITS_RADIANS:       return "radians";
        case NMO_UNITS_METERS:        return "meters";
        case NMO_UNITS_CENTIMETERS:   return "centimeters";
        case NMO_UNITS_UNITS:         return "units";
        case NMO_UNITS_SECONDS:       return "seconds";
        case NMO_UNITS_MILLISECONDS:  return "milliseconds";
        case NMO_UNITS_FRAMES:        return "frames";
        default:                      return "unknown";
    }
}

/* ============================================================================
 * Phase 6.3: Type Compatibility & Conversion API Implementation
 * 
 * Reference: SCHEMA_V2_IMPLEMENTATION_PLAN.md Phase 6.3
 * ============================================================================ */

/* --- 6.3.1: Inheritance Checking API --- */

nmo_type_id_t nmo_type_registry_guid_to_type_id(
    const nmo_type_registry_t *registry,
    nmo_guid_t guid) {
    
    if (!registry || !registry->guid_map) {
        return NMO_TYPE_ID_INVALID;
    }
    
    nmo_type_id_t type_id = NMO_TYPE_ID_INVALID;
    if (nmo_hash_table_get(registry->guid_map, &guid, &type_id) == NMO_OK) {
        if (type_id < 0 || (size_t)type_id >= registry->types.count) {
            return NMO_TYPE_ID_INVALID;
        }
        const nmo_type_descriptor_t *type =
            *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, type_id);
        if (!type || !type->valid) {
            return NMO_TYPE_ID_INVALID;
        }
        return type_id;
    }
    return NMO_TYPE_ID_INVALID;
}

nmo_status_t nmo_type_registry_type_id_to_guid(
    const nmo_type_registry_t *registry,
    nmo_type_id_t type_id,
    nmo_guid_t *out_guid) {
    
    if (!registry || !out_guid) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "NULL parameter");
    }
    
    if (type_id < 0 || (size_t)type_id >= registry->types.count) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid type ID");
    }
    
    const nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, type_id);
    if (!type || !type->valid) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR, "Type not found or invalid");
    }
    
    *out_guid = type->guid;
    NMO_RETURN_OK();
}

const char* nmo_type_registry_guid_to_name(
    const nmo_type_registry_t *registry,
    nmo_guid_t guid) {
    
    nmo_type_id_t type_id = nmo_type_registry_guid_to_type_id(registry, guid);
    if (type_id == NMO_TYPE_ID_INVALID) {
        return NULL;
    }

    const nmo_type_descriptor_t *type = nmo_type_registry_get_by_id(registry, type_id);
    return type ? type->name : NULL;
}

nmo_status_t nmo_type_registry_name_to_guid(
    const nmo_type_registry_t *registry,
    const char *name,
    nmo_guid_t *out_guid) {
    
    if (!registry || !name || !out_guid) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "NULL parameter");
    }
    
    nmo_type_id_t type_id = NMO_TYPE_ID_INVALID;
    if (nmo_hash_table_get(registry->name_map, &name, &type_id) != NMO_OK) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR, "Type name not found");
    }
    
    const nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, type_id);
    if (!type || !type->valid) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR, "Type invalid");
    }
    
    *out_guid = type->guid;
    NMO_RETURN_OK();
}

const char* nmo_type_registry_type_id_to_name(
    const nmo_type_registry_t *registry,
    nmo_type_id_t type_id) {
    
    if (!registry) return NULL;
    
    if (type_id < 0 || (size_t)type_id >= registry->types.count) {
        return NULL;
    }
    
    const nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, type_id);
    if (!type || !type->valid) {
        return NULL;
    }
    
    return type->name;
}

nmo_type_id_t nmo_type_registry_name_to_type_id(
    const nmo_type_registry_t *registry,
    const char *name) {
    
    if (!registry || !name || !registry->name_map) {
        return NMO_TYPE_ID_INVALID;
    }
    
    nmo_type_id_t type_id = NMO_TYPE_ID_INVALID;
    if (nmo_hash_table_get(registry->name_map, &name, &type_id) == NMO_OK) {
        if (type_id < 0 || (size_t)type_id >= registry->types.count) {
            return NMO_TYPE_ID_INVALID;
        }
        const nmo_type_descriptor_t *type =
            *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, type_id);
        if (!type || !type->valid) {
            return NMO_TYPE_ID_INVALID;
        }
        return type_id;
    }
    return NMO_TYPE_ID_INVALID;
}

nmo_status_t nmo_type_registry_class_id_to_guid(
    const nmo_type_registry_t *registry,
    uint32_t class_id,
    nmo_guid_t *out_guid) {
    
    if (!registry || !out_guid) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "NULL parameter");
    }
    
    if (!registry->class_id_map) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR, "ClassID map not initialized");
    }
    
    nmo_type_id_t type_id = NMO_TYPE_ID_INVALID;
    if (nmo_hash_table_get(registry->class_id_map, &class_id, &type_id) != NMO_OK) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR, "ClassID not found");
    }
    
    const nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, type_id);
    if (!type || !type->valid) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR, "Type invalid");
    }
    
    *out_guid = type->guid;
    NMO_RETURN_OK();
}

nmo_status_t nmo_type_registry_guid_to_class_id(
    const nmo_type_registry_t *registry,
    nmo_guid_t guid,
    uint32_t *out_class_id) {
    
    if (!registry || !out_class_id) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "NULL parameter");
    }
    
    nmo_type_id_t type_id = nmo_type_registry_guid_to_type_id(registry, guid);
    if (type_id == NMO_TYPE_ID_INVALID) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR, "Type not found");
    }
    
    const nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, type_id);
    if (type->class_id == 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Type has no ClassID");
    }
    
    *out_class_id = type->class_id;
    NMO_RETURN_OK();
}

nmo_status_t nmo_type_registry_type_id_to_class_id(
    const nmo_type_registry_t *registry,
    nmo_type_id_t type_id,
    uint32_t *out_class_id) {
    
    if (!registry || !out_class_id) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "NULL parameter");
    }
    
    if (type_id < 0 || (size_t)type_id >= registry->types.count) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid type ID");
    }
    
    const nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, type_id);
    if (!type || !type->valid) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR, "Type not found or invalid");
    }
    
    if (type->class_id == 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Type has no ClassID");
    }
    
    *out_class_id = type->class_id;
    NMO_RETURN_OK();
}

nmo_type_id_t nmo_type_registry_class_id_to_type_id(
    const nmo_type_registry_t *registry,
    uint32_t class_id) {
    
    if (!registry || !registry->class_id_map) {
        return NMO_TYPE_ID_INVALID;
    }
    
    nmo_type_id_t type_id = NMO_TYPE_ID_INVALID;
    if (nmo_hash_table_get(registry->class_id_map, &class_id, &type_id) == NMO_OK) {
        if (type_id < 0 || (size_t)type_id >= registry->types.count) {
            return NMO_TYPE_ID_INVALID;
        }

        nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get(
            (nmo_arena_array_t*)&registry->types, type_id);
        if (type == NULL || !type->valid) {
            return NMO_TYPE_ID_INVALID;
        }

        return type_id;
    }
    return NMO_TYPE_ID_INVALID;
}

/* ============================================================================
 * Phase 6.5: Type Statistics & Visibility Control Implementation
 * ============================================================================ */

size_t nmo_type_registry_get_type_count(const nmo_type_registry_t *registry) {
    if (!registry) {
        return 0;
    }
    
    size_t count = 0;
    for (size_t i = 0; i < registry->types.count; i++) {
        nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, i);
        if (type != NULL && type->valid) {
            count++;
        }
    }
    return count;
}

size_t nmo_type_registry_get_builtin_count(const nmo_type_registry_t *registry) {
    return registry ? registry->builtin_count : 0;
}

size_t nmo_type_registry_get_plugin_type_count(const nmo_type_registry_t *registry) {
    return registry ? registry->plugin_count : 0;
}

size_t nmo_type_registry_get_flags_count(const nmo_type_registry_t *registry) {
    if (!registry) {
        return 0;
    }
    
    size_t count = 0;
    for (size_t i = 0; i < registry->types.count; i++) {
        const nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, i);
        if (type && type->valid && (type->category & NMO_TYPE_CATEGORY_FLAGS)) {
            count++;
        }
    }
    return count;
}

size_t nmo_type_registry_get_enum_count(const nmo_type_registry_t *registry) {
    if (!registry) {
        return 0;
    }
    
    size_t count = 0;
    for (size_t i = 0; i < registry->types.count; i++) {
        const nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, i);
        if (type && type->valid && (type->category & NMO_TYPE_CATEGORY_ENUM)) {
            count++;
        }
    }
    return count;
}

size_t nmo_type_registry_get_struct_count(const nmo_type_registry_t *registry) {
    if (!registry) {
        return 0;
    }
    
    size_t count = 0;
    for (size_t i = 0; i < registry->types.count; i++) {
        const nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, i);
        if (type && type->valid && (type->category & NMO_TYPE_CATEGORY_STRUCT)) {
            count++;
        }
    }
    return count;
}

size_t nmo_type_registry_get_memory_usage(const nmo_type_registry_t *registry) {
    if (!registry) {
        return 0;
    }
    
    size_t total = 0;
    
    // Registry structure itself
    total += sizeof(nmo_type_registry_t);
    
    // Type descriptor array
    total += registry->types.capacity * sizeof(nmo_type_descriptor_t*);
    
    // Type descriptors (estimate based on valid types)
    for (size_t i = 0; i < registry->types.count; i++) {
        nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, i);
        if (type && type->valid) {
            total += sizeof(nmo_type_descriptor_t);
            
            // Field descriptors
            if (type->fields) {
                total += type->field_count * sizeof(nmo_type_field_t);
            }
        }
    }
    
    // Metadata array
    total += registry->metadata.capacity * sizeof(nmo_specialized_metadata_t*);
    total += registry->metadata.count * sizeof(nmo_specialized_metadata_t);
    
    // Hash tables (estimate: 2x key-value pairs + overhead)
    // guid_map, name_map, class_id_map, type_to_metadata, type_to_plugin
    size_t hash_table_overhead = 5 * 256;  // Rough estimate per table
    total += hash_table_overhead;
    
    // Arena overhead (estimate: 10% of total)
    total += total / 10;
    
    return total;
}

bool nmo_type_registry_is_ui_visible(
    const nmo_type_registry_t *registry,
    nmo_guid_t guid) {
    
    if (!registry) {
        return false;
    }
    
    nmo_type_id_t type_id = NMO_TYPE_ID_INVALID;
    if (nmo_hash_table_get(registry->guid_map, &guid, &type_id) != NMO_OK) {
        return false;
    }
    
    return nmo_type_registry_is_ui_visible_by_id(registry, type_id);
}

bool nmo_type_registry_is_ui_visible_by_id(
    const nmo_type_registry_t *registry,
    nmo_type_id_t type_id) {
    
    if (!registry || type_id < 0 || (size_t)type_id >= registry->types.count) {
        return false;
    }
    
    const nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, type_id);
    if (!type || !type->valid) {
        return false;
    }
    
    // Type is hidden if NMO_TYPE_CATEGORY_HIDDEN flag is set
    return !(type->category & NMO_TYPE_CATEGORY_HIDDEN);
}

nmo_status_t nmo_type_registry_set_ui_visibility(
    nmo_type_registry_t *registry,
    nmo_guid_t guid,
    bool visible) {
    
    if (!registry) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "NULL registry");
    }

    nmo_status_t mutable_res = nmo_type_reg_ensure_mutable(registry, "set UI visibility");
    if (mutable_res != NMO_OK) {
        return mutable_res;
    }
    
    nmo_type_id_t type_id = NMO_TYPE_ID_INVALID;
    if (nmo_hash_table_get(registry->guid_map, &guid, &type_id) != NMO_OK) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR, "Type not found");
    }
    
    if (type_id < 0 || (size_t)type_id >= registry->types.count) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid type ID");
    }
    
    nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, type_id);
    if (!type || !type->valid) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR, "Type not found or invalid");
    }
    
    // Toggle NMO_TYPE_CATEGORY_HIDDEN flag
    if (visible) {
        type->category &= ~NMO_TYPE_CATEGORY_HIDDEN;  // Clear hidden flag
    } else {
        type->category |= NMO_TYPE_CATEGORY_HIDDEN;   // Set hidden flag
    }
    
    NMO_RETURN_OK();
}

/* ============================================================================
 * Phase 6.6: Custom Manager Registration Implementation
 * ============================================================================ */

nmo_status_t nmo_type_registry_register_saver_manager(
    nmo_type_registry_t *registry,
    nmo_guid_t manager_guid,
    const char *name,
    nmo_manager_serialize_fn serialize,
    nmo_manager_deserialize_fn deserialize,
    void *manager_context) {
    
    if (!registry) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "NULL registry");
    }
    
    if (!serialize || !deserialize) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "NULL serialize/deserialize callbacks");
    }
    
    // Check if manager already registered
    if (registry->manager_guid_map) {
        nmo_manager_index_t existing_index = NMO_MANAGER_INDEX_INVALID;
        if (nmo_hash_table_get(registry->manager_guid_map, &manager_guid, &existing_index) == NMO_OK) {
            NMO_RETURN_ERROR(NMO_ERR_ALREADY_EXISTS, NMO_SEVERITY_ERROR, "Manager already registered");
        }
    }
    
    // Lazy initialize hash tables
    if (!registry->manager_guid_map) {
        registry->manager_guid_map = nmo_hash_table_create(
            NULL, sizeof(nmo_guid_t), sizeof(nmo_manager_index_t),
            16, nmo_type_reg_guid_hash, nmo_type_reg_guid_compare);
        
        registry->type_to_manager = nmo_hash_table_create(
            NULL, sizeof(nmo_type_id_t), sizeof(nmo_manager_index_t),
            16, NULL, NULL);
        
        if (!registry->manager_guid_map || !registry->type_to_manager) {
            if (registry->manager_guid_map) {
                nmo_hash_table_destroy(registry->manager_guid_map);
                registry->manager_guid_map = NULL;
            }
            if (registry->type_to_manager) {
                nmo_hash_table_destroy(registry->type_to_manager);
                registry->type_to_manager = NULL;
            }
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to create manager hash tables");
        }
    }
    
    // Allocate manager descriptor
    nmo_saver_manager_t *manager = (nmo_saver_manager_t *)nmo_arena_alloc(
        registry->arena, sizeof(nmo_saver_manager_t), _Alignof(nmo_saver_manager_t));
    
    if (!manager) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to allocate manager descriptor");
    }
    
    // Initialize manager
    manager->guid = manager_guid;
    if (name) {
        manager->name = nmo_arena_strdup(registry->arena, name);
        if (!manager->name) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to copy manager name");
        }
    } else {
        manager->name = NULL;
    }
    manager->serialize = serialize;
    manager->deserialize = deserialize;
    manager->context = manager_context;
    
    // Add to array and hash table
    nmo_manager_index_t manager_index = (nmo_manager_index_t)registry->saver_managers.count;
    nmo_status_t res = nmo_arena_array_append(&registry->saver_managers, &manager);
    if (res != NMO_OK) return res;
    
    nmo_status_t map_result = nmo_hash_table_insert(registry->manager_guid_map, &manager_guid, &manager_index);
    if (map_result != NMO_OK) {
        nmo_arena_array_pop(&registry->saver_managers, NULL);
        return map_result;
    }
    
    NMO_RETURN_OK();
}

nmo_status_t nmo_type_registry_unregister_saver_manager(
    nmo_type_registry_t *registry,
    nmo_guid_t manager_guid) {
    
    if (!registry || !registry->manager_guid_map) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "NULL registry or no managers");
    }

    nmo_status_t mutable_res = nmo_type_reg_ensure_mutable(registry, "unregister saver manager");
    if (mutable_res != NMO_OK) {
        return mutable_res;
    }
    
    // Find manager
    nmo_manager_index_t manager_index = NMO_MANAGER_INDEX_INVALID;
    if (nmo_hash_table_get(registry->manager_guid_map, &manager_guid, &manager_index) != NMO_OK) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR, "Manager not found");
    }
    
    if (manager_index < 0 || (size_t)manager_index >= registry->saver_managers.count) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid manager index");
    }
    
    // Clear all type associations with this manager
    if (registry->type_to_manager) {
        // Find all types using this manager and clear their associations
        for (size_t i = 0; i < registry->types.count; i++) {
            nmo_manager_index_t type_manager_idx = NMO_MANAGER_INDEX_INVALID;
            nmo_type_id_t tid = (nmo_type_id_t)i;
            if (nmo_hash_table_get(registry->type_to_manager, &tid, &type_manager_idx) == NMO_OK) {
                if (type_manager_idx == manager_index) {
                    nmo_hash_table_remove(registry->type_to_manager, &tid);
                    
                    // Also clear saver_manager field in type descriptor
                    nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, i);
                    if (type) {
                        type->saver_manager = NMO_MANAGER_INDEX_INVALID;
                    }
                }
            }
        }
    }

    // Remove manager from array
    nmo_saver_manager_t **manager_ptr = (nmo_saver_manager_t **)nmo_arena_array_get(&registry->saver_managers, manager_index);
    if (manager_ptr && *manager_ptr) {
        // Arena memory cannot be freed individually, just clear the pointer
        *manager_ptr = NULL;
    }

    // Remove from GUID map
    nmo_hash_table_remove(registry->manager_guid_map, &manager_guid);
    
    NMO_RETURN_OK();
}

const nmo_saver_manager_t* nmo_type_registry_get_saver_manager(
    const nmo_type_registry_t *registry,
    nmo_guid_t manager_guid) {
    
    if (!registry || !registry->manager_guid_map) return NULL;
    
    nmo_manager_index_t manager_index = NMO_MANAGER_INDEX_INVALID;
    if (nmo_hash_table_get(registry->manager_guid_map, &manager_guid, &manager_index) != NMO_OK) {
        return NULL;
    }
    
    if (manager_index < 0 || (size_t)manager_index >= registry->saver_managers.count) {
        return NULL;
    }
    
    nmo_saver_manager_t *manager = *(nmo_saver_manager_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->saver_managers, manager_index);
    return manager;
}

nmo_status_t nmo_type_registry_set_type_manager(
    nmo_type_registry_t *registry,
    nmo_guid_t type_guid,
    nmo_guid_t manager_guid) {
    
    if (!registry) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "NULL registry");
    }

    nmo_status_t mutable_res = nmo_type_reg_ensure_mutable(registry, "set type manager");
    if (mutable_res != NMO_OK) {
        return mutable_res;
    }
    
    // Find type
    nmo_type_id_t type_id = nmo_type_registry_guid_to_type_id(registry, type_guid);
    if (type_id == NMO_TYPE_ID_INVALID) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR, "Type not found");
    }
    
    // Find manager
    if (!registry->manager_guid_map) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR, "No managers registered");
    }
    
    nmo_manager_index_t manager_index = NMO_MANAGER_INDEX_INVALID;
    if (nmo_hash_table_get(registry->manager_guid_map, &manager_guid, &manager_index) != NMO_OK) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR, "Manager not found");
    }
    
    // Update mapping
    if (!registry->type_to_manager) {
        registry->type_to_manager = nmo_hash_table_create(
            NULL, sizeof(nmo_type_id_t), sizeof(nmo_manager_index_t),
            16, NULL, NULL);
        if (!registry->type_to_manager) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to create type manager map");
        }
    }
    
    nmo_status_t map_result = nmo_hash_table_insert(registry->type_to_manager, &type_id, &manager_index);
    if (map_result != NMO_OK) {
        return map_result;
    }

    // Update type descriptor after mapping succeeds
    nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, type_id);
    if (type) {
        type->saver_manager = manager_index;
    }
    
    NMO_RETURN_OK();
}

const nmo_saver_manager_t* nmo_type_registry_get_type_manager(
    const nmo_type_registry_t *registry,
    nmo_guid_t type_guid) {
    
    if (!registry) return NULL;
    
    nmo_type_id_t type_id = nmo_type_registry_guid_to_type_id(registry, type_guid);
    if (type_id == NMO_TYPE_ID_INVALID) return NULL;
    
    // Check type descriptor first (faster)
    const nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, type_id);
    if (type && type->saver_manager != NMO_MANAGER_INDEX_INVALID) {
        if (type->saver_manager >= 0 && (size_t)type->saver_manager < registry->saver_managers.count) {
            return *(nmo_saver_manager_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->saver_managers, type->saver_manager);
        }
    }
    
    // Fallback to hash table (should match)
    if (registry->type_to_manager) {
        nmo_manager_index_t manager_index = NMO_MANAGER_INDEX_INVALID;
        if (nmo_hash_table_get(registry->type_to_manager, &type_id, &manager_index) == NMO_OK) {
            if (manager_index >= 0 && (size_t)manager_index < registry->saver_managers.count) {
                return *(nmo_saver_manager_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->saver_managers, manager_index);
            }
        }
    }
    
    return NULL;
}

nmo_status_t nmo_type_registry_clear_type_manager(
    nmo_type_registry_t *registry,
    nmo_guid_t type_guid) {
    
    if (!registry) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "NULL registry");
    }
    
    nmo_type_id_t type_id = nmo_type_registry_guid_to_type_id(registry, type_guid);
    if (type_id == NMO_TYPE_ID_INVALID) NMO_RETURN_OK();
    
    // Update type descriptor
    nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, type_id);
    if (type) {
        type->saver_manager = NMO_MANAGER_INDEX_INVALID;
    }
    
    // Update mapping
    if (registry->type_to_manager) {
        nmo_hash_table_remove(registry->type_to_manager, &type_id);
    }
    
    NMO_RETURN_OK();
}

size_t nmo_type_registry_get_manager_count(const nmo_type_registry_t *registry) {
    if (!registry) return 0;
    
    size_t count = 0;
    for (size_t i = 0; i < registry->saver_managers.count; i++) {
        nmo_saver_manager_t *manager = *(nmo_saver_manager_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->saver_managers, i);
        if (manager != NULL) {
            count++;
        }
    }
    return count;
}

/**
 * @file type_registry_internal.h
 * @brief Internal helpers shared across type registry translation units.
 */

#ifndef NMO_TYPE_REGISTRY_INTERNAL_H
#define NMO_TYPE_REGISTRY_INTERNAL_H

#include "type/nmo_type_system.h"
#include "type/nmo_dynamic_types.h"
#include "type/nmo_reflection.h"
#include "type/nmo_type_guids.h"
#include "type_value_internal.h"
#include "core/nmo_allocator.h"
#include "core/nmo_arena.h"
#include "core/nmo_bit_array.h"
#include "core/nmo_debug.h"
#include "core/nmo_error.h"
#include "core/nmo_guid.h"
#include "core/nmo_hash_table.h"
#include "core/nmo_utils.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Core storage & slot helpers (type_registry.c) */
nmo_status_t nmo_type_reg_ensure_compat_mask_capacity(
    nmo_type_registry_t *registry,
    nmo_type_descriptor_t *type);
size_t nmo_type_reg_guid_hash(const void *key, size_t key_size);
int nmo_type_reg_guid_compare(const void *key1, const void *key2, size_t key_size);
bool nmo_type_reg_pop_free_slot(nmo_type_registry_t *registry, size_t *out_slot);
void nmo_type_reg_push_free_slot(nmo_type_registry_t *registry, nmo_type_id_t slot);
nmo_type_alias_list_t *nmo_type_reg_get_alias_list(
    nmo_type_registry_t *registry,
    nmo_type_id_t type_id);
nmo_type_child_list_t *nmo_type_reg_get_child_list(
    nmo_type_registry_t *registry,
    nmo_type_id_t type_id);
nmo_status_t nmo_type_reg_alias_list_append(
    nmo_type_registry_t *registry,
    nmo_type_alias_list_t *list,
    const char *alias);
void nmo_type_reg_child_list_remove(
    nmo_type_registry_t *registry,
    nmo_type_id_t parent_id,
    nmo_type_id_t child_id);
nmo_status_t nmo_type_reg_child_list_append_unique(
    nmo_type_registry_t *registry,
    nmo_type_id_t parent_id,
    nmo_type_id_t child_id);
nmo_status_t nmo_type_reg_ensure_parent_child_link(
    nmo_type_registry_t *registry,
    nmo_type_descriptor_t *type);
void nmo_type_refresh_types_with_removed_base(
    nmo_type_registry_t *registry,
    nmo_guid_t removed_base_guid);
void nmo_type_reg_free_engine_desc(
    nmo_type_registry_t *registry,
    nmo_type_engine_desc_t *engine);
nmo_status_t nmo_type_reg_copy_engine_desc(
    nmo_type_registry_t *registry,
    const nmo_type_engine_desc_t *source,
    nmo_type_engine_desc_t *out);
void nmo_type_reg_free_type_storage(
    nmo_type_registry_t *registry,
    nmo_type_descriptor_t *type,
    nmo_type_id_t type_id);
nmo_status_t nmo_type_reg_ensure_mutable(
    nmo_type_registry_t *registry,
    const char *action);

/* Shared specialized metadata helpers (type_registry.c, also used by enum/struct) */
nmo_status_t nmo_type_create_arena_metadata(
    nmo_arena_t *arena,
    nmo_type_id_t type_id,
    uint16_t metadata_type,
    nmo_specialized_metadata_t **out_metadata);
nmo_guid_t nmo_type_resolve_registration_guid(
    nmo_guid_t guid,
    const char *type_name);

/* VTable linking helpers (type_registry_vtable.c) */
nmo_status_t nmo_type_link_pending_direct_children(
    nmo_type_registry_t *registry,
    nmo_type_descriptor_t *parent);

/* Hierarchy & cache helpers (type_registry_hierarchy.c) */
void nmo_type_reg_ensure_class_id_inherited_cache(nmo_type_registry_t *registry);
nmo_type_id_t nmo_type_reg_get_parent_type_id(
    const nmo_type_registry_t *registry,
    const nmo_type_descriptor_t *type);

#endif /* NMO_TYPE_REGISTRY_INTERNAL_H */

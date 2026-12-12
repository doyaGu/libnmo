/* Command-local selection and report state. */
#pragma once

typedef struct fold_candidates_args {
    nmo_object_id_t parent_id;
    uint32_t depth;
} fold_candidates_args_t;

/*
 * One fold candidate group. Router and component groups own their roots and
 * boundary (owned_* set); the parent and direct-child groups borrow them.
 */
typedef struct fold_candidate_group {
    const char *kind;
    nmo_document_t *document;
    nmo_object_id_t root_id;
    const nmo_behavior_state_t *root_state;
    const nmo_object_id_t *roots;
    size_t root_count;
    const nmo_behavior_boundary_t *boundary;
    nmo_object_id_t *owned_roots;
    nmo_behavior_boundary_t *owned_boundary;
} fold_candidate_group_t;

typedef struct fold_candidate_group_list {
    fold_candidate_group_t *items;
    size_t count;
    size_t capacity;
} fold_candidate_group_list_t;

typedef struct fold_candidate_child {
    nmo_object_id_t root_id;
    const nmo_behavior_state_t *root_state;
    nmo_behavior_boundary_t boundary;
} fold_candidate_child_t;

typedef struct fold_args {
    nmo_object_id_t parent_id;
    nmo_object_id_t nodes[256];
    size_t node_count;
    nmo_object_id_t anchor_id;
    nmo_guid_t block_guid;
    const char *name;
    uint32_t block_version;
    bool expand_ports, include_children;
    bool preserve_boundary;
    bool preserve_links;
    bool preserve_params;
    nmo_behavior_fold_map_t input_maps[16];
    size_t input_map_count;
    nmo_behavior_fold_map_t output_maps[16];
    size_t output_map_count;
    nmo_behavior_fold_map_t parameter_maps[16];
    size_t parameter_map_count;
    nmo_behavior_fold_interface_mode_t interface_mode;
    bool dry_run;
    const char *output_path;
} fold_args_t;

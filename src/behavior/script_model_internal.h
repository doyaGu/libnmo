#ifndef NMO_SCRIPT_MODEL_INTERNAL_H
#define NMO_SCRIPT_MODEL_INTERNAL_H

#include "behavior/nmo_script_model.h"
#include "document/nmo_object_source.h"
#include "extension/nmo_behavior_registry.h"
#include "type/nmo_type_system.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct model_vec {
    void *data;
    size_t count;
    size_t capacity;
} model_vec_t;

#define MODEL_VEC_AT(vec, type, i) (&((type *)(vec).data)[(i)])

typedef struct model_map_slot {
    nmo_object_id_t key; /* 0 = empty */
    uint32_t value;
} model_map_slot_t;

typedef struct model_map {
    model_map_slot_t *slots;
    size_t capacity;
    size_t count;
} model_map_t;

struct nmo_script_model {
    nmo_allocator_t allocator;
    nmo_object_source_t source;   /* the objects, read by ID */
    const nmo_type_registry_t *registry;
    const nmo_behavior_registry_t *bb_registry;
    nmo_status_t failure;

    model_vec_t nodes;      /* nmo_script_node_t */
    model_vec_t roots;      /* nmo_object_id_t */
    model_vec_t children;   /* nmo_object_id_t */
    model_vec_t ios;        /* nmo_script_io_t */
    model_vec_t params;     /* nmo_script_param_t */
    model_vec_t operations; /* nmo_script_operation_t */
    model_vec_t links;      /* nmo_script_link_t */
    model_vec_t data_edges; /* nmo_script_data_edge_t */

    model_map_t node_map;
    model_map_t io_map;
    model_map_t param_map;
    model_map_t operation_map;

    const nmo_script_link_t **links_by_source;      /* sorted by source_io_id */
    const nmo_script_data_edge_t **uses_by_source;  /* sorted by source_id */
    const nmo_script_data_edge_t **writes_by_target; /* writes, sorted by target_id */
    size_t write_count;
};

bool nmo_script_model_map_get(const model_map_t *map,
                              nmo_object_id_t key,
                              uint32_t *out_value);
nmo_class_id_t nmo_script_model_class(const nmo_script_model_t *model,
                                      nmo_object_id_t id);
const void *nmo_script_model_state(const nmo_script_model_t *model,
                                   nmo_object_id_t id);
const char *nmo_script_model_object_name(const nmo_script_model_t *model,
                                         nmo_object_id_t id);
nmo_script_reach_t nmo_script_model_param_reach(const nmo_script_model_t *model,
                                                nmo_object_id_t graph_id,
                                                const nmo_script_param_t *param);

#endif /* NMO_SCRIPT_MODEL_INTERNAL_H */

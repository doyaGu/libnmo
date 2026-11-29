/**
 * @file copy.c
 * @brief CKContext::CopyObjects for the engine: copies of objects, and of
 *        what CK's dependency options copy with them.
 *
 * As CKDependenciesContext::Copy does: the objects, and their dependencies
 * (PrepareDependencies of each class, as the dependency options say), are
 * copied; the copies refer to each other where the originals did, and to
 * the originals' other objects (a shared mesh) as those did. A copy takes
 * its original's state at the moment of the copy: the engine's matrices,
 * parameter values, attributes, array cells, group members and behavior
 * flags. Copies join the level scene their originals are in, active as the
 * copy asks or as their originals are.
 *
 * The copies are made in their originals' session (libnmo's runtime copy,
 * which clones the states and remaps the references between the copies).
 * Copies of a loaded file's objects become a module of their own over that
 * session; copies of created objects stay in the created objects' module.
 * A borrowed document gets a private session before its objects are copied.
 */

#include "../engine_internal.h"
#include "engine/nmo_engine_object.h"

#include "format/nmo_chunk_api.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_2dentity_schemas.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_character_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/builtin/nmo_sprite3d_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_ref.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"
#include "../../core/allocator_util.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* CK_DEPENDENCIES_FLAGS */
#define DEPENDENCIES_CUSTOM 0u
#define DEPENDENCIES_NONE 1u
#define DEPENDENCIES_FULL 2u
#define COPY_SCENEOBJECT_SCENES 1u

/* The identifiers of a saved CKDependencies (CKDependenciesSaver) */
#define DEPENDENCIES_CHUNK_NONE 0x12248766u
#define DEPENDENCIES_CHUNK_FULL 0x12248767u
#define DEPENDENCIES_CHUNK_CUSTOM 0x12248768u

/* CK_ATTRIBUT_DONOTCOPY */
#define ATTRIBUTE_DO_NOT_COPY 0x40u

/*
 * The classes' default copy dependencies, as CK2.dll and CK2_3D.dll register
 * them (CKClassRegisterDefaultDependencies, mode CK_DEPENDENCIES_COPY); a
 * class without one has none. A class's own entry is the one read.
 */
static const struct {
    uint32_t class_id;
    uint32_t mask;
} default_copy_dependencies[] = {
    {NMO_CID_OBJECT, 1u},       {NMO_CID_SCENEOBJECT, COPY_SCENEOBJECT_SCENES}, {NMO_CID_BEOBJECT, 3u},
    {NMO_CID_DATAARRAY, 2u},    {NMO_CID_3DENTITY, 6u},     {NMO_CID_CHARACTER, 1u},
    {NMO_CID_GRID, 1u},         {NMO_CID_LAYER, 1u},        {NMO_CID_SPRITE3D, 1u},
    {NMO_CID_TARGETCAMERA, 1u}, {NMO_CID_TARGETLIGHT, 1u},  {NMO_CID_2DENTITY, 3u},
};

void eng_default_copy_dependencies(eng_dependencies_t *deps)
{
    memset(deps, 0, sizeof(*deps));
    deps->flags = DEPENDENCIES_CUSTOM;
    for (size_t i = 0; i < sizeof(default_copy_dependencies) / sizeof(default_copy_dependencies[0]);
         i++) {
        deps->classes[default_copy_dependencies[i].class_id] = default_copy_dependencies[i].mask;
    }
}

/* The default delete dependencies (mode CK_DEPENDENCIES_DELETE): a 3D entity's object animations */
static void default_delete_dependencies(eng_dependencies_t *deps)
{
    memset(deps, 0, sizeof(*deps));
    deps->flags = DEPENDENCIES_CUSTOM;
    deps->classes[NMO_CID_3DENTITY] = 4u;
}

/*
 * A Copy or Delete Dependencies parameter (CKDependenciesSaver): None, Full,
 * or the classes whose dependencies differ from the mode's defaults. The
 * defaults when the parameter saved none.
 */
void eng_dependencies_from_param(nmo_engine_t *engine, nmo_object_id_t param_id, bool deleting,
                                 eng_dependencies_t *deps)
{
    if (deleting) {
        default_delete_dependencies(deps);
    } else {
        eng_default_copy_dependencies(deps);
    }
    nmo_object_t *object = eng_find_object(engine, param_id);
    const nmo_parameter_state_t *state =
        object != NULL ? (const nmo_parameter_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(
                             engine->types, object, CKPGUID_PARAMETER)
                       : NULL;
    nmo_chunk_t *source_chunk = state != NULL ? state->subchunk : NULL;
    if (source_chunk == NULL) {
        return;
    }
    nmo_arena_t *chunk_arena = nmo_arena_create(NULL, 4096u);
    nmo_chunk_t *chunk = chunk_arena != NULL ? nmo_chunk_clone(source_chunk, chunk_arena) : NULL;
    if (chunk == NULL || nmo_chunk_start_read(chunk) != NMO_OK) {
        nmo_arena_destroy(chunk_arena);
        return;
    }
    size_t dwords = 0;
    if (nmo_chunk_seek_identifier(chunk, DEPENDENCIES_CHUNK_NONE) == NMO_OK) {
        deps->flags = DEPENDENCIES_NONE;
    } else if (nmo_chunk_seek_identifier(chunk, DEPENDENCIES_CHUNK_FULL) == NMO_OK) {
        deps->flags = DEPENDENCIES_FULL;
    } else if (nmo_chunk_seek_identifier_with_size(chunk, DEPENDENCIES_CHUNK_CUSTOM, &dwords) ==
               NMO_OK) {
        for (size_t i = 0; i + 1 < dwords; i += 2) {
            uint32_t class_id = 0, mask = 0;
            if (nmo_chunk_read_dword(chunk, &class_id) != NMO_OK ||
                nmo_chunk_read_dword(chunk, &mask) != NMO_OK) {
                break;
            }
            if (class_id < ENG_DEPENDENCY_CLASSES) {
                deps->classes[class_id] = mask;
            }
        }
    }
    nmo_arena_destroy(chunk_arena);
}

/* CKDependenciesContext::GetClassDependencies */
static uint32_t class_dependencies(const eng_dependencies_t *deps, uint32_t class_id)
{
    if (deps->flags == DEPENDENCIES_NONE) {
        return 0u;
    }
    if (deps->flags == DEPENDENCIES_FULL) {
        return 0xFFFFu;
    }
    return class_id < ENG_DEPENDENCY_CLASSES ? deps->classes[class_id] : 0u;
}

/* ============================================================================
 * The objects to copy (PrepareDependencies)
 * ============================================================================ */

typedef struct copy_set {
    nmo_engine_t *engine;
    const eng_dependencies_t *deps;
    bool deleting;              /* CK_DEPENDENCIES_DELETE rather than COPY */
    bool parent_dynamic;
    const eng_module_t *current; /* the module of the object being prepared */
    ENG_VEC(nmo_object_id_t) ids; /* engine IDs, in the order they were added */
    eng_map_t index;
    nmo_status_t status;
} copy_set_t;

static bool reserve_collected_id(copy_set_t *set)
{
    if (!set->deleting) {
        return eng_vec_reserve((void **)&set->ids.data, &set->ids.capacity,
                               set->ids.count + 1, sizeof(*set->ids.data));
    }
    if (set->ids.count < set->ids.capacity) return true;
    if (set->ids.capacity > SIZE_MAX / sizeof(*set->ids.data) / 2u) return false;
    size_t capacity = set->ids.capacity != 0 ? set->ids.capacity * 2u : 16u;
    nmo_allocator_t *allocator = set->engine->runtime_allocator;
    nmo_object_id_t *ids = nmo_alloc(allocator, capacity * sizeof(*ids), _Alignof(nmo_object_id_t));
    if (ids == NULL) return false;
    if (set->ids.count != 0) memcpy(ids, set->ids.data, set->ids.count * sizeof(*ids));
    nmo_free(allocator, set->ids.data);
    set->ids.data = ids;
    set->ids.capacity = capacity;
    return true;
}

static void release_copy_set(copy_set_t *set)
{
    if (set->deleting) {
        nmo_free(set->engine->runtime_allocator, set->ids.data);
    } else {
        free(set->ids.data);
    }
    eng_map_release(&set->index);
}

static bool derives(const nmo_engine_t *engine, uint32_t class_id, uint32_t base)
{
    return nmo_type_registry_is_class_derived_from(engine->types, class_id, base);
}

static const void *ancestor_state(const nmo_engine_t *engine, nmo_object_t *object,
                                  nmo_guid_t guid)
{
    return nmo_type_query_object_get_ancestor_state_by_guid(engine->types, object, guid);
}

static void prepare(copy_set_t *set, nmo_object_id_t id);

/* An object a reference of `owner_local`'s state names, as an engine ID */
static void prepare_ref(copy_set_t *set, const nmo_ref_t *ref)
{
    nmo_object_id_t local = nmo_ref_runtime_id(ref);
    if (local != 0) {
        prepare(set, eng_module_id(set->current, local));
    }
}

static void prepare_behavior_array(copy_set_t *set, const nmo_array_t *array)
{
    for (size_t i = 0; array != NULL && i < array->count; i++) {
        nmo_object_id_t local = nmo_behavior_ref_array_get_id(array, i);
        if (local != 0) {
            prepare(set, eng_module_id(set->current, local));
        }
    }
}

/*
 * CKBeObject::PrepareDependencies: its scripts (copying, those not locked)
 * and its attributes' parameters; deleting, both always.
 */
static void prepare_beobject(copy_set_t *set, nmo_object_t *object)
{
    nmo_engine_t *engine = set->engine;
    const nmo_beobject_state_t *be = (const nmo_beobject_state_t *)ancestor_state(
        engine, object, CKPGUID_BEOBJECT);
    if (be == NULL) {
        return;
    }
    uint32_t mask = class_dependencies(set->deps, NMO_CID_BEOBJECT);
    if (set->deleting || (mask & 1u)) {
        nmo_object_id_t owner = eng_module_id(set->current, nmo_object_get_id(object));
        int32_t index = eng_map_get(&engine->object_map, owner);
        if (index >= 0) {
            const eng_object_t *entry = &engine->objects.data[index];
            for (uint32_t i = 0; i < entry->script_count; ++i) {
                int32_t script = *eng_index(engine, entry->first_script + i);
                const eng_node_t *node = &engine->nodes.data[script];
                if (set->deleting || (node->flags & CKBEHAVIOR_LOCKED) == 0) {
                    prepare(set, node->id);
                }
            }
        }
    }
    if ((mask & 2u) || set->deleting) {
        nmo_object_id_t owner = eng_module_id(set->current, nmo_object_get_id(object));
        for (size_t a = 0; a < engine->attributes.values.count; a++) {
            const eng_attribute_t *attribute = &engine->attributes.values.data[a];
            if (attribute->object != owner || attribute->parameter == 0) continue;
            int32_t type = attribute->type;
            uint32_t flags = type >= 0 && (size_t)type < engine->attributes.types.count
                                 ? engine->attributes.types.data[type].flags
                                 : 0u;
            if ((flags & ATTRIBUTE_DO_NOT_COPY) == 0) {
                prepare(set, attribute->parameter);
            }
        }
    }
}

/* CKBehavior::PrepareDependencies: its IOs, links, sub-behaviors, operations and parameters */
static void prepare_behavior(copy_set_t *set, nmo_object_t *object)
{
    const nmo_behavior_state_t *state = (const nmo_behavior_state_t *)nmo_object_get_state(object);
    if (state == NULL) {
        return;
    }
    nmo_object_id_t target = nmo_behavior_target_parameter_id(state);
    if (target != 0) {
        prepare(set, eng_module_id(set->current, target));
    }
    prepare_behavior_array(set, &state->inputs);
    prepare_behavior_array(set, &state->outputs);
    prepare_behavior_array(set, &state->sub_behavior_links);
    prepare_behavior_array(set, &state->sub_behaviors);
    prepare_behavior_array(set, &state->operations);
    prepare_behavior_array(set, &state->in_parameters);
    prepare_behavior_array(set, &state->out_parameters);
    prepare_behavior_array(set, &state->local_parameters);
}

/* CKParameterOperation::PrepareDependencies: its two inputs and its output */
static void prepare_operation(copy_set_t *set, nmo_object_t *object)
{
    const nmo_parameteroperation_state_t *state =
        (const nmo_parameteroperation_state_t *)nmo_object_get_state(object);
    nmo_object_id_t ids[3] = {nmo_parameteroperation_in1_id(state),
                              nmo_parameteroperation_in2_id(state),
                              nmo_parameteroperation_out_id(state)};
    for (int i = 0; state != NULL && i < 3; i++) {
        if (ids[i] != 0) {
            prepare(set, eng_module_id(set->current, ids[i]));
        }
    }
}

/* RCK3dEntity::PrepareDependencies: meshes, children (the engine's), object animations */
static void prepare_3dentity(copy_set_t *set, nmo_object_t *object, nmo_object_id_t id)
{
    nmo_engine_t *engine = set->engine;
    const nmo_3dentity_state_t *state = (const nmo_3dentity_state_t *)ancestor_state(
        engine, object, CKPGUID_3DENTITY);
    uint32_t mask = class_dependencies(set->deps, NMO_CID_3DENTITY);
    if (state != NULL && (mask & 1u)) {
        for (uint32_t i = 0; i < state->mesh_count; i++) {
            prepare_ref(set, &state->mesh_ids[i]);
        }
    }
    int32_t entity = eng_entity_index(engine, id);
    if (entity >= 0 && (mask & 2u)) {
        for (int32_t c = engine->entities.data[entity].first_child; c >= 0;
             c = engine->entities.data[c].next_sibling) {
            prepare(set, engine->entities.data[c].id);
        }
    }
    if (state != NULL && (mask & 4u)) {
        for (uint32_t i = 0; i < state->animation_count; i++) {
            prepare_ref(set, &state->animation_ids[i]);
        }
    }
}

/* RCKMesh::PrepareDependencies: its materials */
static void prepare_mesh(copy_set_t *set, nmo_object_t *object)
{
    nmo_engine_t *engine = set->engine;
    const nmo_mesh_state_t *state = (const nmo_mesh_state_t *)ancestor_state(engine, object, CKPGUID_MESH);
    if (state == NULL || (class_dependencies(set->deps, NMO_CID_MESH) & 1u) == 0) {
        return;
    }
    nmo_object_id_t id = eng_module_id(set->current, nmo_object_get_id(object));
    const eng_mesh_copy_t *live = eng_mesh_copy_find(engine, id);
    if (live != NULL && live->groups != NULL) {
        for (int32_t i = 0; i < live->group_count; i++) prepare(set, live->groups[i]);
    } else {
        for (uint32_t i = 0; i < state->material_group_count; i++) {
            prepare_ref(set, &state->material_groups[i].material);
        }
    }
    if (live != NULL) {
        for (size_t i = 0; i < live->channels.count; i++) prepare(set, live->channels.data[i].material);
    } else {
        for (uint32_t i = 0; i < state->material_channel_count; i++) {
            prepare_ref(set, &state->material_channels[i].material);
        }
    }
}

/* RCKMaterial::PrepareDependencies: its textures, and its effect parameter always */
static void prepare_material(copy_set_t *set, nmo_object_t *object)
{
    const nmo_material_state_t *state = (const nmo_material_state_t *)ancestor_state(
        set->engine, object, CKPGUID_MATERIAL);
    if (state == NULL) {
        return;
    }
    if (class_dependencies(set->deps, NMO_CID_MATERIAL) & 1u) {
        for (int i = 0; i < 4; i++) {
            prepare_ref(set, &state->textures[i]);
        }
        nmo_engine_material_t runtime;
        nmo_object_id_t id = eng_module_id(set->current, nmo_object_get_id(object));
        if (nmo_engine_material(set->engine, id, &runtime)) prepare(set, runtime.texture);
    }
    prepare_ref(set, &state->effect_parameter);
}

/* CKGroup::PrepareDependencies: its objects (the engine's); deleting, not a level or scene */
static void prepare_group(copy_set_t *set, nmo_object_id_t id)
{
    if ((class_dependencies(set->deps, NMO_CID_GROUP) & 1u) == 0) {
        return;
    }
    int32_t count = nmo_engine_group_count(set->engine, id);
    for (int32_t i = 0; i < count; i++) {
        nmo_object_id_t member = nmo_engine_group_object(set->engine, id, i);
        uint32_t class_id = member != 0 ? (uint32_t)nmo_engine_object_class(set->engine, member) : 0u;
        if (set->deleting && (derives(set->engine, class_id, NMO_CID_LEVEL) ||
                              derives(set->engine, class_id, NMO_CID_SCENE))) {
            continue;
        }
        prepare(set, member);
    }
}

/* CKDataArray::PrepareDependencies: the objects of its object cells (not a level or scene) */
static void prepare_array(copy_set_t *set, nmo_object_id_t id)
{
    nmo_engine_t *engine = set->engine;
    const eng_array_t *array = eng_find_array(engine, id);
    if (set->deleting && array != NULL) {
        size_t count = array->row_count * array->column_count;
        for (size_t i = 0; i < count; i++) {
            if (array->cells[i].owns_parameter) prepare(set, array->cells[i].parameter);
        }
    }
    uint32_t mask = class_dependencies(set->deps, NMO_CID_DATAARRAY);
    if ((mask & 2u) == 0 || (mask & 1u) == 0) {
        return;
    }
    int32_t rows = nmo_engine_array_row_count(engine, id);
    int32_t columns = nmo_engine_array_column_count(engine, id);
    for (int32_t c = 0; c < columns; c++) {
        if (nmo_engine_array_column_type(engine, id, c) != CKARRAYTYPE_OBJECT) {
            continue;
        }
        for (int32_t r = 0; r < rows; r++) {
            nmo_engine_cell_t cell;
            if (nmo_engine_array_get_cell(engine, id, r, c, &cell) != NMO_OK || cell.value == 0) {
                continue;
            }
            uint32_t class_id = (uint32_t)nmo_engine_object_class(engine, cell.value);
            if (class_id != 0 && !derives(engine, class_id, NMO_CID_LEVEL) &&
                !derives(engine, class_id, NMO_CID_SCENE)) {
                prepare(set, cell.value);
            }
        }
    }
}

static void prepare_object(copy_set_t *set, nmo_object_t *object, nmo_object_id_t id);

/*
 * PrepareDependencies of an object: itself once, then what its classes
 * bring along, with the dynamic/static boundary of CKObject::PrepareDependencies.
 */
static void prepare(copy_set_t *set, nmo_object_id_t id)
{
    if (set->status != NMO_OK) return;
    nmo_engine_t *engine = set->engine;
    nmo_object_id_t local = 0;
    const eng_module_t *module = eng_module_of(engine, id, &local);
    if (module == NULL || eng_map_get(&set->index, id) >= 0) {
        return;
    }
    if (eng_map_get(&engine->destroyed, id) >= 0) return;
    nmo_object_t *object = nmo_object_repository_find_by_id(module->repo, local);
    if (object == NULL) return;
    bool dynamic = eng_is_dynamic(engine, id);
    if (set->parent_dynamic && !dynamic) return;
    if (set->ids.count > INT32_MAX || !reserve_collected_id(set) ||
        !eng_map_put(&set->index, id, (int32_t)set->ids.count)) {
        set->status = NMO_ERR_NOMEM;
        return;
    }
    set->ids.data[set->ids.count++] = id;
    const eng_module_t *outer = set->current;
    const bool outer_dynamic = set->parent_dynamic;
    set->current = module;
    set->parent_dynamic = dynamic;
    prepare_object(set, object, id);
    set->current = outer;
    set->parent_dynamic = outer_dynamic;
}

static void prepare_object(copy_set_t *set, nmo_object_t *object, nmo_object_id_t id)
{
    nmo_engine_t *engine = set->engine;
    uint32_t class_id = (uint32_t)nmo_object_get_class_id(object);
    /* RCKKeyedAnimation::PrepareDependencies always brings its channels,
     * including when no class dependency mask was requested. */
    if (class_id == NMO_CID_KEYEDANIMATION) {
        const nmo_keyedanimation_state_t *state = nmo_object_get_state(object);
        if (state != NULL) {
            for (uint32_t i = 0; state->animation_ids != NULL && i < state->animation_count; i++) {
                prepare_ref(set, &state->animation_ids[i]);
            }
        }
        return;
    }
    if (class_id == NMO_CID_BEHAVIOR) {
        prepare_behavior(set, object);
        return;
    }
    if (class_id == NMO_CID_PARAMETEROPERATION) {
        prepare_operation(set, object);
        return;
    }
    if (!derives(engine, class_id, NMO_CID_BEOBJECT)) {
        return;
    }
    prepare_beobject(set, object);
    if (derives(engine, class_id, NMO_CID_3DENTITY)) {
        prepare_3dentity(set, object, id);
        if (derives(engine,class_id,NMO_CID_TARGETCAMERA) && (class_dependencies(set->deps,NMO_CID_TARGETCAMERA) & 1u)) {
            prepare(set,eng_camera_target(engine,id));
        }
        if (derives(engine,class_id,NMO_CID_PLACE) && (class_dependencies(set->deps,NMO_CID_PLACE) & 1u)) {
            for (size_t i = 0; ; i++) {
                const eng_portal_list_t *links = eng_place_portals(engine,id);
                if (links == NULL || i >= links->count) break;
                prepare(set,links->data[i].portal);
            }
        }
        const nmo_sprite3d_state_t *sprite = derives(engine, class_id, NMO_CID_SPRITE3D)
            ? (const nmo_sprite3d_state_t *)ancestor_state(engine, object, CKPGUID_SPRITE3D)
            : NULL;
        if (sprite != NULL && (class_dependencies(set->deps, NMO_CID_SPRITE3D) & 1u)) {
            prepare_ref(set, &sprite->material);
        }
    } else if (derives(engine, class_id, NMO_CID_2DENTITY)) {
        uint32_t mask = class_dependencies(set->deps, NMO_CID_2DENTITY);
        const eng_2d_t *entity = eng_2d_entity(engine, id);
        if (entity != NULL && (mask & 1u)) prepare(set, entity->material);
        if (mask & 2u) {
            eng_load_2d_entities(engine);
            for (size_t i = 0; i < engine->render.entities_2d.count; i++) {
                const eng_2d_t *child = &engine->render.entities_2d.data[i];
                if (!child->destroyed && child->parent == id) prepare(set, child->id);
            }
        }
    } else if (derives(engine, class_id, NMO_CID_MESH)) {
        prepare_mesh(set, object);
    } else if (derives(engine, class_id, NMO_CID_MATERIAL)) {
        prepare_material(set, object);
    } else if (derives(engine, class_id, NMO_CID_GROUP)) {
        prepare_group(set, id);
    } else if (derives(engine, class_id, NMO_CID_DATAARRAY)) {
        prepare_array(set, id);
    }
    if (class_id == NMO_CID_CHARACTER) prepare(set,eng_character_floor_reference(engine,id));
}

/* ============================================================================
 * Copying
 * ============================================================================ */

/* The copy of an original of the set: its engine ID; 0 for none. */
static nmo_object_id_t copy_of(const copy_set_t *set, const nmo_object_id_t *copies,
                               nmo_object_id_t original)
{
    int32_t i = original != 0 ? eng_map_get(&set->index, original) : -1;
    return i >= 0 ? copies[i] : 0;
}

/* The model of a module, built again after its document changed. */
static nmo_status_t rebuild_model(eng_module_t *module)
{
    nmo_script_model_t *model = NULL;
    nmo_status_t status = nmo_script_model_build(module->document, module->engine->region_storage, &model);
    if (status != NMO_OK) {
        return status;
    }
    nmo_script_model_destroy(module->model);
    module->model = model;
    return NMO_OK;
}

static int32_t *duplicate_types(nmo_allocator_t *storage, const int32_t *types, uint32_t count)
{
    int32_t *copy = count > 0 ? eng_storage_calloc(storage, count, sizeof(int32_t)) : NULL;
    if (copy != NULL) {
        memcpy(copy, types, count * sizeof(int32_t));
    }
    return copy;
}

/*
 * The module the copies are in: the created objects' own (their IDs are in
 * its window), or a new one over the originals' document, for the IDs
 * [first, last]. Its index; -1 on failure.
 */
static int32_t copies_module(nmo_engine_t *engine, int32_t source, nmo_object_id_t first,
                             nmo_object_id_t last)
{
    eng_module_t *origin = &engine->modules.data[source];
    if (eng_module_has(origin, first) && eng_module_has(origin, last)) {
        return rebuild_model(origin) == NMO_OK ? source : -1;
    }
    eng_module_t module;
    memset(&module, 0, sizeof(module));
    module.engine = engine;
    module.owner = origin->owner;
    module.document = origin->document;
    module.repo = origin->repo;
    module.offset = eng_next_engine_id(engine) - first;
    module.limit = module.offset + last;
    module.first_local = first;
    module.last_local = last;
    module.message_types = duplicate_types(engine->region_storage, origin->message_types, origin->message_type_count);
    module.message_type_count = module.message_types != NULL ? origin->message_type_count : 0u;
    module.attribute_types = duplicate_types(engine->region_storage, origin->attribute_types, origin->attribute_type_count);
    module.attribute_type_count =
        module.attribute_types != NULL ? origin->attribute_type_count : 0u;
    eng_module_t *slot = NULL;
    if (module.message_type_count != origin->message_type_count ||
        module.attribute_type_count != origin->attribute_type_count ||
        nmo_script_model_build(module.document, engine->region_storage, &module.model) != NMO_OK ||
        !ENG_RUNTIME_PUSH(engine, engine->modules, slot)) {
        nmo_script_model_destroy(module.model);
        eng_storage_free(engine->region_storage, module.message_types);
        eng_storage_free(engine->region_storage, module.attribute_types);
        return -1;
    }
    *slot = module;
    return (int32_t)engine->modules.count - 1;
}

nmo_object_id_t eng_create_related_object_with_options(nmo_engine_t *engine, nmo_object_id_t model,
    uint32_t class_id, const char *name, bool dynamic)
{
    const eng_module_t *module = eng_module_of(engine, model, NULL);
    if (module == NULL) return 0;
    int32_t source = eng_module_owner_index(engine, module);
    if (eng_own_module(engine, source) != NMO_OK) return 0;
    nmo_object_id_t local = 0;
    if (nmo_document_live_create_object(engine->modules.data[source].live, (nmo_class_id_t)class_id,
                                        name != NULL ? name : "", NMO_GUID(0u, 0u), &local) != NMO_OK) return 0;
    int32_t range = copies_module(engine, source, local, local);
    if (range < 0 || eng_load_range(engine, range, local, local) != NMO_OK) return 0;
    nmo_object_id_t id = eng_module_id(&engine->modules.data[range], local);
    if (dynamic) eng_mark_dynamic(engine,id);
    return id;
}

nmo_object_id_t eng_create_related_object(nmo_engine_t *engine, nmo_object_id_t model, uint32_t class_id)
{
    bool dynamic = false;
    for (size_t i = 0; i < engine->dynamic.objects.count; i++) if (engine->dynamic.objects.data[i] == model) { dynamic = true; break; }
    return eng_create_related_object_with_options(engine,model,class_id,"",dynamic);
}

/* CKBehavior::Copy and friends: the runtime state of the behaviors, IOs and links. */
static void copy_behavior_state(nmo_engine_t *engine, const copy_set_t *set,
                                const nmo_object_id_t *copies,
                                nmo_object_id_t original, nmo_object_id_t copy)
{
    int32_t from = eng_map_get(&engine->node_map, original), to = eng_map_get(&engine->node_map, copy);
    if (from >= 0 && to >= 0) {
        const eng_node_t *source = &engine->nodes.data[from];
        eng_node_t *dest = &engine->nodes.data[to];
        dest->flags = source->flags & ~(uint32_t)(CKBEHAVIOR_RESERVED0 | CKBEHAVIOR_EXECUTEDLASTFRAME);
        nmo_object_id_t owner = copy_of(set, copies, source->owner);
        dest->owner = owner != 0 ? owner : source->owner;
        if (source->block != NULL) {
            dest->block = source->block;
            dest->fn = source->fn;
        }
        return;
    }
    from = eng_map_get(&engine->io_map, original);
    to = eng_map_get(&engine->io_map, copy);
    if (from >= 0 && to >= 0) {
        engine->ios.data[to].active = engine->ios.data[from].active;
    }
}

/* A parameter's value at the copy, its object pointed at the copy when there is one. */
static void copy_param_value(nmo_engine_t *engine, const copy_set_t *set,
                             const nmo_object_id_t *copies, nmo_object_id_t original,
                             nmo_object_id_t copy)
{
    int32_t from = eng_map_get(&engine->param_map, original), to = eng_map_get(&engine->param_map, copy);
    if (from < 0 || to < 0) {
        return;
    }
    eng_param_t *source = &engine->params.data[from];
    eng_param_t *dest = &engine->params.data[to];
    dest->setting = source->setting;
    /* CKParameterOut::Copy temporarily has no destinations. Copying a value
     * cannot publish it to live parameters outside the copied graph. */
    if (source->data == NULL || eng_param_copy_value(engine, dest, source, false) != NMO_OK) {
        return;
    }
    if (nmo_guid_equals(dest->type,CKPGUID_OBJECTARRAY)) {
        for (size_t i = 0; i < dest->size/4; i++) {
            nmo_object_id_t id;
            memcpy(&id,dest->data+4*i,4);
            nmo_object_id_t mapped = copy_of(set,copies,id);
            if (mapped != 0) memcpy(dest->data+4*i,&mapped,4);
        }
    }
    if (dest->type_desc != NULL && dest->type_desc->object_class_id > 0 &&
        dest->size >= sizeof(uint32_t)) {
        uint32_t id = 0;
        memcpy(&id, dest->data, sizeof(id));
        nmo_object_id_t mapped = copy_of(set, copies, id);
        if (mapped != 0) {
            id = (uint32_t)mapped;
            memcpy(dest->data, &id, sizeof(id));
        }
    }
}

/* RCK3dEntity::Copy: the original's matrices, under its parent's copy (or its parent). */
static void copy_entity(nmo_engine_t *engine, const copy_set_t *set, const nmo_object_id_t *copies,
                        nmo_object_id_t original, nmo_object_id_t copy)
{
    int32_t from = eng_entity_index(engine, original), to = eng_entity_index(engine, copy);
    if (from < 0 || to < 0) {
        return;
    }
    int32_t parent = engine->entities.data[from].parent;
    nmo_object_id_t parent_id = parent >= 0 ? engine->entities.data[parent].id : 0;
    nmo_object_id_t parent_copy = copy_of(set, copies, parent_id);
    int32_t new_parent = eng_entity_index(engine, parent_copy != 0 ? parent_copy : parent_id);
    eng_entity_set_parent(engine, to, new_parent, true);
    eng_matrix_t world = engine->entities.data[from].world;
    engine->entities.data[to].animation_lod = engine->entities.data[from].animation_lod;
    engine->entities.data[to].entity_flags = engine->entities.data[from].entity_flags;
    engine->entities.data[to].scene_active = false; /* CopySession activates it when it joins its source's scene. */
    engine->entities.data[to].moveable_flags = (engine->entities.data[to].moveable_flags & ~CK_3DENTITY_IGNOREANIMATION) |
        (engine->entities.data[from].moveable_flags & CK_3DENTITY_IGNOREANIMATION);
    nmo_object_id_t exclusive = engine->entities.data[from].exclusive_animation;
    nmo_object_id_t exclusive_copy = copy_of(set, copies, exclusive);
    engine->entities.data[to].exclusive_animation = exclusive_copy != 0 ? exclusive_copy : exclusive;
    eng_entity_set_world_matrix(engine, to, &world, true);
}

static nmo_object_id_t remap_copy_reference(const copy_set_t *set, const nmo_object_id_t *copies,
                                             nmo_object_id_t reference, bool remap)
{
    nmo_object_id_t mapped = remap ? copy_of(set, copies, reference) : 0;
    return mapped != 0 ? mapped : reference;
}

static void copy_render_values(nmo_engine_t *engine, const copy_set_t *set,
                               const nmo_object_id_t *copies, nmo_object_id_t original,
                               nmo_object_id_t copy)
{
    eng_mesh_copy_t *mesh = eng_mesh_copy_find(engine, copy);
    if (mesh != NULL && (class_dependencies(set->deps, NMO_CID_MESH) & 1u) != 0) {
        for (int32_t i = 0; mesh->groups != NULL && i < mesh->group_count; i++) {
            mesh->groups[i] = remap_copy_reference(set, copies, mesh->groups[i], true);
        }
        for (size_t i = 0; i < mesh->channels.count; i++) {
            nmo_engine_channel_t *channel = &mesh->channels.data[i];
            channel->material = remap_copy_reference(set, copies, channel->material, true);
        }
    }
    nmo_engine_material_t material;
    if (nmo_engine_material(engine, original, &material)) {
        eng_material_t *dest = eng_material(engine, copy);
        if (dest != NULL) {
            material.texture = remap_copy_reference(set, copies, material.texture,
                (class_dependencies(set->deps, NMO_CID_MATERIAL) & 1u) != 0);
            material.texgen_referential = remap_copy_reference(set, copies,
                                                               material.texgen_referential, true);
            dest->desc = material;
        }
    }
    const eng_light_t *light = eng_light(engine, original);
    if (light != NULL) {
        eng_light_t state = *light;
        eng_light_t *dest = eng_light(engine, copy);
        if (dest != NULL) {
            state.id = copy;
            nmo_object_id_t target = remap_copy_reference(set, copies, state.target,
                (class_dependencies(set->deps, NMO_CID_TARGETLIGHT) & 1u) != 0);
            state.target = dest->target;
            *dest = state;
            eng_set_light_target(engine, copy, target);
        }
    }
    const eng_2d_t *entity = eng_2d_entity(engine, original);
    if (entity != NULL) {
        eng_2d_t state = *entity;
        eng_2d_t *dest = eng_2d_entity(engine, copy);
        if (dest != NULL) {
            uint32_t mask = class_dependencies(set->deps, NMO_CID_2DENTITY);
            state.id = copy;
            state.parent = remap_copy_reference(set, copies, state.parent, (mask & 2u) != 0);
            state.material = remap_copy_reference(set, copies, state.material, (mask & 1u) != 0);
            *dest = state;
        }
    }
    int32_t visibility = eng_object_visibility(engine, original);
    if (visibility != eng_object_visibility(engine, copy)) {
        eng_set_object_visibility(engine, copy, visibility);
    }
}

/* CKBehaviorLink::Copy copies the countdown but clears IN_DELAYED_LIST.
 * BehaviorGraphData copies its queue separately, in order, including duplicates. */
static nmo_status_t copy_links(nmo_engine_t *engine, const copy_set_t *set,
                               const nmo_object_id_t *copies, size_t first_link)
{
    if (first_link == engine->links.count) return NMO_OK;
    eng_map_t links = {0};
    nmo_status_t status = NMO_OK;
    for (size_t i = first_link; i < engine->links.count; i++) {
        if (eng_map_put(&links, engine->links.data[i].id, (int32_t)i)) continue;
        status = NMO_ERR_NOMEM;
        goto done;
    }
    for (size_t l = 0; l < first_link; l++) {
        const eng_link_t *original = &engine->links.data[l];
        nmo_object_id_t copy_id = copy_of(set, copies, original->id);
        int32_t copied = eng_map_get(&links, copy_id);
        if (copied >= 0) {
            engine->links.data[copied].delay = original->delay;
            engine->links.data[copied].in_delayed_list = false;
        }
    }
    for (size_t i = 0; i < set->ids.count; i++) {
        int32_t from = eng_map_get(&engine->node_map, set->ids.data[i]);
        int32_t to = eng_map_get(&engine->node_map, copies[i]);
        if (from < 0 || to < 0) continue;
        const eng_node_t *original = &engine->nodes.data[from];
        eng_node_t *graph = &engine->nodes.data[to];
        for (uint32_t q = 0; q < original->delayed_count; q++) {
            int32_t pending = *eng_index(engine, original->first_delayed + q);
            nmo_object_id_t id = engine->links.data[pending].id;
            int32_t copied = eng_map_get(&links, copy_of(set, copies, id));
            if (copied >= 0 && !eng_append_delayed_link(engine, graph, copied)) {
                status = NMO_ERR_NOMEM;
                goto done;
            }
        }
    }
done:
    free(links.slots);
    return status;
}

/* Whether a script is active in the scene: running, or to run from the next frame. */
static bool script_active(const nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t node = eng_map_get(&engine->node_map, id);
    if (node < 0) {
        return false;
    }
    uint32_t flags = engine->nodes.data[node].flags;
    return (flags & CKBEHAVIOR_DEACTIVATENEXTFRAME) == 0 &&
           (flags & (CKBEHAVIOR_ACTIVE | CKBEHAVIOR_ACTIVATENEXTFRAME)) != 0;
}

static int compare_ids(const void *a, const void *b)
{
    nmo_object_id_t x = *(const nmo_object_id_t *)a, y = *(const nmo_object_id_t *)b;
    return x < y ? -1 : x > y;
}

/* The repository's object IDs, ascending, as a heap array of `*out_count` */
static nmo_object_id_t *repository_ids(nmo_object_repository_t *repo, size_t *out_count)
{
    size_t count = nmo_object_repository_get_count(repo);
    *out_count = count;
    nmo_object_id_t *ids = count > 0 ? (nmo_object_id_t *)malloc(count * sizeof(*ids)) : NULL;
    if (ids == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < count; i++) {
        ids[i] = nmo_object_get_id(nmo_object_repository_get_by_index(repo, i));
    }
    qsort(ids, count, sizeof(*ids), compare_ids);
    return ids;
}

/* Whether a class's own default options (CKClassRegisterDefaultOptions) have
   CK_GENERALOPTIONS_NODUPLICATENAMECHECK or _AUTOMATICUSECURRENT: its copies keep their names */
static bool class_keeps_copy_names(uint32_t class_id)
{
    switch (class_id) {
    case NMO_CID_PARAMETERIN: case NMO_CID_PARAMETEROUT: case NMO_CID_PARAMETEROPERATION:
    case NMO_CID_BEHAVIORLINK: case NMO_CID_BEHAVIOR: case NMO_CID_BEHAVIORIO:
    case NMO_CID_KINEMATICCHAIN: case NMO_CID_OBJECTANIMATION: case NMO_CID_LEVEL:
    case NMO_CID_PARAMETERLOCAL: case NMO_CID_PARAMETER: case NMO_CID_INTERFACEOBJECTMANAGER:
    case NMO_CID_LAYER:
        return true;
    default:
        return false;
    }
}

/*
 * CKContext::GetObjectSecureName: the name without three trailing digits,
 * then the next number (three digits at least) after the highest one the
 * objects of exactly that class carry after it, or the name as it is when
 * none starts with it. A heap string; NULL out of memory.
 */
static char *secure_name(const nmo_engine_t *engine, const char *name, uint32_t class_id)
{
    size_t length = strlen(name);
    int highest = -1;
    if (length > 3 && isdigit((unsigned char)name[length - 3]) &&
        isdigit((unsigned char)name[length - 2]) && isdigit((unsigned char)name[length - 1])) {
        highest = atoi(name + length - 3);
        length -= 3;
    }
    for (size_t m = 0; m < engine->modules.count; m++) {
        const eng_module_t *module = &engine->modules.data[m];
        size_t count = module->repo != NULL ? nmo_object_repository_get_count(module->repo) : 0u;
        for (size_t i = 0; i < count; i++) {
            const nmo_object_t *object = nmo_object_repository_get_by_index(module->repo, i);
            if (object == NULL) continue;
            nmo_object_id_t local = nmo_object_get_id(object);
            nmo_object_id_t eng_id = eng_module_id(module, local);
            const char *other = nmo_engine_object_name(engine, eng_id);
            if (other == NULL || (uint32_t)nmo_object_get_class_id(object) != class_id ||
                !eng_module_has(module, local) ||
                eng_map_get(&engine->destroyed, eng_id) >= 0 ||
                strncmp(other, name, length) != 0) {
                continue;
            }
            int number = other[length] != '\0' ? atoi(other + length) : 0;
            highest = number > highest ? number : highest;
        }
    }
    int size = highest < 0 ? (int)length : snprintf(NULL, 0, "%.*s%03d", (int)length, name, highest + 1);
    char *secure = size >= 0 ? (char *)malloc((size_t)size + 1u) : NULL;
    if (secure != NULL && highest < 0) {
        memcpy(secure, name, length);
        secure[length] = '\0';
    } else if (secure != NULL) {
        snprintf(secure, (size_t)size + 1u, "%.*s%03d", (int)length, name, highest + 1);
    }
    return secure;
}

/*
 * CKObject::Copy's name: the original's with CK_DEPENDENCIES_COPY_OBJECT_NAME
 * (made unique with CK_DEPENDENCIES_COPY_OBJECT_UNIQUENAME, unless the class
 * keeps names), else none but for shared names and parameter ins and outs.
 * The dependencies read are CKObject's, whatever the copy's class.
 */
static nmo_status_t name_copy(nmo_engine_t *engine, nmo_object_repository_t *repo,
                              nmo_object_id_t local, const eng_dependencies_t *deps)
{
    nmo_object_t *object = nmo_object_repository_find_by_id(repo, local);
    const char *name = object != NULL ? nmo_object_get_name(object) : NULL;
    if (name == NULL) {
        return NMO_OK;
    }
    uint32_t class_id = (uint32_t)nmo_object_get_class_id(object);
    uint32_t dependencies = class_dependencies(deps, NMO_CID_OBJECT);
    if ((dependencies & 1u) == 0) {
        if ((nmo_object_get_flags(object) & CK_OBJECT_NAMESHARED) != 0 ||
            class_id == NMO_CID_PARAMETEROUT || class_id == NMO_CID_PARAMETERIN) {
            return NMO_OK;
        }
        return nmo_object_repository_rename(repo, local, NULL);
    }
    if (class_keeps_copy_names(class_id) || (dependencies & 2u) == 0) {
        return NMO_OK;
    }
    char *secure = secure_name(engine, name, class_id);
    if (secure == NULL) {
        return NMO_ERR_NOMEM;
    }
    nmo_status_t status = nmo_object_repository_rename(repo, local, secure);
    free(secure);
    return status;
}

static nmo_status_t copy_session(nmo_engine_t *engine, int32_t source,
                                 const copy_set_t *set, nmo_object_id_t *copies, bool dynamic)
{
    const eng_module_t *module = &engine->modules.data[source];
    nmo_object_repository_t *repo = module->repo;
    int32_t owner = module->owner;
    size_t count = 0;
    for (size_t i = 0; i < set->ids.count; i++) {
        const eng_module_t *origin = eng_module_of(engine, set->ids.data[i], NULL);
        if (origin != NULL && origin->owner == owner) count++;
    }
    if (count == 0) return NMO_OK;
    nmo_allocator_t *allocator = engine->runtime_allocator;
    nmo_object_id_t *locals = nmo_alloc(allocator, count * sizeof(*locals), _Alignof(nmo_object_id_t));
    size_t *indices = nmo_alloc(allocator, count * sizeof(*indices), _Alignof(size_t));
    nmo_status_t status = NMO_ERR_NOMEM;
    if (locals == NULL || indices == NULL) goto done;
    size_t selected = 0;
    for (size_t i = 0; i < set->ids.count; i++) {
        nmo_object_id_t local;
        const eng_module_t *origin = eng_module_of(engine, set->ids.data[i], &local);
        if (origin != NULL && origin->owner == owner) {
            indices[selected] = i;
            locals[selected++] = local;
        }
    }

    /* The session assigns copy IDs in request order. Discover them before a
     * copied object's live state or callbacks can observe the results. */
    size_t before = 0, after = 0;
    nmo_object_id_t *existing = repository_ids(repo, &before);
    if (existing == NULL && before != 0) goto done;
    status = nmo_document_live_copy_objects(module->live, locals, count, 0u, NULL);
    nmo_object_id_t *now = status == NMO_OK ? repository_ids(repo, &after) : NULL;
    if (status == NMO_OK && (now == NULL || after != before + count)) {
        status = now == NULL ? NMO_ERR_NOMEM : NMO_ERR_INVALID_STATE;
    }
    size_t added = 0;
    for (size_t i = 0; status == NMO_OK && i < after; i++) {
        if (bsearch(&now[i], existing, before, sizeof(*existing), compare_ids) == NULL && added < count) {
            locals[added++] = now[i];
        }
    }
    free(existing);
    free(now);
    if (status != NMO_OK) goto done;
    if (added != count) {
        status = NMO_ERR_INVALID_STATE;
        goto done;
    }
    int32_t copied_module = copies_module(engine, source, locals[0], locals[count - 1u]);
    if (copied_module < 0) {
        status = NMO_ERR_NOMEM;
        goto done;
    }
    status = eng_load_range(engine, copied_module, locals[0], locals[count - 1u]);
    if (status != NMO_OK) goto done;
    for (size_t i = 0; i < count; i++) {
        status = name_copy(engine, repo, locals[i], set->deps);
        if (status != NMO_OK) goto done;
        copies[indices[i]] = eng_module_id(&engine->modules.data[copied_module], locals[i]);
        if (dynamic) eng_mark_dynamic(engine, copies[indices[i]]);
    }
done:
    nmo_free(allocator, indices);
    nmo_free(allocator, locals);
    return status;
}

static nmo_status_t finish_copy(nmo_engine_t *engine, const copy_set_t *set,
                                const nmo_object_id_t *copies, eng_array_t *arrays,
                                size_t first_node, size_t first_object, size_t first_link, bool activate)
{
    const size_t n = set->ids.count;
    const eng_dependencies_t *deps = set->deps;
    nmo_status_t status = NMO_OK;
    /* Copies are in no scene until added to one, as after a load */
    for (size_t o = first_object; o < engine->objects.count; o++) {
        engine->objects.data[o].active = false;
    }
    eng_bind_blocks(engine, first_node);

    for (size_t i = 0; i < n; i++) {
        int32_t owner = eng_map_get(&engine->object_map, set->ids.data[i]);
        if (owner < 0) continue;
        const eng_object_t *source = &engine->objects.data[owner];
        uint32_t first = 0, count = 0;
        if (source->script_count != 0 && (class_dependencies(deps, NMO_CID_BEOBJECT) & 1u)) {
            first = eng_alloc_indexes(engine, source->script_count);
            if (first == UINT32_MAX) return NMO_ERR_NOMEM;
            for (uint32_t s = 0; s < source->script_count; s++) {
                int32_t node = *eng_index(engine, source->first_script + s);
                nmo_object_id_t script = copy_of(set, copies, engine->nodes.data[node].id);
                int32_t index = script != 0 ? eng_map_get(&engine->node_map, script) : -1;
                if (index >= 0) *eng_index(engine, first + count++) = index;
            }
        }
        if (!eng_install_copied_scripts(engine, copies[i], first, count)) return NMO_ERR_NOMEM;
    }

    /* Each copy takes its original's state (Copy, then RemapDependencies) */
    for (size_t i = 0; i < n; i++) {
        nmo_object_id_t original = set->ids.data[i], copy = copies[i];
        copy_behavior_state(engine, set, copies, original, copy);
        copy_param_value(engine, set, copies, original, copy);
        uint32_t class_id = (uint32_t)nmo_engine_object_class(engine, original);
        if ((class_id == NMO_CID_GRID || class_id == NMO_CID_LAYER) &&
            !eng_grid_copy_values(engine, original, copy)) {
            status = NMO_ERR_NOMEM;
            goto done;
        }
        if ((class_id == NMO_CID_MESH && !eng_copy_mesh_values(engine, original, copy)) ||
            (class_id == NMO_CID_WAVESOUND && !eng_copy_sound_manager(engine, original, copy)) ||
            (derives(engine, class_id, NMO_CID_TEXTURE) && !eng_copy_texture(engine, original, copy))) {
            status = NMO_ERR_NOMEM;
            goto done;
        }
        eng_copy_attributes(engine, original, copy, set->ids.data, copies, n);
        eng_copy_camera_state(engine, original, copy);
        eng_copy_sprite3d(engine, original, copy, set->ids.data, copies, n);
        eng_copy_curve_properties(engine, original, copy);
        eng_copy_curve_points(engine, original, copy, set->ids.data, copies, n);
        eng_copy_curvepoint_properties(engine, original, copy);
        eng_copy_place_portals(engine,original,copy,set->ids.data,copies,n,(class_dependencies(deps,NMO_CID_PLACE) & 1u) != 0);
        if (arrays != NULL && arrays[i].id != 0) eng_install_array_copy(engine, copy, &arrays[i]);
        eng_copy_group(engine, original, copy, set->ids.data, copies, n);
        eng_copy_animation(engine, original, copy, set->ids.data, copies, n);
        eng_copy_animation_keys(engine,original,copy,(class_dependencies(deps,NMO_CID_CHARACTER) & 1u) != 0);
        eng_copy_kinematic_chain(engine, original, copy, set->ids.data, copies, n);
        eng_copy_character(engine, original, copy, set->ids.data, copies, n,
            (class_dependencies(deps, NMO_CID_3DENTITY) & 4u) != 0 ||
            (class_dependencies(deps, NMO_CID_CHARACTER) & 1u) != 0);
    }
    if ((class_dependencies(deps, NMO_CID_BEOBJECT) & 4u) != 0) {
        for (size_t i = 0; i < n; i++) {
            if (derives(engine, (uint32_t)nmo_engine_object_class(engine, copies[i]), NMO_CID_BEOBJECT)) {
                eng_group_join(engine, set->ids.data[i], copies[i]);
            }
        }
    }
    for (size_t i = 0; i < n; i++) {
        copy_entity(engine, set, copies, set->ids.data[i], copies[i]);
        copy_render_values(engine, set, copies, set->ids.data[i], copies[i]);
    }
    /* Target setters update entity flags after the copied entity state is in place. */
    for (size_t i = 0; i < n; i++) eng_copy_camera_target(engine,set->ids.data[i],copies[i],set->ids.data,copies,n);
    status = copy_links(engine, set, copies, first_link);
    if (status != NMO_OK) goto done;

    /* CKBehavior::RemapDependencies sends ATTACH to owned building blocks
     * after remapping their references. The callback cannot veto the copy. */
    for (size_t i = 0; i < n; i++) {
        int32_t index = eng_map_get(&engine->node_map, copies[i]);
        if (index < 0) continue;
        eng_update_myself(engine, index);
        if (engine->nodes.data[index].owner != 0 &&
            (engine->nodes.data[index].flags & CKBEHAVIOR_BUILDINGBLOCK) != 0) {
            eng_block_callback(engine, index, NMO_ENGINE_MSG_ATTACH);
        }
    }

    /* The copies join the level scene with their originals, active as asked or as they were */
    for (size_t i = 0; i < n; i++) {
        nmo_object_id_t original = set->ids.data[i], copy = copies[i];
        uint32_t class_id = (uint32_t)nmo_engine_object_class(engine, copy);
        if (class_id == NMO_CID_BEHAVIOR && engine->has_level_scene) {
            bool include_additional = (deps->classes[NMO_CID_SCENEOBJECT] & COPY_SCENEOBJECT_SCENES) != 0;
            if (!eng_copy_related_script_scenes(engine, original, copy, include_additional)) {
                status = NMO_ERR_NOMEM;
                goto done;
            }
            continue;
        }
        if (!eng_scene_contains(&engine->level_scene, original) && engine->has_level_scene) {
            continue;
        }
        eng_add_to_level_scene(engine, copy);
        if (class_id == NMO_CID_BEHAVIOR) {
            if (script_active(engine, original)) {
                nmo_engine_activate_script(engine, copy, true, true);
            }
        } else if (derives(engine, class_id, NMO_CID_BEOBJECT) &&
                   (activate || nmo_engine_object_is_active(engine, original))) {
            nmo_engine_activate_object(engine, copy, true);
        }
    }
    return NMO_OK;
done:
    return status;
}

nmo_status_t eng_copy_objects(nmo_engine_t *engine, const nmo_object_id_t *ids, int32_t count,
                              const eng_dependencies_t *deps, bool activate, bool dynamic,
                              nmo_object_id_t *out_copies)
{
    eng_dependencies_t defaults;
    if (deps == NULL) {
        eng_default_copy_dependencies(&defaults);
        deps = &defaults;
    }
    copy_set_t set = {.engine = engine, .deps = deps};
    for (int32_t i = 0; i < count; i++) {
        out_copies[i] = 0;
        prepare(&set, ids[i]);
    }
    nmo_allocator_t *allocator = engine->runtime_allocator;
    eng_array_t *arrays = NULL;
    nmo_object_id_t *copies = NULL;
    nmo_status_t status = set.status;
    size_t n = set.ids.count;
    if (status != NMO_OK || n == 0) goto done;
    copies = nmo_alloc_zeroed_array(allocator, n, sizeof(*copies), _Alignof(nmo_object_id_t));
    if (copies == NULL) {
        status = NMO_ERR_NOMEM;
        goto done;
    }
    for (size_t i = 0; i < n; i++) {
        const eng_array_t *array = eng_find_array(engine, set.ids.data[i]);
        if (array == NULL) continue;
        if (arrays == NULL) {
            arrays = nmo_alloc_zeroed_array(allocator, n, sizeof(*arrays), _Alignof(eng_array_t));
        }
        if (arrays == NULL || !eng_array_clone(engine, &arrays[i], array, true)) {
            status = NMO_ERR_NOMEM;
            goto done;
        }
        arrays[i].id = array->id;
    }
    size_t first_node = engine->nodes.count, first_object = engine->objects.count;
    size_t first_link = engine->links.count;
    /* Libraries allocate copies in their own sessions, but all runtime
     * references resolve against the same map before any ATTACH callback. */
    for (size_t i = 0; i < n; i++) {
        if (copies[i] != 0) continue;
        const eng_module_t *module = eng_module_of(engine, set.ids.data[i], NULL);
        if (module == NULL) {
            status = NMO_ERR_INVALID_STATE;
            goto done;
        }
        int32_t source = eng_module_owner_index(engine, module);
        if (engine->modules.data[source].live == NULL) {
            status = eng_own_module(engine, source);
            if (status != NMO_OK) goto done;
        }
        status = copy_session(engine, source, &set, copies, dynamic);
        if (status != NMO_OK) goto done;
    }
    status = finish_copy(engine, &set, copies, arrays, first_node, first_object, first_link, activate);
    if (status == NMO_OK) {
        for (int32_t i = 0; i < count; i++) out_copies[i] = copy_of(&set, copies, ids[i]);
    }
done:
    if (arrays != NULL) {
        for (size_t i = 0; i < n; i++) eng_array_release(&arrays[i]);
        nmo_free(allocator, arrays);
    }
    nmo_free(allocator, copies);
    release_copy_set(&set);
    return status;
}

static void collect_deletions(copy_set_t *set, const nmo_object_id_t *ids, int32_t count,
                              const eng_dependencies_t *deps)
{
    set->index.allocator = set->engine->runtime_allocator;
    eng_dependencies_t defaults;
    if (deps == NULL) {
        default_delete_dependencies(&defaults);
        deps = &defaults;
    }
    set->deps = deps;
    for (int32_t i = 0; i < count; i++) {
        prepare(set, ids[i]);
    }
    set->deps = NULL;
}

static eng_retired_parameter_value_t *take_retired_values(nmo_engine_t *engine, size_t *count)
{
    eng_retired_parameter_value_t *values = engine->dynamic.retired_values.data;
    *count = engine->dynamic.retired_values.count;
    engine->dynamic.retired_values.data = NULL;
    engine->dynamic.retired_values.count = engine->dynamic.retired_values.capacity = 0;
    return values;
}

static void destroy_retired_values(nmo_engine_t *engine, eng_retired_parameter_value_t *values,
                                   size_t count, bool temporary)
{
    for (size_t i = 0; i < count; i++) {
        const eng_retired_parameter_value_t *value = &values[i];
        if (value->temporary != temporary) continue;
        if (value->parameter != 0) {
            eng_destroy_object_now(engine, value->parameter);
        } else {
            eng_notify_value_delete(engine, value->type, value->data, value->size);
            eng_storage_free(engine->region_storage, value->data);
        }
    }
}

void eng_finish_parameter_storage_deletions(nmo_engine_t *engine)
{
    size_t count;
    eng_retired_parameter_value_t *values = take_retired_values(engine, &count);
    destroy_retired_values(engine, values, count, false);
    destroy_retired_values(engine, values, count, true);
    nmo_free(engine->runtime_allocator, values);
}

static nmo_status_t prepare_deletions(copy_set_t *set, bool flush_retired,
                                      eng_array_shortcut_copy_t **shortcuts)
{
    if (set->status != NMO_OK) return set->status;
    const eng_dynamic_t *dynamic = &set->engine->dynamic;
    size_t retirements = set->ids.count;
    for (size_t i = 0; flush_retired && i < dynamic->retired_values.count; i++) {
        if (dynamic->retired_values.data[i].parameter != 0) retirements++;
    }
    return eng_prepare_array_shortcuts(set->engine, &set->index, retirements, shortcuts);
}

static void finish_deletions(copy_set_t *set, eng_array_shortcut_copy_t *shortcuts,
                              bool flush_retired, bool check_attributes)
{
    nmo_engine_t *engine = set->engine;
    size_t value_count = 0;
    eng_retired_parameter_value_t *values = flush_retired ? take_retired_values(engine, &value_count) : NULL;
    if (flush_retired) {
        check_attributes = engine->dynamic.removed_attribute_parameter;
        engine->dynamic.removed_attribute_parameter = false;
    }
    /* CKBehavior::PrepareDependencies sends DETACH without honoring a veto.
     * Every object in the batch is still live during these notifications. */
    engine->dynamic.preparing_delete = true;
    for (size_t i = 0; i < set->ids.count; ++i) {
        int32_t index = eng_map_get(&engine->node_map, set->ids.data[i]);
        if (index >= 0 && eng_find_object(engine, engine->nodes.data[index].owner) != NULL) {
            eng_block_callback(engine, index, NMO_ENGINE_MSG_DETACH);
        }
    }
    eng_managers_sequence_to_be_deleted(engine, set->ids.data, set->ids.count);
    destroy_retired_values(engine, values, value_count, false);
    for (size_t i = 0; i < set->ids.count; ++i) {
        eng_notify_parameter_delete(engine, set->ids.data[i]);
    }
    eng_apply_array_shortcuts(engine, shortcuts);
    for (size_t i = 0; i < set->ids.count; ++i) {
        nmo_object_id_t id = set->ids.data[i];
        eng_retire_object_attributes(engine, id);
        eng_array_t *array = eng_find_array(engine, id);
        if (array != NULL) eng_retire_array_in_batch(engine, array);
    }
    for (size_t i = 0; i < set->ids.count; ++i) {
        eng_destroy_object_now(engine, set->ids.data[i]);
    }
    if (set->ids.count != 0 || check_attributes) {
        eng_prune_deleted_parameter_refs(engine);
        eng_prune_deleted_array_refs(engine);
        /* The object manager flushes notifying deletions before its temporary
         * bucket. Detached DataArray parameters still take part in the checks. */
        for (size_t i = 0; i < value_count; i++) {
            const eng_retired_parameter_value_t *value = &values[i];
            if (!value->temporary || value->parameter != 0) continue;
            const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(engine->types, value->type);
            eng_check_parameter_value(engine, 0, value->type, type, value->data, value->size);
        }
    }
    destroy_retired_values(engine, values, value_count, true);
    nmo_free(engine->runtime_allocator, values);
    engine->dynamic.preparing_delete = false;
    eng_engine_finish_shutdown(engine);
}

void eng_check_after_attribute_deletion(nmo_engine_t *engine)
{
    if (eng_should_defer_deletion(engine)) {
        engine->dynamic.removed_attribute_parameter = true;
    } else {
        copy_set_t set = {.engine = engine, .deleting = true};
        finish_deletions(&set, NULL, false, true);
    }
}

static nmo_status_t queue_deletion(nmo_engine_t *engine, const nmo_object_id_t *ids, int32_t count,
                                   const eng_dependencies_t *deps)
{
    if ((size_t)count > (SIZE_MAX - sizeof(eng_delete_request_t)) / sizeof(*ids)) return NMO_ERR_NOMEM;
    size_t bytes = (size_t)count * sizeof(*ids);
    eng_delete_request_t *request = nmo_alloc(engine->runtime_allocator,
        sizeof(*request) + bytes, _Alignof(eng_delete_request_t));
    if (request == NULL) return NMO_ERR_NOMEM;
    eng_dependencies_t *options = NULL;
    if (deps != NULL) {
        options = nmo_alloc(engine->runtime_allocator, sizeof(*options), _Alignof(eng_dependencies_t));
        if (options == NULL) {
            nmo_free(engine->runtime_allocator, request);
            return NMO_ERR_NOMEM;
        }
        *options = *deps;
    }
    request->next = NULL;
    request->count = count;
    request->deps = options;
    memcpy(request->ids, ids, bytes);
    if (engine->dynamic.last_deferred != NULL) {
        engine->dynamic.last_deferred->next = request;
    } else {
        engine->dynamic.first_deferred = request;
    }
    engine->dynamic.last_deferred = request;
    return NMO_OK;
}

bool eng_should_defer_deletion(const nmo_engine_t *engine)
{
    return engine->dynamic.defer || engine->dynamic.preparing_delete || engine->owner_change_depth != 0;
}

nmo_status_t eng_destroy_objects(nmo_engine_t *engine, const nmo_object_id_t *ids, int32_t count,
                                 const eng_dependencies_t *deps)
{
    if (engine == NULL || ids == NULL || count <= 0) return NMO_ERR_INVALID_ARGUMENT;
    if (eng_should_defer_deletion(engine)) {
        return queue_deletion(engine, ids, count, deps);
    }
    copy_set_t set = {.engine = engine, .deleting = true};
    collect_deletions(&set, ids, count, deps);
    eng_array_shortcut_copy_t *shortcuts;
    nmo_status_t status = prepare_deletions(&set, false, &shortcuts);
    if (status == NMO_OK) finish_deletions(&set, shortcuts, false, false);
    release_copy_set(&set);
    return status;
}

static void free_delete_request(nmo_engine_t *engine, eng_delete_request_t *request)
{
    nmo_free(engine->runtime_allocator, request->deps);
    nmo_free(engine->runtime_allocator, request);
}

nmo_status_t eng_finish_deferred_deletions(nmo_engine_t *engine)
{
    if (engine->owner_change_depth != 0 || engine->dynamic.preparing_delete) return NMO_OK;
    eng_delete_request_t *request = engine->dynamic.first_deferred;
    if (request == NULL && engine->dynamic.retired_values.count == 0 &&
        !engine->dynamic.removed_attribute_parameter) return NMO_OK;
    copy_set_t set = {.engine = engine, .deleting = true};
    for (eng_delete_request_t *entry = request; entry != NULL; entry = entry->next) {
        collect_deletions(&set, entry->ids, entry->count, entry->deps);
    }
    eng_array_shortcut_copy_t *shortcuts;
    nmo_status_t status = prepare_deletions(&set, true, &shortcuts);
    if (status != NMO_OK) {
        release_copy_set(&set);
        return status;
    }
    engine->dynamic.first_deferred = engine->dynamic.last_deferred = NULL;
    while (request != NULL) {
        eng_delete_request_t *next = request->next;
        free_delete_request(engine, request);
        request = next;
    }
    finish_deletions(&set, shortcuts, true, false);
    release_copy_set(&set);
    return NMO_OK;
}

void eng_free_deferred_deletions(nmo_engine_t *engine)
{
    eng_delete_request_t *request = engine->dynamic.first_deferred;
    engine->dynamic.first_deferred = engine->dynamic.last_deferred = NULL;
    while (request != NULL) {
        eng_delete_request_t *next = request->next;
        free_delete_request(engine, request);
        request = next;
    }
}

nmo_status_t nmo_engine_copy_objects(nmo_engine_t *engine, const nmo_object_id_t *ids,
                                     int32_t count, bool activate, nmo_object_id_t *out_copies)
{
    return nmo_engine_copy_objects_with_options(engine, ids, count, 0, activate, false, out_copies);
}

nmo_status_t nmo_engine_copy_objects_with_options(nmo_engine_t *engine, const nmo_object_id_t *objects,
    int32_t count, nmo_object_id_t options, bool awake, bool dynamic, nmo_object_id_t *copies)
{
    if (engine == NULL || count < 0 || (count > 0 && (objects == NULL || copies == NULL)))
        return NMO_ERR_INVALID_ARGUMENT;
    eng_dependencies_t deps;
    eng_dependencies_from_param(engine, options, false, &deps);
    return eng_copy_objects(engine, objects, count, &deps, awake, dynamic, copies);
}

nmo_status_t nmo_engine_destroy_object_with_options(nmo_engine_t *engine, nmo_object_id_t object,
    nmo_object_id_t options)
{
    if (engine == NULL || object == 0) return NMO_ERR_INVALID_ARGUMENT;
    eng_dependencies_t deps;
    eng_dependencies_from_param(engine, options, true, &deps);
    return eng_destroy_objects(engine, &object, 1, &deps);
}

void nmo_engine_destroy_dynamic_objects(nmo_engine_t *engine)
{
    if (engine != NULL) engine->dynamic.delete_all = true;
}

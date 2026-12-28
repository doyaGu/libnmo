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
 * The copies are made in the world: a row for each, its original's class,
 * name and flags, and its original's state as the world keeps it (as its
 * document saved it for a behavior graph object a file loaded), with the
 * references between the copies remapped. Copies of a loaded file's objects
 * are a world module of their own; copies of created objects stay in the
 * created objects' window while it has room. Each batch's script model is
 * built from the world.
 */

#include "../../engine_internal.h"
#include "../world/world.h"
#include "engine/sdk/nmo_engine_object.h"

#include "format/nmo_chunk_api.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_2dentity_schemas.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_animation_schemas.h"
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
#include "core/nmo_allocator_util.h"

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
    const eng_module_t *module = NULL;
    nmo_object_id_t holder = 0;
    const nmo_parameter_state_t *state = eng_parameter_saved_state(engine, param_id, &module, &holder);
    nmo_chunk_t *source_chunk = state != NULL ? state->subchunk : NULL;
    if (source_chunk == NULL) {
        return;
    }
    nmo_arena_t *chunk_arena = nmo_arena_create(engine->host_allocator, 4096u);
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

uint32_t eng_copy_class_dependencies(const eng_copy_t *copy, uint32_t class_id)
{
    return class_dependencies(copy->deps, class_id);
}

/* ============================================================================
 * The objects to copy (PrepareDependencies)
 * ============================================================================ */

typedef struct copy_set {
    nmo_engine_t *engine;
    const eng_dependencies_t *deps;
    bool deleting;              /* CK_DEPENDENCIES_DELETE rather than COPY */
    bool parent_dynamic;
    nmo_object_id_t holder;      /* the object being prepared, whose state names the others */
    nmo_array_t /* nmo_object_id_t */ ids; /* engine IDs, in the order they were added */
    eng_map_t index;
    nmo_status_t status;
} copy_set_t;

static bool reserve_collected_id(copy_set_t *set)
{
    if (set->ids.count == SIZE_MAX) return false;
    return NMO_ARRAY_RESERVE(nmo_object_id_t, &set->ids, set->ids.count + 1u,
                             set->deleting ? set->engine->world_allocator : set->engine->host_allocator);
}

static void release_copy_set(copy_set_t *set)
{
    nmo_array_dispose(&set->ids);
    eng_map_release(&set->index);
}

static bool derives(const nmo_engine_t *engine, uint32_t class_id, uint32_t base)
{
    return nmo_type_registry_is_class_derived_from(engine->types, class_id, base);
}

static void prepare(copy_set_t *set, nmo_object_id_t id);

/* An object an ID stored in the holder's state names */
static void prepare_stored(copy_set_t *set, nmo_object_id_t stored)
{
    if (stored != 0) {
        prepare(set, stored);
    }
}

static void prepare_ref(copy_set_t *set, const nmo_ref_t *ref)
{
    prepare_stored(set, nmo_ref_runtime_id(ref));
}

/* The objects a reference array of a behavior graph state names, in `module`'s document IDs */
static void prepare_behavior_array(copy_set_t *set, const eng_module_t *module,
                                   const nmo_array_t *array)
{
    for (size_t i = 0; array != NULL && i < array->count; i++) {
        prepare_stored(set, eng_module_id(module, nmo_behavior_ref_array_get_id(array, i)));
    }
}

/*
 * CKBeObject::PrepareDependencies: its scripts (copying, those not locked)
 * and its attributes' parameters; deleting, both always.
 */
static void prepare_beobject(copy_set_t *set)
{
    nmo_engine_t *engine = set->engine;
    const nmo_beobject_state_t *be = nmo_world_get(engine->world, set->holder, NMO_CID_BEOBJECT);
    if (be == NULL) {
        return;
    }
    uint32_t mask = class_dependencies(set->deps, NMO_CID_BEOBJECT);
    if (set->deleting || (mask & 1u)) {
        const eng_object_t *entry = eng_beobject_find(engine, set->holder);
        if (entry != NULL) {
            for (uint32_t i = 0; i < entry->script_count; ++i) {
                int32_t script = *eng_index(engine, entry->first_script + i);
                const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[script];
                if (set->deleting || (node->flags & CKBEHAVIOR_LOCKED) == 0) {
                    prepare(set, node->id);
                }
            }
        }
    }
    if ((mask & 2u) || set->deleting) {
        const eng_object_attributes_t *holder = engine->attributes.object_cid != 0
            ? (const eng_object_attributes_t *)nmo_world_get(engine->world, set->holder, engine->attributes.object_cid)
            : NULL;
        for (size_t a = 0; holder != NULL && a < holder->items.count; a++) {
            const eng_attribute_t *attribute = &NMO_ARRAY_DATA(eng_attribute_t, &holder->items)[a];
            if (attribute->parameter == 0) continue;
            int32_t type = attribute->type;
            uint32_t flags = type >= 0 && (size_t)type < engine->attributes.types.count
                                 ? NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types)[type].flags
                                 : 0u;
            if ((flags & ATTRIBUTE_DO_NOT_COPY) == 0) {
                prepare(set, attribute->parameter);
            }
        }
    }
}

/* CKBehavior::PrepareDependencies: its IOs, links, sub-behaviors, operations and parameters */
static void prepare_behavior(copy_set_t *set)
{
    const eng_module_t *module = NULL;
    const nmo_behavior_state_t *state =
        eng_graph_state(set->engine, set->holder, NMO_CID_BEHAVIOR, &module);
    if (state == NULL) {
        return;
    }
    prepare_stored(set, eng_module_id(module, nmo_behavior_target_parameter_id(state)));
    prepare_behavior_array(set, module, &state->inputs);
    prepare_behavior_array(set, module, &state->outputs);
    prepare_behavior_array(set, module, &state->sub_behavior_links);
    prepare_behavior_array(set, module, &state->sub_behaviors);
    prepare_behavior_array(set, module, &state->operations);
    prepare_behavior_array(set, module, &state->in_parameters);
    prepare_behavior_array(set, module, &state->out_parameters);
    prepare_behavior_array(set, module, &state->local_parameters);
}

/* CKParameterOperation::PrepareDependencies: its two inputs and its output */
static void prepare_operation(copy_set_t *set)
{
    const eng_module_t *module = NULL;
    const nmo_parameteroperation_state_t *state =
        eng_graph_state(set->engine, set->holder, NMO_CID_PARAMETEROPERATION, &module);
    nmo_object_id_t ids[3] = {nmo_parameteroperation_in1_id(state),
                              nmo_parameteroperation_in2_id(state),
                              nmo_parameteroperation_out_id(state)};
    for (int i = 0; state != NULL && i < 3; i++) {
        prepare_stored(set, eng_module_id(module, ids[i]));
    }
}

/* RCK3dEntity::PrepareDependencies: meshes, children (the engine's), object animations */
static void prepare_3dentity(copy_set_t *set, nmo_object_id_t id)
{
    nmo_engine_t *engine = set->engine;
    const nmo_3dentity_state_t *state = nmo_world_get(engine->world, id, NMO_CID_3DENTITY);
    uint32_t mask = class_dependencies(set->deps, NMO_CID_3DENTITY);
    if (state != NULL && (mask & 1u)) {
        for (uint32_t i = 0; i < state->mesh_count; i++) {
            prepare_ref(set, &state->mesh_ids[i]);
        }
    }
    int32_t entity = eng_entity_index(engine, id);
    if (entity >= 0 && (mask & 2u)) {
        for (int32_t c = eng_entity_at(engine, entity)->first_child; c >= 0;
             c = eng_entity_at(engine, c)->next_sibling) {
            prepare(set, eng_entity_at(engine, c)->id);
        }
    }
    if (state != NULL && (mask & 4u)) {
        for (uint32_t i = 0; i < state->animation_count; i++) {
            prepare_ref(set, &state->animation_ids[i]);
        }
    }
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
        uint32_t class_id = member != 0 ? nmo_world_class(set->engine->world, member) : 0u;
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
            uint32_t class_id = nmo_world_class(engine->world, cell.value);
            if (class_id != 0 && !derives(engine, class_id, NMO_CID_LEVEL) &&
                !derives(engine, class_id, NMO_CID_SCENE)) {
                prepare(set, cell.value);
            }
        }
    }
}

static void prepare_object(copy_set_t *set, nmo_class_id_t class_id, nmo_object_id_t id);

/*
 * PrepareDependencies of an object: itself once, then what its classes
 * bring along, with the dynamic/static boundary of CKObject::PrepareDependencies.
 */
static void prepare(copy_set_t *set, nmo_object_id_t id)
{
    if (set->status != NMO_OK) return;
    nmo_engine_t *engine = set->engine;
    if (eng_map_get(&set->index, id) >= 0) return;
    nmo_class_id_t class_id = nmo_world_class(engine->world, id);
    if (class_id == 0) return;
    bool dynamic = eng_is_dynamic(engine, id);
    if (set->parent_dynamic && !dynamic) return;
    if (set->ids.count > INT32_MAX || !reserve_collected_id(set) ||
        !eng_map_put(&set->index, id, (int32_t)set->ids.count)) {
        set->status = NMO_ERR_NOMEM;
        return;
    }
    NMO_ARRAY_DATA(nmo_object_id_t, &set->ids)[set->ids.count++] = id;
    const nmo_object_id_t outer = set->holder;
    const bool outer_dynamic = set->parent_dynamic;
    set->holder = id;
    set->parent_dynamic = dynamic;
    prepare_object(set, class_id, id);
    set->holder = outer;
    set->parent_dynamic = outer_dynamic;
}

static void prepare_object(copy_set_t *set, nmo_class_id_t class_id, nmo_object_id_t id)
{
    nmo_engine_t *engine = set->engine;
    /* RCKKeyedAnimation::PrepareDependencies always brings its channels,
     * including when no class dependency mask was requested. */
    if (class_id == NMO_CID_KEYEDANIMATION) {
        const nmo_keyedanimation_state_t *state = nmo_world_get(engine->world, id, NMO_CID_KEYEDANIMATION);
        if (state != NULL) {
            for (uint32_t i = 0; state->animation_ids != NULL && i < state->animation_count; i++) {
                prepare_ref(set, &state->animation_ids[i]);
            }
        }
        return;
    }
    if (class_id == NMO_CID_BEHAVIOR) {
        prepare_behavior(set);
        return;
    }
    if (class_id == NMO_CID_PARAMETEROPERATION) {
        prepare_operation(set);
        return;
    }
    if (!derives(engine, class_id, NMO_CID_BEOBJECT)) {
        return;
    }
    prepare_beobject(set);
    if (derives(engine, class_id, NMO_CID_3DENTITY)) {
        prepare_3dentity(set, id);
    } else if (derives(engine, class_id, NMO_CID_GROUP)) {
        prepare_group(set, id);
    } else if (derives(engine, class_id, NMO_CID_DATAARRAY)) {
        prepare_array(set, id);
    }
    /* The modules' classes: a target camera's target, a place's portals, a 3D sprite's or 2D
       entity's material, a 2D entity's children, a mesh's or material's dependencies, a
       character's floor (kernel/object/object_kind.h) */
    eng_object_kinds_prepare(engine, set, class_id, id);
}

void eng_copy_prepare_object(eng_copy_prepare_t *prepare_set, nmo_object_id_t id)
{
    prepare(prepare_set, id);
}

void eng_copy_prepare_ref(eng_copy_prepare_t *prepare_set, const nmo_ref_t *ref)
{
    prepare_ref(prepare_set, ref);
}

uint32_t eng_copy_prepare_dependencies(const eng_copy_prepare_t *prepare_set, uint32_t class_id)
{
    return class_dependencies(prepare_set->deps, class_id);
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

/* An original of the set to its copy, any other object to itself */
typedef struct copy_map {
    const copy_set_t *set;
    const nmo_object_id_t *copies;
} copy_map_t;

static nmo_object_id_t to_copy(void *user, nmo_object_id_t id)
{
    const copy_map_t *map = user;
    nmo_object_id_t copy = copy_of(map->set, map->copies, id);
    return copy != 0 ? copy : id;
}

/* The document IDs of a copy's original made the engine's, then the set's copies' */
typedef struct document_map {
    const eng_module_t *module;
    copy_map_t copies;
} document_map_t;

static nmo_object_id_t document_to_copy(void *user, nmo_object_id_t local)
{
    document_map_t *map = user;
    return to_copy(&map->copies, eng_module_id(map->module, local));
}

/* Copy `i`'s state: its original's as the world keeps it now, or as its document saved it for a
   behavior graph object a file loaded (the world keeps none), every reference to an original of
   the set made its copy's */
static nmo_status_t copy_state(nmo_engine_t *engine, const copy_set_t *set,
                               const nmo_object_id_t *copies, size_t i)
{
    nmo_object_id_t original = NMO_ARRAY_DATA(nmo_object_id_t, &set->ids)[i], copy = copies[i];
    nmo_class_id_t class_id = nmo_world_class(engine->world, original);
    const eng_module_t *module = NULL;
    if (eng_graph_state(engine, original, class_id, &module) != NULL && module != NULL) {
        const nmo_object_t *object = eng_find_object(engine, original);
        if (object == NULL) return NMO_ERR_NOT_FOUND;
        document_map_t map = {module, {set, copies}};
        return nmo_world_storage_copy_state(engine->world, copy, object, document_to_copy, &map);
    }
    copy_map_t map = {set, copies};
    return nmo_world_copy_state(engine->world, copy, original, to_copy, &map);
}

nmo_object_id_t eng_create_related_object_with_options(nmo_engine_t *engine, nmo_object_id_t model,
    uint32_t class_id, const char *name, bool dynamic)
{
    const eng_module_t *module = eng_module_of(engine, model, NULL);
    if (module == NULL) return 0;
    nmo_object_id_t id = 0;
    int32_t range = eng_world_module_take(engine, module->owner, 1, &id);
    if (range < 0 || !eng_add_new_object(engine, id, class_id, name)) {
        return 0;
    }
    if (eng_world_module_model(engine, range) != NMO_OK ||
        eng_load_range(engine, range, id, id) != NMO_OK) {
        eng_destroy_object_now(engine, id);
        (void)eng_discard_object(engine, id);
        eng_entities_sync(engine);
        return 0;
    }
    if (dynamic) eng_mark_dynamic(engine,id);
    return id;
}

nmo_object_id_t eng_create_related_object(nmo_engine_t *engine, nmo_object_id_t model, uint32_t class_id)
{
    bool dynamic = eng_is_dynamic(engine, model);
    return eng_create_related_object_with_options(engine,model,class_id,"",dynamic);
}

/* CKBehavior::Copy and friends: the runtime state of the behaviors, IOs and links. */
static void copy_behavior_state(nmo_engine_t *engine, const copy_set_t *set,
                                const nmo_object_id_t *copies,
                                nmo_object_id_t original, nmo_object_id_t copy)
{
    int32_t from = eng_map_get(&engine->node_map, original), to = eng_map_get(&engine->node_map, copy);
    if (from >= 0 && to >= 0) {
        const eng_node_t *source = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[from];
        eng_node_t *dest = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[to];
        /* CKBehavior::Copy preserves ACTIVE and WAITSFORMESSAGE. Only the
           ready-stack membership and the last-frame marker are transient. */
        eng_set_node_active(engine, to, eng_node_active(engine, from));
        eng_set_node_wait_msg(engine, to, eng_node_wait_msg(engine, from));
        eng_set_node_in_stack(engine, to, false);
        eng_set_node_exec_last(engine, to, false);
        eng_clear_script_request(engine, dest);
        dest->flags = source->flags & ~(uint32_t)(CKBEHAVIOR_RESERVED0 | CKBEHAVIOR_EXECUTEDLASTFRAME);
        if (dest->flags & ENG_NEXT_FRAME_FLAGS) ++engine->pending_scripts;
        nmo_object_id_t owner = copy_of(set, copies, source->owner);
        dest->owner = owner != 0 ? owner : source->owner;
        if (source->block != NULL) {
            dest->block = source->block;
            dest->fn = source->fn;
            dest->caps = source->caps;
            dest->intrinsic = source->intrinsic;
        }
        return;
    }
    from = eng_map_get(&engine->io_map, original);
    to = eng_map_get(&engine->io_map, copy);
    if (from >= 0 && to >= 0) {
        eng_set_io_active(engine, to, eng_io_active(engine, from));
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
    eng_param_t *source = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[from];
    eng_param_t *dest = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[to];
    dest->setting = source->setting;
    /* CKParameterOut::Copy temporarily has no destinations. Copying a value
     * cannot publish it to live parameters outside the copied graph. */
    if (eng_param_value(engine, source)->data == NULL || eng_param_copy_value(engine, dest, source, false) != NMO_OK) {
        return;
    }
    bool remapped = false;
    if (nmo_guid_equals(dest->type,CKPGUID_OBJECTARRAY)) {
        for (size_t i = 0; i < eng_param_value(engine, dest)->size/4; i++) {
            nmo_object_id_t id;
            memcpy(&id,eng_param_value(engine, dest)->data+4*i,4);
            nmo_object_id_t mapped = copy_of(set,copies,id);
            if (mapped != 0) {
                uint8_t *data = eng_param_bytes_mut(engine, dest);
                if (!data) return;
                memcpy(data + 4 * i, &mapped, 4);
                remapped = true;
            }
        }
    }
    if (dest->type_desc != NULL && dest->type_desc->object_class_id > 0 &&
        eng_param_value(engine, dest)->size >= sizeof(uint32_t)) {
        uint32_t id = 0;
        memcpy(&id, eng_param_value(engine, dest)->data, sizeof(id));
        nmo_object_id_t mapped = copy_of(set, copies, id);
        if (mapped != 0) {
            id = (uint32_t)mapped;
            void *data = eng_param_bytes_mut(engine, dest);
            if (!data) return;
            memcpy(data, &id, sizeof(id));
            remapped = true;
        }
    }
    if (remapped) eng_trace_param_write(engine, copy);
}

/* RCK3dEntity::Copy: the original's matrices, under its parent's copy (or its parent). */
static void copy_entity(nmo_engine_t *engine, const copy_set_t *set, const nmo_object_id_t *copies,
                        nmo_object_id_t original, nmo_object_id_t copy)
{
    int32_t from = eng_entity_index(engine, original), to = eng_entity_index(engine, copy);
    if (from < 0 || to < 0) {
        return;
    }
    int32_t parent = eng_entity_at(engine, from)->parent;
    nmo_object_id_t parent_id = parent >= 0 ? eng_entity_at(engine, parent)->id : 0;
    nmo_object_id_t parent_copy = copy_of(set, copies, parent_id);
    int32_t new_parent = eng_entity_index(engine, parent_copy != 0 ? parent_copy : parent_id);
    eng_entity_set_parent(engine, to, new_parent, true);
    eng_matrix_t world = eng_entity_at(engine, from)->world;
    eng_entity_at(engine, to)->animation_lod = eng_entity_at(engine, from)->animation_lod;
    eng_entity_at(engine, to)->entity_flags = eng_entity_at(engine, from)->entity_flags;
    if ((eng_entity_at(engine, to)->entity_flags & CK_3DENTITY_UPDATELASTFRAME) != 0u) {
        eng_entity_note_last_frame(engine, to);
    }
    eng_entity_at(engine, to)->scene_active = false; /* CopySession activates it when it joins its source's scene. */
    eng_entity_at(engine, to)->moveable_flags = (eng_entity_at(engine, to)->moveable_flags & ~CK_3DENTITY_IGNOREANIMATION) |
        (eng_entity_at(engine, from)->moveable_flags & CK_3DENTITY_IGNOREANIMATION);
    nmo_object_id_t exclusive = eng_entity_at(engine, from)->exclusive_animation;
    nmo_object_id_t exclusive_copy = copy_of(set, copies, exclusive);
    eng_entity_at(engine, to)->exclusive_animation = exclusive_copy != 0 ? exclusive_copy : exclusive;
    eng_entity_set_world_matrix(engine, to, &world, true);
}

nmo_object_id_t eng_copy_remap(const eng_copy_t *copy, nmo_object_id_t reference, bool remap)
{
    int32_t i = remap && reference != 0 ? eng_map_get(copy->index, reference) : -1;
    nmo_object_id_t mapped = i >= 0 ? copy->copies[i] : 0;
    return mapped != 0 ? mapped : reference;
}

/* CKObject::RemapDependencies of the modules' classes (kernel/object/object_kind.h), then the
   copy's visibility */
static bool remap_copy(nmo_engine_t *engine, const eng_copy_t *set, nmo_object_id_t original,
                       nmo_object_id_t copy)
{
    eng_object_kinds_remap(engine, nmo_world_class(engine->world, original), original, copy, set);
    int32_t visibility = eng_object_visibility(engine, original);
    if (visibility != eng_object_visibility(engine, copy)) {
        return eng_set_object_visibility(engine, copy, visibility);
    }
    return true;
}

/* CKBehaviorLink::Copy copies the countdown but clears IN_DELAYED_LIST.
 * BehaviorGraphData copies its queue separately, in order, including duplicates. */
static nmo_status_t copy_links(nmo_engine_t *engine, const copy_set_t *set,
                               const nmo_object_id_t *copies, size_t first_link)
{
    if (first_link == engine->links.count) return NMO_OK;
    const nmo_object_id_t *src_ids = NMO_ARRAY_DATA(nmo_object_id_t, &set->ids);
    for (size_t i = 0; i < set->ids.count; i++) {
        int32_t orig_idx = eng_map_get(&engine->link_map, src_ids[i]);
        if (orig_idx < 0 || (size_t)orig_idx >= first_link) continue;
        int32_t copied = eng_map_get(&engine->link_map, copies[i]);
        if (copied >= 0 && (size_t)copied >= first_link) {
            eng_link_t *dst = &NMO_ARRAY_DATA(eng_link_t, &engine->links)[copied];
            eng_set_link_delay(engine, copied, eng_link_delay(engine, orig_idx));
            dst->in_delayed_list = false;
            dst->delayed_graph = -1;
        }
    }
    for (size_t i = 0; i < set->ids.count; i++) {
        int32_t from = eng_map_get(&engine->node_map, src_ids[i]);
        int32_t to = eng_map_get(&engine->node_map, copies[i]);
        if (from < 0 || to < 0) continue;
        const eng_node_t *original = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[from];
        eng_node_t *graph = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[to];
        for (uint32_t q = 0; q < original->delayed_count; q++) {
            int32_t pending = *eng_index(engine, original->first_delayed + q);
            nmo_object_id_t id = NMO_ARRAY_DATA(eng_link_t, &engine->links)[pending].id;
            int32_t copied = eng_map_get(&engine->link_map, copy_of(set, copies, id));
            if (copied >= 0 && (size_t)copied >= first_link &&
                !eng_append_delayed_link(engine, graph, copied)) {
                return NMO_ERR_NOMEM;
            }
        }
    }
    return NMO_OK;
}

/* Whether a script is active in the scene: running, or to run from the next frame. */
static bool script_active(const nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t node = eng_map_get(&engine->node_map, id);
    if (node < 0) {
        return false;
    }
    uint32_t flags = eng_node_flags(engine, &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node]);
    return (flags & CKBEHAVIOR_DEACTIVATENEXTFRAME) == 0 &&
           (flags & (CKBEHAVIOR_ACTIVE | CKBEHAVIOR_ACTIVATENEXTFRAME)) != 0;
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
    nmo_world_query_desc_t same = {.class_id = class_id, .order = NMO_WORLD_ORDER_ENGINE};
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world, &same, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            const char *other = eng_walk_object_name(engine, &it, i);
            if (other == NULL || strncmp(other, name, length) != 0) {
                continue;
            }
            int number = other[length] != '\0' ? atoi(other + length) : 0;
            highest = number > highest ? number : highest;
        }
    }
    int size = highest < 0 ? (int)length : snprintf(NULL, 0, "%.*s%03d", (int)length, name, highest + 1);
    char *secure = size >= 0 ? (char *)nmo_alloc(engine->host_allocator, (size_t)size + 1u, 1) : NULL;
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
static nmo_status_t name_copy(nmo_engine_t *engine, nmo_object_id_t copy, const eng_dependencies_t *deps)
{
    nmo_world_t *world = engine->world;
    const char *name = nmo_world_name(world, copy);
    if (name == NULL) {
        return NMO_OK;
    }
    uint32_t class_id = nmo_world_class(world, copy);
    uint32_t dependencies = class_dependencies(deps, NMO_CID_OBJECT);
    if ((dependencies & 1u) == 0) {
        if ((nmo_world_flags(world, copy) & CK_OBJECT_NAMESHARED) != 0 ||
            class_id == NMO_CID_PARAMETEROUT || class_id == NMO_CID_PARAMETERIN) {
            return NMO_OK;
        }
        return nmo_world_set_name(world, copy, NULL);
    }
    if (class_keeps_copy_names(class_id) || (dependencies & 2u) == 0) {
        return NMO_OK;
    }
    char *secure = secure_name(engine, name, class_id);
    if (secure == NULL) {
        return NMO_ERR_NOMEM;
    }
    nmo_status_t status = nmo_world_set_name(world, copy, secure);
    nmo_free(engine->host_allocator, secure);
    return status;
}

/* The copies of a set's objects that group with `owner`'s copies */
static bool in_group(const nmo_engine_t *engine, int32_t owner, nmo_object_id_t original)
{
    const eng_module_t *module = eng_module_of(engine, original, NULL);
    return module != NULL && module->owner == owner;
}

/* A batch of copies: one window's, taken together */
typedef struct copy_batch {
    int32_t module;
    nmo_object_id_t first, last;
} copy_batch_t;

/* CKDependenciesContext creates copies by traversing its XNHashTable. Keep
   the original request indexes for reference remapping and the caller's results.
   A chain holds one-based indexes; doubling splits it into the same bucket and
   the bucket just above the old mask, pushing to the front in both cases. */
typedef struct copy_order {
    size_t capacity;
    uint32_t *heads;
    uint32_t *links;
} copy_order_t;

static void link_dependency(copy_order_t *order, uint32_t registration, uint32_t entry)
{
    size_t bucket = registration & (order->capacity - 1);
    order->links[entry - 1] = order->heads[bucket];
    order->heads[bucket] = entry;
}

static bool build_copy_order(const copy_set_t *set, copy_order_t *order)
{
    size_t count = set->ids.count;
    size_t capacity = 16;
    while (count > capacity - capacity / 4) {
        if (capacity > SIZE_MAX / 2) return false;
        capacity *= 2;
    }
    if (count > SIZE_MAX - capacity || count > INT32_MAX) return false;
    order->heads = nmo_alloc_zeroed_array(set->engine->host_allocator, capacity + count,
                                           sizeof(uint32_t), _Alignof(uint32_t));
    if (!order->heads) return false;
    order->links = order->heads + capacity;
    order->capacity = 16;
    const nmo_object_id_t *ids = set->ids.data;
    const nmo_world_t *world = set->engine->world;
    for (uint32_t i = 0; i < count; ++i) {
        if (i == order->capacity - order->capacity / 4) {
            size_t old = order->capacity;
            order->capacity *= 2;
            for (size_t bucket = 0; bucket < old; ++bucket) {
                uint32_t entry = order->heads[bucket];
                order->heads[bucket] = 0;
                while (entry) {
                    uint32_t next = order->links[entry - 1];
                    link_dependency(order, eng_world_registration(world, ids[entry - 1]), entry);
                    entry = next;
                }
            }
        }
        link_dependency(order, eng_world_registration(world, ids[i]), i + 1);
    }
    return true;
}

/* The copies of the set's objects that group with `owner`'s, in dependency order: their IDs (the
   created objects' window, or a new world module's) and their rows, of their originals' classes,
   names and flags */
static nmo_status_t add_copies(nmo_engine_t *engine, int32_t owner, const copy_set_t *set,
                               const copy_order_t *order, nmo_object_id_t *copies,
                               copy_batch_t *out_batch)
{
    nmo_world_t *world = engine->world;
    nmo_object_id_t count = 0;
    for (size_t i = 0; i < set->ids.count; i++) count += in_group(engine, owner, NMO_ARRAY_DATA(nmo_object_id_t, &set->ids)[i]);
    nmo_object_id_t next = 0;
    int32_t module = eng_world_module_take(engine, owner, count, &next);
    if (module < 0) return NMO_ERR_NOMEM;
    *out_batch = (copy_batch_t){module, next, next + count - 1u};
    for (size_t bucket = 0; bucket < order->capacity; ++bucket) {
        for (uint32_t entry = order->heads[bucket]; entry; entry = order->links[entry - 1]) {
            size_t i = entry - 1;
            nmo_object_id_t original = NMO_ARRAY_DATA(nmo_object_id_t, &set->ids)[i];
            if (!in_group(engine, owner, original)) continue;
            nmo_status_t status = nmo_world_add(world, next, nmo_world_class(world, original),
                                                nmo_world_name(world, original));
            if (status == NMO_OK) status = nmo_world_set_flags(world, next, nmo_world_flags(world, original));
            if (status != NMO_OK) return status;
            copies[i] = next++;
        }
    }
    return NMO_OK;
}

/* A batch's script model and the engine's state of its copies, then their names */
static nmo_status_t load_batch(nmo_engine_t *engine, const copy_set_t *set,
                               const nmo_object_id_t *copies, const copy_batch_t *batch, bool dynamic)
{
    nmo_status_t status = eng_world_module_model(engine, batch->module);
    if (status == NMO_OK) status = eng_load_range(engine, batch->module, batch->first, batch->last);
    for (size_t i = 0; status == NMO_OK && i < set->ids.count; i++) {
        if (copies[i] < batch->first || copies[i] > batch->last) continue;
        status = name_copy(engine, copies[i], set->deps);
        if (status == NMO_OK && dynamic) eng_mark_dynamic(engine, copies[i]);
    }
    return status;
}

static nmo_status_t finish_copy(nmo_engine_t *engine, const copy_set_t *set,
                                const nmo_object_id_t *copies, eng_array_t *arrays,
                                size_t first_node, uint32_t first_object, size_t first_link, bool activate)
{
    const size_t n = set->ids.count;
    const eng_dependencies_t *deps = set->deps;
    nmo_status_t status = NMO_OK;
    /* Copies are in no scene until added to one, as after a load */
    uint32_t object_count = 0;
    eng_object_t *objects = eng_beobjects_slice(engine, &object_count);
    for (uint32_t o = first_object; o < object_count; o++) {
        objects[o].active = false;
    }
    eng_bind_blocks(engine, first_node);

    for (size_t i = 0; i < n; i++) {
        const eng_object_t *source = eng_beobject_find(engine, NMO_ARRAY_DATA(nmo_object_id_t, &set->ids)[i]);
        if (source == NULL) continue;
        uint32_t first = 0, count = 0;
        if (source->script_count != 0 && (class_dependencies(deps, NMO_CID_BEOBJECT) & 1u)) {
            first = eng_alloc_indexes(engine, source->script_count);
            if (first == UINT32_MAX) return NMO_ERR_NOMEM;
            for (uint32_t s = 0; s < source->script_count; s++) {
                int32_t node = *eng_index(engine, source->first_script + s);
                nmo_object_id_t script = copy_of(set, copies, NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].id);
                int32_t index = script != 0 ? eng_map_get(&engine->node_map, script) : -1;
                if (index >= 0) *eng_index(engine, first + count++) = index;
            }
        }
        if (!eng_install_copied_scripts(engine, copies[i], first, count)) return NMO_ERR_NOMEM;
    }

    /* Each copy takes its original's state (Copy, then RemapDependencies) */
    const eng_copy_t manager_copy = {set->ids.data, copies, n, deps, &set->index};
    for (size_t i = 0; i < n; i++) {
        nmo_object_id_t original = NMO_ARRAY_DATA(nmo_object_id_t, &set->ids)[i], copy = copies[i];
        copy_behavior_state(engine, set, copies, original, copy);
        copy_param_value(engine, set, copies, original, copy);
        eng_copy_attributes(engine, original, copy, set->ids.data, copies, n);
        if (arrays != NULL && arrays[i].id != 0) eng_install_array_copy(engine, copy, &arrays[i]);
        eng_copy_group(engine, original, copy, set->ids.data, copies, n);
        /* the modules' classes: a texture's, mesh's, wave sound's or grid's values; a 3D sprite's,
           camera's, place's, animation's, kinematic chain's or character's state */
        status = eng_object_kinds_copy(engine, nmo_world_class(engine->world, original), original, copy,
                                       &manager_copy);
        if (status != NMO_OK) goto done;
    }
    if ((class_dependencies(deps, NMO_CID_BEOBJECT) & 4u) != 0) {
        for (size_t i = 0; i < n; i++) {
            if (derives(engine, nmo_world_class(engine->world, copies[i]), NMO_CID_BEOBJECT)) {
                eng_group_join(engine, NMO_ARRAY_DATA(nmo_object_id_t, &set->ids)[i], copies[i]);
            }
        }
    }
    for (size_t i = 0; i < n; i++) {
        copy_entity(engine, set, copies, NMO_ARRAY_DATA(nmo_object_id_t, &set->ids)[i], copies[i]);
        if (!remap_copy(engine, &manager_copy, NMO_ARRAY_DATA(nmo_object_id_t, &set->ids)[i], copies[i])) {
            status = NMO_ERR_NOMEM;
            goto done;
        }
    }
    /* Target setters update entity flags after the copied entity state is in place. */
    eng_managers_post_copy(engine, &manager_copy);
    status = copy_links(engine, set, copies, first_link);
    if (status != NMO_OK) goto done;

    /* CKBehavior::RemapDependencies sends ATTACH to owned building blocks
     * after remapping their references. The callback cannot veto the copy. */
    for (size_t i = 0; i < n; i++) {
        int32_t index = eng_map_get(&engine->node_map, copies[i]);
        if (index < 0) continue;
        eng_update_myself(engine, index);
        if (NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index].owner != 0 &&
            (NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index].flags & CKBEHAVIOR_BUILDINGBLOCK) != 0) {
            eng_block_callback(engine, index, NMO_ENGINE_MSG_ATTACH);
        }
    }

    /* The copies join the level scene with their originals, active as asked or as they were */
    for (size_t i = 0; i < n; i++) {
        nmo_object_id_t original = NMO_ARRAY_DATA(nmo_object_id_t, &set->ids)[i], copy = copies[i];
        uint32_t class_id = nmo_world_class(engine->world, copy);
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

static nmo_status_t copy_objects(nmo_engine_t *engine, const nmo_object_id_t *ids, int32_t count,
                              const eng_dependencies_t *deps, bool activate, bool dynamic,
                              nmo_object_id_t *out_copies, const eng_copy_recipe_t *expected)
{
    eng_bump_vm_epoch(engine);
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
    nmo_allocator_t *allocator = engine->world_allocator;
    eng_array_t *arrays = NULL;
    nmo_object_id_t *copies = NULL;
    copy_batch_t *batches = NULL;
    copy_order_t order = {0};
    nmo_status_t status = set.status;
    size_t n = set.ids.count;
    if (status != NMO_OK || n == 0) goto done;
#ifdef NMO_COW_ENABLED
    /* Never run block attach, script activation or arbitrary object copiers
     * while constructing an encoding basis. Verify the entire closure first. */
    bool plain = engine->runtime_region && count == 1 && n <= ENG_COPY_MAX &&
                 !engine->host_world_write_observer.write;
    for (size_t i = 0; plain && i < n; ++i) {
        nmo_object_id_t id = NMO_ARRAY_DATA(nmo_object_id_t, &set.ids)[i];
        uint32_t cid = nmo_world_class(engine->world, id);
        plain = (cid == NMO_CID_2DENTITY || cid == NMO_CID_MATERIAL) &&
                (!expected || (expected->originals[i] == id && expected->classes[i] == cid));
    }
    if (expected && (!plain || n != expected->count)) {
        status = NMO_ERR_INVALID_STATE;
        goto done;
    }
#else
    (void)expected;
#endif
    copies = nmo_alloc_zeroed_array(allocator, n, sizeof(*copies), _Alignof(nmo_object_id_t));
    if (copies == NULL) {
        status = NMO_ERR_NOMEM;
        goto done;
    }
    for (size_t i = 0; i < n; i++) {
        const eng_array_t *array = eng_find_array(engine, NMO_ARRAY_DATA(nmo_object_id_t, &set.ids)[i]);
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
    size_t first_node = engine->nodes.count;
    uint32_t first_object = 0;
    (void)eng_beobjects_slice(engine, &first_object);
    size_t first_link = engine->links.count;
    batches = nmo_alloc_zeroed_array(allocator, n, sizeof(*batches), _Alignof(copy_batch_t));
    if (batches == NULL || !build_copy_order(&set, &order)) {
        status = NMO_ERR_NOMEM;
        goto done;
    }
    /* The copies' IDs and rows: a batch for each module the originals' copies group with, in the
       order of its first original */
    size_t batch_count = 0;
    for (size_t i = 0; i < n; i++) {
        if (copies[i] != 0) continue;
        const eng_module_t *module = eng_module_of(engine, NMO_ARRAY_DATA(nmo_object_id_t, &set.ids)[i], NULL);
        if (module == NULL) {
            status = NMO_ERR_INVALID_STATE;
            goto done;
        }
        status = add_copies(engine, module->owner, &set, &order, copies, &batches[batch_count++]);
        if (status != NMO_OK) goto done;
    }
    /* Their states, once every copy has its ID, so every reference reaches its copy */
    for (size_t i = 0; i < n; i++) {
        status = copy_state(engine, &set, copies, i);
        if (status != NMO_OK) goto done;
    }
    for (size_t b = 0; b < batch_count; b++) {
        status = load_batch(engine, &set, copies, &batches[b], dynamic);
        if (status != NMO_OK) goto done;
    }
    status = finish_copy(engine, &set, copies, arrays, first_node, first_object, first_link, activate);
    if (status == NMO_OK) {
        for (int32_t i = 0; i < count; i++) out_copies[i] = copy_of(&set, copies, ids[i]);
#ifdef NMO_COW_ENABLED
        if (plain && first_node == engine->nodes.count && first_link == engine->links.count) {
            eng_copy_recipe_t *r = &engine->last_copy;
            *r = (eng_copy_recipe_t){.deps = *deps, .count = (uint32_t)n,
                                     .activate = activate, .dynamic = dynamic};
            for (size_t i = 0; i < n; ++i) {
                r->originals[i] = NMO_ARRAY_DATA(nmo_object_id_t, &set.ids)[i];
                r->copies[i] = copies[i];
                r->classes[i] = nmo_world_class(engine->world, copies[i]);
            }
        }
#endif
    }
done:
    if (arrays != NULL) {
        for (size_t i = 0; i < n; i++) eng_array_release(&arrays[i]);
        nmo_free(allocator, arrays);
    }
    nmo_free(engine->host_allocator, order.heads);
    nmo_free(allocator, batches);
    nmo_free(allocator, copies);
    release_copy_set(&set);
    return status;
}

nmo_status_t eng_copy_objects(nmo_engine_t *engine, const nmo_object_id_t *ids, int32_t count,
                              const eng_dependencies_t *deps, bool activate, bool dynamic,
                              nmo_object_id_t *out_copies)
{
    return copy_objects(engine, ids, count, deps, activate, dynamic, out_copies, NULL);
}

#ifdef NMO_COW_ENABLED
bool eng_rebuild_copy(nmo_engine_t *engine, const eng_copy_recipe_t *r)
{
    nmo_object_id_t id = 0;
    return r->count && r->count <= ENG_COPY_MAX &&
           copy_objects(engine, r->originals, 1, &r->deps, r->activate, r->dynamic, &id, r) == NMO_OK &&
           id == r->copies[0] && !memcmp(&engine->last_copy, r, sizeof(*r));
}
#endif

static void collect_deletions(copy_set_t *set, const nmo_object_id_t *ids, int32_t count,
                              const eng_dependencies_t *deps)
{
    set->index.allocator = set->engine->world_allocator;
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
    eng_retired_parameter_value_t *values = NMO_ARRAY_DATA(eng_retired_parameter_value_t,
                                                           &engine->dynamic.retired_values);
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
            eng_storage_free(engine->world_allocator, value->data);
        }
    }
}

void eng_finish_parameter_storage_deletions(nmo_engine_t *engine)
{
    size_t count;
    eng_retired_parameter_value_t *values = take_retired_values(engine, &count);
    destroy_retired_values(engine, values, count, false);
    destroy_retired_values(engine, values, count, true);
    nmo_free(engine->world_allocator, values);
}

static nmo_status_t prepare_deletions(copy_set_t *set, eng_array_shortcut_copy_t **shortcuts)
{
    if (set->status != NMO_OK) return set->status;
    return eng_prepare_array_shortcuts(set->engine, &set->index, shortcuts);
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
        int32_t index = eng_map_get(&engine->node_map, NMO_ARRAY_DATA(nmo_object_id_t, &set->ids)[i]);
        if (index >= 0 && nmo_world_has(engine->world, NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index].owner)) {
            eng_block_callback(engine, index, NMO_ENGINE_MSG_DETACH);
        }
    }
    eng_managers_sequence_to_be_deleted(engine, set->ids.data, set->ids.count);
    destroy_retired_values(engine, values, value_count, false);
    for (size_t i = 0; i < set->ids.count; ++i) {
        eng_notify_parameter_delete(engine, NMO_ARRAY_DATA(nmo_object_id_t, &set->ids)[i]);
    }
    eng_apply_array_shortcuts(engine, shortcuts);
    for (size_t i = 0; i < set->ids.count; ++i) {
        nmo_object_id_t id = NMO_ARRAY_DATA(nmo_object_id_t, &set->ids)[i];
        eng_retire_object_attributes(engine, id);
        eng_array_t *array = eng_find_array(engine, id);
        if (array != NULL) eng_retire_array_in_batch(engine, array);
    }
    for (size_t i = 0; i < set->ids.count; ++i) {
        eng_destroy_object_now(engine, NMO_ARRAY_DATA(nmo_object_id_t, &set->ids)[i]);
    }
    eng_entities_sync(engine);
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
    nmo_free(engine->world_allocator, values);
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
    eng_delete_request_t *request = nmo_alloc(engine->world_allocator,
        sizeof(*request) + bytes, _Alignof(eng_delete_request_t));
    if (request == NULL) return NMO_ERR_NOMEM;
    eng_dependencies_t *options = NULL;
    if (deps != NULL) {
        options = nmo_alloc(engine->world_allocator, sizeof(*options), _Alignof(eng_dependencies_t));
        if (options == NULL) {
            nmo_free(engine->world_allocator, request);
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

bool eng_is_preparing_deletion(const nmo_engine_t *engine)
{
    return engine != NULL && engine->dynamic.preparing_delete;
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
    nmo_status_t status = prepare_deletions(&set, &shortcuts);
    if (status == NMO_OK) finish_deletions(&set, shortcuts, false, false);
    release_copy_set(&set);
    return status;
}

static void free_delete_request(nmo_engine_t *engine, eng_delete_request_t *request)
{
    nmo_free(engine->world_allocator, request->deps);
    nmo_free(engine->world_allocator, request);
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
    nmo_status_t status = prepare_deletions(&set, &shortcuts);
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

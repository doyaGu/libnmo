/**
 * @file kernel/object/module.h
 * @brief The documents the engine runs and the IDs their objects take, and
 *        building their behaviors.
 */

#ifndef ENG_KERNEL_OBJECT_MODULE_H
#define ENG_KERNEL_OBJECT_MODULE_H

#include "../base/base.h"
#include "../world/world.h"

#include "behavior/nmo_script_model.h"
#include "object/builtin/nmo_attributemanager_schemas.h"
#include "object/builtin/nmo_timemanager_schemas.h"
#include "object/nmo_object_repository.h"
#include "document/nmo_document.h"
#include "document/nmo_document_load.h"

typedef struct eng_module_settings {
    bool has_behavior_budget;
    int32_t behavior_budget;
    bool has_time;
    nmo_timemanager_state_t time;
} eng_module_settings_t;

nmo_status_t eng_module_read_settings(nmo_allocator_t *allocator, const nmo_document_t *document,
                                      bool read_behavior, eng_module_settings_t *settings);

/* Immutable parsed file shared across worker engines via nmo_engine_module_cache_t. */
typedef struct eng_shared_module {
    uint8_t digest[32];
    uint64_t file_size;
    nmo_document_t *document;
    const nmo_object_repository_t *repo;
    nmo_script_model_t *model;
    nmo_arena_t *meta_arena;
    const char **message_names;
    uint32_t message_name_count;
    nmo_attributemanager_state_t attributes;
    eng_module_settings_t settings;
    nmo_object_id_t highest_id;
    struct eng_shared_module *next;
} eng_shared_module_t;

/* A module of objects only the world holds: no document, its IDs are world IDs */
#define ENG_MODULE_WORLD 1u

/* The script model of a world module and what it reads: the world over the module's window */
typedef struct eng_world_model eng_world_model_t;

/*
 * A document the engine runs, or part of one: the objects of its document
 * whose IDs are in [first_local, last_local]. An engine ID is the document
 * ID plus `offset` (wrapping, so a window far into a document can start right
 * after the engine's last ID); `limit` is the engine ID of last_local. The
 * first module is the document the engine was made for, then each file
 * loaded since. Its message and attribute types map to the engine's.
 *
 * A world module (ENG_MODULE_WORLD) is a window of objects made at run time,
 * which only the world holds: the objects blocks create, and each batch of
 * copies or related objects of a loaded file's objects. It has no document,
 * its offset is 0 and its IDs are world IDs; its model is built from the
 * world. A document ID outside its window (from a chunk or a value its
 * objects copied) is its origin's, the document its copies came from.
 */
typedef struct eng_module {
    const struct nmo_engine *engine;
    /* The module whose objects a copy groups with: the file a world module's copies came from,
       or the module of created objects that took them; itself otherwise */
    int32_t owner;
    uint32_t flags;          /* ENG_MODULE_WORLD */
    /* A world module's: the module whose document names the IDs its chunks and copied values
       hold (-1: none, the IDs are world IDs), the IDs its window has given (created objects),
       and its model's source */
    int32_t origin;
    nmo_object_id_t taken;
    eng_world_model_t *world_model;
    /* Non-NULL while this module borrows an immutable entry from engine->module_cache. */
    eng_shared_module_t *shared;
    /* The document the module reads, which nothing writes: the host's or the module cache's,
       borrowed, or one the engine loaded (`owns_document`: freed with the module); NULL for a
       world module */
    nmo_document_t *document;
    bool owns_document;
#ifdef NMO_ENGINE_GUARD_DOCUMENTS
    uint64_t guard;          /* the document's fingerprint when the module was opened */
#endif
    const nmo_object_repository_t *repo;
    nmo_script_model_t *model;
    nmo_object_id_t offset;
    nmo_object_id_t limit;
    nmo_object_id_t first_local, last_local;
    int32_t *message_types;
    uint32_t message_type_count;
    int32_t *attribute_types;
    uint32_t attribute_type_count;
    char *name;              /* a loaded file: the name it was loaded by */
    bool created;            /* the objects blocks create */
    /* Cache of the module's engine IDs in repository order, made for the window and
       repository size it was made with (the engine never removes repository objects) */
    nmo_object_id_t *loaded;
    int32_t loaded_count;
    size_t loaded_capacity;
    size_t loaded_repo_count;
    nmo_object_id_t loaded_first, loaded_last;
} eng_module_t;

/* Part of a module to build or load: its objects with IDs in [first, last] */
struct eng_range {
    int32_t module;
    nmo_object_id_t first, last;
};

/* kernel/object/module.c */
/*
 * Add a document the engine loaded: its ID range, script model, and message
 * and attribute types. Once added, the engine frees the document with the
 * module.
 */
nmo_status_t eng_module_open(nmo_engine_t *engine, nmo_document_t *document, int32_t *out_module);
/* Add the host's document, borrowed as it is (it outlives the engine and nothing writes it) */
nmo_status_t eng_module_open_host(nmo_engine_t *engine, nmo_document_t *document);
#ifdef NMO_ENGINE_GUARD_DOCUMENTS
/* NMO_ENGINE_GUARD_DOCUMENTS: take a module's document fingerprint when it opens; at
   window load and nmo_engine_destroy a changed document aborts */
void eng_module_guard_open(nmo_engine_t *engine, eng_module_t *module);
void eng_module_guard_check(const nmo_engine_t *engine, const eng_module_t *module, size_t index);
#endif
void eng_free_modules(nmo_engine_t *engine);
/* A range of runtime IDs can borrow another module's repository and document. */
int32_t eng_module_owner_index(const nmo_engine_t *engine, const eng_module_t *module);
/* Take object `id` out of the world (its ID stays taken); its document, if it has one, keeps it,
   and nothing reads presence there. False when the world has no such object */
bool eng_discard_object(nmo_engine_t *engine, nmo_object_id_t id);
/* Hide `id` (destroyed, or a shortcut replacement taken away for a while) or show it again
   (nmo_world_set_hidden) */
void eng_set_hidden(nmo_engine_t *engine, nmo_object_id_t id, bool hidden);
/* Whether the engine destroyed object `id` (nmo_engine_destroy_object) or took it away for a
   while (an array shortcut's replacement): the world holds it hidden */
bool eng_destroyed(const nmo_engine_t *engine, nmo_object_id_t id);
/* Rename `id` through the world (nmo_world_set_name) */
nmo_status_t eng_set_object_name(nmo_engine_t *engine, nmo_object_id_t id, const char *name);
#ifdef NMO_HAS_CHECKPOINTS
bool eng_module_cache_retain(nmo_engine_module_cache_t *cache);
void eng_module_cache_release(nmo_engine_module_cache_t *cache);
nmo_status_t eng_module_cache_load(nmo_engine_module_cache_t *cache, const char *path,
                                   eng_shared_module_t **out_entry);
#endif
/* Object Load uses the loaded Level or the Add To Scene input to place objects. */
nmo_status_t eng_load_object_file(nmo_engine_t *engine, const char *name, bool dynamic,
                                   bool add_to_scene, int32_t *out_file);
/* The document of engine ID `id`, and its ID there; NULL when none has it. */
const eng_module_t *eng_module_of(const nmo_engine_t *engine, nmo_object_id_t id,
                                  nmo_object_id_t *out_local);
/* The objects of class `class_id` (exactly) the documents and world modules hold, those the world
   has (not destroyed or discarded), by engine ID (their creation order) */
size_t eng_objects_of_class(nmo_engine_t *engine, uint32_t class_id, nmo_object_id_t **out_ids);
/* The document object of engine ID `id`, as it was loaded; NULL for an object the world does not
   have (destroyed or discarded: its document keeps it) or one in no document */
const nmo_object_t *eng_find_object(const nmo_engine_t *engine, nmo_object_id_t id);
/* The engine's world: its own storage, which keeps no state for loaded rows of the 8 behavior
   graph and parameter classes (behaviors, behavior IOs and links, parameter inputs, parameter
   operations, parameter locals, parameter outputs, and parameters) */
nmo_status_t eng_world_open(nmo_engine_t *engine);
/* The state as `layer` of object `id` of a behavior graph class: the world's for one made or
   copied at run time (*out_module NULL: it holds engine IDs), else its document's, and in
   *out_module the module whose document IDs it holds (eng_module_id makes them engine IDs);
   NULL (and *out_module NULL) for none, or an object the world does not show */
const void *eng_graph_state(const nmo_engine_t *engine, nmo_object_id_t id, nmo_class_id_t layer,
                            const eng_module_t **out_module);
/* The saved state of parameter `id` as a CKParameter: the world's, or its document's for a class
   the world keeps no state of (a local). For a document's state *io_module becomes the module
   whose IDs it holds and *out_holder 0, else *out_holder is `id`: what eng_parameter_state_bytes
   takes. NULL for none */
const struct nmo_parameter_state *eng_parameter_saved_state(const nmo_engine_t *engine,
                                                            nmo_object_id_t id,
                                                            const eng_module_t **io_module,
                                                            nmo_object_id_t *out_holder);
/* Read the authored state for an object's type or one of its ancestors. */
const void *eng_object_typed_state(const nmo_engine_t *engine, nmo_object_id_t id, nmo_guid_t type);
/* A module's document IDs as the engine maps them, as an nmo_object_id_map_fn's user */
typedef struct eng_module_map {
    const nmo_engine_t *engine;
    int32_t module;
} eng_module_map_t;
nmo_object_id_t eng_module_map_id(void *user, nmo_object_id_t local);
/* Make a module's window of its document the world's (nmo_world_load), leaving the behavior
   graph's states in the document */
nmo_status_t eng_world_load_window(nmo_engine_t *engine, int32_t module);
/* A world query over the objects of a loaded range, in engine order */
nmo_world_query_desc_t eng_range_query(const nmo_engine_t *engine, const eng_range_t *range,
                                       nmo_class_id_t class_id, bool derived);
/* The name of object `i` of a walk's current range as nmo_engine_object_name gives it */
const char *eng_walk_object_name(const nmo_engine_t *engine, const nmo_world_iter_t *it, uint32_t i);
/* The first object named `name` (of class `class_id` or one derived, unless 0), in document order */
nmo_object_id_t eng_object_named(const nmo_engine_t *engine, const char *name, uint32_t class_id);
nmo_object_id_t eng_create_object(nmo_engine_t *engine, uint32_t class_id, const char *name);
nmo_object_id_t eng_create_runtime_object(nmo_engine_t *engine, uint32_t class_id, const char *name);
/* A generated animation in its model's document, with ordinary local references. */
nmo_object_id_t eng_create_related_object(nmo_engine_t *engine, nmo_object_id_t model, uint32_t class_id);
/* A named object in the model's document, with an explicit dynamic flag. */
nmo_object_id_t eng_create_related_object_with_options(nmo_engine_t *engine, nmo_object_id_t model,
    uint32_t class_id, const char *name, bool dynamic);
/* The engine ID of the object a chunk of the module's file names by its own ID (the CK_ID it
   was saved with, as a chunk saved without the file's context has it); the ID itself as the
   module's when no object of the file had it */
nmo_object_id_t eng_module_file_object(const eng_module_t *module, nmo_object_id_t file_id);
/* The engine ID of an object of a module's document outside its window */
nmo_object_id_t eng_module_id_outside(const eng_module_t *module, nmo_object_id_t local);
/* The module whose document a chunk or copied value of `module`'s objects names IDs in: itself, or
   a world module's origin (NULL for none) */
const eng_module_t *eng_module_document(const eng_module_t *module);
/* A new world module of `count` IDs at the end of the engine's (world reserved), grouping with
   `owner`'s copies; its index, -1 on failure */
int32_t eng_world_module_open(nmo_engine_t *engine, int32_t owner, nmo_object_id_t count);
/* The IDs [*out_first, *out_first + count - 1] for `count` objects made with `owner`'s: the
   created objects' window while it has room, else a new world module's. The module; -1 on
   failure */
int32_t eng_world_module_take(nmo_engine_t *engine, int32_t owner, nmo_object_id_t count,
                              nmo_object_id_t *out_first);
/* A new object `id` (a world module's) of the class and name, with the state a new object of the
   class has; false, nothing left behind, when it cannot be made */
bool eng_add_new_object(nmo_engine_t *engine, nmo_object_id_t id, uint32_t class_id, const char *name);
/* Build world module `index`'s script model again over the IDs its window has given */
nmo_status_t eng_world_module_model(nmo_engine_t *engine, int32_t index);
/* The engine ID of a document's object ID; 0 stays 0. */
static inline nmo_object_id_t eng_module_id(const eng_module_t *module, nmo_object_id_t local)
{
    if (local == 0 || module == NULL) {
        return local;
    }
    if (local >= module->first_local && local <= module->last_local) {
        return local + module->offset;
    }
    return eng_module_id_outside(module, local);
}
static inline bool eng_module_has(const eng_module_t *module, nmo_object_id_t local)
{
    return local >= module->first_local && local <= module->last_local;
}
/* Where the references of a saved state come from: the live state of an object (read through
   the world), a chunk of the module's document decoded with its context (the document's IDs),
   or a chunk embedded in a state, decoded alone (the IDs saved with its file's context, or
   without it the file's own) */
typedef enum eng_saved_refs {
    ENG_SAVED_REFS_LIVE,
    ENG_SAVED_REFS_DOCUMENT,
    ENG_SAVED_REFS_EMBEDDED_RUNTIME,
    ENG_SAVED_REFS_EMBEDDED_FILE_ID,
} eng_saved_refs_t;

/* The engine ID a reference of a saved state names: a world state's (ENG_SAVED_REFS_LIVE) as
   it is, the others through `module`, the document of the chunk */
nmo_object_id_t eng_resolve_saved_ref(const eng_module_t *module, eng_saved_refs_t refs,
                                      const nmo_ref_t *ref);
/* The engine ID an object's reference names in the object's document; 0 for none or a
   destroyed object */
nmo_object_id_t eng_object_ref(const nmo_engine_t *engine, nmo_object_id_t owner,
                               const nmo_ref_t *ref);
/* CKObject's CK_OBJECT_FLAGS visibility bits (kernel/object/object_visibility.c) */
#define OBJECT_VISIBLE 0x40
#define OBJECT_HIERARCHICAL_HIDE 0x200
/* The flags now: CKObject::Show's, else the document's */
int32_t eng_object_flags(const nmo_engine_t *engine, nmo_object_id_t id);
/* CKObject::Show (CKSHOW, CKHIDE or CKHIERARCHICALHIDE); a group shows its objects too. */
bool eng_show(nmo_engine_t *engine, nmo_object_id_t id, int32_t show);
/* The object's CK_OBJECT_VISIBLE and HIERACHICALHIDE flags, and setting them on it alone */
int32_t eng_object_visibility(const nmo_engine_t *engine, nmo_object_id_t id);
bool eng_set_object_visibility(nmo_engine_t *engine, nmo_object_id_t id, int32_t flags);
nmo_object_id_t eng_next_engine_id(const nmo_engine_t *engine);
/* The whole window of a module */
eng_range_t eng_module_range(const nmo_engine_t *engine, int32_t module);
nmo_status_t eng_load_range(nmo_engine_t *engine, int32_t module, nmo_object_id_t first,
                            nmo_object_id_t last);
/* A document's message or attribute type as the engine's */
int32_t eng_module_message_type(const eng_module_t *module, int32_t type);
int32_t eng_module_attribute_type(const eng_module_t *module, int32_t type);

/* kernel/object/build.c */
/* Build the behaviors, parameters and script owners of document `module`. */
nmo_status_t eng_build_module(nmo_engine_t *engine, const eng_range_t *range);
typedef struct nmo_parameter_state nmo_parameter_state_t;
/*
 * The bytes a CKParameter of document `module` holds in memory, from its
 * saved state, allocated from storage (NULL uses the C heap); zeroes of `fallback_size` when the
 * state holds no flat value. Object IDs and message and attribute types come
 * out as the engine's. `holder` is the parameter whose live state `state` is, 0 for a state
 * decoded from a chunk of the document.
 */
bool eng_parameter_state_bytes(nmo_allocator_t *storage, const eng_module_t *module, nmo_object_id_t holder,
                               const nmo_parameter_state_t *state, size_t fallback_size,
                               uint8_t **out_data, uint32_t *out_size);

bool eng_collection_state_bytes(nmo_allocator_t *storage, const eng_module_t *module, const nmo_parameter_state_t *state,
                                  bool saved_ids, bool world_state, uint8_t **out_data, uint32_t *out_size);

/* kernel/object/classes.c */
/* The class of object `id` in the document; 0 when there is none. */
nmo_class_id_t eng_object_class(nmo_engine_t *engine, nmo_object_id_t id);
/* CKIsChildClassOf for class ids. */
bool eng_is_child_class(const nmo_engine_t *engine, nmo_class_id_t class_id, nmo_class_id_t base);

/* How a file the engine or a module cache loads is read, by `files`: its document's description,
   in `storage` when not NULL (a world region, so that a restore to before the load takes it back,
   or a module cache's allocator; the document borrows the context, which they pin), and its load
   options (kernel/object/module.c) */
void eng_file_load_setup(const nmo_engine_file_options_t *files, const nmo_allocator_t *storage,
                         nmo_document_desc_t *out_desc, nmo_load_options_t *out_options);
/* A message type appended under `name`, even if one has it; -1 out of memory */
int32_t eng_message_type_append(nmo_engine_t *engine, const char *name);

/* What the layers below the lifecycle layer ask of it (kernel/lifecycle/), which lifecycle/engine.c
   hands the engine when it is made (engine->lifecycle): destroying an object now, or objects with their
   dependencies; whether a destruction waits for the end of the frame; the check after an
   attribute's parameter went; finishing a shutdown asked for during a callback */
struct eng_lifecycle_services {
    void (*destroy_object_now)(nmo_engine_t *engine, nmo_object_id_t id);
    nmo_status_t (*destroy_objects)(nmo_engine_t *engine, const nmo_object_id_t *ids, int32_t count,
                                    const eng_dependencies_t *deps);
    bool (*should_defer_deletion)(const nmo_engine_t *engine);
    void (*check_after_attribute_deletion)(nmo_engine_t *engine);
    void (*finish_shutdown)(nmo_engine_t *engine);
};

#endif /* ENG_KERNEL_OBJECT_MODULE_H */

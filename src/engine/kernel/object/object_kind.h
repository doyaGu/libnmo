/**
 * @file kernel/object/object_kind.h
 * @brief Object kinds: what a class of objects does at run time beyond its
 *        document state (CKObject's virtual Save and Load in their non-file
 *        form), registered per class (kernel/object/object_kind.c).
 *
 * A kind belongs to the module that keeps the class's run time state. The
 * kernel walks the kinds that apply to an object, by its class, instead of
 * naming the classes: src/engine/modules.c adds them before the engine starts.
 */

#ifndef ENG_KERNEL_OBJECT_OBJECT_KIND_H
#define ENG_KERNEL_OBJECT_OBJECT_KIND_H

#include "../base/base.h"

typedef struct copy_set eng_copy_prepare_t;
typedef struct nmo_arena nmo_arena_t;
#include "module.h"
#include "format/nmo_chunk.h"
#include "format/nmo_object.h"

/* Where a saved object state is read from (CKReadObjectState of a chunk, such as a scene's
   initial conditions in a file): the object, its state decoded from the chunk, the chunk, and
   how the chunk names objects */
typedef struct eng_state_source {
    nmo_object_id_t id;
    nmo_object_t *decoded;
    nmo_chunk_t *chunk;
    const eng_module_t *module;
    bool own_ids; /* the chunk names objects by the IDs it was saved with, not the document's */
} eng_state_source_t;

/* The engine ID of an object the source names by `ref` */
nmo_object_id_t eng_state_source_ref(const eng_state_source_t *source, const nmo_ref_t *ref);
/* The decoded state of the class `guid` names, when the object is of that class or derives
   from it; NULL otherwise */
const void *eng_state_source_ancestor(nmo_engine_t *engine, const eng_state_source_t *source,
                                      nmo_guid_t guid);

/* Read-only export context passed to eng_object_kind_t::export_state so sidecars
   can remap engine IDs and synthesize inline parameter objects without mutating
   the engine. */
typedef struct eng_export_context {
    nmo_arena_t *arena;
    nmo_object_id_t (*map_id)(void *user, nmo_object_id_t engine_id);
    nmo_status_t (*add_synthetic_object)(
        void *user,
        nmo_class_id_t class_id,
        const char *name,
        uint32_t flags,
        nmo_object_id_t *out_doc_id,
        void **out_state);
    void *(*find_exported_state)(
        void *user,
        nmo_object_id_t doc_id,
        nmo_class_id_t *out_class_id);
    nmo_status_t (*serialize_state_chunk)(
        void *user,
        nmo_class_id_t class_id,
        const void *state,
        uint32_t save_flags,
        nmo_chunk_t **out_chunk);
    void *user;
} eng_export_context_t;

/* Read-only dependency collector passed to eng_object_kind_t::export_dependencies
   during CK_DEPENDENCIES_SAVE subset expansion. Must not mutate `engine`. */
typedef struct eng_export_dep_collector {
    uint32_t (*class_mask)(const void *user, nmo_class_id_t class_id);
    void (*add_id)(void *user, nmo_object_id_t engine_id);
    void (*add_ref)(void *user, const nmo_ref_t *ref);
    void *user;
} eng_export_dep_collector_t;

struct eng_object_kind {
    const char *name;
    nmo_class_id_t class_id; /* objects of this class and the classes derived from it */
    size_t saved_size;       /* the kind's part of a saved object state; it starts zeroed */
    /* CKSaveObjectState: the object's run time members into `saved`. NMO_ERR_NOT_FOUND keeps no
       part (nothing to save); another failure fails the save. NULL saves none. */
    nmo_status_t (*capture)(nmo_engine_t *engine, nmo_object_id_t id, void *saved);
    /* The same from a state saved in a chunk */
    nmo_status_t (*read)(nmo_engine_t *engine, const eng_state_source_t *source, void *saved);
    /* CKReadObjectState: the object takes the part back. The kernel's own members (visibility,
       a 3D entity's flags, parent and matrix) are back already; its curves come after. */
    void (*apply)(nmo_engine_t *engine, nmo_object_id_t id, const void *saved);
    /* Free what the part owns (not the part); NULL for nothing */
    void (*release)(void *saved);

    /* CKObject::PrepareDependencies: the objects a copy or delete of this one brings, after the
       kernel's (its attributes, a 3D entity's children and mesh, a group's or array's objects) */
    void (*prepare_dependencies)(nmo_engine_t *engine, eng_copy_prepare_t *prepare,
                                 nmo_object_id_t id, nmo_class_id_t class_id);
    /* CKObject::Copy: `copy` takes the run time members of `original`, after the kernel's own
       (attributes, curves, arrays, groups); NMO_ERR_NOMEM fails the copy */
    nmo_status_t (*copy)(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy,
                         const eng_copy_t *set);
    /* CKObject::RemapDependencies: once the copy's 3D entity state is in place, the members of
       `copy` that name objects of the copy name their copies */
    void (*remap_dependencies)(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy,
                               const eng_copy_t *set);
    /* CKObject::PreDelete: the object is destroyed; free its own run time state. After every
       manager dropped its references to the object (forget_object), before the kernel lets go
       of its curve and 3D entity. */
    void (*pre_delete)(nmo_engine_t *engine, nmo_object_id_t id);

    /* Room for one more object of the class made at run time, before it is made, so that
       created cannot fail; false out of memory */
    bool (*prepare_create)(nmo_engine_t *engine);
    /* An object of the class was made at run time (eng_create_runtime_object()) */
    void (*created)(nmo_engine_t *engine, nmo_object_id_t id);
    /* The behavior manager processes the object each frame without a script
       (CKCharacter's automatic processing), and processes it */
    bool (*automatic)(nmo_engine_t *engine, nmo_object_id_t id);
    nmo_status_t (*process)(nmo_engine_t *engine, nmo_object_id_t id, float delta);

    /* A box the object keeps itself, in its own space (a 3D sprite's quad); false for none,
       so the box of its mesh is used */
    bool (*local_box)(nmo_engine_t *engine, nmo_object_id_t id, nmo_vector_t *min, nmo_vector_t *max);

    /* Project read-only runtime sidecar state onto `exported_state` (the newly copied
       document state for `id`). Must NOT mutate `engine` or source documents. NULL if none. */
    nmo_status_t (*export_state)(const nmo_engine_t *engine, nmo_object_id_t id,
                                 nmo_class_id_t class_id, void *exported_state,
                                 const eng_export_context_t *ctx);

    /* Project one captured IC part (`saved`) onto a temporary schema state (`dst_state`
       of class `class_id`) and OR required memory-mode `CK_STATESAVE_*` flags into
       `*io_save_flags`. Must NOT mutate `engine` or source documents. NULL if none. */
    nmo_status_t (*export_ic)(const nmo_engine_t *engine, nmo_object_id_t id,
                              nmo_class_id_t class_id, const void *saved,
                              void *dst_state, uint32_t *io_save_flags,
                              const eng_export_context_t *ctx);

    /* Read-only CKObject::PrepareDependencies for CK_DEPENDENCIES_SAVE subset export.
       Must NOT mutate `engine` or source documents. NULL if none. */
    void (*export_dependencies)(const nmo_engine_t *engine, nmo_object_id_t id,
                                nmo_class_id_t class_id,
                                const eng_export_dep_collector_t *deps);
};

/* One kind's part of a saved object state, and the parts of one state in the order the
   kinds were added */
typedef struct eng_saved_part {
    const eng_object_kind_t *kind;
    void *data;
} eng_saved_part_t;

typedef struct eng_saved_parts {
    eng_saved_part_t *data;
    uint32_t count;
} eng_saved_parts_t;

/* Add a kind; only before the engine starts (NMO_ERR_INVALID_STATE after) */
nmo_status_t eng_add_object_kind(nmo_engine_t *engine, const eng_object_kind_t *kind);
/* Every kind of the class's capture, or read, into `out` (empty); on failure the parts made so
   far stay in `out` for eng_saved_parts_release() */
nmo_status_t eng_object_kinds_capture(nmo_engine_t *engine, nmo_object_id_t id,
                                      nmo_class_id_t class_id, eng_saved_parts_t *out);
nmo_status_t eng_object_kinds_read(nmo_engine_t *engine, const eng_state_source_t *source,
                                   eng_saved_parts_t *out);
/* Each part back onto the object, in order */
void eng_saved_parts_apply(nmo_engine_t *engine, nmo_object_id_t id, const eng_saved_parts_t *parts);
void eng_saved_parts_release(nmo_allocator_t *storage, eng_saved_parts_t *parts);
/* Every kind of the class's prepare_dependencies, copy or remap_dependencies, in order */
void eng_object_kinds_prepare(nmo_engine_t *engine, eng_copy_prepare_t *prepare, nmo_class_id_t class_id,
                              nmo_object_id_t id);
nmo_status_t eng_object_kinds_copy(nmo_engine_t *engine, nmo_class_id_t class_id, nmo_object_id_t original,
                                   nmo_object_id_t copy, const eng_copy_t *set);
void eng_object_kinds_remap(nmo_engine_t *engine, nmo_class_id_t class_id, nmo_object_id_t original,
                            nmo_object_id_t copy, const eng_copy_t *set);
void eng_object_kinds_pre_delete(nmo_engine_t *engine, nmo_class_id_t class_id, nmo_object_id_t id);
bool eng_object_kinds_prepare_create(nmo_engine_t *engine, nmo_class_id_t class_id);
void eng_object_kinds_created(nmo_engine_t *engine, nmo_class_id_t class_id, nmo_object_id_t id);
/* Whether a kind of the object's class processes it automatically, and that processing */
bool eng_object_kinds_automatic(nmo_engine_t *engine, nmo_object_id_t id);
nmo_status_t eng_object_kinds_process(nmo_engine_t *engine, nmo_object_id_t id, float delta);
bool eng_object_kinds_local_box(nmo_engine_t *engine, nmo_object_id_t id, nmo_vector_t *min, nmo_vector_t *max);
/* Read-only export projection for all kinds matching `class_id`. */
nmo_status_t eng_object_kinds_export(const nmo_engine_t *engine, nmo_object_id_t id,
                                     nmo_class_id_t class_id, void *exported_state,
                                     const eng_export_context_t *ctx);
/* Read-only CK_DEPENDENCIES_SAVE expansion for all kinds matching `class_id`. */
void eng_object_kinds_export_dependencies(const nmo_engine_t *engine, nmo_object_id_t id,
                                          nmo_class_id_t class_id,
                                          const eng_export_dep_collector_t *deps);
/* Read-only IC projection for all captured parts on an eng_ic_t. */
nmo_status_t eng_saved_parts_export_ic(const nmo_engine_t *engine, nmo_object_id_t id,
                                       nmo_class_id_t class_id, const eng_saved_parts_t *parts,
                                       void *dst_state, uint32_t *io_save_flags,
                                       const eng_export_context_t *ctx);
/* Filter and remap non-zero engine IDs into an nmo_ref_t nmo_array_t (`dst_refs`). */
nmo_status_t eng_export_map_ref_array(const nmo_object_id_t *ids, size_t count,
                                      nmo_array_t *dst_refs,
                                      const eng_export_context_t *ctx);
/* The engine is destroyed */
void eng_free_object_kinds(nmo_engine_t *engine);

#endif /* ENG_KERNEL_OBJECT_OBJECT_KIND_H */

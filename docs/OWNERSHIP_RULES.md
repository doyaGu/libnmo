# Ownership Rules

## Naming Conventions

libnmo uses naming conventions to communicate ownership semantics.
All pointer-returning public API functions follow one of these patterns:

| Pattern | Ownership | Caller Responsibility |
|---------|-----------|----------------------|
| `*_create()` | **Owned** | Must call matching `*_destroy()` or `*_release()` |
| `*_clone()` | **Owned** (new copy) | Must call matching `*_destroy()` |
| `*_take()` | **Transfer** | Caller receives ownership; source pointer nullified |
| `*_detach()` | **Transfer** | Caller receives ownership; container no longer owns |
| `*_get_*()` | **Borrowed** | Must NOT destroy; valid until parent is destroyed |
| `*_find_*()` | **Borrowed** | Must NOT destroy; valid until parent is modified |
| `*_alloc()` | **Arena/pool** | Freed when arena/pool is destroyed; no explicit free |

## Ownership Tags (Debug Mode)

The `nmo_ownership_tag_t` enum (`include/core/nmo_ownership.h`) tracks
allocation origin at runtime in debug builds:

```c
NMO_OWNERSHIP_UNKNOWN   // Not yet classified
NMO_OWNERSHIP_ARENA     // Arena-allocated (freed with arena)
NMO_OWNERSHIP_HEAP      // Heap-allocated (explicit free required)
NMO_OWNERSHIP_EXTERNAL  // Externally managed (caller owns)
```

Debug assertions via `NMO_OWNERSHIP_EXPECT()` and
`NMO_OWNERSHIP_ASSERT_VALID()` catch misuse at runtime.

## Reference Counting

`nmo_context_t` uses atomic reference counting:

```c
nmo_context_t *ctx = nmo_context_create(&desc);  // refcount = 1
nmo_context_retain(ctx);                          // refcount = 2
nmo_context_release(ctx);                         // refcount = 1
nmo_context_release(ctx);                         // refcount = 0, freed
```

`retain`/`release` are thread-safe. All other context operations require
caller synchronization.

`nmo_document_t` is reference-counted too, but not atomically: its count lives
in the document's own allocator, and a document belongs to one thread (a running
engine borrows `nmo_document_t` read-only and keeps and rolls back mutable runtime
state in `nmo_world_t`). Hold a document with `nmo_document_retain()` only when
it was made in an allocator you own, and let it go with `nmo_document_release()`;
the last release frees it. To share a document's contents with another thread
or an independent editor, give it a `nmo_document_clone()`.

## Arena Lifetime

All `nmo_arena_alloc()` returns are valid until the arena is destroyed
or rewound past the allocation point. Rules:

- Document arena: lives as long as the document
- Chunk arenas: live for the chunk's lifetime
- `nmo_arena_mark()` / `nmo_arena_rewind()`: LIFO scoped deallocation

Do NOT free arena-allocated pointers individually.

## Document Ownership

`nmo_document_t` owns the loaded file's arena, object repository, file state,
shadow storage, and lazy object index; the former session storage is folded
directly into `nmo_document_t`.

```
nmo_context_t (refcounted)
  |
  +-- nmo_document_t (refcounted in its own allocator, single-threaded)
        |
        +-- nmo_arena_t (owned, document lifetime)
        +-- nmo_object_repository_t (owned)
        |     +-- nmo_object_t[] (arena-allocated, borrowed via get/find)
        +-- nmo_file_state_t (embedded struct)
        |     +-- .manager_data (borrowed, arena-allocated during load)
        |     +-- .plugin_deps (borrowed, arena-allocated during load)
        +-- nmo_shadow_storage_t (owned)
        +-- nmo_object_index_t (lazy, owned)
```

## Object Repository

```c
// Add: repository takes ownership, nullifies caller's pointer
nmo_object_repository_add(repo, &obj);  // obj becomes NULL

// Find: returns borrowed pointer (valid until repo modified)
nmo_object_t *obj = nmo_object_repository_find_by_id(repo, id);

// Take: caller receives ownership back
nmo_object_t *obj = nmo_object_repository_take(repo, id);
```

## Extension Host

When registering type or manager contributions, the extension host
deep-copies all strings and descriptors. Plugin arena can be freed
after registration without affecting the type registry.

## File State (Round-Trip Metadata)

`nmo_document_get_file_state()` returns a borrowed view of:
- `info`: file format metadata (versions, counts, write mode)
- `manager_data`: serialized manager chunks (arena-allocated)
- `plugin_deps`: plugin dependency table (arena-allocated)

All pointers within are arena-allocated during load and valid for the
document's lifetime. The load pipeline fills them in; after that the file
info and included files change only inside an edit transaction
(`nmo_document_edit_set_file_info()` and the included-file edits in
`document/nmo_document_edit.h`), which a rollback restores. The repository is read through a const pointer (`nmo_document_get_repository()`);
objects in a document change only through an edit, while a running engine owns
its mutable runtime state in `nmo_world_t` and leaves borrowed documents
unchanged.

## Cross-Module Allocator Ownership Inventory

| Module | Allocator Source | Key Owned Artifacts | Deallocator / Invalidation Boundary | Failure Behavior |
| --- | --- | --- | --- | --- |
| `core` (`nmo_arena`, `nmo_allocator`) | Caller `nmo_allocator_t` or `nmo_allocator_default()` | Arenas, containers, tracking/debug wrappers | `nmo_arena_destroy()`, `nmo_arena_rewind()`, `nmo_free(alloc, ptr)` | Returns `NULL` or `NMO_ERR_NOMEM`; existing state preserved on failed realloc |
| `format` (`nmo_chunk`) | Document or chunk `nmo_arena_t` (scratch arena for temp merge tables) | Chunk buffers, sub-chunks, ID/ref/manager arrays | Freed with chunk/document arena | `nmo_chunk_merge_residue()` stages before committing to target |
| `type` / `extension` | Context arena + registry `type_allocator` / plugin arenas | Type descriptors, operation signatures, BB protos, plugin records | `nmo_type_registry_destroy()`, `nmo_behavior_registry_destroy()`, plugin unload | Registration/strict loader errors leave partial target untouched or populate report |
| `object` / `document` | Context allocator + document arena (`nmo_document_desc_t`) | Objects, states, shadow tails, file metadata | `nmo_document_release()` (last refcount); repo borrows invalidated on edit commit/delete | `serializer.c` rolls back `obj->chunk` and `fidelity_captured` on commit/strict failure |
| `edit` (`script_edit`, `edit_plan`, `behavior_execute`) | `nmo_context_get_allocator(ctx)` for `nmo_behavior_execution_t`, attachments, and tx arrays; libc heap for caller-owned `nmo_edit_plan_t` / `nmo_edit_report_t` | Edit plans, transaction logs, execution state, edit reports | `nmo_edit_plan_destroy()`, `nmo_edit_report_dispose()`, `behavior_execute_destroy()` | Rollback clears deferred changes; failed plan merges preserve source & target |
| `project` (`project_executor`, `project_plan`, `project_validator`) | `nmo_project_report_t.allocator` (`nmo_project_report_init_with_allocator()`, fallback `nmo_allocator_default()`) for diffs/evidence/`output_path`; `nmo_context_get_allocator(ctx)` for `temp_path`; libc heap for plans/validation issues | Dry-run & write-run reports, evidence arrays, plans | `nmo_project_report_dispose()`, `nmo_project_plan_destroy()`, `nmo_project_validation_report_dispose()` | Mid-loop OOM in `project_report_populate_diff()` disposes partial diffs & evidence cleanly; rollback removes temp file |

Downstream projects (`nmo-engine`, `nmo-bb`, and `nmo-cli`) maintain their own runtime, block-pack, and CLI ownership rules in their respective repositories.

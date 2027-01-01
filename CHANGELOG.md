# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).
Versions 1.2.0 to 1.4.0 at the end of this file are milestones of an earlier numbering and were
never tagged; the numbering restarted at 0.2.0.

## [Unreleased]

### Changed - The engine, the block packs and the programs are projects of their own

libnmo is now a library alone. The behavior engine is
[nmo-engine](https://github.com/doyaGu/nmo-engine), the building block packs are
[nmo-bb](https://github.com/doyaGu/nmo-bb), the command line tool is
[nmo-cli](https://github.com/doyaGu/nmo-cli) and the player is
[nmo-player](https://github.com/doyaGu/nmo-player). Each keeps the history of its files. Headers,
libraries, CMake targets and CMake components keep their names. libnmo holds files, documents,
edits, Lua, projects and the Python binding.

- **Where things went.** To nmo-engine: `src/engine`, `region`, `render`, `view`, `sim_pool`,
  `ck2_bridge` and `flow`, with their headers and tests, and the run host that programs share
  (`src/run_host`, from `cli/`). To nmo-bb: `src/bb`, `physics_ivp`, `tools/probes` and
  `tools/frida`. To nmo-cli: `cli/`, `nmo behavior run` (`run/`), the CLI's tests and
  `gen_completions.py`. To nmo-player: `apps/web`. The Ballance checkpoint harness
  (`apps/ballance`) is BallanceToolkit's `tools/checkpoint`.
- **`nmo` is built and released by nmo-cli**, with every command, `behavior run` included. libnmo's
  release packages no longer have it; nmo-cli's hold libnmo, the engine, the packs and `nmo`.
- **Building all of it:** check the repositories out side by side and build nmo-cli; installing
  that build installs libnmo, the engine and the packs with it. Each project names the revisions
  it builds with (`LIBNMO_REVISION`, `NMO_ENGINE_REVISION`, `NMO_BB_REVISION`).
- **CMake package.** `find_package(libnmo COMPONENTS engine bb_virtools)` still works when they
  are installed in one prefix: libnmo's package loads `nmo-engine` and `nmo-bb` for their
  components. Without components it loads neither, so a project that used `nmo::engine` or
  `nmo::bb_<pack>` after a plain `find_package(libnmo)` has to ask for them.
- **pkg-config.** The modules `libnmo-engine` and `libnmo-bb` are now `nmo-engine` and `nmo-bb`,
  as their projects are called. There are no aliases.
- **CMake options.** `NMO_BUILD_ENGINE`, `NMO_BUILD_TOOLS` and `NMO_PLAYER` are gone.
  `NMO_USE_ISOCLINE` is nmo-cli's. `NMO_ENGINE_GUARD_DOCUMENTS`, `NMO_ENABLE_CHECKPOINTS`,
  `NMO_CK2_SOURCE_DIR`, `NMO_CK2_LIBRARY_DIR`, `NMO_NEMOFLOW_SOURCE_DIR`, `NMO_RENDER`,
  `NMO_RENDER_GL`, `NMO_RENDER_GL3`, `NMO_RENDER_GPU` and `NMO_VIEWER` are nmo-engine's and
  `NMO_IVP_SOURCE_DIR` is nmo-bb's, and the builds on top of them take them too.
- **Shared builds make three libraries.** With `NMO_BUILD_SHARED=ON` the engine is `nmo_engine`
  and the packs are `nmo_bb`; both were compiled into `nmo`. A program that loads `nmo` at run
  time finds engine and pack functions in those. The Python binding looks for them beside
  `libnmo`. Edit, Lua and project are still in `nmo`.
- **Physics headers.** `engine/nmo_engine_physics.h` and `engine/nmo_physics_ivp.h` are nmo-bb's
  `bb/nmo_physics.h` and `bb/nmo_physics_ivp.h`; functions and types keep their names. The
  functions of `nmo_physics.h` are in `nmo_bb_physics`.
- **Pack managers** can have a slot for lookup, diagnostics and checkpoint bindings
  (`engine/sdk/nmo_engine_manager_sdk.h`), and use stored data, pose observation and callback
  scopes (`engine/sdk/nmo_engine_runtime.h`).
- `tools/scripts/package_release.py` can package another project: that project's script calls its
  `main()` with a source directory, a name and checks of its own. `--sample` and `--forbid-import`,
  which check `nmo`, are options of nmo-cli's script.
- `NMO_ENGINE_DATA_API` is defined in nmo-engine's `engine/nmo_engine.h`, no longer in `nmo_types.h`.

### Changed - One document handle

The data API has one handle, the reference-counted `nmo_document_t`; workspaces are gone
and the former session layer is folded into the document. Code written against earlier
versions changes as follows.

- **Workspaces removed.** `nmo_workspace_t`, `runtime/nmo_workspace.h` and
  `nmo_workspace_create()`, `nmo_workspace_destroy()` and `nmo_workspace_get_document()` are
  gone. Every API that took a workspace takes the document: edit transactions
  (`nmo_document_edit_begin()`), the behavior views, graphs and traces, the script model and
  index, script edits, behavior rewrites, semantic validation, the probe analyzer, the edit
  executor, `nmo_object_edit_import_json()` and the Lua script model pushers.
  `nmo_script_edit_document()`, `nmo_script_edit_document_edit()` and
  `nmo_behavior_execution_document()` replace the accessors that returned a workspace.
- **Edit transactions** are `nmo_document_edit_t` in `document/nmo_document_edit.h`
  (`nmo_document_edit_begin/commit/rollback/...`, `nmo_document_apply_edit_flags()`); the
  edit flags are `NMO_DOCUMENT_EDIT_*`, formerly `NMO_WORKSPACE_EDIT_*`.
- **File state changes inside an edit.** `nmo_document_edit_set_file_info()` and
  `nmo_document_edit_add_included_file()` (owners and attributes in an optional metadata
  argument), `_replace_included_file()`, `_remove_included_file()` and
  `_set_included_file_owners()` replace `nmo_document_set_file_info()` and the
  `nmo_document_*_included_file*()` setters; a rollback restores all of it. A new document
  can still take its file info from `nmo_document_desc_t.file_info`.
- **Documents** are created with `nmo_document_create(ctx, desc)` and loaded with
  `nmo_document_load_file(ctx, path, options, &document)` (or
  `nmo_document_load_file_ex(ctx, path, options, desc, &document)`), held with
  `nmo_document_retain()` and let go with `nmo_document_release()` (formerly
  `nmo_document_destroy()`); `nmo_document_clone()` copies the objects with their IDs.
  Objects live in the document's allocator (`nmo_load_options_t.allocator` is gone).
- **An engine only reads documents.** It borrows the host's document as it is and keeps
  what a run changes in its world (see "The engine's world" below); edit transactions are
  the one way a document changes.
- **`nmo_document_get_repository()` returns a const repository**; changes go through an
  edit. `nmo_object_edit_copy()` copies objects inside an edit (a rollback
  removes the copies) and `nmo_object_edit_destroy()` destroys them when the edit commits;
  the copy and destroy flags `NMO_RUNTIME_REQUEST_*` are declared in
  `document/nmo_document.h`. Lua's `nmo.object.create_object`, `copy_objects` and
  `destroy_objects` and the CLI's copy and delete commands run in an edit of their own, so
  they fail with `NMO_ERR_INVALID_STATE` while another edit of the document is open.
- **Session headers removed.** The `session/` headers (session, pipeline, runtime kernel,
  serializer, deserializer, reference resolver, ID mapping) are folded into the document
  layer and are no longer installed.
  `nmo_interface_view_from_behavior()`, `nmo_interface_view_find_behavior()`,
  `nmo_chunk_index_collect_entries()` and `nmo_object_hierarchy_build()` take a document,
  `nmo_summary_output_t` has a `document` member in place of `session`, and the unused
  `nmo_stats_collect()` is gone beside `nmo_document_stats_collect()`.
- **Renamed types:** `nmo_plugin_diagnostics_t`, `nmo_plugin_dependency_status_t`,
  `nmo_object_field_edit_t`, `nmo_object_field_edit_result_t` and
  `nmo_behavior_interface_diagnostics_t`, formerly `nmo_session_*`, and the
  `NMO_PLUGIN_DEP_STATUS_*` flags, formerly `NMO_SESSION_PLUGIN_DEP_STATUS_*`.
- **Headers:** `runtime/nmo_document.h`, `nmo_document_edit.h` and
  `nmo_behavior_link_edit.h` are under `document/`; there is no `runtime/` directory, and
  the forwarders `document/nmo_document.h` (to `runtime/`) and `runtime/nmo_context.h` (to
  `object/`) are gone. The session, runtime and document layers are one layer, `document`.
- **Lua:** the `nmo.workspace` and `nmo.session` modules and their handles are gone.
  Functions that took a workspace or session handle take a document handle;
  `nmo.document` gains `create`, `apply_edit_flags`, `rebuild_indexes`,
  `object_index_stats`, `invalidate_object_query`, `behavior_interface_diagnostics` and the
  `edit_flags`, `index_build_flags` and `query_index_flags` tables. A behavior execution
  callback receives `(ctx, document, runtime, tx)`.

### Added - The engine's world

The objects an engine runs live in a world, an entity-component store whose public header is
`engine/nmo_world.h` (advanced C tier). A world can also be made on its own.

- **Worlds.** `nmo_world_create()` makes one in an allocator, so a region's allocator
  checkpoints it with the region, and `nmo_world_destroy()` frees it; `nmo_engine_world()`
  is the engine's. A class's state struct is a layer component whose ID is the class ID:
  `nmo_world_get(world, id, NMO_CID_3DENTITY)` is an object's state seen as a CK3dEntity.
  `nmo_world_register_component()` adds column components (every object of some classes,
  `NMO_COMPONENT_COLUMN`) and sparse ones (`NMO_COMPONENT_SPARSE`), with add and remove
  hooks.
- **Objects.** `nmo_world_reserve()`, `nmo_world_add()`, `nmo_world_remove()` and
  `nmo_world_load()` (a range of a document's objects, references mapped and plain buffers
  borrowed from the document); `nmo_world_has()`, `_class()`, `_is_a()`, `_name()`,
  `_flags()`, `_set_name()` and `_set_flags()`.
- **Components.** `nmo_world_get()`, `nmo_world_get_mut()`, `nmo_world_buffer_mut()` (a loaded
  array to write), `nmo_world_sparse_ensure()` and `_sparse_remove()`, and `nmo_world_ref()`
  for a reference a state holds.
- **Walks.** `nmo_world_query_begin()` and `_next()` over a class (or its subclasses), an ID
  range and an order (`NMO_WORLD_ORDER_CLASS` or `_ENGINE`), with `nmo_world_iter_row()`
  and `_iter_name()`; `nmo_world_resolve()` and `nmo_world_row_get()` read several
  components of one object at once.
- **Object sources** (`document/nmo_object_source.h`): objects read by ID from a document
  (`nmo_document_object_source()`) or a world (`nmo_world_object_source()`), and
  `nmo_script_model_build_from()`, which builds a script model from either;
  `nmo_script_model_build()` is that over a document.
- **Object states outside a document** (`document/nmo_object_state_copy.h`):
  `nmo_object_state_create()` makes the state a new object of a class has, as a document's
  create does; `nmo_object_state_copy()` copies an object's state with every reference
  mapped (`NMO_OBJECT_STATE_COPY_SHARE` borrows its plain buffers);
  `nmo_object_state_arena_create()` makes the arena both allocate from and
  `nmo_object_state_release()` frees what a state holds.
- **`NMO_LOAD_DISCARD_CHUNKS`** frees each object's source chunk once the load has decoded
  its state, as CKFile does after a load, and skips the fidelity capture. The document keeps
  its states and its managers' data; `nmo_document_has_source_chunks()` reports the discard,
  a clone inherits it, and saving or comparing chunks (`NMO_COMPARE_CHUNKS`) refuses such a
  document with `NMO_ERR_INVALID_STATE`. Full profile only, without
  `NMO_LOAD_PRESERVE_SHADOW`.

### Changed - The engine keeps its run-time state in its world

- **What a run changes is in the world**, not in a document: matrices, states, names,
  flags, and the objects blocks create, copy (Object Copy, `nmo_engine_copy_objects()`) or
  make for a model. Copies no longer clone their originals' document or parse its scripts
  again; a batch's script model is built from the world. A discard takes an object out of
  the world only, and `nmo_engine_loaded_object()` lists what a file loaded, discarded
  objects included.
- **The engine borrows the host's document** instead of running on a clone of it. As
  before, `nmo_engine_create()`'s document must outlive the engine and its checkpoints and
  must not change while it runs; **`nmo_engine_create_worker()`'s source is now borrowed for
  the engine's life too** (it was read only during construction). Workers may share it;
  serialize their construction. A host that goes on changing its document gives the engine
  a copy.
- **`NMO_ENGINE_GUARD_DOCUMENTS`** (CMake option, off by default; on in CI) fingerprints
  every document an engine reads and aborts in `nmo_engine_destroy()` when one changed.
- **Removed:** `document/nmo_document_live.h` (`nmo_document_live_begin()`, `_end()`,
  `_repository()`, `_arena()`, `_create_object()`, `_copy_objects()`,
  `_discard_object()`), added earlier in this cycle for the engine's writes.
- **World convergence and long-running reclamation:** runtime visibility, portals,
  synchros, material texgens, mesh handles, groups, data arrays, texture slots,
  wave/MIDI sounds, grids/layers, keyed animations, characters, 3D entities, BeObject
  script bindings, and attributes now use `nmo_world_t` as their single source of truth,
  while derived caches (`meshes.views`, decoded RGBA textures, `sprite_texts`, and
  transient scratch buffers) live under `host_allocator` with zero raw C heap calls in
  `src/engine/`. Dead runtime world rows, index pages, detached CoW buffers, and
  `engine->indexes` slices recycle in place, and effective object/parameter names
  (`nmo_world_set_name()` and runtime parameter renames) resolve through an amortized O(1)
  hash index.
- **`engine/nmo_world.h` ABI and allocator updates:** `nmo_world_register_component()` marks
  registered component IDs with `NMO_WORLD_REGISTERED_COMPONENT_BIT` (`0x80000000u`);
  `nmo_world_row_t` replaces the fixed byte `column_of` lookup with `uint16_t`
  `layer_column_of` and `registered_column_of` arrays bounded by `layer_limit` and
  `registered_limit` (using `NMO_WORLD_NO_COLUMN` / `0xFFFFu` as the absent sentinel) so
  world classes and components grow dynamically; and `nmo_world_desc_t.scratch_allocator`
  lets hosts supply the allocator used for transient world query buffers.
- **Atomic multi-provider checkpoints (`engine/nmo_engine_checkpoint_provider.h`):**
  replaces the single fallible `restore()` callback with explicit two-phase
  `prepare()` / `abort()` / `commit()` callbacks (`commit()` is infallible), and
  separates absent external providers (supported) from active external providers lacking
  checkpoint support (`NMO_ERR_NOT_SUPPORTED` unless `NMO_ENGINE_CHECKPOINT_HOST_MANAGED`)
  and checkpoint-capable providers (included).
- **Engine header split and pack SDK isolation (`include/engine/`, `include/engine/sdk/`):**
  `nmo_engine.h` moves checkpoint (`nmo_engine_checkpoint.h`), host
  (`nmo_engine_host.h`), and diagnostics (`nmo_engine_diagnostics.h`) declarations into
  dedicated headers (still re-included by `nmo_engine.h`); block-pack and manager SDK
  headers (`engine/sdk/nmo_engine_block.h`, `engine/sdk/nmo_engine_manager_sdk.h`, and the
  typed domain/callback headers) live under `include/engine/sdk/`
  (`NMO_PUBLIC_HEADER_KIND_EXCLUDED`); and all Terratools (`TT_*`) managers and scene
  helpers live in `nmo_bb_terratools` (`"TT Gravity Render"` renamed to `"Scene Effects"`),
  so `nmo_engine` links standalone without Virtools or Terratools packs.
- **`nmo_engine_read_sound_file()` allocator and `core` utilities:**
  `nmo_engine_read_sound_file()` returns buffers allocated through
  `nmo_engine_get_allocator(engine)` (free with `nmo_free(nmo_engine_get_allocator(engine), ...)`
  rather than C `free()`), and `core` adds SHA-256 helpers in `core/nmo_hash.h`
  (`nmo_sha256_ctx_t`, `nmo_sha256_init()` / `_update()` / `_final()`, `nmo_sha256()`),
  `nmo_allocator_heap_counting()`, `nmo_hash_fnv1a64_update()` / `_u64()`, and
  `nmo_alloc_printf()` / `_vprintf()`.
- **Memory (Level 12 pool baseline, macOS arm64 Release):** after full `nmo_world_t`
  convergence, root image is `76.6 MB` (`76,550,336 B`, down from `158.7 MB` before world
  migration) and 320-state peak RSS across 96,000 frames is `179.3 MB` (`179,322,880 B`,
  down from `343.5 MB`); when `NMO_LOAD_DISCARD_CHUNKS` landed earlier in this cycle prior
  to the subsequent world-column and index expansions, the same harness measured `72.0 MB`
  root / `172.7 MB` RSS vs `91.4 MB` / `208.7 MB`.
- **The engine's files keep no chunks.** The files an engine loads at run time and those a
  module cache shares are loaded with `NMO_LOAD_DISCARD_CHUNKS` and made with 16 KiB
  arena blocks (an engine without a region used the 1 MiB document default). The files a
  Level 12 run loads hold 48.3 MB instead of 97.8 MB (56.9 MB resident instead of
  73.4 MB) and a single-process run into Level 1 peaks at 301.6 MB instead of 324.0 MB.
  `nmo_engine_file_options_t` (`arena_block_size`, `keep_chunks`) sets both, through
  `nmo_engine_options_t.files` for an engine's loads and **a new second parameter of
  `nmo_engine_module_cache_create()`** for a cache's (NULL: the defaults). `nmo behavior
  run --keep-chunks` keeps them.
- **CKSprite3D's state has CK's runtime form:** `nmo_sprite3d_state_t`'s `box_min` and
  `box_max` (the sprite's local box in x and y, which keeps a negative size's sign) replace
  `half_width` and `half_height`, in JSON and Lua too. Loading builds the box as
  `RCKSprite3D::Load` does and saving writes half its extent; the half size a file held is
  written back while the box is unchanged, so unchanged files keep their bytes.
  `nmo_sprite3d_state_set_size()`, `nmo_sprite3d_state_set_offset()` and
  `nmo_sprite3d_state_size()` are CK's SetSize, SetOffset and GetSize on the state.
- **CKMaterial's state has CK's runtime form:** `nmo_material_state_t`'s `diffuse`,
  `ambient`, `specular` and `emissive` (float `nmo_color_t`s) and `power` replace
  `diffuse_color`, `ambient_color`, `specular_color`, `emissive_color` (ARGB words) and
  `specular_power`, and the render settings packed in `packed_modes` and `packed_flags` are
  fields of their own (`texture_blend`, `min_filter`, `mag_filter`, `source_blend`,
  `dest_blend`, `shade_mode`, `fill_mode`, `address_mode`, `two_sided`, `z_write`,
  `alpha_blend`, `alpha_test`, `z_func`, `alpha_func`, `alpha_ref`, and `other_flags` for the
  remaining bits), in JSON, Lua and field sets (`nmo material set` included) too. A file's
  color bytes load as byte/255 and save truncated, as `RCKMaterial` does, so every byte comes
  back and unchanged files keep their bytes. `nmo_material_color_argb()`,
  `nmo_material_packed_modes()`, `nmo_material_packed_flags()`,
  `nmo_material_set_packed_modes()` and `nmo_material_set_packed_flags()` give and take the
  file's words. A material's run-time changes are the world's (the engine kept a copy of its
  own).
- **`nmo_texture_state_settings_changed()`** marks the sections a save writes once a texture
  state's transparency, transparent color, current slot or mipmap level changed, as
  `RCKTexture::Save` writes them (the packed block, or an old layout's own sections). A
  texture's and a sprite's current slot, transparency and mipmap level at run time are the
  world's.
- **A wave sound's state holds CKWaveSound's defaults where a file gives no settings:** without
  a DATA2 section, for a truncated one, and for the 3D block a version 2 background sound
  leaves out, `nmo_wavesound_state_t` (and JSON and Lua) show the constructor's values (gain and
  pitch 1, priority 0.5, 360° cones, distances 1 to 100, facing +Z) where it showed zeros. The
  section stays absent, so files keep their bytes. A wave sound's run-time settings, file name
  and duration are the world's.

### Added - Games from a manifest

- A project manifest makes a CKLevel whose own scene is its first scene: the scene's
  objects, background, ambient light, fog and starting camera, as a player launches it.
  Before, a generated file ran with a default camera and no level scene.
- Its scripts start: each has a `Start` input, linked to its template's first block, and
  joins its owner's scenes. `nmo patch apply --project` finds the block catalogs as every
  other command does (`./data`, next to the executable), not only through `$NMO_DATA_DIR`;
  `nmo_project_executor_execute_to_file_in()` takes the caller's context.
- `e:graph(object)` gives a new script its `Start` (`script.start`); a script bound to an
  object joins the scenes it is in, the level's own scene too
  (`nmo_scene_edit_add_to_scenes_of()`, as `CKBeObject::AddScript` does).
  `nmo_scene_edit_set_level_scene()` and `nmo_level_scene_set()` set a level's own scene,
  `nmo_level_scene_join()` adds an object to it.
- `m:object(name, class)` finds any object of the file by name.
- `e:bb()` of a targetable block given no target acts on its script's owner, as `e:copy()`
  already made such blocks: the Target input `add_node` makes is dropped.
- Values go in as they print. A Keyboard Key reads its name ("Up", "Space"; "1" is the key
  1, as CK reads it) as well as its scan code, in every setter. Lua writes a list as
  `(x, y, z)`, so a color is 0 to 1 as it prints and as manifests give it (CK's bare
  "255,0,0,255" stays bytes), and a box is two vectors.
- A message or attribute input that a later step of the plan gives a value has no default
  to look up: a Send Message or Wait Message can be added to a file without "OnClick", and
  no unused message is made. One no step gives a message is still rejected, and the error
  says how to give one.
- Manifests: a camera takes `fov_deg` (degrees) or `fov` (radians), between 0 and 180
  degrees; a light's `range` is optional (CKLight's 5000).
- The cube primitive has four corners a side: each side its own normal and the whole
  texture, so it shades flat and takes a texture (its eight shared corners had neither).
- `"mesh": {"of": "<object>"}` gives an object another's mesh, materials with it, as Virtools
  objects share one (`nmo_project_plan_set_object_mesh_of()`); an object keeps a mesh of its
  own otherwise, since a mesh modifier or an edit of a shared mesh changes every object on it.

### Fixed - Text Display colors

- Text Display draws the color it is given. Interface.dll passed GDI an ARGB color it reads
  as ABGR, so the original shows red and blue swapped (Ballance's red debug texts in blue).

### Added - Editing scripts by name

- `Model:edit()` edits a file's scripts through its script model: new building blocks,
  parameters and operations are provisional steps whose ports go where model items do, and
  `splice`, `insert_after`, `bypass` and `guard` change the flow. `m.catalog` finds building
  blocks, operations and parameter types by name. `nmo script run` gives a script its file
  with `require("nmo._executor").edit()`, passes it the arguments after `--`, and writes its
  steps as a patch with `--emit-patch`. See `docs/lua-script-editing.md`.
- Patches carry anchors, the path of names of each object id they name; `nmo patch apply` and
  `nmo patch diff` check them and stop on a file the patch was not made for. `patch diff`
  prints each step by name.
- Bundled analyses `diff` (two files, matched by names), `unresolved`, `lint`, and `gate`
  (the game's files against the modded game's: lost sends, deaf waits, unwritten arrays and
  missing scripts that only the mod brings; it fails on any).
- `e:op()` takes literal inputs (`{ value = 200 }`), held by a new local of the graph;
  `e:set()` takes `options` (`manager_entry`).
- `e:copy()` copies graphs, as deep as they go: IOs, parameters and values, operations, links
  and every node inside; blocks keep their variable IOs and parameters, targets and settings
  as saved, and it returns a second table from every object copied to its copy. New edit API
  behind it: `e:graph()`, `e:io()`, `e:param(..., kind)`, `e:copy_value()`, `e:op(..., result)`,
  `e:bb(..., options)`; the `add_graph` and `copy_parameter_value` plan steps
  (`nmo_edit_plan_add_graph()`, `nmo_edit_plan_add_copy_parameter_value()`,
  `nmo_script_edit_add_graph()`, `nmo_script_edit_copy_parameter_value()`); `add_node`,
  `add_io`, `add_behavior_link`, `add_operation`, `remove_io` and `remove_parameter` take an
  earlier step's handle for their graph, IO or parameter (`_in`/`_ex` builders); `add_node`
  options `no_defaults` and `plain_settings`; the `setting` parameter kind; an operation's
  `result_type_guid`, `in1_type_guid` and `in2_type_guid`. `nmo_type_guids_compatible()`.
- `e:replace(originals, made)` puts copies in place of their originals (links, outside readers
  and writers, their place in the graph's order); the `list_parameter` and `move_node` steps
  and the `this` parameter kind, so copies share a block's input with the graph's interface and
  copy a graph's "This" as saved. `e:rewire()`; `rewire_behavior_link` takes step references
  (`nmo_edit_plan_add_rewire_behavior_link_ex()`), so a link moved to a copy keeps its place. A
  saved editor layout drops entries naming objects since removed.
  `nmo_chunk_remap_object_ids_or()`, `nmo_interface_data_map_ids()`.
- Values naming a graph, an IO or a parameter follow copies: `e:copy()` points a copy's values
  at what was copied with it, and `e:replace()` points parameters outside the graphs replaced
  at the copies. `e:set()` takes a new node, IO or parameter, through the
  `set_parameter_object` step (`nmo_edit_plan_add_set_parameter_object()`,
  `nmo_script_edit_set_parameter_object()`, `plan.set_parameter_object()`).
- `e:copy()` and `e:replace()` take scripts: a copy is a script of the original's owner (or of
  an object given) with its flags, priority and activation, and a replacement takes the
  original's place among its owner's scripts. `add_graph` with an object as the parent makes a
  script of it, `remove_node` with a script's owner as the parent removes it, and `move_node`
  moves a script among its owner's scripts; `add_graph` and `remove_node` without a parent make
  and remove a script of no object, as a behavior file holds one; `copy_attributes` also
  copies a behavior's activation and an IO's active state, and puts a script in each scene its
  original is in, as it is there, the level's own scene too, so a composition (`.cmo`) starts
  the copy as it starts the original (`nmo_scene_edit_copy_membership()`,
  `nmo_level_scene_add_like()`). `nmo_object_edit_unbind_script()`,
  `nmo_object_edit_move_script()`, `nmo_object_edit_find_script_owner()`.
- `e:copy()` copies blocks, graphs and scripts from another file (`exec.open(path)` in `nmo
  script run`) into the file edited, `graph` given. Values, attributes and editor layouts are
  carried in the steps, so the patch replays on the target alone: the new steps
  `set_parameter_subchunk`, `set_attributes` and `set_interface`
  (`nmo_edit_plan_add_set_parameter_subchunk()`, `nmo_edit_plan_add_set_attributes()`,
  `nmo_edit_plan_add_set_interface()`, `nmo_script_edit_set_parameter_subchunk()`,
  `nmo_script_edit_set_attributes()`, `nmo_script_edit_get_attributes()`,
  `nmo_script_edit_export_layouts()`, `nmo_script_edit_set_interface()`); objects and
  messages are this file's of the same name, and what the copy reads or writes outside is
  this file's parameter at the same path of names. What the file lacks is left out with a
  warning (`e:warn()`, `e.warnings`). An item of another file's model given where one of the
  file edited is meant is refused. `copy_attributes` and `set_attributes` share one setter,
  and `copy_interface` and `set_interface` one layout writer. `set_parameter_value` with
  `manager{guid} = n` gives a parameter holding bytes that manager entry. Models built on an
  open file have `m.file` and `m.file_key`, their items `model`; `nmo.script` reads a file
  with `paths()`, `objects_named()`, `stored()`, `attributes()`, `layouts()` and
  `attribute_types()` (`nmo_lua_push_script_model_file()`). The paths of names patch anchors
  use are `nmo_script_model_path()`, shared with these copies.
- Copies keep what a field-by-field comparison of every Ballance graph found: block flags,
  priority, compatible class and version and disabled inputs (the `copy_attributes` step), the
  values outputs last gave, operations in their saved order, and each behavior's editor layout
  (the `copy_interface` step; an edit's layout names runtime ids and is saved naming file
  indices). The script model gives nodes' `priority`, `class_id`, `version` and inputs'
  `disabled`; the catalog gives a prototype's `flags`, `class_id`, `targetable`,
  `target_type`.
  `Node:name_path()` and `Model:annotate()`.
- `nmo behavior run --lua <check.lua>` runs a script's `on_frame(run)` and `on_end(run)` with
  the run, failing it (exit code 3) on an error; `--observe-array` reports data array cells;
  `--record-uses` writes the messages and arrays blocks used, by path.
- `nmo.plan` takes step references (`{ operation = N, handle = ... }`) wherever it takes an id,
  and ports by position (`"input_param#2"`, `"local_param#1"`) as well as by name.
- Several passes in one `nmo script run`: `e:commit()` runs the steps so far and gives the
  model of the file they made; the report and the emitted patch hold every pass.
- `e:copy()` copies building blocks with their types, values, settings and links;
  `e:retype()` (a `set_parameter_type` step, `nmo_edit_plan_add_set_parameter_type()`),
  `e:disconnect()` (by step reference, `nmo_edit_plan_add_disconnect_parameter_ex()`),
  `e:set_bytes()`, `step:var()`, and the catalog's `block_locals`. The model's parameters
  carry their raw `bytes`.
- `nmo_edit_report_merge()`. A rejected plan's report keeps the reasons, and `nmo script run`
  prints them, with the failing step or check.
- `--record-uses` also records the scripts Activate, Deactivate and Execute Script blocks named.
- `nmo_engine_behavior_path()`, `nmo_engine_behavior_target()`,
  `nmo_engine_behavior_input_parameter()`, `nmo_lua_push_edit_plan_borrowed()`. The behavior
  engine's API is in `docs/api.md`.
- `nmo_zlib_uncompress()` in `format/nmo_zlib.h` decompresses a zlib stream.

### Changed

- The checkpoint region (`NMO_ENABLE_CHECKPOINTS`) is part of the engine library: its header is
  `region/nmo_memory_region.h`, formerly `core/nmo_memory_region.h`, which `nmo_engine.h`
  includes and `nmo.h` no longer does; link `nmo::engine`. The region's API changed as well, so
  rebuild code that uses it.
- `NMO_HAS_CHECKPOINTS`, `NMO_COW_ENABLED` and `NMO_ENGINE_GUARD_DOCUMENTS` reach consumers
  through `nmo::engine`, no longer through `nmo::nmo`; with pkg-config, `NMO_HAS_CHECKPOINTS`
  comes from `nmo-engine.pc`, no longer from `libnmo.pc`.
- The CK2 bridge's header is `engine/nmo_ck2_bridge.h`, formerly `extension/nmo_ck2_bridge.h`.
- `nmo._executor`'s step functions are `nmo.plan`'s on the run's plan.
- A parameter connection may read a parameter of any graph holding the input, or a local of any
  behavior, as Virtools allows; before, only the input's own graph and its parent's.
- A write with `resize` may fill an empty parameter buffer (a block setting not written yet).
- Patch anchors number parameters whose names repeat.
- A block an edit adds keeps its inputs' values in locals of the graph holding it, named as the
  inputs, as Virtools Dev does; removing the block or reconnecting an input removes such a
  local when nothing else uses it.
- The TT particle systems seed their random numbers from the run's seed and the emitter's
  place in the game, so objects added to a file no longer change a run's particles.
- Virtools' names of the parameter types ("Integer", "Float") name them in the type registry.
- `nmo script run` prints with `print()` to stderr, and names the script in errors.
- The `arrays` analysis lists uses in an order that does not change when objects are added.
- A parameter connection accepts types derived from one another either way (a Percentage input
  reading a Float), as CK checks them; an input may read an output of a block in any graph
  holding it, and an operation an input of any graph holding it or any local. An output may
  write a local or an output (`connect_parameter` from an output).
- A new Message or Attribute parameter starts as a manager entry (zero), as CK starts one; a
  retype may change a parameter between a value and an object type.
- Patches keep the bytes of names that are not UTF-8 (Virtools saves names in the system code
  page) and stay strict JSON: such a name, value or anchor path is an object,
  `{"text": ..., "raw_hex": ..., "raw_len": ...}` (its bytes read as Latin-1, and the bytes),
  the form `nmo` JSON exports already use for such text; a patch reader takes it, and older
  patches holding the raw bytes, back as the bytes. Before, writing a patch naming one failed
  with "Out of memory". `nmo_json_make_text_lossless()`, `nmo_json_read_lossless()`.

### Fixed

- The parameter operations CKFloatGetRangeLight and CK3dEntityGetTargetTargetLight return a
  light's range and target as they are now, as CK's do; they returned what the file saved,
  missing what blocks had set since. A light's state is the world's alone (the engine kept a
  copy of its own), so a destroyed light has no settings (`nmo_engine_light_get()` is false).
- A 3D sprite whose material was destroyed has no material, as CK clears the reference;
  CKMaterialGetMaterialSprite3D and `nmo_engine_sprite3d_get()` returned the destroyed
  material's ID. A sprite's state is the world's alone (the engine kept a copy of its own).
- A strict delete checks the objects that stay before it destroys anything; a check that fails
  after the destroy only warns. Before, an edit transaction rolled back after a failed delete
  wrote into the freed objects.
- A connection rejected for its types said only "Validation failed"; it names both types.
- Removing a node removes the graphs inside it; before, a graph inside a removed graph stayed,
  naming objects that were gone, and the file did not save.
- The semantic check accepted an operation's `in1`, `in2` and `out` handles only as the
  operation, and matched an input left empty against no type rather than None.
- Undoing a retype, then a value write, of the same parameter freed its buffer twice: the retype
  restored the whole parameter over the write's own undo. It restores only the fields it
  changed.
- A remove of a parameter that is a block's target clears the target.
- Copying a graph with an editor layout from a file libnmo had saved failed ("point count out
  of range"): such a file keeps layouts naming file indices, without the table of where its ids
  are, and the copy kept the indices. The copy is made from the parsed layout.
- Parameter and field values were cut to fixed buffers wherever they were shown or read: the
  script model's `text` and `data` at 1,023 bytes, `nmo script view` settings at 255,
  `nmo behavior flow` values at 511, the object summary at 511, Lua's `type` value, field and
  escape functions at 511 to 1,023. They are whole: `nmo_text_dup()` gives the whole text a
  buffer-filling formatter writes, and `nmo_behavior_param_value_dup()`,
  `nmo_script_model_param_value_dup()`, `nmo_script_model_param_datum_dup()`,
  `nmo_type_value_dup()`, `nmo_type_field_dup()` and `nmo_type_get_field_dup()` are the
  formatters' whole-text forms, which every caller uses.
- A flags value whose names were cut to a buffer could write one byte past it: the separator
  took the terminator's place. `nmo object show` crashed on some objects once values were
  formatted whole.
- A copied layout naming an object of another subtree copied in the same `e:copy()` named the
  original unless that subtree's layout was copied first, and lost the entry once the original
  was removed (five of Extrapoint's six "Shared" entries when Gameplay.nmo's scripts were
  replaced). A `copy_interface` step pairs the copies of all the plan's `copy_interface` steps
  (`nmo_script_edit_copy_interface_ex()`).
- A connection to an operation's slot saved without its owner failed ("Item not found"); the
  slot's owner is the operation that lists it.
- A saved editor layout naming an object since removed (a "Shared" entry of another script's,
  say) failed the save when the layout was a file's own, not an edit's; such an entry is
  dropped.
- Rolling back an edit could free memory twice or restore freed memory where an undo saved a
  whole struct holding an array another step grew with its own undo: an output's destinations
  (its value's buffer), a scene's environment or camera (its list of objects), an object's
  state before a script was bound to it (its scripts), and an imported object whose later
  field failed (each array the import replaced). Destinations and scene settings undo only the
  fields they change; storage an edit outgrows or an import replaces stays alive until the edit
  ends.

## [0.3.0] - 2026-11-13

0.3.0 holds about 2,220 commits made since 0.2.0 (July 16 to November 13, 2026). Files of
versions 2 to 7 load as CK2 loads them, though every Virtools sample at hand is of version 8:
the older versions, and version 9, are checked against CK2's code and against files the tests
build, not against files Virtools wrote. A default save writes back the original chunk of every
unchanged object byte for byte, and keeps in an edited object what its schema does not model.
The built-in classes are read as the engine reads them, and each is described by a state layout.
The edit stack, the Lua runtime and the project layer are libraries of their own, and every
layer depends only on the layers below it. New in this release is a behavior engine that runs a
file's behavior graphs frame by frame as CK2 does. It comes with C ports of all 670 building
blocks of the stock Virtools DLLs, physics_RT and the TT DLLs, and runs Ballance from its intro
into its levels. Also new: a renderer for the engine's frames, with software, OpenGL and
SDL_GPU backends; an SDL3 viewer; physics through libivp; a script model of a file's behaviors
with Lua analyses; glTF export; a Python binding over the shared library; a platform layer under
the library; load limits; and libFuzzer harnesses. A load also keeps far less memory than before:
Menu.nmo now keeps about 15 MB, where it kept 1.3 GB. "Upgrading from 0.2.0" lists what breaks
source compatibility.

Changes since 0.2.0 (`5005aac3`, 2026-07-16). The sections marked "July to September" summarize
about 1,000 commits by theme, and the sections marked "October to November" summarize the
about 900 commits of October 2 to November 13 the same way. The other sections give the work of
September 30 to October 2 in detail.

### Upgrading from 0.2.0
What breaks source compatibility, in short; the sections below give the details.
- The edit stack, the Lua runtime and the project layer are the separate libraries `nmo::edit`,
  `nmo::lua` and `nmo::project`, and seven `behavior/` headers moved to `edit/` (see "Edit, Lua and
  project layers are separate libraries").
- 20 public headers are gone, seven of them moved to `edit/`, and 163 `NMO_API` functions were
  removed (see "Unused APIs"). The chunk parser and writer objects give way to the `nmo_chunk_*`
  functions of `format/nmo_chunk_api.h`, and the `nmo_io_file_*` and `nmo_io_memory_*` functions to
  `nmo_file_io_open()`, `nmo_memory_io_open_read()` and `nmo_memory_io_open_write()`.
- Headers moved to the layer of their code; the old paths stay as forwarders:
  `runtime/nmo_context.h` is now `object/nmo_context.h`, `document/nmo_document.h` is
  `runtime/nmo_document.h`, `behavior/nmo_behavior_registry.h` is `extension/nmo_behavior_registry.h`
  and `document/nmo_document_perf_stats.h` is `format/nmo_perf_stats.h`. The file state types moved
  from `document/nmo_document_load.h` to `format/nmo_file_state.h`, and the workspace edit flags
  to `object/nmo_edit_flags.h`; both are included where they were before.
- `nmo_chunk_file_context_t.repository` is replaced by `ref_tokens`; set it with
  `nmo_object_repository_ref_tokens(repository)`.
- Three signatures changed: `nmo_behavior_normalize_references()` takes the type registry,
  `nmo_interface_graph_io_set_array()` takes the tag array of the ports, and
  `nmo_object_format_path()` returns the full length of the path, as snprintf does.
- State structs of the built-in classes changed, so code that reads them needs a rebuild and a look
  at the members it uses. Renamed or reinterpreted: the skin vertex buffers (`bone_weights` first),
  `nmo_curvepoint_state_t.tangent_mode` (was `use_tcb`, with the opposite meaning), the patch channel
  dwords (`source_blend`, `dest_blend`, `flags`), the legacy texture format fields, the camera's
  `aspect_width` and `aspect_height`, the morph sections of an object animation, and `nmo_chunk_t`,
  which has no `raw_data` any more.
- Changed values: `NMO_CKTEXTURE_USEGLOBAL` and `NMO_CKTEXTURE_INCLUDEORIGINALFILE` are 3 and 4, the
  `data_size` of a CONTROLLERS controller leaves out its key count, `nmo_objanim_controller_key_size()`
  returns 0 for bezier controllers, raw bitmap planes are in blue, green, red, alpha order,
  `nmo_image_reconstruct_pixels()` returns rows top-down, and the hash values of most classes differ.
- Changed behavior: a default save keeps the original chunk of every object that did not change, a
  checksum mismatch on load is a warning (`NMO_LOAD_VERIFY_CRC` makes it an error), files of
  versions 2 to 6 load and are saved as version 8, and an object table entry of class 0 creates no
  object.
- The ID sanitizer is gone: `nmo_id_sanitizer_create()`, `nmo_id_sanitizer_destroy()`,
  `nmo_id_sanitizer_reset()`, `nmo_id_sanitizer_register()`, `nmo_id_sanitizer_reseed()`,
  `nmo_id_register_external()`, `nmo_id_file_to_runtime()`, `nmo_id_runtime_to_file()`,
  `nmo_id_original_external()`, `nmo_session_get_id_sanitizer()` and the type `nmo_id_sanitizer_t`
  (`session/nmo_session_pipeline.h`). Nothing read its tables. `nmo_id_sanitize()` stays.
- Changed signatures:
  - `nmo_object_system_create_objects_from_header1()` and
    `nmo_object_system_prepare_loaded_objects()` no longer take an `id_sanitizer` parameter.
  - The last parameter of `nmo_object_system_fidelity_commit()` is now `out_ids_unknown`, which
    counts carried pieces that may refer to objects whose file index changed. It was
    `out_skipped`. `nmo_chunk_residue_stats_t` lost `skipped`.
  - `nmo_arena_array_set_lifecycle()` returns `nmo_status_t` instead of `void`.
- Struct members of another type:
  - The `data`, `ids`, `chunks`, `chunk_refs` and `managers` members of `nmo_chunk_t` are
    `nmo_chunk_array_t` (`data`, `count`, `capacity`, with memory from the chunk's arena). Grow
    them with `nmo_chunk_array_reserve()`, `_ensure_space()`, `_resize()` and `_append()`, not
    with the `nmo_arena_array_*` functions.
  - The `lifecycle` member of `nmo_array_t` and of `nmo_arena_array_t` is now a pointer (NULL
    for no hooks), and `NMO_ARENA_ARRAY_INIT` sets it to NULL.
- `nmo_array_set_lifecycle()` keeps the pointer it is given instead of a copy. The hooks must
  outlive the array and every array copied from it; a `static const` table, as the library uses,
  does.
- Struct layouts that changed (rebuild against the new headers):
  - `nmo_object_t`: `save_flags` moved after `flags`.
  - `nmo_type_descriptor_t`: new `object_class_id` after `class_id`.
  - `nmo_type_registry_t`: new `class_id_inherited_fast`.
  - `nmo_type_view_t`: new `object_class_id`.
  - `nmo_load_options_t`: new `max_unpacked_size` and `max_object_count` before
    `collect_perf_stats`.
  - `nmo_data_section_t`: the same two limits, at the end.
  - `nmo_deserialize_context_t`: new `arena_object`.
  - `nmo_serialize_context_t`: new `type_registry`.
  - `nmo_behavior_proto_t`: new `local_order`, `local_order_count` and `plugin_guid`.
  - `nmo_edit_op_t`: new `add_parameter.owner_ref` and `connect_parameter.source_parameter_ref`.
  - `nmo_project_report_t`: new `group_diff`, between `script_diff` and `manager_diff`.
  - `nmo_asset_material_render_flags_t` and `nmo_project_material_render_flags_t`: the alpha
    reference, two-sided and z write fields.
  - `nmo_project_asset_desc_t` and `nmo_project_material_spec_t`: the external texture, texture
    format and shared material fields.
- The shared library's SOVERSION is 3 (`libnmo.so.3`, `libnmo.3.dylib`), and a Windows DLL
  exports every function that is not static.
- `NMO_EXTENSION_ABI_VERSION` is 5, because the serialize context gained `type_registry`. The
  host requires an exact match, so rebuild extensions that were built against version 4.
- The `class_id` of an extension's `nmo_extension_type_desc_t` now sets the registered type's
  `object_class_id` (the class its values refer to), and no longer its `class_id`. A plugin type
  is therefore never a class's schema type, and `nmo_type_registry_guid_to_class_id()` gives 0
  for it.
- Changed behavior:
  - Loads have limits by default. `nmo_load_options_default()` sets `max_unpacked_size` to
    512 MiB and `max_object_count` to 1,048,576 (`NMO_LOAD_DEFAULT_MAX_UNPACKED_SIZE`,
    `NMO_LOAD_DEFAULT_MAX_OBJECT_COUNT`). A file past either limit fails with the new
    `NMO_ERR_LIMIT_EXCEEDED`. A value of 0 sets no limit.
  - `NMO_LOAD_PROFILE_HEADER_ONLY` no longer reads Header1, so it is no longer the same as
    `NMO_LOAD_PROFILE_METADATA` and gives no plugin dependencies.
  - `nmo_chunk_compress()` and `nmo_chunk_compress_if_beneficial()` fail with
    `NMO_ERR_INVALID_ARGUMENT` for a compression level other than -1 (zlib's default) or 0 to 9.
    Before, they clamped it.
  - On Windows the library opens, maps and saves files by UTF-8 path wherever it opens a file
    itself, and `nmo.exe` runs with the UTF-8 code page. A path in the ANSI code page with
    characters outside ASCII no longer opens.
  - Arenas take their first block on the first allocation, and blocks grow to at most 1 MB by
    default (`nmo_arena_config_t.max_block_size`, 16 MB before). An allocation of 4 KB or more
    that does not fit gets a block of its own, so `nmo_arena_total_allocated()` gives other
    numbers.
  - `nmo_object_get_storage_arena()` creates the arena on its first call, and returns NULL when
    it cannot.
  - `nmo_object_add_child()` moves a child out of its previous parent, does nothing for a child
    the parent already holds, and refuses a cycle.
  - `nmo_image_reconstruct_pixels()` fails for a channel shorter than width × height. Before,
    it treated the channel as absent.
  - For any load that is not strict, `nmo_document_get_runtime_load_stats()` counts references
    when it is called, in the objects as they are then.
  - A save no longer keeps the loaded plugin dependency list unchanged. It drops the plugin of
    each known building block the file no longer saves, and adds the plugins of new blocks and
    of managers that save data.
  - CLI: the global options `--no-pager`, `--locale`, `--encoding` and `-F`/`--filter` are
    rejected now; before, they were parsed and ignored. `nmo convert version -o` writes the
    file as version 8 and refuses a newer file; before, it copied the file.
- None found:
  - Removed or moved public headers: none found. The 65 headers changed under `include/` were
    all added or modified.
  - Renamed public functions or types: none found.
  - Removed Lua functions, CLI commands or CMake targets: none found.

### Added - Build, install and release packages (July to September)
- Lua 5.5.1 is downloaded and SHA-256 verified at configure time (FetchContent), and isocline, the REPL
  line editor, comes from `deps/isocline/` or a pinned archive. miniz is compiled into libnmo; the
  bundled miniz is 3.1.2, yyjson 0.13.0 and stb 2c980bb5.
- `cmake --install` installs a CMake package (`find_package(libnmo CONFIG)`, `nmo::nmo`), pkg-config
  files, the Lua headers and the licenses of libnmo and its bundled dependencies.
  `tools/scripts/package_release.py` builds a release package.
- CI builds and tests on Linux, macOS (universal), Windows MSVC and Windows MinGW and under ASan and
  UBSan, packages every platform, and publishes the packages as a GitHub release for a `vX.Y.Z` tag.
  Everything builds with `-Wall -Wextra -Wpedantic -Wshadow -Werror`, and with `/W4 /WX` under MSVC.
- A test that needs a Virtools sample that is not there reports itself skipped (exit code 77;
  `TEST_SKIP`, `TEST_REQUIRE_FILE`, `TEST_REQUIRE_FIXTURE`). CTest also runs source audits (no byte
  order marks or mojibake, no upward include outside `tests/layering_allowlist.txt`) and checks that
  the generated CLI completions, object enums and Lua pushers match their generators.
- `docs/api-tiers.md` states what each API tier promises; the CLI and API reference moved from the
  README to `docs/cli-reference.md` and `docs/api.md`.

### Added - Execution attachments and schema helpers
- `nmo_behavior_execution_set_attachment()` / `nmo_behavior_execution_get_attachment()`:
  per-execution data owned by optional components.
- `nmo_chunk_identifier_remaining_dwords()` and `nmo_hash_fnv1a32_update()`, shared by the
  built-in schemas.
- Animation controller helpers in `object/builtin/nmo_animation_schemas.h`:
  `nmo_objanim_controller_format_key_size()` (bytes per key in a given animation format),
  `nmo_objanim_controller_keys_size()` (bytes taken by N consecutive keys),
  `nmo_objanim_controller_is_bezier()` and `nmo_objanim_bezier_key_decode()` with
  `nmo_objanim_bezier_key_t` (one packed bezier key).

### Added - File checksum check
- Loading computes the header checksum the way `CKFile` does for the file version (Adler32 over both
  header parts, the packed Header1 and the packed data for version 8 and later; over the data section
  below that) and compares it with the stored one. `nmo_file_info_t` gained `crc_status`
  (`NMO_CRC_NOT_CHECKED`, `NMO_CRC_OK`, `NMO_CRC_MISMATCH`), `crc_stored` and `crc_computed`.
- A mismatch is logged as a warning and the file still opens, so a file edited by another tool can be
  repaired. CK2 refuses such a file (`CKERR_FILECRCERROR`); `NMO_LOAD_VERIFY_CRC` does the same and
  fails with `NMO_ERR_CHECKSUM_MISMATCH`.
- `nmo validate checksum <file>` (alias `crc`) prints both values, and `--strict` exits with code 3 on a
  mismatch. `nmo validate all` reports a mismatch as an error.
- 512 of the 513 corpus files carry the checksum the engine computes. `Ballance/base.cmo` stores
  0xC6C7A400 where the computation, checked independently, gives 0x196CA3FC; `validate all` on it
  reports that one error. `test_file_checksum` covers a generated file, a flipped header field, a
  flipped stored checksum and the whole corpus.

### Added - Alias and query handles of the script edit graph
- `nmo_script_edit_graph_resolve_handle()` resolves `NMO_SCRIPT_EDIT_HANDLE_ALIAS` (the node with
  that name) and `NMO_SCRIPT_EDIT_HANDLE_QUERY` (the node that matches every `key=value` term:
  `id`, `kind`, `name`, `class`, `parent`, `owner`, `slot`, `slot_kind`, `depth`; quoted values
  may hold spaces), which returned not implemented. Either resolves only when exactly one node
  matches: none is `NMO_ERR_NOT_FOUND`, more than one `NMO_ERR_INVALID_ARGUMENT`. The Lua
  `behavior.graph.resolve_handle()` and `validate_operation()` take them as `{ alias = ... }` and
  `{ query = ... }`.

### Added - Files of versions 2 to 6
- Files below version 7 load as CK2 loads them (`CKFile::ReadFileHeaders`, `ReadFileData`): no
  Header1 is read, below version 5 the data section is the rest of the file, each object takes its
  id from the data section, its class from its chunk and its name from the chunk's
  `CK_STATESAVE_NAME` section. The object entries of versions 2 and 3 carry their own class id,
  save flags and stored size, and their dwords are zlib packed when the write mode has
  `NMO_FILE_WRITE_CHUNK_COMPRESSED_OLD` and the sizes differ; their chunks take data and chunk
  version 0. `nmo_data_section_t` has a `file_write_mode` field for that.
- Such a file is saved as version 8, as `CKFile::Save` writes the current version; the old
  layouts have no Header1 for the object table.
- An object table entry of class 0 creates no object (`CKFile::FinishLoading` creates none for an
  entry without data, which below version 7 is the entry without a class); its file id resolves
  to nothing.
- The corpus has no such file; `test_legacy_file_load` builds files of each version, compressed
  and not, and checks the load and the save.

### Added - Behavior engine (October to November)
- The new library `nmo_engine` (CMake `nmo::engine`, pkg-config `libnmo-engine`, umbrella
  header `nmo_engine.h`) runs the behavior graphs of a document frame by frame, as CK2's behavior
  manager does. Scripts run in priority order, and a graph takes its active sub-behaviors from an
  iteration stack. Immediate and delayed links work as in CK2. A graph stops at the iteration
  limit (`NMO_ENGINE_DEFAULT_MAX_ITERATIONS`, 8000). An input reads its real source, and reading
  an operation's output runs the operation first. `nmo_engine_create()` copies what the engine
  needs from the workspace, and the engine never changes the document. `nmo_engine_start()`,
  `nmo_engine_step()` and `nmo_engine_set_trace()` drive and observe it. The headers are
  `engine/nmo_engine.h`, `engine/nmo_engine_block.h` and `engine/nmo_engine_render.h`.
- The engine keeps the runtime state that CK2's managers keep:
  - messages, with their parameters, delivered at the end of a frame to an object, a group or a
    class;
  - data arrays (`nmo_engine_array_*`), compared, searched and sorted as CKDataArray does;
  - groups, object attributes, and the scene activity of objects and scripts, with the activate
    and deactivate callbacks;
  - the world and local matrices and the hierarchy of 3D entities;
  - copies made with CK's copy dependencies and object names (`nmo_engine_copy_objects()`),
    and destruction deferred until the behaviors have run;
  - initial conditions, including those saved without the file's context;
  - files loaded at run time, each a module with an ID range of its own (`nmo_engine_load()`);
  - sounds, fonts, the time manager's settings (`nmo_engine_time_settings()`,
    `nmo_engine_frame_delta()`), the floor, collision, grid and LOD managers, curves, portals,
    cameras, user bounding boxes and render extents.
- A host gives the engine its input: keys, the mouse, joysticks and MIDI (`nmo_engine_set_key()`,
  `nmo_engine_set_mouse_position()`, `nmo_engine_set_joystick()`, `nmo_engine_midi_input()`). It
  also gives the 2D entity under the mouse or a picker, a file resolver, a file writer and a file
  system (`nmo_engine_set_file_system()`), registry values, environment variables, the current
  directory and the search paths. The engine hands back the sounds to play
  (`nmo_engine_voices()`), console lines, player messages and a request to quit
  (`nmo_engine_exit_requested()`).
- `nmo_engine_options_t.fail_on` (`NMO_ENGINE_FAIL_*`) stops execution at the first selected
  failure: an unknown block, a block or operation error, or an infinite loop.
  `nmo_engine_failure()` returns that event. `nmo_engine_missing_operations()` lists the
  operation signatures that were asked for and have no function.
- Building blocks run C functions registered by prototype GUID (`nmo_engine_register_block()`).
  The `nmo_engine_block_*` functions give a block its IOs, parameters, locals, messages, text
  values and memory of its own (`nmo_engine_block_state()`). A block may have only an editor
  callback (`nmo_engine_notify_behavior_edited()`). Block packs add managers with pre-process,
  post-process, render and teardown hooks, each run at a fixed stage of a frame. The engine
  registers no block itself.
- `nmo_register_math_operations()` registers the math operations of the Parameter Operations
  plugin (`NMO_OP_GUID_*` in `type/nmo_operations.h`). The engine adds Per Second, Random (from
  its seeded sequence) and the object getters. It finds an operation by its exact types first,
  then by their parent types in CK2's order. `data/virtools_operation_functions.json` lists the
  428 functions that ParameterOperations, Grids, MidiManager and the input manager register; each
  has a function, and a test checks this.

### Added - Building block packs (October to November)
- The building block ports are three libraries on top of the engine; the engine knows none of
  them. A host registers the packs it wants:
  - `nmo_bb_virtools` holds the stock DLLs and the font manager (`bb/nmo_bb_virtools.h`,
    `nmo_bb_virtools_register()`).
  - `nmo_bb_physics` holds physics_RT and the physics manager (`bb/nmo_bb_physics.h`).
  - `nmo_bb_terratools` holds the TT_* DLLs and their managers (`bb/nmo_bb_terratools.h`).

  The CMake targets are `nmo::bb_virtools`, `nmo::bb_physics` and `nmo::bb_terratools`, and the
  pkg-config file is `libnmo-bb`. A pack reaches the engine only through `src/bb/bb_sdk.h`, and
  the layering audit keeps the packs apart.
- Together the packs port all 670 building blocks that `data/virtools_building_blocks*.json`
  lists, each as its DLL runs it. The DLLs are 3D Transformations, Cameras, Characters,
  Collisions, Controllers, Grids, Interface, Lights, Logics, Materials, MeshModifiers, Narratives,
  Sounds, Visuals, World Environments, BuildingBlocksAddons1, MidiManager, MP3Reader,
  physics_RT and the TT DLLs. Every building block in Ballance's `base.cmo` and `3D Entities`
  files has a function, and the engine runs the game from its intro and menus into all 13
  levels.
- A block with several versions picks its function on load, as the original does.
  `data/virtools_building_block_layouts.json` (read by
  `nmo_virtools_load_building_block_layouts()`) gives 25 blocks their locals and settings in the
  order their DLLs declare them, and adding a block creates them in that order.
  `nmo_virtools_load_building_block_plugins()` gives each prototype the plugin its DLL declares
  it under (`nmo_behavior_proto_t.plugin_guid`). `nmo_virtools_load_data_dir()` reads both
  files.

### Added - Animation, characters and controllers in the engine (October to November)
- Object animations play as `CKObjectAnimation::SetStep` evaluates them. This covers linear,
  TCB and Bezier controllers for position, rotation and scale, scale-axis and mesh morph
  controllers, shared keyframe data and merged animations. Keyed animations keep their root
  offsets, and affine poses are split into rotation and scale.
- Characters play primary and secondary animations with root motion, transitions and warps
  (with best-frame matching), blends, LOD by channel contribution, and exclusive bone ownership.
  This is scheduled before the scripts, as in CK2. Animations transfer and retarget by body part
  name, and IK Position solves kinematic chains.
- The character blocks run as their DLLs do: Character Controller, Enhanced Character
  Controller, Unlimited Controller, Animation Synchronizer, Go To, the curve followers, and blend
  creation and control. So do the keyboard and joystick controllers, mappers and waiters, on
  original graphs as well as on copied ones.

### Added - Physics through a provider, and libivp (October to November)
- The physics pack keeps what CKIpionManager keeps for the blocks of physics_RT: Physicalize,
  the Set Physics constraints, forces, impulses, springs, buoyancy, and collision and contact
  detection. After each frame's behaviors it steps a host's simulation, which
  `nmo_engine_set_physics_provider()` sets; without one, nothing moves.
  `nmo_engine_physics_object()`, `nmo_engine_physics_constraint()`,
  `nmo_engine_physics_gravity()`, `nmo_engine_physics_collision()` and
  `nmo_engine_physics_contact()` read the pack's state and report events to it.
- `nmo_physics_ivp` (`engine/nmo_physics_ivp.h`, `nmo_physics_ivp_attach()`,
  `nmo_physics_ivp_detach()`) is a provider built on libivp, the C17 port of Ipion's IVP. It is
  built when `NMO_IVP_SOURCE_DIR` names a libivp source tree. It keeps an IVP environment as
  physics_RT does: ball and polygon shapes, materials, damping, no-collision groups,
  constraints, springs and collision listeners. The README describes libivp's
  `IVP_STABLE_INTERNAL_STATE` option.

### Added - `nmo behavior run` (October to November)
- `nmo behavior run <file>` runs the behavior graphs of a file for `--frames` frames of
  `--delta` ms each, without changing the file. It reports script activations, building block
  executions, messages and effects; with `--trace` it reports links, operations and graphs too.
  At the end it lists the blocks and operations that have no function and the scripts still
  active. Other options:
  - `--start`, `--script`, `--unknown stop|pass`, `--seed` and `--max-iterations`;
  - `--strict`, which stops at an unknown block, an execution error or the iteration limit and
    exits with code 3.
- Input and environment:
  - `--keys KEY@FRAME[-FRAME],...` holds keys down;
  - `--message` sends a message at a frame;
  - `--registry` sets registry values;
  - `--path` gives folders to find files in;
  - `--write` gives a folder that saves go to; it is read before the others, and the run's file
    system is confined to it.
- Play:
  - `--physics ivp` simulates physics (in a build with libivp);
  - `--steer` and `--steer-object` drive a ball through points with the arrow keys, as a player
    would, with heights, holds, waits for a moving object, rush and precision modes, and end
    frames;
  - `--steer-log` and `--physics-log` write CSV traces;
  - `--observe` reports the final world matrices of named entities;
  - `--control` keeps one world alive for `step COUNT MASK` commands on stdin and answers each
    with a JSON snapshot of poses.
- Display:
  - `--window` plays the file in the viewer (`NMO_VIEWER`);
  - `--shot FILE.png@FRAME,...` saves frames;
  - `--headless` draws those frames in memory with the software renderer;
  - `--renderer gpu` draws with SDL_GPU;
  - `--mute` silences the window, and `--mipmaps` mipmaps every texture but cutouts.

### Added - Renderer and viewer (October to November)
- `nmo_engine_render_frame()` (`engine/nmo_engine_render.h`) lists what the render context
  would draw, in the order CK2_3D draws it. The list covers the scene graph walk with frustum
  culling and the sorting of transparent objects, render callbacks, passes into textures and
  cube map faces, 2D entities, sprites and sprite texts, particles, and stencil, mirrored and
  primitive draws. It also carries the render options and the global render mode.
  `nmo_engine_mesh()`, `nmo_engine_material()`, `nmo_engine_texture_image()` and the functions
  beside them give the meshes, materials and decoded textures the list names. Nothing in the
  engine rasterizes. Movie Load decodes Microsoft Video 1 AVI frames.
- `nmo_render` (`render/nmo_render.h`) draws such a frame through a backend that takes a
  Direct3D 7 fixed-function state in Virtools' enums. There are three backends:
  - `nmo_render_soft`, a software rasterizer, built by default (`NMO_RENDER`);
  - `nmo_render_gl` for OpenGL (`NMO_RENDER_GL`). `nmo_render_create_gl()` takes a loader of
    the current context's functions (`nmo_render_gl_loader_t`: `SDL_GL_GetProcAddress`,
    `glfwGetProcAddress` and their like), from which the backend takes the functions past
    OpenGL 1.1 it uses, those of EXT_framebuffer_object and the secondary color ones, by their
    extension or core names; it returns `NMO_ERR_NOT_SUPPORTED` when the context lacks one.
    Windows' `opengl32` exports only OpenGL 1.1, and the backend names the constants it needs
    itself instead of including `glext.h`, which the Windows SDK does not have;
  - `nmo_render_gpu` for SDL_GPU on Metal or Vulkan (`NMO_RENDER_GPU`), with its shaders
    checked in as SPIR-V and MSL.

  The renderer lights vertices as Direct3D 7 does, mipmaps only the textures CK mipmaps, and
  draws sprite text with stb_truetype.
- `nmo_view` (`engine/nmo_view.h`, `NMO_VIEWER`, needs SDL3) is a window that shows the frames,
  feeds the keyboard and mouse to the engine and plays its sounds. `nmo_view_open_with()`
  chooses OpenGL or SDL_GPU.
- The layering audit allows a graphics API's headers only in a backend under
  `src/render/<backend>/`, and SDL only there and in `src/view`.
- The release packages leave the OpenGL and SDL_GPU backends and the viewer out. CI builds them
  on Linux, macOS, MSVC and MinGW against SDL 3.4.18 and runs the render, viewer and layering
  tests there (`render-*` jobs). The macOS runner draws the SDL_GPU tests on Metal; the others
  have no GPU and skip them.

### Added - Script model and script analysis (October)
- `behavior/nmo_script_model.h` is a read-only model of every behavior graph of a document
  (`nmo_script_model_build()`). It covers scripts, the graphs no script holds, building blocks,
  IOs, parameters with their decoded values, operations, links, and the parameter reads and
  writes inside each graph. Lookups include `nmo_script_model_value_source()` and
  `nmo_script_model_param_writers()`. The model tells values written at run time from saved
  ones, and `nmo_behavior_op_block_operation_guid()` names the operation an Op block runs.
- `behavior/nmo_script_index.h` lists what building blocks do with messages, data arrays and
  scripts (`nmo_script_index_build()`, `nmo_script_index_uses()`), and where each message goes.
  A key is resolved from a saved value, or from the name a script looks the object up by. Both
  headers are included by `nmo.h`.
- In Lua, the `nmo.script` module gives the model as tables (`nmo_lua_register_script_bindings()`,
  and `nmo_lua_push_script_model()` in `lua/nmo_lua_script.h`).
  `nmo_lua_runtime_execute_file()` and `nmo_lua_runtime_execute_buffer()` run a script with
  arguments, as the `lua` interpreter does, and `nmo_lua_runtime_state()` is public.
- In the CLI:
  - `nmo script view` shows a graph as readable blocks;
  - `nmo script xref` cross-references messages, data arrays and script activation;
  - `nmo script analyze` runs a Lua script over the models of one or more files. It comes with
    the analyses `summary`, `messages`, `arrays` and `interactions`.

  `behavior dump`, `behavior show` and `behavior trace` read their flows from the model, and
  `behavior dump --flows` now works with `--all`. `behavior find` takes a positional name
  pattern, and parameter values print the names of messages and keyboard keys.
  `docs/lua-script-analysis.md` describes all of this.

### Added - Authoring of groups, external textures, hidden entities and shared materials (October to November)
- Groups:
  - `nmo_object_edit_add_group_member()` and `nmo_object_edit_remove_group_member()` change a
    group's members;
  - project plans and manifests author groups (root `groups` and object `groups`;
    `nmo_project_plan_add_group()` and the functions beside it; `nmo_project_report_t.group_diff`);
  - `nmo group list|show|add|remove` does the same from the CLI, and `group list` and
    `group show` also run in the REPL.
- A texture can name an image file instead of holding the image (`nmo_texture_set_external_file()`,
  `nmo_asset_edit_set_texture_external()`, manifest `texture_save: "external"`). It can also take
  the pixel format the engine converts it to (`nmo_asset_edit_set_texture_video_format()`,
  manifest `texture_format`). Material render flags take the alpha reference, two-sided and z write
  (manifest `two_sided`, `z_write` and alpha `ref`).
- `nmo_entity_edit_set_visible()`, `NMO_PROJECT_OBJECT_FLAG_HIDDEN` and the manifest's `visible`
  hide a 3D entity.
- Each material in a manifest's root `materials` becomes one shared CKMaterial. Objects use it by
  name (`material`), and OBJ material groups of the same name use it too
  (`nmo_project_plan_add_shared_material()` and the functions beside it).
- `nmo_object_edit_create_parameter()`, `nmo_object_edit_add_dataarray_column()` and
  `nmo_object_edit_add_dataarray_row()` create parameters and fill data arrays.
  `nmo data fill <id> --table <table.json>` gives an empty array its columns and rows, and
  `--append` adds rows to an array with the same schema.
- `nmo_edit_plan_add_parameter_ex()` and `nmo_edit_plan_add_connect_parameter_ex()` take the
  owner or the source as a handle of an earlier operation (JSON `owner` and `source`). Script
  edits also find the value an input owns and an operation's output.
- OBJ import checks CKMesh's limit of 65,535 against distinct vertices, not face corners. When it
  refuses a file, it says why and names the object.

### Added - Objects by id, object table loads, glTF and Python (November)
- `document/nmo_document_objects.h` reads a document's objects by id, for a binding that holds no
  object pointers:
  - `nmo_document_object_count()`, `nmo_document_object_at()`, `nmo_document_object_name()` and
    `nmo_document_object_class()`;
  - `nmo_document_class_name()`, `nmo_document_class_id()` and `nmo_document_class_is_derived()`;
  - `nmo_document_object_json()`, which gives the fields as `object export` writes them;
  - `nmo_document_import_json()`, which writes them back through object import in one workspace
    edit.
- `NMO_LOAD_PROFILE_OBJECTS` loads only the object table: ids, classes, names and chunks, and the
  manager chunks. It parses no object state and runs no manager or finalize hooks, and the session
  is read only. `nmo_document_load_object_state()` parses one object's state when it is needed.
  `nmo object list` loads this way; Menu.nmo takes 16 ms instead of 24.
- `nmo_texture_decode_slot()` decodes a texture slot to RGBA, whatever form the slot holds the
  image in. `texture extract` uses it.
- `export/nmo_export_gltf.h`: `nmo_export_gltf()` and `nmo_document_export_gltf()` write a file's
  3D entities, meshes, materials and textures as a .glb. Textures are embedded as PNG, or named
  by their file. Z is negated and triangle winding reversed for glTF. Lights, cameras,
  animations and skins are not written. From the CLI, use
  `nmo scene export <file> -o <out.glb> [--external-textures] [--no-color-key]`.
- A shared libnmo on Windows exports every function that is not static, as it does elsewhere
  (it exported nothing before), and links its Lua objects as position-independent code.
- `bindings/python` is a ctypes package, `nmo`, over the shared library. It finds the library
  through `NMO_LIBRARY`, next to the package, or with the system loader. It opens a file with a
  load profile and gives the file info and the objects by id, with their names, classes and
  fields. It writes fields, saves, reads object states on request and exports glTF. A failed call
  raises `NmoError`. The release packages hold only the static library, so the binding needs
  libnmo built with `-DNMO_BUILD_SHARED=ON`.
- A shared build runs `test_python_binding`. It reads `bindings/python/tests/data/box.cmo`, a
  textured cube the project layer builds from `box.json` beside it, and Virtools samples only
  when they are there. CI builds libnmo shared on Linux, macOS, MSVC and MinGW and runs it
  (`shared-*` jobs).

### Added - File format specification and API reference (November)
- `docs/file-format.md` describes the file format as CK2 and libnmo read and write it: the
  header, the checksum, compression, Header1 (object table, plugin dependencies, included file
  list), the data section of each file version, included files, the chunk envelope of each chunk
  version, sections, value encodings and object references.
  `docs/file-format-classes.md` gives each built-in class's chunk sections in write order, with
  their identifiers, contents, data versions and the older layouts read.
- With Doxygen found, the `nmo_docs` target writes the API reference from the public headers and
  the documents to `<build>/docs/html`.
- Stale `@param` names in a dozen headers match their functions again.

### Added - Load limits (November)
- `NMO_ERR_LIMIT_EXCEEDED` means the input is not corrupt but needs more than the caller
  allowed. `nmo_load_options_t.max_unpacked_size` (512 MiB by default) limits what Header1, the
  data section and its packed object entries unpack to, and `max_object_count` (1,048,576 by
  default) limits the number of objects. Both are checked before anything is allocated. The
  limits are also fields of `nmo_data_section_t`, and `nmo_data_section_parse()` checks them.
- Declared sizes are bounded before memory is allocated for them:
  - No deflate stream inflates to more than 1,032 times its size (`NMO_INFLATE_MAX_RATIO`,
    `nmo_inflate_size_possible()` in `core/nmo_utils.h`), so a larger declared unpacked size is
    refused.
  - The chunk pool's size hint stops at the data section's dword count.
  - An image that claims more than 16,384 pixels per byte of its data is refused.
  - A data array without columns holds at most 1,048,576 rows.
- A chunk that fails to inflate reports `NMO_ERR_DECOMPRESSION_FAILED`, and only that object
  loses its chunk.

### Added - Platform layer (November)
- `src/platform/platform.h` is the lowest layer and the only code that names the operating
  system. It covers aligned memory, a monotonic clock, the process id, system error messages,
  UTF-8 file opening, 64-bit seek, read-only mapping, the file operations of an atomic
  replacement, and shared libraries. For the tools it also covers directories, temporary
  directories, terminals, the executable's path and the home directory. `platform_posix.c`
  serves macOS, Linux and the BSDs, and `platform_windows.c` serves Windows. The layering audit
  fails on operating system headers or platform branches anywhere else (`tools/` included), and
  on opening, removing or renaming a file by path outside the layer.
- Transactional saves have one implementation, `txn.c`. It writes a temporary file named
  `.{base}.{pid}.{n}.tmp` next to the target or in the staging directory, and moves it over the
  target on commit. On Windows the saved file is no longer marked temporary, and it keeps the
  hidden, system and not-indexed attributes of the file it replaces.
- On Windows every file the library opens, maps or saves takes a UTF-8 path, and yyjson and Lua
  are given the open file or its bytes. `nmo.exe` carries a manifest for the UTF-8 code page
  (Windows 10 1903 and later). `test_cli_utf8_paths` reads, copies and extracts a file under a
  Chinese folder name.

### Added - Ballance tools in `apps/` (October to November)
- `apps/ballance` builds, checks and plays Ballance levels through the `nmo` CLI. It reads the
  game's meshes and textures from a local installation. The work is in the `ballance` Python
  package, whose layers are `core`, `game`, `kit`, `route`, `extract`, `autoplay`, `verify` and
  `view`. The scripts in `apps/ballance/scripts` are thin wrappers: `ballance_build_level.py`,
  `ballance_check_level.py`, `ballance_verify_level.py`, `ballance_map_view.py`,
  `ballance_autoplay.py`, `ballance_play_level.py` and others.
- Routes lay floors on the originals' 2.5 grid, with rails, railings, and the mechanisms cut
  out of the original levels. The package also has:
  - free-form rail and floor geometry, connectors, holed platforms and spatial reservations;
  - a level check, and a verifier for floor faults, clearance, landings, mechanism motion and
    played runs;
  - an A* autopilot that writes steering points;
  - a test base that plays a level from any sector without the game's `base.cmo`.
- The data files are:
  - `level_materials.json`: the originals' 48 shared materials, as manifest presets;
  - the resource and motion catalogs, and the mechanism parameters;
  - `base_ballance_bb_manifest.json` and `build-base-ballance-bb.ps1`, moved from
    `tools/ballance/`.

  Authored maps are kept out of version control.
- `apps/ballance-editor` is a separate browser editor that uses the toolchain. Its development
  is paused.
- `docs/ballance-level-format.md`, `ballance-level-builder.md`, `ballance-freeform.md`,
  `ballance-native-resources.md`, `ballance-spatial-constraints.md` and
  `ballance-gameplay-scenarios.md` describe the tools. CTest runs the package's tests as
  `test_ballance_tools`.

### Changed - CLI output comes from records (July to September)
- Every command builds its output as a record (`tools/nmo_cli_record.h`) and renders it as text,
  `json` or `json-pretty`, instead of printing the text and building the JSON tree separately, and the
  options of the commands come from shared specs (`tools/nmo_opt.h`). Text is formatted into heap
  strings of the exact size instead of fixed-size buffers.
- Packed ARGB fields print as `0xAARRGGBB` and accept `#` or `0x` hex as well as a float tuple; they
  were read as a 16-byte float color. Snapshots leave out `raw_hex` for values that hold process
  addresses or strings, and object summaries describe pointer fields instead of printing addresses.

### Changed - Objects are handled by their effective type (July to September)
- An object whose type GUID was set (`nmo_object_set_type_guid()`) is loaded, saved, validated and
  edited through that type instead of the one registered for its class id, and so are the behavior
  graph, script, semantic validator and probe analyzer views of it. `nmo_type_query_find_for_object()`
  and `nmo_type_query_object_is_derived_from_class()` do the lookup.

### Changed - Editing (July to September)
- Workspace edit transactions reclaim what a failed edit allocated and keep their journal in a unit of
  its own; object creation, entity writes and camera and light settings go through workspace edits;
  behavior edit snapshots are deep copies; the fold and replace-bb rewrites run inside script edit
  transactions and rewire their boundary through script edit primitives.
- The edit op kinds have one metadata table (`nmo_edit_op_kind_name()`, `nmo_edit_op_kind_parse()`),
  and the JSON of the op kinds with flat scalar payloads is encoded and decoded from field tables.
- `script_edit.c`, `edit_plan.c` and `behavior_rewrite.c` are split by operation family.

### Changed - State hooks and older data versions (July to September)
- The copy, equals and hash hooks compare by content (reflected arrays, nested records) and copy
  transactionally: a failed copy leaves the destination as it was. Arrays are validated before a
  state is serialized or copied, and fixed caps on collection sizes (for example 100,000 scene
  objects) gave way to what the format can encode.
- Chunks of older data versions are written back in their own layout (wave sound, behavior, 2D
  entity, character, body part joints, curve, curve point, legacy scale-axis controllers), while new
  chunks and states use the current version.
- A section longer than the fields of its class was rejected; the CK2_3D classes accept the extra
  dwords again, as the engine does (see "Loading accepts what the engine accepts").

### Changed - References are kept and checked (July to September)
- Every built-in class keeps its object references as the `nmo_ref_t` records of 0.2.0, so an
  unresolved, null or mismatched reference survives load and save: levels, synchros, scenes,
  behavior links, materials, parameters, legacy attributes, characters, meshes, patch meshes,
  animations, curves, behaviors, data array cells, skin bones and place portals.
- References are checked against the classes their field allows (parameter inputs, outputs and
  operations, synchro waiters, scene descriptors, place children, character animations, BeObject
  attribute parameters, behavior owners, data array cells). Normalizing invalid references
  (`nmo_runtime_normalize_object_invalid_refs()`) reports each object and leaves the chunks of the
  other objects and the compression of the file as they were.

### Changed - Edit, Lua and project layers are separate libraries
- The edit stack (edit plans, script edits, behavior rewrites, the semantic validator, the probe
  analyzer and behavior execution) moves from `src/behavior` and `include/behavior` to `src/edit`
  and `include/edit` and builds into `libnmo_edit`. The Lua runtime and bindings (`src/lua`,
  `include/lua`) build into `libnmo_lua`, and the project authoring layer (`src/project`,
  `include/project`) into `libnmo_project`; both build on `libnmo_edit`. The core `libnmo` no longer
  contains edit, Lua or project code and does not depend on Lua headers. Every function keeps its
  name and signature; consumers link `nmo::edit`, `nmo::lua` or `nmo::project` (pkg-config
  `libnmo-edit`, `libnmo-lua`, `libnmo-project`) in addition to `nmo::nmo`.
- Include paths change: `behavior/nmo_edit_plan.h`, `nmo_edit_plan_json.h`, `nmo_script_edit.h`,
  `nmo_behavior_edit.h`, `nmo_probe_analyzer.h`, `nmo_semantic_validator.h` and
  `nmo_behavior_execute.h` are now under `edit/`. `nmo_behavior_edit_add_link`, `_remove_link` and
  `_mark_interface` are declared in `runtime/nmo_behavior_link_edit.h` (still included by
  `edit/nmo_behavior_edit.h`).
- `nmo.h` no longer includes the edit, Lua and project headers. Use the umbrella headers
  `nmo_edit.h`, `nmo_lua.h` and `nmo_project.h`, or the individual headers.
- `nmo_behavior_execution_lua_runtime()` is declared in `lua/nmo_lua_behavior.h` instead of
  `edit/nmo_behavior_execute.h`, and the runtime is created on first call rather than
  before the action callback runs. It returns NULL if creation fails.
- With `NMO_BUILD_SHARED=ON`, core, edit, Lua and project are still one shared library.
- The built-in schemas share their duplicated hooks: `nmo_object_serialize_staged`,
  `nmo_object_pre_delete_checked`, `nmo_object_post_delete_noop` and the
  `nmo_object_prepare_dependencies_*` hooks replace per-class copies, and the exported
  `<class>_serialize` and `<class>_prepare_dependencies` functions are generated by
  `NMO_DEFINE_OBJECT_STAGED_SERIALIZE[_VALIDATED]` and `NMO_DEFINE_OBJECT_PREPARE_*`.

### Changed - Animation controllers and GUID headers
- `nmo_objanim_controller_t` now describes decoded keys. With `key_count > 0`, `data` holds exactly
  `key_count` keys; with `key_count == 0` it is an opaque blob that is written verbatim (unknown
  controller types, empty controllers, or blobs that do not match the layout of their type).
  In CONTROLLERS files `data_size` no longer includes the 4-byte key count, so it is the size of
  the keys only, as it always was for controllers built by `animation import`, workspace edits and
  project manifests.
- `nmo_objanim_controller_key_size()` returns 0 for the bezier controller types (it returned 44,
  the engine's in-memory key size). Bezier keys are variable-size on disk, so project manifests,
  workspace edits and `animation import` now reject bezier controllers instead of writing keys of
  the wrong size.
- NEWDATA and LEGACY scale-axis keys are 24 bytes (time, an unused float, quaternion), not 20.
  Workspace edits, the project validator and the manifest parser use
  `nmo_objanim_controller_format_key_size()`, so a NEWDATA scale-axis key in a manifest has six
  numbers. CONTROLLERS scale-axis keys stay 20 bytes (five numbers).
- `animation keys` and `animation export` derive the bytes per key from the data, so they no
  longer read past the data of an inconsistent controller, and they decode bezier keys (time,
  position, flags and their tangents). `animation keys` names controller types by type rather than
  by key size, and shows the format's `key_size`.
- `object/nmo_object_guids.h` and `object/nmo_param_guids.h` moved to `type/nmo_object_guids.h` and
  `type/nmo_param_guids.h`, because they only define GUID constants on top of `core/nmo_guid.h`.
  The old headers remain as forwarders.

### Changed - Editing and authoring follow the engine
- Lights: a file whose light type is not 1 to 3 loads as a point light, as `RCKLight::Load` does,
  instead of failing the object. The diffuse alpha is saved as 0xFF like the engine does, so a
  light whose alpha is not 1 can be saved. `VX_LIGHTPARA` is no longer accepted by
  `nmo_entity_edit_set_light_settings()`, `nmo_project_plan_set_light_settings()` or the manifest
  (`light.type: "parallel"`), because the engine cannot store it. Editing a spot light into another
  type resets its cone angles and falloff (`nmo_light_apply_nonspot_defaults()` is now public).
- Materials: new materials get the `RCKMaterial` constructor colors (diffuse 0xFFB2B2B2, ambient
  0xFF4C4C4C, specular 0xFF7F7F7F). `nmo_asset_edit_set_material_render_flags()` turns on the alpha
  blend flag (bit 3) when a blend factor is set and the alpha test flag (bit 4) when an alpha
  function other than always is set, because the engine ignores the blend factors and the alpha
  function otherwise. The alpha function is stored in four bits; the edit masked five.
- Meshes: meshes authored by OBJ import or as the generated cube start with `VXMESH_VISIBLE |
  VXMESH_RENDERCHANNELS` (they had no flags and the engine does not render them) and face channel
  masks of 0xFFFF. OBJ import uses the new `nmo_mesh_update_bounding_volumes()` like the loader.
- `nmo_entity_edit_set_camera_target()` and `nmo_entity_edit_set_light_target()` (and with them the
  project plan and manifest) set `CK_3DENTITY_TARGETCAMERA` / `CK_3DENTITY_TARGETLIGHT` on the new
  target and clear `CK_3DENTITY_FRAME`, and give the previous target `CK_3DENTITY_FRAME` back,
  as `SetTarget` does.

### Changed - Loading accepts what the engine accepts
- A texture's packed state block (`CK_STATESAVE_OLDTEXONLY` / `TEXONLY`) is read as
  `RCKTexture::Load` reads it: flag bits the engine ignores are kept in `packed_unknown_bits` and
  written back, the 12-byte layout reads the video format whether or not flag 0x200 is set (the
  writer then sets it), a block longer than any known layout is read as its fields, and a block
  without a flags dword is skipped.
- A texture's file name list resizes the bitmap slots, as `SetSlotCount` does, instead of failing
  the object when the count differs; added slots are empty.
- A 2D entity of data version 5 or later without the `0x10F000` block keeps the constructor state
  (flags, source rectangle) instead of failing to load, and an older one without `0x4000` keeps the
  constructor flags.
- The sections of every CK2_3D class may be longer than the engine reads; the extra dwords are
  ignored (2D entity, sprite, sprite text, sprite 3D, 3D entity, curve, curve point, place, grid,
  layer, character, body part, kinematic chain, animation, mesh, patch mesh, texture and material).
  A section shorter than the fields still fails as truncated. An animation data block that is not 8
  or 12 bytes is ignored, a patch mesh leaves the vertices, faces, lines and channels to its
  patches, and the camera packs its aspect ratio as `(height << 16) | (width & 0xFFFF)`.
- Camera, light, target camera and target light sections may be longer than the engine reads; the
  extra dwords are ignored as `Load` ignores them. A legacy light's active and specular integers
  mean true for any non-zero value.
- A format 0 layer whose section ends after the header has no square buffer (`Save` writes the
  buffer only when the layer has a grid).

### Changed - workspace_edit.c is split by edit family
- `src/runtime/workspace_edit.c` (5,479 lines) became `workspace_edit.c` (transactions, snapshots,
  journal actions) and one file per family: `_object`, `_param`, `_manager`, `_scene`, `_asset`, `_entity`,
  `_animation`, `_sound`, `_behavior`, plus `_common` and `workspace_edit_internal.h` for what several
  families share. The largest file is 1,310 lines. Nothing else changed: the exported symbols of `libnmo.a`
  are the same, the helpers that stopped being file local gained a `workspace_edit_` prefix, and the whole
  suite passes in the normal, pattern-init and ASan builds.

### Changed - Schema boilerplate shared
- 21 hand-copied staged serialize wrappers use `NMO_DEFINE_OBJECT_STAGED_SERIALIZE[_STATE]`; the file mode
  check (spelled out 29 times, plus six local helpers) is `nmo_object_serialize_is_file` and
  `nmo_object_deserialize_is_file`; seven no-op `pre_delete` and eight no-op `post_delete` functions use the
  shared ones; eight `prepare_dependencies` use `NMO_DEFINE_OBJECT_PREPARE_VIA_VALIDATE`; seventeen
  `validate` functions that only validated the base state use `NMO_DEFINE_OBJECT_VALIDATE_BASE`. About 1,000
  lines fewer in `src/object/builtin`, no change in the exported symbols or in any test result.
- The generated and the corpus round-trip tests no longer share a scratch file name; ctest ran them in
  parallel in the same directory.

### Changed - More state hooks come from the state layouts
- `nmo_object_state_member_t` gained the kinds `COUNTED` (an arena-owned array counted by an integer member of
  either width) and `RECORDS` (an `nmo_array_t` of records described by a nested member list, with owned
  strings, byte buffers, chunks and counted arrays), and the flag `UNCOMPARED` (copied, but left out of equals
  and hash). The members are now written with designated initializers.
- Create, destroy, copy, equals and hash of the parameter, local parameter, output parameter, synchro, state
  object, critical section, sound, wave sound, midi sound and body part classes, and create and copy of the
  scene, grid, character and behavior object classes (those four compare through the serialized form), come
  from their layouts. 29 of the 43 schemas use layouts now, up from 20; about 1,060 lines fewer in
  `src/object/builtin`.
- Behavior differences, all on states that are not serialized the same way: `equals` of a MIDI sound now
  compares whether its file name came from a file, which decides whether it is written back; the loop word
  of a pre-version-2 wave sound is copied but, as before, not compared; `equals` and `hash` of a synchro
  object no longer return false and 0 for a state that fails validation; the hash values of these classes
  changed, which only the object diff and the hook coverage test read.

### Changed - State layouts cover the entity, geometry and bitmap classes
- Members of a layout can be counted by a function (`NMO_STATE_COUNTED_BY`: three indices per face, the mesh
  weight count that falls back to the vertex count), be counted records (`NMO_STATE_COUNTED_RECORDS`: skin
  bones and vertices, patch channels, material channels, bitmap slots), point at one record
  (`NMO_STATE_RECORD_PTR`: the skin), be optional (`NMO_STATE_COUNTED_*_OPTIONAL`: the unused lanes of a bitmap
  are NULL while the slot count is not), or be custom (`NMO_STATE_CUSTOM`: a value with its own copy, equals and
  hash functions, like the sprite bitmap). A layout needs no base (`base_vtable` is NULL) when it describes a
  plain record, and `nmo_object_layout_hash_from` hashes a layout into a running hash.
- The 3D entity (skin included), mesh, patch mesh, curve, curve point, sprite and texture classes take their
  create, copy, equals and hash (the mesh, patch mesh, curve and curve point compare through the serialized
  form, and only create and copy come from the layout) from layouts, and so do the bitmap slot functions
  `nmo_bitmap_slots_copy`, `_equals` and `_hash`. 35 of the 43 schemas use layouts; with the previous entry
  about 3,000 lines fewer in `src/object/builtin`, with 1,660 added in the engine, the layouts and the tests.
- Hash values of the 3D entity, sprite and texture classes changed; only the object diff reads them.

### Changed - Every schema defines its state hooks from a state layout
- The functions of a custom member (`NMO_STATE_CUSTOM`) get the state that holds the member, so a member that
  depends on a sibling can read it: the cells of a data array row follow the column types, and the buffers of
  the morph sections of an object animation follow the sizes next to them. `equals` and `hash` of a custom
  member may be NULL in a layout that is used for lifecycle and copy only.
- The message manager, attribute manager, interface object manager, level, data array, animation, keyed
  animation, object animation, behavior and object classes use layouts for what was hand written: create,
  copy, equals and hash of the message manager, attribute manager, data array, animation, keyed animation and
  object animation; create and copy of the interface object manager, level and behavior (they compare through
  the serialized form); equals and hash of the object base state. All 43 built-in schemas use layouts now.
  With the previous entries about 4,600 lines fewer in `src/object/builtin` for 2,400 lines added in the
  engine, the layouts and the tests.
- Behavior differences: `equals` of a data array now also compares the parameter type GUID the file held for a
  column and whether it held one, which `serialize` writes back and the hook ignored; the hash values of the
  classes above changed, which only the object diff and the hook coverage test read.

### Changed - Chunk sections described next to the state layout
- A state layout can list the identifier sections of its class (`nmo_object_sections_t`): per section the
  identifier, a presence member, the fields (a dword, an int16 stored as an int, a pair of int16 packed in one
  dword, a reference checked against a class), a phase (the sections of a later phase are read only when none
  of an earlier phase was found) and whether a longer section is accepted. `nmo_object_layout_serialize` and
  `nmo_object_layout_deserialize` write and read the base state and the sections, and
  `NMO_DEFINE_OBJECT_LAYOUT_SERDE` defines the exported entry points of a class. A read decodes into a fresh
  state and replaces the old one only when it succeeded; a save to a chunk without a file writes the sections
  only under the class's save flags.
- CKBehaviorIO, CKBehaviorLink (new layout and the three legacy sections) and CKKinematicChain use it: 341
  lines fewer in their schemas, 350 more in the engine. `test_section_schemas` pins the wire format of the
  three (identifier, offsets, section sizes and the error for a short or a long one, phase order, save flags,
  class mismatch of a reference, atomic failure) and was run against the hand written code first: the same
  eight tests pass on both, and the corpus byte round trip is unchanged.

### Changed - Chunks keep no copy of the bytes they were parsed from
- `nmo_chunk_t` lost `raw_data` and `raw_size`, and `nmo_data_chunk_slice_t` lost `borrowed`. A parsed chunk
  used to keep its source buffer and the data section writer emitted those bytes instead of the chunk, so a
  save could not tell whether the parser and the serializer agreed. They do: the parsed chunks of every
  corpus file (206,928 objects, 1,891 managers) serialize to the bytes they came from, and
  `parsed_chunks_serialize_to_the_bytes_they_came_from` checks the whole data section of each file, on the
  corpus and on generated files. The chunk comparison also covers chunk options and class ids now.
- A chunk written by a manager hook is remapped to file ids like every other chunk; before, one that had been
  parsed from bytes was left alone.

### Changed - Every layer depends only on the layers below it
- The layering audit (`test_layering_audit`) also checks relative includes of another layer's
  private headers (`"../runtime/runtime_internal.h"`); seventeen such upward includes had gone
  unseen. Counting function calls between layers as well, 50 references pointed up; none does now,
  and `tests/layering_allowlist.txt` is empty (38 entries before). `test_layering_calls_audit`
  (`tests/layering_calls_audit.py`, runs when Python is found) keeps it that way: it fails when a
  file names a function with external linkage defined in a higher layer, including the functions
  the `NMO_DEFINE_*` macros define, so an upward call that comes in through a transitive include
  is caught.
- The layer order puts export above object and below session (export uses nothing above object,
  and chunk and document use it).
- Moved to the layer of what they depend on, with the old header paths as forwarders: the context
  to object, the building block registry to extension, the interface chunk type registration and
  the ancestor state lookup to type, the load and save phase timing to format, the document object
  (`nmo_document_create` and its accessors, implemented by the runtime) to runtime, the object
  queries, hierarchy, imports, reference graphs and summaries to runtime, the object diff to
  document, and the load and save pipelines (`nmo_load_file`, `nmo_save_file`, the serializer) to
  session.
- The session is implemented in the session layer (`src/session/session.c`, struct in
  `session_internal.h`); it lived in `src/runtime/document_workspace.c`, so the session code
  called 34 functions of the runtime. The behavior index it caches is built in the behavior layer
  (`behavior_acceleration.c`), which leaves the session the function that releases it.
- The chunk code reads and writes unresolved-reference tokens through `nmo_ref_tokens_t`
  (`format/nmo_chunk_context.h`), which the object repository provides, instead of calling the
  repository.
- Fold and replace-bb rename behaviors through the new `nmo_script_edit_rename_node()` inside their
  script edit transaction; `nmo_behavior_edit_replace_bb_in_script_tx()` is the transaction entry
  point of replace-bb, which the edit plan executor uses. `nmo_behavior_edit_replace_bb_in_edit()`,
  which has only a workspace edit, renames through the same code, so no rewrite renames an object
  directly any more.
- `tools/commands/nmo_cmd_script.c` (4,590 lines) and `nmo_cmd_behavior_interface.c` (3,857) are
  split by command into files of at most 1,754 lines; the functions are unchanged.
- Every edit plan op kind is encoded and decoded from its field table (`src/edit/edit_plan_json.c`,
  2,995 lines before, 2,567 after): the table now also describes an id or a handle of an earlier
  operation, hex bytes, id arrays, fold maps, manager entry options, and fields that are written
  only when one of them was given, so the nine hand-written readers and writers are gone. The
  references to earlier operations are checked from the same tables. Every plan is written as
  before; thirteen invalid inputs that were refused without a message now name the field.
- The Lua wrappers of the edit plan builders whose arguments map one to one onto the builder's
  parameters (11 in `nmo.plan`, 8 on the script edit handle of `nmo.behavior`) are generated by
  `tools/scripts/gen_lua_edit_bindings.py` into `src/lua/*_ops.generated.inc`, which the binding
  files include. The generator reads the builder prototypes from `edit/nmo_edit_plan.h` and stops
  when a spec no longer matches one; `test_lua_edit_bindings_generated` fails when the generated
  files are out of date. The Lua functions behave as before.

### Changed - Parameter values are read as Virtools writes them (October to November)
- `nmo_type_value_from_string()` reads the text Virtools writes for prototype defaults:
  - angles as `TURNS:DEGREES`, added together as CK2 adds them, or with a degree sign;
  - colors as bytes without parentheses (`R,G,B` is opaque), while the parenthesized form keeps
    its 0 to 1 values;
  - vectors without parentheses;
  - flags separated by commas as well as by `|`, with names in any case;
  - class names for a class id;
  - the engine's names of enum values, kept as aliases that are read but never written
    (`nmo_type_registry_add_enum_value_alias()`, `NMO_ENUM_VALUE_FLAG_ALIAS`).
- Adding a block from its prototype accepts what CK2 accepts:
  - an enum, flags or keyboard key default that names no value reads as zero;
  - `NULL` names no object;
  - a percentage default is in percent units;
  - a quaternion default takes the constructor's values;
  - Buffer and None parameters start empty;
  - a structure default that the editor cannot write is left zeroed.
- `nmo_behavior_keyboard_key_name()` and `nmo_behavior_keyboard_key_from_name()` map DirectInput
  scan codes to key names and back.

### Changed - Parameter types know the class their values refer to (October)
- `nmo_type_descriptor_t.object_class_id` and `nmo_type_view_t.object_class_id` give the class
  that a parameter type's values refer to (`CKParameterTypeDesc::Cid`). This is kept apart from
  `class_id`, the class the type is the schema of. The Script type (`CKPGUID_SCRIPT`) refers to
  behaviors, and plugin types are registered with the class they refer to. The Lua type view has
  `object_class_id`.

### Changed - Loads keep less memory and take less time (November)
- Loading Menu.nmo (287 KB, about 16,000 objects) in a Release build used to keep 1.3 GB of heap
  and take 92 ms. It now keeps about 15 MB (peak about 17 MB) and takes about 11 ms.
- Per object:
  - An arena takes its first block on the first allocation, where every object's arena used to
    take 64 KB when created (1 GB for 16,000 objects, 98% unused).
  - An object's storage arena is created when first asked for, and starts at 1 KB.
  - `nmo_object_t` is 160 bytes instead of 168.
  - A chunk is 208 bytes instead of 528: its arrays are `nmo_chunk_array_t`, and array
    lifecycle hooks are kept out of line.
  - `nmo_array_t` is 64 bytes instead of 104.
- Per load:
  - What only a load reads (Header1, the object tables, the data section entries and buffers)
    is freed when the load ends. `nmo_data_section_parse_ex()` parses into a kept arena and a
    scratch arena, so Level_12 holds 8.8 MB instead of 10.6 and peaks at 9.9 MB instead of 11.7.
  - The reference resolver is released once a load is finalized, and only a strict load counts
    references while it loads.
  - The ID sanitizer, which nothing read, is gone.
- Lookups:
  - A free pooled chunk is found in constant time instead of by a scan, and the pool keeps
    32-bit bookkeeping (24 bytes a chunk instead of 54).
  - Hash table slots carry a fingerprint of their key's hash, and `nmo_hash_table_replace()`
    inserts in one probe.
  - The repository, its file id table and the ID index are reserved for the file's object
    count (`nmo_object_repository_reserve()`, `nmo_indexed_map_reserve()`).
  - File indices map to runtime ids through an array, and repeated file ids are found without
    sorting.
  - Class ids below 256 look up their type in an array.
  - The fidelity digest mixes eight bytes a step, and chunk comparison walks the id ranges
    instead of marking every dword.
- Error paths:
  - The last error is no longer formatted when a message has no arguments, and its chain is
    built only on request.
  - `nmo_hash_table_contains()` and `nmo_indexed_map_contains()` no longer record a miss as an
    error.
  - The null logger drops messages before formatting them.

### Changed - Saves (November)
- A save writes the plugin dependencies the file was loaded with, less the plugin of each known
  building block the file no longer saves. It adds the plugins of new building blocks and of
  managers that save data, as CK2 lists them.
- Residue that holds sub-chunks or manager values is carried into an edited object's chunk like
  any other residue. Its sub-chunks and manager values move with it, and the target's sub-chunks
  are read again from its data. The save warns of carried residue that may refer to moved objects
  only when an object's index actually moves.
- `nmo_last_error_save()` and `nmo_last_error_restore()` keep the last error through cleanup.
  A failed edit's rollback and the project executor's teardown no longer erase why the
  operation failed.

### Changed - CLI options (October)
- Global options are accepted after the action. Command options are parsed before the file is
  opened, so a wrong option fails at once. `--` ends the options, and a negative number is read
  as a value, not an option.
- An id selector that misses reports the requested id, or the class it did not match.
  `object show` and `object export` print the elements of reference arrays as session ids.
- `nmo convert version -o` writes the file as version 8. It upgrades files of versions 2 to 7
  and refuses a newer file; `nmo convert copy` keeps a file's version.

### Removed - Unused APIs (July to September)
- Headers: `session/nmo_builder.h` (the staged file builder), `session/nmo_runtime_result.h` (result
  objects of copy, destroy and destroy preview that only the Lua bindings used),
  `object/nmo_object_iter.h`, `object/nmo_value_writer.h`, `lua/nmo_lua_value.h`,
  `extension/nmo_extension_diagnostics.h`, `io/nmo_io_checksum.h`, `io/nmo_io_compressed.h`,
  `core/nmo_hash_set.h`, `core/nmo_list.h` and `core/nmo_pool.h`.
- `format/nmo_chunk_parser.h` and `format/nmo_chunk_writer.h`: the parser and writer objects were a
  second implementation next to the chunk. `format/nmo_chunk_api.h` gained what only they offered
  (reserve and patch, 16-bit little-endian buffers, dwords as words, buffer locks,
  `nmo_chunk_seek_identifier_with_size()`).
- The `nmo_io_file_*` and `nmo_io_memory_*` functions (the `nmo_io_interface_t` API stays), the view
  builders `nmo_comparison_build_view()`, `nmo_diff_build_view()` and `nmo_object_summary_build_view()`
  with their `_destroy` and `_collect_stats` companions, `nmo_chunk_inspect_validate()` and
  `nmo_deserialize_store_remaining()`.

### Removed - The save_buffer module and internal helpers
- The unused `save_buffer` module and its forward typedef `nmo_save_buffer_t`, and internal helpers
  with no callers.

### Removed - BeObject attribute clone helpers
- `nmo_beobject_clone_attributes` and `nmo_beobject_clone_legacy_attributes` are gone. They deep copied the modern
  and the legacy attribute arrays of a CKBeObject for the hand written copy hook; the state layout of the
  behavior object does that now, and nothing else called them.

### Removed - The ID sanitizer and ignored CLI options (October to November)
- The ID sanitizer: `nmo_id_sanitizer_t` and its functions, the session's sanitizer and its
  getter, and the sanitizer parameter of the object system's creation functions (see "Upgrading
  from 0.2.0").
- The global CLI options `--no-pager`, `--locale`, `--encoding` and `-F`/`--filter`, which were
  parsed and ignored. The `diff` commands lost their own `--format`, which was ignored; the
  global `-f` still applies to them.
- `src/io/txn_posix.c` and `src/io/txn_windows.c`; `txn.c` on the platform layer replaces them.

### Fixed - Malformed input fails cleanly (July to September)
- Reading and writing the state of a built-in class is atomic: a state is replaced only when its
  chunk was read completely, and a failed write leaves no partial chunk behind.
- Seek and read errors reach the caller instead of being ignored, counts are checked before anything
  is allocated, and payloads are bounded to their identifier section, so a corrupt count or offset
  fails instead of reading into the next section. The chunk reader and writer reject unterminated
  strings, sizes the format cannot encode and overflowing arithmetic, and chunks, Header1 and the data
  section are parsed into a staging state that is published only on success.
- Failures in the load pipeline (reference resolver, remap tables, shadow storage, included files,
  finalization) are reported instead of continuing with a partial result.
- Core fixes: large aligned arena allocations, string mutations whose source overlaps the
  destination, removal from containers that own their elements, object renames and index updates
  that fail half way, and the durability of transactional file writes.

### Fixed - Saves keep chunk metadata (July to September)
- A save keeps the class id of each chunk and the plugin dependencies of the file, a targeted save
  or a reference normalization leaves the chunks of the other objects untouched, and the write mode
  flags of the header are the ones Virtools writes. `diff` reports differences in chunk metadata and
  plugin dependencies.

### Fixed - CKObjectAnimation controller keys
- CONTROLLERS-format controllers are stored as `[u32 key_count][keys]` (checked against the
  engine in CK2_3D.dll). libnmo read the whole blob, set `key_count` to 0 and kept the count in
  `data`, so `animation keys` and `animation export` showed no keys for any real file. Reading now
  strips the count and fills `key_count`; writing adds it back. Every CONTROLLERS animation in
  `data/` reserializes byte for byte.
- Animations authored by `animation import`, workspace edits and project manifests in the
  CONTROLLERS format were written without the key count, which the engine would read as the
  first key's time. They now carry it. Files written by earlier versions lack it and, in
  practice, are read as opaque blobs.

### Fixed - Chunks survive save and reload byte for byte
Found by the new `test_corpus_chunk_roundtrip`, which saves every object of `data/` and compares
each chunk with the original (payload, id list, sub-chunk offsets, manager list and sub-chunks).
Before these fixes about 7% of the objects came back different.
- Sub-chunks keep the file flag stored in their header. The writer set it on every sub-chunk whose
  parent had a file context, while `CKStateChunk::WriteSubChunk` writes whether the sub-chunk
  itself had one.
- Object ids inside sub-chunks whose file flag is 0 are no longer remapped in file chunks; they
  are not file indices, and remapping them on load and save shifted every such id by one.
- A behavior keeps the runtime bits of its flags (active, executed last frame and the `*NEXTFRAME`
  bits) across save. They are kept in the new `nmo_behavior_state_t.runtime_flags`; `flags` is
  unchanged.
- Manager-mode parameters record their position in the chunk's manager list.
- A texture reads the packed state (mip level, save options, transparent color, video format)
  stored under `CK_STATESAVE_TEXONLY` (0xFFF000) as well as `CK_STATESAVE_OLDTEXONLY`, and writes
  back the identifier the file used (`nmo_texture_state_t.uses_texonly_identifier`). Such textures
  previously lost those values.
- A mesh whose file stores an all-zero normals block writes it back instead of omitting normals
  (`nmo_mesh_state_t.zero_normals_stored`).
- Null strings in data arrays are written as null rather than as empty strings.
- `texture show` reads the save options as the `CK_TEXTURE_SAVEOPTIONS` enumeration instead of a
  mask: value 3 is now reported as `use_global` (it was `external`) and 4 as `include_original`
  (it was `use_global`). `NMO_CKTEXTURE_USEGLOBAL` and `NMO_CKTEXTURE_INCLUDEORIGINALFILE` were
  4 and 8 and are now 3 and 4, matching the enumeration. `is_external` is unchanged.
- Known gap, not written back and excluded from the test: CKPatchMesh section 0x8000, the face
  masks of the built render mesh. The engine writes it but ignores it on load, so it is derived
  data.

### Fixed - Schemas read fields as the engine defines them
An audit of the CK2_3D classes against the engine (CK2_3D.dll, CK2.dll) found fields that were
read into the wrong member or given the wrong meaning. The bytes of these fields always
round-tripped, which is why the byte-level test did not see them.
- Skin vertices: the first per-vertex buffer holds the bone weights (floats that sum to one) and
  the second the bone indices. They were read the other way round. In `nmo_3dentity_skin_vertex_t`
  the members now follow the file order (`bone_weights`, then `bone_indices`, and the two
  `legacy_before_*` words swap places). Checked on all 28,572 skinned vertices of the corpus.
- Curve points: `nmo_curvepoint_state_t.use_tcb` is now `tangent_mode`. The file value is 0 for TCB
  points and 1 for points with explicit tangents, the opposite of what the old name said.
- Patch mesh channels: the three dwords after each texture patch id are `source_blend`,
  `dest_blend` and `flags` (they were `flags`, `type`, `subtype`). Entry 0 of the channel list is
  the base texture-coordinate set and its dwords are uninitialised in the files.
- Raw texture planes are stored bottom-up: `nmo_image_reconstruct_pixels()` now returns top-down
  pixels, so `texture extract` no longer writes raw textures upside down.
- `nmo_chunk_write_raw_bitmap()` / `nmo_chunk_read_raw_bitmap()` order the planes like the bytes of
  a pixel (blue, green, red, alpha). They used red, green, blue and swapped red and blue against
  every real file.
- `texture extract` applies the constant alpha of a reader slot that stores one distinct alpha
  instead of a plane, so fully transparent textures no longer come out opaque.
- The mesh bounding sphere is centered on the mean of the vertices, as `UpdateBoundingVolumes`
  does, not on the center of the bounding box (`bary_center`, `radius`; derived values).
- `mesh export` writes the normals CK rebuilds for meshes whose file omits them, instead of
  lines of `vn 0 0 0`. New: `nmo_mesh_normals_are_derived()` and `nmo_mesh_build_vertex_normals()`
  in `object/builtin/nmo_mesh_schemas.h`. The state and the bytes written are unchanged.
- Sprites keep the video format section (`CK_STATESAVE_SPRITEVIDEOFORMAT`, 0x40000000) that later
  engines write: `nmo_sprite_state_t.has_video_format` and `video_format`. Saving used to drop it.

### Fixed - Files older than the corpus
No file in `data/` is older than data version 9 (meshes) or 10 (most classes), so these layouts had
been written from assumptions. They now follow the engine's `Load` functions (CK2_3D.dll, CK2.dll);
the tests build each layout dword by dword.
- Meshes before data version 9 are read as `RCKMesh::Load` reads them. Vertices: from version 5 a
  save flags dword and an unframed block (positions, then normals for a lit mesh or diffuse and
  specular for a `VXMESH_PRELITMODE` mesh, then UVs), versions 1 to 4 one record per vertex, version 0
  framed vectors. Faces come as a list of material groups, each a material and its faces (version 0:
  a record per face), and the mesh's material groups are built from them as `SetFaceMaterial` does.
  Lines are the framed buffer from version 1 and two integers each in version 0. Saving writes the
  current layout and data version, as the engine does, so a mesh loaded from an older file is saved
  as a current one.
- Materials before data version 5 store each color as a size-prefixed buffer
  (`[16][r][g][b][a]`), 33 dwords in all; libnmo read and wrote 29.
- Textures before data version 5 keep the mipmap flag and image descriptor under
  `CK_STATESAVE_TEXVIDEOFORMAT` (0x40000) and the save options under `CK_STATESAVE_TEXSAVEFORMAT`
  (0x80000), not under 0x400000 and 0x800000. The state fields are renamed to match:
  `has_legacy_video_format`, `legacy_video_format_data` / `_size` and `has_legacy_save_format`.
  The pick threshold is read only from data version 5, and a reader slot whose alpha count is not 1
  is followed by an alpha plane.
- Body parts before data version 5 store the rotation joint as a size-prefixed block, and the joint
  flags follow the engine's shift of `axis - 1` (axis 0 of the first vector sets bit 31 and axis 0 of
  the other two sets nothing). A legacy block is refused for flags it cannot read back.
- Object animations take the legacy path first for data version 0, where identifier 0x1000 is the
  three-float root vector instead of the new-data section.
- 2D entities read the material section only from data version 5.
- `nmo_texture_replace_bitmap()` gives the stored PNG the PNG reader's extension and GUID, so the
  engine can find a decoder for it.

### Fixed - Small engine mismatches
- Sprite text files store the font integers as underline, italic, weight, size (the order
  `RCKSpriteText::Load` hands them to `SetFont` in reverse); libnmo read them as size first.
- A legacy bitmap2 texture slot starts with a five-byte format tag (`CKTGA`, `CKJPG`, `CKDIB`,
  `CKBMP`, `CKTIF`, `CKGIF`, `CKPCX`) that selects the reader. `nmo_texture_bitmap2_image()` strips
  it and `texture extract` uses it; the slot's leading integer is named `unused_int`.
- `texture extract` no longer reads the raw slot `compression` as a DXT type. The engine keeps its
  low four bits: 0 stores the planes as they are, 1 uses Virtools' own DCT codec, anything else
  stores no colour planes. Only 0 is decoded.
- A new texture starts with `CKTEXTURE_USEGLOBAL` and the packed state block, as a new `RCKTexture`
  does, so `CKTEXTURE_RAWDATA` is written instead of being read back as use-global.
- `texture show` calls a texture external only when it embeds no bitmap, and gives the dimensions
  and bits per pixel of a raw texture.
- Morph controllers in the CONTROLLERS format: `nmo_objanim_morph_controller_info()` and
  `nmo_objanim_morph_controller_key()` read the blob (key count, vertex count, has-normals, then a
  time, positions and compressed normals per key); `animation show` and `animation keys` list them.
- Camera: `width` and `height` are `aspect_width` and `aspect_height`; `CK_CAMERA_PROJECTION`
  names the projection (the engine tests the low bit); `entity show` prints the aspect ratio and the
  orthographic zoom. Editing the camera settings of a camera without a CAMERAONLY section now
  writes the section.
- Light: `NMO_LIGHT_FLAG_ACTIVE` and `NMO_LIGHT_FLAG_SPECULAR` name the flag bits; `entity show`
  prints them and the spot cones and falloff instead of the specular and ambient colors, which the
  engine computes at runtime and never stores.
- Layers of version 2 associate `CKPGUID_INT` with their type, as the engine does, and a new layer
  defaults to it.
- `CK_OBJECTANIMATION_TAG0` and `_TAG1` name the two flag bits the corpus sets and the engine
  never tests. The texture header lists the identifiers of the engine and the bitmap data flags
  with their real values.
- Raw bitmaps with compression 1 store each colour plane in Virtools' own DCT codec (not JPEG).
  `nmo_image_decode_dct_plane()` decodes it; `nmo_chunk_read_raw_bitmap()` and `texture extract` use
  it. No file in the corpus has it and the engine's `Save` never writes it.
- `nmo_chunk_write_encoded_bitmap()` and `nmo_chunk_read_encoded_bitmap()` use the layout of
  `CKStateChunk::WriteReaderBitmap` and `ReadReaderBitmap` (kind, extension, reader GUID, image,
  and for a codec without alpha the distinct alpha count with the value or the alpha plane); they
  stored their own layout before.
- A new place starts with priority 20000 and a new grid with the scale (1, 10, 1), as the
  constructors set them.

### Fixed - Differences the second audit found
- New CK3dEntity objects start with an identity matrix and the moveable flags the engine constructor
  sets (0x4000B), and new body parts with joint flags 7; they started zeroed.
- `nmo_character_effective_root_body_part()` gives the root body part the engine works with: the
  stored one, or the character's first child when none is stored.
- A NEWDATA animation keeps its MORPHCOMP and MORPHNORMALS sections independently
  (`morph_comp_*` and `morph_normals_*`; `morph_normals_id` is gone). Both are ignored when there
  are no morph keys, as `Load` does.
- Deleting the owner of shared animation keys moves the keys into the animations that shared them,
  and an animation whose owner is unresolved saves as an empty CONTROLLERS animation of length 100,
  as the engine's reference counted keyframe data behaves.
- The mesh serializer refuses face vertex indices and material groups outside the mesh and channels
  with more texture coordinates than vertices, which the engine reads without a check, and it no
  longer writes an empty material list.
- A sprite's bitmap is modelled as a texture's is: `nmo_bitmap_slots_t` holds the reader, raw and
  obsolete slots, the slot file names and the movie file name, under the identifiers RCKSprite
  passes to `CKBitmapData`. They were five unlabelled raw payloads.
- Importing an OBJ into a mesh keeps the scripts, attributes, priority and visibility of the mesh
  object; it replaced all of its state.
- Loading follows `Load` more closely: a 3D entity ignores the parent, flags and matrix sections
  when it has NDATA, reads a skin's normals as 12 bytes per vertex
  (the count-prefixed variant `normals_have_count` is gone) and writes no mesh section for a curve;
  a material takes longer sections and applies MATDATA3 and then MATDATA5; a curve without its
  sections keeps 100 steps and stays open.
- New 2D entities, sprites and sprite texts start with the constructor flags and source rectangle of
  the engine, and a new object animation is 100 frames long.
- A format 0 layer is written with its square buffer only when it has a grid.

### Fixed - A save keeps what the file held
- A default save used to re-serialize every loaded object through its schema, so anything the schema
  does not model (trailing dwords of a section, sections of another version, the padding Virtools
  leaves behind strings) was lost even for objects nobody touched. A load now remembers a digest of
  each object's state; on save an unchanged object keeps its original chunk (its object ids are
  translated when other objects were deleted or moved), and an edited one is written by its schema
  and then gets back what the file held beyond it: sections the schema does not know, trailing
  dwords, and values the schema normalized that the edit did not touch. The corpus now saves
  byte for byte, padding included. The pieces are `nmo_chunk_digest`, `nmo_chunk_equivalent`,
  `nmo_chunk_translate_ids_with_layout` and `nmo_chunk_merge_residue`.
- The level scene sub-chunk of a CKLevel (a CKScene-format chunk written with a file, so its object
  ids are plain file indices) is read as a scene to find where its ids are; they are then held as
  runtime ids and written as file indices, so the level scene follows the objects when indices
  change (a subset export or a deleted object used to leave stale indices). An object that is gone
  is written as -1.
- A save keeps its fidelity state in step: a chunk the save replaces without committing it (a
  save of a subset, a failed save) no longer leaves the old digest behind, a manager chunk whose
  manager took it at load but writes none now is kept, and pieces of the original data that could
  not be carried over are logged.
- Edited objects keep more of what the file held: section tails survive in chunks that hold
  sub-chunks or manager ids, a light keeps the type byte and diffuse alpha the file holds while the
  field is unchanged, a character keeps a SAVEPARTS section, a midi sound keeps a MIDISOUNDFILE name
  read from a file, a data array column keeps the old time GUID, ParameterIn and ParameterOperation
  keep the type GUID of the file next to the mapped one, and an object animation keeps the four
  floats the engine ignores and its sections before OBJECTHIDDEN. A state the schema refuses to
  write (stricter than the engine's checks) keeps the chunk it was loaded with. A kinematic chain
  reads its first dword as an object reference.
- Following the engine: ParameterIn's second reference of the DEFAULTDATA layout is the shared
  source (they were swapped), legacy building blocks keep their parameter and IO sections, an
  object animation without a keyframe section has length 100, a raw bitmap of any non-zero bit depth
  decodes, the buffered mesh weights form is decided by section size, and object ids and object
  arrays of chunks older than version 4 are read in their old encoding.
- `nmo_murmur3_32` read past the end of its data (the block loop started at the end), so the hashes
  of arrays and strings depended on other memory; it now matches the reference vectors. Object
  diffs print counted arrays, state chunks and opaque pointers by content instead of by address, so
  `diff objects` gives the same output on every run (apart from the JSON timestamp).
- The snapshot bitmap of a parsed interface chunk is written back as the file held it while its
  pixels are unchanged; encoding the pixels again gave a different BMP header, so every parsed
  interface with a snapshot differed from its chunk. All 2066 parsed interfaces of the corpus now
  write back equivalent to their chunk (`test_corpus_chunk_roundtrip`).
- The interface chunk of a behavior that is not a script (a graph below a script) is parsed:
  its root has the header of a sub-behavior (sizes instead of the start position, no snapshot or
  color) and carries graph input/output tables, and a sub-behavior whose id the file no longer has
  may lack its parameter section. All 183 such chunks of the corpus parse and write back
  equivalent (they used to be kept raw), and `nmo_interface_parse_ctx_t` gained `is_script` and
  `is_known` callbacks for it.
- Enum and flags types that the library registers itself now derive from Integer as in the
  engine's type table (the table was skipped for types that already existed), so operation
  signature matching sees an enum pin as an Integer.
- Chunks older than version 4 read the old sub-chunk layout (and newer chunks detect it as the
  engine does). The data section of a file below version 8 starts with the highest file id and
  the object count and is read and written that way; files of version 7 can be loaded.
- File version below 8: the CRC is the Adler32 of the data section as `CKFile` checks it
  (`nmo_file_crc_for_version`, `nmo_file_header_verify_crc`), the manager block is not written
  below version 6. Files below version 7 load since; see "Added - Files of versions 2 to 6".
- Smaller engine differences found by the third audit: a new mesh starts visible with render
  channels, the odd face channel mask word goes to the last face, a controller without keys is
  written as `{type, 1, 0}`, a sprite text load keeps the ratio offset flag of the file, sound
  sections accept trailing dwords and a wave file name is written whole, a texture without a packed
  state block defaults to global save options, replacing a bitmap replaces the whole image, a
  layer edit is written in a newer layout when the loaded one cannot hold it, a character reads its
  four references whatever the count says, message type names may be null, and the behavior array
  flags follow the arrays.
- The 3D entity z-order and the entity matrix of a legacy curve point are kept as stored; the values
  the engine uses come from `nmo_3dentity_effective_z_order` and `nmo_curvepoint_get_position`.

### Fixed - Rolling back an edit restores the interface of a behavior
- The snapshot a script edit takes of a behavior copied the struct, which shares the `interface_data`
  pointer, so changes made to the editor layout in place survived `nmo_script_edit_rollback` while the graph
  arrays came back. After `remove_node` and the canonicalize policy the interface held one sub less than the
  graph and a rollback left it that way (`rollback_restores_the_interface_the_policy_canonicalized`). The
  snapshot now deep-copies the interface data (`nmo_interface_data_copy`, moved to the format layer and
  checked against all 2,304 interfaces of the corpus) into the journal and a rollback copies it back.
- `nmo_interface_graph_io_set_array` takes the matching tag array and clears it. It used to leave the tags
  of the old ports behind the new array, so a longer port list made the writer read tags past the end. The
  interface data copy accepts ports without tags.
- `nmo_script_edit_open_interface` and `nmo_script_edit_interface_changed` are the gateway for in-place edits
  of the editor layout, and every `nmo behavior interface` command runs inside a script edit transaction. The
  commands used to change the layout first and open a separate edit only to mark it, so a failed or dry-run
  command could not be undone.

### Fixed - Copying a behavior dropped its runtime flags
- The copy hook of a behavior did not carry `runtime_flags` (active, executed last frame, activate or reset
  next frame), so a copied behavior was saved with those bits cleared and did not equal its original. It was
  found by `test_corpus_state_copy`, which copies the state of every object of the corpus into a zeroed and a
  created state and checks validate, equals, hash and the serialized dwords of the copy, and destroys the
  copy before the original so shared memory shows under the sanitizers. 2,723 behaviors of the corpus were
  affected.

### Fixed - The object name index kept freed names as keys
- An entry of the name index (`nmo_object_index_t`) used the name storage of the first object with that
  name as its key. When that object was taken out of the repository, deleted or renamed while another
  object still had the name, the key pointed at freed memory, so the next lookup of the name read freed
  memory or missed the entry. Each entry now keeps its own copy of the name. Virtools files often give
  several objects the same name, so deleting or renaming objects of a session with an object index hit it.

### Fixed - The examples build and run
- `simple_save`, `file_converter` and `custom_manager` used the session functions that `nmo.h` no
  longer declares and did not compile; they use the document API now. `simple_save` creates a camera
  through a workspace edit before it saves, since an empty document cannot be saved.
  `custom_manager` destroyed the manager it had handed to the manager registry, which destroys it
  again with the context. `file_converter --validate` no longer turns on the plugin dependency check,
  which fails whenever the context does not know the plugins of the file; `--check-dependencies`
  does that.
- `object_type_usage` and `type_system_example` were not in `examples/CMakeLists.txt`. They are built
  now, with the current GUID and state names; `type_system_example.c` had a copy of an example for
  the removed type system v2 prototype appended to it, which is gone.
- With `NMO_BUILD_EXAMPLES` and `NMO_BUILD_TESTS` on, CTest runs the examples that need no sample file
  (save, convert, load and inspect a file, and the registration examples). The sanitizer job of CI
  builds and runs them.

### Fixed - Malformed and older input (October)
- A SpriteText reads its font fields in the engine's order and is saved through its 2D entity
  base. Legacy BodyPart joint flags are read as integers and decoded as the engine decodes them.
  An empty Morph controller is written with its whole header.
- Chunks:
  - Write and clone state is reset completely.
  - Legacy chunks keep their 16-bit data and chunk version fields.
  - Only a sub-chunk file flag of 1 means the parent's file; other values are written back as 0.
  - `nmo_chunk_read_string_checked()` accepts a string that ends before its declared payload, as
    `CKStateChunk` reads it.
- Files:
  - A data section whose packed size equals its unpacked size is still unpacked when the write
    mode says it is compressed, and falls back to the raw bytes as CKFile does.
  - Legacy object entries honor their decompression capacity, and malformed ones are refused.
  - Header1 fields and section sizes are checked as signed values.
  - The extents of sections and included files are checked before anything is allocated for
    them, and a save refuses included payloads and section sizes the format cannot encode.
  - The deserializer no longer reads its IO after closing it.
- Schemas:
  - Animation controller records and legacy morph vertex arrays are validated.
  - Partial legacy key arrays and material colors are completed with constructor defaults.
  - Legacy material colors are quantized by truncation, as `RCKMaterial::Save` does.
  - A light's ambient alpha defaults to 1.
  - Mesh face mask prefixes are kept, and mesh normals stay finite at any geometry scale.
  - Bitmap records and channels are bounded by their sections, and a texture with invalid
    reader dimensions is refused on save.
  - Layer cells are fitted to the grid's dimensions on load, save and copy.
  - `CKBeObject` reads only the first dword of an older initial value's data section, as
    `CKBeObject::Load` does.
- Runtime:
  - An object's hierarchy links are removed before the object is destroyed.
  - Animation edits are published only after their payloads are ready, and their record arrays
    are bounded.
  - Save statistics count every committed byte.
  - An object added with its own id moves the repository's next runtime id past it.
- Saves:
  - An object that repeats an earlier object's file id is loaded without it, with a warning, and
    gets a new id on save; before, the save failed with "Out of memory".
  - An object with no data and no schema is saved with an empty chunk instead of failing.

### Tests
- Six corpus tests (`test_corpus_semantics_{geometry,media,scene,behavior}` and the earlier
  `test_corpus_invariants`) check about 300 relationships the engine guarantees between decoded
  values; each invariant must be checked at least once, and mutating a read in a scratch copy of
  the schema makes them fail.
- `test_corpus_chunk_roundtrip` checks every object chunk of the corpus. It compares against a
  second load of the original file that is never saved. It tolerates only the uninitialised
  padding bytes Virtools leaves behind strings and buffers.
- The corpus directory walk moved into the test framework (`test_corpus_walk`).
- `test_generated_chunk_roundtrip` runs the same checks on files the library generates, so CI covers
  them without the Virtools samples: one object of every class, a project-authored level with a script,
  and copies of the first with data the schemas do not model (a trailing dword, a section nobody knows).
  It checks the round trip, a default save byte for byte, deleting an object, and that editing one object
  keeps that data and changes nothing else. The comparison moved to `chunk_roundtrip_check.h`; the deletion
  check now also compares what every object points at, by class and name, which the corpus test passed
  even when a moved object's index was left stale (skipping the id translation is caught now).
- `test_corpus_chunk_roundtrip` also saves the corpus with the default options and requires every
  chunk to come back byte for byte, and deletes an object to check that the others keep their data.
  `test_fidelity_save` edits a material that carries an extra dword and checks the dword survives.
- Three interface chunk tests did not clear their parse context, so the `is_script` and `is_known`
  callbacks were read from the stack. The Linux CI build crashed on it; macOS happened to hand out
  zeros. They clear the context now.
- The corpus tests no longer link `m` by name (Windows has no such library); `nmo` already links it
  where it exists.
- The level scene probe allocates its scene state from the arena. GCC on MinGW reported a false
  array-bounds error for the stack object.
- CI has a `ubuntu-clang-pattern-init` job that builds with `-ftrivial-auto-var-init=pattern` and
  runs the suite, so a struct used without being cleared fails on every platform. A local scan
  with the same flag, heap scribbling and the clang static analyzer found no other case, and the
  CLI output over the corpus is identical with and without the flag.
- CI also has a `ubuntu-clang-msan` job (MemorySanitizer with origin tracking). It found that the type
  registry left `element_size` unwritten in field definitions it builds in the arena
  (`nmo_type_registry_add_field`, `nmo_type_registry_register_struct_string`), which
  `register_struct` and `finalize_struct` then read. Both clear the definition now. The corpus is not
  in CI, so this job runs the tests that need no corpus files.
- Tests no longer write into the source tree. The framework creates a scratch directory in the build
  tree (`NMO_TEST_SCRATCH_DIR`, `<build>/tests/scratch`, with `NMO_TEST_SCRATCH_FILE(name)`), and the
  tests that wrote elsewhere use it: `test_io_mmap` wrote into `data/`, and `test_behavior_execute`,
  `test_load_options` and `test_virtools_types`, which run with the source root as their working
  directory, wrote there (`test_behavior_execute` left six `.cmo` files behind on every run).
- Six tests named their samples relative to the working directory, which is the build directory under
  CTest, so they never found them: `test_bulk_destroy`, `test_strict_load` and four cases of
  `test_interface_chunk` skipped even with the corpus present, and `test_file_roundtrip` and
  `test_mmap_load` printed "skipped" and returned 0, so CTest counted them as passed. They use
  `NMO_TEST_DATA_FILE()` and `TEST_REQUIRE_FIXTURE()`, a sample that does not load fails the case, and
  the two integration tests load samples that exist (the Nop files, and the two uncompressed samples for
  the mmap path). Running them found the name index bug above.
- 75 engine test programs (`test_engine_*`) build graphs through script edits, check blocks
  against their DLLs, and in many cases also check loaded and copied graphs.
  `test_engine_replay` checks that replays are deterministic. `test_engine_operation_functions`
  asks the engine for each of the 428 operation functions.
- `test_render_soft` drives the software backend. It is built a second time as
  `test_render_gpu`, which skips when there is no GPU device.
- New tests: `test_script_model`, `test_export_gltf`, `test_document_objects`,
  `test_physics_ivp` (with libivp), `test_cli_behavior_run`, `test_cli_utf8_paths`,
  `test_behavior_delete` (link endpoints when graphs, IOs or links are deleted),
  `test_ballance_tools` and `test_python_binding`.
- `tests/fuzz` holds libFuzzer harnesses: `fuzz_load`, `fuzz_roundtrip`, `fuzz_chunk` and
  `fuzz_obj`. Every build links them with a replay main, and CTest runs them over the seeds that
  `fuzz_seeds` generates and the inputs under `tests/fuzz/regressions/`.
  `-DNMO_BUILD_FUZZERS=ON` links them with libFuzzer, under ASan and UBSan.
- Each test binary changes to its CTest working directory first (CMake 3.28 or later), so a test
  run by hand no longer writes into the directory it was started from.
- The tree builds clean under GCC `-Wpedantic` (no compound literals in static tables, no
  `strdup` or `strnlen` under `-std=c17`) and under MSVC `/W4 /WX` and MinGW (explicit narrowing,
  initialized locals, no names that `windows.h` or Winsock define). The release package's
  consumer build no longer receives libnmo's `-DNMO_*` options.
- `test_engine_camera_orbit` clears the filter quad it reads, which GCC 13 reported as maybe used
  uninitialized in optimized builds.

## [0.2.0] - 2026-07-14

### Added
- Lossless `nmo_ref_t` references with explicit resolved, unresolved, ambiguous,
  class-mismatch, and null states.
- Caller-owned load diagnostics and strict end-of-scan validation for recoverable
  schema failures.
- Explicit invalid-reference normalization for save-as workflows.
- Sectioned InterfaceChunk support for local/shared parameter sections and both
  graph mapping section pairs, including raw mapping tags.

### Changed
- All 43 built-in schema implementations propagate chunk read, skip, and write
  failures; a source audit test prevents ignored results from returning.
- Failed schema state is discarded while its original chunk remains available
  for an unchanged save.
- Unresolved IDs are preserved through legacy schema load/save paths instead of
  being silently encoded as null references.
- Grid layer ID/chunk lanes are represented as atomic `nmo_grid_layer_t` records.
- Behavior graph traversal detects cycles, and Behavior index rebuilds release
  their previous slot storage.

### Fixed
- Negative and impossible sequence/manager counts are rejected before allocation.
- Behavior dependency remapping no longer compacts serialized lanes.
- Sectioned InterfaceChunk writing preserves absent versus present-empty sections.

The entries below were recorded as unreleased work after 1.4.0 of the earlier numbering and
shipped in 0.2.0.

### Added - Phase 8: Round-Trip Framework
- DOM comparison API (`nmo_comparison.h`): diff two loaded sessions at the object
  level; used by round-trip integration tests
- Round-trip test framework: loads a file, saves it to a memory buffer, reloads
  from buffer, and runs DOM comparison
- IntList auditor: debug-mode verifier that records every `StartIntList` write and
  asserts the correct count on `StopIntList`

### Added - Phase 8: Dual-Track IO and Reserve-and-Patch
- Dual-track IO: automatically selects mmap (zero-copy) or buffered file IO based
  on file size and OS capabilities
- Reserve-and-patch pattern: `nmo_chunk_reserve_dword()` writes a placeholder and
  `nmo_chunk_patch_dword()` fills in the real value after the size is known
- Transactional write (`nmo_txn`): platform-specific atomic-commit helpers
  (POSIX `fsync` / Windows `FlushFileBuffers`)

### Added - Phase 7: Save Pipeline and Core Infrastructure
- Two-phase commit save pipeline:
  - Phase 1 (Layout and Serialize): all objects serialized into memory chunks;
    ID mapping computed; shadow blobs restored
  - Phase 2 (Pack and Commit): file header written; optional zlib compression;
    CRC-32 appended; atomic fsync
- Chunk writer version context stack: 16-level nesting; parent version propagated
  automatically on push/pop
- ID sanitizer (`nmo_id_sanitizer_t`): strips `0x800000` reference marker,
  handles negative external-reference IDs, maintains bidirectional
  file-index <-> runtime-ID mapping; 6 unit tests
- Shadow storage (`nmo_shadow_storage_t`): retains included-files blob and raw
  chunk tail bytes so unknown data survives round-trips; 10 unit tests

### Changed
- Object layer: all 23 CK class schemas + 2 manager schemas migrated to
  explicit vtable dispatch.  No legacy bridge macros remain.
  `RuntimeFallback = none` for all registered types.
- Test count reached 102/102 (up from 88 at 1.4.0)

---

## [1.4.0] - 2025-12-20 - Phase 6 Completion (Type System)

### Added - Type System
- Type registry (`include/type/nmo_type_system.h`):
  - GUID-first type identification with O(1) hash lookups
  - Support for primitives, enums, flags, structs, and manager types
  - Type inheritance via parent GUID chaining
  - UI visibility flags and type categories
  - Arena-based allocation; slot recycling; Tortoise-Hare cycle detection
- Enum/flags registration:
  - `nmo_type_registry_register_enum()` -- named value enumerations
  - `nmo_type_registry_register_flags()` -- bitfield flag types
  - Value-to-name and name-to-value conversion APIs
  - Combined flags string (e.g. `FLAG_A|FLAG_B`)
- Operation registry (`include/type/nmo_operations.h`):
  - 4D dispatch tree: Operation -> P1 type -> P2 type -> result type
  - 50+ builtin operations: arithmetic, logic, bitwise, trig, vector
- String conversion (`include/type/nmo_type_string.h`):
  - `nmo_type_to_string()` / `nmo_type_from_string()` generic conversion
  - Built-in formatters for primitives, vectors, colors
- Manager type descriptors:
  - `nmo_manager_type_descriptor_t` for custom manager serialization
  - Serialize/deserialize callbacks integrated with the chunk API
- Reflection (`include/type/nmo_reflection.h`): struct field introspection

### Added - Object Layer (Phase 6.1)
- Object index system (`include/object/nmo_object_index.h`):
  - O(1) lookup by class ID, name, or GUID (incremental, add/remove)
  - Index rebuild and statistics APIs
- Object repository (`include/object/nmo_object_repository.h`):
  - Dual-index: `nmo_indexed_map_t` + name hash table
  - Move-semantics `add` (sets `*obj_ref = NULL` on success)
  - Runtime ID allocation with wraparound

### Added - Extension Layer
- Extension registry (`include/extension/nmo_extension_registry.h`):
  owns all plugins; supports static and DLL-based registration
- Extension host ABI (`include/extension/nmo_extension_host.h`)
- Extension diagnostics (`include/extension/nmo_extension_diagnostics.h`)
- Extension loader (`include/extension/nmo_extension_loader.h`):
  loads `.dll`/`.so` plugins; enforces unregister-before-unload rule

### Changed
- `nmo_context_t` now uses `nmo_type_registry_t` internally
- Deprecated `nmo_schema_registry_t` (Builder-pattern API); see MIGRATION_GUIDE_V2.md

### Fixed
- Context initialization: type registry properly created in `nmo_context_create()`
- Removed tests for non-existent data files (`Empty.cmo`, `Empty.vmo`)

### Tests
- 88/88 tests passing at release time

---

## [1.3.1] - 2025-12-05 - Bug Fixes and Streaming IO

### Fixed
- vtable write functions missing `arena` parameter (P0 issue):
  - Added `arena` to all 23 vtable write function signatures
  - Removed 4 NULL-arena workarounds in mesh, light, camera, 3d-entity schemas
  - Updated `nmo_schema_write_struct()` to accept the arena parameter

### Added
- Session-level chunk pool wiring: chunks allocated during load reuse
  `nmo_chunk_pool_t`, improving memory locality
- `nmo_data_section_parse()` accepts an optional chunk pool parameter
- Chunk compression APIs: `nmo_chunk_compress()`,
  `nmo_chunk_compress_if_beneficial()`, `nmo_chunk_decompress()`
  (replace older pack/unpack helpers; backward compatible)
- Streaming IO subsystem (`include/io/nmo_io_stream.h`): incremental
  reader/writer for large data sections; configurable buffer sizes;
  transparent (de)compression; streaming writer patches file header on finalize
- `nmo_string_t` -- dynamic string container + `nmo_string_view_t` helpers
  providing XString-compatible behaviors (assign, append/insert, replace,
  search, case conversion, printf-style formatting, numeric conversions)

### Tests
- `test_data_roundtrip`: added `parse_with_chunk_pool` case
- `test_chunk_api`: extended with compression API coverage
- `test_stream_io`: round-trip streaming save/load (compressed and uncompressed)
- `test_string`: full string API coverage

---

## [1.3.0] - 2025-11-12 - Utility Refactoring and Enhanced Chunk Features

### Added - Core Utility Library
- `nmo_utils.h` -- unified utility library:
  - Alignment: `nmo_align_dword()`, `nmo_align()`, `nmo_bytes_to_dwords()`
  - Byte order: `nmo_bswap16/32/64()`, `nmo_le*toh()`, `nmo_htole*()`
  - Little-endian read/write: `nmo_read_u*_le()`, `nmo_write_u*_le()`
  - Min/max/clamp: `NMO_MIN`, `NMO_MAX`, `nmo_clamp_*()`
  - Buffer bounds: `nmo_check_buffer_bounds()`, `NMO_CHECK_BUFFER_SIZE`

### Added - Enhanced Chunk Features
- True 16-bit endian conversion (real byte swap, not just aliases):
  - `nmo_chunk_parser_read_array_lendian16()` with real word swap
  - `nmo_chunk_writer_write_array_lendian16()` with real word swap
- Complete math type read/write (Vector2, Vector3, Vector4, Matrix4x4,
  Quaternion, Color) -- all verified with round-trip tests
- Deep chunk cloning in `nmo_chunk_clone()`: recursive sub-chunk copy,
  independent data/ID/manager buffer copies
- `nmo_chunk_parser_seek_identifier_with_size()`: returns size until next
  identifier (matches `CKStateChunk::SeekIdentifierAndReturnSize()`)

### Changed
- Refactored 7+ source files to use `nmo_utils.h` instead of local duplicates
- Simplified `chunk_internal.h` to a thin wrapper

### Tests
- `tests/unit/test_chunk_advanced.c`: 9/9 tests passing

---

## [1.2.0] - 2025-11-12 - Phase 5: Object Indexing and Performance

### Added - Object Indexing System
- `include/object/nmo_object_index.h`: class-ID, name, and GUID indexes for
  O(1) lookup; incremental add/remove; index rebuild; statistics API

### Added - Hash Table and Arena Enhancements
- `nmo_hash_table_reserve()` / `nmo_hash_table_get_capacity()` for
  pre-allocation; power-of-2 capacity rounding
- `nmo_arena_config_t` + `nmo_arena_create_ex()`: configurable block size,
  growth factor, alignment
- `nmo_arena_reserve()` for bulk pre-allocation

### Performance
- Object lookup by class:  50-100x faster (O(n) -> O(1))
- Object lookup by name:   100-200x faster (O(n) -> O(1))
- Object lookup by GUID:   50-150x faster (O(n) -> O(1))
- Arena allocation:        5-10x faster
- Hash table bulk insert:  30-50% faster with reserve
- Memory overhead:         20-30% for 50-200x performance gain

### Tests
- 7/7 unit tests passing

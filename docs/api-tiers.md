# Public API Tiers

Every public header in `include/` declares which tier its API families belong
to. The tier tells a caller how much the API is expected to change and whether
it is suitable for long-lived code or language bindings.

The tiers are defined in `include/nmo_types.h`:

| Tier | Enum | Intended callers |
| --- | --- | --- |
| 1 | `NMO_API_TIER_STABLE_CONSUMER` | Applications, scripts, and language bindings |
| 2 | `NMO_API_TIER_ADVANCED_C` | C tooling that orchestrates lower-level machinery |
| 3 | `NMO_API_TIER_PUBLIC_PROTOCOL` | Code that must match the Virtools file format or the plugin ABI |

## Stability promises

libnmo follows [Semantic Versioning](https://semver.org/spec/v2.0.0.html).
While the version is below 1.0, any release may contain breaking changes, but
the tiers decide how those changes are handled.

### Tier 1: stable consumer

- Changes should add things, not break them: new functions, new struct members
  at the end, or new enum values.
- Renames, removals, and signature changes go through a deprecation period,
  get a `CHANGELOG.md` entry, and come with a migration note in `docs/`.
- From 1.0 onward, source-incompatible changes are made only in a major
  release.
- Callers allocate view structs and the library fills them in, so adding a
  member changes the ABI. Rebuild against the new headers when upgrading.
- Lua bindings (`nmo.*` modules) are part of this tier. The Lua table pushers
  in `src/lua/lua_pushers_generated.c` are generated from Tier 1 headers, so a
  view struct change is also a Lua-visible change.

### Tier 2: advanced C

- Public so that the CLI and other C tooling can drive indexes, registries,
  and worlds directly. The load and save pipelines and the runtime kernel are
  internal to the document layer and have no public header.
- May change in any minor release. Breaking changes are listed in
  `CHANGELOG.md`, but no deprecation period is guaranteed.
- Not intended for bindings. Prefer a Tier 1 entry point where one exists.

### Tier 3: public protocol

- Exposes the on-disk format (chunk layouts, object layouts, InterfaceChunk
  sections), type-system and reflection authoring, and the extension plugin ABI.
- Changes follow format fidelity: if a real Virtools file needs different
  handling, this layer changes to match, even in a patch release.
- The extension ABI is versioned separately. The host loads only plugins built
  for exactly `NMO_EXTENSION_ABI_VERSION` (`include/extension/nmo_extension_abi.h`),
  and any ABI change bumps that number.

## How tiers are declared

Each header defines a header kind and one tier macro per API family:

```c
#define NMO_DOCUMENT_EDIT_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_DOCUMENT_EDIT_API_TIER NMO_API_TIER_STABLE_CONSUMER
```

Header kinds:

- `NMO_PUBLIC_HEADER_KIND_SINGLE_TIER`: every family in the header has the same
  tier.
- `NMO_PUBLIC_HEADER_KIND_MIXED_TIER`: the header holds families of different
  tiers. For example, `object/nmo_context.h` has Tier 1 lifecycle functions
  and Tier 2 registry access.
- `NMO_PUBLIC_HEADER_KIND_EXCLUDED`: public, but deliberately outside consumer and binding
  scope. Two groups use this kind:
  - Block-pack and manager SDK headers under `include/engine/sdk/`
    (`engine/sdk/nmo_engine_block.h`, `engine/sdk/nmo_engine_manager_sdk.h`, and the typed
    engine-domain SDK headers), which `tests/layering_audit.cmake` restricts to
    `src/engine/`, `src/bb/`, and `src/ck2_bridge/`.
  - Cross-layer internal C headers promoted out of private `src/` directories so higher C
    layers compile without cross-layer relative `src/` includes (`platform/nmo_platform.h`,
    `platform/nmo_threads.h`, `core/nmo_allocator_util.h`, `core/nmo_rotation.h`,
    `io/nmo_artifact_fs.h`, `type/nmo_builtin_operations.h`, `type/nmo_parameter_math.h`,
    `type/nmo_scalar_words.h`, `region/nmo_memory_region_checkpoint.h`).

`tests/unit/test_public_api_smoke.c` and, for the engine's headers,
`tests/unit/test_engine_headers_standalone.c` check these declarations, so a tier
change fails the test until someone updates it on purpose.

To list the current assignments:

```bash
grep -rn '_API_TIER NMO_API_TIER_' include
```

## Tier 1 headers

| Header | Families |
| --- | --- |
| `object/nmo_context.h` | context lifecycle |
| `document/nmo_document.h` | document lifecycle (create, clone, retain, release, read) |
| `document/nmo_document_edit.h` | edit transactions, file info and included-file edits |
| `document/nmo_document_load.h` | load workflow |
| `document/nmo_document_save.h` | save workflow |
| `document/nmo_document_objects.h` | object walk and JSON |
| `document/nmo_document_export.h` | document export |
| `document/nmo_document_stats.h` | file statistics |
| `object/nmo_object_repository.h` | object identity |
| `type/nmo_type_query.h` | scalar type lookup |
| `type/nmo_type_view.h` | type metadata views |
| `format/nmo_interface_view.h` | interface view read |
| `behavior/nmo_behavior_query.h` | behavior and script queries |
| `behavior/nmo_behavior_view.h` | behavior view read |
| `edit/nmo_behavior_edit.h` | behavior edit |
| `edit/nmo_behavior_execute.h` | edit-plan execution pipeline |
| `edit/nmo_script_edit.h` | script edit transactions |
| `document/nmo_behavior_link_edit.h` | link and interface edit primitives |
| `lua/nmo_lua_runtime.h` | Lua runtime |
| `lua/nmo_lua_module.h` | Lua module registration |
| `lua/nmo_lua_bindings.h` | Lua bindings |
| `lua/nmo_lua_handles.h` | Lua handles |
| `lua/nmo_lua_behavior.h` | Lua runtime of a behavior execution |

Any non-excluded header not listed here is Tier 2 or Tier 3 (headers marked
`NMO_PUBLIC_HEADER_KIND_EXCLUDED` are outside consumer tier scope; see above).
Check its `_PUBLIC_HEADER_KIND` and `_API_TIER` macros.

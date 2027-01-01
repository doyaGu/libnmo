# Agent Instructions

## Git Workflow

- Do not use git worktrees in this repository unless the user explicitly re-authorizes them for the current task.
- Work in the current checkout by default.
- Stage exact files or hunks only. Do not broad-stage the repository.
- Do not stage or commit documentation files unless the user explicitly requests documentation changes.

## Building

- Build out-of-tree only: configure and build in a directory outside the repository (a sibling directory, OS temporary directory, or RAM disk), never inside the repository itself.
- Never compile a single file directly in the repository root (or any other repository directory) for a quick check, even though `.o`/`.obj`/etc. are gitignored — it still litters the working tree for every other session and for the user. Use an out-of-tree build, or compile into a scratch directory, instead.
- Reuse a fixed out-of-tree Ninja build directory per configuration (for example `<temp>/libnmo-build/<config>` — `/tmp/libnmo-build/<config>` on POSIX or `%TEMP%\libnmo-build\<config>` on Windows — with configs such as `debug-asan` and `release`) so incremental builds only recompile modified files instead of creating fresh per-step trees. `NMO_USE_CCACHE=ON` enables `ccache` automatically when installed.
- Configure C/C++ unit-test and ASan builds with `-DNMO_BUILD_SHARED=ON` by default so test binaries link against one shared library instead of duplicating static archives. Use static builds (`-DNMO_BUILD_SHARED=OFF`, in a dedicated fixed tree with targeted `--target ...` builds) only when a configuration specifically requires them (Emscripten/WASM, release packages, or static release benchmarks).

### C/C++ Builds (SSD Wear Protection)

When an in-memory build volume is mounted and writable (for example `/Volumes/RamBuild` on macOS — a 10 GiB APFS RAM disk managed by `rambuild` — or a writable `tmpfs` / RAM disk on Linux or Windows):

- Place CMake/Ninja/ASan build trees on the RAM disk (such as `/Volumes/RamBuild/libnmo-<config>` on macOS) and reuse existing build directories for incremental builds; fall back to the OS temporary or sibling out-of-tree directory only when no RAM disk is mounted or space is tight.
- Enable compiler caching (`-DNMO_USE_CCACHE=ON`, letting `CMakeLists.txt` detect `ccache` with sandbox fallback; only set explicit `-DCMAKE_C_COMPILER_LAUNCHER=... -DCMAKE_CXX_COMPILER_LAUNCHER=...` for `sccache` or custom wrappers), and prefer shared libraries (`-DNMO_BUILD_SHARED=ON`) for Debug/ASan test suites to stay within bounded RAM disk budgets (such as 10 GiB).
- Remove superseded build subdirectories on the RAM disk once a verification round finishes; when using `rambuild` on macOS, run `rambuild reset` between heavy runs (only when no sibling build trees on `/Volumes/RamBuild` are active) to return freed RAM pages to the OS.

## Engine and Block Packs

The behavior engine and the building blocks are projects of their own, built on libnmo and checked out beside it: `../libnmo-engine` and `../libnmo-bb`. Each has its own `AGENTS.md`; the rules for runtime checkpoints and the simulation pool are in libnmo-engine's, and the checkpoint validation scripts and budgets in libnmo-bb's.

- Nothing in libnmo includes an engine or block pack header, calls their functions or tests their build macros.
- After changing a public header, `src/platform/platform.h`, the CLI library, the test framework or the CMake package, build and test both projects against this checkout (they use `../libnmo` by default).
- Commit in the order libnmo, libnmo-engine, libnmo-bb. Move `LIBNMO_REVISION` and `LIBNMO_ENGINE_REVISION` in the commits that need the newer revision.
- `nmo behavior run` is implemented in libnmo-bb (`run/`). Its options are in libnmo's command table (`cli/nmo_command_registry.c`), so add a new option here first and regenerate the completions.

## Commit Messages

- Use the repository's existing imperative subject style.
- Start the subject with a capitalized verb.
- Do not use Conventional Commit prefixes or scopes.
- Avoid subjects like `feat: ...`, `fix: ...`, `tests: ...`, `type: ...`, `docs: ...`, or `extension: ...`.
- Good examples:
  - `Add write semantic probe`
  - `Assert CLI write command semantics`
  - `Tighten default vtable provenance`
- Keep commits fine-grained when the user asks for incremental commits.

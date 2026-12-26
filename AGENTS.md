# Agent Instructions

## Git Workflow

- Do not use git worktrees in this repository unless the user explicitly re-authorizes them for the current task.
- Work in the current checkout by default.
- Stage exact files or hunks only. Do not broad-stage the repository.
- Do not stage or commit documentation files unless the user explicitly requests documentation changes.

## Building

- Build out-of-tree only: configure and build in a directory outside the repository (a sibling directory, OS temporary directory, or RAM disk), never inside the repository itself.
- Never compile a single file directly in the repository root (or any other repository directory) for a quick check, even though `.o`/`.obj`/etc. are gitignored — it still litters the working tree for every other session and for the user. Use an out-of-tree build, or compile into a scratch directory, instead.
- Reuse a fixed out-of-tree Ninja build directory per configuration (for example `<temp>/libnmo-build/<config>` — `/tmp/libnmo-build/<config>` on POSIX or `%TEMP%\libnmo-build\<config>` on Windows — with configs such as `debug-asan`, `release`, `checkpoints`, `no-engine`) so incremental builds only recompile modified files instead of creating fresh per-step trees. `NMO_USE_CCACHE=ON` enables `ccache` automatically when installed.
- Configure C/C++ unit-test and ASan builds with `-DNMO_BUILD_SHARED=ON` by default so test binaries link against one shared library instead of duplicating static archives. Use static builds (`-DNMO_BUILD_SHARED=OFF`, in a dedicated fixed tree with targeted `--target ...` builds) only when a configuration specifically requires them (`test_player_render_size`, `test_engine_static_core_only`, `test_engine_static_terratools`, `test_engine_headers_standalone`, `behavior_kernel_libnmo_probe` / `test_missing_scalar_sources` / `test_scalar_reads_*`, Emscripten/WASM, or static release/checkpoint benchmarks).

### C/C++ Builds (SSD Wear Protection)

When an in-memory build volume is mounted and writable (for example `/Volumes/RamBuild` on macOS — a 10 GiB APFS RAM disk managed by `rambuild` — or a writable `tmpfs` / RAM disk on Linux or Windows):

- Place CMake/Ninja/ASan build trees on the RAM disk (such as `/Volumes/RamBuild/libnmo-<config>` on macOS) and reuse existing build directories for incremental builds; fall back to the OS temporary or sibling out-of-tree directory only when no RAM disk is mounted or space is tight.
- Enable compiler caching (`-DNMO_USE_CCACHE=ON`, letting `CMakeLists.txt` detect `ccache` with sandbox fallback; only set explicit `-DCMAKE_C_COMPILER_LAUNCHER=... -DCMAKE_CXX_COMPILER_LAUNCHER=...` for `sccache` or custom wrappers), and prefer shared libraries (`-DNMO_BUILD_SHARED=ON`) for Debug/ASan test suites to stay within bounded RAM disk budgets (such as 10 GiB).
- Remove superseded build subdirectories on the RAM disk once a verification round finishes; when using `rambuild` on macOS, run `rambuild reset` between heavy runs (only when no sibling build trees on `/Volumes/RamBuild` are active) to return freed RAM pages to the OS.

## Runtime Checkpoints and Simulation Pool

Apply these rules to cross-frame state in the engine, building blocks, IVP adapter and host, and to page tracking, pool scheduling and Ballance control. Preserve the [controlled-run protocol](docs/cli-reference.md#controlled-runs). Before switching the default solver backend, check the platform and end-to-end gates in `docs/plans/2026-11-27-runtime-checkpoint-and-sim-pool.md`.

- Give each new mutable field that can affect a later frame a rollback owner. Use the libnmo engine region, libivp's native `ivp_memory_region_t`, or explicitly captured host state. Cover queue order, object IDs, RNG, steering, early stops and branch-local file effects. Pin shared immutable resources for as long as a world or snapshot can read them. Test a branch that changes the field, then restore and observe its effect on a later frame.
- Capture and restore on the world's owning thread after frame callbacks finish. Validate the world, region ID, root and image watermark and prepare all buffers before writing live state. A rejected image must leave the original bytes, watermark and subsequent trajectory unchanged. To move work between workers, replay the recorded inputs against the receiving world's own root or verified ancestor. Raw images contain world-local pointers.
- Use libivp's checked image interfaces. Export and rejected import preserve ASan poisoning. A successful import unpoisons `[base, base + max(old_top, image_size))` before copying the image. When changing these interfaces, exercise large → small → large sibling restores and rejected imports in libivp's standalone ASan tests. Exclude PSI scratch only after proving that no borrow survives the boundary and every later read follows an overwrite.
- Keep the search parent and its ordered commands independent of the sector root used to encode deltas. Use a saved image as the exact restore source only while live bytes still match it. Invalidate that assumption even for commands that mutate without advancing a frame. Exercise writes to a previously untouched page and the portable restore path when changing page tracking.
- Keep published nodes immutable. `advance` publishes a child on success. `probe` and failed batches discard speculative state and file writes. Retire the worker if rollback fails. Cloned handles release independently. Retain the inputs and baselines needed by descendants and accepted jobs through completion or cancellation. Preserve request IDs, stale-handle errors and ordered shutdown in `--control --pool 1`, alongside the existing single-stream control interface.
- When changing scheduling or candidate merging, run the same search with fixed inputs, seed and candidate order. Force different job completion orders and compare the candidates retained and pruned at each round, their parent edges and the independently replayed final route. The fixed-node corpus covers an already selected tree.

### Checkpoint validation

The scripts below live in `apps/ballance/scripts/`, the checkpoint harness that stays in libnmo; the Ballance map toolchain is the separate [BallanceToolkit](https://github.com/doyaGu/BallanceToolkit) repository. Pass `--nmo` the checkpoint-enabled CLI and `--game` the Ballance installation. Give each benchmark its own `--output` path.

- For behavior changes, run `ballance_verify_checkpoints.py --probe-replay` to exercise checkpoint probes against independent runs on the same platform and check the parent continuation. The default invocation only replays the short Level 1 trace on the ordinary backend. Exercise checkpoint-disabled, Web and no-IVP configurations affected by changes to shared code or build guards.
- For bitwise fixture comparisons, match the macOS arm64 Release and IVP arithmetic settings in `apps/ballance/tests/fixtures/checkpoint/manifest.json`. Use `--region` for the short trace, add `--evidence pre-M1-evidence.zip` for the full Level 1/6 traces, and use `--region --nodes probe --probe-reference "$LEGACY_NMO"` for the POSIX fork comparison. Investigate the first differing frame, entity and field before updating a reference.
- For storage or restore changes, use the matching Release build. Run `ballance_benchmark_nodes.py --root-limit-us 500 --require-budget` on macOS single-stream sector-root runs (keeping the child restore limit at `200 µs`; use default 0.2 ms elsewhere) for full-byte and next-frame checks and `ballance_benchmark_pool.py --suite inventory --require-budget` for pool timings. Keep all 549 Level 1/6 children and 30 shuffled restores each (16,470 total). Start the timed shuffle at the saved sector root. Keep consecutive nodes distinct across rounds. Time each full-edge probe before the first capture of that child, including the first edge of each sector. Time the one-frame rollback separately. Report median, P95, maximum and every miss against 200,000 B per child and 0.2 ms per complete restore (or 0.5 ms macOS single-stream sector root). Node size passes only with zero misses. After a timing miss, `--require-budget` measures that sector once more from a new process, and the gate fails when the same node misses the same metric again. Report the misses that did not repeat as well. Keep the original samples when rerunning an outlier.
- For pool memory changes, run `ballance_benchmark_pool.py --suite memory --require-budget`. On Levels 1, 6 and 12, retain 16, 100 and 320 distinct live states and advance each state 300 frames. macOS and Linux report `wait4` peak RSS through exit. Native Windows reads `PeakWorkingSetSize` from the live child immediately before `close`. Report the platform and sampling interval with the results. Keep Wine results separate from native Windows acceptance. The 320-state limit is strictly below 400,000,000 B.

When publishing the checkpoint instructions, verify that the target Git revision includes the plan, CLI protocol, three scripts above, their Python dependencies and the pinned fixture manifest and payloads. A fresh checkout with the external game assets must be able to run the documented checks.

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

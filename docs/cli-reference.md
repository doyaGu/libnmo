# CLI Reference

The `nmo` tool uses a group/action command structure:

```
nmo [global-options] <group> <action> [options] [file]
```

There are 24 groups. `nmo --help` lists them, `nmo <group> --help` lists a group's actions,
and `nmo <group> <action> --help` prints that action's usage. Most groups and actions also
have a short alias (for example `nmo obj ls`).

Global options: `-f`/`--format` (`text`, `json`, `json-pretty`), `-o`/`--output`,
`--color`, `-v`/`--verbose`, `-q`/`--quiet`, `--strict`. JSON output is available through the
format option, for example `-f json` or `-f json-pretty`.

Actions that save a modified file take `-o <output>`.

## File Inspection

```
nmo file info <file>          # Summary: object count, version, size
nmo file header <file>        # Raw file header fields
nmo file stats <file>         # File statistics
nmo file classes <file>       # Class ID distribution
nmo file plugins <file>       # Plugin dependencies
nmo file space [--top <N>] <file>  # Space usage analysis
```

## Object Discovery

```
nmo object list [--class <name>] <file>    # List objects, optionally filtered by class
nmo object show <id> <file>                # Detailed view of a single object
nmo object find [--name <pattern>] <file>  # Search objects by name glob
nmo object tree <file>                     # Object hierarchy
nmo object refs <id> <file>                # Object references
nmo object graph [options] <file>          # Reference graph export
nmo object list-fields <id> <file>         # Fields and values of one object
nmo object impact <id> <file>              # What deleting an object would affect
nmo object orphans [options] <file>        # Unreachable objects
nmo object cycles <file>                   # Circular references
```

## Chunk Inspection

```
nmo chunk list <file>          # List all chunks in the file
nmo chunk tree <file>          # Chunk hierarchy
nmo chunk show <id> <file>     # Inspect a single chunk in detail
nmo chunk find --class <name> <file>  # Find chunks by class
```

## Behavior Analysis

```
nmo behavior list <file>                    # List behaviors
nmo behavior stats <file>                   # Behavior statistics
nmo behavior graph <id> <file>              # Behavior graph structure
nmo behavior graph-boundary <id> <file>     # Boundary links and parameter crossings
nmo behavior show <id> <file>               # Behavior signature and parameters
nmo behavior dump [--all | <id>] <file>     # Behavior tree with decoded values
nmo behavior find [--name <pattern> | --op-type <type>] <file>  # Search behaviors
nmo behavior trace [--from <io>] <id> <file>  # Trace execution path from an IO
nmo behavior interface show <id> <file>     # Interface layout data
```

`behavior dump` takes `--values` to include decoded local and output parameter values, and
`--flows` to include the execution and data flows of every dumped graph.

## Behavior Playback and Physics Traces

```sh
nmo behavior run --frames 1600 --delta 16.667 --physics ivp \
  --path "$BALLANCE" --write out/probe \
  --steer '0,0;10,0,,precision@370-1200' \
  --steer-object Ball_Wood,Ball_Stone,Ball_Paper \
  --steer-log out/probe/steer.csv --physics-log out/probe/physics.csv \
  out/probe/probe_base.cmo
```

This example assumes an existing probe directory and generated harness.
`--physics ivp` requires a CLI built with libivp. `--window` opens the
viewer when built with viewer support; `--shot FILE.png@FRAME,...` saves
specified frames. `--headless` draws the shot frames in memory with the
software renderer instead, with no window or GPU. `--renderer` selects the
backend (`gl` for OpenGL 2.1, the default in a window; `gl3` for OpenGL 3.3 /
GLES 3.0; `gpu` for SDL_GPU in a window or offscreen with `--headless`; `soft`
for the software rasterizer). `--write` is also searched before `--path` for loaded
files, allowing a local `Level_01.NMO` to override the installed level.

`--steer` takes `X,Z[,Y[,F[,NAME,WX,WZ,REACH]]];...@FRAME[-FRAME]`.
`Y` waits for height, a numeric `F` holds for that many frames, `rush`
accelerates across a jump, `precision` tracks narrow beams, and `push:N`
heads for a target for at most N frames. The final four values can wait for
a named moving object near a location. A finite end frame releases the
arrow keys to the window user. BallanceToolkit's
[level builder guide](https://github.com/doyaGu/BallanceToolkit/blob/main/docs/ballance-level-builder.md#the-autopilots-points)
gives the JSON representation its route builder uses for these points.

`--steer-log` requires steering and records the selected ball's trajectory,
target, keys and runtime identity. `--physics-log` records every movable
physical body's pose after each simulation step as CSV:
`frame,id,name,m0,...,m15`. Names are CSV-escaped. Fixed bodies and
nonphysical objects are absent. Opening, writing or closing a trace can
fail the run; a missing trace is not a successful observation.

BallanceToolkit's [native motion guide](https://github.com/doyaGu/BallanceToolkit/blob/main/docs/ballance-native-resources.md) explains
how these poses are checked against per-body contracts. Sampled poses do
not cover all positions between frames.

### Controlled Runs

`--control` keeps one native world alive while the caller advances it through
stdin. It requires a file and `--observe`, and cannot be combined with `--window`,
`--steer` or `--keys`. `--frames` does not bound this mode; the caller controls
when to step and when to exit.

With an existing probe composition and its runtime resources:

```sh
printf 'step 1 0\nstep 60 1\nstep 0 0\nquit\n' | \
  nmo -f json behavior run --control --physics ivp --delta 16.667 \
  --observe 'Ball_Wood,Ball_Stone,Ball_Paper,P_Modul_18*' \
  --path "$BALLANCE" --write out/probe out/probe/probe_base.cmo
```

A desktop build with `NMO_ENABLE_CHECKPOINTS=ON` and native libivp accepts
`--physics ivp-region`. In this mode, `probe 4 0 4,8,4 0,0` tries four
frames each of Left, Right and Left from the same frame. It emits one result
per candidate and returns the parent to its original frame. Candidate file
writes are private. Use a control session with rendering disabled and fixed frame input
for checkpoint probes. The initial snapshot reports `"probe_backend":"checkpoint"`.

Read the initial JSON line before issuing interactive commands. `step COUNT MASK`
accepts 0–10000 frames and an arrow-key bitmask from 0 to 15: Up=1, Down=2,
Left=4, Right=8. The mask sets the held keys for that request. `step 0 0`
releases the keys and returns the current state without advancing it. Each pause
emits one JSON line containing `frame`, `time_ms`, `gameplay` and `entities`.
Entities carry runtime IDs, names, visibility and 16-value world matrices.
`gameplay` reports native death count, last death frame and finish state. A native
Ball Off or Level_Finish ends the current batch early, before automatic respawn
can hide the terminal event. The caller decides whether to resume or recreate the
process. `quit` or EOF releases it and emits the normal final CLI result,
which is separate from the per-pause snapshots. Invalid commands fail the run.

An `ivp-region` control session with rendering disabled can retain nodes in one sector. The first
`node save ID` captures the full root. Subsequent saves use that root as their
encoding base and remember the last loaded or saved node as their search parent.
IDs are unique unsigned integers within the session. Each save returns a metrics
line followed by the usual snapshot. `node load ID` restores the engine, IVP,
controls, camera reply and file view, then returns the usual snapshot. Subsequent
writes are private to the active branch. Session exit releases all nodes.
Omit `--window`, `--headless`, `--shot`, Lua callbacks, file logs and the use recorder
when retaining nodes. The `--headless` option enables the offscreen renderer. A session with retained nodes branches through `node load`.

For validation, `node verify` compares both decoded regions with live bytes at
the saved boundary. `node bench ID ...` times a sequence of local restores, and
`node profile ID` measures the phases of one restore. Each timing command returns
one metrics line before the regular snapshot. The fixed-corpus driver checks the
recorded search edges and exercises these commands. [Benchmark driver](../apps/ballance/scripts/ballance_benchmark_nodes.py)

In controlled runs, `--observe` accepts comma-separated exact names and trailing
`*` prefixes. Without `--control`, it accepts exact names and adds their final
world matrices to the normal result. It observes entities, including nonphysical
objects; `--physics-log` remains the trace of movable physical bodies.

### Single-worker control pool

Start a checkpoint-enabled CLI with `behavior run --control --pool 1 --observe NAME FILE`.
The client writes one JSON object per line. Each reply echoes the unsigned integer
`id` and includes `ok`. Request IDs belong to the client. Node handles belong to
one session and the worker issues them in successful publication order. Send
`setup` for the initial observation or to run one `step`, `steer`, `bodies`, or `ivp-state` command before
publishing the sector root. For example, these requests advance a branch and
inspect a different outcome from its parent.

```jsonl
{"id":1,"op":"setup","command":"bodies 2"}
{"id":2,"op":"root"}
{"id":3,"op":"advance","node":1,"commands":["step 10 4"]}
{"id":4,"op":"probe","node":1,"commands":["step 10 8"]}
{"id":5,"op":"release","node":1}
{"id":6,"op":"restore","node":2}
{"id":7,"op":"close"}
```

| Operation | Reply and lifetime |
| --- | --- |
| `root` | Captures the current world and returns the first handle. The sector retains the encoding root through shutdown. |
| `fork`, `clone` | Returns a new handle to the same immutable node. Each handle can be released independently. |
| `advance` | Restores the specified node, runs a nonempty array of `step` or `steer` commands, and returns a new child handle. Each command uses the control stream's usual early-stop conditions. |
| `probe` | Runs the same command sequence, returns its final observation, then restores the source before replying. |
| `restore` | Returns the specified node's observation and native restore time in nanoseconds. |
| `release` | Invalidates one handle. Its siblings and descendants remain usable. Subsequent requests for the released handle return `stale_node`. |
| `close` | Finishes requests preceding it in the input stream, acknowledges, and exits. EOF also releases the session. |

Successful replies carry the ordinary control snapshot in `state` when the operation
produces an observation. Pass `"observe":false` to omit it. On `root` and `advance`,
`bytes` counts the node's exclusive resident allocations, including its handle. The
`geometry_bytes` and `wave_bytes` fields break out the shared resources charged to this
node. They are included in `bytes`. The separate `workspace` field counts reusable
per-worker restore storage. `capture_ns` measures native capture. On `advance`, `probe`
and `restore`, `restore_ns` measures the initial restore to the requested node.
A successful `probe` also reports `rollback_ns` for the final restore after its commands.

An error reply carries `id`, `ok:false` and `error`. After a rejected batch successfully
rolls back, the source handle is available for retry. If rollback or cleanup of a
committed file-view switch fails, the worker retires. Clients may pipeline requests.
The single worker executes them in input order and processes a release after preceding
jobs finish. A release sent later in the stream takes effect when the worker reads it.

The Python route refiner sends one speculative lookahead per key mask. A probe whose
sole command is `lookahead HOLD AFTER MASK POINTS` returns a compact `sample` with
the same frame, death and checkpoint counts, finish flag, position, velocity and speed
as the line-oriented control probe. It holds the keys for up to `HOLD` frames and
steers for up to `AFTER` more frames if the ball survived and the level is still
running. The pool restores the source before reporting success. A lookahead can also
be submitted as a parallel probe job. Published nodes accept the ordinary step and
steer command sequences.

### Parallel checkpoint pool

Use `--control --pool 4` or `--control --pool 8` for an in-process pool with a
dedicated thread and private world per worker. The default child-cache capacity
is 64 per worker. Set `--pool-cache N` to a positive number to change it.
The pool broadcasts setup and verifies that the workers agree on the root before
issuing its handle. A later `root` request with a `node` moves the encoding root, as
described below; otherwise each worker keeps its sector root until shutdown.

The pool accepts the operations above. On `advance`, `probe` and `restore`, an
optional zero-based `worker` selects the destination. By default the scheduler
chooses the worker expected to finish first: its queued work, estimated from the
commands' frame budgets, plus the frames it would replay to rebuild the source.
Workers report which children they hold; ties favor the source worker. A cache
miss replays recorded commands from the nearest verified local ancestor or root.
Each replayed edge must reproduce its saved observation. Placement never changes
a result.

| Operation | Reply and lifetime |
| --- | --- |
| `submit` | Accepts `action` of `advance` or `probe`, a source `node` and a nonempty `commands` array. Returns `job` and `worker`. The job retains its source and ancestors. |
| `start` | Allows a job submitted with `"held":true` to run. |
| `wait` | Consumes a job and returns the action result and executing worker. Start a held job before waiting. |
| `cancel` | Invalidates the job ID. Discards the result of an already running job when it finishes. |
| `root` with `node` | Moves the encoding root to a published node that descends from the current root. Every worker rebuilds and verifies the node, then captures it as its only full image and drops its cached children. A node elsewhere leaves the roots unchanged. Returns `rebased` and the number of installed `roots`. |
| `stats` | Reports handle and logical-node counts, installed roots, pending reclamation, job states and cancellations. Per-worker and aggregate counters cover local hits, ancestor hits, replayed edges and frames, queue wait, busy time, evictions, resident children and root/cache bytes. `shared_geometry_bytes` counts shared compiled surfaces and their index once per pool. |
| `close` | Cancels held jobs, drains runnable jobs and joins all threads before acknowledging. |

For a parallel `advance`, `bytes` includes the new handle, the logical node's
command and observation records, and the publishing worker's local checkpoint.
Additional copies on other workers are charged to their respective caches.
Use process peak RSS or working set to measure the whole pool.

When nothing else reaches the previous root, the workers release it before the
capture. Otherwise it stays installed, re-encoded against the new root, while any
handle, job or child that does not descend from the new root can still reach it.
The pool drops it after the last such reference is released, cancelled or waited.
Older nodes thus remain restorable after a move. If some workers fail to move the
root, they retire and the others continue; if all fail, the earlier roots remain.

Client code can release its source handle immediately after `submit`. Each child
returned by `wait` has its own lifetime. Submit a search round's candidates in
logical order and merge the results in that same order to keep pruning reproducible.
The single-worker benchmark continues to use the synchronous operations described above.

### Checking a Run

```sh
nmo behavior run -q -n 3600 --physics ivp --registry 'Software\Ballance\Settings\Language=1' \
  --keys 'Enter@800-805,Enter@900-905,Up@3200-3700' \
  --observe-array Energy,CurrentLevel --lua check.lua --record-uses uses.lua \
  --path mod "$BALLANCE/base.cmo" -- 200
```

`--observe-array NAME,...` adds the final cells of named data arrays to the result, one
`Energy[0].Points = 728` line per cell (in JSON: `array`, `row`, `column`, `column_name`, and a
typed `value`); a name no data array of the run has is reported as not found (`found: false`).

`--lua <check.lua>` runs a Lua script alongside the run: its `on_frame(run)` after every frame
and its `on_end(run)` after the last, where `run` reads data array cells and entity positions,
sends messages, holds keys, and stops the run. An error in it fails the run with exit code 3,
naming the frame and the script's line; the result is still reported. The arguments after
`--` are the script's `arg[1]`, ... See
[checking an edit in the game](lua-script-editing.md#in-the-game).

`--record-uses <uses.lua>` writes what blocks did in the run, by their
[paths of names](lua-script-analysis.md#paths-of-names): the messages they sent and to whom,
the waits a message ended, and the data arrays their target held when they ran. The file is a
Lua chunk returning that list, for `Model:annotate()` and the `unresolved` analysis.

`--path` folders are searched before the document's own: a folder holding only an edited
`Gameplay.nmo` runs the game with it.

## Behavior Rewriting

```
nmo behavior replace-bb <id> --bb-guid <guid> <file> -o <out>   # Replace a leaf building block
nmo behavior fold-candidates --parent <id> <file>               # Report fold boundaries (read-only)
nmo behavior fold --parent <id> --nodes <ids> --bb-guid <guid> --name <name> --dry-run <file>
nmo behavior add-link --parent <beh-id> --from <io-id> --to <io-id> <file> -o <out>
nmo behavior remove-link <link-id> --parent <beh-id> <file> -o <out>
nmo patch apply <patch.json> [--dry-run]                        # Apply a rewrite patch
nmo patch apply --project <manifest.json> -o <out.cmo> [--dry-run]  # Generate a project manifest
nmo patch diff <patch.json>                                     # Preview a rewrite patch
```

`replace-bb` also accepts `--dry-run`. `fold` is analysis only for now: it reports the planned
fold without saving, and `--dry-run` is currently required.

`patch diff` prints each step by name: the objects of the input as `script view` names them
(`Delayer#4490.Out`), and what an earlier step makes by its name and step number
(`Ball Off Penalty Get Points[1].Cell Value`). A patch `script run --emit-patch` wrote carries
anchors, the [path of names](lua-script-analysis.md#paths-of-names) of every object id it names;
`patch apply` and `patch diff` check them against the input first, and stop with what moved
when the patch was made for another file. See [Patches](lua-script-editing.md#patches).

## Script Analysis

```
nmo script view [--recursive] [--all | <id>] <file>   # A graph as readable blocks
nmo script xref [--messages] [--arrays] [--scripts] [--name <pattern>] <file>
nmo script analyze <script.lua | analysis> <file>... [-- <arg>...]   # Run a Lua analysis
nmo script analyze --list                             # The bundled analyses
```

`script xref` cross-references who sends and waits for each message, reads and writes each
data array, and activates each script. `script analyze` runs a Lua script over the script
models of one or more files, read-only; `summary`, `messages`, `arrays`, `interactions`,
`diff` (two files, matched by names), `unresolved` (uses computed at run time, with what a
`--record-uses` run saw), `lint`, and `gate` (the game's files, then the modded game's: what the
mod newly breaks, failing when it breaks anything) are bundled. See
[Analyzing Behavior Scripts with Lua](lua-script-analysis.md).

## Script Editing

```
nmo script graph <id> <file>                # Export script edit graph
nmo script run [--dry-run] [--emit-patch <patch.json>] <script.lua> <file> -o <out> [-- <arg>...]

nmo script node add --parent <id> --bb-guid <guid> [--name <name>] <file> -o <out>
nmo script node remove --parent <id> --node <id> <file> -o <out>

nmo script io add --behavior <id> --kind <input|output> --name <name> <file> -o <out>
nmo script io rename --io <id> --name <name> <file> -o <out>
nmo script io remove --io <id> <file> -o <out>

nmo script link add --parent <id> --from <io-id> --to <io-id> [--delay <n>] <file> -o <out>
nmo script link rewire --link <id> [--from <io-id>] [--to <io-id>] <file> -o <out>
nmo script link set-delay --link <id> --delay <n> <file> -o <out>
nmo script link remove --parent <id> --link <id> <file> -o <out>

nmo script param add --owner <id> --kind <in|out|local|shared> --type <type> --name <name> <file> -o <out>
nmo script param set --param <id> --value <typed-value> <file> -o <out>
nmo script param connect --from <param-id> --to <param-in-id> <file> -o <out>
nmo script param disconnect --to <param-in-id> <file> -o <out>
nmo script param remove --param <id> [--detach] <file> -o <out>

nmo script op add --parent <id> --op-guid <guid> [--in1 <id>] [--in2 <id>] [--out <id>] <file> -o <out>
nmo script op rewire --op <id> [--in1 <id>] [--in2 <id>] [--out <id>] <file> -o <out>
nmo script op remove --op <id> <file> -o <out>
```

`script run` runs a Lua script against the file: `require("nmo._executor").edit()` edits it by
name, and the steps run in one transaction when the script ends, validated before saving.
`--emit-patch` also writes them as a patch with anchors, for `patch diff` and `patch apply`
(it needs `-o`, the patch's output). The arguments after `--` are the script's. `print()` goes
to stderr. See [Editing Behavior Scripts with Lua](lua-script-editing.md).

## Parameters and Data Arrays

```
nmo parameter list <file>            # List parameters
nmo parameter show <id> <file>       # Parameter object with decoded value
nmo parameter dump [--all] [--type <guid>] <id> <file>  # Decoded value, owner, and type-specific fields
nmo parameter set <param-id> <value> <file> -o <out>   # Set a parameter value

nmo data list <file>                 # List data arrays
nmo data show <id> <file>            # Data array schema
nmo data dump <id> <file>            # Data array contents
nmo data set-cell <id> --row <r> --col <c> --value <val> <file> -o <out>  # Modify a single cell
nmo data fill <id> --table <table.json> <file> -o <out>  # Give an empty array columns and rows
nmo data fill --append --name <name> --table <table.json> <file> -o <out>
```

`data fill --append` adds rows to an existing array without replacing its
columns or earlier rows. The table must declare the same column count, names,
types and parameter GUIDs. A schema mismatch rejects the write. Plain `data fill`
continues to require an empty array. This allows generated native loader groups
to be appended while preserving the installed template's entries.

## Groups

```
nmo group list [--member <object>] <file>          # Groups and member counts
nmo group show <id or name> <file>                 # A group's members, in order
nmo group add -n <group> [--create] <member>... <file> -o <out>   # Append members
nmo group remove -n <group> <member>... <file> -o <out>           # Take members out
```

Members are object ids or exact names. `add` leaves a member the group already holds in place
and `remove` skips one it does not hold; both report how many changed. `--create` makes the
named group when the file has none. `list` and `show` also run in the REPL.

## Scene and Entity

```
nmo scene list <file>          # List scenes and levels
nmo scene show <id> <file>     # Scene details
nmo scene set <id> [options] <file> -o <out>   # Set scene properties
nmo scene export <file> -o <out.glb>           # The 3D scene as glTF 2.0 binary
    [--external-textures]      # name texture files instead of embedding PNGs
    [--no-color-key]           # keep the key colour of colour-keyed textures opaque

nmo entity list <file>         # List 3D entities
nmo entity show <id> <file>    # Entity details and transform
nmo entity set-position <id> <x> <y> <z> <file> -o <out>
nmo entity set-parent | set-camera | set-light ...   # See `nmo entity <action> --help`
```

## Mesh, Texture, Material, Animation

```
nmo mesh list <file>
nmo mesh show <id> <file>
nmo mesh export --id <id> --out-dir meshes <file>   # Export as OBJ
nmo mesh import <obj-file> <nmo-file> -o <out> [--replace <id> | --replace-name <name>] [--dry-run]

nmo texture list <file>
nmo texture show <id> <file>
nmo texture extract --id <id> --out-dir textures <file>
nmo texture replace <id> --file <image> <nmo-file> -o <out> [--dry-run]   # Replace bitmap data

nmo material list <file>
nmo material show <id> <file>
nmo material set <id> [options] <file> -o <out>

nmo animation list <file>
nmo animation show <id> <file>
nmo animation keys <id> <file>                      # Decoded key data
nmo animation export --id <id> --out-dir anims <file>   # Export as JSON
nmo animation import <json-file> <nmo-file> -o <out> [--replace <id> | --replace-name <name>] [--dry-run]
```

## Resources and Extensions

```
nmo resource list <file>             # Embedded resources
nmo resource show [--index <n> | --name <name>] <file>
nmo resource extract --out-dir <dir> [--index <n> | --name <name>] [--overwrite] <file>
nmo resource info [--index <n> | --name <name>] <file>   # Detect resource format
nmo resource import | replace | remove ...               # See `nmo resource <action> --help`

nmo extension list                   # Registered extensions
nmo extension info <file>            # Extension metadata
nmo extension check <file>           # Check plugin dependencies of a file
nmo extension load <path>            # Load an extension DLL (not available in the REPL)
```

## Type System

```
nmo type list                   # List all registered types
nmo type show <name>            # Type details and fields
nmo type class-tree             # CK class inheritance hierarchy
```

## Validation

```
nmo validate all <file>              # Run all validation checks
nmo validate structure [--fix] <file>  # File structure
nmo validate references <file>       # Check reference integrity
nmo validate resources <file>        # Embedded resources
nmo validate orphans <file>          # Unreferenced objects
nmo validate checksum [--strict] <file>  # File Adler-32 checksum (alias: crc)
```

The `"Nemo Fi\0"` signature is checked whenever a file is loaded. On load, the stored Adler-32
CRC is compared against the contents (`NMO_CRC_MISMATCH` is recorded in `nmo_file_info_t` and
logged as a warning unless `NMO_LOAD_VERIFY_CRC` turns mismatches into an error);
`nmo validate checksum` (alias `crc`) reports stored vs computed CRCs and fails under
`--strict` when they differ.

## Editing

```
nmo object rename <id> <new_name> <file> -o <out>
nmo object delete <id> <file> -o <out>
nmo object create --class <name> [--name <name>] <file> -o <out>
nmo object copy <id>[,<id>,...] <file> -o <out>
nmo object set-field <id> <field> <value> <file> -o <out>
nmo -f json object export --id <id> <file>               # Importable semantic snapshot
nmo object import -f json <snapshot.json> <file> -o <out>  # Import object snapshot JSON
nmo texture extract --id <id> --out-dir textures <file>
```

`object export` JSON is a semantic snapshot protocol intended for round-trip
with `object import -f json`. Snapshot fields use `name`, `kind`, `type_guid`,
and `value`; arrays carry full `items` and `count` data. Legacy flat field maps
and preview-only `{name,value_str}` exports are not accepted by import.

## Convert

```
nmo convert copy -o <out> [options] <file>       # Round-trip copy with save options
nmo convert version [--fast-save] <file>         # Print file version metadata
nmo convert version [--fast-save] -o <out> <file>  # Same as copy; does not change the format version
nmo convert strip -o <out> [options] <file>      # Remove objects by class/name pattern
nmo convert merge [--fast-save] -o <out> <source> <target>  # Merge objects from source into target
nmo convert export [options] <file> -o <out>     # Export selected objects to a new file
```

## Diff

```
nmo diff summary <file-a> <file-b>    # High-level comparison
nmo diff objects <file-a> <file-b>    # Topology-aware object diff, git-style unified output
nmo diff chunks <file-a> <file-b>     # Chunk-level comparison
nmo diff full <file-a> <file-b>       # Full comparison
```

## Debugging and REPL

```
nmo debug load-phases [--profile=full|objects|metadata|header-only] <file>
                                # Load pipeline phase details and statistics
nmo debug chunks <file>         # Chunk parse details
nmo debug objects <file>        # Object load details
nmo debug export <file>         # JSON snapshot for debugging
nmo debug probe <kind> --behavior <id> <file> -o <out>   # Inject diagnostic script probes
nmo repl start <file>           # Interactive REPL with tab completion
```

The REPL has two layers:

- Legacy browsing shortcuts such as `list`, `show`, `dump`, `param`, `refs`,
  `trace`, `query`, `eval`, `stats`, `meta`, `verify`, and `export` remain
  optimized for interactive exploration.
- CLI-shaped grouped commands such as `object show`, `object graph`,
  `parameter dump`, `behavior interface`, `resource extract`, `mesh export`,
  and `validate all` reuse the same command registry and family command cores
  as the CLI, but operate on the currently loaded in-memory session.

REPL grouped read commands do not accept an implicit current-file operand. Use
the session already loaded in the REPL; `diff` is the exception, where the REPL
session is the left side and the explicit file operand is the comparison side.
Commands that write external artifacts, such as `resource extract`,
`texture extract`, `mesh export`, `animation export`, and `debug export`, still
require their explicit output path or directory and do not mark the session
dirty.

Use `cli ...` inside the REPL when global CLI options are needed:

```text
cli -f json object list --top 5
cli -o debug.json debug export
cli --strict validate all
```

Supported REPL grouped mutations are limited to `object rename`,
`object delete`, `object create`, `object copy`, and `parameter set`. They mutate
the loaded session and must be persisted with `save <path>`. Other file-writing,
import, replace, convert, and fix-style CLI actions are rejected in the REPL
grouped command path.

## Shell Completions

Completions are provided in `cli/completions/` for Bash, Fish, Zsh, and PowerShell.
They can also be emitted by the CLI:

```sh
nmo completion bash
nmo completion fish
nmo completion zsh
nmo completion powershell
```

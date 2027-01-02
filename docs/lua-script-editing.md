# Editing Behavior Scripts with Lua

A mod of a Virtools game is a change to its behavior graphs: new building blocks, links,
parameters, and operations in the scripts of a `.cmo` or `.nmo` file. This guide covers making
those changes from Lua by name rather than by object id, saving them as a patch that can be
reviewed and replayed, and checking the result, in the file and in a headless run of the game.

It builds on the script model of [Analyzing Behavior Scripts with Lua](lua-script-analysis.md):
an edit finds what to change with the same queries, and the model's tables are what it takes.

## The workflow

```
nmo script run mod.lua Gameplay.nmo -o out/Gameplay.nmo --emit-patch mod.patch.json
nmo patch diff mod.patch.json                      # review the steps by name
nmo patch apply mod.patch.json                     # replay them (checks the anchors first)
nmo validate all out/Gameplay.nmo                  # references and structure of the file
nmo script analyze diff Gameplay.nmo out/Gameplay.nmo   # what changed, by names
nmo script analyze lint out/Gameplay.nmo           # leftovers an editor would not write
nmo script analyze gate game/*.nmo game/base.cmo out/*.nmo out/base.cmo   # what the mod breaks
nmo behavior run --lua check.lua --path out ... base.cmo   # the game, headless, with checks
```

The Lua script is the source of a mod: it finds its targets by name, so it can be run again on
another version of the file. The patch is what it made of one file: it names that file's objects
by id, and its anchors stop it from being applied to anything else.

## A first edit

Losing a ball in Ballance should cost 200 points. `Gameplay.nmo`'s `Gameplay_Energy` script waits
for "Ball Off", waits two seconds in a Delayer, then runs `sub Life`. The edit puts three new
pieces on the link from the Delayer to `sub Life`: a Get Cell of the Points column, a Subtraction
of 200, and a Set Cell writing the result back.

```lua
local exec = require("nmo._executor")
local e = exec.edit()
local m = e.model

local energy = m:find{ kind = "Script", name = "Gameplay_Energy" }[1]
local wait = m:find_uses{ kind = "wait", message = "Ball Off", root = energy }[1].node
local delayer
for _, io in ipairs(wait:next()) do
    if io.node.proto == "Delayer" then delayer = io.node end
end
local link = delayer:links_to(m:find{ name = "sub Life", root = energy }[1])[1]
local points = m:find_uses{ kind = "read", column_name = "Points", root = energy }[1]
local cell = { target = points.node.target.source, ["Row Index"] = 0, ["Column Index"] = points.column }

local get = e:bb(energy, "Get Cell", "Ball Off Penalty Get Points", cell)
local penalty = e:param(energy, "Integer", "Ball Off Penalty", 200)
cell.Value = e:op(energy, "Subtraction", get:pout("Cell Value"), penalty)
local set = e:bb(energy, "Set Cell", "Ball Off Penalty Set Points", cell)

e:splice(link, get, { get:output("Not Found") })
e:link(get:output("Found"), set:input())
e:link(set:output("Found"), link.target)
e:link(set:output("Not Found"), link.target)
```

The new Get Cell reads its array from the same local the existing Get Cell reads it from
(`points.node.target.source`), so it follows the file rather than an id written into the script.

```
$ nmo script run --emit-patch ball_off.patch.json ball_off.lua Gameplay.nmo -o out/Gameplay.nmo
Operations: 18
Final status: Success
Saved to: out/Gameplay.nmo
```

## In nmo script run

```
nmo script run [--dry-run] [--emit-patch <patch.json>] <script.lua> <file> -o <out> [-- <arg>...]
```

The script runs once against the file; the steps it collects run in one transaction when it
ends (or at each `e:commit()`, see [Several passes](#several-passes)), and are validated before
anything is saved. With `--dry-run` nothing is saved. The
arguments after `--` are the script's `arg[1]`, `arg[2]`, ... and its chunk's `...`. `print()`
writes to stderr, so that with `-f json` the report on stdout stays machine-readable. An error
names the script's line.

`require("nmo._executor")` gives the script the file:

| Function        | Returns                                                                  |
|-----------------|--------------------------------------------------------------------------|
| `exec.model()`  | The file's script model, as `nmo.script.model()` builds it. Its ids are the run's ids. |
| `exec.open(path)` | The script model of another file, opened read-only until the run ends (the same model for the same path): what [Copying from another file](#copying-from-another-file) copies from. |
| `exec.plan()`   | The run's plan, as an `nmo.plan` handle. Steps added to it run when the script ends. |
| `exec.edit()`   | `exec.model():edit(exec.plan())`: an edit of the file.                    |
| `exec.commit()` | Run the steps so far now; `exec.model()` then has what they made. `e:commit()` calls it. |

The module also has functions that each add one step and return its number
(`exec.add_node()`, `exec.add_behavior_link()`, ...): `nmo.plan`'s, on the run's plan, without
the plan argument. `exec.edit()` replaces them for most scripts.

When the checks reject the steps, the run says why: the rejected step and the reason
(`parameter_type_mismatch: the source is String, the input float`), or the check of the edited
file that failed.

`--emit-patch` also writes the steps as a patch, after they ran: see [Patches](#patches).

## Edits

`m:edit(plan)` returns an edit of the file the model `m` is of. Its steps go to `plan`, an
`nmo.plan` handle, or to a new plan when `plan` is nil. The model stays what the file was
before the edit; what the edit makes are **steps**: provisional objects named by the step that
makes them (`Get Cell[1]`), whose **ports** stand for their IOs and parameters.

Arguments that name something in the file take a model item (a node, IO, parameter, or link
table), a step, or a port. Arguments that name a value take a Lua value.

### Building blocks, parameters, operations

| Method                                   | Makes                                                     |
|------------------------------------------|-----------------------------------------------------------|
| `e:bb(graph, block, name, values, options)` | A building block in `graph`. `block` is a prototype name (`"Get Cell"`), a GUID, or a catalog entry; `name` defaults to the prototype's. `values` gives inputs a value or a source: `{ ["Row Index"] = 0, target = array_local }`. `options.no_defaults` leaves its inputs reading nothing (no local for each prototype default); `options.plain_settings` makes its settings plain locals, as most blocks of Ballance's files have them. A targetable block given no `target` acts on its script's owner, as one Virtools Dev makes does. A Message input a later step gives its message has no default to look up: a Send Message can be added to a file without the prototype's "OnClick". |
| `e:graph(parent, name)`                  | An empty behavior graph in `parent` (a graph of the file or a new one), to which IOs, parameters, blocks, graphs, operations and links are then added. With an object that has scripts as `parent` (a level, a group, an entity ...), a new script of it; with `nil`, a script of no object, as a behavior file holds one. A new script has its `Start` input, `script.start`, which the engine activates when the script starts: link it to the first blocks. A script of an object joins the scenes the object is in, the level's own scene too, starting active. |
| `e:io(graph, kind, name)`                | A behavior input or output (`"input"`, `"output"`) of a graph. |
| `e:param(owner, type, name, value, kind)` | A local parameter of `owner` (a graph or block of the file, or a new graph), of type `type` (`"Integer"`, `"Float"`, a GUID), set to `value` when given. `kind` `"input"` or `"output"` makes a graph's input or output parameter instead, `"setting"` a local flagged as a setting, `"this"` a graph's "This" (no type: its script's owner). A Message or Attribute parameter given no value holds entry 0 of its manager, as CK starts one: whatever message or attribute has index 0 when the game runs, not "none"; give the name. |
| `e:op(graph, operation, a, b, result, inputs)` | A parameter operation (`"Subtraction"`) in `graph` with inputs `a` and `b`. Its result is the step itself. An input may be a literal, `{ value = 200 }`: a new local of `graph` holds it, named `name` (default `"Value"`), of type `type` (default from the value: integer, float, string, boolean). `result` picks the signature by the type it gives, where the inputs fit several (`Convert` from an Integer gives a Float or a String); `inputs`, a list of two types, types its input slots (a file may type Get Name's input as a 3D Entity, though its signature takes any object). |

A step of a building block has ports:

| Method            | Port                                                        |
|-------------------|-------------------------------------------------------------|
| `step:input(key)`, `step:output(key)` | A behavior input or output, by name or 1-based position (default the first). |
| `step:outputs()`  | All the outputs.                                            |
| `step:pin(key)`, `step:pout(key)` | An input or output parameter, by name or position.  |
| `step:target()`   | The target parameter.                                       |
| `step:var(key)`   | A local of the block: its locals and settings, in the prototype's order (`catalog:block(...).block_locals`), by name or position. |

A port by position (`step:pin(3)`) is the block's third input parameter even where names repeat
or are empty; by name, the first of that name.

A name the prototype does not have fails at once, with the names it does have:

```
ball_off.lua:15: Get Cell[1] has no input parameter Row (it has: Row Index, Column Index)
```

### Connections and values

| Method                         | Step                                                       |
|--------------------------------|------------------------------------------------------------|
| `e:link(from, to, delay, graph)` | Activate `to` from `from`, `delay` frames later (default 0). The graph defaults to the one both ends are in. |
| `e:connect(source, target)`    | Make input `target` read `source`; or, from an output to a local or an output, make the output write it too (as a block's output writes a local of its graph). |
| `e:set(target, value, options)` | Write a Lua value into a parameter. `options.manager_entry = { policy = "create_missing" }` lets a message name or other manager entry the file does not have be made (the default, `"require_existing"`, rejects it). A new node, graph, IO or parameter (a step) as `value` makes a parameter that holds an object hold it (a `set_parameter_object` step); the object's class must be one the parameter's type holds. |
| `e:set_bytes(target, bytes)`   | Write raw bytes (a model parameter's `bytes`) into a parameter, resizing it. |
| `e:copy_value(target, source)` | Give a parameter the value another holds, as stored: bytes, an object, a message, or a value a Lua value cannot carry (a 2D curve, a collection). |
| `e:copy_attributes(target, source)` | Give a block or graph the flags, priority, compatible class and block version another has; or an input the other's enabled state. |
| `e:retype(target, type)`       | Give a parameter another type (`"Integer"`, or a GUID): the inputs a block's prototype leaves open, as Op, Test and Identity have, take the type of what they read. An input's own value local takes the type with it; a value becomes the new type's zero, and one changing between a value and an object type starts empty. |
| `e:disconnect(target)`         | Leave an input reading nothing; the local that held its value goes, unless used elsewhere. |
| `e:assign(target, value)`      | `connect` when `value` is a parameter, step, or port; `set` otherwise. |
| `e:unlink(link)`               | Remove a link of the file.                                 |
| `e:rewire(link, from, to)`     | Give a link of the file another source and/or target (nil keeps that end); it keeps its place among its graph's links, the order activations go along them. |
| `e:remove(node)`               | Remove a node of the file, with its links. The locals that held its inputs' values go too, unless something else uses them. A script goes off its owner's scripts. |

Values are written as the type parses text: integers and floats as numbers, booleans as
`true`/`false`, an object (a model object table, an array say) as `#id`, and a list of numbers
as values print, `(x, y, z)`: a color's channels go from 0 to 1, `{ 1, 0.85, 0.2, 1 }`, and a
box is a list of two vectors. A text is parsed as the type reads it: a Keyboard Key from its
name (`"Up"`, `"Space"`) or its scan code, a color in CK's bare `"255,216,50,255"` in bytes.

An input a new block gets a value for has it in a local of the graph holding the block, named
as the input, as Virtools Dev keeps it. Connecting such an input to something else removes that
local unless something else uses it.

An input reads a parameter of its own graph, of a block next to it, of any graph holding it or a
block in one, or a local of any other behavior, as Virtools allows. Its type must be the input's
or one derived from it or the other way round (a Percentage input reads a Float), as CK checks
it: for any other, give the input the source's type first with `e:retype()`.

```lua
local test = e:bb(graph, "Test")                    -- Test's A and B are Float by default
e:retype(test:pin("A"), "Integer")
e:retype(test:pin("B"), "Integer")
e:connect(lives_local, test:pin("A"))
e:set(test:pin("B"), 0)
```

### Changing the flow

| Method                                   | Does                                                       |
|------------------------------------------|------------------------------------------------------------|
| `e:splice(link, entry, exits)`           | Puts new blocks on `link`: its source activates `entry` (a step's first input, or a port) with the link's delay, and each of `exits` (a list of ports; default the entry step's outputs) activates the link's target. |
| `e:insert_after(output, entry, exits)`   | Puts new blocks after an output of the file: it activates `entry`, and each exit activates what it activated, with those links' delays. |
| `e:bypass(node, input, output)`          | Removes `node`, linking what activated its input (default the first) straight to what its output (default the first) activated. |
| `e:guard(link, condition, otherwise, name)` | Lets `link` through only while `condition` is true: a Binary Switch on the link, whose False output activates `otherwise` when given. |

`node:links_to(other)` lists the links from the outputs of a node of the file to the inputs of
`other`, which is how a script usually finds the link to change.

### Copying blocks, graphs and scripts

`e:copy(nodes, graph, suffix)` copies nodes of the file (a building block, a graph or a script,
a node or a list) into `graph` (default each one's own), named as the original plus `suffix`. A
script's copy is a script of `graph` when given (an object with scripts), else of its
original's owner, with its original's flags, priority and activation (whether it starts active,
how its scene activates it, the input that starts it, and an entry in each scene its original is
in, the level's own scene of a composition too, so a .cmo starts the copy as it starts the
original); a script saved without an owner (a
behavior file's) copies as a script of no object. It returns
a table from each original node to its copy (a step), and a second one from every node, IO and
parameter copied to its copy.

A block's copy has its original's prototype, its IOs and parameters as the original has them
(variable inputs and outputs, settings that change them, a target it was saved without), the
types it gave the inputs and outputs its prototype leaves open, its values and settings, and its
flags, priority, compatible class and version where they are not a new block's. A graph's copy
has its original's IOs, parameters and their values, operations (in their order, their slots and
results typed as saved), links, and a copy of each node in it, graphs too, as deep as they go.
Values are copied as stored, so 2D curves, collections, messages and the values outputs last
gave come too, and so do disabled inputs. Every copied behavior gets its original's editor
layout (a `copy_interface` step), naming the copies where the original named its own objects, so
Virtools Dev shows the copy laid out as the original is.

A value naming an object copied with it (a parameter of type Script holding a graph inside,
say) names the copy.

An input the original reads from something copied reads the copy; one with a value of its own
gets that value; one reading nothing reads nothing; any other reads what the original reads. An
output writes the copies of what its original writes, or the same parameters. The links between
copied nodes are copied with their delays; links from and to nodes outside, and what reads the
originals from outside, are the script's to move (with the second table).

```lua
local timer = m:find{ name = "Timer_subpoints" }[1]
local blocks = {}
for _, n in ipairs(timer.children) do
    if n.kind == "BB" then blocks[#blocks + 1] = n end
end
local copies = e:copy(blocks, nil, " Copy")
```

`e:replace(originals, made)` puts copies in place of their originals (a node or a list, `made`
the second table of the e:copy() that copied them): what links to and from an original, and what
outside reads or writes a parameter of it or of a node in it, goes to the copy; a parameter
outside holding an original (a graph, an IO, a parameter) as its value holds the copy; each copy
takes its original's place in its graph (the order nodes run in a frame); the originals are
removed. A script's copy takes its original's place among its owner's scripts. Only parameters
are moved so: a group, an array cell or an attribute naming a graph
inside an original keeps naming it (none of the Ballance files has one). A
mod that rebuilds a graph copies it, changes what the copy's steps made, and replaces it:

```lua
local g = m:find{ name = "Deactivate Ball" }[1]
local copies, made = e:copy(g, nil, "")
-- ... change made[...] ...
e:replace(g, made)
```

Replacing every graph of every script of Gameplay.nmo by its copy gives a file `script analyze
diff` finds unchanged. Replacing its nine scripts themselves changes only the twelve parameters
that name them, which name their copies.

With every top-level graph of Gameplay.nmo replaced so, or every script, the Level_01 autoplay
route runs 13,600 frames in libnmo's engine exactly as the original does (the same blocks in the
same order every frame); in Ballanced (an independent reimplementation of
the CK2 runtime) a game that loses a ball runs as the original's does.

An input a block shares with its graph's interface (one parameter both list, as Virtools Dev
saves an exported parameter) is shared by the copies the same way (a `list_parameter` step), and a
graph's "This" is copied as one. A copy's editor layout naming an object of another node copied
in the same e:copy() (a "Shared" entry naming another script's local, say) names that object's
copy, whichever was copied first: a `copy_interface` step pairs the originals and copies of all
the plan's `copy_interface` steps. A layout entry naming an object since removed is dropped when
the file is saved. A file libnmo saved keeps a layout
naming file indices, without the table of where its ids are; its copy is made from the parsed
layout, so a file can be copied from as often as it is saved.

### Copying from another file

`e:copy()` also copies nodes of another file's model into the file edited: a graph of
Gameplay.nmo into Menu.nmo, say. `exec.open(path)` opens the other file; `graph` is then
required, a graph of this file (or, for a script, an object of this file with scripts).

```lua
local exec = require("nmo._executor")
local e = exec.edit()
local gameplay = exec.open("Gameplay.nmo")
local ball = gameplay:find{ name = "Deactivate Ball" }[1]
local init = e.model:find{ kind = "Script", name = "Menu_Init" }[1]
local copies, made, warnings = e:copy(ball, init, " Copy")
```

The copy is made as a copy within one file is, but nothing in its steps names an object of the
other file by id: what the original's objects hold is carried in the steps.

- **Values** come as stored: bytes as bytes (`set_parameter_bytes`); a 2D curve or other
  sub-chunk as its bytes (`set_parameter_subchunk`); an object as this file's object of the
  same name and class (`set_parameter_object`), the copy when it was copied too; a message as
  this file's message of the name, made when the file has none; an attribute as this file's of
  the name; a manager entry with no name (a font) as its number (`set_parameter_value`).
- **Attributes** (flags, priority, compatible class, version, a script's activation, an IO's
  active state, an input's disabled state) as their values (`set_attributes`).
- **Editor layouts** as the layouts themselves, with the ids of the original's subtree as
  labels (`set_interface`): the copy's objects are paired with the labels in turn, so each id a
  layout names becomes its copy's; an id outside the copies is dropped, as an entry naming a
  removed object is when the file is saved. A layout libnmo saved (no id table) is carried in
  its parsed form.
- **What the original reads or writes outside the nodes copied** is this file's parameter at
  the same [path of names](#patches) (a patch anchor's): `Gameplay_Ingame.local:ActiveBall`
  is the local `ActiveBall` of this file's script `Gameplay_Ingame`, of the same type.

What this file lacks (an object, an attribute, a parameter at the path) is left out: the input
reads nothing, the value names no object, the output writes nothing there. Each is a warning,
printed to stderr and kept in `e.warnings` (`e:warn(message)` adds one); `e:copy()` returns
its own as a third value.

```
warning: Set Cell#2446.Value: Gameplay_Ingame.local:ActLifes is not in Menu.nmo; left unconnected
warning: Deactivate Ball#2509.Target (Array): IngameParameter#10706 is not in Menu.nmo; it holds none
```

Copied into another Gameplay.nmo, "Deactivate Ball" describes as its original does
(`tests/fixtures/lua/script_analyze_check_graph_copy.lua` given both files finds no
difference); copied into Menu.nmo, the differences are the 21 inputs, outputs and values the
warnings name. The patch replays on the file edited alone: it names only that file's objects.

An item of another file's model given where one of the file edited is meant (`e:connect()`,
`e:set()`, `e:remove()`, ...) is refused, rather than its id taken for whatever object of this
file has it; models of the file itself, before and after `e:commit()`, share `m.file_key`.
`e:replace()` replaces nodes of the file edited only.

Every model built on an open file has `m.file`, the readers `e:copy()` uses take it:
`script.paths(m.file)` (each node's, IO's, parameter's, operation's and link's path of names
by id), `script.objects_named(m.file, name)`, `script.stored(m.file, id)` (how a parameter
stores its value), `script.attributes(m.file, id)`, `script.layouts(m.file, id)` and
`script.attribute_types(m.file)`, with `script = require("nmo.script")`. Model items carry
`model`, the model they are of.

### Several passes

In `nmo script run`, `e:commit()` runs the steps so far, in the run's transaction, and moves the
edit to the file they made: `e.model` (also its return value) is that file's model, and what the
steps made is found in it by name like anything else. Steps of an earlier pass are spent; using
one fails with where to look instead:

```lua
local first = e:bb(energy, "Get Cell", "Pass One")
local m = e:commit()
local one = m:find{ name = "Pass One" }[1]          -- now part of the file
e:splice(link, one:input("In"), { one:output("Found") })
```

The run's report and `--emit-patch` hold the steps of every pass; the patch's later steps name
what earlier passes made by id, which a replay of the patch makes the same, and its anchors name
only the input's objects.

### Running an edit

In `nmo script run` the steps run when the script ends. Elsewhere, `e:commit(document, options)`
runs them on a document with `nmo.plan.execute()` and returns its report:

```lua
local m = script.model(document)
local e = m:edit()
-- ... steps ...
local report = e:commit(document, { dry_run = true })
assert(report.ok)
```

### Objects of the file

A model holds the objects its scripts name. `m:object(name, class)` finds any object of the
file by name (and class, `"CK3dEntity"`), the first in the file's order, or nil: the owner
of a new script, or a value to set.

```lua
local player = e.model:object("Player")
local control = e:graph(player, "Player Control")
local move = e:bb(control, "Translate", nil, { ["Translate Vector"] = { 0, 0, 0.15 } })
e:link(control.start, move:input())
```

### The catalog

`m.catalog` looks up what an edit names. It needs a context created with a `data_dir`.

| Method                    | Returns                                                       |
|---------------------------|---------------------------------------------------------------|
| `catalog:block(key)`      | A building block prototype by name or GUID: `name`, `guid`, `category`, `description`, `version`, `inputs`, `outputs` (names), `pins`, `pouts`, `locals`, `settings` (each `{ name, type, type_guid, default }`). Nil and why when there is none; a name several blocks share asks for the GUID. |
| `catalog:operation(name)` | The GUID of a parameter operation (`"Subtraction"`).          |
| `catalog:type(name)`      | The GUID of a parameter type, by Virtools' name (`"Integer"`) or libnmo's (`"int"`). |
| `catalog:name(guid)`      | The name of a type, operation, or building block GUID.        |

## Patches

`--emit-patch` writes what the script did as a patch: the input file, the output (`-o`), the
steps, and **anchors**. A step names the objects of the input by id and what earlier steps
made by step number and port.

A patch is strict JSON. Virtools saves names in the system code page, not UTF-8, so a name,
value or path that is not UTF-8 is an object instead of a string: its bytes read as Latin-1 for
people, and the bytes themselves, which a replay uses.

```json
"name": { "text": "Up ´n Down", "raw_hex": "557020B46E20446F776E", "raw_len": 10 }
```

`nmo patch diff` shows each step by name:

```
$ nmo patch diff ball_off.patch.json
Gameplay.nmo -> out/Gameplay.nmo: 18 operation(s)
  1  add Get Cell "Ball Off Penalty Get Points" to Gameplay_Energy#4969
  2  connect Gameplay_Energy#4969.Target (Array) -> Ball Off Penalty Get Points[1].target
  3  set Ball Off Penalty Get Points[1].Row Index = 0
  ...
  7  add Subtraction(Ball Off Penalty Get Points[1].Cell Value, Ball Off Penalty[5]) to Gameplay_Energy#4969
 ...
 13  unlink Delayer#4490.Out -> sub Life#4332.In 0
 14  link Delayer#4490.Out -> Ball Off Penalty Get Points[1].In
```

The anchors give each id the patch names its path of names in the input:

```json
"anchors": [
  { "id": 4486, "path": "Gameplay_Energy/Delayer.out.Out" },
  { "id": 4940, "path": "Gameplay_Energy/Delayer.out.Out -> Gameplay_Energy/sub Life.in.In 0" },
  { "id": 4969, "path": "Gameplay_Energy" }
]
```

`nmo patch apply` and `nmo patch diff` check them before anything else. A patch given another
file, or a changed one, stops and says what moved:

```
Error: the patch was made for another file: its objects are not where it expects them
  #4940: expected Gameplay_Energy/Delayer.out.Out -> Gameplay_Energy/sub Life.in.In 0,
         found Gameplay_Energy/Ball Off Penalty Set Points.out.Found -> Gameplay_Energy/sub Life.in.In 0
```

A path is the node's names from its script, `/`-separated; a name earlier siblings have too gets
its place among them (`Get Cell(2)`), so adding a block later changes no path. IOs add
`.in.Name` or `.out.Name`, parameters `.role:Name` (`pin`, `pout`, `local`, `target`), and a link is
`source -> target`. To move a mod to another version of a file, run its script on that file.

## Checking an edit

### In the file

- `nmo validate all <file>` checks references and structure.
- `nmo script analyze diff <before> <after>` lists what changed, matched by paths of names, not
  ids: nodes, links, and operations added (`+`) or removed (`-`), and inputs whose source or
  locals whose value changed (`~`), per script. A file against itself reports nothing.
- `nmo script analyze lint <file>` reports what Virtools Dev would not have written: inputs whose
  value no behavior holds, and graph locals nothing reads or writes. The original Ballance files
  have ten such findings between them.
- `nmo script analyze gate` over all the game's files, then all the modded game's (two folders):
  the messages sent that no receiver gets, the waits no send reaches, the data arrays read that
  nothing writes, and the scripts activated by a name no file holds, in each set. A problem the
  mod's set has and the game's has not is new, and fails the gate (a non-zero exit); ones the
  game has already and ones the mod fixed are listed too. Problems match by paths of names, so
  the modded file may be named otherwise.
- `nmo script analyze messages` and `arrays` over the same files show the whole picture: who
  sends, waits for, reads, and writes what. Compare the outputs line by line after sorting them.

```
$ nmo script analyze diff Gameplay.nmo out/Gameplay.nmo
Gameplay_Energy
  - link Gameplay_Energy/Delayer.out.Out -> Gameplay_Energy/sub Life.in.In 0
  + Gameplay_Energy.local:Ball Off Penalty = 200
  + Gameplay_Energy/Ball Off Penalty Get Points.pin:Row Index <- Gameplay_Energy.local:Row Index(2)
  ...
  + node Gameplay_Energy/Ball Off Penalty Get Points (Get Cell)
  + operation Gameplay_Energy/op:Subtraction (Gameplay_Energy/Ball Off Penalty Get Points.pout:Cell Value, Gameplay_Energy.local:Ball Off Penalty)
21 change(s) in 1 script(s)
```

### In the game

`nmo behavior run` runs the game headless (see [the CLI reference](https://github.com/doyaGu/nmo-cli/blob/main/docs/cli-reference.md#behavior-playback-and-physics-traces)).
To run a mod in place of an installed file, put the edited file alone in a folder and pass it
with `--path`: it is searched before the game's own folders.

`--observe-array NAME,...` adds the final cells of data arrays to the result. `--lua <check.lua>`
runs a script alongside: its `on_frame(run)` after every frame and its `on_end(run)` after the
last. An error in it, an `assert()` that fails say, stops the run and fails it with exit code 3,
naming the frame and the line.

| `run`                         | Is                                                       |
|-------------------------------|----------------------------------------------------------|
| `run.frame`, `run.time`       | The frame just run (from 0), and the engine time in ms.  |
| `run:cell(array, row, column)` | A cell: row from 0, column by name or index from 0. Nil while the run has no such array (a level not loaded yet). |
| `run:array(name)`             | The rows, each a table of its cells by column name; nil while there is no such array. |
| `run:entity(name)`            | Its world position `x, y, z`, or nil.                     |
| `run:send(message, recipient)` | Send a message now, as `--message` does.                |
| `run:key(name, down)`         | Hold a key down, or let it go.                           |
| `run:stop()`                  | End the run after this frame.                            |

The arguments after `--` are the check's `arg[1]`, ...

```lua
-- check_ball_off.lua: a lost ball costs `penalty` points (arg 1) within 150 frames
local penalty = tonumber(arg[1] or "200")
local last_lives, pending, losses = nil, nil, 0

function on_frame(run)
    local points = run:cell("Energy", 0, "Points")
    local lives = run:cell("Energy", 0, "Lifes")
    if points == nil then return end
    if last_lives ~= nil and lives < last_lives then
        losses = losses + 1
        pending = { frame = run.frame, points = points }
    end
    if pending ~= nil and run.frame == pending.frame + 150 then
        assert(pending.points - points >= penalty, "a lost ball cost too little")
        pending = nil
    end
    last_lives = lives
end

function on_end(run)
    assert(losses > 0, "no ball was lost in the run")
end
```

```
$ nmo behavior run -q -n 3600 --physics ivp --registry 'Software\Ballance\Settings\Language=1' \
    --keys 'Enter@800-805,Enter@900-905,Up@3200-3700' --lua check_ball_off.lua \
    --path mod ~/Ballance/base.cmo -- 200
```

The original game fails this check (exit code 3) and the mod passes it. In Ballance, Lifes drops
the frame the ball goes off; the Delayer path the mod is on runs two seconds later, with the
HUD's life-ball animation, so the check looks for the penalty within a window.

Two runs of the same files with the same keys and `--seed` are the same frame by frame, so the
event lists of a run of the game and of the mod, with object ids left out, differ only where the
mod does.

## What a run saw

Some uses are computed at run time: a message name built from strings, an array found with
Get Object By Name. The model reports them as unknown (`m:unresolved()`). A run can tell what
they were:

```
nmo behavior run --record-uses uses.lua ... base.cmo
nmo script analyze unresolved base.cmo Gameplay.nmo -- uses.lua
```

`--record-uses` writes, per block (by its path of names), the messages it sent and to whom, the
waits a message ended, and the data arrays its target held when it ran, with how often and from
which frame. The file is a Lua chunk returning that list. `m:annotate(list or path)` attaches it
to the model: each node it names gets `node.seen` (its entries), and each use whose key the file
does not tell gets `use.seen`, the keys the run saw with their counts. It returns how many entries
found their node and how many did not. Copies of a script share their paths, so what any copy
did counts for the file's script.

```
$ nmo script analyze unresolved base.cmo -- uses.lua
  read     Iterator#254 in Loading_Manager#363 / Load_Object#358  (computed by Get Row#301.ParameterArray)
           seen: "Levelinit_Loading" x20, "MainLoading" x13
```

It also records, for each Activate Script, Deactivate Script and Execute Script block that ran,
the scripts its Script inputs named (`kind = "activate"` or `"deactivate"`). A run only sees what
it reaches.

## nmo.plan

The edit methods add steps with `nmo.plan`, which a script can use directly. Each function takes
the plan handle first and adds one step; `plan.count(p)` is the number of steps so far, so the
step just added is `plan.count(p)`. Wherever a function takes an object id, it also takes
`{ operation = N, handle = "..." }` for what step `N` (from 1) made: a block's `"node"`,
`"input:In"`, `"output:Found"`, `"input_param:Row Index"`, `"output_param:Cell Value"`,
`"target"`, `"input_param_source:Row Index"` (the value an input reads), `"local_param:Name"`;
the same by position, `"input_param#2"`, `"local_param#1"`, ... for ports a name does not tell
apart; a parameter's `"parameter"`; an IO's `"io"`; an operation's `"in1"`, `"in2"`, `"out"`.
So a graph `plan.add_graph(p, parent, name)` made (its `"node"`) takes IOs, parameters, nodes,
operations and links the same way. `plan.set_parameter_type(p, parameter, type_guid)` gives a
parameter another type, `plan.copy_parameter_value(p, target, source)` copies a stored value,
`plan.list_parameter(p, behavior, parameter)` lists a parameter among a behavior's own too,
`plan.move_node(p, node, before)` puts a node before another in its graph's order, and
`plan.set_parameter_object(p, parameter, object)` makes a parameter that holds an object hold
another (an id, or what an earlier step made). The steps of a copy from another file carry
their data: `plan.set_parameter_subchunk(p, parameter, bytes)` (a chunk as
`script.stored()` gives one), `plan.set_attributes(p, target, attributes)` (a table as
`script.attributes()` gives one: `kind` `"behavior"`, `"io"` or `"input"` and its fields) and
`plan.set_interface(p, node, layouts, labels)` (as `script.layouts()` gives them).
`plan.set_parameter_value(p, parameter, "manager{guid} = n")` makes a parameter holding bytes
hold that manager entry.

```lua
local plan = require("nmo.plan")
local p = plan.new()
plan.add_node(p, 4969, "{33B99F51-07D95C45}", "Get Points")
plan.add_node(p, 4969, "{30ED1C6D-4A3B7067}", "Set Points")
plan.add_behavior_link(p, 4969, { operation = 1, handle = "output:Found" },
                       { operation = 2, handle = "input:In" })
local report = plan.execute(p, document, { dry_run = true })
```

## Adding methods

`Edit`, `Step`, and `Port` are classes of `nmo.script` like the model's; methods added to them
apply to every edit:

```lua
local script = require("nmo.script")

-- Count a column of an array down by `amount` when `link` fires.
function script.Edit:decrement_on(link, array_param, column, amount)
    local cell = { target = array_param, ["Row Index"] = 0, ["Column Index"] = column }
    local get = self:bb(link.graph, "Get Cell", nil, cell)
    local by = self:param(link.graph, "Integer", "Decrement", amount)
    cell.Value = self:op(link.graph, "Subtraction", get:pout("Cell Value"), by)
    local set = self:bb(link.graph, "Set Cell", nil, cell)
    self:splice(link, get, { get:output("Not Found") })
    self:link(get:output("Found"), set:input())
    self:link(set:output("Found"), link.target)
    self:link(set:output("Not Found"), link.target)
end
```

## Limits

- Within a pass the model does not see the edit: steps are provisional objects, and `m:find()`
  finds what the file had at the last `e:commit()`.
- Steps change one file. A mod that changes several files has a script per file; one that
  copies from another file opens it with `exec.open()`.
- A script copied from another file gets its flags and activation but no scene entries; an
  attribute the file edited lacks is not made; an object is found by name and class only (the
  first of several, with a warning).
- A patch replays on its input file only.
- `e:copy()` cannot copy a graph with a target (it can copy scripts, i.e. root graphs with no parent).
- A parameter holding a message or an attribute cannot take an object type.

-- The methods of the tables nmo.script.model() returns. The C side builds a
-- snapshot of the script model and the script index as plain tables that
-- refer to each other, and gives them these classes as metatables. This
-- chunk returns the classes, and join(); a script can add its own methods to
-- the classes.

local Model, Node, Io, Param, Operation, Link, Edge, Use, Object, Set =
    {}, {}, {}, {}, {}, {}, {}, {}, {}, {}
local classes = {
    Model = Model, Node = Node, Io = Io, Param = Param, Operation = Operation,
    Link = Link, Edge = Edge, Use = Use, Object = Object, Set = Set,
}
for _, class in pairs(classes) do
    class.__index = class
end

local function unnamed(name)
    return (name == nil or name == "") and "(unnamed)" or name
end

Node.__tostring = function(node) return node.label end
Operation.__tostring = function(op) return op.label end
Object.__tostring = function(object) return unnamed(object.name) .. "#" .. object.id end
Io.__tostring = function(io) return io.node.label .. "." .. unnamed(io.name) end
Param.__tostring = function(param)
    if param.owner == nil then
        return unnamed(param.name) .. "#" .. param.id
    end
    return param.owner.label .. "." .. unnamed(param.name)
end
Link.__tostring = function(link)
    return tostring(link.source) .. " -> " .. tostring(link.target)
end
Edge.__tostring = function(edge)
    return tostring(edge.source) .. (edge.kind == "write" and " => " or " -> ") ..
        tostring(edge.target)
end
Use.__tostring = function(use)
    return use.kind .. " " .. tostring(use:key_text()) .. " by " .. use.node.label
end

-- ---------------------------------------------------------------------------
-- Matching
-- ---------------------------------------------------------------------------

-- A criterion is a value the field must equal, a function the field must
-- satisfy, or a list of values (any of them).
local function matches(value, criterion)
    local kind = type(criterion)
    if kind == "function" then
        return criterion(value) and true or false
    elseif kind == "table" and getmetatable(criterion) == nil then
        for _, alternative in ipairs(criterion) do
            if value == alternative then
                return true
            end
        end
        return false
    end
    return value == criterion
end

local function matches_all(item, criteria)
    for field, criterion in pairs(criteria) do
        if not matches(item[field], criterion) then
            return false
        end
    end
    return true
end

local function filter(list, criteria)
    local found = {}
    for _, item in ipairs(list) do
        if criteria == nil or matches_all(item, criteria) then
            found[#found + 1] = item
        end
    end
    return found
end

-- The item of `list` named `key`, or at position `key`.
local function pick(list, key)
    if type(key) == "number" then
        return list[key]
    end
    for _, item in ipairs(list) do
        if item.name == key then
            return item
        end
    end
    return nil
end

-- ---------------------------------------------------------------------------
-- Nodes
-- ---------------------------------------------------------------------------

-- Every node of the subtree, the node first, depth first.
function Node:walk()
    local stack = { self }
    return function()
        local node = table.remove(stack)
        if node ~= nil then
            for i = #node.children, 1, -1 do
                stack[#stack + 1] = node.children[i]
            end
        end
        return node
    end
end

-- The nodes of the subtree matching every criterion: find{proto = "Timer"}.
function Node:find(criteria)
    local found = {}
    for node in self:walk() do
        if criteria == nil or matches_all(node, criteria) then
            found[#found + 1] = node
        end
    end
    return found
end

-- "Root/Graph/Node" by names.
function Node:path()
    local names = {}
    local node = self
    while node ~= nil do
        table.insert(names, 1, unnamed(node.name))
        node = node.parent
    end
    return table.concat(names, "/")
end

-- "Node#id in Root#id / Graph#id": where the node is.
function Node:where()
    local root, parent = self.root, self.parent
    if parent == nil then
        return self.label
    elseif parent == root then
        return self.label .. " in " .. root.label
    end
    return self.label .. " in " .. root.label .. " / " .. parent.label
end

function Node:input(key) return pick(self.inputs, key) end
function Node:output(key) return pick(self.outputs, key) end
function Node:pin(key) return pick(self.pins, key) end
function Node:pout(key) return pick(self.pouts, key) end
function Node:var(key) return pick(self.locals, key) end
function Node:setting(key) return pick(self.settings, key) end

-- The IOs the links from output `key` (every output when nil) activate.
function Node:next(key)
    local targets = {}
    local outputs = key == nil and self.outputs or { self:output(key) }
    for _, io in ipairs(outputs) do
        for _, link in ipairs(io.links) do
            targets[#targets + 1] = link.target
        end
    end
    return targets
end

-- The IOs whose links activate input `key` (every input when nil).
function Node:prev(key)
    local sources = {}
    local inputs = key == nil and self.inputs or { self:input(key) }
    for _, io in ipairs(inputs) do
        for _, link in ipairs(io.incoming) do
            sources[#sources + 1] = link.source
        end
    end
    return sources
end

-- The value input `key` takes, as Param:value() reads it.
function Node:value(key)
    local param = self:pin(key)
    if param == nil then
        return nil, "none"
    end
    return param:value()
end

-- ---------------------------------------------------------------------------
-- Parameters
-- ---------------------------------------------------------------------------

-- The value the parameter takes, how it gets it, and the parameter its inputs
-- lead to (its origin). How is
--   "saved"     the origin holds a value no output writes: the value is that
--   "written"   outputs write the origin at run time: the value is the one
--               it starts with
--   "computed"  the origin is an output or an operation result: no value
--   "none"      the input reads nothing: no value
function Param:value()
    local origin, how = self.origin, self.origin_kind
    if (how == "saved" or how == "written") and origin ~= nil then
        return origin.data, how, origin
    end
    return nil, how, origin
end

-- The value as text: the saved value, or where it is computed.
function Param:describe()
    local _, how, origin = self:value()
    if how == "saved" then
        return origin.text or "(empty)"
    elseif how == "written" then
        local writers = {}
        for _, writer in ipairs(origin:writers()) do
            writers[#writers + 1] = tostring(writer)
        end
        return (origin.text or "(empty)") .. ", written by " .. table.concat(writers, ", ")
    elseif how == "computed" and origin ~= nil then
        return "computed by " .. tostring(origin)
    end
    return "not connected"
end

-- The inputs reading the parameter.
function Param:readers()
    local readers = {}
    for _, edge in ipairs(self.out_edges) do
        if edge.kind == "read" then
            readers[#readers + 1] = edge.target
        end
    end
    return readers
end

-- The parameters an output writes.
function Param:writes()
    local written = {}
    for _, edge in ipairs(self.out_edges) do
        if edge.kind == "write" then
            written[#written + 1] = edge.target
        end
    end
    return written
end

-- The outputs writing the parameter.
function Param:writers()
    local writers = {}
    for _, edge in ipairs(self.in_edges) do
        if edge.kind == "write" then
            writers[#writers + 1] = edge.source
        end
    end
    return writers
end

-- The node holding the parameter, through the operation holding it.
function Param:node()
    local owner = self.owner
    if owner ~= nil and getmetatable(owner) == Operation then
        return owner.graph
    end
    return owner
end

-- ---------------------------------------------------------------------------
-- Uses
-- ---------------------------------------------------------------------------

-- What the use is about: the message name, the array or script, or the
-- name a lookup finds it by; nil when it is computed at run time.
function Use:key()
    if self.message ~= nil then
        return self.message
    end
    return self.object or self.object_name
end

function Use:key_text()
    local key = self:key()
    if key == nil then
        return "(unknown)"
    elseif type(key) == "string" then
        return '"' .. key .. '"'
    end
    return tostring(key)
end

-- Whether objects `a` and `b` (either may be only a name) are one object: the
-- same table, or of one name, and of one class when both say. The files of
-- a game share their objects by name.
local function same_object(a, a_name, b, b_name)
    if a ~= nil and a == b then
        return true
    end
    a_name = a ~= nil and a.name or a_name
    b_name = b ~= nil and b.name or b_name
    if a_name == nil or a_name == "" or a_name ~= b_name then
        return false
    end
    return a == nil or b == nil or a.class == nil or b.class == nil or a.class == b.class
end

-- Whether the send delivers its message to receiver `receiver` (a "wait"
-- use): true, false, or nil when that depends on what the scripts compute at
-- run time or on objects no loaded file holds. `set` (from join()) finds the
-- members of a group the send only knows by name.
function Use:reaches(receiver, set)
    if self.kind ~= "send" or receiver.kind ~= "wait" then
        return false
    end
    if self.message ~= nil and receiver.message ~= nil and self.message ~= receiver.message then
        return false
    end
    if self.message == nil or receiver.message == nil or self.route == "unknown" or
        receiver.route == "unknown" then
        return nil
    end
    local listener, listener_name = receiver.listener, receiver.route_name
    if self.route == "object" then
        return same_object(self.dest, self.route_name, listener, listener_name)
    elseif self.route == "group" then
        -- the group gets it too: Ballance's scripts on a group wait for what is
        -- sent to the group
        if same_object(self.dest, self.route_name, listener, listener_name) then
            return true
        end
        local group = self.dest
        if (group == nil or group.members == nil) and set ~= nil then
            group = set:object(self.route_name or (group and group.name), "CKGroup")
        end
        if group == nil or group.members == nil then
            return nil
        end
        for _, member in ipairs(group.members) do
            if same_object(member, nil, listener, listener_name) then
                return true
            end
        end
        return false
    elseif self.route == "broadcast" then
        if self.broadcast_class == nil then
            return true
        elseif listener == nil or listener.classes == nil then
            return nil
        end
        return listener.classes[self.broadcast_class] == true
    end
    return nil
end

function Use:is_message() return self.kind == "send" or self.kind == "wait" or self.kind == "message" end
function Use:is_array() return self.kind == "read" or self.kind == "write" end
function Use:is_script() return self.kind == "activate" or self.kind == "deactivate" end

-- ---------------------------------------------------------------------------
-- Model
-- ---------------------------------------------------------------------------

-- The node, IO, parameter, operation, link, or object of id `id`.
function Model:get(id)
    return self.by_id[id] or self.objects[id]
end

function Model:walk()
    local i = 0
    return function()
        i = i + 1
        return self.nodes[i]
    end
end

-- An object of the file named `name` (of class `class`, its name, when given),
-- any object, not only one the scripts use: the first in the file's order,
-- or nil. What names an object to an edit: a script's owner (e:graph), a
-- parameter's value (e:set). Needs a model of a file (exec.model(), exec.open(),
-- script.model(workspace)).
function Model:object(name, class)
    if self.file == nil then
        error("m:object() needs a model of a file (exec.model(), script.model(workspace))", 2)
    end
    for _, o in ipairs(require("nmo.script").objects_named(self.file, name)) do
        if class == nil or o.class == class then
            local known = self.objects[o.id] or self.by_id[o.id]
            if known ~= nil then
                return known
            end
            return setmetatable({ id = o.id, name = name, class = o.class, model = self }, Object)
        end
    end
    return nil
end

-- The nodes matching every criterion, in document order.
function Model:find(criteria)
    return filter(self.nodes, criteria)
end

-- The uses matching every criterion: uses{kind = "send"}.
function Model:find_uses(criteria)
    return filter(self.uses, criteria)
end

-- Groups `uses` by key, sorted by key text. Each group is
-- { key = ..., name = ..., <bucket> = {uses...} } with a bucket per kind.
local function group_uses(uses, predicate)
    local groups, order = {}, {}
    for _, use in ipairs(uses) do
        local key = use:key()
        if predicate(use) and key ~= nil then
            local group = groups[key]
            if group == nil then
                local name = type(key) == "string" and key or key.name
                group = { key = key, name = name }
                groups[key] = group
                order[#order + 1] = group
            end
            local bucket = group[use.kind]
            if bucket == nil then
                bucket = {}
                group[use.kind] = bucket
            end
            bucket[#bucket + 1] = use
        end
    end
    table.sort(order, function(a, b)
        if a.name ~= b.name then
            return a.name < b.name
        end
        return tostring(a.key) < tostring(b.key)
    end)
    return order
end

-- Each message: { name = ..., send = {uses...}, wait = {...}, message = {...} }.
function Model:messages()
    return group_uses(self.uses, Use.is_message)
end

-- Each data array: { key = object or name, name = ..., read = {...}, write = {...} }.
function Model:arrays()
    return group_uses(self.uses, Use.is_array)
end

-- Each script activated: { key = script node or name, name = ..., activate = {...},
-- deactivate = {...} }.
function Model:scripts()
    return group_uses(self.uses, Use.is_script)
end

-- The uses whose key is computed at run time.
function Model:unresolved()
    local found = {}
    for _, use in ipairs(self.uses) do
        if use:key() == nil then
            found[#found + 1] = use
        end
    end
    return found
end

-- "Root/Graph/Node" by names, a name earlier siblings have too followed by its
-- place among them ("Get Cell(2)"): stable while later nodes are added, and the
-- path nmo behavior run --record-uses, patch anchors and the diff analysis use.
function Node:name_path()
    local siblings = self.parent ~= nil and self.parent.children or self.model.roots
    local position = 0
    for _, other in ipairs(siblings) do
        if other.name == self.name then
            position = position + 1
        end
        if other == self then
            break
        end
    end
    local name = unnamed(self.name)
    if position > 1 then
        name = string.format("%s(%d)", name, position)
    end
    return self.parent ~= nil and self.parent:name_path() .. "/" .. name or name
end

-- Attach what a run saw (the list nmo behavior run --record-uses writes, or
-- the file's path) to the nodes it names: node.seen lists its entries, and a
-- use whose key the file does not tell gets use.seen, the keys the run saw:
-- the messages a send sent or a wait got, the arrays a cell block used.
-- Returns how many entries found their node, and how many did not.
function Model:annotate(evidence)
    if type(evidence) == "string" then
        evidence = dofile(evidence)
    end
    local by_path = {}
    for node in self:walk() do
        by_path[node:name_path()] = node
    end
    local matched, missed = 0, 0
    for _, entry in ipairs(evidence) do
        local node = by_path[entry.path]
        if node ~= nil and (entry.proto == nil or entry.proto == "" or node.proto == nil or
                            entry.proto == node.proto) then
            matched = matched + 1
            node.seen = node.seen or {}
            node.seen[#node.seen + 1] = entry
            for _, use in ipairs(node.uses or {}) do
                local fits = (entry.kind == "send" and use.kind == "send") or
                             (entry.kind == "receive" and use.kind == "wait") or
                             (entry.kind == "array" and use:is_array()) or
                             ((entry.kind == "activate" or entry.kind == "deactivate") and
                              use:is_script())
                if fits and use:key() == nil then
                    use.seen = use.seen or {}
                    local text = entry.value
                    if entry.object ~= nil and entry.object ~= "" then
                        text = text .. (entry.kind == "send" and " to " or " on ") .. entry.object
                    end
                    use.seen[text] = (use.seen[text] or 0) + (entry.count or 1)
                end
            end
        else
            missed = missed + 1
        end
    end
    return matched, missed
end

-- ---------------------------------------------------------------------------
-- Several files
-- ---------------------------------------------------------------------------

-- The models of several files of one game, joined: their objects by name,
-- and where each message goes from one file to another.
function classes.join(models)
    local set = setmetatable({ models = models, by_name = {} }, Set)
    for _, m in ipairs(models) do
        for _, object in pairs(m.objects) do
            local list = set.by_name[object.name]
            if list == nil then
                list = {}
                set.by_name[object.name] = list
            end
            list[#list + 1] = object
        end
    end
    return set
end

-- An object named `name` (of class `class` when given) in the files: one
-- with members first, for a group the files list in more than one place.
function Set:object(name, class)
    local found
    for _, object in ipairs(self.by_name[name] or {}) do
        if class == nil or object.class == class then
            if object.members ~= nil and #object.members > 0 then
                return object
            end
            found = found or object
        end
    end
    return found
end

-- Every use of the files matching the criteria, as Model:find_uses() does.
function Set:find_uses(criteria)
    local found = {}
    for _, m in ipairs(self.models) do
        for _, use in ipairs(m:find_uses(criteria)) do
            found[#found + 1] = use
        end
    end
    return found
end

-- The receivers send `send` reaches in the files, and those it may reach
-- (Use:reaches() is nil): two lists of "wait" uses.
function Set:receivers(send)
    local sure, maybe = {}, {}
    for _, receiver in ipairs(self:find_uses{ kind = "wait" }) do
        local reached = send:reaches(receiver, self)
        if reached then
            sure[#sure + 1] = receiver
        elseif reached == nil and (receiver.message == nil or send.message == nil or
                                   receiver.message == send.message) then
            maybe[#maybe + 1] = receiver
        end
    end
    return sure, maybe
end

-- The sends in the files that reach receiver `receiver`, and those that may.
function Set:senders(receiver)
    local sure, maybe = {}, {}
    for _, send in ipairs(self:find_uses{ kind = "send" }) do
        local reached = send:reaches(receiver, self)
        if reached then
            sure[#sure + 1] = send
        elseif reached == nil and (receiver.message == nil or send.message == nil or
                                   receiver.message == send.message) then
            maybe[#maybe + 1] = send
        end
    end
    return sure, maybe
end

-- Edits
-- ---------------------------------------------------------------------------

-- m:edit(plan) collects an edit of the file as the steps of an nmo.plan plan
-- (a new one when `plan` is nil; in nmo script run, require("nmo._executor").edit()
-- uses the run's own). The model stays a snapshot of the file before the edit:
-- what the edit makes are provisional objects (Step), named by the step that
-- makes them, whose ports (Port) go wherever a model item does. Arguments can
-- be model items, steps and ports, and Lua values for parameter values.

local Edit, Step, Port = {}, {}, {}

-- Errors point at the script's line that called into the edit, not at this file.
local LIBRARY = debug ~= nil and debug.getinfo(1, "S").source or nil
local function fail(message)
    local level = 2
    if LIBRARY ~= nil then
        local info = debug.getinfo(level, "S")
        while info ~= nil and (info.source == LIBRARY or info.what == "C") do
            level = level + 1
            info = debug.getinfo(level, "S")
        end
        if info == nil then level = 2 end
    end
    error(message, level)
end
Edit.__index, Step.__index, Port.__index = Edit, Step, Port
classes.Edit, classes.Step, classes.Port = Edit, Step, Port

function Model:edit(plan)
    local lib = require("nmo.plan")
    return setmetatable({
        model = self, lib = lib, plan = plan or lib.new(), steps = {}, catalog = self.catalog,
        pass = 1,
    }, Edit)
end

local function names_of(list, field)
    local names = {}
    for i, item in ipairs(list) do
        names[i] = field and item[field] or item
    end
    return table.concat(names, ", ")
end

-- The name at `key` (a name or a 1-based position) of a prototype list.
local function proto_name(list, key, field, what, step)
    if type(key) == "number" then
        local item = list[key]
        if item ~= nil then
            return field and item[field] or item
        end
    else
        for _, item in ipairs(list) do
            local name = field and item[field] or item
            if name == key then
                return name
            end
        end
    end
    fail(string.format("%s has no %s %s (it has: %s)", tostring(step), what, tostring(key),
                       names_of(list, field)))
end

function Step:__tostring()
    return string.format("%s[%d]", self.name or self.kind, self.index)
end

local function port(step, handle, kind, name)
    return setmetatable({ step = step, handle = handle, kind = kind, name = name }, Port)
end

function Port:__tostring()
    return tostring(self.step) .. "." .. (self.name or self.handle)
end

-- A step of an earlier pass (before e:commit()) is in the file now: find it in e.model.
local function check_pass(step)
    if step.pass ~= step.edit.pass then
        fail(string.format("%s was made before e:commit(); find it in the edit's model now",
                           tostring(step)))
    end
end

function Port:ref()
    check_pass(self.step)
    return { operation = self.step.index, handle = self.handle }
end

-- A port by name ("prefix:Name"), or by position ("prefix#k"), which also
-- tells apart ports that share a name
local function step_port(step, list, key, field, what, prefix, kind)
    local name = proto_name(list, key, field, what, step)
    if type(key) == "number" then
        return port(step, prefix .. "#" .. key, kind, name)
    end
    return port(step, prefix .. ":" .. name, kind, name)
end

function Step:input(key)
    return step_port(self, self.proto.inputs, key or 1, nil, "input", "input", "input")
end

function Step:output(key)
    return step_port(self, self.proto.outputs, key or 1, nil, "output", "output", "output")
end

function Step:outputs()
    local list = {}
    for i = 1, #self.proto.outputs do
        list[i] = self:output(i)
    end
    return list
end

function Step:pin(key)
    if key == "target" then
        return port(self, "target", "pin", "target")
    end
    return step_port(self, self.proto.pins, key, "name", "input parameter", "input_param", "pin")
end

function Step:pout(key)
    return step_port(self, self.proto.pouts, key or 1, "name", "output parameter", "output_param",
                     "pout")
end

-- A local of the block (its locals and settings, in the block's order): by
-- name, or by 1-based position.
function Step:var(key)
    if type(key) == "number" then
        return port(self, "local_param#" .. key, "local", "local " .. key)
    end
    return port(self, "local_param:" .. key, "local", key)
end

function Step:target()
    return self:pin("target")
end

-- The id of an item of a model of another file names whatever object of the
-- file edited has that id: never let one through. Items of the file's own
-- models (an earlier pass's too) share its file_key.
local function check_file(e, x, what)
    local m = type(x) == "table" and rawget(x, "model") or nil
    if m ~= nil and e.model ~= nil and m.file_key ~= e.model.file_key then
        fail(string.format("%s, as %s, is of another file (%s), not of the file edited: " ..
                           "e:copy() brings it over", tostring(x), what or "an argument",
                           m.name or m.path or "another model"))
    end
end

-- What a model item, step or port is to an nmo.plan function: an id or a step reference.
local function ref_of(e, x, what)
    if type(x) == "number" then
        return x
    end
    local class = getmetatable(x)
    if class == Port then
        return x:ref()
    elseif class == Step then
        check_pass(x)
        if x.kind == "param" then
            return { operation = x.index, handle = "parameter" }
        elseif x.kind == "operation" then
            return { operation = x.index, handle = "out" }
        elseif x.kind == "io" then
            return { operation = x.index, handle = "io" }
        end
        fail(string.format("%s is a new %s; name one of its ports (:input(), :pin(), ...) as %s",
                            tostring(x), x.kind, what or "this argument"))
    elseif type(x) == "table" and x.id ~= nil then
        check_file(e, x, what)
        return x.id
    end
    fail("expected a model item, a step or a port as " .. (what or "argument") .. ", got " ..
          tostring(x))
end

local function id_of(e, x, what)
    if type(x) == "number" then
        return x
    elseif type(x) == "table" and x.id ~= nil and getmetatable(x) ~= Step and getmetatable(x) ~= Port then
        check_file(e, x, what)
        return x.id
    end
    fail("expected an object of the file as " .. what .. ", got " .. tostring(x))
end

-- A graph as a step's place: the id of a graph of the file, or a new graph
-- (the step of e:graph()). Steps keep it to find the graph their links go in.
local function graph_key(e, x, what)
    if getmetatable(x) == Step then
        if x.kind ~= "graph" then
            fail(string.format("%s is a new %s, not a graph, as %s", tostring(x), x.kind, what))
        end
        return x
    end
    return id_of(e, x, what)
end

-- A graph to an nmo.plan function: an id, or the new graph's step reference.
local function graph_ref(e, x, what)
    local key = graph_key(e, x, what)
    if type(key) == "number" then
        return key
    end
    check_pass(key)
    return { operation = key.index, handle = "node" }
end

-- Something that gives a parameter its value by a connection, not a value.
local function is_source(x)
    local class = getmetatable(x)
    return class == Port or class == Step or class == Param
end

-- A Lua value as the text nmo.plan writes parameters from.
local function value_text(v)
    local kind = type(v)
    if kind == "string" then
        return v
    elseif kind == "boolean" then
        return v and "true" or "false"
    elseif kind == "number" then
        return math.type(v) == "integer" and tostring(v) or string.format("%.9g", v)
    elseif kind == "table" and v.id ~= nil then
        return "#" .. v.id -- an object (an array, an entity, ...)
    elseif kind == "table" then
        -- as values print: "(1, 0, 0, 1)", a color's channels from 0 to 1, a box
        -- "((0, 0, 0), (1, 1, 1))" (CK's bare "255,0,0,255" is a color in bytes)
        local parts = {}
        for i, n in ipairs(v) do
            parts[i] = value_text(n)
        end
        return "(" .. table.concat(parts, ", ") .. ")" -- a vector, a color, ...
    end
    fail("cannot write " .. tostring(v) .. " as a parameter value")
end

local function add_step(e, kind, fields)
    fields.edit, fields.index, fields.kind, fields.pass = e, e.lib.count(e.plan), kind, e.pass
    local step = setmetatable(fields, Step)
    e.steps[step.index] = step
    return step
end

-- A building block prototype: a catalog entry, or its name or GUID.
function Edit:block(proto)
    if type(proto) == "table" and proto.guid ~= nil and proto.pins ~= nil then
        return proto
    end
    local found, why = self.catalog:block(proto)
    if found == nil then
        fail(why)
    end
    return found
end

-- The graph a link between `from` and `to` goes in.
local function graphs_of(x)
    local class = getmetatable(x)
    if class == Port then
        return { x.step.graph }
    elseif class == Step and x.kind == "io" then
        -- a new graph's IO: inside it, and in the graph holding it
        return { x.owner, x.outer }
    elseif class == Io then
        -- an IO of a node links in the graph holding it; a graph's own IO also inside it
        local list = {}
        if x.node.parent ~= nil then list[#list + 1] = x.node.parent.id end
        if x.node.kind ~= "BB" then list[#list + 1] = x.node.id end
        return list
    end
    return {}
end

local function link_graph(from, to)
    local a, b = graphs_of(from), graphs_of(to)
    for _, g in ipairs(a) do
        for _, h in ipairs(b) do
            if g == h then return g end
        end
    end
    fail(string.format("%s and %s are in no common graph; pass the graph", tostring(from),
                        tostring(to)))
end

-- Set parameter `target` (a model parameter, or a pin of a new node) to a Lua
-- value. `options` as nmo.plan takes them: { manager_entry = { policy =
-- "create_missing" } } makes a message (or attribute) a name names when the
-- file has none.
-- What an object (a model item, a new node or graph, IO or parameter) is
-- to an nmo.plan function: an id or a step reference.
local function object_ref(e, x, what)
    if getmetatable(x) == Step and (x.kind == "node" or x.kind == "graph") then
        check_pass(x)
        return { operation = x.index, handle = "node" }
    end
    return ref_of(e, x, what)
end

function Edit:set(target, value, options)
    local ref = ref_of(self, target, "the parameter to set")
    if getmetatable(value) == Step or getmetatable(value) == Port then
        -- an object the plan makes: a parameter holding an object holds it
        self.lib.set_parameter_object(self.plan, ref, object_ref(self, value, "the object"))
        return
    end
    check_file(self, value, "the value") -- an object of the file: "#id"
    local text = value_text(value)
    if type(ref) == "table" then
        self.lib.set_parameter_value_from_handle(self.plan, ref.operation, ref.handle, text, options)
    else
        self.lib.set_parameter_value(self.plan, ref, text, options)
    end
end

-- Leave input `target` reading nothing (its value local goes, unless used elsewhere).
function Edit:disconnect(target)
    self.lib.disconnect_parameter(self.plan, ref_of(self, target, "the input to disconnect"))
end

-- Give parameter `target` the value `source` (a parameter of the file, or a
-- step) holds, as stored: bytes, an object, a message, or a value a Lua value
-- cannot carry (a curve, a collection).
function Edit:copy_value(target, source)
    self.lib.copy_parameter_value(self.plan, ref_of(self, target, "the parameter to set"),
                                  ref_of(self, source, "the parameter to copy"))
end

-- Give `target` (a block or graph, or an input) the attributes `source` has:
-- a behavior's flags, priority, compatible class and block version; an
-- input's enabled state.
function Edit:copy_attributes(target, source)
    self.lib.copy_attributes(self.plan, object_ref(self, target, "the target"),
                             object_ref(self, source, "the source"))
end

-- Write raw bytes (a parameter's `bytes`) into a parameter.
function Edit:set_bytes(target, bytes)
    local ref = ref_of(self, target, "the parameter to set")
    if type(ref) == "table" then
        self.lib.set_parameter_bytes_from_handle(self.plan, ref.operation, ref.handle, bytes,
                                                 { resize = true })
    else
        self.lib.set_parameter_bytes(self.plan, ref, bytes, { resize = true })
    end
end

-- Give a parameter another type (a name, "Integer", or a GUID): a new block's
-- input whose type its prototype leaves open (Op, Test, Identity, ...), say;
-- an input's own value local takes the type too. A value a parameter holds
-- becomes the new type's zero.
function Edit:retype(target, type_name)
    local guid = type_name
    if not tostring(type_name):match("^{?%x+%-%x+}?$") then
        local why
        guid, why = self.catalog:type(type_name)
        if guid == nil then fail(why) end
    end
    self.lib.set_parameter_type(self.plan, ref_of(self, target, "the parameter to retype"), guid)
end

-- Make `target` read `source`.
function Edit:connect(source, target)
    self.lib.connect_parameter(self.plan, ref_of(self, source, "the source"), ref_of(self, target, "the target"))
end

-- Give `target` a value: connect it to a parameter or port, or write a Lua value.
function Edit:assign(target, value)
    if is_source(value) then
        self:connect(value, target)
    else
        self:set(target, value)
    end
end

-- A new targetable block given no target: add_node makes it a Target input,
-- which CK makes only for a block told to use a target (CKBehavior::UseTarget);
-- without it the block acts on its script's owner.
local function drop_target(e, node)
    e.lib.remove_parameter(e.plan, node:target():ref(), true)
end

-- The add_node step alone: a block of prototype `proto`, a targetable one
-- with its Target input.
local function new_block(e, graph, proto, name, options)
    local p = e:block(proto)
    local key = graph_key(e, graph, "the graph")
    e.lib.add_node(e.plan, graph_ref(e, key, "the graph"), p.guid, name or p.name, options)
    return add_step(e, "node", { proto = p, name = name or p.name, graph = key })
end

-- A new building block in `graph`: e:bb(graph, "Get Cell", "name", { ["Row Index"] = 0, target = array_param }).
-- `options` as nmo.plan's add_node takes them ({ no_defaults = true }: its
-- inputs read nothing, rather than a local holding the prototype's default).
-- A targetable block given no `target` acts on its script's owner, as one
-- Virtools Dev makes does.
function Edit:bb(graph, proto, name, values, options)
    local node = new_block(self, graph, proto, name, options)
    local p = node.proto
    values = values or {}
    for key in pairs(values) do
        if key ~= "target" then node:pin(key) end -- fails early on a misspelled input
    end
    if values.target ~= nil then
        self:assign(node:target(), values.target)
    elseif p.targetable then
        drop_target(self, node)
    end
    for _, pin in ipairs(p.pins) do -- in the prototype's order, so the plan is the same each run
        if values[pin.name] ~= nil then
            self:assign(node:pin(pin.name), values[pin.name])
        end
    end
    return node
end

-- A new local parameter of `owner` (a graph or node of the file, or a new
-- graph): e:param(graph, "Integer", "Penalty", 200). `kind` "input" or
-- "output" makes an input or output parameter of a graph instead, "setting"
-- a local flagged as a setting, "this" a graph's "This" (no type).
function Edit:param(owner, type_name, name, value, kind)
    local guid, why
    if kind == "this" then
        guid = "" -- a graph's "This": no type
    else
        guid, why = self.catalog:type(type_name)
        if guid == nil then fail(why) end
    end
    local key = graph_key(self, owner, "the owner")
    self.lib.add_parameter(self.plan, graph_ref(self, key, "the owner"), kind or "local", guid, name)
    local param = add_step(self, "param", { name = name, graph = key })
    if value ~= nil then
        self:set(param, value)
    end
    return param
end

-- The add_graph step alone: a graph with no IOs, or a script with no input.
local function new_graph(e, parent, name)
    if parent == nil then
        -- a script of no object, as a behavior file holds
        e.lib.add_graph(e.plan, 0, name or "Script")
        return add_step(e, "graph", { name = name or "Script", script = true })
    end
    local key = graph_key(e, parent, "the parent graph")
    e.lib.add_graph(e.plan, graph_ref(e, key, "the parent graph"), name or "Graph")
    -- a parent that is no behavior of the file and no new graph owns scripts
    local script = type(key) == "number" and e.model.by_id[key] == nil
    return add_step(e, "graph", { name = name or (script and "Script" or "Graph"), graph = key,
                                  script = script })
end

-- A new empty graph in `parent` (a graph of the file, or a new one), or a new
-- script of `parent` when it is an object with scripts (a level, a group, an
-- entity ...), or of no object when `parent` is nil (as a behavior file
-- holds one): add IOs (e:io), parameters (e:param), blocks, graphs,
-- operations and links to it. A script gets the input that starts it, as
-- Virtools Dev makes one: `script.start`, its "Start", which the engine
-- activates when the script starts; link it to the script's first blocks.
function Edit:graph(parent, name)
    local graph = new_graph(self, parent, name)
    if graph.script then
        graph.start = self:io(graph, "input", "Start")
    end
    return graph
end

-- A new behavior input or output ("input", "output") of a graph (of the file, or new).
function Edit:io(graph, kind, name)
    if kind ~= "input" and kind ~= "output" then
        fail("an IO is an \"input\" or an \"output\", not " .. tostring(kind))
    end
    local key = graph_key(self, graph, "the graph")
    self.lib.add_io(self.plan, graph_ref(self, key, "the graph"), kind, name)
    local outer = getmetatable(key) == Step and key.graph or nil
    if outer == nil and type(key) == "number" then
        local node = self.model:get(key)
        outer = node ~= nil and node.parent ~= nil and node.parent.id or nil
    end
    return add_step(self, "io", { name = name, owner = key, outer = outer, graph = key })
end

-- A literal input of an operation, { value = 200 } (type from the value, or
-- `type`, `name`): a new local of the graph holding it.
local function literal_type(value)
    if math.type(value) == "integer" then return "Integer" end
    if type(value) == "number" then return "Float" end
    if type(value) == "boolean" then return "Boolean" end
    if type(value) == "string" then return "String" end
    fail("give the type of literal " .. tostring(value) .. ": { value = ..., type = ... }")
end

local function operation_input(e, graph, x, what)
    if x == nil then
        return nil
    end
    if type(x) == "table" and getmetatable(x) == nil and x.id == nil and x.value ~= nil then
        x = e:param(graph, x.type or literal_type(x.value), x.name or "Value", x.value)
    end
    return ref_of(e, x, what)
end

-- A new parameter operation in `graph`: e:op(graph, "Subtraction", a, b), an
-- input a parameter, a port, or a literal { value = 200 }; its result is the step itself.
function Edit:op(graph, operation, a, b, result_type, input_types)
    local guid, why = self.catalog:operation(operation)
    if guid == nil then fail(why) end
    local result
    if result_type ~= nil then
        result, why = self.catalog:type(result_type)
        if result == nil then fail(why) end
    end
    local slots = {}
    for i = 1, 2 do
        if input_types ~= nil and input_types[i] ~= nil then
            slots[i], why = self.catalog:type(input_types[i])
            if slots[i] == nil then fail(why) end
        end
    end
    local key = graph_key(self, graph, "the graph")
    local in1 = operation_input(self, key, a, "the first input")
    local in2 = operation_input(self, key, b, "the second input")
    self.lib.add_operation(self.plan, graph_ref(self, key, "the graph"), guid, in1, in2, nil, result,
                           slots[1], slots[2])
    return add_step(self, "operation", { name = operation, graph = key })
end

-- Activate `to` from `from`, `delay` frames later.
function Edit:link(from, to, delay, graph)
    local key = graph ~= nil and graph_key(self, graph, "the graph") or link_graph(from, to)
    self.lib.add_behavior_link(self.plan, graph_ref(self, key, "the graph"),
                               ref_of(self, from, "the link source"), ref_of(self, to, "the link target"),
                               delay or 0)
    return add_step(self, "link", { name = "link", graph = key })
end

-- Give a link of the file another source and/or target (nil keeps that end);
-- the link keeps its place among its graph's links, the order activations
-- go along them.
function Edit:rewire(link, from, to)
    check_file(self, link, "the link")
    self.lib.rewire_behavior_link(self.plan, link.id,
                                  from ~= nil and ref_of(self, from, "the link source") or 0,
                                  to ~= nil and ref_of(self, to, "the link target") or 0)
end

function Edit:unlink(link)
    check_file(self, link, "the link")
    self.lib.remove_behavior_link(self.plan, link.graph.id, link.id)
end

function Edit:remove(node)
    -- a script goes off its owner's scripts; one of no object has none
    local parent = node.parent or node.owner
    check_file(self, node, "the node to remove")
    self.lib.remove_node(self.plan, parent ~= nil and parent.id or 0, node.id)
end

local function as_input(x)
    return getmetatable(x) == Step and x:input(1) or x
end

local function as_outputs(x)
    if getmetatable(x) == Step then return x:outputs() end
    if getmetatable(x) == Port or getmetatable(x) == Io then return { x } end
    return x
end

-- Put new blocks on `link`: its source activates `entry` (a new node's first
-- input, or a port) with the link's delay, and each of `exits` (a new node's
-- outputs, or a list of ports; default all of entry's outputs) activates the
-- link's target.
function Edit:splice(link, entry, exits)
    local graph = link.graph.id
    self:unlink(link)
    self:link(link.source, as_input(entry), link.delay, graph)
    for _, exit in ipairs(as_outputs(exits or entry)) do
        self:link(exit, link.target, 0, graph)
    end
end

-- Put new blocks after `output` (an IO of the file): it activates `entry`,
-- and the exits activate what it activated, with those links' delays.
function Edit:insert_after(output, entry, exits)
    local links = output.links or {}
    local graph = links[1] ~= nil and links[1].graph.id or link_graph(output, as_input(entry))
    for _, link in ipairs(links) do
        self:unlink(link)
    end
    self:link(output, as_input(entry), 0, graph)
    for _, link in ipairs(links) do
        for _, exit in ipairs(as_outputs(exits or entry)) do
            self:link(exit, link.target, link.delay, graph)
        end
    end
end

-- Remove `node`, linking what activated its input `input` (default the first)
-- straight to what its output `output` (default the first) activated.
function Edit:bypass(node, input, output)
    local into, out_of = node:input(input or 1), node:output(output or 1)
    local graph = node.parent.id
    for _, incoming in ipairs(into.incoming or {}) do
        for _, outgoing in ipairs(out_of.links or {}) do
            self:link(incoming.source, outgoing.target, incoming.delay + outgoing.delay, graph)
        end
    end
    self:remove(node)
end

-- Let `link` through only while `condition` (a parameter, a port, or a value)
-- is true: a Binary Switch on the link; its False output activates `otherwise`.
function Edit:guard(link, condition, otherwise, name)
    local switch = self:bb(link.graph.id, "Binary Switch", name or "Guard", { Condition = condition })
    self:splice(link, switch, { switch:output("True") })
    if otherwise ~= nil then
        self:link(switch:output("False"), otherwise, 0, link.graph.id)
    end
    return switch
end

-- Run the steps so far. In nmo script run (an edit of exec.edit()) they run in
-- the run's transaction, and the edit moves on to the file they made: e.model is
-- its model, found by name as before, and further steps build on it; the
-- steps made so far are spent. Returns the new model.
-- Elsewhere, run the plan on `workspace` with nmo.plan.execute (options as it
-- takes them) and return its report.
function Edit:commit(workspace, options)
    if self.flush ~= nil and workspace == nil then
        self.flush()
        local exec = require("nmo._executor")
        self.pass = self.pass + 1
        self.model = exec.model()
        self.catalog = self.model.catalog
        self.plan = exec.plan()
        self.steps = {}
        return self.model
    end
    if workspace == nil then
        return nil
    end
    return self.lib.execute(self.plan, workspace, options)
end

-- Note something an edit could not do as asked (a copy's input with nothing
-- to read in the file edited, say): printed to stderr, and kept in
-- e.warnings. Returns the message.
function Edit:warn(message)
    self.warnings = self.warnings or {}
    self.warnings[#self.warnings + 1] = message
    if io ~= nil and io.stderr ~= nil then
        io.stderr:write("warning: ", message, "\n")
    else
        print("warning: " .. message)
    end
    return message
end

-- Copy nodes of the file (a building block or a graph, or a list of them):
-- each copy, in `graph` (default the original's graph; a graph of the file or
-- a new one) and named as the original plus `suffix`, is made as its original
-- is. A building block has its original's prototype, the types it gives the
-- parameters its prototype leaves open, its input values and its settings. A
-- graph has its original's IOs, parameters (with their values), operations
-- and links, and a copy of each node in it, graphs too, as deep as they go.
-- An input the original reads from something copied reads the copy; one with
-- a value of its own (a local of its graph only it reads) gets that value;
-- any other reads the same parameter as the original. An output writes the
-- copies of what its original writes, or the same parameters. Links between
-- copied nodes are copied with their delays. Returns a table: original node ->
-- its copy (a step), for the nodes given; and one of every node, IO and
-- parameter copied -> its copy, to move what reads the originals to them.
--
-- Nodes of another file's model (exec.open()) are copied into this file:
-- `graph` is then required. Values come with the copies (an object they name
-- is this file's object of the same name and class, a message this file's of
-- the same name), and what they read outside the nodes copied is this file's
-- parameter at the same path of names. What this file lacks is left out with
-- a warning (e:warn()); the third value returned is the warnings.
function Edit:copy(nodes, graph, suffix)
    if getmetatable(nodes) == Node then
        nodes = { nodes }
    end
    local script = require("nmo.script")
    local source = nodes[1] ~= nil and nodes[1].model or nil
    for _, node in ipairs(nodes) do
        if node.model == nil or source == nil or node.model.file_key ~= source.file_key then
            fail("e:copy() copies nodes of one file at a time")
        end
    end
    -- from another file: what names its objects is carried, not named by id
    local cross = source ~= nil and source.file_key ~= self.model.file_key
    local file = cross and source.file or nil
    local warned_at = #(self.warnings or {})
    if cross then
        if graph == nil then
            fail(string.format("%s is of another file (%s): give e:copy() the graph (or, for " ..
                               "a script, the object) of this file to copy it into",
                               tostring(nodes[1]), source.name or "another model"))
        end
        if file == nil or self.model.file == nil then
            fail("e:copy() from another file reads both files: open the source with exec.open() " ..
                 "(or nmo.script.model(workspace)), and edit a model that has its file too")
        end
    end
    local made = {}     -- original node, IO, or parameter -> its copy (a step or a port)
    local graph_pin = {} -- a graph's input parameter -> its copy (also when a block shares it)
    local shared = {}    -- inputs a block shares with its graph's interface
    local top = {}      -- the nodes given -> their copy
    local order = {}    -- every node copied, parents first
    for _, node in ipairs(nodes) do
        if node.kind ~= "BB" and node.kind ~= "Graph" and node.kind ~= "Script" then
            fail(string.format("%s is a %s; e:copy() copies building blocks, graphs and scripts",
                               tostring(node), node.kind))
        end
        top[node] = true
    end
    local function same_type(a, b)
        return a ~= nil and b ~= nil and a:gsub("[{}]", ""):upper() == b:gsub("[{}]", ""):upper()
    end
    -- an object of the other file: this file's of the same name and class
    local function object_like(object, where)
        -- its class as the other file has it (a graph's table holds its
        -- compatible class as class_id, not its own)
        local class_id
        for _, o in ipairs(script.objects_named(file, object.name or "")) do
            if o.id == object.id then class_id = o.class_id end
        end
        local found = {}
        for _, o in ipairs(script.objects_named(self.model.file, object.name or "")) do
            if o.class_id == class_id then found[#found + 1] = o.id end
        end
        if #found == 0 then
            self:warn(string.format("%s: %s is not in %s; it holds none", where, tostring(object),
                                    self.model.name or "the file edited"))
        elseif #found > 1 then
            self:warn(string.format("%s: %s has %d namesakes of its class in %s; the first", where,
                                    tostring(object), #found, self.model.name or "the file edited"))
        end
        return found[1]
    end
    local attribute_types
    -- the value `param` of the other file holds, as stored, carried in steps
    local function carry_value(target, param)
        local stored = script.stored(file, param.id)
        local mode = stored ~= nil and stored.mode or "none"
        if mode == "buffer" then
            self:set_bytes(target, param.bytes or "")
        elseif mode == "object" then
            if type(param.data) == "table" and made[param.data] == nil then
                local id = object_like(param.data, tostring(param))
                if id ~= nil then
                    self.lib.set_parameter_object(self.plan, ref_of(self, target, "the parameter"), id)
                end
            end
        elseif mode == "manager" and param.type == "Message" and type(param.data) == "string" then
            -- this file's message of the name, made when it has none
            self:set(target, param.data, { manager_entry = { policy = "create_missing" } })
        elseif mode == "manager" and stored.entry ~= nil then
            attribute_types = attribute_types or script.attribute_types(self.model.file)
            if attribute_types[stored.entry] ~= nil then
                self:set(target, stored.entry)
            else
                self:warn(string.format("%s: attribute \"%s\" is not in %s; it holds none",
                                        tostring(param), stored.entry,
                                        self.model.name or "the file edited"))
            end
        elseif mode == "manager" then
            self:set(target, param.text) -- "manager{guid} = n": an entry with no name (a font)
        elseif mode == "subchunk" and stored.chunk ~= nil then
            self.lib.set_parameter_subchunk(self.plan, ref_of(self, target, "the parameter"),
                                            stored.chunk)
        end
    end
    local function copy_value(target, param)
        if cross then
            carry_value(target, param)
        else
            self:copy_value(target, param) -- as stored: a curve, a collection, a message too
        end
        if type(param.data) == "table" and made[param.data] ~= nil then
            self:set(target, made[param.data]) -- an object copied too: its copy
        end
    end
    local function copy_attributes(copy, original)
        if cross then
            self.lib.set_attributes(self.plan, object_ref(self, copy, "the copy"),
                                    script.attributes(file, original.id))
        else
            self:copy_attributes(copy, original)
        end
    end
    -- a parameter outside the nodes copied: itself, or from another file
    -- this file's at the same path of names (nil and a warning when it has none)
    local source_paths, target_paths
    local function outside(param, reader)
        if not cross then return param end
        if target_paths == nil then
            source_paths = script.paths(file)
            target_paths = {}
            for id, path in pairs(script.paths(self.model.file)) do target_paths[path] = id end
        end
        local path = source_paths[param.id]
        local id = path ~= nil and target_paths[path] or nil
        local found = id ~= nil and self.model:get(id) or nil
        if found == nil or (found.type_guid ~= param.type_guid and param.type_guid ~= nil) then
            self:warn(string.format("%s: %s is not in %s%s; left unconnected", reader,
                                    path or tostring(param), self.model.name or "the file edited",
                                    found ~= nil and " as a " .. tostring(param.type) or ""))
            return nil
        end
        return found
    end

    -- the nodes, their IOs and parameters
    local function make(node, into, name)
        order[#order + 1] = node
        if node.kind == "BB" then
            -- every input is set from the original's, so no prototype defaults;
            -- settings flagged as the original's are (most files flag none)
            local proto_settings = 0
            for _, slot in ipairs(self:block(node.proto_guid).block_locals or {}) do
                if slot.setting then proto_settings = proto_settings + 1 end
            end
            local copy = new_block(self, into, node.proto_guid, name, {
                no_defaults = true,
                plain_settings = proto_settings > 0 and #(node.settings or {}) == 0,
            })
            made[node] = copy
            local node_ref = { operation = copy.index, handle = "node" }
            -- The block's IOs and parameters as the original has them: the
            -- prototype's while their names match in turn, then the original's
            -- own (a block with variable inputs, or settings that change them)
            local function align(originals, protos, field, port_of, add, remove)
                local k = 0
                while k < #originals and k < #protos and
                      (originals[k + 1].name or "") == (field and protos[k + 1][field] or protos[k + 1]) do
                    k = k + 1
                end
                for i = 1, k do made[originals[i]] = port_of(i) end
                for i = k + 1, #protos do remove(port_of(i), i) end
                for i = k + 1, #originals do
                    made[originals[i]] = add(originals[i])
                end
                return k
            end
            local function add_io(kind)
                return function(io)
                    self.lib.add_io(self.plan, node_ref, kind, io.name)
                    return add_step(self, "io", { name = io.name, owner = copy.graph,
                                                  outer = copy.graph, graph = copy.graph })
                end
            end
            local function add_param(kind)
                return function(param)
                    self.lib.add_parameter(self.plan, node_ref, kind, param.type_guid, param.name)
                    return add_step(self, "param", { name = param.name, graph = copy.graph })
                end
            end
            local function remove_io(port)
                self.lib.remove_io(self.plan, port:ref(), true)
            end
            local proto = copy.proto
            align(node.inputs or {}, proto.inputs, nil, function(i) return copy:input(i) end,
                  add_io("input"), remove_io)
            align(node.outputs or {}, proto.outputs, nil, function(i) return copy:output(i) end,
                  add_io("output"), remove_io)
            if node.target ~= nil then
                made[node.target] = copy:target()
                if proto.target_type ~= nil and not same_type(node.target.type_guid, proto.target_type) then
                    self:retype(made[node.target], node.target.type_guid)
                end
            elseif proto.targetable then
                drop_target(self, copy) -- saved without a target
            end
            local pins = align(node.pins or {}, proto.pins, "name",
                               function(i) return copy:pin(i) end, add_param("input"),
                               function(port) self.lib.remove_parameter(self.plan, port:ref(), true) end)
            local pouts = align(node.pouts or {}, proto.pouts, "name",
                                function(i) return copy:pout(i) end, add_param("output"),
                                function(port) self.lib.remove_parameter(self.plan, port:ref(), true) end)
            -- attributes a new block of the prototype would not have
            local flags = ((proto.flags or 0) | 0x8008) & ~0x2 -- BUILDINGBLOCK, USEFUNCTION, not SCRIPT
            local version = (proto.version ~= nil and proto.version ~= 0) and proto.version or 65536
            if node.flags ~= flags or (node.priority or 0) ~= 0 or node.version ~= version or
               (proto.class_id ~= nil and node.class_id ~= proto.class_id) then
                copy_attributes(copy, node)
            end
            -- types the original gives parameters its prototype leaves open
            for i = 1, pins do
                local pin = node.pins[i]
                if not same_type(pin.type_guid, proto.pins[i].type_guid) then
                    self:retype(made[pin], pin.type_guid) -- its own value local too
                end
            end
            for i = 1, pouts do
                local pout = node.pouts[i]
                if not same_type(pout.type_guid, proto.pouts[i].type_guid) then
                    self:retype(made[pout], pout.type_guid)
                end
            end
            -- its locals and settings, in the prototype's order as far as it
            -- has the original's, then the original's own
            local originals = {}
            for _, list in ipairs({ node.locals or {}, node.settings or {} }) do
                for _, param in ipairs(list) do originals[#originals + 1] = param end
            end
            local slots = proto.block_locals or {}
            local kept = align(originals, slots, "name", function(i) return copy:var(i) end,
                               function(param)
                                   return add_param(param.setting and "setting" or "local")(param)
                               end,
                               function(port) self.lib.remove_parameter(self.plan, port:ref(), true) end)
            for i = 1, kept do
                if not same_type(originals[i].type_guid, slots[i].type_guid) then
                    self:retype(made[originals[i]], originals[i].type_guid)
                end
            end
            return
        end
        if node.target ~= nil then
            fail(string.format("%s has a target; e:copy() copies graphs without one", tostring(node)))
        end
        local copy = new_graph(self, into, name) -- the original's IOs follow
        made[node] = copy
        -- a new graph has no flags, priority or version, and its parent's class
        local parent_class = node.parent ~= nil and node.parent.class_id or node.class_id
        if node.flags ~= 0 or (node.priority or 0) ~= 0 or node.version ~= 0 or
           node.class_id ~= parent_class then
            copy_attributes(copy, node)
        end
        for _, io in ipairs(node.inputs or {}) do made[io] = self:io(copy, "input", io.name) end
        for _, io in ipairs(node.outputs or {}) do made[io] = self:io(copy, "output", io.name) end
        for _, list in ipairs({ node.inputs or {}, node.outputs or {} }) do
            for _, io in ipairs(list) do
                if io.active then copy_attributes(made[io], io) end -- a script's start
            end
        end
        for _, pout in ipairs(node.pouts or {}) do
            made[pout] = self:param(copy, pout.type_guid, pout.name, nil, "output")
        end
        for _, param in ipairs(node.locals or {}) do
            if param.type_guid ~= nil then
                made[param] = self:param(copy, param.type_guid, param.name)
            else
                made[param] = self:param(copy, nil, param.name, nil, "this")
            end
        end
        for _, child in ipairs(node.children or {}) do
            make(child, copy, child.name)
        end
        -- its inputs, in their order: its own, or a block's it shows on its
        -- interface (one parameter both list, as Virtools Dev saves an
        -- exported one)
        local held = {}
        for _, child in ipairs(node.children or {}) do
            for _, pin in ipairs(child.pins or {}) do held[pin] = true end
        end
        for _, pin in ipairs(node.pins or {}) do
            if held[pin] and made[pin] ~= nil then
                shared[pin] = true
                self.lib.list_parameter(self.plan, { operation = copy.index, handle = "node" },
                                        ref_of(self, made[pin], "the input"))
                graph_pin[pin] = made[pin]
            else
                graph_pin[pin] = self:param(copy, pin.type_guid, pin.name, nil, "input")
                made[pin] = graph_pin[pin]
            end
        end
    end
    for _, node in ipairs(nodes) do
        local name = node.name ~= "" and node.name .. (suffix or "") or nil
        make(node, graph or node.parent or node.owner, name)
    end

    -- where a copy reads `param` from: its copy, or the parameter outside
    local function source_of(param, reader)
        return made[param] or outside(param, reader)
    end

    -- the operations of the graphs copied, in their order: made with the
    -- types they have, their inputs connected below (one may read another's
    -- result made after it)
    local operations = {}
    for _, node in ipairs(order) do
        for _, op in ipairs(node.operations or {}) do
            local copy = self:op(made[op.graph], op.guid, nil, nil, op.out and op.out.type_guid,
                                 { op.in1 and op.in1.type_guid, op.in2 and op.in2.type_guid })
            if op.out ~= nil then made[op.out] = copy end
            operations[#operations + 1] = { op = op, copy = copy }
        end
    end

    -- what the inputs read
    local function copy_input(node, param)
        local port = made[param]
        if node.kind == "BB" and shared[param] then
            return -- the input its graph shows: its source comes with the graph's
        end
        if node.kind ~= "BB" then
            port = graph_pin[param] or port
        end
        local source = param.source
        if source == nil then
            return -- the copy reads nothing either
        end
        if made[source] ~= nil then
            self:connect(made[source], port)
        elseif source.role == "local" and source.owner == node.parent and #source:readers() == 1 and
               source.type_guid ~= nil then
            -- the input's own value, in a graph not copied: a local of its own
            local value = self:param(graph or node.parent, source.type_guid, source.name)
            copy_value(value, source)
            self:connect(value, port)
        else
            local found = outside(source, tostring(param))
            if found ~= nil then self:connect(found, port) end
        end
    end
    for _, entry in ipairs(operations) do
        for _, slot in ipairs({ "in1", "in2" }) do
            local input = entry.op[slot]
            if input ~= nil and input.source ~= nil then
                local found = source_of(input.source, tostring(entry.op) .. "." .. slot)
                if found ~= nil then self:connect(found, port(entry.copy, slot, "pin", slot)) end
            end
        end
    end
    for _, node in ipairs(order) do
        if node.target ~= nil then
            copy_input(node, node.target)
        end
        for _, pin in ipairs(node.pins or {}) do
            copy_input(node, pin)
            if pin.disabled and made[pin] ~= nil and pin.owner == node then
                copy_attributes(made[pin], pin)
            end
        end
    end

    -- the values of locals, and what outputs write
    for _, node in ipairs(order) do
        -- outputs keep the value they last gave, as saved
        for _, list in ipairs({ node.locals or {}, node.settings or {}, node.pouts or {} }) do
            for _, param in ipairs(list) do
                if made[param] ~= nil then
                    copy_value(made[param], param)
                end
            end
        end
        for _, op in ipairs(node.operations or {}) do
            if op.out ~= nil and made[op.out] ~= nil then
                copy_value(made[op.out], op.out)
            end
        end
    end
    local function copy_writes(param)
        for _, target in ipairs(param:writes()) do
            local found = source_of(target, tostring(param) .. " (what it writes)")
            if found ~= nil then self:connect(made[param], found) end
        end
    end
    for _, node in ipairs(order) do
        for _, pout in ipairs(node.pouts or {}) do
            copy_writes(pout)
        end
        for _, op in ipairs(node.operations or {}) do
            if op.out ~= nil then copy_writes(op.out) end
        end
    end

    -- the links: inside each graph copied, and between the copies of the nodes given
    local function copy_link(link, into)
        self:link(made[link.source], made[link.target], link.delay, into)
    end
    for _, node in ipairs(order) do
        if node.kind ~= "BB" then
            for _, link in ipairs(node.links or {}) do
                copy_link(link, made[node])
            end
        end
    end
    for _, node in ipairs(nodes) do
        for _, out in ipairs(node.outputs or {}) do
            for _, link in ipairs(out.links or {}) do
                if link.graph == node.parent and top[link.target.node] then
                    copy_link(link, graph or link.graph)
                end
            end
        end
    end

    -- the editor layout of each copy, as deep as it goes (last: it names
    -- what the steps above made)
    for _, node in ipairs(nodes) do
        local copy = { operation = made[node].index, handle = "node" }
        if cross then
            -- carried: its objects pair with the copy's in turn
            local layouts, labels = script.layouts(file, node.id)
            self.lib.set_interface(self.plan, copy, layouts, labels)
        else
            self.lib.copy_interface(self.plan, copy, node.id)
        end
    end

    local copies, warnings = {}, {}
    for _, node in ipairs(nodes) do
        copies[node] = made[node]
    end
    for i = warned_at + 1, #(self.warnings or {}) do
        warnings[#warnings + 1] = self.warnings[i]
    end
    return copies, made, warnings
end

-- Put copies in place of their originals: `originals` (a node or a list) as
-- e:copy() copied them, `made` its second table. What links to and from an
-- original, and what outside reads or writes its parameters or those of a
-- node in it, goes to the copy; each copy takes its original's place in its
-- graph (the order nodes run in a frame); the originals are removed.
--
--   local copies, made = e:copy(graph, nil, "")
--   ... change what made[...] made ...
--   e:replace(graph, made)
function Edit:replace(originals, made)
    if getmetatable(originals) == Node then
        originals = { originals }
    end
    for _, original in ipairs(originals) do
        check_file(self, original, "an original to replace")
    end
    local inside = {}
    local function mark(n)
        inside[n] = true
        for _, child in ipairs(n.children or {}) do mark(child) end
    end
    for _, original in ipairs(originals) do
        if made[original] == nil then
            fail(string.format("%s has no copy in the table given", tostring(original)))
        end
        mark(original)
    end
    local moved = {}
    local function move(link, graph)
        if moved[link] or link.graph ~= graph then return end
        moved[link] = true
        self:rewire(link, made[link.source], made[link.target]) -- in place: the link order stays
    end
    for _, original in ipairs(originals) do
        for _, io in ipairs(original.inputs or {}) do
            for _, link in ipairs(io.incoming or {}) do move(link, original.parent) end
        end
        for _, io in ipairs(original.outputs or {}) do
            for _, link in ipairs(io.links or {}) do move(link, original.parent) end
        end
    end
    -- the node holding a parameter, through the operation holding it
    local function holder(param)
        local owner = param.owner
        if owner ~= nil and getmetatable(owner) == Operation then return owner.graph end
        return owner
    end
    local function rewire(param)
        local copy = made[param]
        if copy == nil then return end
        for _, reader in ipairs(param:readers()) do
            local h = holder(reader)
            if h ~= nil and not inside[h] then self:connect(copy, reader) end
        end
        for _, writer in ipairs(param:writers()) do
            local h = holder(writer)
            if h ~= nil and not inside[h] then self:connect(writer, copy) end
        end
    end
    local function walk(node) -- in document order, so the steps are the same each run
        if node.target ~= nil then rewire(node.target) end
        for _, list in ipairs({ node.pins or {}, node.pouts or {}, node.locals or {},
                                node.settings or {} }) do
            for _, param in ipairs(list) do rewire(param) end
        end
        for _, op in ipairs(node.operations or {}) do
            if op.out ~= nil then rewire(op.out) end
        end
        for _, child in ipairs(node.children or {}) do walk(child) end
    end
    for _, original in ipairs(originals) do walk(original) end
    -- parameters outside holding an original object (a graph, an IO, a
    -- parameter) as their value hold its copy
    for _, node in ipairs(self.model.nodes) do
        if not inside[node] then
            local lists = { node.locals or {}, node.settings or {}, node.pouts or {} }
            local outs = {}
            for _, op in ipairs(node.operations or {}) do
                if op.out ~= nil then outs[#outs + 1] = op.out end
            end
            lists[#lists + 1] = outs
            for _, list in ipairs(lists) do
                for _, param in ipairs(list) do
                    local copy = type(param.data) == "table" and made[param.data] or nil
                    if copy ~= nil then self:set(param, copy) end
                end
            end
        end
    end
    for _, original in ipairs(originals) do
        local copy = made[original]
        self.lib.move_node(self.plan, { operation = copy.index, handle = "node" }, original.id)
        self:remove(original)
    end
end

-- The links from any output of this node to any input of `other`.
function Node:links_to(other)
    local found = {}
    for _, out in ipairs(self.outputs or {}) do
        for _, link in ipairs(out.links or {}) do
            if link.target.node == other then
                found[#found + 1] = link
            end
        end
    end
    return found
end

return classes

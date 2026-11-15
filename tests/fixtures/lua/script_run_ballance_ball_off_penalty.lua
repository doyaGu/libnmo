-- Losing a ball costs points. Gameplay.nmo's Gameplay_Energy waits for
-- "Ball Off", waits 2 s (Delayer), then runs "sub Life". This splices
-- Get Cell -> Points - penalty -> Set Cell into the Delayer -> sub Life link.
-- Every target is found by name, so the script works on any Gameplay.nmo
-- that keeps those names; no object id is written here.
--
--   nmo script run ball_off_penalty.lua Gameplay.nmo -o out/Gameplay.nmo \
--       --emit-patch ball_off_penalty.patch.json

local exec = require("nmo._executor")
local m = exec.model()
local PENALTY = 200

local function one(list, what)
    if #list ~= 1 then
        error(string.format("expected one %s, found %d", what, #list), 2)
    end
    return list[1]
end

local function guid(text)
    return (text:gsub("[{}]", ""))
end

-- Where: the "Ball Off" receiver of Gameplay_Energy, the Delayer it starts,
-- and the link from that Delayer to "sub Life".
local energy = one(m:find{ kind = "Script", name = "Gameplay_Energy" }, "Gameplay_Energy script")
local wait = one(m:find_uses{ kind = "wait", message = "Ball Off", root = energy }, '"Ball Off" receiver').node
local delayer
for _, io in ipairs(wait:next()) do
    if io.node.proto == "Delayer" then
        delayer = io.node
    end
end
assert(delayer, '"Ball Off" starts no Delayer')
local link
for _, l in ipairs(delayer:output("Out").links) do
    if l.target.node.name == "sub Life" then
        link = l
    end
end
assert(link, "the Delayer does not start sub Life")

-- What: the Points column of the array Gameplay_Energy already reads it from.
local reads = m:find_uses{ kind = "read", column_name = "Points", root = energy, node = function(n)
    return n.proto == "Get Cell" end }
assert(#reads > 0, "Gameplay_Energy reads Points with no Get Cell")
local points = reads[1]
for _, use in ipairs(reads) do
    assert(use.object == points.object and use.column == points.column,
           "Gameplay_Energy reads Points from more than one place")
end
local array_param = points.node.target.source
assert(array_param, "the Get Cell of Points has no array parameter to share")
local set_cell = m:find{ proto = "Set Cell" }[1]
assert(set_cell, "no Set Cell in the file to take the prototype from")
local subtraction
for _, node in ipairs(m:find{ op = "Subtraction" }) do
    subtraction = node.op_guid
end
assert(subtraction, "no Subtraction in the file to take the operation from")
local integer_type = points.node:pin("Row Index").type_guid

local graph = link.graph.id

-- The new blocks. Every later step refers to them by operation handle.
local get = exec.add_node(graph, guid(points.node.proto_guid), "Ball Off Penalty Get Points")
local set = exec.add_node(graph, guid(set_cell.proto_guid), "Ball Off Penalty Set Points")
for _, node in ipairs{ get, set } do
    exec.connect_parameter(array_param.id, { operation = node, handle = "target" })
    exec.set_parameter_value_from_handle(node, "input_param:Row Index", "0")
    exec.set_parameter_value_from_handle(node, "input_param:Column Index", tostring(points.column))
end
local penalty = exec.add_parameter(graph, "local", guid(integer_type), "Ball Off Penalty")
exec.set_parameter_value_from_handle(penalty, "parameter", tostring(PENALTY))
local minus = exec.add_operation(graph, guid(subtraction),
    { operation = get, handle = "output_param:Cell Value" },
    { operation = penalty, handle = "parameter" })
exec.connect_parameter({ operation = minus, handle = "out" },
                       { operation = set, handle = "input_param:Value" })

-- The splice: Delayer -> Get -> Set -> sub Life; a missing cell still takes the life.
exec.remove_behavior_link(graph, link.id)
exec.add_behavior_link(graph, link.source.id, { operation = get, handle = "input:In" }, link.delay)
exec.add_behavior_link(graph, { operation = get, handle = "output:Found" },
                       { operation = set, handle = "input:In" })
exec.add_behavior_link(graph, { operation = get, handle = "output:Not Found" }, link.target.id)
exec.add_behavior_link(graph, { operation = set, handle = "output:Found" }, link.target.id)
exec.add_behavior_link(graph, { operation = set, handle = "output:Not Found" }, link.target.id)

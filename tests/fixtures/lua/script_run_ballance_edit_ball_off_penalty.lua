-- Losing a ball costs points, on the edit API: Gameplay_Energy's "Ball Off"
-- Delayer -> sub Life link gets Get Cell -> Points - 200 -> Set Cell.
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

-- Two passes: the second finds by name what the first made. With "stale",
-- it uses a step of the first pass, which fails.
local e = require("nmo._executor").edit()
local energy = e.model:find{ kind = "Script", name = "Gameplay_Energy" }[1]
local first = e:bb(energy, "Get Cell", "Pass One", { ["Row Index"] = 0 })
local m = e:commit()
assert(m == e.model)
local energy2 = m:find{ kind = "Script", name = "Gameplay_Energy" }[1]
local one = m:find{ name = "Pass One", root = energy2 }[1]
assert(one ~= nil and one.proto == "Get Cell", "pass one's node is in the new model")
local delayer = m:find{ proto = "Delayer", root = energy2 }[1]
local sub = m:find{ name = "sub Life", root = energy2 }[1]
e:splice(delayer:links_to(sub)[1], one:input("In"), { one:output("Found"), one:output("Not Found") })
if arg[1] == "stale" then
    e:link(first:output("Found"), sub:input(1))
end

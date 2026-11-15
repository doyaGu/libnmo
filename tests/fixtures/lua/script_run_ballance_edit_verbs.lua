-- One edit verb on Gameplay.nmo's Gameplay_Energy, named by the first argument.
local e = require("nmo._executor").edit()
local m = e.model
local energy = m:find{ kind = "Script", name = "Gameplay_Energy" }[1]
local delayer = m:find{ proto = "Delayer", root = energy }[1]
local sub = m:find{ name = "sub Life", root = energy }[1]
local which = arg[1]
if which == "bypass" then
    e:bypass(delayer)
elseif which == "guard" then
    e:guard(delayer:links_to(sub)[1], e:param(energy, "Boolean", "Penalty On", true))
elseif which == "insert" then
    e:insert_after(delayer:output("Out"), e:bb(energy, "Identity", "After Delay"))
elseif which == "badpin" then
    e:bb(energy, "Get Cell", nil, { Row = 0 })
end

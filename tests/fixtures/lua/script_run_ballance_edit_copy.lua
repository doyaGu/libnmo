-- Copy the blocks of Gameplay_Energy's Timer_subpoints graph beside them.
local e = require("nmo._executor").edit()
local timer = e.model:find{ name = "Timer_subpoints" }[1]
local blocks = {}
for _, n in ipairs(timer.children) do
    if n.kind == "BB" then blocks[#blocks + 1] = n end
end
e:copy(blocks, nil, " Copy")

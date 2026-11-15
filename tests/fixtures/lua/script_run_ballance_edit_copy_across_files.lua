-- Copy graph arg[2] of the file arg[1] into the file the script runs on: into
-- its script arg[3], or without one into its graph named as the original's
-- graph. Prints the number of warnings the copy left (what this file lacks).
local exec = require("nmo._executor")
local e = exec.edit()
local source = exec.open(arg[1])
local graph = source:find{ name = arg[2] }[1]
local into = arg[3] ~= nil and e.model:find{ kind = "Script", name = arg[3] }[1]
    or e.model:find{ name = graph.parent.name }[1]
local _, _, warnings = e:copy(graph, into, " Copy")
print(#warnings .. " warning(s)")

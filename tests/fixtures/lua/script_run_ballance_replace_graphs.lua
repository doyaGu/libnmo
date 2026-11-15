-- Replace every graph a script holds directly by its copy: links, readers
-- and writers move to the copies, which take their originals' places.
local e = require("nmo._executor").edit()
local graphs = {}
for _, n in ipairs(e.model.nodes) do
    if n.kind == "Graph" and n.parent ~= nil and n.parent.kind == "Script" then
        graphs[#graphs + 1] = n
    end
end
local _, made = e:copy(graphs, nil, "")
e:replace(graphs, made)

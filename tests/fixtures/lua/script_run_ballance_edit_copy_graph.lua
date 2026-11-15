-- Copy Gameplay_Ingame's "Deactivate Ball" graph, as deep as it goes, beside
-- it: 20 nodes (a graph among them), 46 locals, links and sources.
local e = require("nmo._executor").edit()
local graph = e.model:find{ name = "Deactivate Ball" }[1]
e:copy(graph, nil, " Copy")

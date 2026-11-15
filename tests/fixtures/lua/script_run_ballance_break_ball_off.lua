-- A mod that breaks the game: Gameplay_Energy waits for "Ball Of" instead of
-- "Ball Off", which nothing sends (the gate analysis catches it).
local e = require("nmo._executor").edit()
local energy = e.model:find{ kind = "Script", name = "Gameplay_Energy" }[1]
local wait = e.model:find_uses{ kind = "wait", message = "Ball Off", root = energy }[1].node
e:set(wait:pin("Message").source, "Ball Of", { manager_entry = { policy = "create_missing" } })

-- Name an input of another file's model where an object of this file is
-- meant: the edit refuses it rather than take its id for this file's.
local exec = require("nmo._executor")
local e = exec.edit()
local source = exec.open(arg[1])
local pin
for _, node in ipairs(source:find{ kind = "BB" }) do
    if node.pins ~= nil and node.pins[1] ~= nil then pin = node.pins[1]; break end
end
local here = e.model:find{ kind = "Script", name = arg[2] }[1]
e:connect(e:param(here, "Integer", "Mixed"), pin)

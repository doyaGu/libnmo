-- diff: what changed in the scripts between two files, matched by names, not ids.
--
--   nmo script analyze diff <before> <after>
--
-- Nodes are matched by their path of names (a name earlier siblings have too
-- gets its place among them: "Get Cell(2)"), IOs and parameters by their node's path and
-- their own name. Lists per script the nodes, links and operations added (+) or
-- removed (-), and the inputs whose source or the locals whose value changed (~).

if #models ~= 2 then
    error("diff compares two files: nmo script analyze diff <before> <after>", 0)
end

local paths = setmetatable({}, { __mode = "k" })
local function node_path(node)
    local path = paths[node]
    if path == nil then
        path = node:name_path()
        paths[node] = path
    end
    return path
end

local function op_path(op)
    local same, position = 0, 0
    for _, other in ipairs(op.graph.operations or {}) do
        if other.name == op.name then
            same = same + 1
            if other == op then position = same end
        end
    end
    local name = position > 1 and string.format("%s(%d)", op.name, position) or op.name
    return node_path(op.graph) .. "/op:" .. name
end

local roles = { target = "target", pIn = "pin", pOut = "pout", ["local"] = "local",
                ["operation pIn"] = "in", ["operation pOut"] = "out", external = "param" }

local function param_path(param)
    local owner = param.owner
    local where
    if owner == nil then
        return "(external) " .. (param.name ~= "" and param.name or "#" .. param.id)
    elseif owner.kind ~= nil then
        where = node_path(owner)
    else
        where = op_path(owner)
    end
    -- a name its owner's parameters of the same role share gets its place among them
    local list = ({ pIn = owner.pins, pOut = owner.pouts, ["local"] = owner.locals,
                    ["operation pIn"] = { owner.in1, owner.in2 } })[param.role] or {}
    local same, position = 0, 0
    for _, other in ipairs(list) do
        if other.name == param.name then
            same = same + 1
            if other == param then position = same end
        end
    end
    local name = position > 1 and string.format("%s(%d)", param.name, position) or param.name
    return where .. "." .. (roles[param.role] or param.role) .. ":" .. name
end

local function io_path(io)
    return node_path(io.node) .. (io.is_output and ".out." or ".in.") .. io.name
end

local function root_of_path(path)
    return path:match("^[^/.]+") or path
end

-- Every comparable fact of a model, keyed by path: kind, root, text
local function facts(m)
    local list = {}
    local function add(kind, key, text, root)
        list[kind .. "\0" .. key] = { kind = kind, key = key, text = text, root = root or root_of_path(key) }
    end
    for node in m:walk() do
        add("node", node_path(node), node.proto or node.kind)
        for _, param in ipairs(node.pins or {}) do
            local source = param.source
            add("source", param_path(param),
                source ~= nil and param_path(source) or "(none)")
        end
        if node.target ~= nil then
            local source = node.target.source
            add("source", param_path(node.target), source ~= nil and param_path(source) or "(none)")
        end
        for _, param in ipairs(node.locals or {}) do
            add("value", param_path(param), param.text or "")
        end
        for _, link in ipairs(node.links or {}) do
            local delay = link.delay ~= 0 and string.format(" (delay %d)", link.delay) or ""
            add("link", io_path(link.source) .. " -> " .. io_path(link.target) .. delay, "",
                root_of_path(node_path(node)))
        end
        for _, op in ipairs(node.operations or {}) do
            local function input(p)
                if p == nil then return "-" end
                return p.source ~= nil and param_path(p.source) or "(none)"
            end
            add("operation", op_path(op), input(op.in1) .. ", " .. input(op.in2))
        end
    end
    return list
end

local before, after = facts(models[1]), facts(models[2])
local changes = {}
local function note(root, line)
    changes[root] = changes[root] or {}
    table.insert(changes[root], line)
end
for id, fact in pairs(before) do
    local now = after[id]
    if now == nil then
        if fact.kind ~= "source" and fact.kind ~= "value" then
            note(fact.root, "- " .. fact.kind .. " " .. fact.key ..
                 (fact.text ~= "" and " (" .. fact.text .. ")" or ""))
        end
    elseif now.text ~= fact.text then
        note(fact.root, "~ " .. fact.key .. ": " .. fact.text .. " -> " .. now.text)
    end
end
for id, fact in pairs(after) do
    if before[id] == nil then
        if fact.kind == "source" then
            note(fact.root, "+ " .. fact.key .. " <- " .. fact.text)
        elseif fact.kind == "value" then
            note(fact.root, "+ " .. fact.key .. " = " .. fact.text)
        else
            note(fact.root, "+ " .. fact.kind .. " " .. fact.key ..
                 (fact.text ~= "" and " (" .. fact.text .. ")" or ""))
        end
    end
end

local roots, total = {}, 0
for root in pairs(changes) do roots[#roots + 1] = root end
table.sort(roots)
for _, root in ipairs(roots) do
    local lines = changes[root]
    -- removals first, then changes, then additions; each by text
    local order = { ["-"] = 1, ["~"] = 2, ["+"] = 3 }
    table.sort(lines, function(a, b)
        local x, y = order[a:sub(1, 1)], order[b:sub(1, 1)]
        if x ~= y then return x < y end
        return a < b
    end)
    print(root)
    for _, line in ipairs(lines) do
        print("  " .. line)
    end
    total = total + #lines
end
print(string.format("%d change(s) in %d script(s)", total, #roots))

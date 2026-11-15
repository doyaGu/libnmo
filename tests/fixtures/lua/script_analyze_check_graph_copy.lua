-- A copy of a graph is its original, as deep as it goes: for each graph named
-- in the arguments, its copy (the graph named so plus " Copy") has the same
-- nodes (with their flags, priority, class and version), IOs, parameters with
-- their types, values, sources and writes, operations and links. Prints the
-- lines that differ, and "<n> difference(s)".
local function find(name)
    for _, m in ipairs(models) do
        local found = m:find{ name = name }
        if #found > 0 then return found[1] end
    end
    error("no node named " .. name, 0)
end

-- Every line describing the subtree of `root`, objects in it named by their
-- place in it, objects outside by label
local function describe(root)
    local where = {}
    local lines = {}
    local function place(node, path)
        where[node] = path
        for i, io in ipairs(node.inputs or {}) do where[io] = path .. ".in" .. i end
        for i, io in ipairs(node.outputs or {}) do where[io] = path .. ".out" .. i end
        if node.target ~= nil then where[node.target] = path .. ".target" end
        for i, p in ipairs(node.pins or {}) do where[p] = path .. ".pin" .. i end
        for i, p in ipairs(node.pouts or {}) do where[p] = path .. ".pout" .. i end
        for i, p in ipairs(node.locals or {}) do where[p] = path .. ".local" .. i end
        for i, p in ipairs(node.settings or {}) do where[p] = path .. ".setting" .. i end
        for i, child in ipairs(node.children or {}) do place(child, path .. "/" .. i) end
    end
    place(root, "R")
    local name_of
    local function value(p)
        return p.bytes ~= nil and ("bytes " .. #p.bytes .. ":" .. p.bytes:gsub(".", function(c)
            return string.format("%02x", c:byte()) end)) or tostring(p.text)
    end
    -- an operation's result by what it computes
    local function op_text(op)
        return string.format("op %s(%s, %s)", op.guid, name_of(op.in1 and op.in1.source),
                             name_of(op.in2 and op.in2.source))
    end
    name_of = function(p)
        if p == nil then return "none" end
        if where[p] ~= nil then return where[p] end
        if p.role == "operation pOut" and getmetatable(p.owner) ~= nil and p.owner.guid ~= nil then
            return op_text(p.owner)
        end
        -- by name: a copy reads the copy of another graph copied with it
        local text = tostring(p):gsub(" Copy#%d+", ""):gsub("#%d+", "")
        return "outside " .. text
    end
    local function source(p)
        local s = p.source
        if s ~= nil and where[s] == nil and s.role == "local" and s.owner == p.owner.parent and
           #s:readers() == 1 then
            return "own " .. s.type .. " " .. value(s) -- a value local of a graph outside
        end
        return name_of(s)
    end
    local function walk(node)
        local path = where[node]
        local ins, outs = {}, {}
        for i, io in ipairs(node.inputs or {}) do ins[i] = io.name end
        for i, io in ipairs(node.outputs or {}) do outs[i] = io.name end
        lines[#lines + 1] = string.format("%s %s %s %s in(%s) out(%s) flags %x priority %d class %d v%d",
                                          path, node.kind, node == root and "" or node.name,
                                          node.proto_guid or "", table.concat(ins, "|"),
                                          table.concat(outs, "|"), node.flags or 0,
                                          node.priority or 0, node.class_id or 0, node.version or 0)
        if node.target ~= nil then
            lines[#lines + 1] = string.format("%s %s <- %s", where[node.target], node.target.type,
                                              source(node.target))
        end
        for _, p in ipairs(node.pins or {}) do
            lines[#lines + 1] = string.format("%s %s %s <- %s%s", where[p], p.name, p.type, source(p),
                                              p.disabled and " (disabled)" or "")
        end
        for _, list in ipairs({ node.pouts or {}, node.locals or {}, node.settings or {} }) do
            for _, p in ipairs(list) do
                local writes = {}
                for _, t in ipairs(p:writes()) do writes[#writes + 1] = name_of(t) end
                table.sort(writes)
                lines[#lines + 1] = string.format("%s %s %s = %s writes(%s)", where[p], p.name,
                                                  p.type, p.role == "pOut" and "" or value(p),
                                                  table.concat(writes, ","))
            end
        end
        for _, op in ipairs(node.operations or {}) do
            local writes = {}
            for _, t in ipairs(op.out and op.out:writes() or {}) do writes[#writes + 1] = name_of(t) end
            lines[#lines + 1] = string.format("%s %s(%s, %s) -> %s writes(%s)", path, op_text(op),
                                              op.in1 and op.in1.type or "", op.in2 and op.in2.type or "",
                                              op.out and op.out.type or "", table.concat(writes, ","))
        end
        for _, link in ipairs(node.links or {}) do
            lines[#lines + 1] = string.format("%s link %s -> %s @%d", path, name_of(link.source),
                                              name_of(link.target), link.delay)
        end
        for _, child in ipairs(node.children or {}) do walk(child) end
    end
    walk(root)
    table.sort(lines)
    return lines
end

-- the names given, or "@file": the names in a file, one a line
local names = { ... }
if #names == 1 and names[1]:sub(1, 1) == "@" then
    local file = assert(io.open(names[1]:sub(2), "r"))
    names = {}
    for line in file:lines() do
        if line ~= "" then names[#names + 1] = line end
    end
    file:close()
end

local differences = 0
for _, name in ipairs(names) do
    local a, b = describe(find(name)), describe(find(name .. " Copy"))
    local in_b = {}
    for _, line in ipairs(b) do in_b[line] = (in_b[line] or 0) + 1 end
    for _, line in ipairs(a) do
        if (in_b[line] or 0) > 0 then
            in_b[line] = in_b[line] - 1
        else
            print("- " .. line); differences = differences + 1
        end
    end
    for line, n in pairs(in_b) do
        for _ = 1, n do print("+ " .. line); differences = differences + 1 end
    end
    print(string.format("%s: %d line(s)", name, #a))
end
print(differences .. " difference(s)")

-- gate: what a mod newly breaks across the files of a game.
--
--   nmo script analyze gate <game>/*.nmo <game>/base.cmo <mod>/*.nmo <mod>/base.cmo
--
-- The files form two sets by folder: the first folder named is the game as
-- it was, the second the game with the mod. For each set, by names across its
-- files: the messages sent that no receiver gets, the waits no send reaches,
-- the data arrays read that nothing writes, and the scripts activated by a
-- name no file holds. A problem the mod's set has and the game's has not is
-- new; with any new problem the gate fails (an error, so a non-zero exit).
-- Problems the game has already, and ones the mod fixed, are listed too.
-- Problems are matched by their blocks' paths of names, not by file names.

local script = require("nmo.script")

local function folder(path)
    return path:match("^(.*)[/\\][^/\\]*$") or "."
end

local sides, order = {}, {}
for _, m in ipairs(models) do
    local key = folder(m.path)
    if sides[key] == nil then
        sides[key] = {}
        order[#order + 1] = key
    end
    table.insert(sides[key], m)
end
if #order ~= 2 then
    error("gate compares two folders: the game's files, then the modded game's", 0)
end

local function where(use)
    return string.format("%s (%s)", use.node:name_path(), use.model.name)
end

-- Every problem of a set of files, by a key that names it the same in both sets
local function problems(files)
    local set = script.join(files)
    local found = {}
    local function add(key, text)
        found[key] = text
    end
    local scripts = {}
    for _, m in ipairs(files) do
        for _, root in ipairs(m.roots) do
            scripts[root.name] = true
        end
    end
    local arrays = {}
    for _, m in ipairs(files) do
        for _, use in ipairs(m.uses) do
            -- by path of names only: the modded file may be named otherwise
            local at = use.node:name_path()
            if use.kind == "send" and use.message ~= nil then
                local sure, maybe = set:receivers(use)
                if #sure + #maybe == 0 then
                    add("lost\0" .. at .. "\0" .. use.message,
                        string.format('"%s" sent by %s reaches no receiver', use.message, where(use)))
                end
            elseif use.kind == "wait" and use.message ~= nil then
                local sure, maybe = set:senders(use)
                if #sure + #maybe == 0 then
                    add("deaf\0" .. at .. "\0" .. use.message,
                        string.format('%s waits for "%s", which no send reaches', where(use),
                                      use.message))
                end
            elseif use:is_script() and use.object == nil and use.object_name ~= nil and
                   not scripts[use.object_name] then
                add("script\0" .. at .. "\0" .. use.object_name,
                    string.format('%s %ss "%s", a script no file holds', where(use), use.kind,
                                  use.object_name))
            end
        end
        for _, group in ipairs(m:arrays()) do
            local entry = arrays[group.name]
            if entry == nil then
                entry = { read = 0, write = 0, first = nil }
                arrays[group.name] = entry
            end
            entry.read = entry.read + #(group.read or {})
            entry.write = entry.write + #(group.write or {})
            entry.first = entry.first or (group.read or {})[1]
        end
    end
    for name, entry in pairs(arrays) do
        if entry.read > 0 and entry.write == 0 then
            add("unwritten\0" .. name,
                string.format('array "%s" is read%s and nothing writes it', name,
                              entry.first ~= nil and " by " .. where(entry.first) or ""))
        end
    end
    return found
end

local before, after = problems(sides[order[1]]), problems(sides[order[2]])

local function listed(from, minus)
    local lines = {}
    for key, text in pairs(from) do
        if minus == nil or minus[key] == nil then
            lines[#lines + 1] = text
        end
    end
    table.sort(lines)
    return lines
end

local new, fixed, kept = listed(after, before), listed(before, after), {}
for key, text in pairs(after) do
    if before[key] ~= nil then kept[#kept + 1] = text end
end
table.sort(kept)

print(string.format("game %s (%d files), mod %s (%d files)", order[1], #sides[order[1]], order[2],
                    #sides[order[2]]))
for _, part in ipairs({ { "New", new }, { "Fixed", fixed }, { "Already in the game", kept } }) do
    if #part[2] > 0 then
        print(string.format("\n%s (%d):", part[1], #part[2]))
        for _, line in ipairs(part[2]) do
            print("  " .. line)
        end
    end
end
print(string.format("\n%d new, %d fixed, %d already in the game", #new, #fixed, #kept))
if #new > 0 then
    error(string.format("gate: the mod brings %d new problem(s)", #new), 0)
end

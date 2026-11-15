-- unresolved: the uses whose message, array or script the file does not tell
-- (computed at run time), and what a run saw them use.
--
--   nmo script analyze unresolved <file>... [-- <uses.lua>]
--
-- <uses.lua> is what nmo behavior run --record-uses wrote: with it, each use
-- lists the keys the run saw, and the end counts those it never ran.

local evidence = arg[1]
local total, seen = 0, 0
for _, m in ipairs(models) do
    if evidence ~= nil then
        m:annotate(evidence)
    end
    local uses = m:unresolved()
    if #uses > 0 then
        print(m.name)
    end
    for _, use in ipairs(uses) do
        total = total + 1
        print(string.format("  %-8s %s  (%s)", use.kind, use.node:where(), use.key_param and
              use.key_param:describe() or "no key input"))
        if use.seen ~= nil then
            seen = seen + 1
            local keys = {}
            for key, count in pairs(use.seen) do
                keys[#keys + 1] = string.format("%q x%d", key, count)
            end
            table.sort(keys)
            print("           seen: " .. table.concat(keys, ", "))
        end
    end
end
if evidence ~= nil then
    print(string.format("%d use(s) computed at run time; the run saw %d of them", total, seen))
else
    print(string.format("%d use(s) computed at run time", total))
end

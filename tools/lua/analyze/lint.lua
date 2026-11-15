-- lint: what a script editor (Virtools Dev) would not have written: the
-- leftovers and odd shapes edits leave.
--
--   nmo script analyze lint <file>...
--
-- Reports inputs whose value no behavior holds (Dev keeps an input's value
-- in a local of the graph holding the block), and locals of a graph that
-- nothing reads or writes. The original Ballance files have a handful of each.

local count = 0
local function report(m, text)
    count = count + 1
    print(string.format("%s: %s", m.name or "?", text))
end

for _, m in ipairs(models) do
    for node in m:walk() do
        if node.kind == "BB" then
            for _, pin in ipairs(node.pins or {}) do
                local source = pin.source
                if source ~= nil and source.role == "external" then
                    report(m, string.format("%s.%s reads %s, which no behavior holds",
                                            node:name_path(), pin.name, tostring(source)))
                end
            end
        else
            for _, param in ipairs(node.locals or {}) do
                if not param.setting and #param:readers() == 0 and #param:writers() == 0 and
                   #(param.out_edges or {}) == 0 then
                    report(m, string.format("%s.%s is a local nothing reads or writes",
                                            node:name_path(), param.name))
                end
            end
        end
    end
end
print(string.format("%d finding(s)", count))

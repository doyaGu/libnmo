-- Every copy of a block of Timer_subpoints (" Copy", in document order) has its
-- original's prototype, input types and sources, values, output types, settings and links.
local timer = model:find{ name = "Timer_subpoints" }[1]
local originals, copies_list = {}, {}
for _, n in ipairs(timer.children) do
  if n.kind == "BB" then
    if n.name:find(" Copy$") then copies_list[#copies_list+1] = n else originals[#originals+1] = n end
  end
end
local copy_of = {}
for i, n in ipairs(originals) do copy_of[n] = copies_list[i] end
local problems, pairs_checked = 0, 0
local function desc(p)
  if p == nil then return "none" end
  local s = p.source
  if s == nil then return "no source" end
  if s.role == "pOut" then
    local owner = s.owner
    for o, c in pairs(copy_of) do if c == owner then owner = o end end
    return "pout " .. owner.label .. "." .. s.name
  end
  if s.role == "local" and #s:readers() == 1 and s.owner == p.owner.parent then return "own " .. s.type .. " " .. tostring(s.bytes and #s.bytes) .. " " .. (s.text or "") end
  return "reads " .. tostring(s)
end
for _, n in ipairs(timer.children) do
  if n.kind == "BB" and not n.name:find(" Copy$") then
    local copy = copy_of[n]
    pairs_checked = pairs_checked + 1
    if copy == nil then print("missing copy of", n.label); problems = problems + 1 else
      if copy.proto_guid ~= n.proto_guid then print("proto", n.label); problems = problems + 1 end
      for i, p in ipairs(n.pins) do
        local a, b = desc(p), desc(copy.pins[i])
        if p.type ~= copy.pins[i].type or a ~= b then print(n.label, p.name, p.type, a, "|", copy.pins[i].type, b); problems = problems + 1 end
      end
      for i, p in ipairs(n.pouts) do if p.type ~= copy.pouts[i].type then print("pout type", n.label, p.name); problems = problems + 1 end end
      local la_, lb_ = {}, {}
      for _, p in ipairs(n.locals) do la_[#la_+1] = p.name .. "=" .. tostring(p.bytes) end
      for _, p in ipairs(n.settings or {}) do la_[#la_+1] = p.name .. "=" .. tostring(p.bytes) end
      for _, p in ipairs(copy.locals) do lb_[#lb_+1] = p.name .. "=" .. tostring(p.bytes) end
      for _, p in ipairs(copy.settings or {}) do lb_[#lb_+1] = p.name .. "=" .. tostring(p.bytes) end
      table.sort(la_); table.sort(lb_)
      if table.concat(la_, ";") ~= table.concat(lb_, ";") then print("locals differ", n.label); problems = problems + 1 end
      local la, lb = {}, {}
      for _, o in ipairs(n.outputs) do for _, l in ipairs(o.links) do if l.target.node.parent == timer and not l.target.node.name:find(" Copy$") then la[#la+1] = o.name .. ">" .. l.target.node.name .. "." .. l.target.name .. "@" .. l.delay end end end
      for _, o in ipairs(copy.outputs) do for _, l in ipairs(o.links) do
        local t = l.target.node
        for o2, c in pairs(copy_of) do if c == t then t = o2 end end
        lb[#lb+1] = o.name .. ">" .. t.name .. "." .. l.target.name .. "@" .. l.delay end end
      table.sort(la); table.sort(lb)
      if table.concat(la, ",") ~= table.concat(lb, ",") then print("links", n.label, table.concat(la, ","), "|", table.concat(lb, ",")); problems = problems + 1 end
    end
  end
end
print("checked", pairs_checked, "problems", problems)

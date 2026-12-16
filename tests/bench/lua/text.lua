-- text.ist in Lua. The lines are joined once with table.concat, the usual way in Lua, where
-- Istle joins them to a buffer one at a time.

local parts = {}
for i = 0, 49999 do parts[#parts + 1] = tostring(i) .. "," .. tostring(i * 7) .. "\n" end
local text = table.concat(parts)

local total = 0
for row in string.gmatch(text, "([^\n]*)\n") do
  if row ~= "" then
    local fields = 0
    for _ in string.gmatch(row, "[^,]+") do fields = fields + 1 end
    total = total + fields
  end
end
print(total)

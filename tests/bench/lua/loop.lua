-- loop.ist in Lua: integer and float arithmetic, with no collections.

local total, average = 0, 0.0
for i = 0, 999999 do
  total = (total + i * i) % 1000003
  average = (average * i + i) / (i + 1)
end
print(total, average)

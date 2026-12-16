-- collections.ist in Lua. Lua tables change in place, where Istle builds a new version of the
-- vector or table at every step.

local size = 200000

local numbers = {}
for i = 0, size - 1 do numbers[i + 1] = i end

local squares = {}
for i = 0, size - 1 do squares[i] = i * i end

for i = 0, size - 1 do numbers[i + 1] = 2 * numbers[i + 1] end

local total = 0
for i = 0, size - 1 do total = (total + numbers[i + 1] + squares[i]) % 1000003 end
print(total)

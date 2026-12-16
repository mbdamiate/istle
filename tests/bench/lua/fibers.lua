-- fibers.ist in Lua. Lua has no channels, so each relay is a coroutine that asks the one before
-- it for a value: three coroutines pause for every value, as three channels do in Istle.

local count = 500000

local source = coroutine.wrap(function()
  for i = 0, count - 1 do coroutine.yield(i) end
end)

local function relay(from)
  return coroutine.wrap(function()
    for _ = 1, count do coroutine.yield(from() + 1) end
  end)
end

local last = relay(relay(source))
local total = 0
for _ = 1, count do total = total + last() end
print(total)

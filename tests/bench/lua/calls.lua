-- calls.ist in Lua: calls of functions, most of them not in tail position.

local function fibonacci(n)
  if n < 2 then return n end
  return fibonacci(n - 1) + fibonacci(n - 2)
end

print(fibonacci(30))

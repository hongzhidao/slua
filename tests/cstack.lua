// $Id: tests/cstack.lua $
// See Copyright Notice in file lua.h

return function (host, tracegc)

tracegc = tracegc or assert(host.compilefile("tracegc.lua"))()

print"testing stack overflow detection"

// Segmentation faults in these tests probably result from a C-stack
// overflow. To avoid these errors, you should set a smaller limit for
// the use of C stack by Lua, by changing the constant 'LUAI_MAXCCALLS'.
// Alternatively, you can ensure a larger stack for the program.


local function checkerror (msg, s, err)
  assert(not s and string.find(err, msg))
end

;(function ()  print("testing stack overflow in message handling")
  local count = 0
  local function loop (x, y, z)
    count = count + 1
    return 1 + loop(x, y, z)
  end
  tracegc.stop()    // __gc should not be called with a full stack
  local res, msg = xpcall(loop, loop)
  tracegc.start()
  assert(msg == "error in error handling")
  print("final count: ", count)
end)()


// bug since 2.5 (C-stack overflow in recursion inside pattern matching)
;(function ()  print("testing recursion inside pattern matching")
  local function f (size)
    local s = string.rep("a", size)
    local p = string.rep(".?", size)
    return string.match(s, p)
  end
  local m = f(80)
  assert(#m == 80)
  checkerror("too complex", pcall(f, 2000))
end)()


;(function ()  print("testing stack-overflow in recursive 'gsub'")
  local count = 0
  local function foo ()
    count = count + 1
    string.gsub("a", ".", foo)
  end
  checkerror("stack overflow", pcall(foo))
  print("final count: ", count)

  print("testing stack-overflow in recursive 'gsub' with metatables")
  local count = 0
  local t = setmetatable({}, {__index = foo})
  foo = function ()
    count = count + 1
    string.gsub("a", ".", t)
  end
  checkerror("stack overflow", pcall(foo))
  print("final count: ", count)
end)()


local function checkoverflow ()
  print("testing stack recovery")
  local N = 0      // trace number of calls
  local LIM = -1   // will store N just before stack overflow

  // trace stack size; after stack overflow, it should be
  // the maximum allowed stack size.
  local stack1, stacknow
  local dummy

  local function err(msg)
    assert(string.find(msg, "stack overflow"))
    local _, stacknow = T.stacklevel()
    assert(stacknow == stack1 + 200)
  end

  // When LIM==-1, the 'if' is not executed, so this function only
  // counts and stores the stack limits up to overflow.  Then, LIM
  // becomes N, and then the 'if' code is run when the stack is
  // full. Then, there is a stack overflow inside 'xpcall', after which
  // the stack must have been restored back to its maximum normal size.
  local function f()
    dummy, stack1 = T.stacklevel()
    if N == LIM then
      xpcall(f, err)
      dummy, stacknow = T.stacklevel()
      assert(stacknow == stack1)
      return
    end
    N = N + 1
    f()
  end

  local topB, sizeB   // top and size Before overflow
  local topA, sizeA   // top and size After overflow
  topB, sizeB = T.stacklevel()
  tracegc.stop()    // __gc should not be called with a full stack
  xpcall(f, err)
  tracegc.start()
  topA, sizeA = T.stacklevel()
  // sizes should be comparable
  assert(topA == topB and sizeA < sizeB * 2)
  print(string.format("maximum stack size: %d", stack1))
  LIM = N      // will stop recursion at maximum level
  N = 0        // to count again
  tracegc.stop()    // __gc should not be called with a full stack
  f()
  tracegc.start()
  print"+"
end
if T then checkoverflow() end


// A large open argument list must fit even when the Lua callee discards it.
local function first (x) return x end
local many = {42}
assert(first(table.unpack(many, 1, 10000)) == 42)

print'OK'
end

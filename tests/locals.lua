// $Id: tests/locals.lua $
// See Copyright Notice in file lua.h

return function (host)
local fields = host.fields
print('testing local variables and environments')

local debug = debug

local load = host.compile

local function rejectdecl(source, line)
  local f, err = load(source)
  assert(not f and string.find(err, ":" .. line .. ": local declaration only allowed directly", 1, true))
end

rejectdecl("do\n local\n function f() end end", 2)
rejectdecl("if false then\n function\n f() end end", 2)
rejectdecl("if false then else local x end", 1)
rejectdecl("while false do local x end", 1)
rejectdecl("repeat local x until true", 1)
rejectdecl("for i = 1, 2 do local x end", 1)
rejectdecl("for k in pairs({}) do local function f() end end", 1)

local methods = table.create(0)
do function methods:get() local n = 42; return n end end
if true then function methods.f() return methods:get() end end
assert(methods.f() == 42)

// bug in 5.1:

local function f(x) x = nil; return x end
assert(f(10) == nil)

local function f() local x; return x end
assert(f(10) == nil)

local function f(x) x = nil; local y; return x, y end
assert(f(10) == nil and select(2, f(20)) == nil)

;(function ()
  local i = 10
  ;(function () local i = 100; assert(i==100) end)()
  ;(function () local i = 1000; assert(i==1000) end)()
  assert(i == 10)
end)()



f = nil

local f
local x = 1

;(function ()
  local a
  load('local a = {}')()
  assert(a == nil)
end)()

function f (a)
  local _1, _2, _3, _4, _5
  local _6, _7, _8, _9, _10
  local x = 3
  local b = a
  local c,d = a,b
  if (d == b) then
    assert(b == 2)
  else
    assert(nil)
  end
  assert(x == 3)
  local f = 10
end

local a, b
repeat a,b=1,2; assert(a+1==b); until a+b==3


assert(x == 1)

f(2)
assert(type(f) == 'function')

// A bare declaration binds a new local before compiling its body.
;(function ()
  local original = print
  ;(function ()
    function print (n)
      if n == 0 then return 1 end
      return n * print(n - 1)
    end
    assert(print(4) == 24)
  end)()
  assert(print == original)
end)()

local c = table.create(0); local f = assert(load("return function(t) t.a = 3 end"))()
assert(c.a == nil)
f(c)
assert(c.a == 3)

// old test for limits for special instructions
;(function ()
  local i = 2
  local p = 4    // p == 2^i
  repeat
    for j=-3,3 do
      assert(load(string.format("""local a=%s;
                                        a=a+%s;
                                        assert(a ==2^%s)""", j, p-j, i), '')) ()
      assert(load(string.format("""local a=%s;
                                        a=a-%s;
                                        assert(a==-2^%s)""", -j, p-j, i), '')) ()
      assert(load(string.format("""local a,b=0,%s;
                                        a=b-%s;
                                        assert(a==-2^%s)""", -j, p-j, i), '')) ()
    end
    p = 2 * p;  i = i + 1
  until p <= 0
end)()

print'+'


local function checktableallocation ()
  // testing clearing of dead elements from tables
  collectgarbage("stop")   // stop GC
  local a = fields([table.create(0), 4, 3, 0, 'alo', 1, 'a1234567890123456789012345678901234567890', 10])

  local t = T.querytab(a)

  for k,_ in pairs(a) do table.delete(a, k) end
  collectgarbage()   // restore GC and collect dead fields in 'a'
  local k
  for i=0,t-1 do
    k = T.querytab(a, i)
    assert(k == nil or type(k) == 'number' or k == 'alo')
  end

  // testing allocation errors during table insertions
  local a = table.create(0)
  local function additems ()
    a.x = true; a.y = true; a.z = true
    a[1] = true
    a[2] = true
  end
  local st, msg, count
  for i = 1, math.huge do
    T.alloccount(i)
    st, msg = pcall(additems)
    T.alloccount()
    count = 0
    for k, v in pairs(a) do
      assert(a[k] == v)
      count = count + 1
    end
    if st then assert(count == 5); break end
  end
end


if T then checktableallocation() end

// These are ordinary lexical names; neither changes free-name lookup.
;(function ()
  local _ENV, _G = {math: false}, 42
  local function capture() return _ENV.math, _G end
  local x, y = capture()
  assert(x == false and y == 42 and math.sqrt(9) == 3)
end)()

print('OK')
return 5,f
end

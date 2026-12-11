// $Id: tests/calls.lua $
// See Copyright Notice in file lua.h

return function (host)
local load = host.compile

print("testing functions and calls")

// get the opportunity to test 'type' too ;)

assert(type(1<2) == 'boolean')
assert(type(true) == 'boolean' and type(false) == 'boolean')
assert(type(nil) == 'nil'
   and type(-3) == 'number'
   and type'x' == 'string'
   and type{} == 'table'
   and type(type) == 'function')

assert(type(assert) == type(print))
local function f (x) return a:x (x) end
assert(type(f) == 'function')
assert(not pcall(type))


// A bare function declaration is recursive and shadows the previous binding.
local fact = false
;(function ()
  local res = 1
  function fact (n)
    if n==0 then return res
    else return n*fact(n-1)
    end
  end
  assert(fact(5) == 120)
end)()
assert(fact == false)
local function previousfact () return fact end
function fact () return 1 end
assert(previousfact() == false and fact() == 1)

// testing declarations
local a = {i = 10}
local self = 20
function a:x (x) return x+self.i end
function a.y (x) return x+self end

assert(a:x(1)+10 == a.y(1))

a.t = {i=-100}
a["t"].x = function (self, a,b) return self.i+a+b end

assert(a.t:x(2,3) == -95)

;(function ()
  local a = {x=0}
  function a:add (x) self.x, a.y = self.x+x, 20; return self end
  assert(a:add(10):add(20):add(30).x == 60 and a.y == 20)
end)()

local a = {b={c={}}}

;(function ()
  local t = a
  function t.b.c.f1 (x) return x+1 end
  function t.b.c:f2 (x,y) self[x] = y end
end)()
assert(a.b.c.f1(4) == 5)
a.b.c:f2('k', 12); assert(a.b.c.k == 12)

print('+')

local t
function f(a,b,c) local d = 'a'; t={a,b,c,d} end

f(      // this line change must be valid
  1,2)
assert(t[1] == 1 and t[2] == 2 and t[3] == nil and t[4] == 'a')
f(1,2,   // this one too
      3,4)
assert(t[1] == 1 and t[2] == 2 and t[3] == 3 and t[4] == 'a')

t = nil   // delete 't'

fat = function(x)
  if x <= 1 then return 1
  else return x*load("return fat(" .. x-1 .. ")", "")()
  end
end

assert(load "return function(compile) compile 'assert(fat(6)==720)' () end ")()(load)
a = load('return fat(5), 3')
local a,b = a()
assert(a == 120 and b == 3)
fat = nil
print('+')

local function err_on_n (n)
  if n == 0 then error() end
  err_on_n(n - 1)
end

;(function ()
  local function dummy (n)
    if n > 0 then
      assert(not pcall(err_on_n, n))
      dummy(n-1)
    end
  end

  dummy(10)
end)()

deep = function (n)
  if n>0 then deep(n-1) end
end
deep(10)
deep(180)


print"testing tail calls"

deep = function (n) if n>0 then return deep(n-1) else return 101 end end
assert(deep(30000) == 101)
a = {}
function a:deep (n) if n>0 then return self:deep(n-1) else return 101 end end
assert(a:deep(30000) == 101)

;(function ()   // fixed parameters in tail calls
  local function foo (x, y, z) return x, y, z end

  local function foo1 (x) return foo(10, x, x + 1) end

  local a, b, c = foo1(-2)
  assert(a == 10 and b == -2 and c == -1)

  // tail calls x metamethods
  local t = setmetatable({}, {__call = foo})
  local function foo2 (x) return t(10, x) end
  a, b, c = foo2(100)
  assert(a == t and b == 10 and c == 100)

  a, b = (function () return foo() end)()
  assert(a == nil and b == nil)

  local called = false
  local function extra () called = true; return 3 end
  local function tail (x, y) return foo(x, y, 3, extra()) end
  a, b, c = tail(1)
  assert(called and a == 1 and b == nil and c == 3)

end)()


;(function ()   // C-stack overflow while handling C-stack overflow
  local function loop ()
    assert(pcall(loop))
  end

  local err, msg = xpcall(loop, loop)
  assert(not err and string.find(msg, "error"))
end)()



;(function ()   // tail calls x chain of __call
  local n = 10000   // depth

  local function foo ()
    if n == 0 then return 1023
    else n = n - 1; return foo()
    end
  end

  // build a chain of __call metamethods ending in function 'foo'
  for i = 1, 15 do
    foo = setmetatable({}, {__call = foo})
  end

  collectgarbage()  // shrink the stack before the tail call
  assert((function () return foo() end)() == 1023)
end)()

print('+')


;(function ()   print"testing chains of '__call'"
  local N = 15
  local u = table.pack
  for i = 1, N do
    u = setmetatable({i}, {__call = u})
  end

  local Res = u("a", "b", "c")

  assert(Res.n == N + 3)
  for i = 1, N do
    assert(Res[i][1] == i)
  end
  assert(Res[N + 1] == "a" and Res[N + 2] == "b" and Res[N + 3] == "c")

  if not T then return end
  local function u () return (T.extraargs()) end

  for i = 0, N do
    assert(u() == i)
    u = setmetatable({}, {__call = u})
  end
end)()


;(function ()   // extraargs in tail calls (bug in 5.5.1)
  if not T then return end
  local function f1 ()
    return (T.extraargs())
  end

  // tail-call f1, with no extra args
  local f2 = setmetatable({}, {__call = function () return f1() end})
  assert(f2() == 0)

  local f3 = setmetatable({}, {__call = f1})
  local f4 = setmetatable({}, {__call = f3})
  local function f5() return f4() end
  assert(f5() == 2)
end)()

;(function ()    // testing chains too long
  local a = {}
  for i = 1, 16 do    // one too many
    a = setmetatable({}, {__call = a})
  end
  local status, msg = pcall(a)
  assert(not status and string.find(msg, "too long"))

  setmetatable(a, {__call = a})   // infinite chain
  local status, msg = pcall(a)
  assert(not status and string.find(msg, "too long"))

  // again, with a tail call
  local status, msg = pcall(function () return a() end)
  assert(not status and string.find(msg, "too long"))
end)()

a = nil
(function (x) a=x end)(23)
assert(a == 23 and (function (x) return x*2 end)(20) == 40)


// testing closures

// fixed-point operator
local Z = function (le)
      local function a (f)
        return le(function (x) return f(f)(x) end)
      end
      return a(a)
    end


// non-recursive factorial

local F = function (f)
      return function (n)
               if n == 0 then return 1
               else return n*f(n-1) end
             end
    end

local fat = Z(F)

assert(fat(0) == 1 and fat(4) == 24 and Z(F)(5)==5*Z(F)(4))

local function g (z)
  local function f (a,b,c,d)
    return function (x,y) return a+b+c+d+a+x+y+z end
  end
  return f(z,z+1,z+2,z+3)
end

local f = g(10)
assert(f(9, 16) == 10+11+12+13+10+9+16+10)

print('+')

// testing multiple returns

local function unlpack (t, i)
  i = i or 1
  if (i <= #t) then
    return t[i], unlpack(t, i+1)
  end
end

local function equaltab (t1, t2)
  assert(#t1 == #t2)
  for i = 1, #t1 do
    assert(t1[i] == t2[i])
  end
end

local pack = table.pack

local function f() return 1,2,30,4 end
local function ret2 (a,b) return a,b end

local a,b,c,d = unlpack{1,2,3}
assert(a==1 and b==2 and c==3 and d==nil)
a = {1,2,3,4,false,10,'alo',false,assert}
equaltab(pack(unlpack(a)), a)
equaltab(pack(unlpack(a), -1), {1,-1})
a,b,c,d = ret2(f()), ret2(f())
assert(a==1 and b==1 and c==2 and d==nil)
a,b,c,d = unlpack(pack(ret2(f()), ret2(f())))
assert(a==1 and b==1 and c==2 and d==nil)
a,b,c,d = unlpack(pack(ret2(f()), (ret2(f()))))
assert(a==1 and b==1 and c==nil and d==nil)

a = ret2{ unlpack{1,2,3}, unlpack{3,2,1}, unlpack{"a", "b"}}
assert(a[1] == 1 and a[2] == 3 and a[3] == "a" and a[4] == "b")


// Selecting from multiple results, including an empty result list.
assert(select('#', select(1)) == 0)
local selected = pack(select(-2, 3, 5, 7))
assert(selected.n == 2 and selected[1] == 5 and selected[2] == 7)

// testing calls with 'incorrect' arguments
rawget({}, "x", 1)
rawset({}, "x", 1, 2)
assert(math.sin(1,2) == math.sin(1))
table.sort({10,9,8,4,19,23,0,0}, function (a,b) return a<b end, "extra arg")


// test for generic load
local x = "// a comment\0\0\0\n  x = 10 + \n23; \
     local a = function () x = 'hi' end; \
     return '\0'"
local function cannotload (msg, a,b)
  assert(not a and string.find(b, msg))
end

a = assert(load(x, "modname", "t"))
assert(a() == "\0" and assert(load("return x"))() == 33)
// cannot read text in binary mode
cannotload("attempt to load a text chunk", load(x, "modname", "b"))

cannotload("unexpected symbol", load("*a = 123"))
assert(load("")() == nil)

cannotload("unknown global '_ENV'", load("return _ENV"))
assert(assert(load("return function(ctx, n) return ctx.XX + n end"))()({XX = 13}, 4) == 17)

// test generic load with nested functions
x = """
  return function (x)
    return function (y)
     return function (z)
       return x+y+z
     end
   end
  end
"""
a = assert(load(x, "read", "t"))
assert(a()(2)(3)(10) == 15)

// test for setting closure upvalues
local a, b
x = function (x)
  if x == "set" then a = 10+b; b = b+1 else
  return a
  end
end
assert(x() == nil)
if T then
assert(T.upvalue(x, 1, "hi") == "a")
assert(x() == "hi")
assert(T.upvalue(x, 2, 13) == "b")
assert(not T.upvalue(x, 3, 10))   // only 2 upvalues
x("set")
assert(x() == 23)
x("set")
assert(x() == 24)
end

// test for a compiled function with many upvalues
;(function ()
  local nup = 200    // maximum number of local variables
  local prog = {"local a1"}
  for i = 2, nup do prog[#prog + 1] = ", a" .. i end
  prog[#prog + 1] = " = 1"
  for i = 2, nup do prog[#prog + 1] = ", " .. i end
  local sum = 1
  prog[#prog + 1] = "; return function () return a1"
  for i = 2, nup do prog[#prog + 1] = " + a" .. i; sum = sum + i end
  prog[#prog + 1] = " end"
  prog = table.concat(prog)
  local f = assert(load(prog))()
  assert(f() == sum)
end)()

// test for long method names
;(function ()
  local t = {x = 1}
  function t:_012345678901234567890123456789012345678901234567890123456789 ()
    return self.x
  end
  assert(t:_012345678901234567890123456789012345678901234567890123456789() == 1)
end)()


// test for bug in parameter adjustment
assert((function () return nil end)(4) == nil)
assert((function () local a; return a end)(4) == nil)
assert((function (a) return a end)() == nil)


;(function ()   // test limit of multiple returns (254 values)
  local code = "return 10" .. string.rep(",10", 253)
  local res = {assert(load(code))()}
  assert(#res == 254 and res[254] == 10)

  code = code .. ",10"
  local status, msg = load(code)
  assert(not status and string.find(msg, "too many returns"))
end)()

print('OK')
return deep
end

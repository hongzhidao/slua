// $Id: tests/gc.lua $
// See Copyright Notice in file lua.h

return function (host)
local load = host.compile

print('testing incremental garbage collection')

assert(collectgarbage("isrunning"))

collectgarbage()

local oldmode = collectgarbage("incremental")

// changing modes should return previous mode
assert(collectgarbage("generational") == "incremental")
assert(collectgarbage("generational") == "generational")
assert(collectgarbage("incremental") == "generational")
assert(collectgarbage("incremental") == "incremental")


local function nop () end

local function gcinfo ()
  return collectgarbage"count" * 1024
end


// test weird parameters to 'collectgarbage'
;(function ()
  collectgarbage("incremental")
  local opause = collectgarbage("param", "pause", 100)
  local ostepmul = collectgarbage("param", "stepmul", 100)
  assert(collectgarbage("param", "pause") == 100)
  assert(collectgarbage("param", "stepmul") == 100)
  local t = {0, 2, 10, 90, 500, 5000, 30000, 0x7ffffffe}
  for i = 1, #t do
    collectgarbage("param", "pause", t[i])
    for j = 1, #t do
      collectgarbage("param", "stepmul", t[j])
      collectgarbage("step", t[j])
    end
  end
  // restore original parameters
  collectgarbage("param", "pause", opause)
  collectgarbage("param", "stepmul", ostepmul)
  collectgarbage()
end)()


//
// test the "size" of basic GC steps (whatever they mean...)
//
;(function ()  print("steps")

  local function dosteps (siz)
    collectgarbage()
    local a = {}
    local b
    for i=1,100 do a[i] = {{}}; b = {} end
    local x = gcinfo()
    local i = 0
    repeat   // do steps until it completes a collection cycle
      i = i+1
    until collectgarbage("step", siz)
    assert(gcinfo() < x)
    return i    // number of steps
  end


  if not _port then
    collectgarbage"stop"
    assert(dosteps(10) < dosteps(2))
    collectgarbage"restart"
  end

end)()


local roots = {["while"] = 234}


//
// tests for GC activation when creating different kinds of objects
//
local function capture(value) return function () return value end end
local function GC1 ()
  local u
  local b     // (above 'u' it in the stack)
  local finish = false
  u = setmetatable({}, {__gc = function () finish = true end})
  b = {34}
  repeat u = {} until finish
  assert(b[1] == 34)   // 'u' was collected, but 'b' was not

  finish = false; local i = 1
  u = setmetatable({}, {__gc = function () finish = true end})
  repeat i = i + 1; u = tostring(i) .. tostring(i) until finish
  assert(b[1] == 34)   // 'u' was collected, but 'b' was not

  finish = false
  u = setmetatable({}, {__gc = function () finish = true end})
  repeat u = capture() until finish
  assert(b[1] == 34)   // 'u' was collected, but 'b' was not
end

local function GC2 ()
  local u
  local finish = false
  u = {setmetatable({}, {__gc = function () finish = true end})}
  local b = {34}
  repeat u = {{}} until finish
  assert(b[1] == 34)   // 'u' was collected, but 'b' was not

  finish = false; local i = 1
  u = {setmetatable({}, {__gc = function () finish = true end})}
  repeat i = i + 1; u = {tostring(i) .. tostring(i)} until finish
  assert(b[1] == 34)   // 'u' was collected, but 'b' was not

  finish = false
  u = {setmetatable({}, {__gc = function () finish = true end})}
  repeat u = {capture()} until finish
  assert(b[1] == 34)   // 'u' was collected, but 'b' was not
end

GC1(); GC2()


;(function ()
  print("creating many objects")

  local limit = 5000

  local a
  for i = 1, limit do
    a = {}; a = nil
  end

  local a = "a"

  for i = 1, limit do
    a = i .. "b";
    a = string.gsub(a, '(%d%d*)', "%1 %1")
    a = "a"
  end



  a = {}

  function a:test ()
    for i = 1, limit do
      load(string.format("temp = function(a) return 'a%d' end", i), "")()
      assert(temp() == string.format('a%d', i))
    end
  end

  a:test()
  temp = false
end)()


// collection of functions without locals, globals, etc.
;(function () local f = function () end end)()


print("functions with errors")
local prog = """
do
  a = 10;
  function foo(x,y)
    a = sin(a+0.456-0.23e-12);
    return function (z) return sin(%x+z) end
  end
  local x = function (w) a=a+w; end
end
"""
;(function ()
  local step = 1
  if _soft then step = 13 end
  for i=1, string.len(prog), step do
    for j=i, string.len(prog), step do
      pcall(load(string.sub(prog, i, j), ""))
    end
  end
end)()
a = false
x = false

;(function ()
  print('long strings')
  local x = "01234567890123456789012345678901234567890123456789012345678901234567890123456789"
  assert(string.len(x)==80)
  local s = ''
  local k = math.min(300, (math.maxinteger \ 80) \ 2)
  for n = 1, k do s = s..x; tostring(n)  end
  assert(string.len(s) == k*80)
  s = string.sub(s, 1, 10000)
  local s, i = string.gsub(s, '(%d%d%d%d)', '')
  assert(i==10000 \ 4)

  assert(roots["while"] == 234)
  roots["while"] = nil
end)()


local function checkpace ()
  // test the pace of the collector
  collectgarbage(); collectgarbage()
  local x = gcinfo()
  collectgarbage"stop"
  local a
  repeat
    a = {}
  until gcinfo() > 3 * x
  collectgarbage"restart"
  assert(collectgarbage("isrunning"))
  local a
  repeat
    a = {}
  until gcinfo() <= x * 2
end
if not _port then checkpace() end


print("clearing tables")
local lim = 15
local a = {}
// fill a with `collectable' indices
for i=1,lim do a[{}] = i end
b = {}
for k,v in pairs(a) do b[k]=v end
// remove all indices and collect them
for n in pairs(b) do
  table.delete(a, n)
  assert(type(n) == 'table' and next(n) == nil)
  collectgarbage()
end
b = nil
collectgarbage()
for n in pairs(a) do error'cannot be here' end
for i=1,lim do a[i] = i end
for i=1,lim do assert(a[i] == i) end


// __mode is an ordinary field. Even a nil-valued entry retains its key.
local function checkstrongrefs (mode)
  local finalized = 0
  local mt = {__gc = function () finalized = finalized + 1 end}
  local t = setmetatable({}, {__mode = mode})
  t[setmetatable({}, mt)] = nil
  t[1] = setmetatable({owner = t}, mt)
  t.field = setmetatable({}, mt)
  collectgarbage()
  assert(finalized == 0 and getmetatable(t).__mode == mode)
  assert(t[1].owner == t and getmetatable(t.field) == mt)
  for k,v in pairs(t) do
    if type(k) == 'table' then assert(v == nil and table.delete(t, k)) end
  end
  collectgarbage()
  assert(finalized == 1)
  t = nil
  collectgarbage()
  assert(finalized == 3)
end
for _, mode in ipairs{'k', 'v', 'kv'} do checkstrongrefs(mode) end

// testing errors during GC
local function checkfinalizererrors ()
  collectgarbage("stop")   // stop collection
  local u = {}
  local s = {}
  setmetatable(u, {__gc = function (o)
    local i = o.index
    s[i] = true
    assert(not s[i - 1])   // check proper finalization order
    if i == 8 then error("@expected@") end   // error during GC
  end})

  for i = 6, 10 do
    setmetatable({index = i}, getmetatable(u))
  end

  warn("@on"); warn("@store")
  collectgarbage()
  assert(string.find(_WARN, "error in __gc"))
  assert(string.match(_WARN, "@(.-)@") == "expected"); _WARN = false
  for i = 8, 10 do assert(s[i]) end

  for i = 1, 5 do
    setmetatable({index = i}, getmetatable(u))
  end

  collectgarbage()
  for i = 1, 10 do assert(s[i]) end

  getmetatable(u).__gc = nil
  warn("@normal")

end
if T then checkfinalizererrors() end
print '+'


// testing userdata
local function checkuserdata ()
  local function newproxy(u)
    return T.setmetatable(T.newuserdata(0), getmetatable(u))
  end

  collectgarbage("stop")   // stop collection
  local u = newproxy(nil)
  T.setmetatable(u, {__gc = true})
  local finalized = 0
  local mt = getmetatable(u)
  mt.__gc = function (o)
    assert(getmetatable(o) == mt)
    finalized = finalized + 1
  end
  for i = 1, 10 do newproxy(u) end
  u = nil
  collectgarbage()
  assert(finalized == 11)
end
if not T then
  (Message or print)('\n >>> testC not active: skipping userdata GC tests <<<\n')

else
  checkuserdata()
end


// The metatable keeps its finalizer and the finalizer's data alive.
local u = setmetatable({}, {__gc = true})
local called = false
getmetatable(u).data = {value = 10}
getmetatable(u).__gc = function (o) called = getmetatable(o).data.value end
u = nil
collectgarbage()
assert(called == 10)

;(function ()   // A deleted hash entry must not retain its string key.
  local a = {}
  // Concatenation makes a VM-owned key (string.rep may use external storage).
  a["a" .. string.rep("a", 2^22 - 1)] = 25   // long string key -> number value
  collectgarbage()
  local k, v = next(a)
  assert(k == string.rep("a", 2^22) and v == 25)
  collectgarbage()  // release temporary strings before measuring the live key
  local withkey = collectgarbage("count")
  assert(table.delete(a, k))
  k = nil
  collectgarbage()
  assert(next(a) == nil)
  // make sure will not try to compare with dead key
  assert(a[string.rep("b", 100)] == nil)
  assert(withkey - collectgarbage("count") >= 2^12 - 1)  // 4 MiB key collected
end)()


// errors during collection
if T then
  warn("@store")
  u = setmetatable({}, {__gc = function () error "@expected error" end})
  u = nil
  collectgarbage()
  assert(string.find(_WARN, "@expected error")); _WARN = false
  warn("@normal")
end


local function checklonglist ()
  print("long list")
  local a = {}
  for i = 1,200000 do
    a = {next = a}
  end
  a = nil
  collectgarbage()
end
if not _soft then checklonglist() end

;(function ()
  collectgarbage()
  collectgarbage"stop"
  collectgarbage("step")   // steps should not unblock the collector
  local x = gcinfo()
  repeat
    for i=1,1000 do a = {} end   // no collection during the loop
  until gcinfo() > 2 * x
  collectgarbage"restart"
  a = false
end)()


local function checkuserdatawrite ()
  // test barrier in sweep phase (backing userdata to gray)
  local u = T.newuserdata(0, 1)   // create a userdata
  collectgarbage()
  collectgarbage"stop"
  local a = {}     // avoid 'u' as first element in 'allgc'
  T.gcstate"enteratomic"
  T.gcstate"sweepallgc"
  local x = {}
  assert(T.gccolor(u) == "black")   // userdata is "old" (black)
  assert(T.gccolor(x) == "white")   // table is "new" (white)
  T.setuservalue(u, x)          // trigger barrier
  assert(T.gccolor(u) == "gray")   // userdata changed back to gray
  collectgarbage"restart"

  print"+"
end


if T then checkuserdatawrite() end

local function checkbarrier ()
  collectgarbage("stop")
  local x = T.newuserdata(0)
  local y = T.newuserdata(0)
  T.setmetatable(y, {__gc = nop})   // bless the new udata before...
  T.setmetatable(x, {__gc = nop})   // ...the old one
  assert(T.gccolor(y) == "white")
  T.checkmemory()
  collectgarbage("restart")
end
if T then checkbarrier() end


local function checknewindexbarrier ()
  collectgarbage("stop")
  T.gcstate("pause")
  local sup = {x = 0}
  local a = setmetatable({}, {__newindex = sup})
  T.gcstate("enteratomic")
  assert(T.gccolor(sup) == "black")
  a.x = {}   // should not break the invariant
  assert(not (T.gccolor(sup) == "black" and T.gccolor(sup.x) == "white"))
  T.gcstate("pause")  // complete the GC cycle
  sup.x.y = 10
  collectgarbage("restart")
end
if T then checknewindexbarrier() end


local function checkemergency ()
  print("emergency collections")
  collectgarbage()
  collectgarbage()
  T.totalmem(T.totalmem() + 200)
  local a
  for i=1,200 do a = {} end
  T.totalmem(0)
  collectgarbage()
  local t = T.totalmem("table")
  local a = {{}, {}, {}}   // create 4 new tables
  assert(T.totalmem("table") == t + 4)
  t = T.totalmem("function")
  a = function () end   // create 1 new closure
  assert(T.totalmem("function") == t + 1)
end
if T then checkemergency() end


// create an object to be collected when state is closed
;(function ()
  local setmetatable,assert,type,print,getmetatable =
        setmetatable,assert,type,print,getmetatable
  local tt = {}
  tt.__gc = function (o)
    assert(getmetatable(o) == tt)
    // create new objects during GC
    local a = 'xuxu'..(10+3)..'joao', {}
    ___Glob = o  // resurrect object!
    setmetatable({}, tt)  // creates a new one with same metatable
    print(">>> closing state " .. "<<<\n")
  end
  local u = setmetatable({}, tt)
  ___Glob = {u}   // avoid object being collected before program end
end)()

// create several objects to raise errors when collected while closing state
local function checkclosingstate ()
  local error, assert, find, warn = error, assert, string.find, warn
  local n = 0
  local lastmsg
  local mt = {__gc = function (o)
    n = n + 1
    assert(n == o[1])
    if n == 1 then
      _WARN = false
    elseif n == 2 then
      assert(find(_WARN, "@expected warning"))
      lastmsg = _WARN    // get message from previous error (first 'o')
    else
      assert(lastmsg == _WARN)  // subsequent error messages are equal
    end
    warn("@store"); _WARN = false
    error"@expected warning"
  end}
  for i = 10, 1, -1 do
    // create object and preserve it until the end
    table.insert(___Glob, setmetatable({i}, mt))
  end
end
if T then checkclosingstate() end

// just to make sure
assert(collectgarbage'isrunning')

;(function ()    // check that the collector is not reentrant in incremental mode
  local res = true
  setmetatable({}, {__gc = function ()
    res = collectgarbage()
  end})
  collectgarbage()
  assert(not res)
end)()


collectgarbage(oldmode)


local function checkfinalizerstack ()
  print("testing stack issues when calling finalizers")

  local X
  local obj

  local function initobj ()
    X = false
    obj = setmetatable({}, {__gc = function ()  X = true end})
  end

  local function loop (n)
    if n > 0 then loop(n - 1) end
  end

  // should not try to call finalizer without a CallInfo available
  initobj()
  loop(20)   // ensure stack space
  T.resetCI()   // remove extra CallInfos
  T.alloccount(0)   // cannot allocate more CallInfos
  obj = nil
  collectgarbage()   // will not call finalizer
  T.alloccount()
  assert(X == false)
  collectgarbage()   // now will call finalizer (it was still pending)
  assert(X == true)

  // should not try to call finalizer without stack space available
  initobj()
  loop(5)     // ensure enough CallInfos
  // Leave space for alloccount's C frame, but not for a finalizer.
  T.reallocstack(21)
  T.alloccount(0)   // cannot reallocate stack
  obj = nil
  collectgarbage()   // will not call finalizer
  T.alloccount()
  assert(X == false)
  collectgarbage()   // now will call finalizer (it was still pending)
  assert(X == true)
end
if T then checkfinalizerstack() end


print('OK')
end

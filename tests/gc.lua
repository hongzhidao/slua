// $Id: tests/gc.lua $
// See Copyright Notice in file lua.h

return function (host)
local fields = host.fields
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
  local t = [0, 2, 10, 90, 500, 5000, 30000, 0x7ffffffe]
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
    local a = host.newtable()
    local b
    for i=1,100 do a[i] = [host.newtable()]; b = host.newtable() end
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


local roots = {"while": 234}


;(function ()
  print("creating many objects")

  local limit = 5000

  local a
  for i = 1, limit do
    a = host.newtable(); a = nil
  end

  local a = "a"

  for i = 1, limit do
    a = i .. "b";
    a = string.gsub(a, '(%d%d*)', "%1 %1")
    a = "a"
  end



  a = host.newtable()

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
    a = host.newtable()
  until gcinfo() > 3 * x
  collectgarbage"restart"
  assert(collectgarbage("isrunning"))
  local a
  repeat
    a = host.newtable()
  until gcinfo() <= x * 2
end
if not _port then checkpace() end


print("clearing tables")
local lim = 15
local a = host.newtable()
// fill a with `collectable' indices
for i=1,lim do a[host.newtable()] = i end
b = host.newtable()
for k,v in pairs(a) do b[k]=v end
// remove all indices and collect them
for n in pairs(b) do
  host.tabledelete(a, n)
  assert(type(n) == 'table' and next(n) == nil)
  collectgarbage()
end
b = nil
collectgarbage()
for n in pairs(a) do error'cannot be here' end
for i=1,lim do a[i] = i end
for i=1,lim do assert(a[i] == i) end


// Live table entries retain both the key and the value.
;(function ()
  local t = fields([{k:1}, {v:2}])
  collectgarbage()
  local k,v = next(t)
  assert(k.k == 1 and v.v == 2)
end)()

;(function ()   // A deleted hash entry must not retain its string key.
  local a = host.newtable()
  // Concatenation makes a VM-owned key (string.rep may use external storage).
  a["a" .. string.rep("a", 2^22 - 1)] = 25   // long string key -> number value
  collectgarbage()
  local k, v = next(a)
  assert(k == string.rep("a", 2^22) and v == 25)
  collectgarbage()  // release temporary strings before measuring the live key
  local withkey = collectgarbage("count")
  assert(host.tabledelete(a, k))
  k = nil
  collectgarbage()
  assert(next(a) == nil)
  // make sure will not try to compare with dead key
  assert(a[string.rep("b", 100)] == nil)
  assert(withkey - collectgarbage("count") >= 2^12 - 1)  // 4 MiB key collected
end)()


local function checklonglist ()
  print("long list")
  local a = host.newtable()
  for i = 1,200000 do
    a = {next: a}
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
    for i=1,1000 do a = host.newtable() end   // no collection during the loop
  until gcinfo() > 2 * x
  collectgarbage"restart"
  a = false
end)()


local function checkuserdatawrite ()
  // test barrier in sweep phase (backing userdata to gray)
  local u = T.newuserdata(0, 1)   // create a userdata
  collectgarbage()
  collectgarbage"stop"
  local a = host.newtable()     // avoid 'u' as first element in 'allgc'
  T.gcstate"enteratomic"
  T.gcstate"sweepallgc"
  local x = host.newtable()
  assert(T.gccolor(u) == "black")   // userdata is "old" (black)
  assert(T.gccolor(x) == "white")   // table is "new" (white)
  T.setuservalue(u, x)          // trigger barrier
  assert(T.gccolor(u) == "gray")   // userdata changed back to gray
  collectgarbage"restart"

  print"+"
end


if T then checkuserdatawrite() end

local function checkemergency ()
  print("emergency collections")
  collectgarbage()
  collectgarbage()
  T.totalmem(T.totalmem() + 200)
  local a
  for i=1,200 do a = host.newtable() end
  T.totalmem(0)
  collectgarbage()
  local t = T.totalmem("object")
  local a = {x: {}, y: {}, z: {}}   // create four new objects
  assert(T.totalmem("object") == t + 4)
  t = T.totalmem("function")
  a = function () end   // create 1 new closure
  assert(T.totalmem("function") == t + 1)
end
if T then checkemergency() end


// just to make sure
assert(collectgarbage'isrunning')

collectgarbage(oldmode)

print('OK')
end

// $Id: tests/memerr.lua $
// See Copyright Notice in file lua.h

return function (host)
local load, loadfile = host.compile, host.compilefile


local function checkerr (msg, stat, err)
  assert(not stat and string.find(err, msg))
end

if not T then
  (Message or print)
      ('\n >>> testC not active: skipping memory error tests <<<\n')
  return
end

print("testing memory-allocation errors")

local debug = debug

local pack = table.pack

// standard error message for memory errors
local MEMERRMSG = "not enough memory"


;(function ()  // a finished buffer transfers its allocation to the result string
  collectgarbage()
  local s = string.rep('a', 10000)    // large string
  local m = T.totalmem()
  collectgarbage("stop")
  s = string.upper(s)    // allocate buffer + new string (10K each)
  // ensure buffer was deallocated
  assert(T.totalmem() - m <= 11000)
  collectgarbage("restart")
end)()

;(function ()  // now some tests for freeing buffer in case of errors
  local lim = 10000           // some size larger than the static buffer
  local extra = 2000          // some extra memory (for callinfo, etc.)

  local s = string.rep("a", lim)

  // concat this table needs two buffer resizes (one for each 's')
  local a = {s, s}

  collectgarbage(); collectgarbage()

  local m = T.totalmem()
  collectgarbage("stop")

  // error in the first buffer allocation
  T. totalmem(m + extra)
  assert(not pcall(table.concat, a))
  // first buffer was not even allocated
  assert(T.totalmem() - m <= extra)

  // error in the second buffer allocation
  T. totalmem(m + lim + extra)
  assert(not pcall(table.concat, a))
  // first buffer was released during stack unwind
  assert(T.totalmem() - m <= extra)

  // buffer storage is reused for the final string
  T.totalmem(m + 2*lim + extra)
  assert(#table.concat(a) == 2*lim)

  T.totalmem(0)     // remove memory limit
  collectgarbage("restart")

  print'+'
end)()


// memory error in panic function
T.totalmem(T.totalmem()+10000)   // set low memory limit (+10k)
assert(T.checkpanic("newuserdata 20000") == MEMERRMSG)
T.totalmem(0)          // restore high limit


;(function ()  print("testing emergency collection when resizing a table")
  collectgarbage('stop')

  local t = setmetatable(table.create(128), {__mode = 'v'})
  t[1], t[2], t[128] = true, true, {kept = true}

  // Allow allocation of the new hash, but force the subsequent
  // replacement-array allocation to fail and trigger emergency GC.
  local hashbytes = 2 * T.sizes().Node   // size for the new hash
  T.totalmem(T.totalmem() + hashbytes)
  t[129] = true   // rehash
  T.totalmem(0)

  assert(rawget(t, 128).kept)    // still reachable after emergency GC

  collectgarbage('restart')
  print('+')
end)()


// {==================================================================
// Testing memory limits
// ===================================================================

checkerr("block too big", pcall(T.newuserdata, math.maxinteger))
collectgarbage()
local f = load"local a={}; for i=1,100000 do a[i]=i end"
T.alloccount(10)
checkerr(MEMERRMSG, pcall(f))
T.alloccount()          // remove limit


// preallocate stack space
local function deep (n) if n > 0 then deep(n - 1) end end


// test memory errors; increase limit for maximum memory by steps,
// so that we get memory errors in all allocations of a given
// task, until there is enough memory to complete the task without
// errors.
local function testbytes (s, f)
  collectgarbage()
  local M = T.totalmem()
  local oldM = M
  local a,b = nil
  while true do
    collectgarbage(); collectgarbage()
    deep(4)
    T.totalmem(M)
    a, b = T.testC("pcall 0 1 0; pushstatus; return 2", f)
    T.totalmem(0)  // remove limit
    if a and b == "OK" then break end       // stop when no more errors
    if b ~= "OK" and b ~= MEMERRMSG then    // not a memory error?
      error(a, 0)   // propagate it
    end
    M = M + 7   // increase memory limit
  end
  print(string.format("minimum memory for %s: %d bytes", s, M - oldM))
  return a
end

// test memory errors; increase limit for number of allocations one
// by one, so that we get memory errors in all allocations of a given
// task, until there is enough allocations to complete the task without
// errors.

local function testalloc (s, f)
  collectgarbage()
  local M = 0
  local a,b = nil
  while true do
    collectgarbage(); collectgarbage()
    deep(4)
    T.alloccount(M)
    a, b = T.testC("pcall 0 1 0; pushstatus; return 2", f)
    T.alloccount()  // remove limit
    if a and b == "OK" then break end       // stop when no more errors
    if b ~= "OK" and b ~= MEMERRMSG then    // not a memory error?
      error(a, 0)   // propagate it
    end
    M = M + 1   // increase allocation limit
  end
  print(string.format("minimum allocations for %s: %d allocations", s, M))
  return M
end


local function testamem (s, f)
  local aloc = testalloc(s, f)
  local res = testbytes(s, f)
  return {aloc = aloc, res = res}
end


local b = testamem("function call", function () return 10 end)
assert(b.res == 10 and b.aloc == 0)

testamem("state creation", function ()
  local st = T.newstate()
  if st then T.closestate(st) end   // close new state
  return st
end)

testamem("empty-table creation", function ()
  return {}
end)

testamem("string creation", function ()
  return "XXX" .. "YYY"
end)

;(function ()   // external strings
  local str = string.rep("a", 100)
  testamem("creating external strings", function ()
    return T.externstr(str)
  end)
end)()


// testing memory x compiler

testamem("loadstring", function ()
  return load("x=1")  // try to do load a string
end)


local testprog = """
local function foo () return end
local t = {"x"}
AA = "aaa"
for i = 1, #t do AA = AA .. t[i] end
return true
"""

// testing memory x dofile
AA = false
local t = host.tmpdir .. "/fixture"
assert(host.writefile(t, testprog))
testamem("dofile", function ()
  local a = loadfile(t)
  return a and a()
end)

assert(AA == "aaax")


// other generic tests

testamem("gsub", function ()
  local a, b = string.gsub("alo alo", "(a)", function (x) return x..'b' end)
  return (a == 'ablo ablo')
end)

AA = false

testamem("table creation", function ()
  local a, lim = {}, 10
  for i=1,lim do a[i] = i; a[i..'a'] = {} end
  return (type(a[lim..'a']) == 'table' and a[lim] == lim)
end)

testamem("constructors", function ()
  local a = {10, 20, 30, 40, 50; a=1, b=2, c=3, d=4, e=5}
  return (type(a) == 'table' and a.e == 5)
end)

local a = 1
local close = nil
testamem("closure creation", function ()
  close = function (b)
   return function (x) return b + x end
  end
  return (close(2)(4) == 6)
end)

;(function ()   // auxiliary buffer
  local lim = 100
  local a = {}; for i = 1, lim do a[i] = "01234567890123456789" end
  testamem("auxiliary buffer", function ()
    return (#table.concat(a, ",") == 20*lim + lim - 1)
  end)
end)()

testamem("growing stack", function ()
  local function foo (n)
    if n == 0 then return 1 else return 1 + foo(n - 1) end
  end
  return foo(100)
end)


collectgarbage()
collectgarbage()

testamem("finalizers", function ()
  local X = false
  local obj = setmetatable({}, {__gc = function ()  X = true end})
  obj = nil
  T.resetCI()   // remove extra CallInfos
  T.reallocstack(18)   // remove extra stack slots
  collectgarbage()
  return X
end)

// }==================================================================


;(function ()   // memory error while formating error message
  local typename = string.rep("a", 300)  // long enough to need extra buffer
  local obj = setmetatable({}, {__name = typename})
  local hist = "ff"    // history of failures
  // expected error message
  local exp = "number expected, got " .. typename
  local st, msg
  while true do
    T.allocfailhist(hist)
    st, msg = pcall(math.sin, obj)
    // all errors must be either a memory error...
    if msg ~= "not enough memory" then
      T.allocfailhist("")
      // ...or the expected error message
      assert(string.find(msg, exp))
      break
    end
    hist = "." .. hist   // allow one more allocation before failure
  end
end)()


;(function ()
  print("testing error message construction using __name")
  // Bug in 5.5.0: __name can be erased and then collected while
  // the error message is being built.

  local a = {__name = string.rep("a", 300)}
  local t1 = setmetatable({}, a)

  // when collected, it will erase __name from t1's metatable
  local t = setmetatable({}, {__gc = function () a.__name = nil end})

  local function foo(a, b) return a < b end

  // stop-the-world collection
  local oldstm = collectgarbage("param", "stepmul", 0)
  local oldmode = collectgarbage("incremental")

  // collect all garbage and finalize it
  collectgarbage(); collectgarbage()

  // preallocate some stack frames
  deep(10)

  // do not allocate anything after this point, until the point where
  // Lua builds the error message.

  t = nil     // allow it to be finalized

  // This call will force a GC cycle on the next check, and then force
  // an emergency collection when creating the error message, and that
  // collection will collect __name before it is included in the message
  T.allocfailhist("gf.")

  // raise an error to create error message that includes collected __name.
  local st, msg = pcall(foo, t1, 0)
  assert(string.find(msg, string.rep('a', 200)))

  // restore original settings
  collectgarbage("param", "stepmul", oldstm)
  collectgarbage(oldmode)
end)()


print "Ok"
end

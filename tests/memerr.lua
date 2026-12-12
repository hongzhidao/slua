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
  local a = table.pack(s, s)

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

  local t = table.create(128)
  t[1], t[2], t[128] = true, true, {kept: true}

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
local f = load"local a=table.create(0); for i=1,100000 do a[i]=i end"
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
  return {aloc: aloc, res: res}
end


local b = testamem("function call", function () return 10 end)
assert(b.res == 10 and b.aloc == 0)

testamem("state creation", function ()
  local st = T.newstate()
  if st then T.closestate(st) end   // close new state
  return st
end)

testamem("empty-table creation", function ()
  return table.create(0)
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
local t = ["x"]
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
  local a, lim = table.create(0), 10
  for i=1,lim do a[i] = i; a[i..'a'] = table.create(0) end
  return (type(a[lim..'a']) == 'table' and a[lim] == lim)
end)

testamem("constructors", function ()
  local a = {list: [10,20,30,40,50], a:1, b:2, c:3, d:4, e:5}
  return type(a) == 'object' and a.e == 5 and #a.list == 5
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
  local a = table.create(0); for i = 1, lim do a[i] = "01234567890123456789" end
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


// }==================================================================


;(function ()   // memory error while formatting a long argument error
  local detail = string.rep("a", 250)
  local fail = T.makeCfunc("argerror 1 " .. detail)
  local hist = "ff"
  local st, msg
  while true do
    T.allocfailhist(hist)
    st, msg = pcall(fail, 0)
    // all errors must be either a memory error...
    if msg ~= "not enough memory" then
      T.allocfailhist("")
      // ...or the expected error message
      assert(not st and string.find(msg, detail, 1, true), msg)
      break
    end
    hist = "." .. hist   // allow one more allocation before failure
  end
end)()


print "Ok"
end

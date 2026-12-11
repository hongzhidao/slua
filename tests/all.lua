#!./runsuite.sh ../lua
-- $Id: tests/all.lua $
-- See Copyright Notice in file lua.h

return function (host)
local version = "Lua 5.5"
if _VERSION ~= version then
  print("This test suite is for " .. version .. ", not for " .. _VERSION)
  return
end


warn("@on")


local usertests = _U

if usertests then
  _soft = true   -- avoid tests that take too long
  _port = true   -- avoid non-portable tests
  _nomsg = true  -- avoid messages about tests not performed
end


if usertests then T = false end

--[=[
  example of a long [comment],
  [[spanning several [lines]]]

]=]

print("\n\tStarting Tests")

do
  -- set random seed
  local random_x, random_y = math.randomseed()
  print(string.format("random seeds: %d, %d", random_x, random_y))
end

for _, name in ipairs{"require", "package", "io"} do
  local f, msg = host.compile("return " .. name)
  assert(not f and string.find(msg, "unknown global '" .. name .. "'", 1, true))
end


local initclock = host.clock()
local lastclock = initclock
local walltime = os.time()

local collectgarbage = collectgarbage
local showmem

do   -- (

-- track messages for tests not performed
local msgs = {}
Message = function (m)
  if not _nomsg then
    print(m)
    msgs[#msgs+1] = string.sub(m, 3, -3)
  end
end

assert(host.setlocale"C")

local T,print,format,assert,type,unpack,floor =
      T,print,string.format,assert,type,table.unpack,math.floor

-- use K for 1000 and M for 1000000 (not 2^10 -- 2^20)
local function F (m)
  local function round (m)
    m = m + 0.04999
    return format("%.1f", m)      -- keep one decimal digit
  end
  if m < 1000 then return m
  else
    m = m / 1000
    if m < 1000 then return round(m).."K"
    else
      return round(m/1000).."M"
    end
  end
end

local Cstacklevel

if not T then
  local max = 0
  showmem = function ()
    local m = collectgarbage("count") * 1024
    max = (m > max) and m or max
    print(format("    ---- total memory: %s, max memory: %s ----\n",
          F(m), F(max)))
  end
  Cstacklevel = function () return 0 end   -- no info about stack level
else
  showmem = function ()
    T.checkmemory()
    local total, numblocks, maxmem = T.totalmem()
    local count = collectgarbage("count")
    print(format(
      "\n    ---- total memory: %s (%.0fK), max use: %s,  blocks: %d\n",
      F(total), count, F(maxmem), numblocks))
    print(format("\t(strings:  %d, tables: %d, functions: %d, "..
                 "\n\tudata: %d)",
                 T.totalmem"string", T.totalmem"table", T.totalmem"function",
                 T.totalmem"userdata"))
  end

  Cstacklevel = function ()
    local _, _, ncalls = T.stacklevel()
    return ncalls    -- number of C calls
  end
end


local Cstack = Cstacklevel()

--
-- Compile each test file and pass it the host fixtures.
--
local function report (n) print("\n***** FILE '"..n.."'*****") end
local loadfile = host.compilefile
local dofile = function (n, input, helper)
  showmem()
  local c = host.clock()
  print(string.format("time: %g (+%g)", c - initclock, c - lastclock))
  lastclock = c
  report(n)
  local f = assert(loadfile(n))
  if input then return f()(input, helper) end
  return f()
end

dofile('main.lua', host)

-- trace GC cycles
local tracegc = assert(loadfile('tracegc.lua'))()
tracegc.start()

report"gc.lua"
local f = assert(loadfile('gc.lua'))
f()(host)

dofile('db.lua', host)
assert(dofile('calls.lua', host) == deep and deep)
deep = false
assert(loadfile('strings.lua'))()(host)
assert(loadfile('literals.lua'))()(host)
dofile('tpack.lua')
assert(dofile('attrib.lua') == 27)
dofile('gengc.lua')
assert(dofile('locals.lua', host, tracegc) == 5)
dofile('constructs.lua', host)
dofile('code.lua', host)
if not _soft then
  report('big.lua')
  assert(assert(loadfile('big.lua'))()(host) == 'a')
end
dofile('cstack.lua', host, tracegc)
dofile('nextvar.lua', host)
dofile('pm.lua', host)
dofile('utf8.lua', host)
dofile('api.lua', host)
dofile('memerr.lua', host)
assert(dofile('events.lua') == 12)
dofile('closure.lua')
dofile('errors.lua', host)
dofile('math.lua', host)
dofile('sort.lua', host)
dofile('bitwise.lua', host)
assert(dofile('verybig.lua', host) == 10); collectgarbage()
dofile('files.lua', host)

if #msgs > 0 then
  local m = table.concat(msgs, "\n  ")
  warn("#tests not performed:\n  ", m, "\n")
end

print("(there should be two warnings now)")
warn("@on")
warn("#This is ", "an expected", " warning")
warn("@off")
warn("******** THIS WARNING SHOULD NOT APPEAR **********")
warn("******** THIS WARNING ALSO SHOULD NOT APPEAR **********")
warn("@on")
warn("#This is", " another one")

print(string.format("%d-bit integers, %d-bit floats",
        string.packsize("j") * 8, string.packsize("n") * 8))



assert(Cstack == Cstacklevel(),
  "should be at the same C-stack level it was when started the tests")

end   --)

local print, format, clock, time, difftime,
      assert, warn =
      print, string.format, host.clock, os.time, os.difftime,
      assert, warn

-- file with time of last performed test
local fname = T and "time-debug.txt" or "time.txt"
local lasttime

if not usertests then
  -- open file with time of last performed test
  lasttime = tonumber((host.readfile(fname)))
end

collectgarbage()
collectgarbage()
collectgarbage()
collectgarbage()
collectgarbage()
collectgarbage();showmem()

local clocktime = clock() - initclock
walltime = difftime(time(), walltime)

print(format("\n\ntotal time: %.2fs (wall time: %gs)\n", clocktime, walltime))

if not usertests then
  lasttime = lasttime or clocktime    -- if no last time, ignore difference
  -- check whether current test time differs more than 5% from last time
  local diff = (clocktime - lasttime) / lasttime
  local tolerance = 0.05    -- 5%
  if (diff >= tolerance or diff <= -tolerance) then
    warn(format("#time difference from previous test: %+.1f%%",
                  diff * 100))
  end
  assert(host.writefile(fname, tostring(clocktime)))
end

print("final OK !!!")
end

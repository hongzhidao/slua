// $Id: tests/big.lua $
// See Copyright Notice in file lua.h

return function (host)
local load = host.compile

if _soft then
  return 'a'
end

print "testing large tables"

local debug = debug

local lim = 2^18 + 1000
local prog = { "return function(env) local y = {0" }
for i = 1, lim do prog[#prog + 1] = i  end
prog[#prog + 1] = "}\n"
prog[#prog + 1] = "X = y; env.X = X\n"
prog[#prog + 1] = string.format("assert(env.X[%d] == %d)", lim - 1, lim - 2)
prog[#prog + 1] = "return 0 end"
prog = table.concat(prog, ";")

local env = {}
local f = assert(load(prog))()

f(env)
assert(env.X[lim] == lim - 1 and env.X[lim + 1] == lim)
for k in pairs(env) do table.delete(env, k) end

// accesses larger than K (in RK) through metamethods
local accesses, values = {}, {}
setmetatable(env, {
  __index = function (t, n) accesses[#accesses + 1] = 'g'; return values[n] end,
  __newindex = function (t, n, v) accesses[#accesses + 1] = 's'; values[n] = v end,
})

X = nil
assert(f(env) == 0 and table.concat(accesses) == 'sg')

assert(X[lim] == lim - 1 and X[lim + 1] == lim)

// errors in accesses larger than K (in RK)
getmetatable(env).__index = function () end
getmetatable(env).__newindex = function () end
local e, m = pcall(f, env)
assert(not e and string.find(m, "field 'X'"))

// errors in metamethods
getmetatable(env).__newindex = function () error("hi") end
local e, m = xpcall(f, debug.traceback, env)
assert(not e and string.find(m, "'newindex'"))

f, X = nil, false

local function checklargeconcat ()

print "testing string length overflow"

local repstrings = 192          // number of strings to be concatenated
local ssize = math.ceil(2.0^32 / repstrings) + 1   // size of each string

assert(repstrings * ssize > 2.0^32)  // it should be larger than maximum size

local longs = string.rep("\0", ssize)   // create one long string

// create function to concatenate 'repstrings' copies of its argument
local rep = assert(load(
  "return function(a) return " .. string.rep("a", repstrings, "..") .. " end"))()

local a, b = pcall(rep, longs)   // call that function

// it should fail without creating string (result would be too large)
assert(not a and string.find(b, "overflow"))

end
if 2^32 == 0 then checklargeconcat() end   // small integers

print'OK'

return 'a'
end

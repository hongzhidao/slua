// $Id: tests/nextvar.lua $
// See Copyright Notice in file lua.h

return function (host)
local load = host.compile

print('testing objects, next, and for')

local function checkerror (msg, s, err)
  assert(not s and string.find(err, msg))
end



local function countentries (t)
  local e = 0
  for _ in pairs(t) do e = e + 1 end
  return e
end
//--------------------------------------------------------------


local a
// Array iteration includes stored nils and stops at the explicit length.
local values = [10, nil, 30, nil]
local count = 0
for k, v in ipairs(values) do
  count = count + 1
  assert(k == count and v == values[k])
end
assert(count == 4 and #values == 4)

;(function ()
  // alternate insertions and deletions in an almost full hash.
  // In versions pre-5.5, that causes constant rehashings and
  // takes a long time to complete.
  local a = {}
  for i = 1, 2^11 - 1 do
    a[i .. ""] = true
  end

  local key
  for i = 1, 1e5 do
    key = i .. "."
    a[key] = true
    object.delete(a, key)
  end
  assert(countentries(a) == 2^11 - 1)
end)()

for _, lib in ipairs([array, debug, math, object, os, string, utf8]) do
  assert(type(lib) == 'object' and next(lib) ~= nil)
  for k, v in pairs(lib) do
    assert(type(k) == 'string' and object.has(lib, k) and lib[k] == v)
  end
end
if T then assert(type(T) == 'object') end

// Array length includes trailing nils.
assert(#[] == 0)
assert(#[nil] == 1)
assert(#[nil, nil] == 2)
assert(#[nil, nil, nil] == 3)
assert(#[nil, nil, nil, nil] == 4)
assert(#[1, 2, 3, nil, nil] == 5)
print'+'


local nofind = {}
local entries = {print: print, assert: assert}


// next uses always the same iteration function
assert(next({}) == next({}))

local function find (name)
  local n,v
  while 1 do
    n,v = next(entries, n)
    if not n then return nofind end
    assert(object.has(entries, n))
    if n == name then return v end
  end
end

local function find1 (name)
  for n,v in pairs(entries) do
    if n==name then return v end
  end
  return nil  // not found
end


assert(print==find("print") and print == find1("print"))
assert(entries["print"]==find("print"))
assert(assert==find1("assert"))
assert(nofind==find("return"))
assert(not find1("return"))
entries["ret" .. "urn"] = nil
assert(find("return") == nil)
assert(object.delete(entries, "return"))
assert(nofind==find("return"))
entries["xxx"] = 1
assert(entries.xxx==find("xxx"))

// invalid key to 'next'
checkerror("invalid key", pcall(next, {x: 1}, "y"))

// both 'pairs' and 'ipairs' need an argument
checkerror("bad argument", pcall(pairs))
checkerror("bad argument", pcall(ipairs))

print('+')

a = {}
for i=0,10000 do
  if math.fmod(i,10) ~= 0 then
    a['x'..i] = i
  end
end

local n = {n: 0}
for i,v in pairs(a) do
  n.n = n.n+1
  assert(i and v and a[i] == v)
end
assert(n.n == 9000)
a = nil

;(function ()   // clear entries from a snapshot while traversing it
  local a = {}
  for n,v in pairs(entries) do a[n]=v end
  for n,v in pairs(a) do
    if type(v) ~= "function" and
       not string.find(n, "^[%u_]") then
      object.delete(a, n)
    end
    collectgarbage()
  end
end)()


//

local function checknext (a)
  local b = {}
  ;(function () local k,v = next(a); while k do b[k] = v; k,v = next(a,k) end end)()
  for k,v in pairs(b) do assert(a[k] == v) end
  for k,v in pairs(a) do assert(b[k] == v) end
end

checknext({})
checknext({x: 1, y: 2, z: nil})

// erasing values
local t = {one: 1, two: 2, three: 3, four: 4, five: 5}

local n = 0
for k, v in pairs( t ) do
  n = n+1
  assert(t[k] == v)
  object.delete(t, k)
  collectgarbage()
  assert(t[k] == nil)
end
assert(n == 5)


;(function ()  // Deleting the cursor remains valid across a collection.
  local t = {}
  for i = 1, 1000 do t[string.rep('k', 50) .. i] = i end
  local count = 0
  for k, v in pairs(t) do
    assert(t[k] == v and object.delete(t, k))
    collectgarbage('step')
    count = count + 1
  end
  assert(count == 1000 and next(t) == nil)
end)()

for k in pairs({}) do error('unexpected key ' .. k) end
for i=1,0 do error'not here' end
for i=0,1,-1 do error'not here' end
a = nil; for i=1,1 do assert(not a); a=1 end; assert(a)
a = nil; for i=1,1,-1 do assert(not a); a=1 end; assert(a)

;(function ()
  print("testing floats in numeric for")
  local a
  // integer count
  a = 0; for i=1, 1, 1 do a=a+1 end; assert(a==1)
  a = 0; for i=10000, 1e4, -1 do a=a+1 end; assert(a==1)
  a = 0; for i=1, 0.99999, 1 do a=a+1 end; assert(a==0)
  a = 0; for i=9999, 1e4, -1 do a=a+1 end; assert(a==0)
  a = 0; for i=1, 0.99999, -1 do a=a+1 end; assert(a==1)

  // float count
  a = 0; for i=0, 0.999999999, 0.1 do a=a+1 end; assert(a==10)
  a = 0; for i=1.0, 1, 1 do a=a+1 end; assert(a==1)
  a = 0; for i=-1.5, -1.5, 1 do a=a+1 end; assert(a==1)
  a = 0; for i=1e6, 1e6, -1 do a=a+1 end; assert(a==1)
  a = 0; for i=1.0, 0.99999, 1 do a=a+1 end; assert(a==0)
  a = 0; for i=99999, 1e5, -1.0 do a=a+1 end; assert(a==0)
  a = 0; for i=1.0, 0.99999, -1 do a=a+1 end; assert(a==1)
end)()

;(function ()  print("testing NaN in numeric for")
  local NaN = 0/0

  for i = 1, NaN, 1 do error("should not run the loop") end
  for i = 1, NaN, -1 do error("should not run the loop") end
  for i = 1.0, NaN do error("should not run the loop") end
  for i = 1.0, NaN, -1 do error("should not run the loop") end
  for i = NaN, 1 do error("should not run the loop") end
  for i = NaN, 1, -1 do error("should not run the loop") end

  // NaN is not negative, so the loop must be ascending
  // (that's somewhat arbitrary)
  for i = 2, 1, NaN do error("should not run the loop") end
  local s = 0; for i = 1, 5, NaN do s = s + 1 end; assert(s == 1)
end)()

;(function ()   // the hidden iterator cursor must not reduce the local-variable limit
  local decl = "local " .. string.rep("a,", 193) .. "a; "
  local loop = "for k in pairs{} do "
  assert(load(decl .. loop .. loop .. "k = nil end end"))()
  local st, msg = load(decl .. loop .. "for k,v in pairs{} do end end")
  assert(not st and string.find(msg, "too many local variables"))
end)()

// conversion
a = 0; for i="10","1","-2" do a=a+1 end; assert(a==5)

;(function ()  // checking types
  local c
  local function checkfloat (i)
    assert(math.type(i) == "float")
    c = c + 1
  end

  c = 0; for i = 1.0, 10 do checkfloat(i) end
  assert(c == 10)

  c = 0; for i = -1, -10, -1.0 do checkfloat(i) end
  assert(c == 10)

  local function checkint (i)
    assert(math.type(i) == "integer")
    c = c + 1
  end

  local m = math.maxinteger
  c = 0; for i = m, m - 10, -1 do checkint(i) end
  assert(c == 11)

  c = 0; for i = 1, 10.9 do checkint(i) end
  assert(c == 10)

  c = 0; for i = 10, 0.001, -1 do checkint(i) end
  assert(c == 10)

  c = 0; for i = 1, "10.8" do checkint(i) end
  assert(c == 10)

  c = 0; for i = 9, "3.4", -1 do checkint(i) end
  assert(c == 6)

  c = 0; for i = 0, " -3.4  ", -1 do checkint(i) end
  assert(c == 4)

  c = 0; for i = 100, "96.3", -2 do checkint(i) end
  assert(c == 2)

  c = 0; for i = 1, math.huge do if i > 10 then break end; checkint(i) end
  assert(c == 10)

  c = 0; for i = -1, -math.huge, -1 do
           if i < -10 then break end; checkint(i)
          end
  assert(c == 10)


  for i = math.mininteger, -10e100 do assert(false) end
  for i = math.maxinteger, 10e100, -1 do assert(false) end

end)()


;(function ()   // testing other strange cases for numeric 'for'

  local function checkfor (from, to, step, t)
    local c = 0
    for i = from, to, step do
      c = c + 1
      assert(i == t[c])
    end
    assert(c == #t)
  end

  local maxi = math.maxinteger
  local mini = math.mininteger

  checkfor(mini, maxi, maxi, [mini, -1, maxi - 1])

  checkfor(mini, math.huge, maxi, [mini, -1, maxi - 1])

  checkfor(maxi, mini, mini, [maxi, -1])

  checkfor(maxi, mini, -maxi, [maxi, 0, -maxi])

  checkfor(maxi, -math.huge, mini, [maxi, -1])

  checkfor(maxi, mini, 1, [])
  checkfor(mini, maxi, -1, [])

  checkfor(maxi - 6, maxi, 3, [maxi - 6, maxi - 3, maxi])
  checkfor(mini + 4, mini, -2, [mini + 4, mini + 2, mini])

  local step = maxi \ 10
  local c = mini
  for i = mini, maxi, step do
    assert(i == c)
    c = c + step
  end

  c = maxi
  for i = maxi, mini, -step do
    assert(i == c)
    c = c - step
  end

  checkfor(maxi, maxi, maxi, [maxi])
  checkfor(maxi, maxi, mini, [maxi])
  checkfor(mini, mini, maxi, [mini])
  checkfor(mini, mini, mini, [mini])
end)()


checkerror("'for' step is zero", pcall(function ()
  for i = 1, 10, 0 do end
end))

checkerror("'for' step is zero", pcall(function ()
  for i = 1, -10, 0 do end
end))

checkerror("'for' step is zero", pcall(function ()
  for i = 1.0, -10, 0.0 do end
end))

;(function ()   // numeric for steps from the value left by the body
  local saved = []
  local limit, step = 5, 1
  for i = 1, limit, step do
    assert(i == #saved * 2 + 1 and i <= 5)
    array.push(saved, function () return i end)
    i = i + 1
    limit, step = 0, 0   // already evaluated
  end
  assert(#saved == 3 and saved[1]() == 2 and saved[2]() == 4 and saved[3]() == 6)

  local seen = []
  for i = 3, 1, -1 do
    array.push(seen, i)
    if #seen == 2 then (function () i = 4 end)() end
  end
  assert(array.concat(seen, ',') == '3,2,3,2,1')

  local n = 0
  for i = 1, 3.5 do
    n = n + 1
    if n == 1 then i = 1.5 else assert(i == n + 0.5) end
  end
  assert(n == 3)

  n = 0
  for i = 1, 3 do
    n = n + 1
    if n == 1 then i = '2' else assert(i == 3 and math.type(i) == 'integer') end
  end
  assert(n == 2)

  for i = 1, 5 do assert(i == 1); i = math.maxinteger end
  for i = 5, 1, -1 do assert(i == 5); i = math.mininteger end
  for i = 1, 2 do i = nil; break end   // no step after break
  checkerror("bad 'for' control variable", pcall(function ()
    for i = 1, 2 do i = {} end
  end))
end)()

collectgarbage()


// testing generic 'for'

local function f (n, p)
  local t = []; for i=1,p do array.push(t, i*10) end
  return function (_, n)
           if n > 0 then
             n = n-1
             return n, array.unpack(t)
           end
         end, nil, n
end

local x = 0
for n,a,b,c,d in f(5,3) do
  x = x+1
  assert(a == 10 and b == 20 and c == 30 and d == nil)
end
assert(x == 5)

;(function ()   // each binding is writable; the iterator keeps its own cursor
  local saved = []
  for k, v in ipairs(['a', 'b', 'c']) do
    assert(k == #saved + 1)
    array.push(saved, function () return k, v end)
    k, v = nil, v .. '!'
  end
  assert(#saved == 3)
  local k, v
  for i, expected in ipairs(['a!', 'b!', 'c!']) do
    k, v = saved[i]()
    assert(k == nil and v == expected)
  end
end)()



// testing pairs
a = {}
;(function ()
  local x,y,z = pairs(a)
  assert(type(x) == 'function' and y == a and z == nil)
end)()

print"OK"
end

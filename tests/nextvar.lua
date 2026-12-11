// $Id: tests/nextvar.lua $
// See Copyright Notice in file lua.h

return function (host)
local load = host.compile

print('testing tables, next, and for')

local function checkerror (msg, s, err)
  assert(not s and string.find(err, msg))
end



//--------------------------------------------------------------
local function printTable (t)
  local a, h = T.querytab(t)
  print("array:")
  for i = 1, a do
    print("", T.querytab(t, i - 1))
  end
  print("hash:")
  for i = 1, h do
    print("", T.querytab(t, a + i - 1))
  end
end
//--------------------------------------------------------------
local function countentries (t)
  local e = 0
  for _ in pairs(t) do e = e + 1 end
  return e
end
//--------------------------------------------------------------


local function check (t, na, nh)
  if not T then return end
  local a, h = T.querytab(t)
  if a ~= na or h ~= nh then
    print(na, nh, a, h)
    assert(nil)
  end
end


local a = {}

;(function ()
  local t = setmetatable({false, [9000]=1, [false]=2, field=3},
                         {__index=error, __newindex=error})
  for _, k in ipairs{1.0, 9000.0, false, 'field'} do
    assert(table.has(t, k) and table.delete(t, k))
    assert(not table.has(t, k) and not table.delete(t, k))
  end
  assert(next(t) == nil and not table.has(t, nil) and not table.delete(t, 0/0))
end)()

// make sure table has lots of space in hash part
for i=1,100 do a[i.."+"] = true end
for i=1,100 do table.delete(a, i.."+") end
// fill hash part with numeric indices testing size operator
for i=1,100 do
  a[i] = true
  assert(#a == i)
end


;(function ()   // rehash moving elements from array to hash
  local a = {}
  for i = 1, 100 do a[i] = i end
  check(a, 128, 0)

  for i = 5, 95 do table.delete(a, i) end
  check(a, 128, 0)

  a[129] = 1     // force a re-hash
  check(a, 4, 8)   // keys larger than 4 go to the hash part

  for i = 1, 4 do assert(a[i] == i) end
  for i = 5, 95 do assert(a[i] == nil) end
  for i = 96, 100 do assert(a[i] == i) end
  assert(a[129] == 1)
end)()


;(function ()    // growing hash part keeping array part
  local a = table.create(1000)
  check(a, 1000, 0)
  a.x = 10
  check(a, 1000, 1)   // array part keeps its elements
end)()


;(function ()   // "growing" length of a prebuilt table
  local N = 100
  local a = table.create(N)
  for i = 1, N do
    a[#a + 1] = true
    assert(#a == i)
  end
  check(a, N, 0)
end)()


// testing ipairs
;(function ()
  local t = {10, nil, 30, nil, field=nil}
  local proxy = setmetatable({}, {__index=t})
  local count = 0
  for k,v in ipairs(proxy) do
    count = count + 1
    assert(k == count and v == t[k])
  end
  assert(count == 4 and #t == 4 and countentries(t) == 5)
  assert(table.remove(t) == nil and #t == 3 and not table.has(t, 4))
  local mt = {__index=nil, __newindex=nil}
  setmetatable(t, mt)
  assert(t.absent == nil)
  t.other = nil
  mt.__index = function () return 42 end
  mt.__newindex = error
  assert(t.absent == 42 and t.field == nil and table.has(t, 'other'))
  t.field = 'ok'; assert(table.delete(t, 'field') and t.field == 42)
  assert(not pcall(function () t.field = nil end))
  local packed = table.pack(1, nil, nil)
  assert(#packed == 3 and table.has(packed, 3))
end)()

;(function ()  // Rehashing and collection must retain keys with nil values.
  local t = {[{}]=nil}
  for i = 100, 1, -1 do rawset(t, i, nil) end
  collectgarbage()
  assert(countentries(t) == 101 and #t == 100)
  for k,v in pairs(t) do assert(v == nil and table.has(t, k)) end
  local weak = setmetatable({[{}]=nil, [1]=nil, x=nil}, {__mode='kv'})
  collectgarbage()
  assert(countentries(weak) == 2 and table.has(weak, 1) and table.has(weak, 'x'))
end)()

local x = 0
for k,v in ipairs{10,20,30;x=12} do
  x = x + 1
  assert(k == x and v == x * 10)
end

for _ in ipairs{x=12, y=24} do assert(nil) end

// test for 'false' x ipair
x = false
local i = 0
for k,v in ipairs{true,false,true,false} do
  i = i + 1
  x = not x
  assert(x == v)
end
assert(i == 4)

// iterator function is always the same
assert(type(ipairs{}) == 'function' and ipairs{} == ipairs{})


;(function ()   // overflow (must wrap-around)
  local f = ipairs{}
  local k, v = f({[math.mininteger] = 10}, math.maxinteger)
  assert(k == math.mininteger and v == 10)
  k, v = f({[math.mininteger] = 10}, k)
  assert(k == nil)
end)()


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
    table.delete(a, key)
  end
  assert(countentries(a) == 2^11 - 1)
end)()

local function checktablesizes ()
// testing table sizes


// minimum power of 2 (or zero) >= n
local function mp2 (n)
  local mp = 2^math.ceil(math.log(n, 2))
  assert((mp == 0 or mp/2 < n) and n <= mp)
  return mp
end


// testing C library sizes
;(function ()
  local libs = {debug, math, os, string, table, utf8}
  local n
  for _, t in ipairs(libs) do
    n = 0
    for _ in pairs(t) do n = n + 1 end   // count number of entries
    check(t, 0, mp2(n))
  end
end)()

// testing constructor sizes
local sizes = {0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17,
  30, 31, 32, 33, 34, 254, 255, 256, 257, 500, 1001}

local arr, prog, f, t
for _, sa in ipairs(sizes) do    // 'sa' is size of the array part
  arr = {"return {"}
  for i = 1, sa do arr[1 + i] = "1," end    // build array part
  for _, sh in ipairs(sizes) do    // 'sh' is size of the hash part
    for j = 1, sh do   // build hash part
      arr[1 + sa + j] = string.format('k%x=%d,', j, j)
    end
    arr[1 + sa + sh + 1] = "}"
    prog = table.concat(arr)
    f = assert(load(prog))
    collectgarbage("stop")
    f()    // call once to ensure stack space
    // make sure table is not resized after being created
    if sa == 0 or sh == 0 then
      T.alloccount(2);  // header + array or hash part
    else
      T.alloccount(3);  // header + array part + hash part
    end
    t = f()
    T.alloccount();
    collectgarbage("restart")
    assert(#t == sa)
    check(t, sa, mp2(sh))
  end
end


// tests with unknown number of elements
local a = {}
for i=1,sizes[#sizes] do a[i] = i end   // build auxiliary table
local t
for k in ipairs(sizes) do
  t = {table.unpack(a,1,k)}
  assert(#t == k)
  check(t, k, 0)
  t = {1,2,3,table.unpack(a,1,k)}
  check(t, k+3, 0)
  assert(#t == k + 3)
end


// testing tables dynamically built
local lim = 130
local a = {}; a[2] = 1; check(a, 2, 0)
a = {}; a[0] = 1; check(a, 0, 1);
a[2] = 1; check(a, 2, 1)
a = {}; a[0] = 1; a[1] = 1; check(a, 1, 1)
a = {}
for i = 1,lim do
  a[i] = 1
  assert(#a == i)
  check(a, mp2(i), 0)
end

a = {}
for i = 1,lim do
  a['a'..i] = 1
  assert(#a == 0)
  check(a, 0, mp2(i))
end


// insert and delete elements until a rehash occur. Caller must ensure
// that a rehash will change the shape of the table. Must repeat because
// the insertion may collide with the deleted element, and then there is
// no rehash.
local function forcerehash (t)
  local na, nh = T.querytab(t)
  local i = 10000
  local nna, nnh
  repeat
    i = i + 1
    t[i] = true
    table.delete(t, i)
    nna, nnh = T.querytab(t)
  until nna ~= na or nnh ~= nh
end


;(function ()
  local a = {}
  for i=1,16 do a[i] = i end
  check(a, 16, 0)
  for i=1,11 do table.delete(a, i) end
  check(a, 16, 0)
  a[30] = true    // force a rehash
  table.delete(a, 30)
  check(a, 0, 8)   // 5 elements in the hash part: [12]-[16]
  a[10] = 1
  forcerehash(a)
  check(a, 16, 1)
  for i=1,14 do a[i] = true; table.delete(a, i) end
  check(a, 16, 1)   // no rehash...
  a[31] = true; a[32] = true   // force a rehash
  check(a, 0, 4)   // [15], [16], [31], [32]
end)()

// reverse filling
;(function ()
  local N = 2^10
  local a = {}
  for i = N, 1, -1 do a[i] = i end   // fill in reverse
  check(a, mp2(N), 0)
end)()


;(function ()     // "almost sparse" arrays
  // create table with holes in 1/3 of its entries; all its
  // elements are always in the array part
  local a = {}
  for i = 1, 257 do
    if i % 3 ~= 1 then
      a[i] = true
      check(a, mp2(i), 0)
    end
  end
end)()


;(function ()
  // alternate insertions and deletions should give some extra
  // space for the hash part. Otherwise, a mix of insertions/deletions
  // could cause too many rehashes. (See the other test for "alternate
  // insertions and deletions" in this file.)
  local a = {}
  for i = 1, 256 do
    a[i .. ""] = true
  end
  check(a, 0, 256)    // hash part is full
  table.delete(a, "256")
  forcerehash(a)
  // table has only 255 elements, but it got some extra space;
  // otherwise, almost each delete-insert would rehash the table again.
  assert(countentries(a) == 255)
  check(a, 0, 512)
end)()


// size tests for constructors with multiple results
lim = 35
local function foo (n, a)
  local arg = {table.unpack(a)}
  check(arg, n, 0)
  arg[n+1] = true
  check(arg, mp2(n+1), 0)
  arg.x = true
  check(arg, mp2(n+1), 1)
end
local a = {}
for i=1,lim do a[i] = true; foo(i, a) end

end
if not T then
  (Message or print)
    ('\n >>> testC not active: skipping tests for table sizes <<<\n')
else
  checktablesizes()
end  //]


// test size operation on tables with nils
assert(#{} == 0)
assert(#{nil} == 1)
assert(#{nil, nil} == 2)
assert(#{nil, nil, nil} == 3)
assert(#{nil, nil, nil, nil} == 4)
assert(#{1, 2, 3, nil, nil} == 5)
print'+'


;(function ()
  local s1, s2 = math.randomseed()
  print(string.format(
    "testing length for some random tables (seeds 0X%x:%x)", s1, s2))
  local N = 130
  local a
  for i = 1, 1e3 do   // create that many random tables
    a = table.create(math.random(N))   // initiate with random size
    for j = 1, math.random(N) do   // add random number of random entries
      a[math.random(N)] = true
    end
    assert(#a == 0 or a[#a] and not a[#a + 1])
  end
end)()


;(function ()  print("testing attack on table length")
  local t = {}
  local lim = math.floor(math.log(math.maxinteger, 2)) - 1
  for i = lim, 0, -1 do
    t[2^i] = true
  end
  assert(t[1 << lim])
  // next loop should not take forever
  for i = 1, #t do end
end)()

local nofind = {}
local entries = {print = print, assert = assert}


// next uses always the same iteration function
assert(next{} == next{})

local function find (name)
  local n,v
  while 1 do
    n,v = next(entries, n)
    if not n then return nofind end
    assert(table.has(entries, n))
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
assert(table.delete(entries, "return"))
assert(nofind==find("return"))
entries["xxx"] = 1
assert(entries.xxx==find("xxx"))

// invalid key to 'next'
checkerror("invalid key", pcall(next, {10,20}, 3))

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

local n = {n=0}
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
      table.delete(a, n)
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

checknext{1,x=1,y=2,z=3}
checknext{1,2,x=1,y=2,z=3}
checknext{1,2,3,x=1,y=2,z=3}
checknext{1,2,3,4,x=1,y=2,z=3}
checknext{1,2,3,4,5,x=1,y=2,z=3}

assert(#{} == 0)
assert(#{[-1] = 2} == 0)
local a
for i=0,40 do
  a = {}
  for j=1,i do a[j]=j end
  assert(#a == i)
end

// 'maxn' is now deprecated, but it is easily defined in Lua
function table.maxn (t)
  local max = 0
  for k in pairs(t) do
    max = (type(k) == 'number') and math.max(max, k) or max
  end
  return max
end

assert(table.maxn{} == 0)
assert(table.maxn{["1000"] = true} == 0)
assert(table.maxn{["1000"] = true, [24.5] = 3} == 24.5)
assert(table.maxn{[1000] = true} == 1000)
assert(table.maxn{[10] = true, [100*math.pi] = print} == 100*math.pi)

table.delete(table, 'maxn')

// int overflow
a = {}
for i=0,50 do a[2^i] = true end
assert(a[#a])

print('+')


;(function ()    // testing 'next' with all kinds of keys
  local a = {
    [1] = 1,                        // integer
    [1.1] = 2,                      // float
    ['x'] = 3,                      // short string
    [string.rep('x', 1000)] = 4,    // long string
    [print] = 5,                    // C function
    [checkerror] = 6,               // Lua function
    [true] = 7,                     // boolean
    [T and T.newuserdata(0) or false] = 8,
    [{}] = 9,                      // table
  }
  local b = {}; for i = 1, 9 do b[i] = true end
  for k, v in pairs(a) do
    assert(b[v]); table.delete(b, v)
  end
  assert(next(b) == nil)        // 'b' now is empty
end)()


// erasing values
local t = {[{1}] = 1, [{2}] = 2, [string.rep("x ", 4)] = 3,
           [100.3] = 4, [4] = 5}

local n = 0
for k, v in pairs( t ) do
  n = n+1
  assert(t[k] == v)
  table.delete(t, k)
  collectgarbage()
  assert(t[k] == nil)
end
assert(n == 5)


;(function ()
  print("testing next x GC of deleted keys")
  // bug in 5.4.1
  local t = {}
  t[{1}] = 1    // add several unanchored, collectable keys
  t[{2}] = 2
  t[string.rep("a", 50)] = "a"    // long string
  t[string.rep("b", 50)] = "b"
  t[{3}] = 3
  t[string.rep("c", 10)] = "c"    // short string
  t[function () return 10 end] = 10
  local count = 7
  local expected
  for k, v in pairs(t) do
    assert(k == next(t))   // all previous keys were deleted
    table.delete(t, k)
    expected = (type(k) == "table" and k[1] or
                      type(k) == "function" and k() or string.sub(k, 1, 1))
    assert(expected == v)
    collectgarbage("collect")   // collect dead keys
    count = count - 1
  end
  assert(count == 0 and next(t) == nil)    // traversed the whole table
end)()


local function test (a)
  assert(not pcall(table.insert, a, 2, 20));
  table.insert(a, 10); table.insert(a, 2, 20);
  table.insert(a, 1, -1); table.insert(a, 40);
  table.insert(a, #a+1, 50)
  table.insert(a, 2, -2)
  assert(a[2] ~= nil)
  assert(a["2"] == nil)
  assert(not pcall(table.insert, a, 0, 20));
  assert(not pcall(table.insert, a, #a + 2, 20));
  assert(table.remove(a,1) == -1)
  assert(table.remove(a,1) == -2)
  assert(table.remove(a,1) == 10)
  assert(table.remove(a,1) == 20)
  assert(table.remove(a,1) == 40)
  assert(table.remove(a,1) == 50)
  assert(table.remove(a,1) == nil)
  assert(table.remove(a) == nil)
  assert(table.remove(a, #a) == nil)
end

a = {n=0, [-7] = "ban"}
test(a)
assert(a.n == 0 and a[-7] == "ban")

a = {[-7] = "ban"};
test(a)
assert(a.n == nil and #a == 0 and a[-7] == "ban")

a = {[-1] = "ban"}
test(a)
assert(#a == 0 and table.remove(a) == nil and a[-1] == "ban")

a = {[0] = "ban"}
assert(#a == 0 and table.remove(a) == "ban" and a[0] == nil)

table.insert(a, 1, 10); table.insert(a, 1, 20); table.insert(a, 1, -1)
assert(table.remove(a) == 10)
assert(table.remove(a) == 20)
assert(table.remove(a) == -1)
assert(table.remove(a) == nil)

a = {'c', 'd'}
table.insert(a, 3, 'a')
table.insert(a, 'b')
assert(table.remove(a, 1) == 'c')
assert(table.remove(a, 1) == 'd')
assert(table.remove(a, 1) == 'a')
assert(table.remove(a, 1) == 'b')
assert(table.remove(a, 1) == nil)
assert(#a == 0 and a.n == nil)

a = {10,20,30,40}
assert(table.remove(a, #a + 1) == nil)
assert(not pcall(table.remove, a, 0))
assert(a[#a] == 40)
assert(table.remove(a, #a) == 40)
assert(a[#a] == 30)
assert(table.remove(a, 2) == 20)
assert(a[#a] == 30 and #a == 2)

;(function ()   // testing table library with metamethods
  local function test (proxy, t)
    for i = 1, 10 do
      table.insert(proxy, 1, i)
    end
    assert(#proxy == 10 and #t == 10 and proxy[1] ~= nil)
    for i = 1, 10 do
      assert(t[i] == 11 - i)
    end
    table.sort(proxy)
    for i = 1, 10 do
      assert(t[i] == i and proxy[i] == i)
    end
    assert(table.concat(proxy, ",") == "1,2,3,4,5,6,7,8,9,10")
    for i = 1, 8 do
      assert(table.remove(proxy, 1) == i)
    end
    assert(#proxy == 2 and #t == 2)
    local a, b, c = table.unpack(proxy)
    assert(a == 9 and b == 10 and c == nil)
  end

  // all virtual
  local t = {}
  local proxy = setmetatable({}, {
    __len = function () return #t end,
    __index = t,
    __newindex = t,
  })
  test(proxy, t)

  // A __newindex function can explicitly erase the last backing entry.
  getmetatable(proxy).__newindex = function (_, k, v)
    assert(k == 2 and v == nil)
    assert(table.delete(t, k))
  end
  assert(table.remove(proxy) == 10 and #proxy == 1 and not table.has(t, 2))

  // only __newindex
  local count = 0
  t = setmetatable({}, {
    __newindex = function (t,k,v) count = count + 1; rawset(t,k,v) end})
  test(t, t)
  assert(count == 10)   // after first 10, all other sets are not new

  // no __newindex
  t = setmetatable({}, {
    __index = function (_,k) return k + 1 end,
    __len = function (_) return 5 end})
  assert(table.concat(t, ";") == "2;3;4;5;6")

end)()


;(function ()   // testing overflow in table.insert (must wrap-around)

  local t = setmetatable({},
            {__len = function () return math.maxinteger end})
  table.insert(t, 20)
  local k, v = next(t)
  assert(k == math.mininteger and v == 20)
end)()

local function checktablearguments ()
  local tab = {10, 20, 30}
  local mt = {}
  local u = T.newuserdata(0)
  checkerror("table expected", pcall(table.insert, u, 40))
  checkerror("table expected", pcall(table.remove, u))
  T.setmetatable(u, mt)
  checkerror("table expected", pcall(table.insert, u, 40))
  checkerror("table expected", pcall(table.remove, u))
  mt.__index = tab
  checkerror("table expected", pcall(table.insert, u, 40))
  checkerror("table expected", pcall(table.remove, u))
  mt.__newindex = tab
  checkerror("table expected", pcall(table.insert, u, 40))
  checkerror("table expected", pcall(table.remove, u))
  mt.__len = function () return #tab end
  table.insert(u, 40)
  assert(#u == 4 and #tab == 4 and u[4] == 40 and tab[4] == 40)
  assert(table.remove(u) == 40)
  table.insert(u, 1, 50)
  assert(#u == 4 and #tab == 4 and u[4] == 30 and tab[1] == 50)

  mt.__newindex = nil
  mt.__len = nil
  local tab2 = {}
  local u2 = T.newuserdata(0)
  T.setmetatable(u2, {__newindex = function (_, k, v) tab2[k] = v end})
  table.move(u, 1, 4, 1, u2)
  assert(#tab2 == 4 and tab2[1] == tab[1] and tab2[4] == tab[4])

end
if not T then
  (Message or print)
    ('\n >>> testC not active: skipping tests for table library on non-tables <<<\n')
else
  checktablearguments()
end // ]

print('+')

a = {}
for i=1,1000 do
  a[i] = i; table.delete(a, i - 1)
end
assert(next(a,nil) == 1000 and next(a,1000) == nil)

assert(next({}) == nil)
assert(next({}, nil) == nil)

for a,b in pairs{} do error"not here" end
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

  checkfor(mini, maxi, maxi, {mini, -1, maxi - 1})

  checkfor(mini, math.huge, maxi, {mini, -1, maxi - 1})

  checkfor(maxi, mini, mini, {maxi, -1})

  checkfor(maxi, mini, -maxi, {maxi, 0, -maxi})

  checkfor(maxi, -math.huge, mini, {maxi, -1})

  checkfor(maxi, mini, 1, {})
  checkfor(mini, maxi, -1, {})

  checkfor(maxi - 6, maxi, 3, {maxi - 6, maxi - 3, maxi})
  checkfor(mini + 4, mini, -2, {mini + 4, mini + 2, mini})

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

  checkfor(maxi, maxi, maxi, {maxi})
  checkfor(maxi, maxi, mini, {maxi})
  checkfor(mini, mini, maxi, {mini})
  checkfor(mini, mini, mini, {mini})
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
  local saved = {}
  local limit, step = 5, 1
  for i = 1, limit, step do
    assert(i == #saved * 2 + 1 and i <= 5)
    saved[#saved + 1] = function () return i end
    i = i + 1
    limit, step = 0, 0   // already evaluated
  end
  assert(#saved == 3 and saved[1]() == 2 and saved[2]() == 4 and saved[3]() == 6)

  local seen = {}
  for i = 3, 1, -1 do
    seen[#seen + 1] = i
    if #seen == 2 then (function () i = 4 end)() end
  end
  assert(table.concat(seen, ',') == '3,2,3,2,1')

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
  local t = {}; for i=1,p do t[i] = i*10 end
  return function (_, n)
           if n > 0 then
             n = n-1
             return n, table.unpack(t)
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
  local saved = {}
  for k, v in ipairs{'a', 'b', 'c'} do
    assert(k == #saved + 1)
    saved[k] = function () return k, v end
    k, v = nil, v .. '!'
  end
  assert(#saved == 3)
  local k, v
  for i, expected in ipairs{'a!', 'b!', 'c!'} do
    k, v = saved[i]()
    assert(k == nil and v == expected)
  end
end)()



// testing __pairs and __ipairs metamethod
a = {}
;(function ()
  local x,y,z = pairs(a)
  assert(type(x) == 'function' and y == a and z == nil)
end)()

local function foo (e,i)
  assert(e == a)
  if i <= 10 then return i+1, i+2 end
end

local function foo1 (e,i)
  i = i + 1
  assert(e == a)
  if i <= e.n then return i,a[i] end
end

local extra = setmetatable({}, {__close = function() error("unexpected close") end})
setmetatable(a, {__pairs = function (x)
  return foo, x, 0, extra
 end})
assert(select(4, pairs(a)) == extra)  // generic for ignores this result

local i = 0
for k,v in pairs(a) do
  i = i + 1
  assert(k == i and v == k+1)
end
assert(i == 11)

a.n = 5
a[3] = 30

// testing ipairs with metamethods
a = {n=10}
setmetatable(a, { __index = function (t,k)
                     if k <= t.n then return k * 10 end
                  end})
i = 0
for k,v in ipairs(a) do
  i = i + 1
  assert(k == i and v == i * 10)
end
assert(i == a.n)


print"OK"
end

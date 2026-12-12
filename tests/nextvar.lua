// $Id: tests/nextvar.lua $
// See Copyright Notice in file lua.h

return function (host)
local fields = host.fields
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


local a = table.create(0)

;(function ()
  local t = fields([1, false, 9000, 1, false, 2, 'field', 3])
  for _, k in ipairs([1.0, 9000.0, false, 'field']) do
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
  local a = table.create(0)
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
  local t = fields([1, 10, 2, nil, 3, 30, 4, nil, 'field', nil])
  local count = 0
  for k,v in ipairs(t) do
    count = count + 1
    assert(k == count and v == t[k])
  end
  assert(count == 4 and #t == 4 and countentries(t) == 5)
  assert(table.remove(t) == nil and #t == 3 and not table.has(t, 4))
  assert(table.has(t, 'field') and t.field == nil)
  local packed = table.pack(1, nil, nil)
  assert(#packed == 3 and table.has(packed, 3))
end)()

;(function ()  // Rehashing and collection must retain keys with nil values.
  local t = fields([table.create(0), nil, 'x', nil])
  for i = 100, 1, -1 do rawset(t, i, nil) end
  collectgarbage()
  assert(countentries(t) == 102 and #t == 100 and table.has(t, 'x'))
  for k,v in pairs(t) do assert(v == nil and table.has(t, k)) end
end)()

local x = 0
for k,v in ipairs(fields([1, 10, 2, 20, 3, 30, 'x', 12])) do
  x = x + 1
  assert(k == x and v == x * 10)
end

for _ in ipairs(fields(['x', 12, 'y', 24])) do assert(nil) end

// test for 'false' x ipair
x = false
local i = 0
for k,v in ipairs([true,false,true,false]) do
  i = i + 1
  x = not x
  assert(x == v)
end
assert(i == 4)

// iterator function is always the same
assert(type(ipairs(table.create(0))) == 'function' and ipairs(table.create(0)) == ipairs(table.create(0)))


;(function ()   // overflow (must wrap-around)
  local f = ipairs(table.create(0))
  local k, v = f(fields([math.mininteger, 10]), math.maxinteger)
  assert(k == math.mininteger and v == 10)
  k, v = f(fields([math.mininteger, 10]), k)
  assert(k == nil)
end)()


;(function ()
  // alternate insertions and deletions in an almost full hash.
  // In versions pre-5.5, that causes constant rehashings and
  // takes a long time to complete.
  local a = table.create(0)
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
  local libs = table.pack(debug, math, os, string, table, utf8)
  local n
  for _, t in ipairs(libs) do
    n = 0
    for _ in pairs(t) do n = n + 1 end   // count number of entries
    check(t, 0, mp2(n))
  end
end)()

// Check table preallocation independently of object and array constructors.
local sizes = [0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17,
  30, 31, 32, 33, 34, 254, 255, 256, 257, 500, 1001]
local t
for _, sa in ipairs(sizes) do
  for _, sh in ipairs(sizes) do
    t = table.create(sa, sh)
    check(t, sa, mp2(sh))
    for i = 1, sa do t[i] = i end
    for i = 1, sh do t['k' .. i] = i end
    assert(#t == sa)
    check(t, sa, mp2(sh))
  end
end

local a = table.create(0)
for i=1,sizes[#sizes] do a[i] = i end
for k in ipairs(sizes) do
  t = [table.unpack(a,1,k)]
  assert(#t == k)
  t = [1,2,3,table.unpack(a,1,k)]
  assert(#t == k + 3)
end

// testing tables dynamically built
local lim = 130
local a = table.create(0); a[2] = 1; check(a, 2, 0)
a = table.create(0); a[0] = 1; check(a, 0, 1);
a[2] = 1; check(a, 2, 1)
a = table.create(0); a[0] = 1; a[1] = 1; check(a, 1, 1)
a = table.create(0)
for i = 1,lim do
  a[i] = 1
  assert(#a == i)
  check(a, mp2(i), 0)
end

a = table.create(0)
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
  local a = table.create(0)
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
  local a = table.create(0)
  for i = N, 1, -1 do a[i] = i end   // fill in reverse
  check(a, mp2(N), 0)
end)()


;(function ()     // "almost sparse" arrays
  // create table with holes in 1/3 of its entries; all its
  // elements are always in the array part
  local a = table.create(0)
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
  local a = table.create(0)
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
  local arg = table.create(n)
  table.move(a, 1, n, 1, arg)
  check(arg, n, 0)
  arg[n+1] = true
  check(arg, mp2(n+1), 0)
  arg.x = true
  check(arg, mp2(n+1), 1)
end
local a = table.create(0)
for i=1,lim do a[i] = true; foo(i, a) end

end
if not T then
  (Message or print)
    ('\n >>> testC not active: skipping tests for table sizes <<<\n')
else
  checktablesizes()
end  //]


// test size operation on tables with nils
assert(#table.create(0) == 0)
assert(#table.pack(nil) == 1)
assert(#table.pack(nil, nil) == 2)
assert(#table.pack(nil, nil, nil) == 3)
assert(#table.pack(nil, nil, nil, nil) == 4)
assert(#table.pack(1, 2, 3, nil, nil) == 5)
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
  local t = table.create(0)
  local lim = math.floor(math.log(math.maxinteger, 2)) - 1
  for i = lim, 0, -1 do
    t[2^i] = true
  end
  assert(t[1 << lim])
  // next loop should not take forever
  for i = 1, #t do end
end)()

local nofind = table.create(0)
local entries = fields(['print', print, 'assert', assert])


// next uses always the same iteration function
assert(next(table.create(0)) == next(table.create(0)))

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
checkerror("invalid key", pcall(next, table.pack(10,20), 3))

// both 'pairs' and 'ipairs' need an argument
checkerror("bad argument", pcall(pairs))
checkerror("bad argument", pcall(ipairs))

print('+')

a = table.create(0)
for i=0,10000 do
  if math.fmod(i,10) ~= 0 then
    a['x'..i] = i
  end
end

local n = fields(['n', 0])
for i,v in pairs(a) do
  n.n = n.n+1
  assert(i and v and a[i] == v)
end
assert(n.n == 9000)
a = nil

;(function ()   // clear entries from a snapshot while traversing it
  local a = table.create(0)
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
  local b = table.create(0)
  ;(function () local k,v = next(a); while k do b[k] = v; k,v = next(a,k) end end)()
  for k,v in pairs(b) do assert(a[k] == v) end
  for k,v in pairs(a) do assert(b[k] == v) end
end

checknext(fields([1, 1, 'x', 1, 'y', 2, 'z', 3]))
checknext(fields([1, 1, 2, 2, 'x', 1, 'y', 2, 'z', 3]))
checknext(fields([1, 1, 2, 2, 3, 3, 'x', 1, 'y', 2, 'z', 3]))
checknext(fields([1, 1, 2, 2, 3, 3, 4, 4, 'x', 1, 'y', 2, 'z', 3]))
checknext(fields([1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 'x', 1, 'y', 2, 'z', 3]))

assert(#table.create(0) == 0)
assert(#fields([-1, 2]) == 0)
local a
for i=0,40 do
  a = table.create(0)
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

assert(table.maxn(table.create(0)) == 0)
assert(table.maxn{"1000": true} == 0)
assert(table.maxn(fields(["1000", true, 24.5, 3])) == 24.5)
assert(table.maxn(fields([1000, true])) == 1000)
assert(table.maxn(fields([10, true, 100*math.pi, print])) == 100*math.pi)

table.delete(table, 'maxn')

// int overflow
a = table.create(0)
for i=0,50 do a[2^i] = true end
assert(a[#a])

print('+')


;(function ()    // testing 'next' with all kinds of keys
  local a = fields([
    1, 1, 1.1, 2,                         // integer and float keys
    'x', 3, string.rep('x', 1000), 4,     // short and long strings
    print, 5, checkerror, 6,               // C and Lua functions
    true, 7, T and T.newuserdata(0) or false, 8,
    table.create(0), 9,
  ])
  local b = table.create(0); for i = 1, 9 do b[i] = true end
  for k, v in pairs(a) do
    assert(b[v]); table.delete(b, v)
  end
  assert(next(b) == nil)        // 'b' now is empty
end)()


// erasing values
local t = fields([table.pack(1), 1, table.pack(2), 2, string.rep("x ", 4), 3, 100.3, 4, 4, 5])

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
  local t = table.create(0)
  t[table.pack(1)] = 1    // add several unanchored, collectable keys
  t[table.pack(2)] = 2
  t[string.rep("a", 50)] = "a"    // long string
  t[string.rep("b", 50)] = "b"
  t[table.pack(3)] = 3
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

a = fields(['n', 0, -7, "ban"])
test(a)
assert(a.n == 0 and a[-7] == "ban")

a = fields([-7, "ban"]);
test(a)
assert(a.n == nil and #a == 0 and a[-7] == "ban")

a = fields([-1, "ban"])
test(a)
assert(#a == 0 and table.remove(a) == nil and a[-1] == "ban")

a = fields([0, "ban"])
assert(#a == 0 and table.remove(a) == "ban" and a[0] == nil)

table.insert(a, 1, 10); table.insert(a, 1, 20); table.insert(a, 1, -1)
assert(table.remove(a) == 10)
assert(table.remove(a) == 20)
assert(table.remove(a) == -1)
assert(table.remove(a) == nil)

a = table.create(2); a[1], a[2] = 'c', 'd'
table.insert(a, 3, 'a')
table.insert(a, 'b')
assert(table.remove(a, 1) == 'c')
assert(table.remove(a, 1) == 'd')
assert(table.remove(a, 1) == 'a')
assert(table.remove(a, 1) == 'b')
assert(table.remove(a, 1) == nil)
assert(#a == 0 and a.n == nil)

a = table.pack(10,20,30,40)
assert(table.remove(a, #a + 1) == nil)
assert(not pcall(table.remove, a, 0))
assert(a[#a] == 40)
assert(table.remove(a, #a) == 40)
assert(a[#a] == 30)
assert(table.remove(a, 2) == 20)
assert(a[#a] == 30 and #a == 2)

local function checktablearguments ()
  local u = T.newuserdata(0)
  checkerror("table expected", pcall(table.insert, u, 40))
  checkerror("table expected", pcall(table.remove, u))
end
if not T then
  (Message or print)
    ('\n >>> testC not active: skipping tests for table library on non-tables <<<\n')
else
  checktablearguments()
end // ]

print('+')

a = table.create(0)
for i=1,1000 do
  a[i] = i; table.delete(a, i - 1)
end
assert(next(a,nil) == 1000 and next(a,1000) == nil)

assert(next(table.create(0)) == nil)
assert(next(table.create(0), nil) == nil)

for a,b in pairs(table.create(0)) do error"not here" end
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

  checkfor(mini, maxi, maxi, table.pack(mini, -1, maxi - 1))

  checkfor(mini, math.huge, maxi, table.pack(mini, -1, maxi - 1))

  checkfor(maxi, mini, mini, table.pack(maxi, -1))

  checkfor(maxi, mini, -maxi, table.pack(maxi, 0, -maxi))

  checkfor(maxi, -math.huge, mini, table.pack(maxi, -1))

  checkfor(maxi, mini, 1, table.create(0))
  checkfor(mini, maxi, -1, table.create(0))

  checkfor(maxi - 6, maxi, 3, table.pack(maxi - 6, maxi - 3, maxi))
  checkfor(mini + 4, mini, -2, table.pack(mini + 4, mini + 2, mini))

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

  checkfor(maxi, maxi, maxi, table.pack(maxi))
  checkfor(maxi, maxi, mini, table.pack(maxi))
  checkfor(mini, mini, maxi, table.pack(mini))
  checkfor(mini, mini, mini, table.pack(mini))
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
  local saved = table.create(0)
  local limit, step = 5, 1
  for i = 1, limit, step do
    assert(i == #saved * 2 + 1 and i <= 5)
    saved[#saved + 1] = function () return i end
    i = i + 1
    limit, step = 0, 0   // already evaluated
  end
  assert(#saved == 3 and saved[1]() == 2 and saved[2]() == 4 and saved[3]() == 6)

  local seen = table.create(0)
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
    for i = 1, 2 do i = table.create(0) end
  end))
end)()

collectgarbage()


// testing generic 'for'

local function f (n, p)
  local t = table.create(0); for i=1,p do t[i] = i*10 end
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
  local saved = table.create(0)
  for k, v in ipairs(['a', 'b', 'c']) do
    assert(k == #saved + 1)
    saved[k] = function () return k, v end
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
a = table.create(0)
;(function ()
  local x,y,z = pairs(a)
  assert(type(x) == 'function' and y == a and z == nil)
end)()

print"OK"
end

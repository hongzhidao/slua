// Array library: capacity, dense ranges, overlapping moves, and sorting.
return function (host)
local clock = host.clock
local unpack = array.unpack
local maxI, minI = math.maxinteger, math.mininteger

local function checkerror (msg, ok, err)
  assert(not ok and string.find(err, msg), err)
end

local function equal (a, b)
  assert(#a == #b)
  for i = 1, #a do assert(a[i] == b[i]) end
end

local a = array.create(10000)
assert(#a == 0 and not pcall(function () return a[1] end))
for i = 1, 100 do array.push(a, i) end
equal([unpack(a,98)], [98,99,100])
assert(select('#', unpack(a)) == 100)
assert(select('#', unpack(a, maxI, minI)) == 0)
equal([unpack([false,nil,nil])], [false,nil,nil])
checkerror('out of bounds', pcall(unpack, a, 0, 1))
checkerror('out of bounds', pcall(unpack, a, 100, maxI))
checkerror('out of range', pcall(array.create, -1))
checkerror('out of range', pcall(object.create, -1))
assert(not pcall(array.create, 1.5))
assert(not pcall(object.create, '1'))

a = []
array.insert(a, 'b'); array.insert(a, 1, 'a'); array.insert(a, 3, nil)
array.insert(a, 2, a)
equal(a, ['a',a,'b',nil])
assert(array.remove(a,2) == a and array.remove(a) == nil)
equal(a, ['a','b'])
checkerror('out of bounds', pcall(array.insert, a, 0, false))
checkerror('out of bounds', pcall(array.insert, a, maxI, false))
checkerror('out of bounds', pcall(array.remove, a, 3))
checkerror('out of bounds', pcall(array.remove, []))
assert(not pcall(array.insert, a, 1, true, false))
assert(not pcall(array.remove, a, '1') and not pcall(array.insert, a, 1.5, false))
assert(not pcall(array.insert, {}, 1) and not pcall(array.remove, {}))

a = [1,2,3,4,nil]
assert(array.move(a, 1, 3, 2) == a); equal(a, [1,1,2,3,nil])
array.move(a, 2, 5, 1, a); equal(a, [1,2,3,nil,nil])
local dst = [false,false,false]
assert(array.move(a,3,5,1,dst) == dst); equal(dst, [3,nil,nil])
assert(array.move([],maxI,minI,minI,dst) == dst)
for _, indices in ipairs([[0,1,1], [1,maxI,1], [1,3,2], [2,3,maxI], [1,1,minI]]) do
  assert(not pcall(array.move,a,indices[1],indices[2],indices[3],dst))
  equal(dst, [3,nil,nil])  // range errors cannot partially copy
end
assert(not pcall(array.move,a,1,1,1,{}))

// A cross-array copy into an old destination must retain young objects.
local oldmode = collectgarbage('generational')
collectgarbage()
array.move([{x: 42}, ['young']], 1, 2, 1, dst)
collectgarbage('step'); collectgarbage('step')
assert(dst[1].x == 42 and dst[2][1] == 'young')
collectgarbage(oldmode)
local full = [1,2]
local ok, err
if T then
  T.alloccount(0)
  ok, err = pcall(array.insert, full, 1, 'new')
  T.alloccount()
  assert(not ok and err == 'not enough memory')
  equal(full, [1,2])
  array.insert(full, 1, 'new'); equal(full, ['new',1,2])
end

print"testing sort"


// test checks for invalid order functions
local function check (t)
  local function f(a, b) assert(a and b); return true end
  checkerror("invalid order function", pcall(array.sort, t, f))
end

check([1,2,3,4])
check([1,2,3,4,5])
check([1,2,3,4,5,6])


function check (a, f)
  f = f or function (x,y) return x<y end;
  for n = #a, 2, -1 do
    assert(not f(a[n], a[n-1]))
  end
end

a = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep",
     "Oct", "Nov", "Dec"]

array.sort(a)
check(a)

local function perm (s, n)
  n = n or #s
  local t
  if n == 1 then
    t = [unpack(s)]
    array.sort(t)
    check(t)
  else
    for i = 1, n do
      s[i], s[n] = s[n], s[i]
      perm(s, n - 1)
      s[i], s[n] = s[n], s[i]
    end
  end
end

perm([])
perm([1])
perm([1,2])
perm([1,2,3])
perm([1,2,3,4])
perm([2,2,3,4])
perm([1,2,3,4,5])
perm([1,2,3,3,5])
perm([1,2,3,4,5,6])
perm([2,2,3,3,5,6])

local function timesort (a, n, func, msg, pre)
  local x = clock()
  array.sort(a, func)
  x = (clock() - x) * 1000
  pre = pre or ""
  print(string.format("%ssorting %d %s elements in %.2f msec.", pre, n, msg, x))
  check(a, func)
end

local limit = 50000
if _soft then limit = 5000 end

a = []
for i=1,limit do
  array.push(a, math.random())
end

timesort(a, limit, nil, "random")

timesort(a, limit, nil, "sorted", "re-")

a = []
for i=1,limit do
  array.push(a, math.random())
end

local x = clock(); local i = 0
array.sort(a, function(x,y) i=i+1; return y<x end)
x = (clock() - x) * 1000
print(string.format("Invert-sorting other %d elements in %.2f msec., with %i comparisons",
      limit, x, i))
check(a, function(x,y) return y<x end)


array.sort([])  // empty array

for i=1,limit do a[i] = false end
timesort(a, limit,  function(x,y) return nil end, "equal")

for i,v in ipairs(a) do assert(v == false) end

local AA = ["\xE1lo", "\0first :-)", "alo", "then this one", "45", "and a new"]
array.sort(AA)
check(AA)

array.sort(AA, function (x, y)
          array.push(AA, x); assert(array.pop(AA) == x)  // the backing store can move
          collectgarbage()
          return x<y
        end)

AA = nil

local function byvalue (x, y) return x.val < y.val end
a = []
for i = 1, 10 do array.push(a, {val: math.random(100)}) end
array.sort(a, byvalue)
check(a, byvalue)

print"OK"
end

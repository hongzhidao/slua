// $Id: tests/sort.lua $
// See Copyright Notice in file lua.h

return function (host)
local fields = host.fields
local clock, load = host.clock, host.compile

print "testing (parts of) table library"

local maxI = math.maxinteger
local minI = math.mininteger


local function checkerror (msg, s, err)
  assert(not s and string.find(err, msg))
end


;(function () print "testing 'table.create'"
  local N = 10000
  collectgarbage()
  local m = collectgarbage("count") * 1024
  local t = table.create(N)
  local memdiff = collectgarbage("count") * 1024 - m
  assert(memdiff > N * 4)
  for i = 1, 20 do
    assert(#t == i - 1)
    t[i] = 0
  end
  for i = 1, 20 do  t[#t + 1] = i * 10  end
  assert(#t == 40 and t[39] == 190)
  assert(not T or T.querytab(t) == N)
  t = nil
  collectgarbage()
  m = collectgarbage("count") * 1024
  t = table.create(0, 1024)
  memdiff = collectgarbage("count") * 1024 - m
  assert(memdiff > 1024 * 12)
  assert(not T or select(2, T.querytab(t)) == 1024)

  local maxint1 = 1 << (string.packsize("i") * 8 - 1)
  checkerror("out of range", pcall(table.create, maxint1))
  checkerror("out of range", pcall(table.create, 0, maxint1))
  checkerror("table overflow", pcall(table.create, 0, maxint1 - 1))
end)()


print "testing unpack"

local unpack = table.unpack


checkerror("wrong number of arguments", pcall(table.insert, table.create(0), 2, 3, 4))

local x,y,z,a,n
a = table.create(0); local lim = _soft and 200 or 2000
for i=1, lim do a[i]=i end
assert(select(lim, unpack(a)) == lim and select('#', unpack(a)) == lim)
x = unpack(a)
assert(x == 1)
x = table.pack(unpack(a))
assert(#x == lim and x[1] == 1 and x[lim] == lim)
x = table.pack(unpack(a, lim-2))
assert(#x == 3 and x[1] == lim-2 and x[3] == lim)
x = table.pack(unpack(a, 10, 6))
assert(#x == 0)   // no positional results
x = table.pack(unpack(a, 11, 10))
assert(#x == 0)   // no positional results
x,y = unpack(a, 10, 10)
assert(x == 10 and y == nil)
x,y,z = unpack(a, 10, 11)
assert(x == 10 and y == 11 and z == nil)
a,x = unpack(table.pack(1))
assert(a==1 and x==nil)
a,x = unpack(table.pack(1,2), 1, 1)
assert(a==1 and x==nil)


;(function ()
  local maxi = (1 << 31) - 1          // maximum value for an int (usually)
  local mini = -(1 << 31)             // minimum value for an int (usually)
  checkerror("too many results", pcall(unpack, table.create(0), 0, maxi))
  checkerror("too many results", pcall(unpack, table.create(0), 1, maxi))
  checkerror("too many results", pcall(unpack, table.create(0), 0, maxI))
  checkerror("too many results", pcall(unpack, table.create(0), 1, maxI))
  checkerror("too many results", pcall(unpack, table.create(0), mini, maxi))
  checkerror("too many results", pcall(unpack, table.create(0), -maxi, maxi))
  checkerror("too many results", pcall(unpack, table.create(0), minI, maxI))
  unpack(table.create(0), maxi, 0)
  unpack(table.create(0), maxi, 1)
  unpack(table.create(0), maxI, minI)
  pcall(unpack, table.create(0), 1, maxi + 1)
  local a, b = unpack(fields([maxi, 20]), maxi, maxi)
  assert(a == 20 and b == nil)
  a, b = unpack(fields([maxi, 20]), maxi - 1, maxi)
  assert(a == nil and b == 20)
  local t = fields([maxI - 1, 12, maxI, 23])
  a, b = unpack(t, maxI - 1, maxI); assert(a == 12 and b == 23)
  a, b = unpack(t, maxI, maxI); assert(a == 23 and b == nil)
  a, b = unpack(t, maxI, maxI - 1); assert(a == nil and b == nil)
  t = fields([minI, 12.3, minI + 1, 23.5])
  a, b = unpack(t, minI, minI + 1); assert(a == 12.3 and b == 23.5)
  a, b = unpack(t, minI, minI); assert(a == 12.3 and b == nil)
  a, b = unpack(t, minI + 1, minI); assert(a == nil and b == nil)
end)()

print "testing pack"

a = table.pack()
assert(a[1] == nil and a.n == 0)

a = table.pack(table)
assert(a[1] == table and a.n == 1)

a = table.pack(nil, nil, nil, nil)
assert(a[1] == nil and a.n == 4)


// testing move
;(function ()

  checkerror("table expected", pcall(table.move, 1, 2, 3, 4))

  local function eqT (a, b)
    table.delete(a, "n"); table.delete(b, "n")  // discard pack counts before comparing entries
    for k, v in pairs(a) do assert(b[k] == v) end 
    for k, v in pairs(b) do assert(a[k] == v) end 
  end

  local a = table.move(table.pack(10,20,30), 1, 3, 2)  // move forward
  eqT(a, table.pack(10,10,20,30))

  // move forward with overlap of 1
  a = table.move(table.pack(10, 20, 30), 1, 3, 3)
  eqT(a, table.pack(10, 20, 10, 20, 30))

  // moving to the same table (not being explicit about it)
  a = table.pack(10, 20, 30, 40)
  table.move(a, 1, 4, 2, a)
  eqT(a, table.pack(10, 10, 20, 30, 40))

  a = table.move(table.pack(10,20,30), 2, 3, 1)   // move backward
  eqT(a, table.pack(20,30,30))

  a = table.create(0)   // move to new table
  assert(table.move(table.pack(10,20,30), 1, 3, 1, a) == a)
  eqT(a, table.pack(10,20,30))

  a = table.create(0)
  assert(table.move(table.pack(10,20,30), 1, 0, 3, a) == a)  // empty move (no move)
  eqT(a, table.create(0))

  a = table.move(table.pack(10,20,30), 1, 10, 1)   // move to the same place
  eqT(a, table.pack(10,20,30))

  // moving on the fringes
  a = table.move(fields([maxI - 2, 1, maxI - 1, 2, maxI, 3]),
                 maxI - 2, maxI, -10, table.create(0))
  eqT(a, fields([-10, 1, -9, 2, -8, 3]))

  a = table.move(fields([minI, 1, minI + 1, 2, minI + 2, 3]),
                 minI, minI + 2, -10, table.create(0))
  eqT(a, fields([-10, 1, -9, 2, -8, 3]))

  a = table.move(table.pack(45), 1, 1, maxI)
  eqT(a, fields([1, 45, maxI, 45]))

  a = table.move(fields([maxI, 100]), maxI, maxI, minI)
  eqT(a, fields([minI, 100, maxI, 100]))

  a = table.move(fields([minI, 100]), minI, minI, maxI)
  eqT(a, fields([minI, 100, maxI, 100]))
end)()

checkerror("too many", pcall(table.move, table.create(0), 0, maxI, 1))
checkerror("too many", pcall(table.move, table.create(0), -1, maxI - 1, 1))
checkerror("too many", pcall(table.move, table.create(0), minI, -1, 1))
checkerror("too many", pcall(table.move, table.create(0), minI, maxI, 1))
checkerror("wrap around", pcall(table.move, table.create(0), 1, maxI, 2))
checkerror("wrap around", pcall(table.move, table.create(0), 1, 2, maxI))
checkerror("wrap around", pcall(table.move, table.create(0), minI, -2, 2))


print"testing sort"


// test checks for invalid order functions
local function check (t)
  local function f(a, b) assert(a and b); return true end
  checkerror("invalid order function", pcall(table.sort, t, f))
end

check(table.pack(1,2,3,4))
check(table.pack(1,2,3,4,5))
check(table.pack(1,2,3,4,5,6))


function check (a, f)
  f = f or function (x,y) return x<y end;
  for n = #a, 2, -1 do
    assert(not f(a[n], a[n-1]))
  end
end

a = table.pack("Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep",
     "Oct", "Nov", "Dec")

table.sort(a)
check(a)

local function perm (s, n)
  n = n or #s
  local t
  if n == 1 then
    t = table.pack(unpack(s))
    table.sort(t)
    check(t)
  else
    for i = 1, n do
      s[i], s[n] = s[n], s[i]
      perm(s, n - 1)
      s[i], s[n] = s[n], s[i]
    end
  end
end

perm(table.create(0))
perm(table.pack(1))
perm(table.pack(1,2))
perm(table.pack(1,2,3))
perm(table.pack(1,2,3,4))
perm(table.pack(2,2,3,4))
perm(table.pack(1,2,3,4,5))
perm(table.pack(1,2,3,3,5))
perm(table.pack(1,2,3,4,5,6))
perm(table.pack(2,2,3,3,5,6))

local function timesort (a, n, func, msg, pre)
  local x = clock()
  table.sort(a, func)
  x = (clock() - x) * 1000
  pre = pre or ""
  print(string.format("%ssorting %d %s elements in %.2f msec.", pre, n, msg, x))
  check(a, func)
end

local limit = 50000
if _soft then limit = 5000 end

a = table.create(0)
for i=1,limit do
  a[i] = math.random()
end

timesort(a, limit, nil, "random")

timesort(a, limit, nil, "sorted", "re-")

a = table.create(0)
for i=1,limit do
  a[i] = math.random()
end

local x = clock(); local i = 0
table.sort(a, function(x,y) i=i+1; return y<x end)
x = (clock() - x) * 1000
print(string.format("Invert-sorting other %d elements in %.2f msec., with %i comparisons",
      limit, x, i))
check(a, function(x,y) return y<x end)


table.sort(table.create(0))  // empty array

for i=1,limit do a[i] = false end
timesort(a, limit,  function(x,y) return nil end, "equal")

for i,v in pairs(a) do assert(v == false) end

local AA = table.pack("\xE1lo", "\0first :-)", "alo", "then this one", "45", "and a new")
table.sort(AA)
check(AA)

table.sort(AA, function (x, y)
          load(string.format("return function(t) t[%q] = '' end", x), "")()(AA)
          collectgarbage()
          return x<y
        end)

AA = nil

local function byvalue (x, y) return x.val < y.val end
a = table.create(0)
for i = 1, 10 do a[i] = {val: math.random(100)} end
table.sort(a, byvalue)
check(a, byvalue)

print"OK"
end

// Dense arrays, their constructors, and their interaction with the collector.
return function (host)
local a = [10, nil, 30, nil,]
local alias = a
local map = host.newtable(0, 1)
map[a] = true
local seen = 0
local function read (key) return a[key] end
local function write (key) a[key] = true end
local function badindex (key)
  assert(not pcall(read, key) and not pcall(write, key))
end
local function values () return 7, nil, 9 end
local function none () end
local build, result, oldmode, ok, err

assert(type(a) == "array" and type({}) == "object")
assert(map[alias] and a == alias and a ~= [10, nil, 30, nil])
assert(#a == 4 and rawlen(a) == 4 and #[] == 0)
for i, v in ipairs(a) do
  seen = seen + 1
  assert(i == seen and v == a[i])
end
assert(seen == 4)
a[3.0] = nil
assert(#a == 4 and a[3] == nil and a[1.0] == 10)
badindex(0); badindex(-1); badindex(5); badindex(1.5); badindex("1")
badindex(math.maxinteger); badindex(0/0); badindex(nil)
assert(not pcall(function () return a.field end))
assert(not pcall(function () a.field = 1 end))
array.push(a, alias)
assert(#alias == 5 and array.pop(a) == a and #a == 4)
assert(array.pop(a) == nil and #a == 3)
assert(not pcall(array.pop, []) and not pcall(array.push, a))
assert(not pcall(object.delete, a, "name"))

assert(#[(values())] == 1 and #[none()] == 0)
assert(#[1, none()] == 1 and #[values(), values()] == 4)
assert([values(), values()][4] == 9)
assert([[1], [2, 3]][2][2] == 3)
map = { nested: [a], empty: [], same: [a][1] == a, sum: [7][1] + 2 * 5 }
assert(map.nested[1] == a and #map.empty == 0 and map.same and map.sum == 17)
assert(not host.compile("return {[1,2] = 3}"))
assert(not host.compile("return [a=1]"))
assert(host.compile("return {key: assert(" .. string.rep("0,", 252) .. "0)}"))

// Open results after several fixed-size batches, including trailing nils.
build = assert(host.compile("return function (f) return [" ..
                   string.rep("1,", 1300) .. "f()] end"))()
result = build(values)
assert(#result == 1303 and result[1300] == 1 and result[1302] == nil)
assert(result[1303] == 9 and #build(none) == 1300)

oldmode = collectgarbage('generational')
collectgarbage('collect')
a[1] = [a]                    // old array points to a young array
array.push(a, {value: a})     // and to a young object
collectgarbage('step'); collectgarbage('step')
assert(a[1][1] == a and array.pop(a).value == a)
collectgarbage(oldmode)
if T then T.checkmemory() end

// A failed growth must leave the original array usable, including on retry.
if T then
  a = [true]
  T.alloccount(0)
  ok, err = pcall(array.push, a, false)
  T.alloccount()
  assert(not ok and err == 'not enough memory' and #a == 1 and a[1])
  array.push(a, false)
  assert(#a == 2 and a[2] == false)
end
end

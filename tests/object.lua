return function (host)
local name = 'variable'
local order = 0
local function step () order = order + 1; return order, 'ignored' end
local o = {name: step(), 'name': step(), "with space": nil,
           "\0": [1, {}], "1": 3, nested: {ok: true},}
local count = 0
local function write (key) o[key] = 1 end
local function read (key) return o[key] end
local function badkey (k) assert(not pcall(read, k) and not pcall(write, k)) end
local long = string.rep('long!', 30)
local mode, key, value, ok, err

assert(type(host) == 'object' and object.has(host, 'compile'))
assert(type(o) == 'object' and o.name == 2 and order == 2 and o[name] == nil)
assert(o['1'] == 3 and o.nested.ok and #o['\0'] == 2)
assert(not pcall(function () return #o end))
assert(o == o and {} ~= {})
for k, v in pairs(o) do
  if k == 'with space' then assert(v == nil) end
  count = count + 1
end
assert(count == 5 and next({}) == nil)
local reserved = object.create(32)
assert(type(reserved) == 'object' and next(reserved) == nil)
assert(object.has(o, 'with space') and object.delete(o, 'with space'))
assert(not object.has(o, 'with space') and not object.delete(o, 'with space'))
assert(not pcall(object.has, [], 'x') and not pcall(object.delete, {}, 1))
badkey(1); badkey(nil); badkey(false); badkey([]); badkey({})
for _, s in ipairs(['{a=1}', '{["x"]=1}', '{42}', '{a:1;b:2}', '{true:1}']) do
  assert(not host.compile('return '..s))
end
assert({"true": 7}['true'] == 7)
function o.add (self, n) return self.name + n end
assert(o.add(o, 3) == 5)
rawset(o, long, o); assert(rawget(o, string.rep('long!', 30)) == o)

mode = collectgarbage('generational')
collectgarbage()
for i = 1, 500 do o['key'..i] = {i: i} end
collectgarbage('step'); collectgarbage('step')
for i = 1, 500 do assert(o['key'..i].i == i) end
if T then
  rawset(o, T.externstr('name'), 99)
  assert(o.name == 99 and rawget(o, T.externstr(long)) == o)
end
while true do
  key, value = next(o, key)
  if not key then break end
  assert(object.has(o, key) and object.delete(o, key))
  collectgarbage('step')
end
assert(next(o) == nil)
if T then
  o = {a: 1, b: 2, c: 3}  // the next insertion requires growth
  T.alloccount(0)
  ok, err = pcall(rawset, o, 'd', 4)
  T.alloccount()
  assert(not ok and err == 'not enough memory' and o.d == nil)
  o.d = 4
  assert(o.a + o.b + o.c + o.d == 10)
  T.checkmemory()
end
collectgarbage(mode)
end

// $Id: tests/files.lua $
// See Copyright Notice in file lua.h

return function (host)
local loadfile = host.compilefile

local maxint = math.maxinteger

local function testerr (msg, stat, err)
  return (not stat and string.find(err, msg, 1, true))
end


local function checkerr (msg, stat, err)
  assert(testerr(msg, stat, err))
end


local file = host.tmpdir .. "/fixture"
// Host-written fixtures exercise the script loader and its arguments.
local function checkfile (text, expected)
  assert(host.writefile(file, text))
  assert(assert(loadfile(file))() == expected)
end
checkfile("", nil)
checkfile("# first line", nil)
checkfile("\xEF\xBB\xBF# first line\nreturn 234", 234)
checkfile("return 10", 10)
assert(host.writefile(file, "return function(t) return t.a end"))
assert(assert(loadfile(file, "t"))()({a=42}) == 42)


local function checkcommands ()
  print("testing luaL_execresult")
  local tests = {
    // command,   what,  code
    {"ls > /dev/null", "ok"},
    {"not-to-be-found-command", "exit"},
    {"exit 3", "exit", 3},
    {"exit 129", "exit", 129},
    {"kill -s HUP $$", "signal", 1},
    {"kill -s KILL $$", "signal", 9},
    {"sh -c 'kill -s HUP $$'", "exit"},
  }
  print("\n(some error messages are expected now)")
  local x, y, z
  for _, v in ipairs(tests) do
    x, y, z = host.run(v[1])
    if v[2] == "ok" then
      assert(x and y == 'exit' and z == 0)
    else
      assert(not x and y == v[2])   // correct status and 'what'
      // correct code if known (but always different from 0)
      assert((v[3] == nil and z > 0) or v[3] == z)
    end
  end
  print("(done)")
end


if not _port then checkcommands() end

print("testing date/time")

assert(os.date("") == "")
assert(os.date("!") == "")
assert(os.date("\0\0") == "\0\0")
assert(os.date("!\0\0") == "\0\0")
local x = string.rep("a", 10000)
assert(os.date(x) == x)
local t = os.time()
local D = os.date("*t", t)
assert(os.date(string.rep("%d", 1000), t) ==
       string.rep(os.date("%d", t), 1000))
assert(os.date(string.rep("%", 200)) == string.rep("%", 100))

local function checkDateTable (t)
  local d = os.date("*t", t)
  assert(os.time(d) == t)
  local formats = {year='%Y', month='%m', day='%d', hour='%H',
                   min='%M', sec='%S', yday='%j'}
  for field, format in pairs(formats) do
    assert(d[field] == tonumber(os.date(format, t)))
  end
  assert(d.wday == tonumber(os.date('%w', t)) + 1)
end


;(function ()   // testing mktime returning -1
  local t = os.date("*t", -1)
  assert(os.time(t) == -1)
end)()


checkDateTable(os.time())
if not _port then
  // assume that time_t can represent these values
  checkDateTable(0)
  checkDateTable(1)
  checkDateTable(1000)
  checkDateTable(0x7fffffff)
  checkDateTable(0x80000000)
end

checkerr("invalid conversion specifier", pcall(os.date, "%"))
checkerr("invalid conversion specifier", pcall(os.date, "%9"))
checkerr("invalid conversion specifier", pcall(os.date, "%"))
checkerr("invalid conversion specifier", pcall(os.date, "%O"))
checkerr("invalid conversion specifier", pcall(os.date, "%E"))
checkerr("invalid conversion specifier", pcall(os.date, "%Ea"))

checkerr("not an integer", pcall(os.time, {year=1000, month=1, day=1, hour='x'}))
checkerr("not an integer", pcall(os.time, {year=1000, month=1, day=1, hour=1.5}))

checkerr("missing", pcall(os.time, {hour = 12}))   // missing date


if string.packsize("i") == 4 then   // 4-byte ints
  checkerr("field 'year' is out-of-bound", pcall(os.time,
              {year = -(1 << 31) + 1899, month = 1, day = 1}))

  checkerr("field 'year' is out-of-bound", pcall(os.time,
              {year = -(1 << 31), month = 1, day = 1}))

  if math.maxinteger > 2^31 then   // larger lua_integer?
    checkerr("field 'year' is out-of-bound", pcall(os.time,
                {year = (1 << 31) + 1900, month = 1, day = 1}))
  end
end


local function checkdates ()
  // test Posix-specific modifiers
  assert(type(os.date("%Ex")) == 'string')
  assert(type(os.date("%Oy")) == 'string')

  // test large dates (assume at least 4-byte ints and time_t)
  local t0 = os.time{year = 1970, month = 1, day = 0}
  local t1 = os.time{year = 1970, month = 1, day = 0, sec = (1 << 31) - 1}
  assert(t1 - t0 == (1 << 31) - 1)
  t0 = os.time{year = 1970, month = 1, day = 1}
  t1 = os.time{year = 1970, month = 1, day = 1, sec = -(1 << 31)}
  assert(t1 - t0 == -(1 << 31))

  // test out-of-range dates (at least for Unix)
  if maxint >= 2^62 then  // cannot do these tests in Small Lua
    // no arith overflows
    checkerr("out-of-bound", pcall(os.time, {year = -maxint, month = 1, day = 1}))
    if string.packsize("i") == 4 then   // 4-byte ints
      if testerr("out-of-bound", pcall(os.date, "%Y", 2^40)) then
        // time_t has 4 bytes and therefore cannot represent year 4000
        print("  4-byte time_t")
        checkerr("cannot be represented", pcall(os.time, {year=4000, month=1, day=1}))
      else
        // time_t has 8 bytes; an int year cannot represent a huge time
        print("  8-byte time_t")
        checkerr("cannot be represented", pcall(os.date, "%Y", 2^60))

        // this is the maximum year
        assert(tonumber(os.time
          {year=(1 << 31) + 1899, month=12, day=31, hour=23, min=59, sec=59}))

        // this is too much
        checkerr("represented", pcall(os.time,
          {year=(1 << 31) + 1899, month=12, day=31, hour=23, min=59, sec=60}))
      end

      // internal 'int' fields cannot hold these values
      checkerr("field 'day' is out-of-bound", pcall(os.time,
                  {year = 0, month = 1, day = 2^32}))

      checkerr("field 'month' is out-of-bound", pcall(os.time,
                  {year = 0, month = -((1 << 31) + 1), day = 1}))

      checkerr("field 'year' is out-of-bound", pcall(os.time,
                  {year = (1 << 31) + 1900, month = 1, day = 1}))

    else    // 8-byte ints
      // assume time_t has 8 bytes too
      print("  8-byte time_t")
      assert(tonumber(os.date("%Y", 2^60)))

      // but still cannot represent a huge year
      checkerr("cannot be represented", pcall(os.time, {year=2^60, month=1, day=1}))
    end
  end
end
if not _port then checkdates() end

;(function ()
  local D = os.date("*t")
  local t = os.time(D)
  if D.isdst == nil then
    print("no daylight saving information")
  else
    assert(type(D.isdst) == 'boolean')
  end
  D.isdst = nil
  local t1 = os.time(D)
  assert(t == t1)   // if isdst is absent uses correct default
end)()

local D = os.date("*t")
t = os.time(D)
D.year = D.year-1;
local t1 = os.time(D)
// allow for leap years
assert(math.abs(os.difftime(t,t1)/(24*3600) - 365) < 2)

// should not take more than 1 second to execute these two lines
t = os.time()
t1 = os.time(os.date("*t"))
local diff = os.difftime(t1,t)
assert(0 <= diff and diff <= 1)
diff = os.difftime(t,t1)
assert(-1 <= diff and diff <= 0)

local t1 = os.time{year=2000, month=10, day=1, hour=23, min=12}
local t2 = os.time{year=2000, month=10, day=1, hour=23, min=10, sec=19}
assert(os.difftime(t1,t2) == 60*2-19)

// since 5.3.3, 'os.time' normalizes table fields
t1 = {year = 2005, month = 1, day = 1, hour = 1, min = 0, sec = -3602}
os.time(t1)
assert(t1.day == 31 and t1.month == 12 and t1.year == 2004 and
       t1.hour == 23 and t1.min == 59 and t1.sec == 58 and
       t1.yday == 366)

local t = os.date('%d %m %Y %H %M %S')
local d, m, a, h, min, s = string.match(t,
                             "(%d+) (%d+) (%d+) (%d+) (%d+) (%d+)")
d = tonumber(d)
m = tonumber(m)
a = tonumber(a)
h = tonumber(h)
min = tonumber(min)
s = tonumber(s)
print(string.format('test done on %2.2d/%2.2d/%d, at %2.2d:%2.2d:%2.2d', d, m, a, h, min, s))
print(_VERSION)
end

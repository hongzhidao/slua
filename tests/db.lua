// $Id: tests/db.lua $
// See Copyright Notice in file lua.h

return function (host)
local load = host.compile


print("testing stack tracebacks")
for _, n in ipairs([0, 1, 127, 128, 255, 256, 1000, 10000]) do
  assert(string.find(assert(load(string.rep("\n", n) .. "return (debug.traceback())", "=line test"))(), "line test:" .. (n + 1) .. ":", 1, true))
end

// testing traceback

assert(debug.traceback(print) == print)
assert(debug.traceback(print, 4) == print)
assert(string.find(debug.traceback("hi", 4), "^hi\n"))
assert(string.find(debug.traceback("hi"), "^hi\n"))
assert(not string.find(debug.traceback("hi"), "'debug.traceback'"))
assert(string.find(debug.traceback("hi", 0), "'traceback'"))
assert(collectgarbage("isrunning"))
collectgarbage("stop")
assert(string.find(debug.traceback(), "^stack traceback:\n"))
assert(not collectgarbage("isrunning"))
collectgarbage("restart")

;(function ()  // C-function names in traceback
  local call = pcall
  pcall = false
  traceback_test = {call: call}
  local st, msg = (function () return call end)()(debug.traceback)
  traceback_test = false
  pcall = call
  assert(st and string.find(msg, "function 'traceback_test.call'", 1, true))
end)()


;(function ()
  print("testing traceback sizes")

  local function countlines (s)
    return select(2, string.gsub(s, "\n", ""))
  end

  local function deep (lvl, n)
    if lvl == 0 then
      return (debug.traceback("message", n))
    else
      return (deep(lvl-1, n))
    end
  end

  local outerframes = 0
  while debug.traceback(nil, outerframes + 1) ~= "stack traceback:" do outerframes = outerframes + 1 end

  local function checkdeep (total, start)
    local s = deep(total, start)
    s = string.gsub(s, "\n\t%(%.%.%.tail calls%.%.%.%)", "")  // count frames only
    local rest = string.match(s, "^message\nstack traceback:\n(.*)$")
    local cl = countlines(rest)
    // at most 10 lines in first part, 11 in second, plus '...'
    assert(cl <= 10 + 11 + 1)
    local brk = string.find(rest, "%.%.%.\t%(skip")
    local rest1, rest2
    if brk then   // does message have '...'?
      rest1 = string.sub(rest, 1, brk)
      rest2 = string.sub(rest, brk, #rest)
      assert(countlines(rest1) == 10 and countlines(rest2) == 11)
    else
      assert(cl == total - start + 2 + outerframes)
    end
  end

  for d = 1, 51, 10 do
    for l = 1, d do
      checkdeep(d, l)
    end
  end

end)()


print"OK"
end

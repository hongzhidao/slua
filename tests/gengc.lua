// $Id: tests/gengc.lua $
// See Copyright Notice in file lua.h

return function (host)
print('testing generational garbage collection')

assert(collectgarbage("isrunning"))

collectgarbage()

local oldmode = collectgarbage("generational")


// ensure that table barrier evolves correctly
;(function ()
  local U = [nil]
  // full collection makes 'U' old
  collectgarbage()
  assert(not T or T.gcage(U) == "old")

  // U refers to a new table, so it becomes 'touched1'
  U[1] = {x: [234]}
  assert(not T or (T.gcage(U) == "touched1" and T.gcage(U[1]) == "new"))

  // both U and the table survive one more collection
  collectgarbage("step")
  assert(not T or (T.gcage(U) == "touched2" and T.gcage(U[1]) == "survival"))

  // both U and the table survive yet another collection
  // now everything is old
  collectgarbage("step")
  assert(not T or (T.gcage(U) == "old" and T.gcage(U[1]) == "old1"))

  // data was not corrupted
  assert(U[1].x[1] == 234)
end)()


;(function ()   // another bug in 5.4.0
  local old = [10]
  collectgarbage()   // make 'old' old
  local f
  ;(function ()
    local x
    f = function () return x[1] end
    collectgarbage("step")   // make the open upvalue a survival
    old[1] = ["hello"]
    x = [123]   // the upvalue points to a young value when closed
  end)()
  collectgarbage("step")   // hit the barrier
  assert(f() == 123 and old[1][1] == "hello")
  collectgarbage("step")   // run the collector once more
  // make sure old[1] was not collected
  assert(f() == 123 and old[1][1] == "hello")
end)()


// Young values inserted into an old table survive minor collections.
;(function ()
  local t = {}
  collectgarbage()
  assert(not T or T.gcage(t) == 'old')
  t.value = [10]
  collectgarbage('step')
  assert(not T or T.gcage(t) == 'touched2')
  collectgarbage('step')
  assert(not T or T.gcage(t) == 'old')
  assert(t.value[1] == 10)
  t.value = [20]
  collectgarbage('step')
  assert(t.value[1] == 20)
end)()


if not T then
  (Message or print)('\n >>> testC not active: \z
                             skipping some generational tests <<<\n')
  print 'OK'
  return
end


// ensure that userdata barrier evolves correctly
;(function ()
  local U = T.newuserdata(0, 1)
  // full collection makes 'U' old
  collectgarbage()
  assert(T.gcage(U) == "old")

  // U refers to a new table, so it becomes 'touched1'
  T.setuservalue(U, {x: [234]})
  assert(T.gcage(U) == "touched1" and
         T.gcage(T.getuservalue(U)) == "new")

  // both U and the table survive one more collection
  collectgarbage("step")
  assert(T.gcage(U) == "touched2" and
         T.gcage(T.getuservalue(U)) == "survival")

  // both U and the table survive yet another collection
  // now everything is old
  collectgarbage("step")
  assert(T.gcage(U) == "old" and
         T.gcage(T.getuservalue(U)) == "old1")

  // data was not corrupted
  assert(T.getuservalue(U).x[1] == 234)
end)()

// just to make sure
assert(collectgarbage'isrunning')


;(function ()
  // bug in 5.0: when computing whether it should return from gen-major
  // to gen-minor, the difference between the total memory and the
  // previous total memory can be negative, which results in that
  // negative value being left-shifted (UB)

  local lim = 1e6

  // make major collections non-incremental
  local oldsm = collectgarbage("param", "stepmul", 0)

  // make "majorminor" large enough to force a left-shift
  // when applying the parameter (internal details)
  local oldmm = collectgarbage("param", "majorminor", 2000)
  local oldmajor = collectgarbage("param", "minormajor", 1)

  collectgarbage(); collectgarbage()
  assert(not T or T.gcquery() == "genminor")

  local M = collectgarbage"count" * 1024

  // Keep one large allocation alive through the minor collections.
  local t = array.create(lim)
  assert(collectgarbage"count" * 1024 > M + lim * string.packsize"j")

  // force collector to "generational major" mode, doing several
  // minor collections that recover no memory
  collectgarbage"step"; collectgarbage"step"; collectgarbage"step"
  assert(not T or T.gcquery() == "genmajor")

  // Drop it before the major step computes the change in live memory.
  t = nil
  collectgarbage"step"
  assert(collectgarbage"count" * 1024 < M * 5/4)

  // restore previous parameters
  collectgarbage("param", "stepmul", oldsm)
  collectgarbage("param", "majorminor", oldmm)
  collectgarbage("param", "minormajor", oldmajor)
end)()


;(function ()  print"testing stop-the-world collection"
  local step = collectgarbage("param", "stepsize", 0);
  collectgarbage("incremental")
  assert(collectgarbage("param", "stepsize") == 0)

  // each step does a complete cycle
  assert(collectgarbage("step"))
  assert(collectgarbage("step"))

  // back to default value
  collectgarbage("param", "stepsize", step);
  assert(collectgarbage("param", "stepsize") == step)
end)()


local param, exact, aprox
if T then   // test GC parameter codification
  for _, percentage in ipairs([5, 10, 12, 20, 50, 100, 200, 500]) do
    param = T.codeparam(percentage)   // codify percentage
    for _, value in ipairs([1, 2, 10, 100, 257, 1023, 6500, 100000]) do
      exact = value*percentage \ 100
      aprox = T.applyparam(param, value)   // apply percentage
      // difference is at most 10% (+1 compensates difference due to
      // rounding to integers)
      assert(math.abs(aprox - exact) <= exact/10 + 1)
    end
  end
end

collectgarbage(oldmode)

print('OK')


end

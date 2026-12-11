-- track collections


local M = {}

-- import list
local collectgarbage = collectgarbage

-- The raw C operation needs no allocation when the memory tests force OOM.
local setmetatable = T and T.setmetatable or setmetatable

global none

local active = false


-- each time a table is collected, remark it for finalization on next
-- cycle
local mt = {}
function mt.__gc (o)
  if active then
    setmetatable(o, mt)   -- remark object for finalization
  end
end


function M.start ()
  if not active then
    active = true
    setmetatable({}, mt)    -- create initial object
  end
end


function M.stop ()
  if active then
    active = false
    collectgarbage()   -- call finalizer for the last time
  end
end

return M

"""Exercise Lua instruction boundaries across calls, jumps and suspension."""

import pathlib
import subprocess
import tempfile
import unittest


LUA = pathlib.Path(__file__).resolve().parents[1] / 'source/third_party/lua-5.3.3/src'


class LuaDispatchTest(unittest.TestCase):
    def test_control_flow_hooks_and_resume(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = pathlib.Path(tmp) / 'lua'
            sources = sorted(str(p) for p in LUA.glob('*.c') if p.name != 'luac.c')
            subprocess.run(['cc', '-std=gnu99', '-O3', '-I' + str(LUA),
                            *sources, '-lm', '-o', str(exe)], check=True)
            subprocess.run([str(exe), '-'], input=r"""
local function sum(n, acc)
  if n == 0 then return acc end
  return sum(n - 1, acc + n)
end
local function exercise()
  local out = {}
  for i = 1, 10 do
    if i % 2 == 0 then out[#out+1] = i end
  end
  local n = 0
  for k, v in ipairs(out) do n = n + k + v end
  for i = 2.5, 0, -1 do n = n + i end
  assert(n == 49.5 and sum(10, 0) == 55)
end
exercise()
local iter = ipairs({})
local values = {false, 12, 33}
local steps = 0
for k, v in iter, values, 0 do
  steps = steps + 1
  assert(k == steps and (k == 1 and v == false or k == 2 and v == 42))
  values[2], values[3] = 42, nil
end
assert(steps == 2)
local reads = 0
local proxyArray = setmetatable({1}, {__index = function(_, i)
  reads = reads + 1
  if i == 2 then return 'generated' end
end})
for k,v in iter, proxyArray, 0 do
  assert((k == 1 and v == 1) or (k == 2 and v == 'generated'))
end
assert(reads == 2)
local calls = 0
debug.sethook(function()
  if debug.getinfo(2, 'f').func == iter then calls = calls + 1 end
end, 'c')
for k,v in ipairs(values) do assert(values[k] == v) end
debug.sethook()
assert(calls == 3)
assert(not pcall(function() for k,v in iter, {}, 'bad' do end end))
local data = {11,22, alpha=33, beta=44}
local seen = {}
for k,v in pairs(data) do
  assert(not seen[k] and data[k] == v)
  seen[k], data[k] = v, nil
end
assert(not next(data) and seen[1]==11 and seen[2]==22 and seen.alpha==33 and seen.beta==44)
local ok, msg = pcall(function()
  for k,v in next, {}, 'missing' do error('invalid key accepted') end
end)
assert(not ok and msg:match("invalid key to 'next'"))
local hits = 0
local proxy = setmetatable({}, {__pairs=function()
  return function(t,k) hits=hits+1;return next(t,k) end, {answer=42}
end})
for k,v in pairs(proxy) do assert(k=='answer' and v==42) end
assert(hits==2)
local visits = 0
debug.sethook(function()
  if debug.getinfo(2, 'f').func == next then visits=visits+1 end
end, 'c')
for k,v in next, seen do assert(seen[k]==v) end
debug.sethook()
assert(visits==5)
-- SETLIST uses a second instruction once the block index exceeds 511.
local build = assert(load('return {' .. ('1,'):rep(25600) .. '42}'))
local big = build()
assert(#big == 25601 and big[25601] == 42)
local lines, counts = 0, 0
debug.sethook(function(event, line)
  if event == 'line' then
    assert(debug.getinfo(2, 'l').currentline == line)
    lines = lines + 1
  elseif event == 'count' then counts = counts + 1 end
end, 'l', 3)
exercise()
debug.sethook()
assert(lines > 10 and counts > 10)
local f = assert(load('local t = {}\nfor i = 1, 3 do\n t.bad()\nend', '@cursor'))
local ok, err = pcall(f)
assert(not ok and err:match('cursor:3:'), err)
local co = coroutine.create(function()
  local t = setmetatable({}, {__index = function(_, k)
    return coroutine.yield(k)
  end})
  local x = t.first
  if x == 9 then return t.second + x end
end)
local function resume(v)
  local good, got = coroutine.resume(co, v)
  assert(good, got)
  return got
end
assert(resume() == 'first' and resume(9) == 'second' and resume(4) == 13)
assert(coroutine.status(co) == 'dead')
""", text=True, check=True)


if __name__ == '__main__':
    unittest.main()

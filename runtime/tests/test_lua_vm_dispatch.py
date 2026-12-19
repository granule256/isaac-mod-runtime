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

local function scan(t, key, lo, hi)
  for bit = lo, hi do
    if (t[key] & (1 << bit)) == (1 << bit) then return bit end
  end
end
local function path(t, ...)
  local v = t
  for _, key in ipairs({...}) do
    v = v[key]
    if v == nil then return nil end
  end
  return v
end
local function blocks()
  for _, word in ipairs({0, 1, 6, 128, 0x100000000, math.mininteger, -1}) do
    for lo = 0, 63 do
      local expected
      for bit = lo, 63 do
        if (word >> bit) & 1 ~= 0 then expected = bit; break end
      end
      assert(scan({word}, 1, lo, 63) == expected)
    end
  end
  assert(scan({8}, 1, 1, 2) == nil and scan({8}, 1, 3, 3) == 3)
  assert(scan({8}, 1, 4, 3) == nil and scan({0}, 1, -1, 1) == -1)
  assert(scan({0}, 1, 64, 65) == 64 and scan({'4'}, 1, 0, 5) == 2)
  local reads = 0
  local changing = setmetatable({}, {__index=function()
    reads = reads + 1; return 4
  end})
  assert(scan(changing, 1, 0, 6) == 2 and reads == 3)
  local hits, t, key = {}, {2}, 1
  for i = 0, 7 do
    if (t[key] & (1 << i)) == (1 << i) then
      hits[#hits+1] = i; t[key] = 16
    end
  end
  assert(#hits == 2 and hits[1] == 1 and hits[2] == 4)
  local d = {a={b={false,17}}}
  assert(path(d, 'a','b',1) == false and path(d, 'a','b',2) == 17)
  assert(path(d, 'a',nil,1) == d.a and path(d) == d and path(d,'missing',1) == nil)
  assert(not pcall(path,d,'a','b',1,2))
  local old = ipairs
  ipairs = function() return old({'a','b',2}) end
  assert(path(d,'ignored') == 17)
  ipairs = old
  local calls = 0
  setmetatable(d.a,{__index=function(_, k) calls=calls+1;return k end})
  assert(path(d,'a','other') == 'other' and calls == 1)
end
blocks()
debug.sethook(function() end, 'l', 1)
blocks()
debug.sethook()
""", text=True, check=True)


if __name__ == '__main__':
    unittest.main()

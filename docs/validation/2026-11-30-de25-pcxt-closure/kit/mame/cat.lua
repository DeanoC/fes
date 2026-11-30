-- Alley Cat MAME reference: CAT at 70 s, N at 112 s, K at 116 s (1.5 s holds), then 600 s of seeded random arrow holds (as the kit cases).
manager.machine.natkeyboard.in_use = true
local seed = tonumber(os.getenv("FES_SEED") or "1")
local function rnd() seed = (seed * 1103515245 + 12345) % 2147483648; return seed / 2147483648 end
local kb = manager.machine.ioport.ports
local function field(prefix)
  for tag, port in pairs(kb) do for name, f in pairs(port.fields) do if name:sub(1, #prefix) == prefix then return f end end end
end
local function charfield(c)
  for tag, port in pairs(kb) do for name, f in pairs(port.fields) do
    local ok, codes = pcall(function() return f:keyboard_codes(0) end)
    if ok and codes then for _, code in ipairs(codes) do if code == string.byte(c) then return f end end end
  end end
end
local keys = { field("Keypad 4"), field("Keypad 6"), field("Keypad 6"), field("Keypad 8"), field("Keypad 8"), field("Keypad 2") }
local posts = { {70, "CAT\r"} }
local taps = { {112, field("n  N")}, {116, field("k  K")} }
local ti = 1
local pi, held, until_t, nextsnap = 1, nil, 0, 72
fes_sub = emu.add_machine_frame_notifier(function()
  local t = manager.machine.time:as_double()
  if pi <= #posts and t >= posts[pi][1] then manager.machine.natkeyboard:post(posts[pi][2]); pi = pi + 1 end
  if ti <= #taps and t >= taps[ti][1] then taps[ti][2]:set_value(1); if t >= taps[ti][1] + 1.5 then taps[ti][2]:clear_value(); ti = ti + 1 end end
  if t >= nextsnap then manager.machine.video:snapshot(); nextsnap = nextsnap + (t < 124 and 4 or 60) end
  if t >= 120 and t < 720 and t >= until_t then
    if held then held:clear_value(); held = nil; until_t = t + 0.05 + rnd() * 0.25
    else held = keys[1 + math.floor(rnd() * #keys)]; held:set_value(1); until_t = t + 0.1 + rnd() * 0.7 end
  end
end)
print("FES taps", taps[1][2] and taps[1][2].name, taps[2][2] and taps[2][2].name)

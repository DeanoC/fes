-- Paratrooper MAME reference: TROOPER at 70 s, Space at 78 s, then 600 s of seeded random turret swings and fire,
-- Space every 20 s (as the kit cases); one snapshot per frame from CLIP_START for 60 s.
manager.machine.natkeyboard.in_use = true
local seed = tonumber(os.getenv("FES_SEED") or "1")
local clip = tonumber(os.getenv("CLIP_START") or "0")
local function rnd() seed = (seed * 1103515245 + 12345) % 2147483648; return seed / 2147483648 end
local kb = manager.machine.ioport.ports
local function field(name) for tag, port in pairs(kb) do for n, f in pairs(port.fields) do if n:sub(1, #name) == name then return f end end end end
local L, R, U, SP = field("Keypad 4"), field("Keypad 6"), field("Keypad 8"), field("Space")
local posted, held, until_t, fires, nextspace = false, nil, 0, 0, 98
fes_sub = emu.add_machine_frame_notifier(function()
  local t = manager.machine.time:as_double()
  if not posted and t >= 70 then manager.machine.natkeyboard:post("TROOPER\r"); posted = true end
  if clip > 0 and t >= clip and t < clip + 60 then manager.machine.video:snapshot() end
  if t >= 78 and t < 78.3 then SP:set_value(1) elseif t >= 78.3 and t < 78.4 then SP:clear_value() end
  if t >= 80 and t < 680 and t >= until_t then
    if held then held:clear_value(); held = nil; until_t = t + 0.12
    elseif fires > 0 then held = U; U:set_value(1); fires = fires - 1; until_t = t + 0.12
    elseif t >= nextspace then held = SP; SP:set_value(1); nextspace = nextspace + 20; until_t = t + 0.2
    else held = (rnd() < 0.5) and L or R; held:set_value(1); until_t = t + 0.15 + rnd() * 0.75; fires = 1 + math.floor(rnd() * 4) end
  end
end)

-- FESMEM rate reference: FESMEM at 70 s; snapshots at 100 s and 400 s.
manager.machine.natkeyboard.in_use = true
local posted, snaps, si = false, {100, 400}, 1
fes_sub = emu.add_machine_frame_notifier(function()
  local t = manager.machine.time:as_double()
  if not posted and t >= 70 then manager.machine.natkeyboard:post("FESMEM\r"); posted = true end
  if si <= #snaps and t >= snaps[si] then manager.machine.video:snapshot(); si = si + 1 end
end)

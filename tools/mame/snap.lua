-- MAME autoboot script: optional key press, then snapshot and exit.
-- Env: SNAP_FRAME (default 1200), KEY (ioport field name, e.g. ENTER), KEY_FRAME (default 1200)
local snap_at = tonumber(os.getenv("SNAP_FRAME") or "1200")
local key_name = os.getenv("KEY")
local key_at = tonumber(os.getenv("KEY_FRAME") or "1200")
local key
if key_name then
  for _, port in pairs(manager.machine.ioport.ports) do
    for name, field in pairs(port.fields) do
      if name:upper() == key_name:upper() then key = field end
    end
  end
  if not key then print("key not found: " .. key_name) end
  if key and snap_at <= key_at + 10 then snap_at = key_at + 200 end
end
local f = 0
emu.register_frame_done(function()
  f = f + 1
  if key and f == key_at then key:set_value(1) end
  if key and f == key_at + 10 then key:set_value(0) end
  if f == snap_at then manager.machine.video:snapshot() end
  if f == snap_at + 10 then manager.machine:exit() end
end)

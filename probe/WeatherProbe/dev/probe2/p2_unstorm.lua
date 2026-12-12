-- storm off, one step at a time with a log line before each (launch 4 froze the game in here, 2026-12-11 12:06:08)
local L, name = WP.log, WP.name
for k, c in pairs(P2 and P2.storm_fx or {}) do
  if WP.valid(c) then
    L("unstorm: deactivate " .. k) pcall(function() c:Deactivate() end)
    L("unstorm: destroy " .. k) pcall(function() c:K2_DestroyComponent(c) end)
  end
end
if P2 then P2.storm_fx = {} end
if P2 and P2.storm_snd then
  local c = P2.storm_snd P2.storm_snd = nil
  L("unstorm: stop sound " .. name(c)) pcall(function() c:Stop() end)
  L("unstorm: destroy sound") pcall(function() c:K2_DestroyComponent(c) end)
end
L("unstorm: clear sky")
WP.COMMANDS.clear()
WP.log("p2_unstorm done")

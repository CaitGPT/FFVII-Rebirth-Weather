-- which assets are resident now (run right after loading, then again after 2+ minutes: root set vs GC)
dofile(WP.MOD_DIR .. "p2_assets.lua")
local L = WP.log
local ok, bad = 0, {}
for k, a in pairs(P2.A) do
  local st = WeatherNativeLoad and WeatherNativeLoad(a[1], a[2]) or "?"
  if P2.get(k) then ok = ok + 1 else table.insert(bad, k .. "=" .. tostring(st)) end
end
L(string.format("p2_check resident %d; missing: %s; %s", ok, table.concat(bad, " "), tostring(WeatherNativeStatus and WeatherNativeStatus())))

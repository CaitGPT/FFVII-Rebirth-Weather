-- ask the native helper for every probe 2 asset; it loads them at its safe point and roots them
dofile(WP.MOD_DIR .. "p2_assets.lua")
local L = WP.log
if not WeatherNativeLoad then L("p2_load: WeatherNativeLoad missing (native helper not loaded?)") return end
for k, a in pairs(P2.A) do L(string.format("p2_load %-12s %s", k, tostring(WeatherNativeLoad(a[1], a[2])))) end
L("p2_load " .. tostring(WeatherNativeStatus()))

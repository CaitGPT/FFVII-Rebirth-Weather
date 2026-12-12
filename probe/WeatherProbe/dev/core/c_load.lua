-- queue every core asset (served one per frame at the safe point), wet packs registered
dofile(WP.MOD_DIR .. "c_assets.lua")
for k, p in pairs(C.A) do WP.log("c_load " .. k .. " " .. tostring(WeatherNativeLoad(p, C.classes[k] or "Object"))) end
for prefix, p in pairs(C.packs) do WeatherNativeLoad(p, "EndMaterialPack") WeatherNativeWetPack(prefix, p) end
WP.log("c_load " .. WeatherNativeStatus())

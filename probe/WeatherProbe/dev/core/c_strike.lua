-- one strike sequence on the Ghost Square curve, thunder 1.5 s after the flash begins
dofile(WP.MOD_DIR .. "c_assets.lua")
WeatherNativeStrike(C.A.curve_b, C.A.thunder, 1.5, 1.0)
WP.log("c_strike queued")

-- Cloud's wet outfit pack + post-process wetness on the sky's volumes
dofile(WP.MOD_DIR .. "p2_assets.lua")
local L, safe = WP.log, WP.safe
local p = WP.pawn()
local pack = P2.get("wet_cloud")
L("p2_wet pawn " .. WP.name(p) .. " pack " .. WP.name(pack))
if p and pack then
  local ok, e = pcall(function() p:SetMaterialPack(pack) end)
  L("p2_wet SetMaterialPack ok=" .. tostring(ok) .. " " .. tostring(e or ""))
end
if not WP.S.sky then WP.scan() end
P2.wet_saved = P2.wet_saved or {}
for i, a in ipairs(WP.S.sky.pps) do
  local s = a.Settings
  if not P2.wet_saved[i] then
    P2.wet_saved[i] = {safe(function() return s.bOverride_WetnessIntensity end), safe(function() return s.WetnessIntensity end),
      safe(function() return s.bOverride_WetnessRippleIntensity end), safe(function() return s.WetnessRippleIntensity end),
      safe(function() return s.bOverride_WetnessTrickleIntensity end), safe(function() return s.WetnessTrickleIntensity end)}
  end
  local ok, e = pcall(function()
    s.bOverride_WetnessIntensity = true; s.WetnessIntensity = 1.0
    s.bOverride_WetnessRippleIntensity = true; s.WetnessRippleIntensity = 1.0
    s.bOverride_WetnessTrickleIntensity = true; s.WetnessTrickleIntensity = 1.0
  end)
  L(string.format("p2_wet pp %d ok=%s %s was %s/%s now %s/%s ripple %s trickle %s", i, tostring(ok), tostring(e or ""),
    tostring(P2.wet_saved[i][1]), tostring(P2.wet_saved[i][2]), tostring(safe(function() return s.bOverride_WetnessIntensity end)),
    tostring(safe(function() return s.WetnessIntensity end)), tostring(safe(function() return s.WetnessRippleIntensity end)),
    tostring(safe(function() return s.WetnessTrickleIntensity end))))
end

local L, safe = WP.log, WP.safe
local p = WP.pawn()
if p then L("p2_dry ResetMaterialPack ok=" .. tostring(pcall(function() p:ResetMaterialPack() end))) end
for i, a in ipairs(WP.S.sky and WP.S.sky.pps or {}) do
  local v = P2 and P2.wet_saved and P2.wet_saved[i]
  if v then
    pcall(function()
      local s = a.Settings
      s.WetnessIntensity = v[2] or 0; s.bOverride_WetnessIntensity = v[1] or false
      s.WetnessRippleIntensity = v[4] or 0; s.bOverride_WetnessRippleIntensity = v[3] or false
      s.WetnessTrickleIntensity = v[6] or 0; s.bOverride_WetnessTrickleIntensity = v[5] or false
    end)
    L("p2_dry pp " .. i .. " wetness " .. tostring(safe(function() return a.Settings.WetnessIntensity end)) ..
      " override " .. tostring(safe(function() return a.Settings.bOverride_WetnessIntensity end)))
  end
end

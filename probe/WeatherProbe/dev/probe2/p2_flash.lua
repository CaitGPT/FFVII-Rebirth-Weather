-- lightning: the Ghost Square thunder timeline with its strike curve driving a sky-wide flash (exposure + sun),
-- about 30 frames a second for 32 s, then everything back. Lua-driven for the probe; the mod does this natively.
dofile(WP.MOD_DIR .. "p2_assets.lua")
local L, safe = WP.log, WP.safe
local curve, snd, p = P2.get("curve_b"), P2.get("thunder1"), WP.pawn()
if not (curve and p) then L("p2_flash: curve or pawn missing") return end
if not WP.S.sky then WP.scan() end
local sky = WP.S.sky
local base_exp, base_sun = {}, {}
for i, a in ipairs(sky.pps) do base_exp[i] = safe(function() return a.Settings.ExposureBias end) end
for i, c in ipairs(sky.suns) do base_sun[i] = safe(function() return c.Intensity end) end
P2.flash = {t0 = os.clock(), stop = false}
if snd then
  local sead = StaticFindObject("/Script/SQEXSEAD.Default__SQEXSEADStatics")
  P2.flash.snd = safe(function() return sead:SpawnSound2D(p, snd, 0, 0.0, 1.0, 1.0, 0.0, nil, false, false, false, 1.0, 0, 0) end)
end
L("p2_flash start; curve " .. WP.name(curve) .. " sound " .. WP.name(P2.flash.snd) .. " exp " .. tostring(base_exp[1]) .. " sun " .. tostring(base_sun[1]))
local F = P2.flash
local peak = 0
local function apply(v)
  for i, a in ipairs(sky.pps) do if base_exp[i] then pcall(function() a.Settings.ExposureBias = base_exp[i] + 2.5 * v end) end end
  for i, c in ipairs(sky.suns) do if base_sun[i] then pcall(function() c:SetIntensity(base_sun[i] * (1 + 3 * v)) end) end end
end
F.ticks, F.off = 0, 0
LoopAsync(33, function()
  if F.restored then return true end
  local t = os.clock() - F.t0
  local done = F.stop or t > 32
  WP.gate.run(function()
    if F.restored then return end
    if WeatherNativeOnGameThread and not WeatherNativeOnGameThread() then F.off = F.off + 1 return end
    F.ticks = F.ticks + 1
    if done then
      apply(0)
      F.restored = true
      L(string.format("p2_flash end; peak %.2f; ticks %d, off the game thread %d; exp %s sun %s", peak, F.ticks, F.off,
        tostring(safe(function() return sky.pps[1].Settings.ExposureBias end)), tostring(safe(function() return sky.suns[1].Intensity end))))
      return
    end
    local v = safe(function() return curve:GetFloatValue(t) end) or 0
    if v > peak then peak = v end
    apply(v)
  end)
  return false
end)

-- the whole storm at once for footage: overcast with the storm sky, heavy fog, rain + splashes on the pawn, rain sound,
-- wet Cloud, gale. (Uses the probe 1 commands with the native-loaded storm texture.)
dofile(WP.MOD_DIR .. "p2_assets.lua")
local L = WP.log
local tex = P2.get("sky_storm")
WP.S.loading_ok = false
if not WP.S.sky then WP.scan() end
for i, c in ipairs(WP.S.sky.suns) do local b = WP.S.saved.suns[i] if b then pcall(function() c:SetIntensity(b / 6) end) end end
for i, a in ipairs(WP.S.sky.pps) do pcall(function() a.Settings.ExposureBias = -13.0 end) end
if tex then for _, c in ipairs(WP.S.sky.fogs) do pcall(function() c.Environment.Texture = tex end) end end
for i, c in ipairs(WP.S.sky.fogs) do local b = WP.S.saved.fogs[i] and WP.S.saved.fogs[i].d if b then pcall(function() c.ContextA.DensityBasis = b * 4 end) end end
WP.refresh_fogs()
local lib = StaticFindObject("/Script/Niagara.Default__NiagaraFunctionLibrary")
local root = WP.pawn() and WP.pawn().RootComponent
P2.storm_fx = P2.storm_fx or {}
for _, k in ipairs({"rain", "splash"}) do
  local sys = P2.get(k)
  if sys and root and not P2.storm_fx[k] then
    P2.storm_fx[k] = WP.safe(function() return lib:SpawnSystemAttached(sys, root, FName("None"), {X = 0, Y = 0, Z = 0},
      {Pitch = 0, Yaw = 0, Roll = 0}, 0, false, true, 0, false) end)
  end
  L("p2_storm " .. k .. " " .. WP.name(P2.storm_fx[k]))
end
local snd = P2.get("rain_snd")
if snd and not P2.storm_snd then
  local sead = StaticFindObject("/Script/SQEXSEAD.Default__SQEXSEADStatics")
  P2.storm_snd = WP.safe(function() return sead:SpawnSound2D(WP.pawn(), snd, 0, 0.0, 1.0, 1.0, 0.0, nil, false, false, false, 1.0, 0, 0) end)
end
L("p2_storm sky " .. WP.name(tex) .. " rain sound " .. WP.name(P2.storm_snd))

-- usage from live.lua: FX(key, path, scale, zoff) toggles a Niagara system attached to the pawn
local L = WP.log
local helpers = StaticFindObject("/Script/AssetRegistry.Default__AssetRegistryHelpers")
function GETASSET(path, cls)
  local o = WP.safe(StaticFindObject, path); if WP.valid(o) then return o end
  if not WP.S.loading_ok then WP.log("  " .. path .. " not resident (loads only on restart)") return nil end
  local pkg = path:match("^(.*)%."); local pp, asset = pkg:match("^(.*)/([^/]+)$")
  local ok, r = pcall(function() return helpers:GetAsset({ObjectPath = FName(path), PackageName = FName(pkg), PackagePath = FName(pp), AssetName = FName(asset), AssetClass = FName(cls)}) end)
  return ok and r or nil
end
function FX(key, path, scale, zoff)
  local cur = WP.S.fx[key]
  if cur then WP.S.fx[key] = nil; WP.safe(function() cur:Deactivate() end); WP.safe(function() cur:K2_DestroyComponent(cur) end); L(key .. " off"); return end
  local sys = GETASSET(path, "NiagaraSystem"); if not WP.valid(sys) then L(key .. " no system") return end
  local parent = WP.pawn().RootComponent
  local lib = StaticFindObject("/Script/Niagara.Default__NiagaraFunctionLibrary")
  local comp = lib:SpawnSystemAttached(sys, parent, FName("None"), {X = 0, Y = 0, Z = zoff or 0}, {Pitch = 0, Yaw = 0, Roll = 0}, 0, false, true, 0, false)
  if scale and scale ~= 1 then WP.safe(function() comp:SetRelativeScale3D({X = scale, Y = scale, Z = scale}) end) end
  WP.S.fx[key] = comp
  L(key .. " on " .. WP.name(comp) .. " scale " .. tostring(scale))
end

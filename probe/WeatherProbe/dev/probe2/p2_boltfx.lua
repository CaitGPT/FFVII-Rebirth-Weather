-- the cutscene 3D bolt (FX_EV_COMON_1030_Thunder_01) where the cards stand, at 1x, 10x and 40x, side by side
dofile(WP.MOD_DIR .. "p2_assets.lua")
local L, safe, name = WP.log, WP.safe, WP.name
local fx, p = P2.get("bolt_fx"), WP.pawn()
local a = P2 and P2.bolts and P2.bolts[1]
local pos = a and safe(function() return a:K2_GetActorLocation() end)
if not (fx and p and pos) then L("p2_boltfx: missing fx, pawn or card") return end
local rot = safe(function() return WP.manager():GetCameraRotation() end)
local yaw = math.rad((rot and rot.Yaw or 0) + 90)
local lib = StaticFindObject("/Script/Niagara.Default__NiagaraFunctionLibrary")
P2.boltfx = P2.boltfx or {}
for i, s in ipairs({1, 10, 40}) do
  local off = (i - 2) * 15000
  local at = {X = pos.X + math.cos(yaw) * off, Y = pos.Y + math.sin(yaw) * off, Z = pos.Z}
  local c = safe(function() return lib:SpawnSystemAtLocation(p, fx, at, {Pitch = 0, Yaw = 0, Roll = 0}, {X = s, Y = s, Z = s}, false, true, 0, false) end)
  table.insert(P2.boltfx, c)
  L(string.format("p2_boltfx scale %d at %s: %s active %s", s, WP.v3(at), name(c), tostring(safe(function() return c:IsActive() end))))
end

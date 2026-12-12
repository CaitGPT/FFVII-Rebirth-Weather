-- bolt cards: the game's Plane mesh with M_Thunder_01A, ~110 m, 500 m ahead of the camera and 90 m up, two faces;
-- (this game's PrimitiveComponent:SetMaterial takes (element, layer, material))
-- plus the cutscene bolt Niagara FX at the same place, scaled 30x
dofile(WP.MOD_DIR .. "p2_assets.lua")
local L, safe, name = WP.log, WP.safe, WP.name
local m, p = WP.manager(), WP.pawn()
local plane, mat, fx = P2.get("plane"), P2.get("bolt_mat"), P2.get("bolt_fx")
local cam = safe(function() return m:GetCameraLocation() end)
local rot = safe(function() return m:GetCameraRotation() end)
if not (cam and rot and p) then L("p2_bolt: no camera") return end
local yaw = math.rad(rot.Yaw)
local pos = {X = cam.X + math.cos(yaw) * 50000, Y = cam.Y + math.sin(yaw) * 50000, Z = cam.Z + 9000}
local gs = StaticFindObject("/Script/Engine.Default__GameplayStatics")
local cls = StaticFindObject("/Script/Engine.StaticMeshActor")
P2.bolts = P2.bolts or {}
for _, pitch in ipairs({90, -90}) do
  local tr = {Rotation = {X = 0, Y = 0, Z = 0, W = 1}, Translation = pos, Scale3D = {X = 110, Y = 110, Z = 110}}
  local a = safe(function() return gs:BeginDeferredActorSpawnFromClass(p, cls, tr, 1, nil) end)
  if WP.valid(a) then
    safe(function() gs:FinishSpawningActor(a, tr) end)
    local c = safe(function() return a.StaticMeshComponent end)
    local r1 = pcall(function() c:SetMobility(2) end)
    local r2 = pcall(function() c:SetStaticMesh(plane) end)
    local r3 = pcall(function() c:SetMaterial(0, 0, mat) end)
    pcall(function() c:SetCollisionEnabled(0) end)
    pcall(function() a:K2_SetActorRotation({Pitch = pitch, Yaw = rot.Yaw, Roll = 0}, false) end)
    table.insert(P2.bolts, a)
    L(string.format("p2_bolt card %s mobility %s mesh %s mat %s at %s", name(a), tostring(r1), tostring(r2), tostring(r3),
      WP.v3(safe(function() return a:K2_GetActorLocation() end))))
  else L("p2_bolt: spawn failed") end
end
if fx then
  local lib = StaticFindObject("/Script/Niagara.Default__NiagaraFunctionLibrary")
  local c = safe(function() return lib:SpawnSystemAtLocation(p, fx, {X = pos.X, Y = pos.Y, Z = pos.Z - 2000}, {Pitch = 0, Yaw = 0, Roll = 0},
    {X = 30, Y = 30, Z = 30}, false, true, 0, false) end)
  P2.bolt_fx = c
  L("p2_bolt fx " .. name(c))
end

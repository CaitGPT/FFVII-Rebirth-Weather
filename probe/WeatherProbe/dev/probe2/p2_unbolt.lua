-- remove the bolt cards: the ones recorded, and any StaticMeshActor of ours (Engine Plane mesh, high above the camera)
local L, safe, name = WP.log, WP.safe, WP.name
local n = 0
for _, a in ipairs(P2 and P2.bolts or {}) do if WP.valid(a) then pcall(function() a:K2_DestroyActor() end) n = n + 1 end end
if P2 then P2.bolts = {} end
local cam = safe(function() return WP.manager():GetCameraLocation() end)
for _, a in ipairs(FindAllOf("StaticMeshActor") or {}) do
  local mesh = name(safe(function() return a.StaticMeshComponent.StaticMesh end))
  local loc = safe(function() return a:K2_GetActorLocation() end)
  if mesh:match("/Engine/BasicShapes/Plane%.Plane$") and loc and cam and loc.Z > cam.Z + 3000 and name(a):match("EndGame%.EndGame:PersistentLevel%.StaticMeshActor_") then
    L("p2_unbolt orphan " .. name(a) .. " at " .. WP.v3(loc))
    pcall(function() a:K2_DestroyActor() end) n = n + 1
  end
end
if P2 and P2.bolt_fx and WP.valid(P2.bolt_fx) then pcall(function() P2.bolt_fx:K2_DestroyComponent(P2.bolt_fx) end) end
L("p2_unbolt done, " .. n .. " cards removed")

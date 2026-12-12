-- storm wind on hair and cloth: swap the area's Bonamik world-wind modifiers to Lv5, play the high wind sound
dofile(WP.MOD_DIR .. "p2_assets.lua")
local L, safe, name = WP.log, WP.safe, WP.name
local lv = P2.get(P2.wind_level or "wind5")
P2.wind_saved = P2.wind_saved or {}
local list = FindAllOf("EndBonamikBoxWorldWindModifyComponent") or {}
for _, cls in ipairs({"EndBonamikSphereWorldWindModifyComponent", "EndBonamikCapsuleWorldWindModifyComponent"}) do
  for _, c in ipairs(FindAllOf(cls) or {}) do table.insert(list, c) end
end
L("p2_wind modifiers " .. #list .. " asset " .. name(lv))
for i, c in ipairs(list) do
  local key = name(c)
  if not P2.wind_saved[key] then P2.wind_saved[key] = {c = c, a = safe(function() return c.WindAsset end), s = safe(function() return c.Scale end)} end
  L(string.format("  %s was %s scale %s enabled %s", key, name(P2.wind_saved[key].a), tostring(P2.wind_saved[key].s),
    tostring(safe(function() return c.bEnabled end))))
  if lv then
    local ok, e = pcall(function() c.WindAsset = lv end)
    L("  set ok=" .. tostring(ok) .. " " .. tostring(e or "") .. " now " .. name(safe(function() return c.WindAsset end)))
  end
end
local snd = P2.get("wind_snd")
local p = WP.pawn()
if snd and p and not P2.wind_snd then
  local sead = StaticFindObject("/Script/SQEXSEAD.Default__SQEXSEADStatics")
  P2.wind_snd = safe(function() return sead:SpawnSound2D(p, snd, 0, 0.0, 1.0, 1.0, 0.0, nil, false, false, false, 1.0, 0, 0) end)
  L("p2_wind sound " .. name(P2.wind_snd))
end

-- wet packs on the party members who have one (Cloud, Barret, Tifa, Yuffie), found by class name prefix
dofile(WP.MOD_DIR .. "p2_assets.lua")
local L, safe, name = WP.log, WP.safe, WP.name
local want = {PC0000 = "wet_cloud", PC0001 = "wet_barret", PC0002 = "wet_tifa", PC0005 = "wet_yuffie"}
P2.wet_actors = P2.wet_actors or {}
for _, a in ipairs(FindAllOf("EndPlayerCharacter") or FindAllOf("Character") or {}) do
  local cls = safe(function() return a:GetClass():GetFName():ToString() end) or ""
  local id = cls:match("^(PC%d%d%d%d)_")
  local pack = id and want[id] and P2.get(want[id])
  if pack then
    local ok = pcall(function() a:SetMaterialPack(pack) end)
    table.insert(P2.wet_actors, a)
    L("p2_wetparty " .. cls .. " ok=" .. tostring(ok))
  elseif id then L("p2_wetparty " .. cls .. " has no wet pack") end
end

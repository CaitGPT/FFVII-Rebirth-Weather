-- put the world-wind modifiers back; logs before and after each step (launch 2 froze the game here, 2026-12-11 11:49:15)
local L, safe, name = WP.log, WP.safe, WP.name
L("p2_calm start; P2 " .. tostring(P2 ~= nil))
for key, v in pairs(P2 and P2.wind_saved or {}) do
  L("p2_calm restoring " .. key .. " to " .. name(v.a) .. " (scale " .. tostring(v.s) .. ")")
  if WP.valid(v.c) and (P2.calm_mode or "asset") == "asset" then
    local ok, e = pcall(function() v.c.WindAsset = v.a end)
    L("p2_calm asset written ok=" .. tostring(ok) .. " " .. tostring(e or ""))
  end
  L("p2_calm now " .. name(safe(function() return v.c.WindAsset end)))
end
if P2 and P2.wind_snd and not P2.keep_wind_snd then
  local c = P2.wind_snd
  P2.wind_snd = nil
  L("p2_calm stopping wind sound " .. name(c))
  pcall(function() c:Stop() end)
  L("p2_calm stopped; destroying")
  pcall(function() c:K2_DestroyComponent(c) end)
  L("p2_calm sound gone")
end
L("p2_calm done")

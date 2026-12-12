local L, name = WP.log, WP.name
if P2 and P2.wind_snd then local c = P2.wind_snd P2.wind_snd = nil L("wind sound stop " .. name(c)) pcall(function() c:Stop() end) L("wind sound stopped") pcall(function() c:K2_DestroyComponent(c) end) L("wind sound destroyed") end

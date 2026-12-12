for _, a in ipairs(P2 and P2.wet_actors or {}) do if WP.valid(a) then pcall(function() a:ResetMaterialPack() end) end end
if P2 then P2.wet_actors = {} end
WP.log("p2_dryparty done")

-- wet pack stays; post-process wetness to 0 (to see what the post-process part adds)
local safe = WP.safe
for i, a in ipairs(WP.S.sky and WP.S.sky.pps or {}) do
  pcall(function() local s = a.Settings s.WetnessIntensity = 0 s.WetnessRippleIntensity = 0 s.WetnessTrickleIntensity = 0 end)
end
WP.log("p2_wetpp0 done")

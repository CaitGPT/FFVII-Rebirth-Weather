-- LOOK(pitch, yaw_offset): set the control rotation for framing
function LOOK(pitch, dyaw)
  local c = WP.S.controller
  local r = c:GetControlRotation()
  c:SetControlRotation({Pitch = pitch, Yaw = r.Yaw + (dyaw or 0), Roll = 0})
  WP.log("look pitch " .. pitch .. " yaw " .. (r.Yaw + (dyaw or 0)))
end

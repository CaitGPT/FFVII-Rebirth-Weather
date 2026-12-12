-- runs inside the ClientRestart hook (game thread). Loads allowed here.
local L = WP.log
local p = WP.pawn()
if not p then L("onrestart: no player pawn yet, skipped") return end
WP.S.restarts = (WP.S.restarts or 0) + 1
local t = os.clock()
WP.COMMANDS.overcast1()
dofile(WP.MOD_DIR .. "fx.lua")
local cur = WP.S.fx.cut
if not (cur and WP.valid(cur)) then
  WP.S.fx.cut = nil
  FX("cut", "/Game/Effect/Cut/0000-COMON/EV_COMON_1030/Particle/FX_EV_COMON_1030_Field_Rain_01.FX_EV_COMON_1030_Field_Rain_01")
end
L(string.format("onrestart #%d done %.0f ms", WP.S.restarts, (os.clock() - t) * 1000))

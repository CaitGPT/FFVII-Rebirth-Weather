local L = WP.log
local helpers = StaticFindObject("/Script/AssetRegistry.Default__AssetRegistryHelpers")
local function get(full, cls)
  local pkg = full:match("^(.*)%.") ; local pp, asset = pkg:match("^(.*)/([^/]+)$")
  local ad = {ObjectPath = FName(full), PackageName = FName(pkg), PackagePath = FName(pp), AssetName = FName(asset), AssetClass = FName(cls)}
  local t = os.clock()
  local ok, o = pcall(function() return helpers:GetAsset(ad) end)
  L(string.format("  preload %s valid=%s %.0f ms", asset, tostring(ok and WP.valid(o)), (os.clock()-t)*1000))
end
for _, a in ipairs({
  {"/Game/Effect/Cut/0000-COMON/EV_COMON_1030/Particle/FX_EV_COMON_1030_Field_Rain_01.FX_EV_COMON_1030_Field_Rain_01", "NiagaraSystem"},
  {"/Game/Effect/Field/2610-NIBLT/Particle/FX_2610-NIBLT_Rain_01.FX_2610-NIBLT_Rain_01", "NiagaraSystem"},
  {"/Game/Sound/SE/Field/2660-NIBLM/Mp2660_NIBLM_Rain_01.Mp2660_NIBLM_Rain_01", "SQEXSEADSound"},
  {"/Game/Sound/SE/Field/2610-NIBLT/Fd2610_Rain.Fd2610_Rain", "SQEXSEADSound"},
  {"/Game/Lighting/SkyTexture/T_MidgrSky_DayRain_1040_3010_4160.T_MidgrSky_DayRain_1040_3010_4160", "Texture2D"},
}) do get(a[1], a[2]) end

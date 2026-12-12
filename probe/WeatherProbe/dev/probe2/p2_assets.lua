-- shared list: key -> {object path, class}
P2 = P2 or {}
P2.A = {
  wet_cloud = {"/Game/Character/Player/PC0000_22_Cloud_StandardWet/Material/PC0000_22_MaterialPack.PC0000_22_MaterialPack", "EndMaterialPack"},
  wet_barret = {"/Game/Character/Player/PC0001_09_Barret_StandardWet/Material/PC0001_09_MaterialPack.PC0001_09_MaterialPack", "EndMaterialPack"},
  wet_tifa = {"/Game/Character/Player/PC0002_13_Tifa_StandardWet/Material/PC0002_13_MaterialPack.PC0002_13_MaterialPack", "EndMaterialPack"},
  wet_yuffie = {"/Game/Character/Player/PC0005_09_Yuffie_StandardWet/Material/PC0005_09_MaterialPack.PC0005_09_MaterialPack", "EndMaterialPack"},
  curve_b = {"/Game/Lighting/AnimCurve/Level/LT_Level_Thnder_B.LT_Level_Thnder_B", "CurveFloat"},
  curve_c = {"/Game/Lighting/AnimCurve/Level/LT_Level_Thnder_C.LT_Level_Thnder_C", "CurveFloat"},
  thunder1 = {"/Game/Sound/SE/Field/2350-GOLDS/Mp2350_Ghost_Thunder_01.Mp2350_Ghost_Thunder_01", "SQEXSEADSound"},
  thunder_bed = {"/Game/Sound/SE/Field/2610-NIBLT/Sp2610_CutThunder.Sp2610_CutThunder", "SQEXSEADSound"},
  wind3 = {"/Game/Motion/BonamikWind/Wind_Directional_Lv3.Wind_Directional_Lv3", "SQEX_BonamikWind_Asset"},
  wind5 = {"/Game/Motion/BonamikWind/Wind_Directional_Lv5.Wind_Directional_Lv5", "SQEX_BonamikWind_Asset"},
  wind_snd = {"/Game/Sound/SE/Field/2500-CSMOA/Sp2500_HighWind.Sp2500_HighWind", "SQEXSEADSound"},
  bolt_mat = {"/Game/Lighting/Material/M_Thunder_01A.M_Thunder_01A", "MaterialInstanceConstant"},
  plane = {"/Engine/BasicShapes/Plane.Plane", "StaticMesh"},
  bolt_fx = {"/Game/Effect/Cut/0000-COMON/EV_COMON_1030/Particle/FX_EV_COMON_1030_Thunder_01.FX_EV_COMON_1030_Thunder_01", "NiagaraSystem"},
  rain = {"/Game/Effect/Cut/0000-COMON/EV_COMON_1030/Particle/FX_EV_COMON_1030_Field_Rain_01.FX_EV_COMON_1030_Field_Rain_01", "NiagaraSystem"},
  splash = {"/Game/Effect/Cut/4000-MIDGR/EV_MIDGR_0050/Particle/FX_EV_MIDGR_0050_Ground_Splash_01.FX_EV_MIDGR_0050_Ground_Splash_01", "NiagaraSystem"},
  rain_snd = {"/Game/Sound/SE/Field/2660-NIBLM/Mp2660_NIBLM_Rain_01.Mp2660_NIBLM_Rain_01", "SQEXSEADSound"},
  sky_overcast = {"/Game/Lighting/SkyTexture/T_Before_MountSky_Day.T_Before_MountSky_Day", "Texture2D"},
  sky_storm = {"/Game/Lighting/SkyTexture/T_IslandSky_Reunion.T_IslandSky_Reunion", "Texture2D"},
}
function P2.get(key)
  local a = P2.A[key]
  local o = a and WP.safe(StaticFindObject, a[1])
  if WP.valid(o) then return o end
  return nil
end

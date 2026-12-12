-- core test: asset paths (the climate tables will own these in the mod)
C = C or {}
C.A = {
  storm_sky = "/Game/Lighting/SkyTexture/T_IslandSky_Reunion.T_IslandSky_Reunion",
  overcast_sky = "/Game/Lighting/SkyTexture/T_GrassSky_Day-Cloud3.T_GrassSky_Day-Cloud3",
  rain = "/Game/Effect/Cut/0000-COMON/EV_COMON_1030/Particle/FX_EV_COMON_1030_Field_Rain_01.FX_EV_COMON_1030_Field_Rain_01",
  splash = "/Game/Effect/Cut/4000-MIDGR/EV_MIDGR_0050/Particle/FX_EV_MIDGR_0050_Ground_Splash_01.FX_EV_MIDGR_0050_Ground_Splash_01",
  rain_snd = "/Game/Sound/SE/Field/2660-NIBLM/Mp2660_NIBLM_Rain_01.Mp2660_NIBLM_Rain_01",
  curve_b = "/Game/Lighting/AnimCurve/Level/LT_Level_Thnder_B.LT_Level_Thnder_B",
  thunder = "/Game/Sound/SE/Field/2350-GOLDS/Mp2350_Ghost_Thunder_01.Mp2350_Ghost_Thunder_01",
}
C.packs = {
  PC0000 = "/Game/Character/Player/PC0000_22_Cloud_StandardWet/Material/PC0000_22_MaterialPack.PC0000_22_MaterialPack",
  PC0001 = "/Game/Character/Player/PC0001_09_Barret_StandardWet/Material/PC0001_09_MaterialPack.PC0001_09_MaterialPack",
  PC0002 = "/Game/Character/Player/PC0002_13_Tifa_StandardWet/Material/PC0002_13_MaterialPack.PC0002_13_MaterialPack",
  PC0005 = "/Game/Character/Player/PC0005_09_Yuffie_StandardWet/Material/PC0005_09_MaterialPack.PC0005_09_MaterialPack",
}
C.classes = {storm_sky = "Texture2D", overcast_sky = "Texture2D", rain = "NiagaraSystem", splash = "NiagaraSystem",
  rain_snd = "SQEXSEADSound", curve_b = "CurveFloat", thunder = "SQEXSEADSound"}

# Day and night: offline research (2026-12-12)

Issue CaitGPT/FFVII-Modding #890. This was done offline: no game, harness or OBS was used. The sources are the same as
[RESEARCH.md](RESEARCH.md):
- the sky, area and TimeSet level dumps
  and `sky_summary.json`;
- the raw `0001-WORLD_SkySetting.umap`;
- the DataObject tables;
- the UE4SS header dump;
- the game's file list (`paths.txt`) in the session scratchpad.

Nothing was unpacked for this note. Unless a line says otherwise, nothing here has been tried in the game.
**Unverified** marks inferences.

**Owner rule (binding, 2026-12-12):** the cycle follows the weather's rule. It differs from the game's own time of day
only while fast travel is available, as the existing free-roam gate in `native/src/context.hpp` decides. Everywhere
else the game's own sky and lighting stay exactly as made.

## 1. How the game picks the time of day

### 1.1 There is no clock

- No data table has a time-of-day column. Every table header in `DataTableIndex\Input` was searched for
  sky/timeset/night/sunset/environment. The only hits were `CutSceneList`'s `DebugSky*` / `DebugTimeSet*` fields
  (debug playback only), `EnvironmentSet` and `BattleSummonConditions.EnvSetOn/OffID`.
- No reflected property or function holds a time of day: no `TimeOfDay`, sun angle or clock in `Engine.hpp` or
  `EndGame.hpp`.
- The time of day is which sky sublevel, and which area TimeSet sublevel, is loaded.

### 1.2 The world sky is chosen by chapter progress, in one level Blueprint

`A0001-WORLD_SkySetting_C` (the level script of `/Game/Level/Game/Field/0001-WORLD/Layout/Lighting/0001-WORLD_SkySetting`)
is described in `CXXHeaderDump\0001-WORLD_SkySetting.hpp`:
- `OnSetChapterProgress(int32 Value)`, `OnSetStoryFlag(FName, bool)`, `ReceiveBeginPlay()`, `OnStoryFlagCustom()` and
  `NIBLS_UnderFlag_Clear()`;
- object references to the volumes `Sky_Sea`, `Sky_Grass`, `Sky_Nibel`, `Sky_SouthSea`, `Sky_Mount`, `Sky_Island`,
  `Sky_MountUnder`, `Sky_MountUnderEsc`, `Sky_Junon`, `Sky_Gilgamesh`, `Sky_NIBLS_Ele` and `Sky_MythmTmp`.

I decoded the name references and integer constants in its `ExecuteUbergraph` bytecode from the raw umap. The script
was `scratchpad\dn\uber.py`, built on the earlier `py\zen.py`. Its output is `scratchpad\dn\uber.txt`, which is not
durable. The graph is a chain:

```
GetChapterProgress() < N ? -> volume.SwitchStreamingVolume(label)
```

- Constants: 1000, 1009, 1010, 1019, 1020, 1045, 1050, 1071, 1089, 1090, 1095, 1099, 1100, 1109, 1110, 1510, 2000,
  2080, 2081, 3000, 3090, 4040, 4600, 5000, 6000, 6410, 6650, 6810, 7000, 7573, 7575, 8000, 8520, 8580, 9000, 9615,
  9800, 9810, 9910, 10000, 10035, 10050, 10055, 10060, 10410, 10440, 11000-11805 and 12000-15000.
- Labels it sets: `GrassSky_Morning`, `GrassSky_Night`, `GrassSky_Sunset`, `JunonSky_Sunset`, `MythmSky_Sunset`,
  `SouthSeaSky_Morning`, `CostaSky_Sunset`, `MountSky_Sunset` (Mount and SouthSea volumes), `SouthSeaSky_Sunset`,
  `MountSky_NIght` (on Sky_SouthSea), `CosmoSky_Sunset(_NoLit)`, `MountSky_Night`, `MountSky_Cave`, `MountSky_Day`,
  `0001-WORLD_WestSky_Fly1`, the Nibel flashback `BeforeMountSky_*` labels, `ZaxSky_5thSlumNight`, the Temple
  `IslandSky_*` labels, and many calls with no label. No label means back to the volume's `NoneSwitchLabel`, its
  Day sky.
- The exact branch directions were not decoded. The label and threshold pairs match the cutscene tables' own
  `DebugProgress` values:

  | Chapter progress | Cutscenes | Sky |
  | --- | --- | --- |
  | 1510-1530 | EV_GRASE_0010-0110 | GrassSky_Night + `1100-KALMT_TimeSet_Night` |
  | 2000-2080 | EV_GRASE_1000-1380 | GrassSky_Morning + `1100-KALMT_TimeSet_Morning` |
  | 4000-4030 and 4600-4680 | | JunonSky_Sunset |
  | 6000-6300 | | SouthSeaSky_Morning |
  | 6650-6651 | | CostaSky_Sunset |
  | 7575 | | MountSky_Sunset |
  | 8500 | | MountSky_Night on Sky_SouthSea with the CORLA, CORLV and UNDRS Night TimeSets |
  | 8580-8610 | | southSeaSky_Sunset |
  | 10050-10440 | | Cosmo Sunset and Night |

  Sources: `Field_8*_CutSceneList.csv` in `build-research\csv`.
- **Consequence (strong, partly unverified):** the vanilla open-world time of day is a pure function of chapter
  progress, plus a few story flags (Temple, Cosmo quest 29, NIBLS underground, VR, Tiny Bronco). The level
  Blueprint applies it again whenever progress is set. It probably also applies it at `ReceiveBeginPlay`, that is on
  every load; the BeginPlay path was not decoded. Calling
  `OnSetChapterProgress(GetChapterProgress())` on that actor should make the game choose its own sky again. That is
  the best "restore exactly" lever: the game decides, not our memory of it. **Unverified in the game.**
- Inn rests: no data was found that changes the time of day at a rest.
  - The Kalm inn rows are story actions: `act1110_KalmInnOwner_NightTalk`, `act1110_Loctitle_InnNextMorning`.
  - No type-241 action switches a world sky volume except the Nibel flashback (`act2660_SwitchSky_*`), the Gongaga
    reactor, the Capital, the Gold Saucer and the forest event.
  - The remark "an inn rest changes it" in `director.hpp` and `sky-load.md` is **unverified and probably wrong**.

### 1.3 The switching machinery (all reflected)

**`AEndStreamingSwitchVolume`** (`EndGame.hpp` 14717):
- `SwitchType`, `AreaSwitchLabel`, `NoneSwitchLabel`;
- `TArray<FEndStreamingSwitchSet> SwitchLevelSets`, where each set is
  `{FName SwitchLabel; TArray<TSoftObjectPtr<UWorld>> StreamingLevels; EEndStreamingVolumeTargetType StreamingTarget}`;
- `SwitchStreamingVolume(FName InSwitchLabel, EEndStreamingSwitchType, bool NoErrMsg)`.

The current label is not a reflected field. The class is 0x398 bytes and the reflected fields end at 0x360, so
0x38 bytes of native state may hold it. **Unverified.**

**The base class `AEndStreamingVolume`** (14743) has:
- `FName VolumeLabel`;
- `ActivateProgress`, `ShowProgress`, `DeactivateProgress`, and `Activate`/`Show`/`DeactivateStoryFlag`;
- `bDisabled`;
- `EnableStreamingVolume(bool)` and `WaitLoadingStreamingLevels(...)`.

Volumes therefore gate themselves by chapter progress too.

**`UEndWorldAPI::SwitchStreamingVolume(FName VolumeLabel, FName SwitchLabel, EEndStreamingSwitchType)`** (32257)
is the call the data tables use.
- Action type **241** rows pass `VolumeLabel|SwitchLabel|Type`. Examples: `act2420_SwitchVolume_GONGE2030_Sky_Day_Pre` =
  `Sky_SouthSea|GONGE2030_Sky_Day|Preload`, then `..._Disp` = `...|SwitchToPreloaded`; `act2350_switchSky_night` =
  `GOLDS_Sky||Seamless` (empty label = default).
- Type 216 / 217 rows load/unload and show/hide a volume's levels.

**`EEndStreamingSwitchType`**: `Simple 0, Seamless 1, Preload 2, SwitchToPreloaded 3, ForceSwitch 4`. The game itself
preloads a sky and swaps it in later (GONGM, CAPTL, Loveless): the pattern a hitch-free time change needs.

**Quality is automatic.** Each label has one switch set for high quality and one for low (`StreamingTarget`
HighSpecOnly / LowSpecOnly; `scratchpad\switchsets.txt`). Switching a label picks the right `_Low` level by itself.

### 1.4 Area TimeSets

Every open area has its own `EndStreamingSwitchVolume` for lighting:

| Area | Volume | Default label |
| --- | --- | --- |
| 1200-GRASA | `1200-StrmSwitchVolume_TimeSet`, `_TimeSet_Far` | `1200-GRASA_TimeSet_Day`, `1200-GRASA_Far_TimeSet_Day` |
| 2200-CORLA | `2200-StrmSwitchVolume_TimeSet`, `TimeSet2`, `TimeSet3` | `2200-CORLA_TimeSet_Day` |
| 1300-JUNOA | `1300-StrmSwitchVolume_TimeSet_0` | `1300-JUNOA_TimeSet_Day` |
| 2500-CSMOA | `2500-StrmSwitchVolume_TimeSet`, `TimeSet2`, quest-29 volumes | area label `CSMOA_TimeSet` |

The area persistent levels (GRASA, CORLA, JUNOA, CSMOA, NIBLA) each have their own `OnSetChapterProgress` level
script, which probably switches their TimeSets. Not decoded: no raw umaps were taken.

Cutscenes record a TimeSet with each sky, and a suffix (`DebugTimeSetDefaultSuffix` `_Night`, `_Sunset`, ...): the
TimeSet is switched in step with the sky. The TimeSet maps in the game (169, from the file list) are:

| Area | Day | Morning | Sunset | Night | Notes |
| --- | --- | --- | --- | --- | --- |
| 1200-GRASA Grasslands | yes | stub | yes | stub | The Morning and Night maps hold only an engine `Cube` (`1200-GRASA_TimeSet_Night_cube`). The Day/Sunset maps hold 2 exposure boxes and 2 precomputed light/brightness environments (30-32 baked cubes) |
| 1100-KALMT Kalm | yes | yes | yes | yes | Plus `1110-KALMT_Light_Night(_Low)` and `1110-KALMT_Sound_{Day,Morning,Sunset,Night}` |
| 2200-CORLA Corel | yes | stub | yes | stub | `2200-CORLA_Sound_{Day,Morning,Sunset,Night}` |
| 2260-CORLV Corel village | yes | | yes | yes | `Sound_Night` |
| 2360-UNDRS desert | yes | | yes | yes | `2360-UNDRS_Light_Night`, `Sound_Night` |
| 2500-CSMOA Cosmo | Around/Village Day | | Around/Village Sunset | Around/Village Night | `Sound_Night`; Night TimeSets have 30/26 cubes |
| 2550-GIZOK | yes | | | yes | |
| 1300-JUNOA, 1310-JNONV | yes | | yes | | No night |
| 2110-COSTT Costa | yes | yes | yes | | No night |
| 2420-GONGM Gongaga | yes | | yes | | No night |
| 2610-NIBLT / 2660-NIBLM Nibelheim (present) | yes | | yes | | Night exists only for the flashback (`_Before_`) |

Grasslands ambience sublevels exist for all four times (`1200-GRASA_Sound_{Day,Morning,Sunset,Night}`). Whether the
TimeSet label switches them as well is **unverified**.

## 2. Which sky exists for which time (open-world volumes)

The switch sets come from `0001-WORLD_SkySetting` (`scratchpad\switchsets.txt`). A level that is missing from the
paks is marked "cut".

| Volume (regions) | Day (default) | Morning | Sunset | Night |
| --- | --- | --- | --- | --- |
| Sky_Grass (Grasslands) | GrassSky_Day | GrassSky_Morning | GrassSky_Sunset | GrassSky_Night |
| Sky_Junon (Junon) | JunonSky_Day | none | JunonSky_Sunset | none |
| Sky_Mount (Cosmo) | MountSky_Day | MountSky_Morning (cut) | MountSky_Sunset, CosmoSky_Sunset | MountSky_Night |
| Sky_Nibel (Nibel) | MountSky_Day | MountSky_Morning (cut) | MountSky_Sunset | MountSky_Night, GrassSky_Night |
| Sky_SouthSea (Corel, Costa, Gongaga, desert) | SouthSeaSky_Day | SouthSeaSky_Morning | SouthSeaSky_Sunset, CostaSky_Sunset | SouthSeaSky_Night (cut); **the game's Chapter 8 night uses label `MountSky_NIght` on this volume** |
| Sky_Sea (ocean) | WestSky_Day | none | none | none |

Authored values, from `sky_summary.json` (high quality; Low and Low2 match):
- **Sun:** DirectionalLight intensity in lux, colour or temperature, and the rotation pitch/yaw.
- **PP:** the unbound volume's manual exposure (EV) and its LUT.
- **Base fog:** texture / TextureExposureBias / albedo / density.

| Sky | Sun | Sun dir P/Y | EV | LUT | Base fog | Fogs |
| --- | --- | --- | --- | --- | --- | --- |
| GrassSky_Morning | 70000, 3800 K | -26 / 273 | -13.5 | 1000-EASTC_morning_HDR | T_SouthSeaSky_Morning / 13 / B4CCEB / 5e-6 | 1 |
| GrassSky_Day | 70000 | -35 / 232 | -13.7 | 0001_Default_day | T_GrassSky_Day / 14 / CCE8FF / 7e-6 | 106 |
| GrassSky_Sunset | 25000, 3000 K, FFF9F1 | -20 / 5 | -12.0 | size32_1300-JUNOA_sunset_HDR | T_GrassSky_Sunset / 12 / CCE8FF / 7e-6 | 111 |
| GrassSky_Night | 0.5, D9E5FF | -42 / 211 | +1.0 | 1000-EASTC_night_HDR | T_GrassSky_Night / 1 / AAD3FF / 2e-6 | 1 |
| MountSky_Day | 120000, 4400 K | -40 / -90 | -14.0 | 0001_Default_day | T_MountSky_Day / 15 / B2D1FA / 1.7e-5 | 192 |
| MountSky_Sunset | 40000, 3400 K | -25 / 179 | -12.5 | 0001_Default_day | T_ShipSky_Sunset / 13.5 / 87A7EA / 2e-5 | 1 |
| MountSky_Night | 0.5, 5200 K, DAEDFF | -35 / 34 | +1.0 | 1000-EASTC_night_HDR | T_GrassSky_Night / 1 / AAD3FF / 2e-6 | 1 |
| CosmoSky_Sunset | 2000, 2800 K | -15 / -40 | -9.0 | 2500-CSMOA_sunset_HDR | T_IslandSky_Sunset / 9 | 10 |
| SouthSeaSky_Morning | 90000, 4300 K | -30 / 273 | -13.3 | 1000-EASTC_morning_HDR | T_SouthSeaSky_Morning / 13 / B4CCEB / 2e-5 | 1 |
| SouthSeaSky_Day | 100000 | -39 / 310 | -13.5 (bounded -6 / -5.5) | none | T_southSeaSky_Day / 15 | 245 |
| SouthSeaSky_Sunset | 60000, 3200 K | -15 / 168 | -13.3 | 0001_Default_day | T_SouthSeaSky_Sunset / 13 | 48 |
| CostaSky_Sunset | 6500, 3000 K | -15 / 182 | -11.5 | 0001_Default_day | T_ShipSky_Sunset / 12 | 1 |
| JunonSky_Day / Sunset | as Grass Day / Sunset | | | | 30 / 32 fogs | |

Other nights to reuse or learn from:

| Sky | Sun | EV | LUT | Base fog | Notes |
| --- | --- | --- | --- | --- | --- |
| GoldSky_Night | 2.0, CCCBFF | -4 | 1000-EASTC_night_HDR | T_IslandSky_Galaxy / 1.5 | |
| ShipSky_Night | 2.0, C4E9FF | -2 | | T_GrassSky_Night / 2, density 8e-5 | |
| GilgameshSky_Night | | | 1000-EASTC_night | T_GilgameshSky_Night / 2, density 1.3e-4 | 12 fogs |
| ZaxSky_Night | 0.12 | +1.5 | | | A mesh sky with a `MaterialParameterLightPlacedComponent` |
| Before_MountSky_Night | none | | 2610-NIBLT_day_HDR | T_Before_MountSky_Night / 2 / 527799 | The flashback's rainy night |

Observations:
- Every time set is complete in itself. It has its own sun, its own LUT, its own sky panorama, a
  `SphereReflectionCapture` with baked data (`MapBuildDataId`), and a baked `DistantViewEnvironment` cube on each fog
  (`BuildDataId`, `AverageBrightness`).
- The sky light comes from the fog environment: no level has a SkyLight.
- So the ambient light and reflections of a time exist only as baked data in that time's sublevel.
- The night is the same DirectionalLight at 0.5 lux with a bluish colour (the "moon"), with exposure +1.
- The sun's direction differs per set, but not along one path: the Morning yaw is 273, Day 232, Sunset 5 and Night
  211. They were authored for looks.
- `bUseTemperature` and `DynamicShadowDistanceStationaryLight` (200 000) are set, and `Mobility` is not serialized, so
  it keeps the class default. The suns are therefore most probably **Stationary**: colour and intensity may change at
  run time (the weather mod already does so); rotation is allowed but untested.
- The LUTs that exist for time of day: `1000-EASTC_morning_HDR`, `1000-EASTC_night_HDR`, `size32_1300-JUNOA_sunset_HDR`,
  `2500-CSMOA_sunset(_NoLit)_HDR`, `2610-NIBLT_sunset`, `4000-MIDGR_night`, `0001_Default_day` (`/Game/Lighting/LUT/`).

## 3. What a night needs besides the sky

| Need | What the game has | Notes |
| --- | --- | --- |
| Moonlight | The sky set's DirectionalLight at 0.5 lux, D9E5FF / DAEDFF, EV +1 | Comes with the Night sky |
| Ambient and reflections | The Night set's baked reflection capture and distant-view cube | Only by loading the set; parameters cannot make them |
| Exposure and grade | The unbound PP: manual EV +1, LUT `1000-EASTC_night_HDR` | The area exposure boxes in Day TimeSets (e.g. GRASA -13 and -8) would be wrong at night; the Night TimeSets of GRASA and CORLA are stubs with no boxes |
| Fog | Night base fog AAD3FF, AlbedoBasis 0.7, density 2e-6 | One fog only: none of Day's 106 cloud patches |
| Stars and moon | Painted into `T_GrassSky_Night`? | 16384x8192, Low 8192x4096. **Unverified:** CUE4Parse cannot decode these textures. `BG2125_00_Moon_Standard` (a Blueprint environment character) exists; where it is used is unknown |
| Town lights | Kalm `1110-KALMT_Light_Night`, desert `2360-UNDRS_Light_Night`, the flashback's `2610-NIBLT_Before_Light_Night` / `Emissive_Night` | Lamp Blueprints with emissive materials exist (`BG0602/0606/0607 Lamp`, `BG0603 Lantern`, ...). Lamps and window glow in other towns at night: **unverified**; Junon, Costa, Gongaga and present-day Nibelheim have no night sets |
| Night ambience | `1200-GRASA_Sound_Night`, `2200-CORLA_Sound_Night`, `2500-CSMOA_Sound_Night`, Kalm and CORLV `Sound_Night`, `Fd1110_Town_Night`, `Fd2500_Night` | Probably switched with the TimeSet label (unverified) |
| NPCs and quests | Crowds, shops and quest NPCs are placed by story state (chapter and flags), never by time | Nothing in the data can break when the sky changes. But towns keep their daytime crowds at night |

## 4. Approaches

### (a) Interpolate the loaded set ourselves

Move the sun's intensity, colour and rotation, the exposure, the fog colour and density, the sky's
`TextureExposureBias`, and a LUT blend, all on the Day set.

- **Look:**
  - Smooth, but a night made this way is a darkened day. The baked reflection capture, the distant-view cube and the
    106 cloud patches of the Day sky remain.
  - The painted sun in the panorama stays where it is while the light moves. The fog component has no reflected
    rotation for its texture (`FExponentialHeightFogEnvironment` = Texture + TextureExposureBias only); whether turning
    the fog component turns the panorama is **unverified**.
  - A LUT blend is possible with a second unbound PostProcessVolume of rising `BlendWeight`. That is UE 4.26's LUT
    blending; untested in this game.
- **Risk:** rotating a Stationary sun: cascaded shadows follow, but any precomputed far shadow would not; shadow
  shimmer while it rotates. Untested.
- **Weather:** both write the sun and exposure every frame. The time of day would become the weather core's "base"
  value.
- **Cost:** cheap per frame (the weather writes the same objects). The fog refresh is about 2 ms per pass.

### (b) Switch to the region's own Morning/Day/Sunset/Night sets, as the story does

Call `UEndWorldAPI::SwitchStreamingVolume(VolumeLabel, Label, Preload)` ahead of time, then `SwitchToPreloaded` at the
change. Change the area TimeSet label to match where one exists.

- **Look:** the game's own baked lighting, grade, sky and ambience for each time: the most native.
  - The change is a step, unless it is hidden or crossfaded.
  - Gaps: Junon has no Morning or Night; Mount has no Morning; the sea has no times. SouthSea night is the game's own
    `MountSky_NIght` label. Towns without night sets would sit under a night sky with day TimeSet boxes.
- **Risk:** low for the mechanism, which is the game's own, with the same call types and labels its tables use.
  - The game reapplies its pick on `OnSetChapterProgress`, and probably on load, which would undo ours. We must notice
    and re-assert, or call it ourselves to restore.
  - Labels are per volume and fixed. A missing time cannot be added except by writing a new `FEndStreamingSwitchSet`
    into `SwitchLevelSets` (native, exotic), or by streaming a level directly.
- **Weather:** already handled. The weather core rescans the sky and picks up new fogs (`scan_added`, `force_write`,
  `ApplySkyTexture`). The director's `ReadSky()` re-times its textures from the sky name (`Retime()`). Its allowlist
  already holds the Morning, Sunset and Night skies.
- **Cost:**
  - Streaming a sky sublevel: the base panorama is 16384x8192 HDR, NeverStream, `TEXTUREGROUP_Skybox`. Day sets carry
    more patch textures.
  - Preloading keeps two sets in memory for a while. Measure VRAM.
  - Async sky texture loads took 0.5-1.4 s without a frozen frame in the weather tests.
  - The weather scan after a switch takes 5-14 ms.

### (c) A mix (recommended)

- (b) for the four states.
- (a) to bridge: in the last minutes before a change, move the loaded set's sun intensity and colour, exposure, fog
  albedo and sky bias towards the next set's authored values (table above, or read from the preloaded set).
- `SwitchToPreloaded` when the two are close, under the weather core's existing sky "dip" (`SkyDip`: old sky down
  3 stops, swap, new sky up).
- A second PPV to blend the LUT.
- Sun rotation only if the probe shows the panorama can turn with it. Otherwise the sun holds each set's authored
  direction and the "movement" is in colour, height of light and grade.

Ranking:

| Rank | Approach | Look | Risk |
| --- | --- | --- | --- |
| 1 | (c) | Best | Medium: the bridging code is new |
| 2 | (b) | Good | Low: visible steps |
| 3 | (a) | Weakest at night | Medium: sun rotation unproven |

## 5. Fitting the weather mod and the owner's rule

**One gate.** Use `Context` as it is: the fast-travel flags, the area map released, no cinema player, a pawn, and the
location's climate.
- **Gate open:** the clock runs and our labels are asserted.
- **Gate closing** (story lock, dungeon or interior without a climate, cinema):
  1. Stop the clock.
  2. Give the game its own sky back. Call `A0001-WORLD_SkySetting_C::OnSetChapterProgress(GetChapterProgress())`, which
     re-runs the game's own selection. Or use the label recorded at gate-open with `SwitchStreamingVolume(volume, label
     or "", Seamless)`.
  3. Put back every TimeSet label we changed: record it before; no area script is called.
  4. Write back exactly any value the bridge had written, as the weather core does now.

  A sky that was unloaded and loaded again holds its authored values by construction.
- **Story-set skies stay the game's.**
  - While the gate is closed, every game call to `SwitchStreamingVolume` (level script, type-241 actions,
    cutscenes) stands as is: we never write.
  - While the gate is open and the game switches a sky itself (`OnSetChapterProgress` after a quest step, a cutscene's
    switch), record that as the new vanilla label.
  - If it is a story sky (any `_NoLit`, `Before_`, `Zax`, `Island`, `GOLDS`, ...), stand down at once.
- **Cutscenes.** Most cutscenes switch nothing and rely on the sky that is loaded: 77 Junon cutscenes were made for
  `JunonSky_Sunset`. A story scene started from free roam while it is our night would play at night.
  - The context sees a cinema within 0.5 s. That is too late to hide a set switch.
  - Two options: keep the vanilla label **preloaded** (`Preload`) whenever ours differs, so the restore is an instant
    `SwitchToPreloaded`; or restore on the first frame through a pre-hook on the game's cinema start.
  - This is the main item for the probe, and the memory cost of the first option is measured there.
- **When the gate opens again,** the clock should take up the game's time at that moment: the label then loaded, Day
  in most chapters. The cycle then carries on from the story's time instead of jumping back. Optionally, jump to the
  stored time at the next loading screen or rest.
- **Save and load.** Nothing goes into the save. The level script picks the vanilla sky again on load (inferred). The
  mod then re-asserts its time after the existing 5 s arrival hold. If possible, do it under the loading screen (no
  pawn), as the weather preloads. The clock is kept in the mod's own settings file.
- **Weather on top.** The time of day supplies the base values; the weather scales them (sun x scale, exposure +
  offset, fog x scale, tint blend). The core records the "game's own" value of each object when it first touches it.
  A bridge write must therefore go through the core: a new channel or base override. A direct write would make the
  weather's restore put back our values. `SkyTexture()` already has Morning, Sunset and Night choices for overcast and
  storm. Lightning, rainbows (day only) and morning mist (already keyed to `sky_time == "Morning"`) gain real triggers.
- **Region gaps.** Use the nearest real set:
  - Junon: Day and Sunset real; night by (a) on the Sunset set, or Junon holds Sunset through the night window.
  - Mount: no Morning; use Day with the morning LUT (`1000-EASTC_morning_HDR`) through the bridge PPV.
  - SouthSea: night = `MountSky_NIght`, as Chapter 8 does.
  - Sea: leave vanilla, or (a) only.
  - Towns without night TimeSets (Junon village, Costa, Gongaga, present-day Nibelheim): hold Sunset inside the town,
    or accept day boxes. Kalm, Corel village, the desert and Cosmo have real night sets.
- **The issue's Proton constraint.** Issue #890 asks for no `ExecuteInGameThread` and no ProcessEvent callbacks. The
  released weather helper already runs its engine work in a ProcessEvent callback (`BlueprintModifyCamera`). A
  day/night part inside the same helper inherits that. The owner decides.

## 6. First probe in the game (proposal)

Use a Grasslands free-roam save (Bill's Ranch). The helper's dev commands do the calls at the safe point. Record OBS at
10 fps and save at the start of each test.

1. **Read only.**
   - For every `EndStreamingSwitchVolume`, log `VolumeLabel`, `AreaSwitchLabel`, `NoneSwitchLabel`, the progress
     fields and the `SwitchLevelSets` labels. Also `GetChapterProgress()` and the loaded sky and TimeSet level names.
   - Dump bytes 0x360-0x398 of `Sky_Grass` and `1200-StrmSwitchVolume_TimeSet`, to find where the current label is
     held.
   - Pass: the labels match section 2, and the VolumeLabel to pass to `UEndWorldAPI` is known.
2. **Switch.**
   - `SwitchStreamingVolume(<Sky_Grass>, GrassSky_Night, Seamless)`. Log the time to the new level and the frame
     times; take settled frames.
   - Then `GrassSky_Sunset` with `Preload`, and later `SwitchToPreloaded`. Measure the swap frame and VRAM with one
     and with two sets loaded.
   - Pass: the night shows moonlight, the night LUT and the night sky, with no frame over 100 ms at the swap.
3. **Restore.**
   - Call `OnSetChapterProgress(GetChapterProgress())` on `A0001-WORLD_SkySetting_C`, and separately
     `SwitchStreamingVolume(..., "")`.
   - Pass: `GrassSky_Day` is loaded again and the sun, PP and fog values equal those read before the test.
4. **TimeSet.**
   - Switch the GRASA TimeSet volume to its Night label. Check whether `1200-GRASA_Sound_Night` loads and the area
     exposure boxes go.
   - In Kalm, switch the sky and `1100-KALMT_TimeSet_Night`. Check whether `1110-KALMT_Light_Night` lamps appear.
5. **Bridge feasibility.**
   - On GrassSky_Day, turn the sun 5 degrees a second for 30 s (`K2_SetWorldRotation` on the light component). Watch
     the shadows, artefacts and cost.
   - Turn the base fog component's yaw: does the panorama turn?
   - Spawn an unbound PPV with `1000-EASTC_night_HDR` and raise its `BlendWeight` from 0 to 1: does the LUT blend?
6. **Gate.**
   - With Night forced: start a story scene from free roam, enter a dungeon, then an interior. Time how long the
     vanilla sky takes to return and look at the first frames of the scene.
   - Save and reload at night. Fast travel within a region and to another region.
   - Repeat with weather Rain forced, to check the weather's rescan and exact restore over a sky switch.

**Go/no-go:**
- (b) is proven by steps 2-3.
- (c) needs step 5's LUT blend.
- The bridge also needs either the panorama rotation, or the owner accepting a sun that holds its authored direction.
- The cutscene restore (step 6) must show no wrong-time frames in story scenes, or the vanilla set stays preloaded.

## 7. Risks

- **The re-assert fight.** The game's own level script reapplies the vanilla sky on progress changes and loads. We
  must not loop against it: re-assert at most once per change, and never while the gate is closed.
- **Story scenes started from free roam** may show our time for the first moments. See the preload mitigation.
- **Memory:** two preloaded 16k HDR skies at full quality. Measure before deciding to keep the vanilla sky preloaded.
- **Missing sets** (Junon night/morning, Mount morning, sea, several towns): faked or held times look less native.
- **Sun rotation** (Stationary light, painted sun, shadows) is untested.
- **Unknown native state:** the current label is not reflected, so "what the game wanted" is either recorded or
  recomputed via `OnSetChapterProgress`.
- **Area level scripts** may do more in `OnSetChapterProgress` than TimeSets: never call them; record and restore the
  labels instead.
- **Towns at night keep their daytime crowds:** NPCs are story-placed.
- **The "inn rest changes the time" assumption** in the current code comments has no data behind it.

## Probe 3 results (2026-12-12, Steam 1.005, in the game)

Evidence, kept locally (frames `00`-`09`, probe and helper logs, the
`p2_dn_*.lua` scripts). Save: library 092db5b31ae4 (Kalm Outskirts), then fast travel to Bill's Ranch. Low sky quality.
Weather forced clear, later switched off; the Weather Foliage pak was not installed (the helper logged the new
"pak is not installed" path and hooked nothing).

- **Chapter progress:** `UEndDataBaseDataBaseAPI::GetChapterProgress()` (`/Script/EndDataBase`), 12010 on this save.
  The sky script is `0001-WORLD_SkySetting_C_1` in `0001-WORLD_SkySetting`.
- **Switching works:** `UEndWorldAPI::SwitchStreamingVolume(FName("Sky_Grass"), FName("GrassSky_Night"), Seamless)`
  returns at once; the new set is loaded within about 3 s. Sky volume labels: `Sky_Grass`, `Sky_Junon`, `Sky_Mount`,
  `Sky_Nibel`, `Sky_SouthSea`, `Sky_Island`, ... (each with its default as `NoneSwitchLabel`). Area lighting volumes
  seen: `1200_TimeSet` (GRASA; Morning/Sunset/Night), `1200_TimeSet_Far` (Sunset only), `Kalm_TimeSet`
  (Morning/Sunset/Night), `1220-SWAMP` (Sunset only). `1100-MIDGA_TimeSet_Day` has no switch volume.
- **The sky alone is not enough.** With only `GrassSky_Night` the frame was pure white (the day area lighting's
  exposure boxes over a 0.5 lux moon). Switching `1200_TimeSet` (and `Kalm_TimeSet`) to Night as well gave a proper
  night at Bill's Ranch (frame 06: dark, blue, moon shadows). In the Kalm-outskirts canyon (`1100-MIDGA`, no night
  lighting) the sky stayed blown out (frames 03-05), the same with the weather switched off: areas without a night
  set need our own exposure correction, or no night.
- **Preload, then SwitchToPreloaded:** Sunset and Morning swapped in with no hitch at the swap; the preload cost one
  86 ms and one 167 ms frame. A plain switch back cost one 198-247 ms frame.
- **Fast travel keeps our set** (night held from the canyon to Bill's Ranch): the game does not reapply its sky on a
  fast-travel load at this progress.
- **Restore:** `OnSetChapterProgress(GetChapterProgress())` on the sky script brought `GrassSky_Day` back (3 ms call,
  one 247 ms frame), but left the area lighting on Morning. `SwitchStreamingVolume(<area volume>, None, Seamless)`
  brought `1200-GRASA_TimeSet_Day` back. So a restore needs both: the sky script, and every area volume we changed
  back to its default label.
- **Probe pitfall:** calling a function an object doesn't have stops the Lua script; `pcall` does not catch it. Check
  the UFunction exists first.

## Helper game tests (2026-12-12, Steam 1.005, chapter 12 save)

What the day/night part of the helper (`native/src/daynight.hpp`) found in the game, and what it does about it.

- **The set a volume shows is not reflected.** It sits in the volume's native part: on Steam 1.005 +0x37C (an FName
  index; 0 is the default) and the set last asked for at +0x374. The helper finds both itself on its first swap:
  the word that is 0 before the preload, still 0 after it and the new label after the swap; and the word that is the
  new label after the preload. No offset table. Level visibility cannot stand in for it: a preloaded set's levels
  already read as visible, and the swamp's Sunset set shares levels with its default.
- **Preload then SwitchToPreloaded** swaps the sky and the area lighting together in one frame (Bill's Ranch:
  Morning, Day, Sunset, Night). Preloading the default (`None`) is ignored, so going back to Day is a plain switch.
- **Two Corel volumes (2200-TimeSet2, 2200-TimeSet3) take no switch.** They name the same sets as 2200-TimeSet.
  After a swap that does not show within 3 s the helper tries one plain switch, then leaves the volume a minute.
- **A volume the player is not in keeps showing its set** until the player is back in it, then takes the set asked
  for. The Grasslands sky asked back to its default from Corel came back in day on return. So a restore counts as
  done once the asked-for word reads the default.
- **Some places burn white at night.** Areas with their own lighting and no night version (the swamp's and the
  Mythril Mine's, by the Abandoned Dock) stay in at night; inside their post-process boxes a night sky turns the
  screen white. Not caused by those boxes' settings (switched off, still white), nor by the weather (off, still
  white). Sunset there looks right. The helper reads the boxes of every lighting level from an area that no night
  set covers, in any phase, and gives sunset instead of night while the player is inside one (and 20 s after).
- **Fast travel.** The arrival used to show the game's daylight for 3 s, then our time. Now our sets stay through
  the loading screen; night goes to sunset then (the arrival may be inside a white-at-night place, which showed
  white from the first frame). A trip inside a region at sunset, morning or day arrives unchanged; night comes back
  about 6 s after an arrival where it can.
- **After a fast travel the game's sky is read late** (the old region's sky for about 2 s), so the helper waits 2 s
  after free roam starts and uses only the game's own current sky to pick the region.
- **Hitches.** The swap frame itself is clean; streaming the old set out costs one 150 to 250 ms frame a few seconds
  later, as with the game's own changes. With a 48-minute day that is four changes an in-game day.

## Gradual blending: game tests (2026-12-12, later; Steam 1.005, Low sets, Bill's Ranch, chapter 12)

The owner asked for a gradual cycle (morning, afternoon, evening, night, dawn), about an hour for a whole day. The
helper now moves the set on screen toward the next set's look between the sets' holds and swaps the next set in when
the screen already looks close to it. Means below are the frame's mean colour (R/G/B) over the ground and over the sky.

What can be moved, and what cannot:

- **Works:** the sun's intensity, colour temperature and direction; the sky PPV's ExposureBias; the fog's sky bias.
  The sky sun is Stationary and ignores a rotation until `SetMobility(2)` (Movable); after that it turns and the
  shadows follow. Movable cost nothing we could measure (29.55 against 29.44 fps, GPU-bound in both).
- **Works but not useful:** the shown PPV's `ColorCorrectionLookUpTable` (a 3D LUT per set: morning, day, sunset,
  night). It can be written, but only the LUT of a set that is shown or preloaded is resident, and laying the sunset
  LUT on the day set did not make it look like sunset (most of a set's colour is its baked light and sky light).
- **Ignored by this game's post-process:** SceneColorTint (written and read back, no change), WhiteTemp and ColorGain.
  A second, spawned unbound PPV is ignored altogether (exposure and LUT alike).
- **Touching the light while the context reads "menu locked" can stop a load**: one load stayed on its loading screen
  after the sun was turned during it. The helper now waits for control (and 2 s) before it changes anything.

Why values from the sky data are not enough: each set's look is mostly baked light that no value reaches. With the same
sun, exposure and bias the sunset set is still far warmer than the day set. Dressing a set in the next set's values
from the data went wrong at both night ends: the sunset set at the night set's exposure burned white (255/255/255),
and the night set at the morning set's exposure stayed dark under a sun that threw black shadows (the night set has
almost no sky light). Those ends are now matched on screen instead (`ev_end`, `sky_end`, `lux_end` in daynight.hpp),
and the night-to-morning swap happens at the **start** of dawn, with the morning set dressed as night and easing to its
own look (`early`).

The four transitions as they now stand (60-minute day; Bill's Ranch, clear weather):

| Transition | Blend on | Before the swap | After the swap | Notes |
| --- | --- | --- | --- | --- |
| Day → Sunset (14.5–18.0 h) | day set | 92/81/71 | 101/68/49 | brightness matches; a colour step to orange at the swap |
| Sunset → Night (18.75–21.5 h) | sunset set | 37/25/19 | 23/32/36 | luminance matches (about 29 both); hue goes orange to blue |
| Night → Morning (3.5–6.0 h) | morning set, swapped at 3.5 h | night 23/32/36 | 24/29/31, then 30/35/37, 44/48/48, 74/72/69, 106/95/84 | no step at 6.0 h; the moon's shadows go at the swap |
| Morning → Day (7.0–10.5 h) | morning set | 121/107/94 | 133/121/102 | small step |

The area's own exposure boxes (local PPVs) are left alone between day sets (the next set brings boxes of its own) and
follow the sky's exposure only on the way to or from night, as the night set has none.

Weather over time of day: rain, a thunderstorm and a sandstorm were forced at night, at dawn, in the afternoon, at
sunset and at dusk. All play. At night the clouds take the moonlight, the night set's only direct light, and a storm
night went to 10/19/26 against the clear night's 23/32/36 (the weather's own exposure cut was little of it). The
exposure now rises by up to 1.5 stops at night by the share of the sun the weather takes: a storm night is 14/26/31.

A continuous 8-minute day ran all four swaps with no refused or stuck swap. The helper's own cost stayed about
0.2 ms a frame; the frame hitches of 100–360 ms at the swaps are the game streaming the next set, as with the stepped
version. The settings rows (day and night, length of a day, time of day now) change from the keyboard and the pad, and
a held time of day applies when the window closes.

Not rechecked with the blend: the Corel desert (no night set: the plan skips it), Junon, the mountains and the
southern sea; a cutscene's restore of the sun's mobility and rotation.

## Sun colour, and the regions (2026-12-12, evening; Steam 1.005, Low sets)

The renderer ignores the post-process colour knobs (`SceneColorTint`, `WhiteTemp`, `ColorGain`; a spawned PPV too),
and the world has no `SkyLightComponent`: the ambient light is baked into each set. What does colour the scene is the
sun's `LightColor` (`SetLightColor`, sRGB), visible wherever the sun is strong, and, a little, the fog's albedo on the
sky. The two colour steps of the table above were closed with those:

- **Afternoon into evening.** The day set's sun ends at 100,000 lux, low and deep orange (255, 110, 45), exposure
  +0.7 (the data's +1.7 overexposed Junon, where no area box holds the exposure) and the sky at the scene's brightness
  (+0.7; the data's -2 left Junon's sky a flat grey band). Bill's Ranch at the end: 107/83/70 against the evening
  set's 101/68/49, with orange-lit ground under the trees as the evening set has.
- **Evening into night.** The evening set ends at -3.2 stops with a 30,000 lux blue moon (80, 130, 255): 29/23/25,
  greyer and bluer, against the night set's 26/34/36 (was 37/25/19, orange).
- **Fog colour.** A small effect: the evening end's fog x(1.12, 0.9, 0.72) (stronger turned Junon's bright sky pink),
  the night end's x(0.45, 0.75, 1.15).

Regions, a frame at each of 13.0, 16.25, 17.95, 18.05, 20.1, 21.45, 21.55, 1.0, 4.75, 6.05, 8.75 and 10.55 h:

- **Junon** (tower 5 deck, save 9eb62093de31) has Day and Sunset sets only. Before: the plan held the sunset set
  from 18:00 to 6:00 and the night looked like a pale day. Now a region with a sunset set and no night set gets a
  night: the sunset set dressed as night, with the grasslands' night values standing in for the sun's direction and
  temperature, and the dawn swaps the day set in early as night-dressed (as with the morning set). Junon night 37/30/33,
  dawn 29/38/50 → 37/48/63 → 67/83/101 → day 91/106/121, no step.
- **Gongaga village** (save b6157247cbb9, South Sea sets, no night set): the village keeps its own exposure, and the
  30,000 lux stand-in moon made the night brighter than the evening (71/73/75). A region without a night set now gets
  at most a 5,000 lux moon (`dn_moon`): night 51/51/52, dark and blue with the village lamps.
- **Cosmo Canyon village** (save 824fdb645d40): its area lighting volume is for the day only, so the existing rule
  ("no night over CSMOA_TimeSet_Around_Day's day lighting") holds it at the evening set through the night. Unchanged.
- The Corel desert was not reached (the library's Corel save loads at Rent-a-Bird, under the grasslands sky).

Photo mode with the photo-weather override removed: heavy rain at dusk and at midday shows in photo mode
("photo: game paused; the weather holds still") and carries on after it closes.

Not checked: a cutscene's restore of the sun's colour, mobility and rotation.

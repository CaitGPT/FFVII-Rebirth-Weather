# Weather: offline research (2026-12-11)

Everything here comes from the game's files (vanilla DataObject exports, the
Epic 1.005 IoStore read with CUE4Parse and our `.usmap`, and the UE4SS header dump). Sections 1 to 5 were written
before anything was checked in the game.

Sources: our exports of the game's data tables, a list of the game's audio files, the UE4SS header dump, and asset
dumps of the sky maps, rain systems and sounds (kept outside the repository: they hold game data).

Sections 6 to 13 add what the probes and the first builds showed in the game, in order, on the Epic version. Later results are in
[HOW-IT-WORKS.md](HOW-IT-WORKS.md) and [HOW-WE-BUILT-IT.md](HOW-WE-BUILT-IT.md).

## 1. How the open world's sky is chosen

- The world's sky and lighting are streaming sublevels under
  `/Game/Level/Game/Field/0001-WORLD/Layout/Lighting/<Region>/0001-WORLD_<Region>Sky_<Time>`
  (with `Low` and `Low2` copies for lower quality settings).
- They are switched by the level script `0001-WORLD_SkySetting_C` (map `0001-WORLD_SkySetting`). It holds one
  `AEndStreamingSwitchVolume` per region (`Sky_Grass`, `Sky_Junon`, `Sky_Mount`, `Sky_Nibel`, `Sky_SouthSea`,
  `Sky_Island`, `Sky_Sea`, `Sky_Gilgamesh`, ...). Every volume has the area label `WorldSky`.
- `AEndStreamingSwitchVolume::SwitchStreamingVolume(FName label, EEndStreamingSwitchType type, bool NoErrMsg)` is a
  reflected function. Each volume's `SwitchLevelSets` maps a label to its levels. Default labels (`NoneSwitchLabel`):
  Grass `GrassSky_Day`, Junon `JunonSky_Day`, Mount and Nibel `MountSky_Day`, SouthSea `SouthSeaSky_Day`,
  Island `IslandSky_Day`, Sea `0001-WORLD_WestSky_Day`.
- Labels in the map (its name table): `GrassSky_Day/Morning/Sunset/Night(_NoLit)`, `JunonSky_Day/Sunset(_NoLit)`,
  `MountSky_Day/Morning/Sunset/Night/Cave`, `SouthSeaSky_Day/Morning/Sunset/Night`, `IslandSky_Day/DayMaze/DayStorm/
  DayStormAerith1st/Sunset`, `CosmoSky_Sunset`, `ZaxSky_Night`, and others. **No cloudy, rain or storm label exists for
  the open-world regions.** `IslandSky_DayStorm` is the Temple of the Ancients island only.
- The level script reacts to story flags (`OnSetStoryFlag`, `OnSetChapterProgress`), e.g.
  `stfStory3110_TEMPL_IslandSky_DayStorm`, set by `Action` rows of type 202.
- Leftover weather skies that no label uses: `0001-WORLD_GrassSky_DayCloud4_Low2` (Low2 only),
  `0001-WORLD_MountSky_Cloudy_Low` (Low only), `0001-WORLD_ZaxSky_DayRain` (Zack's Midgar rain).
- `TimeSet_*` maps are per-field lighting sets (towns, dungeons). `TimeSet_Cloudy` is only the menu backdrops
  (`0000-COMON_Layout_00x-Menu*`), `TimeSet_NightRain` only Nibelheim's flashback, `TimeSet_Storm` only the Temple.
  None of them is an open-world weather state.

**Consequence:** switching skies would fight the story's own sky switching (and a day/night mod). Weather should be
a layer on top of whatever sky is loaded: read the active sky's values, scale them, and put them back.

## 2. What a sky sublevel contains (Grass day)

`0001-WORLD_GrassSky_Day`: one `DirectionalLight`, one unbound `PostProcessVolume`, 106 `ExponentialHeightFog`
actors, one `EndEnvironmentAccessorActor`, one reflection capture. No SkyLight or sky sphere.

- The sky itself is drawn by the game's modified `UExponentialHeightFogComponent`: `Environment.Texture`
  (`T_GrassSky_Cloud`, exposure bias 11), plus `ContextA` (albedo, `DensityBasis` 5e-5, `DensityFalloff`),
  `Region.Radius` (10 km local fogs), `Light.Modulator`, `DistantViewEnvironment` (a baked cube). The component has
  **no reflected setters**: properties can be written, but the change needs a render-state refresh
  (for example `SetVisibility(false)` then `true`). Unproven.
- `DirectionalLightComponent`: Intensity 70,000, temperature on. `ULightComponent::SetIntensity` /
  `SetLightColor` are reflected.
- `PostProcessVolume.Settings`: manual exposure, `ExposureBias` -13.7, LUT `0001_Default_day`. Unbound volume
  settings are read every frame, so writes should show at once. Unproven.
- The unused `GrassSky_DayCloud4_Low2` is the game's own overcast draft: sun 10,000 (one seventh), `ExposureBias`
  -13.0, fog albedo slightly greyer, falloff 5e-6, a different sky texture. These are starting numbers for
  "Overcast".
- Cloudy and rain sky textures that exist: `T_GrassSky_Day-Cloud1`, `T_GrassSky_Day-Cloud3`, `T_GrassSky_Cloud`,
  `T_MountSky_Cloudy`, `T_MidgrSky_DayRain_1040_3010_4160`, `T_MidgrSky_DayRain_4050_5010_5030` (Low copies too).

## 3. Rain

- **Nibel's rain switch** (`2660-NIBLM`): a placed point actor `obl2660_Point_Effect_Rain` (ObjectLayout) with
  attributes `scg2660_Effect_Rain_Off` / `scg2660_Effect_Rain`. The `scg2660_Effect_Rain` state has
  `LoopEffect = FX_2660-NIBLM_Rain_01`; `_Off`/`_On` flip on the cutscene triggers `trg2660_Cut_RainStart` /
  `trg2660_Cut_RainEnd`. The sound is a `PointSound` row `pts2660_Rain` (`Mp2660_NIBLM_Rain_01`, story flag
  `stf2660_SE_Rain`, on the same object). It only works where that actor is placed, so it can't be reused in other
  fields as is; it shows the pattern (a looped effect on a point) that we reproduce at runtime.
- **The effect:** `FX_2660-NIBLM_Rain_01` and `FX_2610-NIBLT_Rain_01` are **Niagara systems**, one GPU emitter
  each, local space, fixed bounds of ±3 m, 20,000 particles preallocated, drawing the static mesh
  `FX_0000-COMON_Rain_01` (the "field rain effect" in the issue is that streak mesh, not an effect). A local-space
  effect with small fixed bounds is built to follow a point, so attaching it to the camera is the natural use.
- `FX_EV_COMON_1030_Field_Rain_01` (cutscene) is a larger system: two GPU rain emitters plus a fog emitter with
  `EndNDIVolumetricFogProbe` data interfaces. A second candidate for heavy rain.
- Spawning: `UNiagaraFunctionLibrary::SpawnSystemAttached` / `SpawnSystemAtLocation` are reflected (call on the
  library's default object from Lua). The game's `UFXSystemComponent` has `SetFloatParameter`, `SetEmitterEnable`,
  `ReleaseToPool`.
- **Sound:** `Mp2660_NIBLM_Rain_01` and `Fd2610_Rain` are `SQEXSEADSound`. `SQEXSEAD` exposes
  `SpawnSoundAttached`, `SpawnSound2D` and the `ByName` variants. Natural Chatter found that SEAD replays of one bank
  made no sound, so this needs its own check.
- Material `RMI_Particle_Lit_Rain_Visibility_Depth` exists: the rain may already fade by scene depth. It does not
  stop rain under a roof.

## 4. Other weather pieces

- Sandstorm: `scg2200_Effect_WorldStory_Sandstorm` on object `obl2200_Effect_WorldStory_Sandstorm` (Corel, story),
  effect `FX_2200-CORLA_SandStorm_01`.
- Fog: `scg2660_Effect_MakoFog1/2` (`FX_2660-NIBLM_MakoFog_Gimmick_01/02`); the height fogs' `DensityBasis`.
- Wet materials and outfits: not looked at further. The wet outfits are separate character models
  (`PC0000_22_Cloud_StandardWet`), so swapping them means a costume change. Leave out of the first version.

## 5. Threading and Proton

Released mods (Natural Chatter, Battle Meters, ...) reach the game thread through `game_thread_gate.lua`: no
`ExecuteInGameThread` while the mod loads, the first call from a `PlayerController:ClientRestart` post-hook. Weather
fits that: a slow `LoopAsync` (1-2 s) decides, and one batched game-thread call applies a change. Nothing per frame:
Niagara and the light/fog values do the visual work. No native part should be needed.

## 6. Probe 1 in the game (2026-12-11, Epic 1.005)

A dev-only Lua probe (never shipped), commands written to a file. Grasslands: Bill's Ranch and
the Kalm Outskirts Tower deck.

| Test | Result |
| --- | --- |
| Rain on the camera manager's root | Spawns, draws nothing (the camera manager actor is hidden) |
| Rain on the player pawn's root | Draws. `FX_2660-NIBLM_Rain_01` light; `FX_2610-NIBLT_Rain_01` denser, splashes; `FX_EV_COMON_1030_Field_Rain_01` long streaks plus haze. Reaches well past the ±3 m fixed bounds. Falls under roofs (GPU particles, no collision) |
| Rain sound, `SQEXSEADStatics` | Audible: OBS game-audio median -39.6 dB quiet, -31.8 `Mp2660_NIBLM_Rain_01` 2D, -33.5 `Fd2610_Rain` 2D, -27.9 Mp2660 attached to the pawn (music off for the test) |
| Overcast: sun `SetIntensity` 70,000 -> 10,000, exposure -13.7 -> -13.0 | Hard shadows gone at once; no refresh needed |
| Sky: fog `Environment.Texture` -> `T_GrassSky_Day-Cloud3`, then `SetVisibility` off/on | Sky greyed on all 106 sky fogs |
| Fog `ContextA.DensityBasis` x5 / x20, same refresh | Slight haze / heavy mist; 2-5 ms for 106 components |
| Restore | Sun, exposure, density and texture back exactly |
| Shelter: `LineTraceSingle` 30 m up from the camera | Hit the tower floor 9.8 m above; 1 ms |
| Cost, 60 s on vs 60 s off, same spot | 30 fps both (capped), no stalls over 50 ms, GPU 96.2% vs 95.2%, VRAM +54 MB |

Loading assets:

- UE4SS 3.0.1 `LoadAsset` returns an invalid object for all of these. They are not in the cooked asset registry.
  `KismetSystemLibrary.LoadAsset_Blocking` needs a soft object parameter, which UE4SS 3.0.1 cannot pass.
- `AssetRegistryHelpers.GetAsset` does load them, given an `FAssetData` built by hand (ObjectPath, PackageName,
  PackagePath, AssetName, AssetClass). A Niagara system took 3-6 ms and a sky texture 56-215 ms.
- One such load, from an `ExecuteInGameThread` callback, crashed the game with an access violation. That matches what
  the Junon Colosseum mod found: this game runs those callbacks on worker threads too, and engine loads there crash.
- The same loads ran without trouble inside a `PlayerController:ClientRestart` post-hook, which runs on the game
  thread (four reloads, 400-700 ms for the whole apply).
- Nothing holds a loaded asset that is not in use: it was garbage-collected within about a minute.

## 7. Probe 2 in the game (2026-12-11, Epic 1.005, Kalm Outskirts Tower, five launches)

Native helper `WeatherNative` 0.1.0 plus the dev probe.

| Test | Result |
| --- | --- |
| Game-thread check by pattern | Found on every launch ("loader thread slot found by pattern"). |
| Safe point | `ReceiveTick` alone never matched in the open world; the camera's `BlueprintModifyCamera` fires every frame and serves loads (about 30 a second). |
| Native loads (19 assets: wet packs, strike curves, thunder, wind assets and sound, bolt material, Plane, bolt FX, rain, splashes, rain sound, storm and overcast skies) | All 19 loaded and stayed resident (root set); no crash. 70-480 ms each on the game thread: load behind loading screens or in small steps. |
| `ExecuteInGameThread` | Usually lands on a worker thread here: commands needed 8 to 126 re-queues before `WeatherNativeOnGameThread()` was true; the flash loop got 391 game-thread ticks and 524 worker ticks. Never touch the engine from it without that check. |
| Wet outfits (`SetMaterialPack`) | Work on Cloud, Barret, Tifa and Yuffie (AI members included); Aerith, Red XIII, Cait Sith have no pack. Subtle: darker hair, sheen on skin and leather. `ResetMaterialPack` restores. |
| Post-process wetness | Writes land (`bOverride_` flags too, read back); no visible change on the open-world ground, as the research expected. |
| Storm sky (`T_IslandSky_Reunion` on the 106 sky fogs, sun /6, exposure -13, fog x4) | The strongest look so far: dark storm sky, flat light; with cutscene rain and splashes on Cloud and the rain loop. Restores exactly. |
| Lightning flash (exposure +2.5 and sun x4 on the `LT_Level_Thnder_B` curve, with `Mp2350_Ghost_Thunder_01`) | Strikes at exactly the curve's times (OBS: brightness 117 to 190 at +4.0, +11.1, +28.0 s); thunder rises 7-13 dB with each. Lua-driven updates step at ~12 fps: do it natively per frame. |
| Bolt cards (Plane + `M_Thunder_01A`, ~110 m, 500 m out) | Render with the right shape, but dark: the glow comes from the game's per-primitive "contexts" set by `UEndManualEmissiveColorComponent`, not a material parameter. Next: drive that natively. This game's `SetMaterial` is `(element, layer, material)`. |
| 3D bolt (`FX_EV_COMON_1030_Thunder_01`, scale 1/10/40) | Renders branching white lightning in daylight, one-shot, gone in ~5 s. |
| Storm wind (Bonamik box modifier `WindAsset` Lv2 to Lv5) | Write lands; hair and cloth motion not confirmed at the frame sizes checked. |

Three freezes, cause found: Lua called `Stop()` on a spawned 2D sound component that had already been garbage-collected
(nothing referenced it), and the wind restore wrote back the level's Lv2 wind asset after it had been collected once
swapped out (read back as `None.None`). UE4SS errors (such as a wrong parameter count) also end the whole Lua call
without reaching `pcall`. Rules for the build: the native side owns every spawned or swapped-out object (root set or
held references), checks validity before each call, and does all engine work at its safe point.

## 8. Weather Foliage go/no-go (2026-12-11, Epic 1.005, Bill's Ranch, one launch)

Test build C: all 700
MassiveEnvironment base-pass and prepass mesh shaders disassembled to DXIL, given a height-scaled sine offset on
`View.EnvironmentTime`, reassembled, validated and signed with the Windows SDK's DXC, and the global shader archive
rebuilt and packed as a v11 pak in `~mods` (SHA-256 6c659ef1...).

- **Mechanism GO, look FAIL.** The game started and ran with the patched shaders, with no crash or shader error, so
  the route works. But the look failed (the owner, watching the clip, compared it to an earthquake): the whole
  barn swayed, the ground and the rocks on it swayed, a thin tree swayed as much as the barn, everything moved at one
  rate, and the 3D backdrop of the main menu swayed too. The first report here called it a pass; it was only a pass
  for loading. Build D must move proven vegetation only (fail closed), bend by each plant's own stiffness, and leave
  menus still.
- Not checked: pause behaviour (the main menu shows its own scene), cost on the GPU, shader compile hitch on the first
  start, Steam (archive is byte-identical), A and B builds (not needed).
- The pak holds the game's own archive: never published. Players build it from their own install (hash check, fail
  closed per shader; now `WeatherFoliageBuilder.exe`, see `builder/README.md`).

## 9. Weather core and build D in the game (2026-12-11, Epic 1.005, Nibelheim post-game save, two launches)

Weather Native 0.2.0 (`native/src/weather.hpp`, `reflect.hpp`), driven by the dev probe.

- **Launch 1 bug:** UE4SS's `FWeakObjectPtr` reads as gone for objects the game never tracked weakly (the sky fogs,
  the camera manager), so the core rescanned the sky every frame (400-600 ms each; the game crawled). Stopped with
  Clear; nothing had been written. Fix: `R::Ref` keeps a copy of the object header and checks the object table
  (`GetObjectItem` on the copy, `UObjectArray::IsValid`, same object). The scan is now limited to once every 2 s.
- **Storm front (launch 2):** storm sky on all 192 sky fogs, sun to 1/6, exposure +0.7, fog x4, wetness, over 40 s:
  smooth, no hitches after the first scan. Rain sound and splashes started attached to Cloud.
  The rain effect did not start (it shared the key "rain" with the sound; fixed after the test, untested).
- **Lightning:** Ghost Square curve sampled every frame: each strike rises and fades over ~1.4 s with no steps
  (OBS brightness 180 to 99), peak 0.99, thunder at +1.5 s.
- **Clear and exact restore:** sounds faded and were stopped and destroyed with no freeze (the probe 2 freezes
  are gone), effects deactivated, sky textures put back, then every value written back: the scene matches the
  frame before the test.
- **Wet outfits: fault.** The game's wet packs show orange ember-like specks on Barret's and Cloud's outfits; they
  vanish when the packs are reset, and the post-process wetness does not cause them. Wet
  outfits stay out until fixed. Cause (offline research, not yet confirmed in the game): not
  embers. The packs only switch to the `_Wetness_` parent and add a `Wetness` mask; the wet base pass writes an
  unfiltered "water film" normal, and screen-space reflections use it with roughness 0, so stray mirror rays pick up
  unrelated screen pixels. Barret's pack is from the Mythril Mine swim, not a fire scene.
  Game test (2026-12-11, Nibelheim): the orange is **Red XIII's tail flame** (the owner spotted it): the specks sit beside
  the flame and stay with `r.SSR.Quality 0`, so the wet film catches the flame's light as well as its reflection. The
  head-only pack (`PC0001_10`) leaves Barret's clothes dry and speck-free. The owner liked the effect, so full wet
  outfits stay, on by default.
- **Scan cost:** the first sky scan took 682-863 ms (192 fogs): a visible hitch. To fix: scan in slices over several
  frames, or at loading screens only.
- **Build D (plants-only shader pak):** nothing that must stay still moved (buildings, ground, the menu not checked),
  but the Nibelheim tree moved no more than in the game's own (temporal variation 0.86 vs 0.87): D has no visible
  effect here, as its research predicted (no baked clip on these trees).

## 10. Weather director in the game (2026-12-11, Epic 1.005; Bill's Ranch, Nibelheim)

Weather Native 0.3.0 (`context.hpp`, `director.hpp`).

- **Free-roam gate and location work:** `free=1 loc=1200-GRASA` at the ranch, `2600-NIBLA` at Nibelheim; the story
  flags read through `IsStoryFlag`. While loading the game first reports `0001-WORLD` and the ocean for ~3 s: the
  director now waits for the location to hold 2 s. Story-lock and region-change cases not yet tested.
- **Sky scan:** 5-14 ms with `GetAllActorsOfClass` (was 680-860 ms with `FindAllOf`). Sky read from the fog's level:
  `0001-WORLD_GrassSky_Day_Low`, `0001-WORLD_MountSky_Day_Low`. Low-quality sky textures live in `SkyTexture/Low/`.
- **Area exposure boxes:** the TimeSet sublevels' bounded post-process volumes override exposure (15 at the ranch, 102
  at Nibelheim); until they were offset too, exposure changes and lightning stopped at their edges (flash +15%). With
  them: flashes +30% at a distant strike. A positive exposure offset brightens: darker weather now takes a negative one.
- **Looks:** cloudy, rain and thunderstorm read
  well once the sun is low enough to lose hard shadows; mist needed fog x25. The cutscene rain drew a large white
  blade by the camera (dropped; heavy rain stacks the two field rains). The Corel sand wall turned the screen white
  (replaced by the blowing-dust effects); the sandstorm still reads as overcast and needs warm dust colour.
- **Ground:** the Grasslands ground did not look wet at full wetness: the field materials may not use the
  post-process wetness. Open question for "wet ground everywhere".
- **Asset loads:** 50-110 ms each at the safe point (a small hitch per new asset); to move to loading screens.
- **Switch off:** fade, then exact restore (`restored: every value back`).
- **Bugs fixed after the test:** forced weather never refreshed its parts; wet packs not registered by the director.

## 11. Story lock, settings window, Gongaga (2026-12-11)

- **Story lock:** Chapter 9 Gongaga (step 420) reads `off (story lock (fast travel suspended))`: the weather stays the
  game's own there.
- **Settings window (Ctrl+Shift+W):** the game's own choice window with our rows; choosing Rain moved
  it to Often, wrote `settings.txt` and told the helper. Context must be `UEndBattleAPI.GetPartyLeader()` (as Junon
  Colosseum). The window has no Back: Esc opens the game's Main Menu under it; the mod now closes the window when
  the Main Menu appears (untested), and the player closes the menu. The cursor returns to the top row after a change.
- **Sky quality spelling:** `SouthSeaSky_Day_low` (lower case) as well as `_Low`; the check is now case-blind. With
  the wrong guess the helper loaded the 16k high-quality textures: 0.6-1.5 s hitches.
- **Arrival:** the ocean location held 4.6 s at Gongaga; the director now waits 5 s.
- **Gongaga heavy rain** reads well. **Sandstorm:** the fog colour change barely shows; still a pale haze.

## 12. Elements, sand look, plant tagger (2026-12-11, Bill's Ranch)

- **Plant tagger** (native, render thread): hooked R::InitRHI by pattern in 413 ms; tagged 385,083 plant instances at
  Bill's Ranch over 125 uploads, no crash, ground/wall/building textures left alone. Nothing moves yet: the wind slot
  writer is not built.
- **Elements:** the Power finder failed safely (nothing written). The damage-source accessor reads
  `{0, pointer ending 028, 0x740, 1}`; the pointer's first 0x80 bytes, and the pointer + 0x740, are zero. GetPower
  still returns 250. The layout is being read from the exe offline.
- **Sandstorm:** sun 0.35 left hard shadows; with sun 0.15 and the warm tint it reads warmer and dimmer
  but not as dust. Fog now x20 (mist needed x25 to show).

## 13. Elements work, chord toggle, plants still (2026-12-11, Bill's Ranch)

- **Elements:** Power found at row +0x2B8 (row = accessor +8). Forced rain: 608 rows changed
  (Fire x0.8, Thunder x1.2), each write read back through the game's GetPower; one pass costs 14 ms (a hitch at the
  weather change: spread it or run it at a loading screen). Damage in a fight not measured yet.
- **Ctrl+Shift+W** opens and closes the window (owner's idea); the game unpauses. The first press after a load took
  over 3 s to show the window.
- **Plants:** tagger (385k instances) and wind writer (slot written 8,567 times, strength 0.8) both run, but nothing
  moves in 10 fps frame differences. Being diagnosed offline.

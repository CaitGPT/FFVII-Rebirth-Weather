# Weather: design (draft, 2026-12-11)

Goal (owner, 2026-12-11): a dynamic weather system as a AAA open-world game would ship it, built only from FINAL
FANTASY VII REBIRTH's own assets. Weather should look and sound as if the game always had it: fronts that roll in,
rain that builds, storms with lightning and thunder, fog that settles in valleys, each region with its own climate.

Status: the design as drafted on 2026-12-11, kept as a record; [HOW-IT-WORKS.md](HOW-IT-WORKS.md) describes what was
built. Research behind it: [RESEARCH.md](RESEARCH.md) and our offline notes on effects and sounds, wetness and region
skies (not published). Sections marked (research) were written before the region-skies notes were done.

## 0. What the game gives us (offline research, 2026-12-11; not yet tried in the game unless marked)

- **Rain:** three Niagara rains (proven in probe 1), ground splashes `FX_EV_MIDGR_0050_Ground_Splash_01`, puddle
  meshes `Decal_N_WaterPuddle_01A_Wet`. One rain recording only (a 4-channel 9.7 s loop behind `Fd2610_Rain` and
  `Mp2660_NIBLM_Rain_01`, proven audible).
- **Wet look:** the post-process fields `WetnessIntensity`, `WetnessRippleIntensity`, `WetnessTrickleIntensity`
  (with `bOverride_` flags), used by the game's own rainy Mt. Nibel sky. They act only on materials built with the
  `Wetness_` switch: the wet outfit packs (`AEndCharacterBase:SetMaterialPack`) for Cloud, Barret, Tifa, Yuffie
  (and Zack, Sephiroth), about 80 `_Wet` ground materials and some beach stones. No packs for Aerith, Red XIII,
  Cait Sith or alternative outfits. Open-world ground has no wet switch.
- **Lightning:** Ghost Square's storm rig: ~100 m bolt planes (`M_Thunder_01A/B`), glow from the curves
  `LT_Level_Thnder_B/C` through `UEndManualEmissiveColorComponent` (100k-300k, colour 516AFF), spotlights on the
  same curves, and thunder `Mp2350_Ghost_Thunder_01/02` (35 s and 30 s timelines whose strikes match the curves).
  Also 3D cutscene bolts `FX_EV_COMON_1030_Thunder_01..05` and the post-process flash of `FX_EV_NIBLE_0130_Flash_01`.
  Thunder bed: `Sp2610_CutThunder`.
- **Wind:** no foliage wind (trees sway from baked animation). Hair and cloth do follow Bonamik world wind:
  `EndBonamikBoxWorldWindModifyActor` with `Wind_Directional_Lv0..Lv5` (Grasslands uses Lv2, speed 90; Lv5 is a gale,
  2500), or `SQEX_Bonamik_SetWorldWindScale` per character. Wind sounds: `Fd1100_AllWind`, `Sp2500_HighWind`,
  cliff/valley loops. Leaves: regional `FX_*_Leaf_01`.
- **Grading:** no rain or overcast LUT; the game's grey/rain skies use `2610-NIBLT_day_HDR`; post-process
  `ColorSaturation`, `WhiteTemp`, `SceneColorTint` and the custom `LightModifierEnvironmentLight` /
  `LightModifierDirectionalLight` (cutscenes use 0.3-0.5).
- **Regional:** sandstorm `FX_2200-CORLA_SandStorm_01` + `EF2200_SandStorm_01`; fog banks `FX_1360-FERRY_Fog_*`,
  `FX_3120-CAPTL_Fog_Far_01`; petals; rainbow `FX_EV_JUNOE_8090_Rainbow_01` (cutscene).
- **Foliage (research `foliage-wind.md`):** open-world plants are MassiveEnvironment instances drawn by global mesh
  shaders, so material parameters cannot reach them. Their only motion is a baked vertex-animation clip, and only
  ~23 meshes have one (16 trees, 7 bushes and tall grasses); ordinary grass has none. Native options: raise the clip
  speed and reach per mesh (`FMassiveEnvironmentPrimitiveInfo` AnimationSpeedScale / AnimationDecayRatio, filled by a
  CPU function still to find), or speed up the environment clock (`View.EnvironmentTime`). Neither makes plain grass
  move or bend further than its clip. Grass that blows in the wind everywhere needs our own rewrite of those global
  shaders in a pak: a change to what the mod is (no paks so far), for the owner to decide.
  **Owner, 2026-12-11: go.** Plants must move with the wind. Built as an optional part, "Weather Foliage": Weather
  never depends on it (players with Final Foliage or POM Textures, or after a breaking patch, remove it and keep the
  rest), and the native helper feeds it the current wind strength and direction every frame. Step 1 is a go/no-go
  test: one plant shader rebuilt with a plain visible sway, seen in the game. Until it exists, hair and cloth wind
  stays at what the plants can follow. Prefer a route that ships no game files: build the shaders on the player's
  machine from their own copy, or swap them in memory with a check that matches the exact shader and skips on any
  mismatch, so a patch turns it off instead of breaking plants.
- **Missing:** snowfall, hail, ash, heat haze, rain-on-lens, ripple decals, cloud shadows (no light functions),
  a second rain recording. Volumetric clouds (`m_SimpleVolumetricCloud`) are cooked but untested.

## 1. What the player sees

| Weather | Sky and light | Air | Ground and sound |
| --- | --- | --- | --- |
| Clear | the game's own sky, untouched | | |
| Fair | scattered-cloud sky texture where the region has one | | |
| Cloudy | cloudier sky, sun partly dimmed | | wind up a little |
| Overcast | grey sky, sun about 1/7, flat light | light haze | |
| Mist | overcast, low sun | height fog x5 to x20, thicker in low ground | muffled ambience |
| Drizzle | overcast | light rain (Nibelheim rain) | soft rain loop |
| Rain | dark overcast, wetness on | cutscene rain (streaks + haze) | rain loop, ground splashes; party outfits wet |
| Heavy rain | darker, lower exposure, cooler grade | rain layers stacked, fog up | louder loop, wind loop; hair and capes in wind |
| Thunderstorm | darkest | heavy rain, Lv4-5 cloth wind | lightning bolts and flashes, thunder synced to strikes |
| Sandstorm (deserts) | dusty, low sun | game's sandstorm effect, fog up | sandstorm sound, gale on hair and capes |
| Sea mist (coasts) | pale, low contrast | fog banks, height fog | wind loop |
| After the rain | clearing sky | | outfits stay wet a while, then dry |

## 2. How it behaves

- **Climate per region.** Each region has a table: how likely each weather is, how long it lasts, what can follow
  what (a storm comes after rain, never straight from clear). Deserts are mostly clear with dust; the jungle rains
  often and briefly; the coast gets mist in the morning light (research: regions and their skies).
- **Fronts, not switches.** A change takes one to three minutes and goes in stages: clouds thicken and the light
  dims, wind rises, drizzle starts, then rain. Clearing reverses it. One intensity value per channel moves along a
  curve every frame in the native helper, so nothing pops.
- **Lightning (owner, 2026-12-11: the probe's sideways bolts looked fake).** Mostly flashes inside the clouds on the
  game's strike curves with thunder delayed by distance; an occasional single vertical cloud-to-ground bolt, far off,
  partly hidden by rain and haze, gone in a fraction of a second; judged on footage before it ships. Parts, from Ghost
  Square's rig: a bolt plane with the game's thunder material placed far off in
  the sky, its glow and a sky-wide light pulse (light modifiers, exposure) driven per frame by the game's own strike
  curves, and the thunder timeline played so every strike lands on its sound. Flash brightness has a setting and
  an off switch (photosensitivity).
- **Wet party.** In rain the party's outfits swap to the game's own wet packs where they exist and wetness rises
  with the rain; after it stops they dry over a few minutes. Members without a pack stay as they are.
- **Shelter.** An upward trace every half second. Under a roof the rain around the player fades out in half a
  second and the sound muffles; the sky stays as it is, and the rain keeps falling outside the cover (1.0.2).
- **Only in free roam (owner, 2026-12-11).** The weather differs from the game's own only while fast travel is
  available: the game's own sign that the player is in a free-roam section. When fast travel is locked (story
  sections, chapter-locked areas, set pieces), the mod fades out and leaves the game's weather exactly as it is.
  Research (`free-roam-and-regions.md`, 2026-12-11, to test in the game): the area map's own check reads three story
  flags, `stfWorldMap_FastTravel_Release` on and `stfWorldMap_FastTravel_Prohibition` / `..._Prohibition2` off, through
  the reflected `IsStoryFlag` on `Default__EndDataBaseAPI`; read about four times a second. A second, pattern-found
  layer reproduces the rest of the map's rule. Region from `GetCurrentLocation_End2()` (location IDs such as
  `1110-KALMT`) and `IsInOceanLocation_End2`, never from world X/Y.
- **Where it stops.** Even in free roam: interiors, towns with their own lighting, the Gold Saucer, cutscenes and story-forced skies
  (research: which) get no weather; on entering, the weather fades out and every value the mod changed goes back
  exactly; on leaving, it fades back in. Battles keep the weather.
- **Persistence.** The weather carries across fast travel within a region and is chosen afresh on entering a new
  one. Saved with the mod's own settings, not in the game save.

## 3. Settings (owner, 2026-12-11: a panel on Ctrl+Shift+W, not in the game's Options menu)

Ctrl+Shift+W opens and closes the Weather panel (styled like the game's own UI, keyboard and pad). Weather on/off;
how often it rains (dry, normal, wet); storms on/off; lightning flash strength (off to full); rain sound volume;
elements follow the weather on/off; regions on/off; "set the weather now" (for photo mode and screenshots); English
and Japanese.

## 4. How it is built

- **Lua mod `Weather`** (UE4SS): settings and the RebirthUI page, region and context detection about once a second
  (which region and time, indoors, cutscene, battle), the climate state machine, and targets for the native side.
  All game-thread calls go through `game_thread_gate.lua`; no asset loads.
- **Native helper `WeatherNative`** (UE4SS C++): asset loads at a game-thread safe point, kept for the session;
  per-frame channel interpolation and lightning sequences; the shelter trace. Every game function it calls is found
  by name through UE4SS's reflection or by a byte pattern that must match once; no per-build address tables. If its
  checks fail it does nothing and says why.
- **No game files changed.** No paks; nothing in the save.

## 4b. Rules from probe 2 (2026-12-11)

- All engine work runs natively at the camera safe point (`BlueprintModifyCamera`, game thread, every frame).
  `ExecuteInGameThread` lands on worker threads most of the time in this game.
- The native side owns every object it spawns (sounds, effects, bolt actors) and every asset it swaps out (the
  level's own wind asset, sky textures), holding them in the root set until restored; it checks validity before
  every call. Two freezes came from calls on objects the collector had already removed.
- Loads take 70-480 ms each on the game thread: load the weather set during loading screens or one small asset per
  frame, never a batch in play.
- Lightning is driven per frame from the game's strike curves (Lua at ~12 fps visibly steps).

## 4c. Additions the owner approved (2026-12-11)

Agreed after probe 2, on the principle that the finished look matters more than the time or size of the work.

- **Rainbows:** rare, after a shower clears, using the game's cutscene rainbow; placed opposite the sun, fading in and out.
- **Lightning that lights the ground:** each strike briefly lights the land below it, as the game's Ghost Square storm
  does with lights; together with the cloud flashes and rare vertical distant bolts (section 2).
- **Puddles:** in heavy rain, near the player only, using the game's wet puddle meshes, placed on flat ground and
  drying after the rain.
- **Morning mist and evening haze:** following the game's own time of day; it does not change the time of day
  (issue 890 stays on hold).
- **Sandstorms with a gale:** the desert effect and sandstorm sound, with hair and cloth at gale strength and
  Weather Foliage plants thrashing.
- **Weather in photo mode:** choose the weather (and its strength) while in photo mode; restored on leaving.
- **Wet ground everywhere:** darker, glossier terrain, rock and paths in rain, drying afterwards. Shares Weather
  Foliage's shader route (the open-world ground has no wetness knob), so it lives in that optional part.
- **Volumetric clouds:** test the engine's volumetric cloud system in this game; keep it only if it looks native and
  fits the budget, otherwise drop it with the reason recorded.
- **Elements follow the weather (gameplay, own switch, off by default) - owner, 2026-12-11: damage only, 20%.**
  Rain or storm: Fire-element damage -20%, Thunder line (Thunder, Thundara, Thundaga) +20%. Sandstorm: the Petrify
  materia's Quake line (Quake, Quakera, Quaga) +20%. No spell tier swaps and no forced Magnify (dropped). Applies to
  the party's spells; whether enemies' spells follow is decided when built (research: additions.md item 9).
- **Fewer townsfolk in bad weather:** thin out ambient crowd NPCs only. Never hide or move anyone with a function:
  Talk prompts, shops, quests, Queen's Blood players, story NPCs, chocobo stables, anyone the minimap marks. Unsure
  means keep them. They come back when the rain stops, out of the player's view.

Not wanted (owner): a forecast, and party or NPC remarks about the weather.

## 5. Budgets

- GPU: within our usual frame-rate budget, measured against the game with no weather mod, with heavy rain on.
- Game thread: per-frame work under 0.1 ms; the sky scan (about 250 ms) only at a load or area change, never per tick.
- Loads: only at safe points, each logged with its time; nothing loads during a fight's first seconds.
- Memory: the loaded set, measured (probe 1: +54 MB VRAM for one rain and one sky texture).

## 6. Milestones (each ends with a game test and frames)

1. Native helper: safe loads and root set; status from Lua.
2. Channels: sun, exposure, fog, sky texture, rain layers, sound, all driven from one intensity per channel, with
   exact restore.
3. Fronts and the climate state machine; persistence; context rules (interiors, cutscenes, battles, shelter).
4. Lightning and thunder; wind; wetness (if the game has a knob).
5. Regions: palettes and climates for every region.
6. Settings page (RebirthUI), English and Japanese.
7. Performance pass (repeated after 8 and 9), soak (N region changes, loads and battles), Steam and Epic.
8. Weather Foliage (optional part): plants in the wind, then wet ground.
9. The 4c additions: lightning-lit ground, rainbows, puddles, mist and haze, sandstorm gale, photo mode, fewer
   townsfolk, elements switch, volumetric clouds test.
10. Release kit: docs, video, Shorts, Nexus page (owner publishes).

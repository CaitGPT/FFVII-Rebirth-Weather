# How Weather works

A reference for modders. The story of how we got here, dead ends included, is in
[HOW-WE-BUILT-IT.md](HOW-WE-BUILT-IT.md). To install and use the mod, see [GUIDE.md](GUIDE.md).

Everything the player sees and hears is the game's own: its rain effects, sounds, sky textures, lightning curves,
wet materials and wind presets. The mod loads them, places them and drives their values. It ships none of the game's
files.

## Parts

| Part | Does |
| --- | --- |
| `mod/Weather/Scripts/main.lua` | The settings file and the Ctrl+Shift+W window (the game's own choice window, `UEndMenuAPI.ShowMessageWindow`); passes each setting to the helper |
| `mod/Weather/Scripts/game_lang.lua`, `game_thread_gate.lua` | English or Japanese from the game's text language; the first safe moment to call the game from Lua |
| `native/src/dllmain.cpp` | The UE4SS C++ mod: start-up, the safe point, the asset loader, the log |
| `native/src/game_thread.hpp`, `scan.hpp`, `reflect.hpp` | Tells the game thread from the others; byte-pattern search; calls game functions and reads fields by their reflected names |
| `native/src/context.hpp` | Where the player is and whether the weather may change, four times a second |
| `native/src/director.hpp` | Chooses the weather per region and rolls it in as a front |
| `native/src/weather.hpp` | The channels, exact restore, rain and sound, lightning, shelter |
| `native/src/sky_extras.hpp` | Light on the ground under a strike, rare distant bolts |
| `native/src/wet_extra.hpp`, `wet_config.hpp` | Wet characters and townsfolk |
| `native/src/wind_chars.hpp` | Wind in the party's hair and cloth |
| `native/src/townsfolk.hpp`, `townsfolk_rows.hpp` | Fewer passers-by in bad weather; the list of crowd rows, generated from the game's tables |
| `native/src/photo_mode.hpp` | The weather holds still while the game is paused |
| `native/src/elements.hpp`, `element_rows.hpp` | Elements follow the weather |
| `native/src/plant_tag.hpp`, `plant_tag_core.hpp`, `plant_wind.hpp`, `ground_wet.hpp` | The helper's side of Weather Foliage |
| `builder/` | `WeatherFoliageBuilder.exe`: builds the Weather Foliage pak from the player's own shader archive |

## The safe point

All engine work runs on the game thread, once a frame, inside a ProcessEvent callback for the camera's
`BlueprintModifyCamera` (or a Blueprint `ReceiveTick`). The helper checks it is on the game thread with the async
loader's thread-local slot, found by a byte pattern. UE4SS's `ExecuteInGameThread` is not used for engine work: in this
game its callbacks usually ran on worker threads, and an asset load from one crashed the game.

Every game function is called by its reflected name, and the few native places (the thread slot, the View fill, the
plant upload) are found by byte patterns that must match exactly once. There are no per-build address tables. If a
check fails, that part stays off and `WeatherNative.log` says why.

## The director

**Weathers.** Clear, fair, cloudy, overcast, mist, drizzle, rain, heavy rain, thunderstorm, sandstorm and sea mist.
Each is a set of targets: sun scale, exposure offset, fog density scale, fog colour, wetness, wind, a sky texture
(the region's own, cloudy, overcast or storm), which rain effects and sounds play, and how often lightning strikes.

**Fronts.** A weather only changes to a neighbour (clear, fair, cloudy, overcast, drizzle, rain, heavy rain, storm, with
side branches to mist, sea mist and sandstorm), so a storm never comes out of a clear sky. A change takes 60 to 180
seconds: the light and fog move first, and the rain starts half-way, once the sky has turned. Each weather lasts a
few minutes to a quarter of an hour, by region.

**Regions.** From the game's location ID (`GetCurrentLocation_End2`, for example `1110-KALMT`) and its ocean check,
never from world coordinates. Nine climates: Grasslands (changeable), Junon (coast, sea mist), Costa del Sol (mostly
fine), Corel (dry, some dust), the Gold Saucer desert (sandstorms), Gongaga (rains often and briefly), Cosmo Canyon
(dry), Nibel (misty and wet) and the sea. Each has its own weights per weather. On arrival the director waits until
the location has held for five seconds (arriving, the game first reports the world map and the ocean), then shows the
region's weather. The weather of each region is remembered for the session, so fast travel away and back returns to it
while it lasts.

**When the mod stands down.** The weather differs from the game's own only when all of these hold:

- Fast travel is available, read as the area map reads it: the story flags `stfWorldMap_FastTravel_Release` on,
  `stfWorldMap_FastTravel_Prohibition` and `_Prohibition2` off, and the area map released, through the game's
  reflected `IsStoryFlag`.
- The location has a climate (dungeons, interiors, the Gold Saucer, Midgar and the north have none).
- The loaded sky is an open-world sky set from an allowlist (the sky's sublevel name; story skies such as the
  `Before_` and `_NoLit` sets are refused).

Otherwise the mod fades out over 20 seconds and writes back every value it changed. Battles keep the weather.

**Time of day.** The game has no clock: the loaded sky set (Morning, Day, Sunset, Night) is the time. On clear, fair
and cloudy days a Morning sky gets fog x15 with a cool tint, a Sunset sky x6 with a warm one. Mist is four times as
likely in the morning and twice at night.

**Day and night** (`daynight.hpp`, 1.1.0). With Day and night on, the helper keeps a clock (a day takes `day_minutes`
of play) and, under the same rule as the weather, switches each region's sky volume between its own four sets with
the game's `UEndWorldAPI::SwitchStreamingVolume`, as the story does. Each set holds for part of the day (morning
6:00-7:00, day 10:30-14:30, evening 18:00-18:45, night 21:30-3:30); between holds the set on screen is dressed toward
the next one so the swap at the end lands on a near match: the sun's strength (lux), colour temperature, colour and
direction (the sun is made Movable for that), the sky post-process exposure and the fog's brightness and colour. The
targets are each set's own values, read from the loaded set's actors; where two sets' baked light differs too much for
the data to match (afternoon into evening, evening into night, night into dawn), the ends were matched on screen in
the game (`ev_end`, `sky_end`, `lux_end`, `sun_end`, `fog_end`). Dawn swaps the morning set in at its start, dressed as
night, because the night set has almost no sky light to take a rising sun. Regions without a night set (Junon, Corel),
and since 1.1.2 the Grasslands, whose night set has a sky at half brightness and one capture that lights both the sea
and the party, get the evening set dressed as night, with a dimmer stand-in moon. Areas whose own lighting volume is for the day only
(Cosmo Canyon's village) are held out of the night and keep the evening. The weather is a layer over all of it; at
night, where clouds cut the moonlight, exposure rises by up to 1.5 stops so a storm night stays readable. Everything
goes back to the game's own set and values when the rule stops holding, and the clock carries on from where it was.

## Channels and exact restore

The core keeps one value per channel (sun, exposure, fog, fog colour, wetness, flash strength, wind), each moving to
its target at its own rate, and writes them once a frame:

- **Sun:** `SetIntensity` on the sky's directional light, from the game's own value. Rain takes it to 1/9, storms to
  1/16, so hard shadows go.
- **Exposure:** the exposure bias of the sky's post-process volume and of the area's bounded post-process volumes (the
  game's per-area exposure boxes, which would otherwise override the sky's inside them). Written by field offset,
  resolved once per scan.
- **Fog and sky:** the sky is drawn by 100 to 200 height-fog components per region. Their density, colour and
  sky texture (`Environment.Texture`) are written directly; the change shows after a render-state refresh, which a
  queue works through at about 2 ms a frame.

The first time the core touches an object it records the game's value. When every channel is back to neutral, it
writes those values back exactly and lets go of everything. Sky objects are found with `GetAllActorsOfClass` (5 to
14 ms), not by walking every object, and rescanned in slices every 10 seconds.

## Features and the game systems they use

**Rain.** The game's Niagara rains `FX_2660-NIBLM_Rain_01` (light) and `FX_2610-NIBLT_Rain_01` (dense, with splashes),
both together in heavy rain, plus the ground splash effect, attached to the player. Once a session, in clear weather,
each effect is drawn for a moment at 1% size so the game prepares it before the first real rain.

**Sounds.** The game's SQEX SEAD sounds, attached to the player and faded with `AdjustVolume`: a rain loop from the
Nibel area, a wind loop, the Cosmo Canyon high wind, the Corel sandstorm, a thunder roll, and the Ghost Square
thunderclaps.

**Lightning.** The Gold Saucer's Ghost Square storm drives its glow from two curves, `LT_Level_Thnder_B` and `_C`, each
holding two or three strikes, with thunder timelines that match. The helper samples a curve every frame and adds it
to the sun (up to x4) and exposure (up to +2.5), scaled by the "Lightning flashes" setting. Each strike gets a
distance: its thunder plays 0.4 to 4.5 seconds later, and nearer strikes flash brighter. With each stroke a shadowless
spotlight is placed 250 m above the stroke's spot, pointing down, following the same curve, so the land below lights
up (not under a roof). About one stroke in five, at most one per 40 seconds and only 450 m or further away, also
shows a vertical bolt: the engine plane with the game's bolt material `M_Thunder_01A/B`, turned to the camera, its
glow set through the material's `ExternalEmissiveContext`.

**Story scenes and loads.** The fast-travel flags can read as free roam through a story scene: from Chapter Select,
the Chapter 12 opening sets the lock only when it hands the player control, two minutes in. Three rules keep scenes the
game's own. Every 0.5 s the helper lists the `LevelSequenceActor`s (`GetAllActorsOfClass`, the engine's per-class
list) and stands down at once while a cinema player (`EndCinemaSequencePlayer`) plays or is paused, with or without a
player pawn. Our weather starts only while the game would open its main menu. After a load, weather carried over
stops at once if the player has no main menu. Ordinary fast travel keeps the weather; for 5 s after any load the
helper waits for the new level's sky before judging it.

**The Tiny Bronco.** The Bronco keeps the weather wherever fast travel is available (Chapter 13 on, and after the
game). Out at sea the sea climate takes over (`IsInOceanLocation_End2`); rivers and coasts follow their land region.

**Shelter.** Every 0.4 seconds five traces go straight up, one over the player and four 1.2 m around, from 1.2 m to
13 m above the feet; four of the five must hit for "under cover" (one trace alone stopped the rain under a palm tree).
Two answers in a row change the state: under cover the rain effects stop emitting and the rain sound drops to 45%;
drops already falling finish. Out again the rain is started afresh, because a stopped Niagara rain whose emitters
have completed stays off through `Activate`, with or without a reset. The log names what is overhead.

**Rain outside the cover (1.0.2).** The rain is one small local-space effect that follows the player, so stopping it
under a roof stopped the rain everywhere in view. Under cover the helper now leaves copies of the rain effects
standing at up to three open-sky points round the cover (`park_count`), each with 4 m of open sky on four sides
(`park_clear_m`, checked with the same upward traces, cached per metre) so its drops don't fall through the roof.
Points ahead of the camera and near the player come first. A copy stays put until it is 16 m behind
(`park_far_m`); out in the rain again, the copies stop, their falling drops finish, and the rain follows the player
again. `shelter_rain = 0` gives the 1.0.1 behaviour. Some roofs have no collision at all: the open-sided shelter at
the front of Bill's Ranch answered no trace channel and no object type, single or multi, simple or complex, so the
mod can't see it (the test knob `shelter_debug = 1` logs every ray, object type and overlap overhead).

**Sound volume.** The weather sounds are `SQEXSEADAudioComponent`s attached to the player. The engine's `AdjustVolume`
does nothing on them, so a sound started silent to fade in stayed silent; the helper fades them itself with small
steps of `SetVolumeMultiplier`. Measured on the OBS meter (Kalm, quiet scene): the rain loop alone took the game's
output from -49 dB to -32 dB. In the Gongaga jungle the rain still sat under the ambience (-25.0 dB with it,
-26.3 dB without), so the loops play at three times the multiplier (`Loud` in director.hpp): their share rose by about
3.5 dB. Thunder is unchanged.

**Rain in the wind.** The rain effects use an absolute rotation and lean downwind, up to 30 degrees in a full gale.

**The sky between weathers.** A weather's sky is one texture on the height fogs, with nothing to blend two. The helper
dims the old sky's `TextureExposureBias` by 3 stops, swaps the texture once the new one has loaded, and brings the new
sky up, each over up to 8 seconds; before, the sky jumped whenever the new texture finished loading.

**Wet characters.** The game wets a character by swapping each dry material for one parented to the `Wetness_` twin of
the same surface shader, with a `Wetness` mask texture; how wet it looks depends only on that mask. The helper uses
three routes per mesh element:

- Cloud, Barret, Tifa, Yuffie: the game's own wet instances from their wet outfit packs (Tifa's pack is faint, so she
  gets Cloud's masks over it). A character whose materials are already the game's dynamic instances (the field
  leader) gets the game's own `SetMaterialPack`.
- Everyone else (Aerith, other outfits, townsfolk): a dynamic instance parented to the game's wet twin, with the dry
  material's values copied in and one of the game's masks.
- Fur (Red XIII, Cait Sith, the moogle): fur shaders have no wet twin, so the fur gets a lower roughness from one of
  the game's constant textures, which reads as damp sheen.

The weather picks the level (since 1.0.3): drizzle and rain use "Light", heavy rain and thunderstorms "Full". "Light" uses one 4x4 render target cleared to a low mask value instead. Work is spread over frames within 0.25 ms,
and built instances are kept for the session, so later rain costs only the swaps. Townsfolk within 25 m (at most 12)
get wet and dry again when they leave that radius or the rain stops.

**Wind in hair and cloth.** Hair, capes and skirts are Square Enix's Bonamik physics, run per character by a KBD
component. The helper adds one world wind of its own to each party member's component with
`SQEX_Bonamik_AddOrSetWorldWind`, keyed by an object the game never uses, shaped from the game's presets
`Wind_Directional_Lv1/2/3/5` interpolated by strength (a breeze in rain, the game's own gale at Lv5 in a sandstorm), and
removes it with `SQEX_Bonamik_RemoveWind`. The game's own winds are never written, so the restore is exact. Cutscene
animations that mute world wind mute ours too.

**Fewer townsfolk.** The game's crowd system names each person it spawns `<ObjectMob row>_-_<MobId>`
(`UEndBattleAPI.GetActorName`). Shopkeepers, quest givers, Queen's Blood players and story characters are ObjectActor
rows and never have such a name. A person is hidden only if the row is in a list generated offline from the game's
tables (361 of 4,855 crowd rows: no passer-by line, no talk area, no job, story, event or animal word) and every member
of the group is a plain citizen class. Hiding is `SetActorHiddenInGame` and `SetActorEnableCollision(false)` on the
person and what is attached to them, whole groups at a time, only when the group is out of the camera's view and has
not been drawn for half a second. The share hidden follows the weather (about a quarter in drizzle, three quarters in a
storm) and changes over about a minute. They come back out of view when the rain stops, and at once if the setting or
the mod is switched off.

**Photo mode.** Photo mode is the engine pause. While the game is paused the core writes nothing, so sun, fog, sky,
wetness and even a flash under way stay as they were; Niagara does not tick in a paused world, so the rain hangs in
the air. On resume every deadline (fronts, strikes, thunder, fades) moves on by the paused time. Photo mode itself is
recognised by its resident menu widget (`UEndCameraModeMenu`), found once with
`WidgetBlueprintLibrary.GetAllWidgetsOfClass`, only for the `photo_freeze 1` setting. Photo mode shows the weather
as it is; a separate weather for photo mode only was removed in 1.1.0 (turning the weather off first gives a photo
without it). The rain and dust follow the player because they are attached to Cloud, so photo mode's "hide party" hid them
too; since 1.0.3, while the party is hidden, copies spawned in the world (not attached) stand in for them at the same
place, warmed to the same moment, and go again when the party shows.

**Elements.** Spell damage comes from the game's damage-source rows. The helper finds each row by name through
`UEndBattleAPI`, finds where `Power` sits in a row at start-up (from six rows whose `GetPower` result is known), and
scales `Power` in memory: Fire x0.8 and Thunder x1.2 in rain, heavy rain and storms; the Quake line x1.2 in a
sandstorm. A row is restored only while it still holds the value we wrote. Enemies that use the same rows follow too.
Nothing is saved: these are the game's loaded tables.

**Sky textures.** The eight overcast and storm sky textures took 1 to 2 seconds each to load synchronously. They now
load through the engine's async loader: `KismetSystemLibrary.LoadAsset` (the Blueprint Async Load Asset node), with
the soft object pointer and latent action info built by the helper, polled every 50 ms with
`Conv_SoftObjectReferenceToObject`. The quality setting (full or low textures) is remembered in
`WeatherSkyQuality.txt`, so the next session asks for the right set on the title screen. If async loading fails, the
textures load only under loading screens. Other assets (effects, sounds, curves, wet packs) are loaded with
`AssetRegistryHelpers.GetAsset` under loading screens and kept in the root set.

## Weather Foliage

The open world's ground, rock, roads, town paving and plants are MassiveEnvironment instances, drawn by the engine's
global shaders, not by material shaders. Material parameters can't reach them: vanilla plants have only a baked
animation clip (about 23 meshes have one; ordinary grass has none), and the ground has no wetness input. Weather
Foliage changes those shaders.

**The builder** reads `ShaderArchive-Global-PCD3D_SM6.ushaderbytecode` from the game's `pakchunk0`, checks its SHA-256
against the 1.005 archive (Steam and Epic are identical), and patches the DXIL with Microsoft's DirectX Shader
Compiler: 700 MassiveEnvironment mesh shaders get the plant bend, and the 24 base-pass pixel shaders get wet ground,
puddles and the town sheen. Each shader must match the expected pattern exactly; the 16 debug-colour pixel shaders
are left as they are, and any other mismatch writes no pak. The output is a pak in `~mods` that replaces the archive.
From the 1.005 archive the builder's output is byte-identical to the Python tool that built the pak we tested.

**Inputs through the View.** A global shader can't read a new parameter, so the helper writes its values into unused
padding of the View uniform buffer (padding by the game's own member registrations, the same on Epic and Steam). It
hooks the function that fills the View each frame (found by its stores to the time members; the call sites are pointed
at a small stub) and writes after the original returns. Each block starts with a magic word. Without it, every patched
shader outputs exactly the vanilla values, so the pak does nothing unless the helper runs.

**Plant bend.** The shaders bend only instances that carry a plant tag. When a MassiveEnvironment render resource
uploads its arrays (its `InitRHI`, reached through one swapped vtable slot), the helper classifies each primitive by
its colour textures' asset paths (`T_Grass_`, `T_GroundCover_`, `T_Shrub_`, `T_Plant_`, `T_Bush`, `T_Tree_`; never
roots, wall ivy, cacti, coral or decals) and its height, and writes a keyed tag into the lowest bits of the instance's
rotation (at most 255 ulp; the position is untouched). Ground, rock and buildings are never tagged, so they never move.
The bend is a lean along the wind plus travelling gusts, natural sway and flutter, with gains per size class (grass,
shrub, tree, large tree). The wind clock follows the game's `EnvironmentTime`, so plants stop when the game pauses.

**Wet ground.** The pixel shaders darken the base colour and lower the roughness they write to the G-buffer, scaled by
the surface's slope (walls get less, overhangs none), porosity and ambient occlusion. Puddles form on flat ground from
a noise pattern once the ground is wet enough, with a Fresnel sky reflection tinted by the scene's lighting, so they
flare with each lightning flash. In towns (Kalm, Junon, Costa del Sol, Corel, Gongaga, Cosmo Canyon, Nibelheim) the
dark stone paving gets stronger values and a sky sheen at low angles; the helper switches these by location. The
ground dries over five minutes after the rain.

## Performance

Measured on the Steam version at Bill's Ranch with our harness, on a laptop where the GPU is the limit (99.8% busy):

| | Game thread, mod's own work | 60 s window |
| --- | --- | --- |
| Without the mod | | 25.88 fps, stalls 0.9 ms/s, 1 frame a minute over 50 ms |
| Clear weather | 0.066 ms a frame (1.7 ms a second) | 25.57 fps, stalls 4.3 ms/s, 5 a minute over 50 ms |
| Heavy rain | 0.146 ms a frame (3.5 ms a second), measured before a later cut to the menu check | 23.89 fps, stalls 29.4 ms/s, 34 a minute over 50 ms, none over 100 ms |

Heavy rain costs about 2 fps on this machine: the game's own Niagara rain and the wet-ground shaders on the GPU, not
the helper's game-thread work. Clear weather costs about 0.3 fps.

The helper's cost line in the log (every 30 s) splits its time by part. Rules that keep it low: no walks of the whole
object list in play; reflection lookups and field offsets resolved once; scans and fog refreshes spread over frames;
the log file opened once; .ini files watched by a low-priority thread; loads under loading screens or asynchronous.

One-off costs remain: a 14 ms pass when the elements switch changes rows, and we saw one 132 ms story-flag read at
a rain start once.

## What was tested in the game

On Steam 1.005 unless marked Epic (Epic 1.005 for the early builds):

| Feature | Result |
| --- | --- |
| Fast-travel gate, story lock (Chapter 9, Gongaga), location and region (Epic) | Weather off under the story lock, on in free roam |
| Storm front, per-frame lightning, switch off and exact restore (Epic) | Smooth front; the scene matched the frame before the test |
| Rain, heavy rain, storm in the Grasslands and Gongaga; sandstorm | Read as intended; sandstorm as a warm haze with dust at the feet |
| Lightning ground light and vertical bolts | Both fire with the strokes (log); a bolt seen far off behind a barn |
| Wet ground, puddles, puddle reflection, Kalm streets | Ground darker and shinier; puddles soft and fixed to the ground; Kalm paving darker with wet highlights |
| Wet characters, Full and Light, drying | All seven party members wet, Red XIII and Cait Sith with fur sheen; each step under 1 ms; everyone dry again after the rain; townsfolk in Kalm wet and dry |
| Plant wind | Plants sway in a storm (a short clip, after tuning) |
| Fewer townsfolk (Kalm) | 22 crowd people in 15 groups found; 11 hidden over about 70 s, out of view |
| Shelter (Kalm, a covered passage) | The log switched to "under cover" and back in the open |
| Photo mode | Rain held in the air while paused |
| Elements (Epic) | 608 rows changed and read back through the game's `GetPower` |
| Async sky loads | All eight textures landed in 0.5 to 1.4 s with no frozen frame; the next session loaded them on the title screen |
| Settings window (Epic) | Opens and closes on Ctrl+Shift+W, changes and saves settings |
| Performance | See above |

Not tested in the game: the current build on Epic; damage numbers in a fight with Elements on; whether the wind
visibly moves hair and capes (the calls succeed on all seven members, but the frames were inconclusive), and the
sandstorm gale; plant wind in a light breeze; morning mist on a real morning sky (tuned with a test override); a
natural front after the last change to fog refreshes; every functional NPC in each town after thinning (the rule is
checked against the game's tables offline); shelter judged by eye; photo mode in a battle; the Japanese window on
screen.

## Known limits

- Some surfaces aren't drawn by the patched shaders and stay dry: props with their own materials (some roofs, Junon's
  metal walls, parts of Gongaga and Cosmo Canyon), decals, and the distant scenery around towns.
- The ground has no rain occlusion: under eaves, trees and bridges it gets wet too. Rain particles have no collision
  either; shelter stops the rain only around the player.
- Only some regions have a morning sky set in the game, so morning mist shows only there.
- Wet skin reads subtly: the game's skin and hair shaders show wetness only in screen-space reflections.
- With wet outfits, Red XIII's tail flame shows as orange glints on the wet film nearby. We kept it.
- The game's rainbow effect never drew where we placed it, so rainbows are off; the code is still in `sky_extras.hpp`.
- No volumetric clouds. We tried the engine's own (a cloud actor with the engine's cloud material, the sun
  flagged to light it): the game draws nothing for it, even at twenty times the density, and the frame time does not
  change, so its cloud pass does not run. No level has the sky-atmosphere component those clouds are built around.
  The probe stays in the source, off.

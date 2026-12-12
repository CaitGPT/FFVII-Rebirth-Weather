# How we built Weather

We built this mod with Claude (Opus 5.5, in Claude Code), which also tested it in the running game through our test
harness; the channel owner set the design and the scope. The harness plays FF7 Rebirth with real input, reads the
screen, the game's state and the mod's logs, and measures frame times. This is the order things happened in, dead ends
included. For the finished design in reference form, see [HOW-IT-WORKS.md](HOW-IT-WORKS.md).

## Why

Rebirth's open world has one weather per place, set by the story. The brief was dynamic weather as an open-world game
would ship it: fronts that roll in, rain that builds, storms with lightning and thunder, fog in the valleys, a climate
per region. Everything had to come from the game's own assets, and the mod was not to change the time of day.

## The tools

| Tool | Used for |
| --- | --- |
| UE4SS 3.0.1 | Running our Lua part and our C++ helper inside the game |
| Asset and table dumps of the game | Finding its skies, rain effects, sounds, wet materials and crowd tables |
| The UE4SS header dump and static reading of the game's code | Finding reflected functions, struct layouts and the few native places we hook |
| Microsoft's DirectX Shader Compiler | Disassembling, patching and re-signing the game's shaders |
| Our test harness | Loading saves, travelling, opening menus and photo mode, capturing frames, measuring frame times |
| OBS recordings | Checking afterwards what was on screen, frame by frame |

## A layer over the game's sky

The research came first, from the game's files. The open world's sky is a set of streaming sublevels per region and
time of day, switched by the story. There is no cloudy, rain or storm set for the open-world regions. Switching skies
would fight the story's own switching, so the weather became a layer: read the loaded sky's values, scale them, and
put them back exactly.

## Probe 1: what the game will do

A small Lua probe tried each piece in the Grasslands. Rain attached to the camera manager spawned but drew nothing (that
actor is hidden); attached to the player it drew. The rain sound played. Lowering the sun and raising the exposure
removed hard shadows at once; swapping the sky fogs' texture greyed the sky after a visibility refresh; fog density x5
and x20 gave haze and mist. Everything went back exactly.

Loading the assets was the hard part. UE4SS's `LoadAsset` returned nothing for them; the engine's
`AssetRegistryHelpers.GetAsset` loaded them from a hand-built `FAssetData`. One load made from an
`ExecuteInGameThread` callback crashed the game. After this probe the owner chose a native helper, and a full system
rather than a few effects.

## Probe 2: a native helper

The helper found the game thread by a byte pattern and did its work at the camera's `BlueprintModifyCamera`, every
frame. `ExecuteInGameThread` turned out to land on worker threads most of the time in this game, which explained the
crash. Nineteen assets loaded and stayed loaded. The game's wet outfit packs worked on Cloud, Barret, Tifa and Yuffie.
A storm sky with the game's rain was the strongest look so far.

Lightning driven from Lua stepped visibly at about 12 updates a second, so it moved to the helper, per frame. The
probe's bolt meshes rendered sideways and looked fake, so the design changed to mostly flashes inside the clouds, with
a rare vertical bolt far away.

Three freezes had one cause: Lua called functions on objects the garbage collector had already removed (a sound
component nothing referenced, a wind asset we had swapped out). From then on the helper owns every object it spawns
or swaps out, and checks it before every call.

## Plants: the earthquake

Open-world plants are drawn by the engine's global shaders. Only about 23 meshes have a sway animation; ordinary grass
has none, and no parameter reaches them. Plants that move in the wind meant patching those shaders. The owner approved
it as an optional part, Weather Foliage, built on the player's PC from their own game files, since we can't publish
the game's shader code.

The first test build gave all 700 MassiveEnvironment mesh shaders a sine sway by height. The game ran with it, so the
route worked, but the barn, the ground, the rocks and the main menu's backdrop all swayed at one rate: it looked like
an earthquake. The next build moved only meshes with a sway animation, and made no visible difference where we
tested.

The game's data has no plant flag. So the helper tags plants as the game uploads them: it reads each instance's colour
texture paths (grass, shrub, tree) and hides a tag in the lowest bits of its rotation. The shaders bend only tagged
instances, by a wind value the helper writes into unused padding of the View buffer.

Then nothing moved. The wind clock read as stuck, and the first hook was on the wrong function: its struct shared row
offsets with the View but was not the View, so the shaders never saw our values. After both fixes, a frame-difference
check still said nothing moved, but the recording showed trees blowing: the frames were too dark for the check. The
owner, watching, found the trees moved far too much and twitched. The bend was rewritten with travelling gusts, a
steady lean, a gain per plant size and a cap.

## The director

The first director test crawled: UE4SS's weak object pointer reported the sky's fog components as gone, so the helper
rescanned the sky every frame, 400 to 600 ms each. The helper now checks objects against the engine's object table
itself. Finding the sky objects with `FindAllOf` took 680 to 860 ms; `GetAllActorsOfClass` takes 5 to 14 ms.

Exposure changes and flashes stopped at invisible lines: the game's per-area exposure boxes override the sky's
exposure inside them, so they get the same offset. The cutscene rain drew a large white blade by the camera and was
dropped; the Corel sand wall turned the screen white and was replaced by the game's blowing dust. Arriving by fast
travel, the game reports the ocean for up to 4.6 seconds before the area, so the director waits five. One region spells
its low-quality sky `_low` instead of `_Low`, and the wrong guess loaded the full-size textures with second-long
hitches.

The owner set the rule for where weather applies: only while fast travel is available. The helper reads the same
story flags the area map does. In Chapter 9's Gongaga, where fast travel is suspended, the weather stayed the game's
own.

## Wet outfits and an orange glint

The game's wet packs showed orange specks on Barret and Cloud. Offline reading of the wet shader pointed at
screen-space reflections on the water film. In the game, the specks sat beside Red XIII's tail flame: the wet film
catches its light. The owner liked it, so it stays.

## Wet ground

The game's post-process wetness values were written and read back, but the open-world ground did not change: none of
its shaders reads them. Wet ground took the Weather Foliage route too. The builder patches the 24 ground pixel shaders
to darken the colour and lower the roughness they write, by values the helper puts in View padding, behind a magic
word: without it, every shader writes exactly the vanilla values. The first test in heavy rain showed the earth darker
and the far road shining, with characters and leaves unchanged.

Kalm still looked dry. Its streets are drawn by the same shaders, but the frames we had judged were taken before wet
ground was running in that session, and its paving is dark, rough stone. Towns now get stronger values and a sky sheen
at low angles; Kalm's paving then read wet.

## Puddles

The first puddles used the game's puddle meshes. At 2 or 3.5 cm above the ground they were hard-edged dark slabs; at
6 cm they vanished. We dropped them. Puddles moved into the ground shader, from a noise pattern on flat ground: soft
shapes fixed to the world, but they read as dark mud, with no sky in them. A Fresnel sky reflection fixed that; its
first defaults looked like frost close up; a weaker reflection with a greyer tint reads as water. Lightning flashes now light the
puddles.

## Bugs that hid other bugs

- The shelter trace never reported cover. Reflected parameter names are case-sensitive in our lookup, and the engine
  registers `LineTraceSingle`'s start point as `START`: every trace had failed silently. The lookup now ignores case
  and logs a missing parameter.
- The object at our safe point is not always the camera manager, so the lightning extras and the townsfolk view checks
  read the wrong object until the helper asked the game for the camera manager directly.
- `DestroyComponent` isn't reflected in this build, so finished effects were never destroyed; `K2_DestroyComponent` is.

## Rainbows

The game has one rainbow, from a cutscene. We fixed its scale (its own particle scale made it kilometres wide), placed
it opposite the sun at 60 m, 100 m, 600 m and 5 km, and panned the camera all the way round. It never drew.
Rainbows are off; the code stays.

## The hitch in the rain

The owner saw a hitch about once a second, only in rain. There were two causes. Our main test install stalled about
once a second even without the mod, from other mods and harness probes on it; tests moved to a clean Steam copy with
only UE4SS and this mod. And the mod had its own: during a fog fade it refreshed every sky fog's render state four
times a second (150 to 250 ms each time), searched every object for the party every 10 seconds in rain, and the Lua
window searched every object four times a second while open. The fog refresh became a queue at 2 ms a frame; the
party comes from the game's party API; the window keeps what it found.

## Wet characters for everyone

The owner wanted every party member wet, and a lighter option. Tifa's game pack is a faint one from a cutscene, so she
gets Cloud's masks. Aerith and the other outfits have no pack, so the helper builds wet twins at runtime from the
game's wet shaders and masks. Fur has no wet shader at all, so Red XIII and Cait Sith get a lower roughness. Light
uses a tiny render target as a constant mask, because the game has no texture of the right value.

The first test left Cloud dry: as the field leader, all his materials are the game's own dynamic instances, which the
swap skipped. He now gets the game's own pack call. Tifa, Barret and Yuffie took 20 to 100 ms per step, because each
wet material was found by path, and a path lookup costs 5 to 80 ms in this UE4SS build. The helper now reads each
pack's map in memory once and does every lookup under a loading screen. Steps fell under 1 ms.

## Photo mode

The game stays paused in photo mode, but our helper kept running on real time: fronts moved and lightning flashed over
a frozen world. Now the helper writes nothing while the game is paused and moves its deadlines on afterwards.

The first version crashed at the first paused frame. It looked for the photo mode widget with UE4SS's
`StaticFindObject` given an outer and no class; in UE4SS 3.0.1 that search walks every object's outers without a null
check, and the first package it meets has none. The helper now finds the widget with the game's
`GetAllWidgetsOfClass`, and never searches with an outer. The photo weather then didn't apply, because the widget is
in no viewport; the helper treats it as open when it is visible.

## Loading without freezes

The first rain of a session hitched about ten times, 200 to 420 ms each, while a second rain was smooth: the game
prepares an effect the first time it draws it. The helper now draws each effect once, at 1% size, early in the
session. That revealed the next freeze: one frame over a second at the first storm, the sky texture loading
synchronously (0.9 to 2.3 s). Sky textures now go through the engine's own async loader, the Blueprint Async Load Asset
node, called with structs the helper builds itself. They land in 0.5 to 1.4 seconds with no frozen frame, and the next
session asks for them on the title screen.

## The performance pass

The helper cost 0.22 to 0.24 ms a frame in clear weather. A cost line per part showed where it went: scans of every
sky object in one frame, fog refreshes on a timer, string-built reflection lookups on every call, a file open per log
line, and a menu check of 0.33 ms a call. Scans were split over frames, fogs refreshed only when they moved, lookups
and offsets resolved once, the log kept open, the menu check run once a second. Clear weather now costs 0.066 ms a
frame. Heavy rain still costs about 2 fps on a GPU-bound laptop, in the game's rain and the wet-ground shaders.

## Rain outside the shelter

Watching the showcase footage, the director asked whether the rain kept falling outside while Cloud stood under a
roof. It didn't: the rain is one small effect that follows the player, and shelter stopped it. Under cover the helper
now parks copies of the rain at open-sky points round the roof. Filming it showed a second gap: the open-sided shelter
at the front of Bill's Ranch has no collision at all. Every trace channel, every object type, multi traces for
overlaps, simple and complex: nothing answered under it, so the mod can't treat it as cover. The back of the same
shelter has a collision floor overhead, and that is where the showcase shot was filmed.

## The builder

The shader patches started as Python scripts. For players they became `WeatherFoliageBuilder.exe`: it finds the game,
checks the shader archive's hash, patches with Microsoft's compiler, and writes the pak only if every shader matched.
On the 1.005 archive its output is byte-identical to the Python build we tested in the game, on Steam and Epic.

## Lessons for other modders

- In this game, `ExecuteInGameThread` callbacks often run on worker threads. Do engine work, and especially asset
  loads, at a ProcessEvent callback you have checked is on the game thread.
- Own every object you spawn or swap out (root set or a held reference) and check it before each call. A call on a
  collected object freezes or crashes the game, and UE4SS errors skip `pcall`.
- `FindAllOf` and path lookups (`StaticFindObject`) cost tens to hundreds of milliseconds here. Use
  `GetAllActorsOfClass`, the game's own APIs (party, widgets), and resolve paths once, under a loading screen.
- Never call UE4SS 3.0.1's `StaticFindObject` with an outer and no class.
- Reflected parameter names may not be cased as you expect (`LineTraceSingle` registers `START`); match them without
  case and log a miss.
- A synchronous load of a large texture freezes the game for a second or more. `KismetSystemLibrary.LoadAsset` works
  from native code if you build the soft object pointer and latent action info yourself.
- Draw a Niagara effect once, tiny and early, to avoid a hitch at its first real use.
- Global shaders can read new values from padding in the View uniform buffer, written from a hook on the View fill.
  Guard every change with a magic word so the patched shader is vanilla without your helper.
- Ship a builder, not the game's code: hash-check the input, patch only exact pattern matches, and write nothing on any
  mismatch.
- Check a visual result by watching the footage, not only by numbers: a frame difference missed moving trees, and an
  early "pass" for the first plant build was only a pass for loading.

## Credits

- UE4SS, and the Rebirth modding community's notes on the game.
- Microsoft's DirectX Shader Compiler, which the builder uses.
- The owner, for the idea, the design decisions and the scope.

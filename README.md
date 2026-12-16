# Dynamic Weather (FINAL FANTASY VII REBIRTH)

> **1.1.1 is an experimental version.** It fixes the worst faults players reported in 1.1.0 (see
> [Fixed in 1.1.1](#fixed-in-111)). Day and night still has known issues, listed under
> [Known issues](#known-issues-111), and we keep working on it. Please [report what you see](#reporting-a-bug).
> Version 1.0.3, without day and night, stays available among the old files on Nexus Mods.

Changing weather in the open world, built from the game's own effects, sounds and materials: rain, heavy rain,
thunderstorms, mist, overcast skies, sea mist and sandstorms. The weather changes over time, and new weather rolls in
as a front. A day and night cycle carries the open world through morning, day, evening and night. (The mod's files are
named Weather.)

Download: [Nexus Mods](https://www.nexusmods.com/finalfantasy7rebirth/mods/2611). Videos: [the mod in action](https://www.youtube.com/watch?v=DtsmrfESpzg),
[day and night](https://www.youtube.com/watch?v=VO6Rp05rntA) and [how an AI built it](https://www.youtube.com/watch?v=HW_iqyvIWfg).

- **Rain and storms.** Light and heavy rain with its own sound, falling around the player. In storms, most lightning
  lights up the clouds; now and then a distant bolt comes down and lights the ground, and the thunder follows after a
  delay that depends on the distance.
- **Wet world** (with the optional Weather Foliage part, below). Ground darkens and shines as it gets wet, puddles form
  in heavy rain, reflect the sky, and flare with each lightning flash. Town streets get wet too. The ground dries
  slowly after the rain stops.
- **Wet characters.** The party gets wet in the rain, using the game's own wet outfits where a character has them and
  the game's wet materials for the others, including Red XIII's and Cait Sith's fur. Townsfolk near you get wet too.
  Everyone dries when the rain stops. Drizzle and rain dampen their clothes; heavy rain and thunderstorms soak them.
- **Wind.** Hair and capes move with the wind, through the game's own cloth physics. With Weather Foliage, grass,
  shrubs and trees sway, harder in storms.
- **Shelter.** Under a roof or an arch the rain stops falling on you and its sound is muffled, while it keeps falling
  outside.
- **At sea.** Out on the Tiny Bronco the ocean has its own climate, with sea mist and storms.
- **Day and night.** Time moves on: a whole day takes an hour of play by default (30 minutes or 2 hours in the
  settings). The game's own morning, day, evening and night lighting fade into each other, with the sun moving and
  changing colour, so you can play the open world at night, which the game itself rarely allows. Rain and storms come
  at night too. On clear days, morning mist and evening haze.
- **The hour on the map.** A small ring on the minimap's rim goes round like a clock's hour hand (12 at the top),
  in the time of day's colour: blue at night, pink at dawn, gold by day, orange at dusk. The minimap's frame takes a
  slight tint for the weather, and the tracker a faint one for the time of day.
- **Lights at night.** The buggy's headlights come on after dark, and Red XIII's tail flame lights the ground around him.
- **Fewer townsfolk in the rain** (optional), as people head indoors.
- **Photo mode.** The weather holds still while the game is paused: rain hangs in the air for the photo, and stays when you hide the party.
- **Elements** (optional, off by default): in rain or storms, Fire deals 20% less damage, Thunder and Quake 20% more.

The weather and the time of day only differ from the game's own where fast travel is available, so story scenes, dungeons and interiors
look as the game made them.

We built this mod with Claude (Opus 5.5, in Claude Code), which also tested it in the running game through our test
harness; the channel owner set the design and the scope. Open source, MIT licence.

## Install

Needs UE4SS 3.0.1 for FF7 Rebirth: the official 3.0.1 build, whose `UE4SS.log` starts with `Git SHA #c0a8d4c`. The
helper is a C++ mod and loads only on that build's interface. A later UE4SS build can also call itself 3.0.1 (one
player's said `c3d62246`); on it the Lua part loads, the helper does not, and the settings key does nothing. `UE4SS.log`
then has a `[Weather]` line saying the helper is not loaded.

1. Extract the release zip into your game folder (the one that contains `End`). It places the `Weather` and
   `WeatherNative` folders in `End/Binaries/Win64/ue4ss/Mods/`.
2. In `mods.txt` in that folder, add `WeatherNative : 1` and `Weather : 1` above the `Keybinds` line.

### Optional: Weather Foliage

Wet ground, puddles and plants moving in the wind need new versions of some of the game's shaders. They are built from
your own copy of the game, so the mod ships none of the game's files:

1. Close the game.
2. Run `WeatherFoliageBuilder.exe` from the release zip. It finds the game, checks that it is the version we tested, and
   writes `End/Content/Paks/~mods/zz_WeatherFoliage_P.pak`. It changes no game file.
3. To remove it, run `WeatherFoliageBuilder.exe --remove`, or delete that pak.

After a game update, run it again: it refuses a shader archive it doesn't know and removes the pak it built for the
earlier version.

## Settings

Press **Ctrl+Shift+W** in the field. The game pauses and shows a window with one row per setting. Left and right
(keys, D-pad or stick) change a setting in place; choose a row for a list of its values. Settings are kept in `Weather/settings.txt`.
If Ctrl+Shift+W does nothing, set another key there with the game closed, for example `menu_key = F8` (see the
[guide](docs/GUIDE.md#the-settings-window)).

| Setting | Values | Default |
| --- | --- | --- |
| Weather | On, Off | On |
| Rain | Normal, Often, Rarely | Normal |
| Thunderstorms | On, Off | On |
| Lightning flashes | Full, Half, Low, Off | Full |
| Weather sounds | 100% to 0% | 100% |
| Wet clothes in rain | On, Off | On |
| Fewer people in rain | On, Off | On |
| Morning mist and evening haze | On, Off | On |
| Elements follow the weather | Off, On | Off |
| Day and night | On, Off | On |
| Length of a day | 1 hour, 2 hours, 30 minutes | 1 hour |
| Time of day now | Changes by itself, Morning, Day, Evening, Night | Changes by itself |
| Time and weather on the map | On, Off | On |
| Headlights and Red XIII's flame at night | On, Off | On |
| Weather now | Changes by itself, or any weather | Changes by itself |

English and Japanese, following the game's text language.

## Fixed in 1.1.1

Each of these was checked in the game on the Steam version.

- **The screen no longer goes dark when you talk to an NPC at night**, and a battle scene that takes the camera away
  (a summon, a limit break) no longer blacks out the world or moves the clock an hour. Thanks to the players who
  reported it, and for the detailed trace.
- **Combat simulator:** entering, waiting in the party selection, changing rounds and leaving no longer bring a black
  screen or move the clock, and Chadley's talk afterwards is no longer in daylight at night.
- **Nightfall in the Grasslands** no longer flashes white.
- **A region no longer stays on morning or daylight** after a fast travel made while the time of day was changing
  over, and a night arrival no longer flashes white a few seconds later.
- **Corel:** the desert no longer stays near black all morning (Top of the Pecking Order), the coast's dawn rises
  evenly, and the Suspension Bridge at North Corel is no longer white all night.
- **Corel desert by day:** the screen no longer turns almost white from late morning at Cactuar Rock and
  nearby.
- **Junon:** the evening no longer jumps brighter at 18:00, and the ground no longer flashes daylight once a night.
- **Rain at the Grasslands Port** no longer turns wet characters white.
- The evening change no longer comes late in parts of the Grasslands.

## Known issues (1.1.1)

Found in our own testing; we are working on them.

- **Cosmo Canyon's nights are too dark** at some open spots and in the village.
- **Mt. Nibel:** at some spots the morning stays dark until about 10:30, the evening sun switches off in one step
  at 18:00, and night falls in one step at about 21:30.
- **Corel desert, at dawn:** once a day, at about 3:30 in the morning, the desert shows plain daylight for about a
  second and then returns to the dark before dawn. Nothing else changes and it passes by itself.
- **North Corel** is too bright at night, and the Old South Corel Mine shows daylight in one direction at night.
- **The Coal Mines' entrance** is brighter late in the evening than at dusk.
- **Daylight at night** at Wrack and Ruin (Junon) and at Gongaga's Training Facility; the night around Kalm is
  flatter and brighter than it should be at some spots.
- **Under Junon** is brighter at night than at noon.
- **Red XIII's tail flame is too bright up close.** At night it can light the party next to him almost white. To
  avoid it, set "Headlights and Red XIII's flame at night" to Off (this also turns off the buggy's headlights).
- **Chapter 12 restarted from Chapter Select at night** showed a white screen once in our tests.
- **Junon:** the tower walkway is quite dark at night, and the sea has a faint warm sheen.
- **The hour on the minimap** can be hidden by a quest marker on the rim at the same place.
- Not yet checked at night: the open sea on the Tiny Bronco.

## Reporting a bug

Use the Bugs tab on the [Nexus Mods page](https://www.nexusmods.com/finalfantasy7rebirth/mods/2611) or open an
[issue on GitHub](https://github.com/CaitGPT/FFVII-Rebirth-Weather/issues). Please include:

- where you were (the place name on the map) and roughly what time of day it was in the game;
- the weather at the time;
- a screenshot;
- your game version (Steam or Epic) and other mods installed;
- `End/Binaries/Win64/ue4ss/Mods/WeatherNative/WeatherNative.log`, if the game crashed or something looked wrong.

## Known limits

- Tested in the game on the Steam version 1.005 (Windows). The Epic Games version 1.005 has the same shader archive.
- Version 1.004 is checked offline only: every place the helper looks for in the game's code is found on the 1.004
  exe (`tools/check_builds.py`, `native/tests/offline_resolve.cpp`), but we have no 1.004 copy to play. Weather
  Foliage is built only from the 1.005 shader archive, so on another version its builder refuses unless the archive
  is the same, and the helper's plant and ground hooks stay off without its pak.
- Some town surfaces that aren't drawn by the game's terrain shaders stay dry (a few roofs, metal walls in Junon, the
  distant scenery), and the ground under eaves can't tell it is covered.
- A roof the game gives no collision, such as the open-sided shelter at the front of Bill's Ranch, isn't seen as
  cover: the rain falls through it.
- Under cover the rain outside costs a few more milliseconds a frame on the GPU (about 3 ms on our laptop).
- The game has no morning sky in some regions, so morning mist only shows where it does.

## How it works

- `native/` is the helper (UE4SS C++ mod): the weather director, effects, sky and fog, lightning, wet characters, wind,
  shelter, photo mode, and the values the Weather Foliage shaders read.
- `mod/Weather/` is the Lua part: the settings file and the settings window.
- `builder/` builds the Weather Foliage pak from your game's shader archive.
- [docs/DESIGN.md](docs/DESIGN.md) and [docs/RESEARCH.md](docs/RESEARCH.md): the design and the research behind it.
- [docs/HOW-IT-WORKS.md](docs/HOW-IT-WORKS.md): every part in reference form; [docs/HOW-WE-BUILT-IT.md](docs/HOW-WE-BUILT-IT.md):
  how we got there, dead ends included.

## Building from source

On Windows with Visual Studio 2022's C++ build tools and CMake:

- **The helper:** `native/Build.ps1`. It builds against UE4SS v3.0.1's sources and an import library for the UE4SS.dll
  you run; write their locations into `tools/build-config.local.json` (not in git) as the comments at the top of the
  script describe. Output: `build/native/Release/main.dll`, which goes in `ue4ss/Mods/WeatherNative/dlls/`.
- **The Weather Foliage builder:** `builder/Build-Builder.ps1`. Output: `build/builder/Release/WeatherFoliageBuilder.exe`.
  At run time it needs `dxcompiler.dll` and `dxil.dll` from Microsoft's
  [DirectX Shader Compiler](https://github.com/microsoft/DirectXShaderCompiler) 1.8.2502 beside it; the release zip
  includes them, with their licences.
- **The release zip:** `python -I tools/make_release.py <version> --dxc <folder with the two DLLs>`.

## Licence

MIT, see [LICENSE](LICENSE). The DirectX Shader Compiler files in the release zip are Microsoft's, under their own
licences (included in the zip). No game files are in this repo or the zip.

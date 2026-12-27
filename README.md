# Dynamic Weather (FINAL FANTASY VII REBIRTH)

> **1.1.3 is an experimental version.** Aerith can now call a glowing butterfly that lights the way at night, Kalm has its
> lit lamps and starry sky back, and Gongaga's sea is dark at night (see [New in 1.1.3](#new-in-113)). Day and night still
> has known issues, listed under [Known issues](#known-issues-113), and we keep working on it. Please
> [report what you see](#reporting-a-bug). Version 1.0.3, without day and night, stays available among the old files
> on Nexus Mods.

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
- **A guiding butterfly.** Press U (or both sticks) and Aerith calls up her Fleeting Familiar, which flies over to the character you control and lights the way, on foot, on a chocobo and in fights. If Aerith isn't with you, it comes from the character you control. Press again to send it away.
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
| Elements follow the weather | Off, On | Off |
| Day and night | On, Off | On |
| Length of a day | 1 hour, 2 hours, 30 minutes | 1 hour |
| Time of day now | Changes by itself, Morning, Day, Evening, Night | Changes by itself |
| Headlights and Red XIII's flame at night | On, Off | On |
| Guiding butterfly (U) | Normal, Bright, Soft, Off | Normal |
| Weather now | Changes by itself, or any weather | Changes by itself |

English and Japanese, following the game's text language.

## New in 1.1.3

Each of these was checked in the game on the Steam version. The release file then had a short check on the Epic Games
version, at Kalm: rain, a storm, night, the butterfly, the settings window and a quick change of the time of day.

- **A guiding butterfly for dark nights.** Press **U**, or click both sticks, and Aerith calls the glowing butterfly of her
  Fleeting Familiar. It flies to the character you control and follows with a soft, slightly purple light: on foot, on a
  chocobo and in fights. Press again to send it away. It helps most on rainy nights in the wilds. Its brightness is in
  the settings (Normal, Bright, Soft, Off).
- **Kalm at night** has its lit street lamps and its starry sky back, and walking out of the gate no longer flashes white.
- **The lamps at Costa del Sol's inn** light the ground around them at night.
- **Gongaga's sea** is dark at night. It used to glow like daylight from nightfall on.
- **Queen's Blood** opens normally at every hour. In the evening, at night and in the early morning the screen could stay
  black for about a minute when a match began, because the mod took the card board for a loading screen. Thanks to the
  player who reported it.
- **A time of day chosen right after another one** in the settings could leave the old light on screen, for about half a
  minute in our test. The new time now shows within seconds.

## Fixed in 1.1.2

Each of these was checked in the game. Most checks ran on the Epic Games version; the release file was then installed
and checked on the Steam version.

- **Cosmo Canyon's nights are no longer too dark**, in the village and at the open spots around it.
- **Mt. Nibel:** the mornings brighten gradually from about 5:00, and night no longer falls in one step at 21:30.
- **Red XIII's tail flame** no longer lights the party next to him almost white at night (measured while he sits; see
  Known issues).
- **The sea at night** no longer glows: the warm sheen on the water is gone, at Junon and along the Corel coast.
- **The black band on the horizon at night** is gone, in clear weather, mist and rain. Thanks to the player who
  reported it with screenshots.
- **The Grasslands at night** are dark now, like the other regions: a dark sky instead of a pale green one, no white
  glow on the sea, no black band on its horizon. The land around Kalm and Kalm itself have a night with shadows, no
  longer flat and bright (Mako Pipe Junction).
- **Nightfall and early morning in the Grasslands and around Kalm:** the white flash as night begins (about 21:30 to
  21:50) is gone, and so is the white screen as night turns to morning (about 3:30).
- **Corel desert, at dawn:** the second of plain daylight at about 3:30 in the morning is gone.
- **Night arrivals by fast travel:** the black cover that hides the change to night lighting now holds through loads
  of up to 60 seconds (20 before).

**Two settings are gone from the settings window, and what they controlled is now always on:** Morning mist and
evening haze, and Time and weather on the map. If you had one of them off in 1.1.1, it comes back on with this
version.

## Known issues (1.1.3)

Found in our own testing.

- **Grasslands and Kalm, early morning (about 3:30):** one or two frames a little brighter or darker than the rest as
  morning begins, seen in Kalm and at Eastern Seaboard Tower.
- **A few seconds of black after a fast travel at night.** After the loading screen the picture can stay black for up
  to about 6 seconds while you can already move. Seen at Cosmo Canyon; in the Grasslands it is now mostly about 1
  second (up to about 5 on the first trip after starting the game). It is the cover waiting for the night lighting.
- **A white flash after a fast travel at night, on very slow loads.** If a load takes longer than a minute, the
  picture can be white for up to 2 seconds on arrival, with the HUD still drawn. Seen in the Grasslands with an
  earlier build. We have not been able to test a load that long.
- **Dusk (18:00) at Cactuar Rock in the Corel desert, and milder near Junon's Prospect Tower:** a few bright frames as
  the sunset lighting comes in, up to about a fifth of a second. Nearly every dusk at Cactuar Rock. Also in 1.1.1.
- **Dusk (18:00) in the Grasslands:** one or two bright frames as the evening lighting comes in, seen at Bill's Ranch
  and Eastern Seaboard Tower, where the light also drops in one step; one dark frame in Kalm.
- **Cactuar Rock, at dawn:** the picture is slightly darker than the night for a second or two as day comes in, with
  one flickering frame at the end.
- **The picture stays far too bright until the game is restarted.** Seen twice at Cactuar Rock in the Corel desert,
  both times late in very long test sessions; we could not make it happen again. If you see it, restart the game, and
  please send us WeatherNative.log.
- **Red XIII's tail flame while he stands** is not verified: we could only measure it while he sits.
- **Cosmo Canyon:** two shaded spots outside the village are still dark at night.
- **Shaded ground in the Grasslands is close to black at night** at some spots, such as Jadewind Hill and Thresher
  Waterwheel, and rainy nights there are darker still. The guiding butterfly lights
  the way (U, or both sticks).
- **Gongaga's sea** is still too bright in the early morning, from about 3:30 to 4:30.
- **No moon** in the night sky, in any region.
- **Mythril Mine:** looking out of the cave at night, the land outside is in bright, hazy daylight.
- **North Corel** is too bright at night, and the Old South Corel Mine shows daylight in one direction at night.
- **The Coal Mines' entrance** is brighter late in the evening than at dusk.
- **Daylight at night** at Wrack and Ruin (Junon) and at Gongaga's Training Facility.
- **Under Junon** is brighter at night than at noon, and Junon's tower walkway is quite dark at night.
- **Chapter 12 restarted from Chapter Select at night** showed a white screen once in our tests.
- **The hour on the minimap** can be hidden by a quest marker on the rim at the same place.
- Not yet checked at night: the open sea on the Tiny Bronco.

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

## Reporting a bug

Use the Bugs tab on the [Nexus Mods page](https://www.nexusmods.com/finalfantasy7rebirth/mods/2611) or open an
[issue on GitHub](https://github.com/CaitGPT/FFVII-Rebirth-Weather/issues). Please include:

- where you were (the place name on the map) and roughly what time of day it was in the game;
- the weather at the time;
- a screenshot;
- your game version (Steam or Epic) and other mods installed;
- `End/Binaries/Win64/ue4ss/Mods/WeatherNative/WeatherNative.log`, if the game crashed or something looked wrong.

## Known limits

- Tested in the game on Windows, on the Steam and Epic Games versions 1.005. Weather Foliage was tested on the Steam
  version; the Epic Games version 1.005 has the same shader archive.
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

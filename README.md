# Dynamic Weather (FINAL FANTASY VII REBIRTH)

Changing weather in the open world, built from the game's own effects, sounds and materials: rain, heavy rain,
thunderstorms, mist, overcast skies, sea mist and sandstorms. The weather changes over time, and new weather rolls in
as a front. (The mod's files are named Weather.)

Download: [Nexus Mods](https://www.nexusmods.com/finalfantasy7rebirth/mods/2611). Videos: [the mod in action](https://www.youtube.com/watch?v=DtsmrfESpzg) and
[how an AI built it](https://www.youtube.com/watch?v=HW_iqyvIWfg).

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
- **Time of day.** On clear days, morning mist and evening haze.
- **Fewer townsfolk in the rain** (optional), as people head indoors.
- **Photo mode.** The weather holds still while the game is paused: rain hangs in the air for the photo, and stays when you hide the party. You can also
  choose a weather for photo mode only.
- **Elements** (optional, off by default): in rain or storms, Fire deals 20% less damage, Thunder and Quake 20% more.

The weather only differs from the game's own where fast travel is available, so story scenes, dungeons and interiors
look as the game made them.

We built this mod with Claude (Opus 5.5, in Claude Code), which also tested it in the running game through our test
harness; the channel owner set the design and the scope. Open source, MIT licence.

## Install

Needs UE4SS 3.0.1 for FF7 Rebirth.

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
| Weather now | Changes by itself, or any weather | Changes by itself |
| Weather in photo mode | As it is, or any weather | As it is |

English and Japanese, following the game's text language.

## Known limits

- Tested in the game on the Steam version 1.005 (Windows). The Epic Games version 1.005 has the same shader archive.
- Some town surfaces that aren't drawn by the game's terrain shaders stay dry (a few roofs, metal walls in Junon, the
  distant scenery), and the ground under eaves can't tell it is covered.
- A roof the game gives no collision, such as the open-sided shelter at the front of Bill's Ranch, isn't seen as
  cover: the rain falls through it.
- Under cover the rain outside costs a few more milliseconds a frame on the GPU (about 3 ms on our laptop).
- The game has no morning sky in some regions, so morning mist only shows where it does.

## How it works

- `native/` is the helper (UE4SS C++ mod): the weather director, effects, sky and fog, lightning, wet characters, wind,
  shelter, photo mode, and the values the Weather Foliage shaders read.
- `mod/Weather/` is the Lua part: the settings file and the Ctrl+Shift+W window.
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

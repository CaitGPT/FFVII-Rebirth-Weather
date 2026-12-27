# Weather: player guide

## What you need

- FINAL FANTASY VII REBIRTH on Windows, version 1.005. The current build was tested in the game on the Steam version;
  earlier builds on the Epic Games version. Both versions have the same shader archive. Version 1.004 should work: it
  was checked offline against the 1.004 exe, not played. Weather Foliage needs 1.005's shader archive.
- UE4SS 3.0.1 for FF7 Rebirth, installed in `End/Binaries/Win64/ue4ss/`.

## Install

1. Close the game.
2. Extract the release zip into your game folder (the one that contains `End`). This creates:
   - `End/Binaries/Win64/ue4ss/Mods/WeatherNative/dlls/main.dll` (the native helper)
   - `End/Binaries/Win64/ue4ss/Mods/Weather/Scripts/` (the settings window)
   - `WeatherFoliageBuilder/` (the optional builder, below)
3. Open `End/Binaries/Win64/ue4ss/Mods/mods.txt` and add these two lines above `Keybinds : 1`:

   ```
   WeatherNative : 1
   Weather : 1
   ```

Rain, storms, mist, sandstorms, lightning, wet characters, wind in hair and capes, shelter, townsfolk and photo mode
all work with these two parts alone.

## Optional: Weather Foliage

Wet ground, puddles, wet town streets and plants that move in the wind are changes to the game's own shaders. The mod
can't ship those, because they contain the game's code, so a small tool builds them on your PC from your own copy of
the game.

1. Close the game.
2. Run `WeatherFoliageBuilder/WeatherFoliageBuilder.exe` (double-click). It finds the game (the folder it sits in, else
   your Steam and Epic installs; if it finds more than one copy, it asks which), reads the game's global shader archive,
   checks that it is the one we tested, patches the open world's plant and ground shaders, and writes
   `End/Content/Paks/~mods/zz_WeatherFoliage_P.pak`. It changes no game file. It takes 15 seconds to a minute and
   writes `WeatherFoliageBuilder.log` beside itself.
3. Start the game.

It needs Microsoft's DirectX Shader Compiler (`dxcompiler.dll` and `dxil.dll`). The release includes both beside the
builder (DXC 1.8.2502 from Microsoft's DirectXShaderCompiler release, with Microsoft's licence files), so there is
nothing else to download. Without them it uses the Windows SDK's copies; if it finds neither, it says so and writes
nothing.

If any shader does not match what we tested, it writes no pak at all: a partial build is worse than none.

The shaders change nothing on their own. Without the Weather helper running (or with Weather switched off), they draw
the game exactly as before.

**To remove it**, run `WeatherFoliageBuilder.exe --remove`, or delete `zz_WeatherFoliage_P.pak`.

**After a game update**, remove Weather Foliage before you play: the pak holds the old version's shaders. Then run the
builder again. If the update changed the shader archive, the builder refuses it ("not the one Weather Foliage was
tested with") and writes nothing; play without Weather Foliage until a newer release supports that version. The rest
of the mod finds what it needs in the game at start-up and does not depend on the pak.

Other command-line options: `--game "<folder>"` builds for that game folder; `--out <file>` writes the pak elsewhere.

## The settings window

Press **Ctrl+Shift+W** in the field. The game pauses and shows a window with one row per setting and its value.
**Left and right** (arrow keys, A/D, the D-pad or the left stick) change the highlighted setting in place. **Choose** a
row to see a list of its values, starting on the current one; choosing a value sets it and brings the settings back,
on the same row. Choose **Close**, or press Ctrl+Shift+W again, to close it. Esc is not a Back key here: it reaches the game, which opens its Main Menu.

If Ctrl+Shift+W does nothing (another program or mod may take it), change the key: open `settings.txt` (below) with
the game closed and set `menu_key`, for example `menu_key = F8`, `menu_key = Alt+W` or `menu_key = Ctrl+F7`. Ctrl,
Shift and Alt can be joined with `+` to a letter, a digit, F1-F12, Insert, Home, End, PageUp, PageDown, Pause or
ScrollLock. UE4SS.log says which key the mod is using.

Settings are kept in `End/Binaries/Win64/ue4ss/Mods/Weather/settings.txt`. The window is in English or Japanese,
following the game's text language.

| Setting | Values (default first) | What it does |
| --- | --- | --- |
| Weather | On, Off | Off fades every change out and puts the game's own values back. |
| Rain | Normal, Often, Rarely | How often the rainy weathers come (about twice as often, or less than half as often). |
| Thunderstorms | On, Off | Off: heavy rain instead of storms. |
| Lightning flashes | Full, Half, Low, Off | Brightness of the flashes, the bolts and the light on the ground. Off: no flashes; thunder still sounds. |
| Weather sounds | 100%, 75%, 50%, 25%, 0% | Volume of the rain, wind and sandstorm sounds, the rolling thunder and the thunderclaps. |
| Wet clothes in rain | On, Off | The party, and townsfolk near you, get wet in the rain and dry when it stops: drizzle and rain dampen clothes, heavy rain and thunderstorms soak them. |
| Fewer people in rain | On, Off | Some of the passers-by in towns go out of sight while it rains (below). |
| Elements follow the weather | Off, On | In rain, heavy rain and storms, Fire damage -20%, Thunder +20%; in a sandstorm, Quake +20%. |
| Day and night | On, Off | The time of day moves on by itself: morning, day, evening, night and dawn, each fading into the next. Off: the game's own time of day. |
| Length of a day | 1 hour, 2 hours, 30 minutes | How long a whole day and night takes in play. |
| Time of day now | Changes by itself, Morning, Day, Evening, Night | Holds that time of day until you change it back or close the game. Not saved. |
| Headlights and Red XIII's flame at night | On, Off | After dark the buggy's headlights come on and Red XIII's tail flame lights the ground around him. |
| Guiding butterfly (U) | Normal, Bright, Soft, Off | How strongly Aerith's Fleeting Familiar lights the way when you call it with U or by pressing both sticks. Aerith raises her hand to call it when she is nearby; while riding or fighting it leaves her without the gesture. |
| Weather now | Changes by itself, or any weather | Sets the weather until you change it back or close the game. Not saved. |

Notes:

- **Where the weather changes.** Only where fast travel is available and the area has a climate: the open world of
  the Grasslands, Junon, Costa del Sol, Corel, the Gold Saucer desert (with the Dustbowl under the Gold Saucer), Gongaga,
  Cosmo Canyon, Nibel, the sea, and the towns in them. Story sections that lock fast travel, dungeons, interiors and the Gold Saucer keep the game's own
  weather, and so does "Weather now".
- **Day and night.** The same places as the weather: where fast travel is available. Elsewhere the game's own time
  of day stays, and when you go back to the open world the clock carries on. The mod uses the game's own morning,
  day, evening and night lighting of each region, and fades between them with the sun's height, colour and
  brightness, so a day passes gradually rather than in four steps. The weather plays over it: rain and storms come
  at night too, and clouds dim the moonlight. Junon and Corel have no night lighting of their own, and the
  Grasslands' own has a sky as light as dusk; there the evening lighting is darkened for the night. A few towns, such as Cosmo Canyon, light their streets for the day only; they
  keep their evening light through the night.
- **Always on.** Since 1.1.2 these have no setting. On clear, fair and cloudy days there is a cool mist when the sky is
  a morning sky and a warm haze at sunset. On the map, a small ring on the minimap's rim shows the hour like a clock
  (12 at the top) in the time of day's colour, and the minimap's frame and the tracker take a slight tint for the
  weather and the time.
- **Fewer people.** Only ambient crowd that the game's own tables mark as having no line, job, shop, quest or story
  role, and only out of view. About a quarter goes in drizzle, three quarters in a storm. They come back, out of view,
  when the rain stops.
- **Elements.** It changes the damage values of those spells' rows while the weather lasts, so enemies that use the
  same spells are affected too. Off by default because it changes gameplay.
- **Photo mode.** While the game is paused, the weather holds still: rain hangs in the air, and a flash under way
  stays. For a photo without the weather, turn the Weather setting off before you open photo mode.

## Advanced: the .ini files

The helper writes three files with their defaults the first time it runs, in
`End/Binaries/Win64/ue4ss/Mods/WeatherNative/`. Each line has a comment with its range. Saved changes apply in the
running game within a few seconds; delete a line to get its default back, or delete the file to get all of them back.
These are the keys a player might want to change.

`GroundWet.ini` (needs Weather Foliage):

| Key | Default | What it does |
| --- | --- | --- |
| `darken` | 0.5 | How much wet ground darkens (0.5 = half as bright) |
| `gloss` | 0.35 | Wet shine: lower is shinier |
| `dry_seconds` | 300 | Seconds for the ground to dry after the rain |
| `puddles` | 1 | Puddles in heavy rain (0 = none) |
| `puddle_threshold` | 0.64 | Lower means more ground under water (0.64 is about 15%) |
| `puddle_size` | 2.5 | Size of the puddle pattern in metres |
| `puddle_reflect` | 0.7 | How strongly puddles reflect the sky (0 = not at all) |
| `sheen` | 0 | Sky reflection on wet flat ground outside puddles, open world |
| `town_darken` | 0.6 | Darkening in towns |
| `town_sheen` | 0.35 | Sky reflection on wet town paving |

`WetCharacters.ini`:

| Key | Default | What it does |
| --- | --- | --- |
| `light_mask` | 0.03 | How wet clothes get in drizzle and rain (0.0625 = as wet as in heavy rain) |
| `tifa_full` | 1 | 1: Tifa as wet as Cloud; 0: the game's own faint wet look for her |
| `fur_gloss` | 0.5 | Wet fur on Red XIII and Cait Sith (0.3 to 0.5, lower is glossier; 0 = dry fur) |
| `npc` | 1 | Townsfolk get wet too (0 = party only) |
| `npc_radius` | 25 | Metres from the camera within which townsfolk get wet |
| `npc_max` | 12 | Most townsfolk wet at once |

`PlantWind.ini` (needs Weather Foliage):

| Key | Default | What it does |
| --- | --- | --- |
| `grass_gain` | 1.5 | How far grass leans in the wind |
| `shrub_gain` | 0.15 | How far shrubs lean |
| `tree_gain` | 0.035 | How far trees lean |
| `large_tree_gain` | 0.03 | How far trees of 12 m and up lean |
| `gust_amount` | 1.0 | Extra lean in a passing gust |
| `sway_amount` | 0.12 | Back-and-forth sway on top of the lean |
| `max_lean` | 0.3 | A plant leans at most this share of its height |
| `ramp_seconds` | 2 | Seconds for plants to follow a change in the wind |

Values outside a key's range are clamped, and the log says so.

## Uninstall

1. Delete `End/Binaries/Win64/ue4ss/Mods/Weather` and `End/Binaries/Win64/ue4ss/Mods/WeatherNative`, and the two
   lines in `mods.txt`.
2. If you built Weather Foliage, run `WeatherFoliageBuilder.exe --remove` (or delete
   `End/Content/Paks/~mods/zz_WeatherFoliage_P.pak`), then delete the `WeatherFoliageBuilder` folder.

The mod writes nothing to your save files: everything it changes lives in memory while the game runs.

## Troubleshooting

The helper writes `End/Binaries/Win64/ue4ss/Mods/WeatherNative/WeatherNative.log` (the first 2 MB of each session).
The settings window writes its lines to UE4SS's own `UE4SS.log`, starting with `[Weather]`.

- `start: Weather Native ...` and `safe point: ReceiveTick / BlueprintModifyCamera on the game thread`: the helper
  loaded and found what it needs.
- `no engine work this session`: the helper did not recognise this game version and changes nothing. Please open an
  issue with the log.
- **No weather.** Look for `context: off (...)` or `weather: stand down (...)`. `story lock (fast travel suspended)`,
  `not free roam` and `no climate here (...)` are expected: the weather only changes where fast travel is available,
  in an area with a climate. A new area's weather starts about five seconds after you arrive.
- **No wet ground, puddles or plant wind.** Check that `zz_WeatherFoliage_P.pak` is in `End/Content/Paks/~mods/`
  (without it the log says `plant wind: the Weather Foliage pak is not installed`). In
  the log, `plant wind: no hook ...` or `ground wet: no View hook ...` means the helper could not find its place in
  this game version; the rest of the mod still works. A file named `PlantWind.off` or `GroundWet.off` in the
  `WeatherNative` folder switches those parts off on purpose.
- **The builder refuses.** "not the one Weather Foliage was tested with": your game version differs from 1.005. Its log
  names the archive's hash.
- **Ctrl+Shift+W does nothing at first.** The first press after loading a save can take a few seconds to show the
  window.
- No log at all: check the `mods.txt` lines, and that UE4SS itself runs (`UE4SS.log` beside `mods.txt`).

## Conflicts

The helper and the Lua part replace no game files. Weather Foliage replaces the game's global shader archive with a
patched copy, so another mod that changes the same archive (some foliage or terrain shader mods) can't be used with it
at the same time; we haven't tried any. Remove Weather Foliage in that case: the rest of Weather works without it.

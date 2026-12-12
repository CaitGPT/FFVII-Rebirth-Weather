# Weather Foliage builder

`WeatherFoliageBuilder.exe` builds the optional Weather Foliage part of the Weather mod on the player's own PC: plants
that bend in the wind, wet ground and puddles. Those effects are changes to the game's own shaders, so the pak holds
the game's own shader bytecode. We can never publish it; every player builds it from their own copy of the game.

## What it does

1. Finds the game: the folder given with `--game`, else the game folder the exe sits in, else the Steam and Epic
   install folders. If it finds more than one copy, it asks which one.
2. Reads the global shader archive (`End/Content/ShaderArchive-Global-PCD3D_SM6.ushaderbytecode`) from the game's
   `pakchunk0-WindowsNoEditor.pak`. It only reads game files and changes none of them.
3. Stops unless the archive is the one we tested (game version 1.005, Steam and Epic are identical). After a game
   update it writes nothing until we have tested the new version.
4. Patches the open world's MassiveEnvironment shaders with the DirectX Shader Compiler: 700 mesh shaders (plant
   bend) and 24 pixel shaders (wet ground, puddles). The 16 debug-colour pixel shaders stay as they are. If any other
   shader does not match the pattern exactly, it writes no pak at all: base pass, depth pass and pixel shaders have
   to agree, and a partial build is worse than none.
5. Writes `<game>\End\Content\Paks\~mods\zz_WeatherFoliage_P.pak` (through a temporary file and a rename) and a log,
   `WeatherFoliageBuilder.log`, next to the exe.

The shaders change nothing on their own: they bend plants and wet the ground only while the Weather mod's native
helper runs and writes its values.

## Use

```
WeatherFoliageBuilder.exe                      build for the game it finds
WeatherFoliageBuilder.exe --game "<folder>"    build for that game folder
WeatherFoliageBuilder.exe --out <file>         write the pak somewhere else (testing)
WeatherFoliageBuilder.exe --remove             delete the pak it made (with --out: that file)
```

Started by double-click, it waits for Enter before the window closes. It runs at below-normal priority and takes
15 seconds to a minute, depending on what else the PC is doing.

To remove Weather Foliage, run `WeatherFoliageBuilder.exe --remove`, or delete
`End\Content\Paks\~mods\zz_WeatherFoliage_P.pak`. `--remove` deletes the file only if it is a pak holding the shader
archive.

## DirectX Shader Compiler

The builder needs `dxcompiler.dll` and `dxil.dll`, Microsoft's DirectX Shader Compiler. It loads them from its own
folder first, then from the Windows SDK (`Windows Kits\10\bin\<version>\x64`, 10.0.26100.0 first). It names the
folder and the versions it used in the log. Both DLLs are Microsoft's, under their own licence (the
DirectXShaderCompiler release's LICENSE files). The release zip includes the x64 `dxcompiler.dll` and `dxil.dll` of
Microsoft's redistributable DXC 1.8.2502 (`dxc_2025_02_20.zip`, 1.8.2502.8) with its LICENSE files. The reference output
below was made with the Windows SDK 10.0.26100.0 copies (1.8.2502.11); the bundled copies give a byte-identical pak.

## Build

`Build-Builder.ps1` configures and builds with CMake and Visual Studio 2022 (CMake from
`tools\build-config.local.json` when present, else from PATH). The output is
`build\builder\Release\WeatherFoliageBuilder.exe`, statically linked, needing nothing but Windows and the two DLLs.

## Reference

This is a port of the Python tool that built the game-tested pak (`build_foliage_test.py --mode bendwet`, with
`bend.py`, `ground_wet.py`, `archive.py`, `pakwrite.py`, `dxctool.py`). From the 1.005 archive (sha256
`a9bcc29051baf7dbf9f9f1d0a7bcad128edd701057a6e73160c920155e6d3f5b`) both produce the same bytes: 92,822,405 bytes,
sha256 `6d9ee52267333d33f8b02562cac0f5f95a7bd53e795feb1dbd2c14b21c7e0a5a`, 724 shaders replaced. The log's
per-shader lines have the Python log's format, so the two can be compared line by line.

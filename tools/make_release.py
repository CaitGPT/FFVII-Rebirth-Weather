"""Build the Weather release zip, laid out so a player extracts it into the game folder (the one that contains End).

usage: python -I tools/make_release.py VERSION [--dxc FOLDER] [--dll FILE]

Takes the built helper (build/native/Release/main.dll, or FILE: the very file the game tests ran on), the Lua mod (mod/Weather), the builder
(build/builder/Release/WeatherFoliageBuilder.exe) and builder/README.md. With --dxc, also dxcompiler.dll, dxil.dll and
their licence files from FOLDER (Microsoft's DirectX Shader Compiler release), placed next to the builder.
Checks that the helper's and the Lua mod's version strings say VERSION. Writes build/release/Weather-VERSION.zip and
prints its sha256 and contents. Ships none of the game's files and no probe or test files.
"""
import hashlib, re, sys, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MODS = "End/Binaries/Win64/ue4ss/Mods"


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def main():
    args = sys.argv[1:]
    if not args:
        sys.exit(__doc__)
    version = args[0]
    dxc = Path(args[args.index("--dxc") + 1]) if "--dxc" in args else None

    dll = Path(args[args.index("--dll") + 1]) if "--dll" in args else ROOT / "build/native/Release/main.dll"
    exe = ROOT / "build/builder/Release/WeatherFoliageBuilder.exe"
    lua = ROOT / "mod/Weather/Scripts"
    for p in (dll, exe, lua / "main.lua"):
        if not p.exists():
            sys.exit(f"missing {p}: build first (native/Build.ps1, builder/Build-Builder.ps1)")

    native_v = re.search(r'Version = "([^"]+)"', (ROOT / "native/src/dllmain.cpp").read_text(encoding="utf-8"))
    lua_v = re.search(r'local VERSION = "([^"]+)"', (lua / "main.lua").read_text(encoding="utf-8"))
    if not native_v or native_v.group(1) != version or not lua_v or lua_v.group(1) != version:
        sys.exit(f"version strings differ from {version}: helper {native_v and native_v.group(1)}, "
                 f"Lua {lua_v and lua_v.group(1)} (and rebuild the helper after changing it)")

    files = [(dll, f"{MODS}/WeatherNative/dlls/main.dll")]
    files += [(p, f"{MODS}/Weather/Scripts/{p.name}") for p in sorted(lua.glob("*.lua"))]
    files += [(exe, "WeatherFoliageBuilder/WeatherFoliageBuilder.exe"),
              (ROOT / "builder/README.md", "WeatherFoliageBuilder/README.md"),
              (ROOT / "README.md", "Weather-README.md")]
    if dxc:
        for n in ("dxcompiler.dll", "dxil.dll"):
            files.append((dxc / n, f"WeatherFoliageBuilder/{n}"))
        for lic in sorted(set(dxc.glob("LICENSE*")) | set(dxc.glob("*.txt"))):
            files.append((lic, f"WeatherFoliageBuilder/DirectXShaderCompiler-{lic.name}"))

    out = ROOT / f"build/release/Weather-{version}.zip"
    out.parent.mkdir(parents=True, exist_ok=True)
    tmp = out.with_suffix(".tmp")
    with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED) as z:
        for src, arc in files:
            z.write(src, arc)
    tmp.replace(out)
    print(f"{out}  sha256 {sha(out)}  {out.stat().st_size} bytes")
    for src, arc in files:
        print(f"  {arc}  {sha(src)[:16]}")


if __name__ == "__main__":
    main()

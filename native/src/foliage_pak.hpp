// Weather Native: is the Weather Foliage pak installed?
// The plant tag, plant wind and wet ground only feed the patched shaders in zz_WeatherFoliage_P.pak; without it they
// have no purpose, and their View writes go to words that are padding only in the View layout those shaders were built
// for. The builder writes the pak only from the shader archive it was tested with (1.005), so hooking only when the pak
// is there keeps these writes off any other build (1.004 and later patches) unless its shaders are the same.
#pragma once
#include <Windows.h>
#include <filesystem>
#include <string>

namespace WeatherNative::FoliagePak
{
    // <game>\End\Content\Paks\~mods\zz_WeatherFoliage_P.pak, from the running exe (<game>\End\Binaries\Win64\...).
    inline std::filesystem::path Path()
    {
        wchar_t exe[MAX_PATH * 2]{};
        GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
        const std::filesystem::path end = std::filesystem::path(exe).parent_path().parent_path().parent_path();
        return end / L"Content" / L"Paks" / L"~mods" / L"zz_WeatherFoliage_P.pak";
    }

    inline bool Installed()
    {
        std::error_code ec;
        return std::filesystem::is_regular_file(Path(), ec);
    }
}

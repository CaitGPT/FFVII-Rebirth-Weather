// WetCharacters.ini: tuning for wet characters (wet_extra.hpp), GroundWet-style. The file sits in the WeatherNative
// mod folder; a default one is written on first use. Re-read on the game thread when its timestamp changes (one
// GetFileAttributesEx every 2 s, a few microseconds). Out-of-range values are clamped and reported in the log.
#pragma once
#include <Windows.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace WeatherNative { void Log(const std::string& line); }

namespace WeatherNative::WetConfig
{
    struct ParamDef { const char* key; float def, lo, hi; const char* help; };
    enum : size_t { Enabled, LightMask, TifaFull, FurGloss, Npc, NpcRadius, NpcMax, BudgetMs, LogElements, Count };
    inline constexpr ParamDef kParams[Count] = {
        {"enabled", 1.f, 0.f, 1.f,
         "1 = wet characters built here (all party members, townsfolk). 0 = the old way: the game's own wet packs for "
         "Cloud, Barret, Tifa and Yuffie only"},
        {"light_mask", 0.03f, 0.004f, 0.0625f,
         "Wetness mask value at the \"light\" level. The game's shader saturates at 0.0625 (= fully wet); 0.03 is about "
         "half as wet"},
        {"tifa_full", 1.f, 0.f, 1.f,
         "Tifa at \"full\": 1 = as wet as Cloud (our masks over her wet pack), 0 = the game's faint Gongaga pack as it is"},
        {"fur_gloss", 0.5f, 0.f, 0.5f,
         "wet fur (Red XIII, Cait Sith, the moogle): its roughness while wet, 0.3 / 0.4 / 0.5 (the game's constant "
         "textures; lower = glossier). 0 = leave fur dry"},
        {"npc", 1.f, 0.f, 1.f, "1 = townsfolk near the camera get wet too"},
        {"npc_radius", 25.f, 5.f, 60.f, "metres from the camera within which townsfolk get wet (they dry at +5 m)"},
        {"npc_max", 12.f, 0.f, 40.f, "most townsfolk wet at once (nearest first)"},
        {"budget_ms", 0.25f, 0.05f, 2.f,
         "game-thread time per frame for building and swapping wet materials (one step always runs)"},
        {"log_elements", 1.f, 0.f, 1.f, "1 = log which elements of each party member were made wet"},
    };

    inline float values[Count] = {};
    inline bool loaded = false;
    inline std::wstring path;
    inline FILETIME stamp{};
    inline double last_poll = -100;

    inline float Get(size_t i) { return loaded ? values[i] : kParams[i].def; }

    inline void Parse(const std::string& text, float out[Count], std::string& report)
    {
        for (size_t i = 0; i < Count; ++i) out[i] = kParams[i].def;
        auto trim = [](std::string s) {
            const size_t a = s.find_first_not_of(" \t\r\n");
            if (a == std::string::npos) return std::string();
            return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
        };
        size_t pos = 0;
        int line_no = 0;
        while (pos <= text.size()) {
            size_t end = text.find('\n', pos);
            if (end == std::string::npos) end = text.size();
            std::string line = text.substr(pos, end - pos);
            pos = end + 1;
            ++line_no;
            const size_t c = line.find_first_of("#;");
            if (c != std::string::npos) line.resize(c);
            line = trim(line);
            if (line.empty() || line[0] == '[') continue;
            const size_t eq = line.find('=');
            if (eq == std::string::npos) { report += " line " + std::to_string(line_no) + ": no '='"; continue; }
            const std::string key = trim(line.substr(0, eq)), val = trim(line.substr(eq + 1));
            size_t k = 0;
            while (k < Count && key != kParams[k].key) ++k;
            if (k == Count) { report += " unknown key '" + key + "'"; continue; }
            char* stop = nullptr;
            const float v = std::strtof(val.c_str(), &stop);
            if (val.empty() || !stop || *stop || !std::isfinite(v)) { report += " " + key + ": not a number"; continue; }
            out[k] = v < kParams[k].lo ? kParams[k].lo : (v > kParams[k].hi ? kParams[k].hi : v);
            if (k == FurGloss && v > 0 && out[k] < 0.3f) out[k] = 0.3f;   // the lowest constant the game has
            if (out[k] != v) report += " " + key + " clamped to " + std::to_string(out[k]);
        }
    }

    inline std::string DefaultText()
    {
        std::string s =
            "# Weather Native: wet characters. Saved changes apply in the running game within a few seconds.\n"
            "# Delete a line to get its default back. Drizzle and rain use light, heavy rain and storms full.\n\n";
        char buf[512];
        for (const auto& p : kParams) {
            std::snprintf(buf, sizeof buf, "# %s (%g to %g)\n%s = %g\n\n", p.help, p.lo, p.hi, p.key, p.def);
            s += buf;
        }
        return s;
    }

    inline std::filesystem::path ModFolder()
    {
        wchar_t p[MAX_PATH]{};
        HMODULE self{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&ModFolder), &self);
        GetModuleFileNameW(self, p, MAX_PATH);
        return std::filesystem::path(p).parent_path().parent_path();   // ...\WeatherNative\dlls\main.dll
    }

    inline bool ReadAll(const std::wstring& file, std::string& out)
    {
        HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER size{};
        bool ok = GetFileSizeEx(h, &size) && size.QuadPart < (1 << 20);
        if (ok) {
            out.resize(size_t(size.QuadPart));
            DWORD got = 0;
            ok = out.empty() || (ReadFile(h, out.data(), DWORD(out.size()), &got, nullptr) && got == out.size());
        }
        CloseHandle(h);
        return ok;
    }

    inline void Load(bool log_always)
    {
        std::string text, report;
        float v[Count];
        const bool read = ReadAll(path, text);
        if (read) Parse(text, v, report);
        else for (size_t i = 0; i < Count; ++i) v[i] = kParams[i].def;
        bool changed = !loaded;
        for (size_t i = 0; i < Count; ++i) if (values[i] != v[i]) { changed = true; values[i] = v[i]; }
        loaded = true;
        if (!changed && !log_always && report.empty()) return;
        std::string line = read ? "wet characters: settings from WetCharacters.ini:" : "wet characters: WetCharacters.ini not readable; defaults:";
        for (size_t i = 0; i < Count; ++i) {
            char b[64];
            std::snprintf(b, sizeof b, " %s %g", kParams[i].key, values[i]);
            line += b;
        }
        if (!report.empty()) line += ". Problems:" + report;
        Log(line);
    }

    // Call from the game thread about once a second; returns true when the values changed.
    inline bool Poll(double now)
    {
        if (loaded && now - last_poll < 2.0) return false;
        last_poll = now;
        if (path.empty()) {
            path = (ModFolder() / "WetCharacters.ini").wstring();
            if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
                const std::string text = DefaultText();
                HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (h != INVALID_HANDLE_VALUE) {
                    DWORD put = 0;
                    WriteFile(h, text.data(), DWORD(text.size()), &put, nullptr);
                    CloseHandle(h);
                    Log("wet characters: wrote WetCharacters.ini with the defaults");
                }
            }
        }
        WIN32_FILE_ATTRIBUTE_DATA a{};
        const bool have = GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a) != 0;
        if (loaded && (!have || CompareFileTime(&a.ftLastWriteTime, &stamp) == 0)) return false;
        if (have) stamp = a.ftLastWriteTime;
        float before[Count];
        for (size_t i = 0; i < Count; ++i) before[i] = values[i];
        const bool first = !loaded;
        Load(first);
        if (first) return true;
        for (size_t i = 0; i < Count; ++i) if (before[i] != values[i]) return true;
        return false;
    }
}

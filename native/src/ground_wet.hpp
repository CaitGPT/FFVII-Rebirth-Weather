// Weather Native: wet ground for build F ("wet ground everywhere").
//
// The open world's terrain, rock, cliffs, paths, roads and buildings are MassiveEnvironment instances; their pixel
// shaders (global shader archive) have no wetness input. Build F (foliage-test tools\ground_wet.py, the optional
// "Weather Foliage" pak built on the player's machine) patches the 24 MassiveEnvironment base-pass pixel shaders to
// darken the base colour and lower the roughness they write into the G-buffer, by values read from padding of the
// View uniform buffer. This file writes those values, on plant_wind.hpp's View fill hook (one hook for both):
//
//   View + 0x1288  magic 0x54455721 ("!WET")   without it the shaders store exactly the vanilla values
//   View + 0x128C  wet     darkening amount 0..1 (dries slowly: dry_seconds)
//   View + 0x11D8  film    gloss amount 0..1 (the water film: wet^film_power, so it goes before the darkening)
//   View + 0x11DC  darken, 0x0DC8 gloss, 0x0DCC floor, 0x0AAC vertical, 0x0CEC foliage, 0x0B2C ssr  (GroundWet.ini)
//   Puddles (flat ground, opaque surfaces; derived here from GroundWet.ini and the ground's wetness):
//   View + 0x04EC  pcover  1 - noise threshold: 0 = no puddles (the shader then skips its puddle code); a zeroed
//                          word can only mean no puddles
//   View + 0x10DC  pfreq   1 / puddle cell size in cm;  0x10EC psoft  1 / edge width;  0x10FC pdark  albedo loss
//   View + 0x044C  prefl   fake sky reflection strength;  0x045C ppow  its Fresnel power;
//   View + 0x04BC, 0x04CC, 0x04DC  ptr, ptg, ptb  the reflection tint (an albedo the game's lighting then scales)
//   Puddles start once the ground's wetness passes puddle_start and grow from the noise peaks as it rises, so they
//   fill after the film and dry before it.
//   View + 0x046C  sheen   wet-film sky reflection outside the puddles (shader build v4; v3 shaders never read it)
//
// Towns (v4): Kalm, Junon, Under Junon, Costa del Sol, North Corel, Gongaga, Cosmo Canyon and Nibelheim are drawn by
// the same MassiveEnvironment shaders, but their paving and walls are dark, rough stone, so the open-world look reads
// as dry there. In those locations (SetPlace, from Context) the town_* values replace darken, gloss and vertical, and
// town_sheen adds the wet-film reflection; the switch fades over kTownFade seconds. Outside them the words are exactly
// the open-world (v3) values and the sheen word is 0, which the v4 shaders turn into v3's output bit for bit.
//
// All are true padding of FViewUniformShaderParameters by the game's own member registrations (typed scan, identical
// on Epic and Steam 1.005), and none is a word plant_wind.hpp writes. Same list as ground_wet.py SLOTS.
//
// Set() takes the core's Wetness channel (0..1) from the game thread each tick. The ground follows a rise at once
// (the channel already ramps) and dries no faster than 1 / dry_seconds per second. Set(x, true) jumps (restore).
// GroundWet.off in the WeatherNative folder at start-up: no listener, the View stays vanilla for these words.
// GroundWet.debug: a demonstration cycle that ignores Set(): dry 15 s, wet 20 s, half 15 s, repeating, with hard
// switches so dry and wet frames can be compared from one camera; the file may list its own "amount seconds" lines.
// GroundWet.ini: the six shader values, the two drying values, the eleven puddle values and the five sheen and town
// values, re-read within a second.
#pragma once
#include <Windows.h>

#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>

#include "plant_wind.hpp"

namespace WeatherNative::GroundWet
{
    bool Install();                                    // once, after PlantWind::Install()
    void Set(float wetness, bool immediate = false);  // game thread; 0..1; immediate = no slow drying (restore)
    void SetPlace(const std::string& location);       // game thread; Context's location ("1110-KALMT"), before Set
    std::string Status();

    namespace Pure
    {
        constexpr uint32_t kMagic = 0x54455721u;   // "!WET"
        constexpr uint32_t kOffMagic = 0x1288, kOffWet = 0x128C, kOffFilm = 0x11D8;
        constexpr uint32_t kOffPcover = 0x04EC, kOffPfreq = 0x10DC, kOffPsoft = 0x10EC, kOffPdark = 0x10FC;
        constexpr uint32_t kOffPrefl = 0x044C, kOffPpow = 0x045C, kOffPtr = 0x04BC, kOffPtg = 0x04CC, kOffPtb = 0x04DC;
        constexpr uint32_t kOffSheen = 0x046C;   // v4; padding after HMDViewNoRollUp (typed scan, Epic = Steam)
        constexpr size_t kPuddleWords = 9;
        inline constexpr uint32_t kPuddleOffsets[kPuddleWords] = {kOffPcover, kOffPfreq, kOffPsoft, kOffPdark, kOffPrefl,
                                                                  kOffPpow,   kOffPtr,   kOffPtg,   kOffPtb};

        struct ParamDef { const char* key; float def, lo, hi; const char* help; };
        constexpr size_t kShaderParams = 6, kParamCount = 24, kDrySeconds = 6, kFilmPower = 7;
        constexpr size_t kDarken = 0, kGloss = 1, kVertical = 3;
        constexpr size_t kPuddles = 8, kPuddleSize = 9, kPuddleThreshold = 10, kPuddleSoft = 11, kPuddleDarken = 12,
                         kPuddleStart = 13, kPuddleReflect = 14, kPuddleFresnel = 15, kPuddleTint = 16;   // 16..18 rgb
        constexpr size_t kSheen = 19, kTownDarken = 20, kTownGloss = 21, kTownVertical = 22, kTownSheen = 23;
        constexpr float kTownFade = 3.f;   // seconds for the town values to fade in or out at a town's edge
        inline constexpr uint32_t kParamOffsets[kShaderParams] = {0x11DC, 0x0DC8, 0x0DCC, 0x0AAC, 0x0CEC, 0x0B2C};
        inline constexpr ParamDef kParams[kParamCount] = {
            {"darken", 0.5f, 0.f, 1.f, "albedo loss of a fully wet, porous, upward-facing surface (0.5 = half as bright)"},
            {"gloss", 0.35f, 0.f, 1.f, "wet roughness = min(dry, floor + gloss * dry): lower = shinier"},
            {"floor", 0.08f, 0.f, 1.f, "the smallest wet roughness"},
            {"vertical", 0.45f, 0.f, 1.f, "how wet vertical faces get compared with flat ground (overhangs stay dry)"},
            {"foliage", 0.4f, 0.f, 1.f, "scale for alpha-tested surfaces: grass, leaves, fences"},
            {"ssr", 0.0f, 0.f, 1.f, "also set the game's own wet flag (its reflections treat the pixel as wet); 0 = off"},
            {"dry_seconds", 300.f, 0.f, 3600.f, "seconds for the ground to dry from fully wet (0 = with the weather)"},
            {"film_power", 2.0f, 1.f, 8.f, "the shine is wet^film_power: it comes after the darkening and goes first"},
            {"puddles", 1.0f, 0.f, 1.f, "puddles on flat ground in heavy rain (0 = none)"},
            {"puddle_size", 2.5f, 0.5f, 20.f, "puddle pattern scale in metres (one noise cell)"},
            {"puddle_threshold", 0.64f, 0.3f, 0.95f, "lower = more ground under water at full rain (0.64: about 15%)"},
            {"puddle_soft", 0.04f, 0.005f, 0.5f, "edge softness (noise units): higher = wider, softer shorelines"},
            {"puddle_darken", 0.15f, 0.f, 1.f, "extra darkening of the ground under standing water"},
            {"puddle_start", 0.6f, 0.f, 0.99f, "ground wetness at which puddles start (they are full at 1)"},
            {"puddle_reflect", 0.7f, 0.f, 1.f, "how strongly puddles reflect the sky at low view angles (0 = not at all)"},
            {"puddle_fresnel", 4.0f, 0.5f, 16.f, "Fresnel power: lower = the reflection also shows when looking down more"},
            {"puddle_tint_r", 0.70f, 0.f, 1.f, "colour of the reflected sky, red (lit by the game: dims at dusk, in shade)"},
            {"puddle_tint_g", 0.74f, 0.f, 1.f, "colour of the reflected sky, green"},
            {"puddle_tint_b", 0.80f, 0.f, 1.f, "colour of the reflected sky, blue"},
            {"sheen", 0.0f, 0.f, 1.f, "the same sky reflection on wet flat ground outside puddles, open world (0 = none)"},
            {"town_darken", 0.6f, 0.f, 1.f, "darken in towns (dark, rough stone paving needs more to read as wet)"},
            {"town_gloss", 0.25f, 0.f, 1.f, "gloss in towns: lower = shinier wet paving"},
            {"town_vertical", 0.55f, 0.f, 1.f, "vertical in towns: how wet walls get compared with the paving"},
            {"town_sheen", 0.35f, 0.f, 1.f, "sheen in towns: wet paving and stairs catch the sky at low angles"},
        };

        // The town locations (Context's GetCurrentLocation_End2 names, from the field level folders): their streets
        // and buildings are MassiveEnvironment too, but stone.
        inline constexpr const char* kTowns[] = {"1110-KALMT", "1310-JNONV", "1350-JNONT", "2110-COSTT",
                                                  "2260-CORLV", "2410-GONGV", "2510-CSMOC", "2610-NIBLT"};
        inline bool IsTown(const std::string& location)
        {
            for (const char* t : kTowns) {
                const size_t n = std::strlen(t);
                if (location.size() != n) continue;
                size_t i = 0;
                while (i < n && std::toupper(static_cast<unsigned char>(location[i])) == t[i]) ++i;
                if (i == n) return true;
            }
            return false;
        }

        // "key = value" lines ('#' or ';' starts a comment) on top of the defaults; `report` lists problems.
        inline void ParseIni(const std::string& text, float out[kParamCount], std::string& report)
        {
            for (size_t i = 0; i < kParamCount; ++i) out[i] = kParams[i].def;
            auto trim = [](std::string s) {
                const size_t a = s.find_first_not_of(" \t\r\n");
                if (a == std::string::npos) return std::string();
                return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
            };
            size_t pos = 0;
            int lineNo = 0;
            while (pos <= text.size()) {
                size_t end = text.find('\n', pos);
                if (end == std::string::npos) end = text.size();
                std::string line = text.substr(pos, end - pos);
                pos = end + 1;
                ++lineNo;
                const size_t c = line.find_first_of("#;");
                if (c != std::string::npos) line.resize(c);
                line = trim(line);
                if (line.empty() || line[0] == '[') continue;
                const size_t eq = line.find('=');
                if (eq == std::string::npos) { report += " line " + std::to_string(lineNo) + ": no '='"; continue; }
                const std::string key = trim(line.substr(0, eq)), val = trim(line.substr(eq + 1));
                size_t k = 0;
                while (k < kParamCount && key != kParams[k].key) ++k;
                if (k == kParamCount) { report += " unknown key '" + key + "'"; continue; }
                char* stop = nullptr;
                const float v = std::strtof(val.c_str(), &stop);
                if (val.empty() || !stop || *stop || !std::isfinite(v)) { report += " " + key + ": not a number"; continue; }
                out[k] = v < kParams[k].lo ? kParams[k].lo : (v > kParams[k].hi ? kParams[k].hi : v);
                if (out[k] != v) report += " " + key + " clamped to " + std::to_string(out[k]);
            }
        }

        inline std::string DefaultIni()
        {
            std::string s =
                "# Weather Native: wet ground tuning (needs the Weather Foliage pak with wet ground).\n"
                "# Saved changes apply in the running game within a second. Delete a line to get its default back.\n\n";
            char buf[256];
            for (const auto& p : kParams) {
                std::snprintf(buf, sizeof buf, "# %s (%g to %g)\n%s = %g\n\n", p.help, p.lo, p.hi, p.key, p.def);
                s += buf;
            }
            return s;
        }

        // GroundWet.debug: "amount seconds" per line (up to 8); default dry 15 s, wet 20 s, half 15 s.
        struct Phase { float amount, seconds; };
        constexpr size_t kMaxPhases = 8;
        inline size_t ParsePhases(const std::string& text, Phase out[kMaxPhases])
        {
            size_t n = 0, pos = 0;
            while (pos < text.size() && n < kMaxPhases) {
                size_t end = text.find('\n', pos);
                if (end == std::string::npos) end = text.size();
                const std::string line = text.substr(pos, end - pos);
                pos = end + 1;
                char* e1 = nullptr;
                const float a = std::strtof(line.c_str(), &e1);
                if (e1 == line.c_str()) continue;
                char* e2 = nullptr;
                const float t = std::strtof(e1, &e2);
                if (e2 == e1 || !std::isfinite(a) || !std::isfinite(t) || t <= 0) continue;
                out[n++] = {a < 0 ? 0.f : (a > 1 ? 1.f : a), t > 3600 ? 3600.f : t};
            }
            if (n == 0) {
                out[0] = {0.f, 15.f};
                out[1] = {1.f, 20.f};
                out[2] = {0.5f, 15.f};
                n = 3;
            }
            return n;
        }

        inline float Clamp01(float v) { return v > 0.f ? (v < 1.f ? v : 1.f) : 0.f; }   // NaN -> 0

        struct Wet
        {
            std::atomic<uint64_t> amounts{0};        // float bits: wet low, film high (what the render thread writes)
            std::atomic<uint32_t> param[kParamCount];
            std::atomic<bool> debug{false};
            Phase phases[kMaxPhases] = {};            // debug cycle; written before `debug` is set, then read-only
            size_t phaseCount = 0;
            double debugStart = 0;
            std::atomic<float> target{0};             // the last Set() value (Status)
            float ground = 0;                         // game thread only (Set): the ground's wetness after drying
            double lastSet = 0;
            bool inTown = false;                      // game thread only (SetPlace)
            float townMix = 0;                        // game thread only: 0 open world .. 1 town, fades kTownFade s
            std::atomic<float> town{0};               // townMix for the render thread

            Wet()
            {
                for (size_t i = 0; i < kParamCount; ++i) SetParam(i, kParams[i].def);
            }
            void SetParam(size_t i, float v)
            {
                uint32_t b;
                std::memcpy(&b, &v, 4);
                param[i].store(b, std::memory_order_relaxed);
            }
            float Param(size_t i) const
            {
                const uint32_t b = param[i].load(std::memory_order_relaxed);
                float v;
                std::memcpy(&v, &b, 4);
                return v;
            }
        };

        inline uint64_t PackPair(float lo, float hi) { return PlantWind::Pure::PackPair(lo, hi); }
        inline void UnpackPair(uint64_t v, float& lo, float& hi) { PlantWind::Pure::UnpackPair(v, lo, hi); }

        inline float Film(const Wet& w, float wet)
        {
            const float p = w.Param(kFilmPower);
            return Clamp01(std::pow(Clamp01(wet), p >= 1.f ? p : 1.f));
        }

        // Game thread. `now` in seconds. The ground follows a rise at once and dries at most 1 / dry_seconds per s.
        inline void SetWet(Wet& w, float wetness, bool immediate, double now)
        {
            const float t = Clamp01(wetness);
            double dt = w.lastSet > 0 ? now - w.lastSet : 0;
            dt = dt > 0 ? (dt < 1 ? dt : 1) : 0;   // a hitch or a pause never dries the ground at once
            w.lastSet = now;
            w.target.store(t, std::memory_order_relaxed);
            const float dry = w.Param(kDrySeconds);
            if (immediate || t >= w.ground || dry <= 0.f) w.ground = t;
            else {
                const float down = w.ground - float(dt / dry);
                w.ground = down > t ? down : t;
            }
            const float tm = w.inTown ? 1.f : 0.f;
            if (immediate) w.townMix = tm;
            else if (w.townMix < tm) w.townMix = std::fmin(tm, w.townMix + float(dt) / kTownFade);
            else if (w.townMix > tm) w.townMix = std::fmax(tm, w.townMix - float(dt) / kTownFade);
            w.town.store(w.townMix, std::memory_order_relaxed);
            w.amounts.store(PackPair(w.ground, Film(w, w.ground)), std::memory_order_release);
        }

        inline void SetPlace(Wet& w, const std::string& location) { w.inTown = IsTown(location); }

        // An open-world value blended toward its town value; exactly the open-world value at mix 0 (and NaN mix).
        inline float Blend(float open, float town, float mix)
        {
            if (!(mix > 0.f)) return open;
            if (mix >= 1.f) return town;
            return open + (town - open) * mix;
        }

        // The six shader words: darken, gloss and vertical move to their town values in towns.
        inline float ShaderWord(const Wet& w, size_t i, float mix)
        {
            switch (i) {
            case kDarken: return Blend(w.Param(kDarken), w.Param(kTownDarken), mix);
            case kGloss: return Blend(w.Param(kGloss), w.Param(kTownGloss), mix);
            case kVertical: return Blend(w.Param(kVertical), w.Param(kTownVertical), mix);
            default: return w.Param(i);
            }
        }
        inline float SheenWord(const Wet& w, float mix) { return Clamp01(Blend(w.Param(kSheen), w.Param(kTownSheen), mix)); }

        // The puddle words for a ground wetness: cover = 1 - threshold (0 = none), 1/cell size in cm, 1/edge width,
        // darkening, reflection strength, Fresnel power, tint r, g, b.
        inline void PuddleWords(const Wet& w, float wet, float out[kPuddleWords])
        {
            const float start = w.Param(kPuddleStart);
            float a = start < 1.f ? (wet - start) / (1.f - start) : 0.f;
            a = Clamp01(a) * Clamp01(w.Param(kPuddles));
            const float thr = w.Param(kPuddleThreshold);
            out[0] = a > 0.f ? a * (1.f - thr) : 0.f;
            const float size = w.Param(kPuddleSize), soft = w.Param(kPuddleSoft);
            out[1] = size > 0.f ? 1.f / (size * 100.f) : 0.f;
            out[2] = soft > 0.f ? 1.f / soft : 0.f;
            out[3] = Clamp01(w.Param(kPuddleDarken));
            out[4] = Clamp01(w.Param(kPuddleReflect));
            const float pw = w.Param(kPuddleFresnel);
            out[5] = pw >= 0.5f ? (pw <= 16.f ? pw : 16.f) : 0.5f;   // NaN -> 0.5 (the shader clamps the same way)
            for (size_t i = 0; i < 3; ++i) out[6 + i] = Clamp01(w.Param(kPuddleTint + i));
        }

        // Render thread, after each View fill. Returns 1 if written, -1 if our words were cleared, 0 if untouched.
        inline int WriteView(Wet& w, uint8_t* view, double now)
        {
            float wet, film;
            UnpackPair(w.amounts.load(std::memory_order_acquire), wet, film);
            if (w.debug.load(std::memory_order_acquire) && w.phaseCount) {
                double cycle = 0;
                for (size_t i = 0; i < w.phaseCount; ++i) cycle += w.phases[i].seconds;
                double at = std::fmod(now - w.debugStart, cycle);
                if (!(at >= 0)) at = 0;
                size_t ph = 0;
                while (ph + 1 < w.phaseCount && at >= w.phases[ph].seconds) at -= w.phases[ph++].seconds;
                wet = w.phases[ph].amount;
                film = Film(w, wet);
            }
            wet = Clamp01(wet);
            film = Clamp01(film);
            if (wet > 0.f || film > 0.f) {
                const float mix = w.town.load(std::memory_order_relaxed);
                std::memcpy(view + kOffMagic, &kMagic, 4);
                std::memcpy(view + kOffWet, &wet, 4);
                std::memcpy(view + kOffFilm, &film, 4);
                for (size_t i = 0; i < kShaderParams; ++i) {
                    const float v = ShaderWord(w, i, mix);
                    std::memcpy(view + kParamOffsets[i], &v, 4);
                }
                float pw[kPuddleWords];
                PuddleWords(w, wet, pw);
                for (size_t i = 0; i < kPuddleWords; ++i) std::memcpy(view + kPuddleOffsets[i], &pw[i], 4);
                const float sh = SheenWord(w, mix);
                std::memcpy(view + kOffSheen, &sh, 4);
                return 1;
            }
            uint32_t m;
            std::memcpy(&m, view + kOffMagic, 4);
            if (m != kMagic) return 0;
            std::memset(view + kOffMagic, 0, 4);   // ours: back to the zero padding
            std::memset(view + kOffWet, 0, 4);
            std::memset(view + kOffFilm, 0, 4);
            for (size_t i = 0; i < kShaderParams; ++i) std::memset(view + kParamOffsets[i], 0, 4);
            for (uint32_t o : kPuddleOffsets) std::memset(view + o, 0, 4);
            std::memset(view + kOffSheen, 0, 4);
            return -1;
        }
    }

    namespace Detail
    {
        inline Pure::Wet wet;
        inline std::atomic<bool> listening{false};
        inline std::string state = "not installed";   // written only by Install
        inline std::atomic<uint64_t> written{0}, cleared{0}, faults{0};
        inline double qpcScale = 0;

        inline double NowSeconds()
        {
            LARGE_INTEGER t;
            QueryPerformanceCounter(&t);
            return double(t.QuadPart) * qpcScale;
        }

        inline void OnView(uint8_t* view)
        {
            __try {
                const int r = Pure::WriteView(wet, view, NowSeconds());
                if (r > 0) ++written;
                else if (r < 0) ++cleared;
            }
            __except (EXCEPTION_EXECUTE_HANDLER) { ++faults; }
        }

        inline std::filesystem::path ModFolder()
        {
            wchar_t path[MAX_PATH]{};
            HMODULE self{};
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&OnView), &self);
            GetModuleFileNameW(self, path, MAX_PATH);
            return std::filesystem::path(path).parent_path().parent_path();   // ...\WeatherNative\dlls\main.dll
        }

        // ---- GroundWet.ini: read at start-up and whenever it changes (BelowNormal thread, 1 s poll) ----
        inline std::wstring iniPath;
        inline std::mutex iniMutex;
        inline std::string iniState = "defaults";   // guarded by iniMutex

        inline void LoadIni(bool logAlways)
        {
            std::string text, report, line;
            float v[Pure::kParamCount];
            if (!PlantWind::Detail::ReadText(iniPath, text)) {
                for (size_t i = 0; i < Pure::kParamCount; ++i) v[i] = Pure::kParams[i].def;
                line = "ground wet: GroundWet.ini not readable; using the defaults";
            } else {
                Pure::ParseIni(text, v, report);
                line = "ground wet: settings from GroundWet.ini:";
                for (size_t i = 0; i < Pure::kParamCount; ++i) {
                    char b[64];
                    std::snprintf(b, sizeof b, " %s %g", Pure::kParams[i].key, v[i]);
                    line += b;
                }
                if (!report.empty()) line += ". Problems:" + report;
            }
            bool changed = false;
            for (size_t i = 0; i < Pure::kParamCount; ++i)
                if (wet.Param(i) != v[i]) { changed = true; wet.SetParam(i, v[i]); }
            {
                std::lock_guard guard(iniMutex);
                SYSTEMTIME st;
                GetLocalTime(&st);
                char b[96];
                std::snprintf(b, sizeof b, "GroundWet.ini read %02d:%02d:%02d%s", st.wHour, st.wMinute, st.wSecond,
                              report.empty() ? "" : " (with problems, see the log)");
                iniState = b;
            }
            if (changed || logAlways || !report.empty()) Log(line);
        }

        inline DWORD WINAPI IniWatcher(void*)
        {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            FILETIME last{};
            WIN32_FILE_ATTRIBUTE_DATA a;
            if (GetFileAttributesExW(iniPath.c_str(), GetFileExInfoStandard, &a)) last = a.ftLastWriteTime;
            for (;;) {
                Sleep(1000);
                if (!GetFileAttributesExW(iniPath.c_str(), GetFileExInfoStandard, &a)) continue;
                if (CompareFileTime(&a.ftLastWriteTime, &last) == 0) continue;
                last = a.ftLastWriteTime;
                Sleep(200);   // let the editor finish writing
                LoadIni(false);
            }
        }

        inline void StartSettings(const std::filesystem::path& folder)
        {
            iniPath = (folder / "GroundWet.ini").wstring();
            if (GetFileAttributesW(iniPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
                const std::string text = Pure::DefaultIni();
                HANDLE h = CreateFileW(iniPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (h != INVALID_HANDLE_VALUE) {
                    DWORD put = 0;
                    WriteFile(h, text.data(), DWORD(text.size()), &put, nullptr);
                    CloseHandle(h);
                    Log("ground wet: wrote GroundWet.ini with the defaults (edit it while the game runs to tune the look)");
                }
            }
            LoadIni(true);
            if (HANDLE t = CreateThread(nullptr, 0, &IniWatcher, nullptr, 0, nullptr)) CloseHandle(t);
            else Log("ground wet: could not start the GroundWet.ini watcher; changes apply after a restart");
        }

        inline bool InstallOnce()
        {
            LARGE_INTEGER f;
            QueryPerformanceFrequency(&f);
            qpcScale = 1.0 / double(f.QuadPart);
            std::error_code ec;
            const auto folder = ModFolder();
            if (std::filesystem::exists(folder / "GroundWet.off", ec)) {
                state = "off (GroundWet.off)";
                Log("ground wet: off (GroundWet.off in the mod folder); the View stays vanilla for its words");
                return false;
            }
            if (!PlantWind::Hooked()) {
                state = "no View hook (plant wind: " + PlantWind::HookState() + ")";
                Log("ground wet: no View hook, the ground stays dry: plant wind is " + PlantWind::HookState() +
                    " (the two share the View fill hook; PlantWind.off turns both off)");
                return false;
            }
            const bool debug = std::filesystem::exists(folder / "GroundWet.debug", ec);
            std::string cycle;
            if (debug) {
                std::string text;
                PlantWind::Detail::ReadText((folder / "GroundWet.debug").wstring(), text);
                wet.phaseCount = Pure::ParsePhases(text, wet.phases);
                wet.debugStart = NowSeconds();
                for (size_t i = 0; i < wet.phaseCount; ++i) {
                    char b[48];
                    std::snprintf(b, sizeof b, "%s%.2f for %.0f s", i ? ", " : "", wet.phases[i].amount, wet.phases[i].seconds);
                    cycle += b;
                }
                wet.debug = true;
            }
            StartSettings(folder);
            PlantWind::SetViewListener(&OnView);
            listening = true;
            state = "on the View fill";
            Log(std::string("ground wet: on the View fill hook (magic 0x54455721 at View+0x1288). Dry until the weather "
                            "wets it.") + (debug ? " DEBUG (GroundWet.debug), cycling, director ignored: " + cycle : ""));
            return true;
        }
    }

    inline bool Install()
    {
        static std::mutex m;
        static bool done = false, result = false;
        std::lock_guard guard(m);
        if (done) return result;
        done = true;
        try { result = Detail::InstallOnce(); }
        catch (...) { result = false; Detail::state = "not installed: exception"; Log("ground wet: not installed: exception"); }
        return result;
    }

    inline void SetPlace(const std::string& location)
    {
        const bool was = Detail::wet.inTown;
        Pure::SetPlace(Detail::wet, location);
        if (Detail::wet.inTown != was)
            Log(std::string("ground wet: ") + (Detail::wet.inTown ? "town values (" + location + ")" : "open-world values"));
    }

    inline void Set(float wetness, bool immediate)
    {
        if (Detail::qpcScale <= 0) return;   // before Install
        Pure::SetWet(Detail::wet, wetness, immediate, Detail::NowSeconds());
    }

    // One line: state; weather -> ground wet, film and puddle cover; views written / cleared; faults; settings.
    inline std::string Status()
    {
        using namespace Detail;
        float w, f;
        Pure::UnpackPair(wet.amounts.load(), w, f);
        std::string settings;
        {
            std::lock_guard guard(iniMutex);
            settings = iniState;
        }
        float pw[Pure::kPuddleWords];
        Pure::PuddleWords(wet, w, pw);   // without the debug cycle: what the weather alone gives
        const float mix = wet.town.load();
        char buf[520];
        std::snprintf(buf, sizeof buf,
                      "ground wet: %s%s; weather %.2f -> wet %.2f, film %.2f, puddle cover %.3f%s, town %.2f (sheen %.2f); "
                      "views written %llu, cleared %llu, faults %llu; %s",
                      listening ? "on" : state.c_str(), wet.debug ? " DEBUG" : "", wet.target.load(), w, f, pw[0],
                      pw[0] > 0.f ? "" : " (none)", mix, Pure::SheenWord(wet, mix),
                      (unsigned long long)written.load(), (unsigned long long)cleared.load(),
                      (unsigned long long)faults.load(), settings.c_str());
        return buf;
    }
}

// Weather Native: the View wind slot for build E's plant bend.
//
// Build E's mesh shaders bend a tagged plant (plant_tag.hpp) only while the View uniform buffer carries the wind slot,
// six floats in padding of FViewUniformShaderParameters (foliage-test METHOD.md, "Wind input"):
//
//   View + 0xA54  magic 0x574E4421      View + 0xB04  direction x (world, normalised)
//   View + 0xA58  strength 0..1         View + 0xB08  direction y
//   View + 0xA5C  wind clock (s)        View + 0xB0C  gustiness 0..1
//
// The game's own View member registrations (1.005) put PreviousOneOverPreExposure at 0xA50 and PrevFrameGameTime at
// 0xAA0, UnlitViewmodeMask at 0xB00 and nothing before 0xB10: the six floats are padding. GameTime 0xAC8, RealTime
// 0xACC, DeltaTime 0xAD0, EnvironmentTime 0xAD4, PreviousEnvironmentTime 0xAD8.
//
// Where: the View fill that writes those time members (UE's SetupCommonViewUniformBufferParameters: rcx = the view,
// rdx = the View parameter struct; it ends in a tail call that fills the rest). It is found by its time-member stores
// and called directly from a few places, so each call's rel32 is pointed at a small stub next to the module that
// jumps to our hook. The hook calls the original with the same eight argument slots and writes the slot after it
// returns. (The first version hooked a different function whose struct only shared row offsets with the View: wrong
// struct, so the shaders never saw the magic.)
//
// Tuning (bend v2): 17 floats in other View padding (kParamOffsets) carry the bend parameters (gains per class, knees,
// lean, gust field, sway, flutter, cap; see kParams). They come from
// PlantWind.ini in the mod folder (created with the defaults if missing), re-read within a second of a change by a
// small BelowNormal thread, so the look can be tuned in a running game. The shader trusts them: only we write them,
// together with the magic, and every value is clamped to its range here.
//
// Strength: the effective strength follows Set() with a ramp (ramp_seconds), so weather changes never snap plants.
// Clock: the View's own EnvironmentTime (+0xAD4), integrated at 1 + clock_gain * strength, so a strength change never
// jumps the sway and the plants stop when the environment time stops (pause). Several views per frame share the time;
// a view with a different time (another family, a capture) is ignored. If no sample has continued the clock's time for
// 0.5 s of real time (level change, long hitch), it resyncs without moving the clock.
//
// Strength 0, or PlantWind.off in the WeatherNative mod folder at start-up: no magic (the shader adds exactly zero).
// At strength 0 our magic and parameters are cleared from the View.
// PlantWind.debug in the mod folder at start-up: a demonstration cycle that ignores Set(): by default calm (0) for
// 15 s, breeze (0.3, gust 0.4) for 25 s, storm (0.8, gust 0.8) for 25 s, repeating; the file may instead list its own
// phases, one "strength seconds [gust]" per line. Real clock, 1x, with the usual ramp between phases.
//
// Everything is resolved by byte pattern at start-up; the call sites come from the code. Any failed step: no hook,
// and WeatherNative.log says why. Set() is called from the game thread; the hook runs on the render thread and reads
// atomics only.
#pragma once
#include <Windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include "foliage_pak.hpp"
#include "plant_tag_core.hpp"

namespace WeatherNative
{
    void Log(const std::string& line);
}

namespace WeatherNative::PlantWind
{
    bool Install();
    // From the game thread (the director). strength and gust 0..1, direction in world x/y (normalised here; a zero
    // or invalid direction falls back to (0.8, 0.6), the shader's default). Strength 0 = vanilla (no magic).
    void Set(float strength, float dir_x, float dir_y, float gust);
    std::string Status();
    // Another writer on the same View fill (ground_wet.hpp): called on the render thread after each fill, right after
    // the wind slot, with the View parameter struct. It must guard itself (SEH) and touch only its own padding words.
    // Null = none. Without a hook (PlantWind.off, or a failed resolve) it is never called.
    using ViewListener = void (*)(uint8_t* view);
    void SetViewListener(ViewListener f);
    bool Hooked();
    std::string HookState();

    namespace Pure
    {
        using PlantTag::Pure::Image;
        using PlantTag::Pure::Rd32;
        using PlantTag::Pure::FunctionStart;

        // The shader contract (E_bend, View cbuffer layout identical in all patched shaders).
        constexpr uint32_t kMagic = 0x574E4421u;   // "!DNW"
        constexpr uint32_t kOffMagic = 0xA54, kOffStrength = 0xA58, kOffClock = 0xA5C;
        constexpr uint32_t kOffDirX = 0xB04, kOffDirY = 0xB08, kOffGust = 0xB0C;
        constexpr uint32_t kOffGameTime = 0xAC8, kOffEnvTime = 0xAD4;

        // The View fill's time-member stores: mov rax,[r15]; mov ecx,[rax+x]; mov [rdi+View member],ecx for GameTime,
        // RealTime, DeltaTime, EnvironmentTime and PreviousEnvironmentTime (rdi = the View struct).
        constexpr const char* kPatViewTimes =
            "49 8B 07 8B 48 ?? 89 8F C8 0A 00 00 49 8B 07 8B 48 ?? 89 8F CC 0A 00 00 49 8B 07 8B 48 ?? 89 8F D0 0A 00 00 "
            "49 8B 07 8B 48 ?? 89 8F D4 0A 00 00 49 8B 07 8B 48 ?? 89 8F D8 0A 00 00";
        constexpr uint8_t kMovRdiRdx[] = {0x48, 0x8B, 0xFA};
        constexpr size_t kMaxSites = 8;

        struct Layout
        {
            uint32_t fill = 0, fillEnd = 0;       // RVAs of the View fill
            uint32_t sites[kMaxSites] = {};       // RVAs of its E8 call sites
            size_t siteCount = 0;
            int pointerRefs = 0;                  // qwords in the image holding its address (calls through them are not hooked)
        };

        inline const char* Resolve(const Image& im, Layout& out, std::string& detail)
        {
            Layout g{};
            int ct = 0;
            const uint32_t hit = uint32_t(Scan::UniqueInText(reinterpret_cast<uintptr_t>(im.base), kPatViewTimes, &ct));
            detail = "pattern matches: View time stores " + std::to_string(ct) + " (2 = more than one)";
            if (!hit) return "the View time-member pattern did not match exactly once";
            g.fill = FunctionStart(im, hit, &g.fillEnd);
            if (!g.fill || g.fillEnd <= hit) return "no function start for the View fill";
            // The struct is the second argument: rdi = rdx before the stores.
            bool rdx = false;
            for (uint32_t k = g.fill; k + sizeof kMovRdiRdx <= hit && !rdx; ++k)
                rdx = std::memcmp(im.base + k, kMovRdiRdx, sizeof kMovRdiRdx) == 0;
            if (!rdx) return "the View fill does not take its struct in rdx";

            const auto* text = im.Section(".text");
            if (!text) return "no .text section";
            const uint8_t* t = im.base + text->VirtualAddress;
            const uint32_t n = text->Misc.VirtualSize;
            int jumps = 0;
            for (uint32_t i = 0; i + 5 <= n; ++i) {
                if (t[i] != 0xE8 && t[i] != 0xE9) continue;
                const uint32_t at = text->VirtualAddress + i;
                if (at + 5 + uint32_t(Rd32(t + i + 1)) != g.fill) continue;
                if (t[i] == 0xE9) { ++jumps; continue; }
                if (g.siteCount == kMaxSites) return "more View fill call sites than expected";
                g.sites[g.siteCount++] = at;
            }
            const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(im.base + reinterpret_cast<const IMAGE_DOS_HEADER*>(im.base)->e_lfanew);
            const uint64_t want = im.valueBase + g.fill;
            const auto* sec = IMAGE_FIRST_SECTION(nt);
            for (unsigned j = 0; j < nt->FileHeader.NumberOfSections; ++j, ++sec) {
                if (sec->Characteristics & IMAGE_SCN_MEM_EXECUTE) continue;
                for (uint32_t k = 0; k + 8 <= sec->Misc.VirtualSize; k += 8) {
                    uint64_t v;
                    std::memcpy(&v, im.base + sec->VirtualAddress + k, 8);
                    if (v == want) ++g.pointerRefs;
                }
            }
            detail += "; call sites " + std::to_string(g.siteCount) + ", tail jumps " + std::to_string(jumps) +
                      ", pointer references " + std::to_string(g.pointerRefs);
            if (g.siteCount == 0) return "no direct call to the View fill";
            if (jumps) return "the View fill is also reached by a jump (not hookable at call sites)";
            out = g;
            return nullptr;
        }

        // ---- tuning parameters (PlantWind.ini) ----
        // The first 17 go to the View in this order (bend.py PARAMS); ramp_seconds stays in the helper.
        struct ParamDef { const char* key; float def, lo, hi; const char* help; };
        constexpr size_t kShaderParams = 17, kParamCount = 18;   // clock_gain (16) goes to the shader too
        constexpr size_t kClockGain = 16, kRamp = 17;
        // Where the 17 shader parameters go: true padding of the View struct, from the game's own member registrations
        // with their rows and columns (identical on Epic and Steam 1.005): after DemosaicVposOffset (0xBE0),
        // SkyLightAffectGlobalIlluminationFlag (0xF90), VirtualTextureFeedbackStride (0x1240), AtmosphericFogSunDiscScale
        // (0xC24), RealTimeReflectionCapturePreExposure (0xF64), IndirectCapsuleSelfShadowingIntensity (0x1034) and
        // RuntimeVirtualTexturePackHeight (float2 at 0x1260). (0xA60-0xA9F is NOT free: the four material override
        // float4s.) Same list as bend.py PARAM_OFFSETS.
        inline constexpr uint32_t kParamOffsets[kShaderParams] = {0xBE4, 0xBE8, 0xBEC, 0xF94, 0xF98, 0xF9C, 0x1244, 0x1248,
                                                                  0x124C, 0xC28, 0xC2C, 0xF68, 0xF6C, 0x1038, 0x103C, 0x1268,
                                                                  0x126C};
        inline constexpr ParamDef kParams[kParamCount] = {
            {"grass_gain", 1.5f, 0.f, 10.f, "lean gain of grass and groundcover"},
            {"shrub_gain", 0.15f, 0.f, 5.f, "lean gain of shrubs"},
            {"tree_gain", 0.035f, 0.f, 2.f, "lean gain of trees"},
            {"large_tree_gain", 0.03f, 0.f, 2.f, "lean gain of large trees (12 m and up)"},
            {"knee_small", 150.f, 10.f, 5000.f, "grass and shrubs: height in cm below which they barely bend"},
            {"knee_tree", 800.f, 10.f, 5000.f, "trees: height in cm below which the trunk barely bends"},
            {"lean", 0.35f, 0.f, 2.f, "steady lean along the wind, share of the strength"},
            {"gust_amount", 1.0f, 0.f, 3.f, "extra lean in a passing gust, times gustiness"},
            {"gust_length", 3500.f, 500.f, 50000.f, "distance between gust crests in cm"},
            {"gust_speed", 700.f, 0.f, 5000.f, "speed the gusts travel across the ground in cm/s"},
            {"sway_amount", 0.12f, 0.f, 1.f, "natural back-and-forth sway on top of the lean, share of the lean"},
            {"sway_speed", 1.0f, 0.f, 3.f, "scales the natural sway frequency (grass 0.55 Hz, shrub 0.42, tree 0.30, large 0.22)"},
            {"flutter_amount", 0.03f, 0.f, 0.5f, "small flutter of the upper parts"},
            {"flutter_hz", 0.9f, 0.f, 5.f, "flutter frequency in Hz"},
            {"phase_spread", 0.15f, 0.f, 1.f, "how much neighbouring plants differ in sway phase (0 = all in step)"},
            {"max_lean", 0.3f, 0.f, 0.5f, "a plant leans at most this share of its height"},
            {"clock_gain", 0.3f, 0.f, 2.f, "the wind clock runs at 1 + clock_gain * strength (faster motion in storms)"},
            {"ramp_seconds", 2.0f, 0.f, 30.f, "seconds for the strength to follow a change (no snapping)"},
        };

        // Reads "key = value" lines ('#' or ';' starts a comment) on top of the defaults. `report` lists unknown keys,
        // unreadable values and clamped values; an empty report means all was taken as written.
        inline void ParseIni(const std::string& text, float out[kParamCount], std::string& report)
        {
            for (size_t i = 0; i < kParamCount; ++i) out[i] = kParams[i].def;
            size_t pos = 0;
            int lineNo = 0;
            auto trim = [](std::string s) {
                const size_t a = s.find_first_not_of(" \t\r\n");
                if (a == std::string::npos) return std::string();
                return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
            };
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
                "# Weather Native: plant wind tuning. Saved changes apply in the running game within a second.\n"
                "# Delete a line (or the file) to get the default back. Values outside their range are clamped.\n\n";
            char buf[256];
            for (const auto& p : kParams) {
                std::snprintf(buf, sizeof buf, "# %s (%g to %g)\n%s = %g\n\n", p.help, p.lo, p.hi, p.key, p.def);
                s += buf;
            }
            return s;
        }

        // ---- the demonstration cycle (PlantWind.debug) ----
        struct Phase { float strength, seconds, gust; };
        constexpr size_t kMaxPhases = 8;
        inline size_t ParsePhases(const std::string& text, Phase out[kMaxPhases])
        {
            size_t n = 0, pos = 0;
            while (pos < text.size() && n < kMaxPhases) {
                size_t end = text.find('\n', pos);
                if (end == std::string::npos) end = text.size();
                const std::string line = text.substr(pos, end - pos);
                pos = end + 1;
                float v[3] = {0, 0, -1};
                int got = 0;
                const char* q = line.c_str();
                while (got < 3) {
                    char* e = nullptr;
                    const float x = std::strtof(q, &e);
                    if (e == q) break;
                    v[got++] = x;
                    q = e;
                }
                const float s = v[0], t = v[1], g = v[2];
                if (got < 2 || !std::isfinite(s) || !std::isfinite(t) || t <= 0) continue;
                const float s01 = s < 0 ? 0 : (s > 1 ? 1 : s);
                const float g01 = got == 3 && std::isfinite(g) ? (g < 0 ? 0 : (g > 1 ? 1 : g)) : s01;
                out[n++] = {s01, t > 3600 ? 3600 : t, g01};
            }
            if (n == 0) {
                out[0] = {0.f, 15.f, 0.f};
                out[1] = {0.3f, 25.f, 0.4f};
                out[2] = {0.8f, 25.f, 0.8f};
                n = 3;
            }
            return n;
        }

        // ---- the wind values and clock (shared by the hook and the offline test) ----
        struct Wind
        {
            std::atomic<uint64_t> strengthGust{0};   // float bits: strength low, gust high (from Set)
            std::atomic<uint64_t> direction{0};      // float bits: x low, y high
            std::atomic<uint32_t> param[kParamCount];// float bits (PlantWind.ini)
            std::atomic<bool> debug{false};
            Phase phases[kMaxPhases] = {};           // debug cycle; written before `debug` is set, then read-only
            size_t phaseCount = 0;
            double debugStart = 0;
            SRWLOCK clockLock = SRWLOCK_INIT;        // guards the values below; nothing inside can fault
            double clock = 0;
            float lastEnv = 0, lastGame = 0;
            bool haveEnv = false;
            double lastGood = 0;                     // real time of the last sample that continued the clock's time
            double lastReal = 0;                     // real time of the previous call (strength ramp)
            float sEff = 0, gEff = 0;                // effective strength and gust after the ramp
            int phase = -1;                          // current debug phase
            uint64_t resyncs = 0, ignored = 0;

            Wind()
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

        inline uint64_t PackPair(float lo, float hi)
        {
            uint32_t a, b;
            std::memcpy(&a, &lo, 4);
            std::memcpy(&b, &hi, 4);
            return uint64_t(a) | uint64_t(b) << 32;
        }
        inline void UnpackPair(uint64_t v, float& lo, float& hi)
        {
            const uint32_t a = uint32_t(v), b = uint32_t(v >> 32);
            std::memcpy(&lo, &a, 4);
            std::memcpy(&hi, &b, 4);
        }
        inline float Clamp01(float v) { return v > 0.f ? (v < 1.f ? v : 1.f) : 0.f; }   // NaN -> 0

        inline void SetWind(Wind& w, float strength, float dx, float dy, float gust)
        {
            const float len = std::sqrt(dx * dx + dy * dy);
            if (len > 1e-3f && len < 1e6f) { dx /= len; dy /= len; }
            else { dx = 0.8f; dy = 0.6f; }
            w.direction.store(PackPair(dx, dy), std::memory_order_relaxed);
            w.strengthGust.store(PackPair(Clamp01(strength), Clamp01(gust)), std::memory_order_release);
        }

        // After a fill: advance the clock and write (or clear) the slot. `now` is real time in seconds.
        // Returns true if the magic was written.
        inline bool WriteView(Wind& w, uint8_t* view, double now)
        {
            float target, gust, dx, dy;
            UnpackPair(w.strengthGust.load(std::memory_order_acquire), target, gust);
            UnpackPair(w.direction.load(std::memory_order_relaxed), dx, dy);
            if (!(std::fabs(dx) + std::fabs(dy) > 0.f)) { dx = 0.8f; dy = 0.6f; }
            const bool debug = w.debug.load(std::memory_order_acquire);
            int phase = -1;
            if (debug && w.phaseCount) {
                double cycle = 0;
                for (size_t i = 0; i < w.phaseCount; ++i) cycle += w.phases[i].seconds;
                double at = std::fmod(now - w.debugStart, cycle);
                if (!(at >= 0)) at = 0;
                phase = 0;
                while (size_t(phase) + 1 < w.phaseCount && at >= w.phases[phase].seconds) at -= w.phases[phase++].seconds;
                target = w.phases[phase].strength;
                gust = w.phases[phase].gust;
            }
            float p[kParamCount];
            for (size_t i = 0; i < kParamCount; ++i) p[i] = w.Param(i);
            float env, game;
            std::memcpy(&env, view + kOffEnvTime, 4);
            std::memcpy(&game, view + kOffGameTime, 4);
            double clock;
            float s, g;
            AcquireSRWLockExclusive(&w.clockLock);
            w.lastGame = game;
            w.phase = phase;
            // Strength ramp on real time (several views per frame: later ones see dt = 0).
            double dt = w.lastReal > 0 ? now - w.lastReal : 0;
            dt = dt > 0 ? (dt < 1 ? dt : 1) : 0;
            w.lastReal = now;
            const float ramp = p[kRamp];
            const float k = ramp > 0 ? float(dt / ramp < 1 ? dt / ramp : 1) : 1.f;
            w.sEff += (target - w.sEff) * k;
            w.gEff += (gust - w.gEff) * k;
            if (target <= 0.f && w.sEff < 0.002f) w.sEff = 0.f;
            s = w.sEff;
            g = w.gEff;
            const float d = env - w.lastEnv;
            if (w.haveEnv && d >= 0.f && d <= 1.f) {        // same time stream (d = 0: pause, or another view this frame)
                w.clock += double(d) * (1.0 + double(p[kClockGain]) * s);
                w.lastEnv = env;
                w.lastGood = now;
            } else if (!w.haveEnv || now - w.lastGood > 0.5) {   // first call, or the time moved on for good
                w.lastEnv = std::isfinite(env) ? env : 0.f;
                w.haveEnv = std::isfinite(env);
                w.lastGood = now;
                ++w.resyncs;
                if (w.clock > 1e5) w.clock = 0;              // wrap only here (float steps < 8 ms below 1e5 s)
            } else {
                ++w.ignored;                                 // another time stream (a capture, another family)
            }
            clock = w.clock;
            ReleaseSRWLockExclusive(&w.clockLock);

            if (s > 0.f) {
                const float c = float(clock);
                std::memcpy(view + kOffMagic, &kMagic, 4);
                std::memcpy(view + kOffStrength, &s, 4);
                std::memcpy(view + kOffClock, &c, 4);
                for (size_t i = 0; i < kShaderParams; ++i) std::memcpy(view + kParamOffsets[i], &p[i], 4);
                std::memcpy(view + kOffDirX, &dx, 4);
                std::memcpy(view + kOffDirY, &dy, 4);
                std::memcpy(view + kOffGust, &g, 4);
                return true;
            }
            uint32_t m;
            std::memcpy(&m, view + kOffMagic, 4);
            if (m == kMagic) {   // ours: magic, strength, clock and parameters back to the zero padding
                std::memset(view + kOffMagic, 0, 12);
                for (size_t i = 0; i < kShaderParams; ++i) std::memset(view + kParamOffsets[i], 0, 4);
            }
            return false;
        }
    }

    namespace Detail
    {
        using FillFn = uint64_t (*)(void*, void*, void*, void*, void*, void*, void*, void*);
        inline Pure::Image image;
        inline Pure::Layout layout;
        inline Pure::Wind wind;
        inline FillFn original = nullptr;
        inline uint8_t* stub = nullptr;
        inline std::atomic<bool> hooked{false};
        inline std::string state = "not installed";   // written only by Install, before `hooked`
        inline std::atomic<uint64_t> calls{0}, writes{0}, faults{0};
        inline std::atomic<ViewListener> listener{nullptr};
        inline double qpcScale = 0;

        inline double NowSeconds()
        {
            LARGE_INTEGER t;
            QueryPerformanceCounter(&t);
            return double(t.QuadPart) * qpcScale;
        }

        inline void WriteGuarded(uint8_t* view)
        {
            __try { if (Pure::WriteView(wind, view, NowSeconds())) ++writes; }
            __except (EXCEPTION_EXECUTE_HANDLER) { ++faults; }
        }

        // Eight argument slots are passed through: the fill reads stack arguments up to the seventh, and its tail call
        // reuses the fifth and sixth slots, which therefore must exist in our outgoing area.
        inline uint64_t HookedFill(void* a1, void* a2, void* a3, void* a4, void* a5, void* a6, void* a7, void* a8)
        {
            const uint64_t r = original(a1, a2, a3, a4, a5, a6, a7, a8);
            ++calls;
            if (a2) {
                WriteGuarded(static_cast<uint8_t*>(a2));
                if (const ViewListener f = listener.load(std::memory_order_acquire)) f(static_cast<uint8_t*>(a2));
            }
            return r;
        }

        __declspec(noinline) inline void ResolveImpl(const char** fail, std::string* detail)
        {
            *fail = Pure::Resolve(image, layout, *detail);
        }
        inline const char* ResolveGuarded(std::string* detail)
        {
            const char* fail = "fault while resolving";
            __try { ResolveImpl(&fail, detail); }
            __except (EXCEPTION_EXECUTE_HANDLER) { return "fault while resolving"; }
            return fail;
        }

        inline std::filesystem::path ModFolder()
        {
            wchar_t path[MAX_PATH]{};
            HMODULE self{};
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&HookedFill), &self);
            GetModuleFileNameW(self, path, MAX_PATH);
            return std::filesystem::path(path).parent_path().parent_path();   // ...\WeatherNative\dlls\main.dll
        }

        // A page within rel32 reach of every call site holding "jmp [rip+0]; dq HookedFill".
        inline uint8_t* AllocStub()
        {
            SYSTEM_INFO si;
            GetSystemInfo(&si);
            const uintptr_t gran = si.dwAllocationGranularity;
            const uintptr_t lo = reinterpret_cast<uintptr_t>(image.base) + layout.sites[0];
            uintptr_t loSite = lo, hiSite = lo;
            for (size_t i = 0; i < layout.siteCount; ++i) {
                const uintptr_t a = reinterpret_cast<uintptr_t>(image.base) + layout.sites[i];
                loSite = a < loSite ? a : loSite;
                hiSite = a > hiSite ? a : hiSite;
            }
            const uintptr_t reach = 0x7FF00000;
            const uintptr_t start = hiSite > reach ? hiSite - reach : gran;
            const uintptr_t base = reinterpret_cast<uintptr_t>(image.base) & ~(gran - 1);
            // Below the module first (downwards), then above it.
            for (uintptr_t a = base - gran; a > start && a < base; a -= gran) {
                if (void* p = VirtualAlloc(reinterpret_cast<void*>(a), si.dwPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))
                    return static_cast<uint8_t*>(p);
            }
            for (uintptr_t a = (hiSite + gran) & ~(gran - 1); a < loSite + reach; a += gran) {
                if (void* p = VirtualAlloc(reinterpret_cast<void*>(a), si.dwPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))
                    return static_cast<uint8_t*>(p);
            }
            return nullptr;
        }

        inline bool PatchRel32(uint8_t* field, int32_t value)
        {
            DWORD old = 0, tmp = 0;
            if (!VirtualProtect(field, 4, PAGE_EXECUTE_READWRITE, &old)) return false;
            if ((reinterpret_cast<uintptr_t>(field) & 3) == 0)
                InterlockedExchange(reinterpret_cast<volatile LONG*>(field), LONG(value));
            else
                *reinterpret_cast<volatile int32_t*>(field) = value;   // one store; atomic on x64 within a cache line
            VirtualProtect(field, 4, old, &tmp);
            FlushInstructionCache(GetCurrentProcess(), field, 4);
            return Pure::Rd32(field) == value;
        }

        // ---- PlantWind.ini: read at start-up and whenever it changes (BelowNormal thread, 1 s poll) ----
        inline std::wstring iniPath;
        inline std::mutex iniMutex;
        inline std::string iniState = "defaults";   // guarded by iniMutex

        inline bool ReadText(const std::wstring& path, std::string& out)
        {
            HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                   OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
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

        inline void LoadIni(bool logAlways)
        {
            std::string text;
            float v[Pure::kParamCount];
            std::string report, line;
            if (!ReadText(iniPath, text)) {
                for (size_t i = 0; i < Pure::kParamCount; ++i) v[i] = Pure::kParams[i].def;
                line = "plant wind: PlantWind.ini not readable; using the defaults";
            } else {
                Pure::ParseIni(text, v, report);
                line = "plant wind: settings from PlantWind.ini:";
                for (size_t i = 0; i < Pure::kParamCount; ++i) {
                    char b[64];
                    std::snprintf(b, sizeof b, " %s %g", Pure::kParams[i].key, v[i]);
                    line += b;
                }
                if (!report.empty()) line += ". Problems:" + report;
            }
            bool changed = false;
            for (size_t i = 0; i < Pure::kParamCount; ++i)
                if (wind.Param(i) != v[i]) { changed = true; wind.SetParam(i, v[i]); }
            {
                std::lock_guard guard(iniMutex);
                SYSTEMTIME st;
                GetLocalTime(&st);
                char b[96];
                std::snprintf(b, sizeof b, "PlantWind.ini read %02d:%02d:%02d%s", st.wHour, st.wMinute, st.wSecond,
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
            iniPath = (folder / "PlantWind.ini").wstring();
            if (GetFileAttributesW(iniPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
                const std::string text = Pure::DefaultIni();
                HANDLE h = CreateFileW(iniPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (h != INVALID_HANDLE_VALUE) {
                    DWORD put = 0;
                    WriteFile(h, text.data(), DWORD(text.size()), &put, nullptr);
                    CloseHandle(h);
                    Log("plant wind: wrote PlantWind.ini with the defaults (edit it while the game runs to tune the wind)");
                }
            }
            LoadIni(true);
            if (HANDLE t = CreateThread(nullptr, 0, &IniWatcher, nullptr, 0, nullptr)) CloseHandle(t);
            else Log("plant wind: could not start the PlantWind.ini watcher; changes apply after a restart");
        }

        inline bool InstallOnce()
        {
            LARGE_INTEGER f;
            QueryPerformanceFrequency(&f);
            qpcScale = 1.0 / double(f.QuadPart);
            std::error_code ec;
            const auto folder = ModFolder();
            if (std::filesystem::exists(folder / "PlantWind.off", ec)) {
                state = "off (PlantWind.off)";
                Log("plant wind: off (PlantWind.off in the mod folder); nothing hooked, the View is vanilla");
                return false;
            }
            if (!FoliagePak::Installed()) {
                state = "off (no Weather Foliage pak)";
                Log("plant wind: the Weather Foliage pak is not installed; nothing hooked, the View is vanilla");
                return false;
            }
            const bool debug = std::filesystem::exists(folder / "PlantWind.debug", ec);
            if (debug) {
                std::string text;
                ReadText((folder / "PlantWind.debug").wstring(), text);
                wind.phaseCount = Pure::ParsePhases(text, wind.phases);
                wind.debugStart = NowSeconds();
            }
            image.base = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
            image.valueBase = reinterpret_cast<uint64_t>(image.base);
            std::string detail;
            const char* fail = ResolveGuarded(&detail);
            if (fail) {
                state = std::string("not hooked: ") + fail;
                Log("plant wind: no hook, the View stays vanilla: " + std::string(fail) + "; " + detail);
                return false;
            }
            uint8_t* const mod = const_cast<uint8_t*>(image.base);
            uint8_t* const target = mod + layout.fill;
            for (size_t i = 0; i < layout.siteCount; ++i) {
                const uint8_t* site = mod + layout.sites[i];
                if (site[0] != 0xE8 || site + 5 + Pure::Rd32(site + 1) != target) {
                    state = "not hooked: a call site changed";
                    Log("plant wind: no hook: a View fill call site no longer calls it (another hook?)");
                    return false;
                }
            }
            stub = AllocStub();
            if (!stub) {
                state = "not hooked: no stub page near the module";
                Log("plant wind: no hook: could not allocate a stub page within reach of the call sites");
                return false;
            }
            const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};
            const uint64_t dest = reinterpret_cast<uint64_t>(&HookedFill);
            std::memcpy(stub, jmp, 6);
            std::memcpy(stub + 6, &dest, 8);
            DWORD old = 0;
            VirtualProtect(stub, 14, PAGE_EXECUTE_READ, &old);
            FlushInstructionCache(GetCurrentProcess(), stub, 14);
            original = reinterpret_cast<FillFn>(target);
            wind.debug = debug;

            size_t done = 0;
            for (; done < layout.siteCount; ++done) {
                uint8_t* site = mod + layout.sites[done];
                const int64_t rel = int64_t(reinterpret_cast<uintptr_t>(stub)) - int64_t(reinterpret_cast<uintptr_t>(site) + 5);
                if (rel < INT32_MIN || rel > INT32_MAX || !PatchRel32(site + 1, int32_t(rel))) break;
            }
            if (done != layout.siteCount) {
                for (size_t i = 0; i < done; ++i) {
                    uint8_t* site = mod + layout.sites[i];
                    PatchRel32(site + 1, int32_t(int64_t(reinterpret_cast<uintptr_t>(target)) - int64_t(reinterpret_cast<uintptr_t>(site) + 5)));
                }
                state = "not hooked: patching a call site failed";
                Log("plant wind: no hook: patching View fill call site " + std::to_string(done + 1) + " failed; earlier ones restored");
                return false;
            }
            state = "hooked";
            hooked = true;
            std::string cycle;
            for (size_t i = 0; i < wind.phaseCount; ++i) {
                char b[64];
                std::snprintf(b, sizeof b, "%s%.2f (gust %.2f) for %.0f s", i ? ", " : "", wind.phases[i].strength,
                              wind.phases[i].gust, wind.phases[i].seconds);
                cycle += b;
            }
            char buf[600];
            std::snprintf(buf, sizeof buf,
                          "plant wind: hooked the View fill (function rva 0x%x; %zu call sites, first rva 0x%x; %d pointer "
                          "references not covered). Strength 0 until the director sets it.%s%s",
                          layout.fill, layout.siteCount, layout.sites[0], layout.pointerRefs,
                          debug ? " DEBUG (PlantWind.debug), cycling, director ignored: " : "", cycle.c_str());
            Log(buf);
            StartSettings(folder);
            return true;
        }
    }

    // Once, from the mod's start-up (any thread; later calls return the first result).
    inline bool Install()
    {
        static std::mutex m;
        static bool done = false, result = false;
        std::lock_guard guard(m);
        if (done) return result;
        done = true;
        try { result = Detail::InstallOnce(); }
        catch (...) { result = false; Detail::state = "not hooked: exception"; Log("plant wind: no hook: exception during install"); }
        return result;
    }

    inline void Set(float strength, float dir_x, float dir_y, float gust)
    {
        Pure::SetWind(Detail::wind, strength, dir_x, dir_y, gust);
    }

    inline void SetViewListener(ViewListener f) { Detail::listener.store(f, std::memory_order_release); }
    inline bool Hooked() { return Detail::hooked.load(); }
    // "hooked", or why not ("off (PlantWind.off)", "not hooked: ...", "not installed"). Valid after Install().
    inline std::string HookState() { return Detail::hooked.load() ? std::string("hooked") : Detail::state; }

    // One line. `strength` is what the director set -> the ramped value the shaders get. `clock rate` is the clock's
    // advance per real second since the previous Status() call: about 1 + clock_gain * strength in play, 0 in pause.
    // `view times` are the last View's GameTime and EnvironmentTime.
    inline std::string Status()
    {
        using namespace Detail;
        static std::mutex m;
        static double prevNow = 0, prevClock = 0;
        float s, g, dx, dy;
        Pure::UnpackPair(wind.strengthGust.load(), s, g);
        Pure::UnpackPair(wind.direction.load(), dx, dy);
        AcquireSRWLockShared(&wind.clockLock);
        const double clock = wind.clock;
        const float env = wind.lastEnv, game = wind.lastGame, sEff = wind.sEff, gEff = wind.gEff;
        const int phase = wind.phase;
        const uint64_t resyncs = wind.resyncs, ignored = wind.ignored;
        ReleaseSRWLockShared(&wind.clockLock);
        std::string settings;
        {
            std::lock_guard guard(iniMutex);
            settings = iniState;
        }
        char debugText[64] = "";
        if (wind.debug) std::snprintf(debugText, sizeof debugText, " DEBUG phase %d", phase + 1);
        double rate = -1;
        {
            std::lock_guard guard(m);
            const double now = qpcScale > 0 ? NowSeconds() : 0;
            if (prevNow > 0 && now - prevNow > 0.05) rate = (clock - prevClock) / (now - prevNow);
            prevNow = now;
            prevClock = clock;
        }
        char rateText[32] = "n/a";
        if (rate >= 0) std::snprintf(rateText, sizeof rateText, "%.2f", rate);
        char buf[640];
        std::snprintf(buf, sizeof buf,
                      "plant wind: %s%s; strength %.2f -> %.2f, gust %.2f -> %.2f, direction (%.2f, %.2f); clock %.1f s, "
                      "clock rate %s; view times: game %.1f s, environment %.1f s; fills seen %llu, slot written %llu, "
                      "resyncs %llu, other-time views %llu, faults %llu; %s",
                      hooked ? "hooked" : state.c_str(), debugText, s, sEff, g, gEff, dx, dy, clock, rateText, game, env,
                      (unsigned long long)calls.load(), (unsigned long long)writes.load(), (unsigned long long)resyncs,
                      (unsigned long long)ignored, (unsigned long long)faults.load(), settings.c_str());
        return buf;
    }
}

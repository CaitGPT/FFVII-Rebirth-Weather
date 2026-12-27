// Director: chooses the weather and rolls it in. Runs at the game-thread safe point, about once a second.
//
// * Gate (owner, 2026-12-11): the weather differs from the game's own only in free roam (Context::State::free_roam,
//   the area map's own fast-travel flags), in a region with a climate (location ID), under an open-world sky (the
//   loaded sky sublevel's name, allowlist). Anything else: fade out and restore exactly. Battles hold the weather.
// * Climate: per region, how often each weather comes and how long it lasts. Weather moves along neighbours
//   (clear -> fair -> cloudy -> overcast -> drizzle -> rain -> heavy rain -> storm), so a storm never comes out of a
//   clear sky. A change is a front: light and fog move over 60-180 s; rain starts part way, once the sky has turned.
// * Lightning: in storms, the game's own strike curves (flash every frame) with their thunder, delayed by distance.
#pragma once
#include "weather.hpp"
#include "elements.hpp"
#include "townsfolk.hpp"

#include <array>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>

namespace WeatherNative
{
    extern std::filesystem::path mod_dir;                 // dllmain.cpp
    void AssetPrefetch(const std::string& path);         // queued ahead of need; never a freeze in play for it alone
    void AssetRelease(const std::string& path);          // a prefetched asset not needed after all
    namespace DayNight { bool Setting(const std::string& k, const std::string& v); }   // daynight.hpp
    namespace HudMarks { inline bool Setting(const std::string& k, const std::string& v); }   // hud_marks.hpp
}

namespace WeatherNative::Director
{
    using namespace R;
    using namespace Core;

    enum W { Clear, Fair, Cloudy, Overcast, Mist, Drizzle, Rain, Heavy, Storm, Sandstorm, SeaMist, WCount };
    constexpr const char* WName[WCount] = {"clear", "fair", "cloudy", "overcast", "mist", "drizzle", "rain", "heavy rain",
                                           "thunderstorm", "sandstorm", "sea mist"};
    enum SkyKind { SkyOwn, SkyCloudy, SkyOvercast, SkyStorm };

    struct Look
    {
        double sun, exposure, fog, wet;   // sun scale, EV added, fog scale, wetness 0-1
        SkyKind sky;
        int rain;                         // 0 none, 1 drizzle, 2 rain, 3 heavy
        double wind;                      // wind bed volume, 0-1
        double strikes_per_min;
        bool sand;
        uint32_t tint;                    // fog colour 0xRRGGBB
        double tint_amount;               // how far the sky's fog moves to it
    };
    // starting points from the region palette (region-skies.md section 6) and the core test (2026-12-11)
    // starting points from the region palette (region-skies.md section 6), tuned in the game (2026-12-11, Bill's Ranch):
    // a positive exposure offset brightens, so darker weather takes a negative one; the sun goes low enough in rain
    // that hard shadows go.
    constexpr Look Looks[WCount] = {
        {1.00, 0.00, 1.0, 0.0, SkyOwn, 0, 0.0, 0, false, 0xFFFFFF, 0.0},          // clear: the game's own
        {0.85, 0.00, 1.2, 0.0, SkyCloudy, 0, 0.0, 0, false, 0xFFFFFF, 0.0},       // fair
        {0.50, -0.10, 1.6, 0.0, SkyCloudy, 0, 0.25, 0, false, 0xC4CCD4, 0.3},     // cloudy
        {0.18, -0.35, 2.5, 0.1, SkyOvercast, 0, 0.3, 0, false, 0xA1B1C2, 0.6},    // overcast (Nibel's rainy-past sky colour)
        {0.25, -0.20, 25.0, 0.2, SkyOvercast, 0, 0.0, 0, false, 0xC8D0D8, 0.6},   // mist: x10 hardly showed up close
        {0.15, -0.40, 2.5, 0.5, SkyOvercast, 1, 0.3, 0, false, 0xA1B1C2, 0.6},    // drizzle
        {0.11, -0.50, 3.0, 0.85, SkyOvercast, 2, 0.4, 0, false, 0xA1B1C2, 0.7},   // rain: shadows nearly gone
        {0.08, -0.70, 4.0, 1.0, SkyStorm, 3, 0.7, 0, false, 0xA0ADC6, 0.8},       // heavy rain (DayStorm's colour)
        {0.06, -0.80, 4.0, 1.0, SkyStorm, 3, 0.8, 2.0, false, 0xA0ADC6, 0.8},     // thunderstorm: no hard shadows
        {0.15, -0.35, 20.0, 0.0, SkyOvercast, 0, 1.0, 0, true, 0xC9A46E, 1.0},     // sandstorm: warm dust (read as overcast untinted)
        {0.50, -0.10, 7.0, 0.2, SkyCloudy, 0, 0.35, 0, false, 0xD0D8DC, 0.6},     // sea mist
    };

    // ---- assets (all the game's own) ----
    const std::string Tex = "/Game/Lighting/SkyTexture/";
    std::string TexPath(const std::string& name, bool low) { const std::string n = name + (low ? "_Low" : ""); return Tex + (low ? "Low/" : "") + n + "." + n; }
    const std::string RainLight = "/Game/Effect/Field/2660-NIBLM/Particle/FX_2660-NIBLM_Rain_01.FX_2660-NIBLM_Rain_01";
    const std::string RainDense = "/Game/Effect/Field/2610-NIBLT/Particle/FX_2610-NIBLT_Rain_01.FX_2610-NIBLT_Rain_01";
    const std::string RainHeavy = "/Game/Effect/Cut/0000-COMON/EV_COMON_1030/Particle/FX_EV_COMON_1030_Field_Rain_01.FX_EV_COMON_1030_Field_Rain_01";
    const std::string Splash = "/Game/Effect/Cut/4000-MIDGR/EV_MIDGR_0050/Particle/FX_EV_MIDGR_0050_Ground_Splash_01.FX_EV_MIDGR_0050_Ground_Splash_01";
    // the Corel sand wall (FX_2200-CORLA_SandStorm_01) turned the screen white at the player (2026-12-11): blowing dust instead
    const std::string SandFx = "/Game/Effect/Field/2200-CORLA/Particle/FX_2200-CORLA_GroundDust_01.FX_2200-CORLA_GroundDust_01";
    const std::string DustFx = "/Game/Effect/Field/2200-CORLA/Particle/FX_2200-CORLA_Dust_01.FX_2200-CORLA_Dust_01";
    const std::string RainSnd = "/Game/Sound/SE/Field/2660-NIBLM/Mp2660_NIBLM_Rain_01.Mp2660_NIBLM_Rain_01";
    const std::string WindSnd = "/Game/Sound/SE/Field/1100-MIDGA/Fd1100_AllWind.Fd1100_AllWind";
    const std::string GaleSnd = "/Game/Sound/SE/Field/2500-CSMOA/Sp2500_HighWind.Sp2500_HighWind";
    const std::string SandSnd = "/Game/Sound/SE/Field/2200-CORLA/EF2200_SandStorm_01.EF2200_SandStorm_01";
    const std::string RollSnd = "/Game/Sound/SE/Field/2610-NIBLT/Sp2610_CutThunder.Sp2610_CutThunder";
    const std::string CurveB = "/Game/Lighting/AnimCurve/Level/LT_Level_Thnder_B.LT_Level_Thnder_B";
    const std::string CurveC = "/Game/Lighting/AnimCurve/Level/LT_Level_Thnder_C.LT_Level_Thnder_C";
    const std::string Thunder1 = "/Game/Sound/SE/Field/2350-GOLDS/Mp2350_Ghost_Thunder_01.Mp2350_Ghost_Thunder_01";
    const std::string Thunder2 = "/Game/Sound/SE/Field/2350-GOLDS/Mp2350_Ghost_Thunder_02.Mp2350_Ghost_Thunder_02";

    // ---- regions and climates ----
    enum Region { None, Grass, Junon, Costa, Corel, Desert, Gongaga, Cosmo, Nibel, Sea, RCount };
    constexpr const char* RName[RCount] = {"-", "Grasslands", "Junon", "Costa del Sol", "Corel", "Gold Saucer desert",
                                           "Gongaga", "Cosmo Canyon", "Nibel", "sea"};
    struct Climate
    {
        std::array<double, WCount> weight;   // how often each weather is chosen when it is a neighbour
        double min_minutes, max_minutes;     // how long one weather lasts
    };
    //                                        clear fair cloudy overc mist drizz rain heavy storm sand seamist
    constexpr Climate Climates[RCount] = {
        {{1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, 5, 10},
        {{4, 4, 3, 2, 1.0, 1.2, 1.0, 0.5, 0.4, 0, 0}, 4, 12},       // Grasslands: changeable
        {{3, 3, 3, 2, 0.6, 1.0, 0.9, 0.5, 0.4, 0, 1.5}, 4, 12},     // Junon: coast, sea mist
        {{6, 4, 2, 1, 0.2, 0.4, 0.4, 0.2, 0.3, 0, 1.0}, 5, 14},     // Costa del Sol: mostly fine
        {{6, 4, 2, 1, 0.1, 0.2, 0.2, 0.1, 0.1, 0.8, 0}, 5, 14},     // Corel: dry, some dust
        {{7, 3, 1, 0.5, 0, 0.0, 0.1, 0, 0, 2.0, 0}, 5, 14},         // desert: sand
        {{2, 2, 3, 3, 1.5, 2.0, 2.0, 1.2, 1.0, 0, 0}, 3, 9},        // Gongaga: jungle, rains often and briefly
        {{6, 4, 2, 1, 0.2, 0.3, 0.3, 0.1, 0.2, 0.6, 0}, 5, 14},     // Cosmo Canyon: dry canyon
        {{2, 2, 3, 3, 1.5, 1.5, 1.4, 0.7, 0.5, 0, 0}, 4, 12},       // Nibel: mountain, misty and wet
        {{4, 4, 3, 2, 0.3, 0.8, 0.8, 0.5, 0.5, 0, 1.5}, 5, 14},     // sea
    };

    Region RegionOf(const std::string& loc, bool ocean)
    {
        if (ocean) return Sea;
        if (loc.size() < 4) return None;
        const int n = std::atoi(loc.substr(0, 4).c_str());
        switch (n) {
            case 1100: case 1110: case 1200: case 1210: case 1220: return Grass;
            case 1300: case 1310: case 1320: return Junon;
            case 2100: case 2110: case 2111: return Costa;
            case 2200: case 2260: return Corel;
            case 2300: case 2360: return Desert;   // 2360: the Dustbowl and Corel Prison, under the Gold Saucer (owner 2026-12-12)
            case 2400: case 2410: return Gongaga;
            case 2500: case 2510: return Cosmo;
            case 2600: case 2610: return Nibel;
            case 1: case 1000: case 2000: return Sea;
            default: return None;   // dungeons, the Gold Saucer, the north, Midgar, minigames: the game's own
        }
    }

    // neighbours: which weathers can follow which
    bool Neighbour(W a, W b)
    {
        static const std::vector<std::pair<W, W>> edges = {
            {Clear, Fair}, {Fair, Cloudy}, {Cloudy, Overcast}, {Overcast, Mist}, {Cloudy, Mist}, {Overcast, Drizzle},
            {Drizzle, Rain}, {Rain, Heavy}, {Heavy, Storm}, {Rain, Storm}, {Drizzle, Overcast}, {Rain, Overcast},
            {Fair, Sandstorm}, {Cloudy, Sandstorm}, {Fair, SeaMist}, {Cloudy, SeaMist}, {Mist, Fair}, {SeaMist, Clear},
            {Sandstorm, Clear}, {Drizzle, Cloudy}};
        for (auto& e : edges) if ((e.first == a && e.second == b) || (e.first == b && e.second == a)) return true;
        return false;
    }

    // ---- settings (pushed by the Lua mod from its settings file) ----
    struct Settings
    {
        bool enabled = true;
        double rain = 1.0;           // 0.4 dry, 1 normal, 2 wet
        bool storms = true;
        double flash = 1.0;          // lightning flash strength, 0 = off (photosensitivity)
        double volume = 1.0;         // weather sounds
        bool elements = false;       // elements follow the weather (gameplay; off by default)
        bool townsfolk = true;       // fewer passers-by in bad weather (townsfolk.hpp)
        bool haze = true;            // morning mist and evening haze on the clear weathers
        double morning_fog = 15.0, sunset_fog = 6.0;    // fog density multipliers for morning mist and evening haze
        double morning_tint = 0.45, sunset_tint = 0.4; // how far the fog colour moves to cool white / warm amber
        std::string air_time;        // test only: treat the sky as this time of day for the air (Morning, Sunset)
        bool wet_outfits = true;     // owner 2026-12-11: the orange glints are Red XIII's tail flame on the wet film; keep them
        std::string force;           // a weather name: held until "auto"
    } settings;

    // ---- state ----
    std::mt19937 rng{std::random_device{}()};
    double Rand(double a, double b) { return std::uniform_real_distribution<double>(a, b)(rng); }

    W cur = Clear;
    double until = 0;                // when the current weather ends
    std::array<W, RCount> remembered{};
    std::array<double, RCount> remembered_until{};
    Region region = None;
    bool running = false;           // the mod's weather is applied (or applying)
    bool sky_ok = false, sky_low = false;
    std::string sky_time = "Day", sky_family;
    // For this long after day/night names the new time, a read that finds both sets' fogs keeps the new one: the last
    // name in the alphabet won, so Night to Morning went back to "Night" 0.26 s after the swap until the Night set's
    // level left 2.3 s later (and Sunset to Night back to "Sunset", Morning to Day back to "Morning"); Kalm's Morning
    // swap stood at 51-71 against 24-26 for exactly that time, 26 of 28 (game test 2026-12-19). dev: w_swap_keep <s>
    double swap_keep = 5.0, swapped_at = -100;
    std::string swapped_to;
    void Retime(double seconds = -1, bool quiet = false);
    double air_seconds = 120;
    double force_seconds = 0;   // test and footage only: a forced weather arrives as a front over this many seconds   // how long the air takes to follow a new time of day
    double last_tick = 0, next_strike = 0, last_sky_read = -100;
    struct Pending { double at; W w; };
    std::vector<Pending> pending;    // staged parts of a front (rain starts after the sky turned)
    W pending_start = Clear;         // the weather to bring in when the gate opens
    bool seen_ocean = false;
    bool quality_known = false;      // a sky has been read, so sky_low is the player's quality setting
    bool quality_low = false;        // that setting, from the last open-world sky read (sky_low is reset off the open world)
    int saved_quality = -2;          // WeatherSkyQuality.txt: -2 not read yet, -1 none, 0 full, 1 low
    int sky_fetched = -1;            // the quality whose sky textures were asked for: -1 none, 0 full, 1 low

    // The quality setting of the last session's skies, so the first loading screen of a session can already ask
    // for the right sky textures (a sky is only read in the world). Tiny file beside the mod; read once, written
    // only when the quality seen differs from it.
    int SavedQuality()
    {
        if (saved_quality == -2) {
            saved_quality = -1;
            std::ifstream f(mod_dir / "WeatherSkyQuality.txt");
            std::string v;
            if (f >> v) saved_quality = v == "low" ? 1 : v == "full" ? 0 : -1;
            if (saved_quality >= 0) Log(std::string("sky quality from the last session: ") + (saved_quality ? "low" : "full"));
        }
        return saved_quality;
    }
    void SaveQuality(bool low)
    {
        if (SavedQuality() == int(low)) return;
        saved_quality = int(low);
        std::ofstream f(mod_dir / "WeatherSkyQuality.txt", std::ios::trunc);
        f << (low ? "low" : "full") << "\n";
        Log(std::string("sky quality saved: ") + (low ? "low" : "full"));
    }
    std::string why = "starting";

    // the loaded open-world sky, from the sky objects the core tracks
    void ReadSky()
    {
        std::set<std::wstring> names;
        // each fog's sky level is found once, at the scan (Core::Fog::level, the same test as before): this ran over
        // every fog's outers' names once a second (106 fogs, about 400 names built a second at Bill's Ranch)
        for (auto& f : fogs)
            if (!f.level.empty() && f.c.Get()) names.insert(f.level);
        static const wchar_t* allow[] = {L"GrassSky_Day", L"GrassSky_Sunset", L"GrassSky_Morning", L"GrassSky_Night",
            L"JunonSky_Day", L"JunonSky_Sunset", L"MountSky_Day", L"MountSky_Sunset", L"MountSky_Night", L"CosmoSky_Sunset",
            L"SouthSeaSky_Day", L"SouthSeaSky_Sunset", L"SouthSeaSky_Morning", L"WestSky_Day"};
        bool ok = false, bad = false, low = false;
        std::string time = "Day", family, list;
        for (auto& n : names) {
            list += Narrow(n) + " ";
            if (n.find(L"_NoLit") != std::wstring::npos || n.find(L"Before_") != std::wstring::npos) bad = true;
            for (auto* a : allow) {
                const std::wstring want = std::wstring(L"0001-WORLD_") + a;
                if (n.rfind(want, 0) == 0 && (n.size() == want.size() || n[want.size()] == L'_')) {
                    ok = true;
                    std::wstring lower = n;
                    for (auto& ch_ : lower) ch_ = wchar_t(towlower(ch_));
                    low = lower.find(L"_low") != std::wstring::npos;   // both spellings exist: GrassSky_Day_Low, SouthSeaSky_Day_low
                    const std::wstring w(a);
                    const size_t us = w.find(L'_');
                    family = Narrow(w.substr(0, us));
                    time = Narrow(w.substr(us + 1));
                }
            }
        }
        // (also when only the outgoing set's fogs are found yet: 0.03 s after a Grasslands Morning swap the read saw
        // the Night set alone and went back to Night for a second; game test 2026-12-19 on 47a93b4c)
        if (ok && !swapped_to.empty() && Now() - swapped_at < swap_keep) time = swapped_to;
        const bool now_ok = ok && !bad;
        if (now_ok != sky_ok || time != sky_time || family != sky_family)
            Log("sky: " + (list.empty() ? std::string("none") : list) + (now_ok ? "(open world, " + family + " " + time + (low ? ", low" : "") + ")" : "(not an open-world sky)"));
        const bool retime = now_ok && sky_ok && time != sky_time;
        sky_ok = now_ok; sky_low = low; sky_time = time; sky_family = family;
        if (retime) Retime();
        if (now_ok) { quality_known = true; quality_low = low; SaveQuality(low); }
    }

    // From day/night, as it swaps the sky's set: the new time at once, so the new set's fog, found a frame later, takes
    // the right sky (game test 2026-12-13: heavy rain into night, the night set's fog had the day storm sky for 0.7 s
    // until the sky read caught up, a purple frame)
    // (under the arrival curtain the air changes at once: it eased from 69 to 29 in view after the curtain lifted at
    // Cosmo Canyon, game test 2026-12-13)
    void TimeSwapped(const std::string& time, bool arriving = false)
    {
        swapped_to = time; swapped_at = Now();
        if (!sky_ok || time == sky_time) return;
        sky_time = time;
        Log("weather: time now " + time + " (day/night swap" + (arriving ? ", arrival: at once)" : ")"));
        if (arriving) Retime(0.0, true); else Retime();
    }

    // A night with no night set (Junon, Corel, Costa, Gongaga: the sunset set dressed as night) keeps the sunset's sky
    // picture, a warm band along the horizon at midnight (footage 2026-12-13, Junon). The Grasslands' own night picture
    // goes on it in fair weather instead (set by day/night, SetDressedNight).
    bool dressed_night = false;
    bool dressed_night_sky = true;   // dev: "dressed_night_sky 0"
    std::string SkyTexture(SkyKind k)
    {
        const bool day = sky_time == "Day", sunset = sky_time == "Sunset", night = sky_time == "Night";
        if (dressed_night && dressed_night_sky && (k == SkyOwn || k == SkyCloudy)) return TexPath("T_GrassSky_Night", sky_low);
        switch (k) {
            case SkyOwn: return "";
            case SkyCloudy:
                if (night) return "";
                if (sunset) return TexPath("T_GrassSky_Sunset-Cloud3", sky_low);
                if (sky_family == "MountSky" && day) return TexPath("T_MountSky_Cloudy", sky_low);
                return day ? TexPath("T_GrassSky_Day-Cloud3", sky_low) : "";
            case SkyOvercast:
                return TexPath(night ? "T_Before_MountSky_Night" : sunset ? "T_Before_MountSky_DayCave"
                               : sky_time == "Morning" ? "T_Before_MountSky_Morning" : "T_Before_MountSky_Day", sky_low);
            case SkyStorm:
                return TexPath(night ? "T_Before_MountSky_Night" : "T_IslandSky_Reunion", sky_low);
        }
        return "";
    }

    // The sky textures SkyTexture() can name, asked for ahead of need for one quality setting. They are large: a
    // synchronous load froze the game 0.9-2.3 s (game test 2026-12-11), so the loader takes them through the engine's
    // async loader, one at a time (dllmain.cpp, SkyAsync), or else only under loading screens. Which of them a region
    // uses depends on the time of day (an inn rest changes it), so all eight. If the quality differs from the one
    // asked for before (last session's guess, or the setting changed), the other set is let go.
    constexpr const char* SkyNames[] = {"T_GrassSky_Night", "T_GrassSky_Day-Cloud3", "T_GrassSky_Sunset-Cloud3", "T_MountSky_Cloudy", "T_Before_MountSky_Day",
                                        "T_Before_MountSky_DayCave", "T_Before_MountSky_Morning", "T_Before_MountSky_Night", "T_IslandSky_Reunion"};
    void PrefetchSkies(bool low)
    {
        if (sky_fetched == int(low)) return;
        if (sky_fetched >= 0) {
            Log(std::string("sky textures: quality is ") + (low ? "low" : "full") + ", letting the other set go");
            for (auto* n : SkyNames) if (const std::string p = TexPath(n, sky_fetched == 1); p != sky_texture) AssetRelease(p);
        }
        sky_fetched = int(low);
        for (auto* n : SkyNames) AssetPrefetch(TexPath(n, low));
    }

    // Loads cost 50-110 ms each at the safe point (game test 2026-12-11): ask for everything during loading screens,
    // where a hitch can't be seen. Sky textures for the quality seen (this session, else the last one).
    void Preload()
    {
        static bool assets_done = false;
        if (!assets_done) {
            assets_done = true;
            for (auto* p : {&RainLight, &RainDense, &Splash, &SandFx, &DustFx, &RainSnd, &WindSnd, &GaleSnd, &SandSnd,
                            &RollSnd, &CurveB, &CurveC, &Thunder1, &Thunder2}) AssetReady(*p);
            if (settings.wet_outfits) { for (auto& [k, path] : wet_packs) AssetReady(path); WetExtra::Preload(); }
            SkyExtras::Preload();
            WindChars::Preload();
            if (puddle_meshes) for (int i = 0; i < PuddleMeshCount; ++i) AssetReady(Narrow(PuddleMeshes[i]));
        }
        VClouds::Preload();   // the cloud material, if the volumetric cloud test is on
        if (quality_known) PrefetchSkies(quality_low);
        else if (SavedQuality() >= 0) PrefetchSkies(SavedQuality() == 1);
    }

    W Effective(W w)
    {
        if (!settings.storms && w == Storm) return Heavy;
        return w;
    }

    // every asset a weather needs; true once all are loaded (the loader serves one per safe point)
    bool Ready(W w)
    {
        const Look& l = Looks[w];
        std::vector<std::string> need;
        if (auto t = SkyTexture(l.sky); !t.empty()) need.push_back(t);
        if (l.rain >= 1) { need.push_back(RainLight); need.push_back(RainSnd); }
        if (l.rain >= 2) { need.push_back(RainDense); need.push_back(Splash); }
        if (l.wind > 0) need.push_back(WindSnd);
        if (l.wind >= 0.7) need.push_back(GaleSnd);
        if (l.wind > 0) for (auto& a : WindChars::Anchors) need.push_back(a.path);   // hair and cloth presets
        if (l.sand) { need.push_back(SandFx); need.push_back(DustFx); need.push_back(SandSnd); }
        if (l.strikes_per_min > 0) { for (auto* p : {&CurveB, &CurveC, &Thunder1, &Thunder2, &RollSnd}) need.push_back(*p); }
        bool all = true;
        for (auto& p : need) if (!AssetReady(p) && !AssetFailed(p)) all = false;   // a failed asset is left out, never waited for
        return all;
    }

    void SetChannel(int i, double target, double seconds)
    {
        ch[i].target = target;
        ch[i].rate = std::abs(ch[i].target - ch[i].cur) / std::max(seconds, 1e-3);
    }

    // the parts that start or stop with the weather: effects and sounds (kept running: re-started after a load)
    // Weather sound loudness (owner 2026-12-11: "still quite subtle"). The cause was the fade-in (Owned::vol_now in
    // weather.hpp): sounds started silent and stayed so. With that fixed, the rain loop sat about 5 dB under the jungle
    // and beach ambience (OBS meter, Gongaga and Costa del Sol, 2026-12-12), so the loops play at three times their
    // level: a multiplier over 1 still adds (x2 +1.9 dB, x4 +4.3 dB on the weather's own share). Setting sound_boost.
    // The thunder keeps its own level (it was always heard).
    inline double Loud = 3.0;
    inline int sound_copies = 1;   // (more copies of one sound added nothing: the game plays one; game test 2026-12-12)
    int SoundCopies() { return sound_copies; }
    double SoundVolume() { return std::clamp(settings.volume, 0.0, 1.0); }

    double wet_box_stops = 3.0;   // the wet look goes off inside an exposure box this far over the sky's; dev: wet_box_stops
    bool wet_box_off = false;
    double wet_box_said = 0;
    void Parts(W w, double fade)
    {
        Slow s_parts("parts");
        const Look& l = Looks[w];
        const double v = std::clamp(settings.volume, 0.0, 1.0);
        auto fx = [&](const char* key, bool on, const std::string& path) {
            if (on) { Slow s_("start effect", &path); StartOwned(std::string("fx:") + key, path, false, 1.0, 0.0); } else if (FindOwned(std::string("fx:") + key)) StopOwned(std::string("fx:") + key, fade);
        };
        auto snd = [&](const char* key, double vol, const std::string& path) {
            for (int i = 0; i < 6; ++i) {
                const std::string k = std::string("snd:") + key + (i ? "#" + std::to_string(i + 1) : "");
                if (vol > 0.01 && i < sound_copies) { if (!FindOwned(k)) { Slow s_("start sound", &path); StartOwned(k, path, true, vol, fade); } else SetOwnedVolume(k, vol, fade); }
                else if (FindOwned(k)) StopOwned(k, fade);
            }
        };
        fx("rain1", l.rain == 1 || l.rain >= 3, RainLight);   // heavy rain stacks both field rains: the cutscene rain
        fx("rain2", l.rain >= 2, RainDense);                   // drew a large white blade by the camera (2026-12-11)
        fx("splash", l.rain >= 2, Splash);
        fx("sand", l.sand, SandFx);
        fx("dust", l.sand, DustFx);
        fx("dust2", l.sand, DustFx);   // a second dust: one was too little for the wind (owner 2026-12-11)
        snd("rain", (l.rain == 0 ? 0.0 : l.rain == 1 ? 0.45 : l.rain == 2 ? 0.8 : 1.0) * Loud * v, RainSnd);
        snd("wind", l.wind * 0.8 * Loud * v, WindSnd);
        snd("gale", (l.wind >= 0.7 ? (l.wind - 0.5) * 1.6 : 0.0) * Loud * v, GaleSnd);
        snd("sand", (l.sand ? 1.0 : 0.0) * Loud * v, SandSnd);
        snd("roll", (l.strikes_per_min > 0 ? 0.35 : 0.0) * Loud * v, RollSnd);
        // drizzle and rain dampen clothes (light), heavy rain and storms soak them (full) (owner 2026-12-12; this
        // replaces the "How wet clothes get" setting)
        // ... but not inside an exposure box far over the sky's, where the wet gloss reads white (Core::BoxOverSky)
        if (settings.wet_outfits && l.rain >= 1) {
            const double over = Core::BoxOverSky();
            const bool off = wet_box_off ? over > wet_box_stops - 1.0 : over > wet_box_stops;
            if (off != wet_box_off || std::abs(over - wet_box_said) >= 1.0) {
                wet_box_off = off; wet_box_said = over;
                char b[240];
                std::snprintf(b, sizeof(b), "wet look: the player's exposure box is %+.1f stops over the sky's (%s): %s", over,
                              Narrow(Core::box_over_level).c_str(), off ? "off in here, the gloss would read white" : "on");
                Log(b);
            }
        } else { wet_box_off = false; wet_box_said = 0; }
        const bool wet = settings.wet_outfits && l.rain >= 1 && !wet_box_off;
        if (wet) { WetExtra::SetLevel(l.rain >= 3 ? "full" : "light"); for (auto& [k, path] : wet_packs) AssetReady(path); }
        if (wet != wet_party) { Slow s_("wet party"); ApplyWetParty(wet); }
        { Slow s_("wet extra"); WetExtra::Tick(wet, Now()); }   // Aerith: runtime wet twins (no game pack for her outfit)
    }

    void SetTint(uint32_t tint, double amount, double seconds)
    {
        if (amount > 0) {
            // a new colour while an old tint shows: keep the change gradual by starting from the blend on screen
            const uint8_t want[3] = {uint8_t(tint >> 16), uint8_t(tint >> 8), uint8_t(tint)};
            if (std::memcmp(want, tint_rgb, 3) != 0 && ch[Tint].cur > 0.01) ch[Tint].cur *= 0.5;
            std::memcpy(tint_rgb, want, 3);
        }
        SetChannel(Tint, amount, seconds);
    }

    // Morning mist and evening haze (owner-approved 2026-12-11): the clear weathers get a cool, thicker air when the
    // sky is a Morning set and a thin warm haze at Sunset. The game has no clock; the loaded sky set is the time of day.
    // Starting values, to tune in the game.
    // The time of day's share of morning mist and evening haze, from the day/night clock (daynight.hpp) while it runs:
    // the air follows the clock, not the sky set, which swaps in one frame (owner's playtest 2026-12-12; game test
    // 2026-12-13: the night set came in under the evening's x6 haze for 3 s, a purple-white frame)
    constexpr double BaseWind = 0.25;   // the plant and cloth wind in calm weather (cloudy's old strength)
    bool air_clock = false;
    double night_share = 0;   // how much of the hour is night (day/night), for the townsfolk
    double light_ref_ev = -6;     // above this exposure bias the game's own night set is on screen (dev: light_ref_ev)
    double light_night_set_stops = -12;   // our lights there (dev: light_set_stops)
    double light_ev = 0;      // the sky's exposure bias now
    // On a dressed night (a sunset or day set darkened) the lights keep the look they were set at, Corel's night: about
    // -16 on screen. A brighter dressed night shows them as many stops brighter: a night held by day-only lighting
    // (the Grasslands Port, -13.7) and a place lifted on its exposure boxes (Under Junon, +2.5) whited out the party
    // by Red XIII's tail light, at about 2.5 stops over (tour 2026-12-14, P4). They come down by those stops.
    double light_dressed_ev = -16.0;   // dev: light_dressed_ev
    double light_ev_said = 1e9;
    double air_morning = 0, air_sunset = 0;
    // from day/night every half second: the clock's shares; the air eases along with it
    void SetAirClock(bool on, double morning, double sunset)
    {
        const bool changed = on != air_clock || std::abs(morning - air_morning) > 0.01 || std::abs(sunset - air_sunset) > 0.01;
        air_clock = on; air_morning = morning; air_sunset = sunset;
        if (changed && running) Retime(on ? 1.0 : air_seconds, on);
    }
    void TimeOfDayAir(W w, double& fog, uint32_t& tint, double& amount)
    {
        if (!settings.haze || !(w == Clear || w == Fair || w == Cloudy)) return;
        if (air_clock && settings.air_time.empty()) {
            fog *= (1.0 + (settings.morning_fog - 1.0) * air_morning) * (1.0 + (settings.sunset_fog - 1.0) * air_sunset);
            const double m = settings.morning_tint * air_morning, s = settings.sunset_tint * air_sunset;
            if (std::max(m, s) > amount) { tint = s >= m ? 0xF0C090 : 0xDCE4EC; amount = std::max(m, s); }
            return;
        }
        const std::string& t = settings.air_time.empty() ? sky_time : settings.air_time;
        if (t == "Morning") { fog *= settings.morning_fog; if (amount < settings.morning_tint) { tint = 0xDCE4EC; amount = settings.morning_tint; } }
        else if (t == "Sunset") { fog *= settings.sunset_fog; if (amount < settings.sunset_tint) { tint = 0xF0C090; amount = settings.sunset_tint; } }
    }

    // the sky set changed under a running weather (morning turned to day, a rest at an inn): ease the air over
    // day/night: the night is (or is no longer) a dressed sunset; the sky picture follows, through a dip (6 s)
    // at once on an arrival (under the curtain or just after it): the 6 s change brightened Junon from 24 to 42 in the
    // seconds after a fast travel (game test 2026-12-13, OBS frames)
    void SetDressedNight(bool on, bool arriving = false)
    {
        if (on == dressed_night) return;
        dressed_night = on;
        night_floor = on; force_write = true;   // the horizon floor (Core::Write)
        Log(std::string("weather: ") + (on ? "a dressed night: the night sky picture" : "the dressed night ends: the set's own sky picture") + (arriving ? " (arrival: at once)" : ""));
        if (running) SkyTo(SkyTexture(Looks[cur].sky), arriving ? 0.0 : 6.0);
    }
    void Retime(double seconds, bool quiet)
    {
        if (!running) return;
        if (seconds < 0) seconds = air_seconds;
        const Look& l = Looks[cur];
        double fog = l.fog;
        uint32_t tint = l.tint;
        double amount = l.tint_amount;
        TimeOfDayAir(cur, fog, tint, amount);
        SetChannel(FogScale, fog, seconds);
        SetTint(tint, amount, seconds);
        // the weather's sky for the new time, at once: the set swapped in one frame, and the day storm sky's dip-and-swap
        // (8 s) left a night set under it (a day storm sky stayed into the night: owner's playtest 2026-12-12)
        SkyTo(SkyTexture(l.sky), 0.0);
        if (!quiet) {
            char b[64] = "";
            if (air_clock) std::snprintf(b, sizeof b, " (clock: mist %.2f, haze %.2f)", air_morning, air_sunset);
            Log("weather: air for " + sky_time + b + " (fog x" + std::to_string(fog).substr(0, 4) + ")");
        }
    }

    // start moving to weather w: the light first, the rain once the sky has turned
    void Begin(W w, double seconds, bool front)
    {
        const Look& l = Looks[w];
        clearing = false;
        active = true;
        SkyTo(SkyTexture(l.sky), seconds);
        SetChannel(SunScale, l.sun, seconds);
        SetChannel(ExposureAdd, l.exposure, seconds);
        double fog = l.fog;
        uint32_t tint = l.tint;
        double tint_amount = l.tint_amount;
        TimeOfDayAir(w, fog, tint, tint_amount);
        SetChannel(FogScale, fog, seconds);
        SetChannel(Wetness, l.wet, seconds * 1.5);   // the ground takes longer to wet and to dry
        SetChannel(FlashGain, std::clamp(settings.flash, 0.0, 1.0), 1.0);
        SetTint(tint, tint_amount, seconds);
        // plants and the party move in every weather (owner 2026-12-13): a breeze when the weather brings no wind of
        // its own, and windy weather a little stronger than before; the wind's sound stays with the weather
        SetChannel(Wind, l.wind <= 0 ? BaseWind : std::min(1.0, l.wind + 0.1), seconds);
        pending.clear();
        const bool heavier = l.rain > Looks[cur].rain || (l.sand && !Looks[cur].sand);
        if (front && heavier) pending.push_back({Now() + seconds * 0.5, w});   // rain after the sky has turned
        else Parts(w, front ? std::min(seconds, 20.0) : 5.0);
        if (l.strikes_per_min > 0 && next_strike < Now()) next_strike = Now() + Rand(10, 40);
        cur = w;
        if (SkyTexture(l.sky).empty() && l.sky != SkyOwn) Log("weather: no sky texture for " + std::string(WName[w]) + " at " + sky_time);
    }

    W PickNext()
    {
        const Climate& c = Climates[region];
        double total = 0;
        std::array<double, WCount> p{};
        for (int i = 0; i < WCount; ++i) {
            const W w = W(i);
            if (w == cur || !Neighbour(cur, w)) continue;
            double x = c.weight[i];
            if (Looks[i].rain > 0) x *= settings.rain;
            if (w == Storm && !settings.storms) x = 0;
            if (w == Mist && sky_time == "Morning") x *= 4;   // morning mist
            if (w == Mist && sky_time == "Night") x *= 2;
            p[i] = x;
            total += x;
        }
        if (total <= 0) return cur;
        double r = Rand(0, total);
        for (int i = 0; i < WCount; ++i) { if ((r -= p[i]) <= 0 && p[i] > 0) return W(i); }
        return cur;
    }

    void StandDown(const std::string& reason, double seconds)
    {
        if (running) {
            Log("weather: stand down (" + reason + "), fade over " + std::to_string(int(seconds)) + " s");
            for (int i = 0; i < ChCount; ++i) SetChannel(i, Neutral[i], seconds);
            for (auto& o : owned) if (o.stop_at < 0 && o.key.rfind("snd:thunder", 0) != 0) StopOwned(o.key, std::min(seconds, 10.0));
            if (wet_party) ApplyWetParty(false);
            sky_texture.clear();
            pending.clear();
            clearing = true;
            running = false;
        }
        why = reason;
    }

    W Named(const std::string& n)
    {
        for (int i = 0; i < WCount; ++i) if (n == WName[i]) return W(i);
        if (n == "storm") return Storm;
        if (n == "heavy") return Heavy;
        return WCount;
    }

    void RegisterPacks()
    {
        static bool done = false;
        if (done) return;
        done = true;
        const char* packs[][2] = {
            {"PC0000", "/Game/Character/Player/PC0000_22_Cloud_StandardWet/Material/PC0000_22_MaterialPack.PC0000_22_MaterialPack"},
            {"PC0001", "/Game/Character/Player/PC0001_09_Barret_StandardWet/Material/PC0001_09_MaterialPack.PC0001_09_MaterialPack"},
            {"PC0002", "/Game/Character/Player/PC0002_13_Tifa_StandardWet/Material/PC0002_13_MaterialPack.PC0002_13_MaterialPack"},
            {"PC0005", "/Game/Character/Player/PC0005_09_Yuffie_StandardWet/Material/PC0005_09_MaterialPack.PC0005_09_MaterialPack"}};
        for (auto& p : packs) wet_packs[p[0]] = p[1];
    }

    void Tick(double now)
    {
        { Slow s_("packs"); RegisterPacks(); }
        // our lights against the exposure on screen (Core::SkyEv): the strengths were set on dressed nights (exposure bias
        // about -16); the game's own night sets read about +1 and whited the screen out with them (Red XIII's tail light at
        // Bill's Ranch: a mean of 132 against 24). Not one exponential: -15.5 as the reference left the flame unseen there
        // (38 by the tail against 35 without); 12 stops down was a warm pool of light (76). Game test 2026-12-13.
        {
            const double ev = Core::SkyEv();
            light_ev = std::isnan(ev) ? light_ref_ev : ev;
        }
        // (the area boxes' lift over the sky's exposure counts where there is one: a place's night trim is on its boxes)
        const double light_on_screen = light_ev + (Core::tod.on ? std::max(0.0, Core::tod.box_ev_add - Core::tod.ev_add) : 0.0);
        const double light_k = light_ev > light_ref_ev ? std::exp2(light_night_set_stops)
                                                       : std::exp2(-std::clamp(light_on_screen - light_dressed_ev, 0.0, 8.0));
        if (std::abs(light_ev - light_ev_said) > 0.5) { light_ev_said = light_ev; Log("lights: sky exposure " + std::to_string(light_ev).substr(0, 5) + ", our lights x" + std::to_string(light_k).substr(0, 6)); }
        { Slow s_("headlights"); Headlights::Tick(now, &Core::Pawn, night_share, Context::cur.free_roam, light_k); }
        { Slow s_("tail light"); TailLight::Tick(now, night_share, Context::cur.free_roam && !Headlights::buggy.Get(), light_k); }
        // the exposure where the player stands: an area box over the sky's holds its own (BoxOverSky), and its night trim
        const bool dark = night_share > 0.1 && Context::cur.free_roam && light_ev <= light_ref_ev;
        { Slow s_("town lamps"); TownLamps::Tick(now, &Core::Pawn, night_share, Context::cur.free_roam, dark, dark ? light_on_screen + Core::BoxOverSky() : light_ev); }
        // (the boxes' night trim only where the player is in one: at Condor Hill, in none, it dimmed the butterfly by 4 stops)
        const double box_stops = Core::BoxOverSky();
        const bool box_here = !Core::box_over_level.empty();
        { Slow s_("guiding light"); GuidingLight::Tick(now, &Core::Pawn, Context::cur.free_roam && !Context::cur.scene && !Headlights::buggy.Get(), GuidingLight::Share(light_ev > light_ref_ev, light_k, (box_here ? light_on_screen : light_ev) - light_dressed_ev, box_stops), Context::cur.battle); }
        // lightning, scheduled every frame so strikes keep their own rhythm
        if (running && Looks[cur].strikes_per_min > 0 && settings.flash >= 0 && now >= next_strike) {
            const bool b = Rand(0, 1) < 0.5;
            const double distance_s = Rand(0.4, 4.5);   // thunder follows the flash by distance (~340 m/s)
            const double gain = std::clamp(1.2 - distance_s / 5.0, 0.25, 1.0);
            if (AssetReady(b ? CurveB : CurveC)) AddStrike(b ? CurveB : CurveC, b ? Thunder1 : Thunder2, distance_s, gain);
            next_strike = now + Rand(0.5, 1.5) * 60.0 / Looks[cur].strikes_per_min + 25.0;   // the curves carry 2-3 strikes each
        }
        for (auto it = pending.begin(); it != pending.end();) {
            if (now >= it->at) { if (running) { Slow s_("parts (front)"); Parts(it->w, 20.0); } it = pending.erase(it); } else ++it;
        }
        {
            // fewer passers-by in bad weather: every frame (its work is sliced), out of the player's view
            Slow s_("townsfolk");
            const auto& c = Context::cur;
            // and at night (owner 2026-12-13: fewer at night; in heavy rain, storms and sandstorms only those with
            // a function, whom the townsfolk rule never touches)
            const double weather_bad = !running ? 0.0 : cur == Drizzle ? 0.3 : cur == Rain ? 0.6 : cur == Heavy ? 1.0
                             : cur == Storm ? 1.0 : cur == Sandstorm ? 1.0 : 0.0;
            const double bad = std::max(weather_bad, running ? 0.7 * night_share : 0.0);
            Townsfolk::Tick(now, bad, running && settings.enabled && settings.townsfolk && c.free_roam,
                            c.battle || !c.menu, c.pawn ? CameraManager() : nullptr);
        }
        {
            // wet characters: their material work, a step at a time within WetCharacters.ini's budget_ms
            Slow s_("wet frame");
            const auto& c = Context::cur;
            WetExtra::Frame(now, c.pawn ? CameraManager() : nullptr);
        }
        if (now - last_tick < 1.0) return;
        last_tick = now;

        const auto& c = Context::cur;
        if (c.scene && !c.battle) { StandDown("cutscene", 1.0); return; }   // a story scene is the game's, at once (context.hpp)
        // and the combat simulator: its fights are battles, which keep the weather below, so rain and a storm's dark
        // sun and exposure went in with the player (code review after a player's report, 2026-12-14)
        if (c.vr) { StandDown("combat simulator", 1.0); return; }
        static bool had_pawn = false;
        static double arrived_at = -100;
        if (!c.pawn) { had_pawn = false; VClouds::Remove("loading screen"); Preload(); return; }   // loading or no world: hold everything, load what may be needed
        if (!had_pawn) { had_pawn = true; arrived_at = now; }
        // After a load the player may arrive in a scene (a chapter's opening from Chapter Select) before its cinema
        // can be found: running weather carried over the load stops at once unless the game gives the player its main
        // menu (game test 2026-12-12: a thunderstorm went on into the Chapter 12 opening for 12 s).
        if (running && !c.menu && !c.battle && now - arrived_at < 30.0) { StandDown("no control after a load", 1.0); return; }
        {
            // once a session, in free roam with no weather of ours showing: draw the effects once, unseen (WarmEffects)
            static bool warmed = false;
            if (!warmed && c.free_roam && !c.battle && (!running || cur == Clear)) {
                const std::vector<std::string> fx = {RainLight, RainDense, Splash, SandFx, DustFx};
                bool ready = true;
                for (auto& p : fx) if (!AssetReady(p) && !AssetFailed(p)) ready = false;
                if (ready) { warmed = true; Slow s_("warm effects"); WarmEffects(fx); }
            }
        }
        if (fogs.empty() || std::any_of(fogs.begin(), fogs.end(), [](Fog& f) { return !f.c.Get(); }) || now - last_sky_read > 10) {
            Core::Scan();                          // rate-limited inside
            last_sky_read = now;
        }
        ReadSky();
        if (quality_known) PrefetchSkies(quality_low);   // asynchronous in play (or held for a loading screen)
        // the location must hold for 2 s: arriving, the game reports 0001-WORLD and the ocean for a few seconds
        // before the area's own ID (game test 2026-12-11)
        static std::string seen_loc;
        static double seen_since = 0;
        if (c.location != seen_loc || c.ocean != seen_ocean) { seen_loc = c.location; seen_ocean = c.ocean; seen_since = now; }
        // and the same after every load, even to the same location: the new level's sky is not read yet (game test
        // 2026-12-12: a fast travel within Costa del Sol stood the storm down as "not an open-world sky")
        if (now - seen_since < 5.0 || now - arrived_at < 5.0) return;   // 2 s was not enough at Gongaga (the ocean held 4.6 s)
        const Region r = c.location.empty() ? None : RegionOf(c.location, c.ocean);

        std::string off;
        if (!settings.enabled) off = "switched off";
        else if (!c.free_roam) off = "not free roam";
        else if (r == None) off = "no climate here (" + (c.location.empty() ? std::string("?") : c.location) + ")";
        else if (!sky_ok) {
            // the sky reads as none for a moment while day/night swaps a set (game test 2026-12-13: the weather stood
            // down at every swap): wait for it
            if (Now() - tod_swap_at < 8.0) return;
            off = "not an open-world sky";
        }
        {
            Slow s_el("elements");
            Elements::Update(settings.elements && running && off.empty(),
                             (cur == Rain || cur == Heavy || cur == Storm) ? 1 : cur == Sandstorm ? 2 : 0, c.battle);
        }
        SkyExtras::Gate(running && off.empty(), sky_time != "Night");   // rainbows: only with our weather, by day
        {
            // the volumetric cloud test (vclouds.hpp, off by default): one cloud layer while the gate is open, its
            // cover following the sun channel (1 clear ... 0.06 storm), so it moves with a front; battles hold it
            Slow s_vc("vclouds");
            UObject* sun = nullptr;
            float best = -1;
            for (auto& s : suns) if (UObject* o = s.c.Get(); o && s.base > best) { best = s.base; sun = o; }
            const double cover = std::clamp((1.0 - ch[SunScale].cur) / 0.94, 0.0, 1.0);
            VClouds::Tick(now, off.empty(), c.battle, CameraManager(), sun, cover, WName[cur], Cost::avg);
        }
        if (c.battle && running) return;           // battles keep the weather
        if (!off.empty()) { StandDown(off, off == "switched off" ? 5.0 : 20.0); return; }
        // The sky texture must be the one for this weather at this time: a day storm sky held into the night burned the
        // screen white (owner's playtest 2026-12-12, heavy rain chosen in the settings window, then a fast travel).
        if (running && !clearing) {
            const std::string want = SkyTexture(Looks[cur].sky);
            if (want != (sky_swap_pending ? sky_next : sky_texture)) {
                Log("weather: sky texture put right for " + std::string(WName[cur]) + " at " + sky_time);
                SkyTo(want, 4.0);
            }
        }
        // Our weather starts only while the game would open its main menu: a scene, a conversation or a chapter's
        // opening locks it, sometimes before its cinema can be seen (game test 2026-12-12: the Chapter 12 opening
        // was found as a scene 11 s after the player pawn came). Running weather is not stopped by the lock alone.
        if (!running && !c.menu && !c.battle) return;

        if (r != region) {
            if (region != None) { remembered[region] = cur; remembered_until[region] = until; }
            region = r;
            W w = remembered_until[r] > now ? remembered[r] : W(Clear);
            if (remembered_until[r] <= now) {
                // first visit (or long ago): start from a likely weather for the region
                const Climate& cl = Climates[r];
                double total = 0; for (double x : cl.weight) total += x;
                double x = Rand(0, total);
                for (int i = 0; i < WCount; ++i) if ((x -= cl.weight[i]) <= 0) { w = W(i); break; }
                until = now + Rand(cl.min_minutes, cl.max_minutes) * 60.0;
            } else until = remembered_until[r];
            Log(std::string("weather: region ") + RName[r] + " (" + c.location + "), " + WName[w]);
            cur = Clear;
            running = false;
            pending.clear();
            pending_start = Effective(w);
        }
        if (!settings.force.empty()) {
            const W f = Named(settings.force);
            if (f != WCount && (f != cur || !running) && Ready(f)) {
                Log(std::string("weather: set now: ") + WName[f]);
                if (Looks[Effective(f)].strikes_per_min <= 0) EndStrikes(2.0);
                const bool running_before = running;
                running = true;
                // test and footage: force_seconds > 0 brings it in as a real front (sky first, rain after)
                if (force_seconds > 0 && running_before) Begin(f, force_seconds, true);
                else Begin(f, 15.0, false);
                until = now + 1e9;
            } else if (running && pending.empty()) Parts(cur, 5.0);
            return;
        }
        if (!running) {
            // arriving (load, fast travel, end of a story lock): the region's weather is already there
            const W w = pending_start;
            if (!Ready(w)) { why = "loading assets"; return; }
            running = true;
            why = "";
            Log(std::string("weather: ") + WName[w] + " in " + RName[r] + ", " + sky_time);
            cur = Clear;
            Begin(w, 20.0, false);
            return;
        }
        // keep effects and sounds alive (a load replaces the player and its attached parts)
        if (pending.empty()) Parts(cur, 5.0);
        if (now >= until) {
            const W next = Effective(PickNext());
            if (next != cur) {
                if (!Ready(next)) return;          // try again next second
                const double secs = Rand(60, 180);
                Log(std::string("weather: front ") + WName[cur] + " -> " + WName[next] + " over " + std::to_string(int(secs)) + " s");
                Begin(next, secs, true);
            }
            const Climate& cl = Climates[region];
            until = now + Rand(cl.min_minutes, cl.max_minutes) * 60.0;
        }
        pending_start = cur;
    }

    std::string Line()
    {
        char buf[256];
        std::snprintf(buf, sizeof(buf), "weather %s, region %s, sky %s %s%s, next change in %.0f s, %s", WName[cur], RName[region],
                      sky_family.c_str(), sky_time.c_str(), sky_ok ? "" : " (not open world)", std::max(0.0, until - Now()),
                      running ? "running" : ("off: " + why).c_str());
        return buf;
    }

    void Setting(const std::string& k, const std::string& v)
    {
        const double d = std::atof(v.c_str());
        if (k == "enabled") { settings.enabled = d != 0; if (!settings.enabled) Townsfolk::RestoreAll("weather switched off"); }
        else if (k == "rain") settings.rain = std::clamp(d, 0.0, 4.0);
        else if (k == "storms") settings.storms = d != 0;
        else if (k == "flash") { settings.flash = std::clamp(d, 0.0, 1.0); if (running) SetChannel(FlashGain, settings.flash, 1.0); }
        else if (k == "volume") settings.volume = std::clamp(d, 0.0, 1.0);
        else if (k == "wet_outfits") settings.wet_outfits = d != 0;
        else if (k == "wet_box_stops") wet_box_stops = std::clamp(d, 0.5, 30.0);
        else if (k == "wet_level") {}   // old setting: the weather picks the level now
        else if (k == "haze") { settings.haze = d != 0; Retime(); }
        else if (k == "morning_fog") { settings.morning_fog = std::clamp(d, 1.0, 40.0); Retime(); }
        else if (k == "sunset_fog") { settings.sunset_fog = std::clamp(d, 1.0, 40.0); Retime(); }
        else if (k == "morning_tint") { settings.morning_tint = std::clamp(d, 0.0, 1.0); Retime(); }
        else if (k == "sunset_tint") { settings.sunset_tint = std::clamp(d, 0.0, 1.0); Retime(); }
        else if (k == "force_seconds") { force_seconds = std::clamp(d, 0.0, 600.0); }
        else if (k == "dressed_night_sky") { dressed_night_sky = d != 0; if (running) SkyTo(SkyTexture(Looks[cur].sky), 0.0); }
        else if (k == "air_seconds") { air_seconds = std::clamp(d, 1.0, 600.0); }
        else if (k == "air_time") { settings.air_time = v == "-" ? "" : v; Retime(); }
        else if (k == "townsfolk") { settings.townsfolk = d != 0; Townsfolk::SetEnabled(settings.townsfolk); }
        else if (k == "elements") settings.elements = d != 0;
        else if (k == "puddle_meshes") puddle_meshes = v == "1";
        else if (k == "puddle_sink") { puddle_sink = std::atof(v.c_str()); ClearPuddles(); }   // test knobs
        else if (k == "puddle_size") { std::sscanf(v.c_str(), "%lf %lf", &puddle_min, &puddle_span); ClearPuddles(); }
        else if (k == "puddle_mesh") { puddle_mesh = std::atoi(v.c_str()); ClearPuddles(); }
        else if (k == "force") { settings.force = v == "auto" ? "" : v; if (settings.force.empty()) until = Now() + 60; }
        else if (k == "sound_boost") { Loud = std::clamp(d, 0.0, 16.0); }
        else if (k == "test_ignore_story_lock") Context::ignore_story_lock = d != 0;
        else if (k == "sound_copies") { sound_copies = std::clamp(int(d), 1, 6); }
        else if (k == "rain_tilt") Core::rain_tilt = std::clamp(d, 0.0, 45.0);   // degrees at full wind (weather.hpp)
        else if (k == "shelter_rain") Core::shelter_rain = d != 0 ? 1 : 0;   // rain keeps falling outside cover (weather.hpp)
        else if (k == "park_clear_m") Core::park_clear_m = std::clamp(d, 1.0, 20.0);
        else if (k == "park_count") Core::park_count = std::clamp(int(d), 0, 8);
        else if (k == "park_far_m") Core::park_far_m = std::clamp(d, 6.0, 60.0);
        else if (k == "rain_detach_test") Core::rain_detach_test = d != 0 ? 1 : 0;   // test knob
        else if (k == "shelter_rays") Core::shelter_rays = std::clamp(int(d), 1, 5);
        else if (k == "shelter_complex") Core::shelter_complex = d != 0 ? 1 : 0;   // test knob
        else if (k == "shelter_debug") Core::shelter_debug = d != 0 ? 1 : 0;       // test knob
        else if (Headlights::Setting(k, v)) {}   // headlights, headlights_intensity
        else if (TailLight::Setting(k, v)) {}    // tail_light, tail_light_intensity, tail_light_radius
        else if (TownLamps::Setting(k, v)) {}    // town_lamps, town_lamps_gain, town_lamps_glass ...
        else if (GuidingLight::Setting(k, v)) {} // guiding_light, guiding_light_cd, guiding_light_radius ...
        else if (HudMarks::Setting(k, v)) {}     // hud_marks, hud_dump, hud_glint_offset, hud_tint
        else if (k == "light_dressed_ev") { light_dressed_ev = d; light_ev_said = 1e9; }
        else if (k == "light_ref_ev") { light_ref_ev = d; light_ev_said = 1e9; }
        else if (k == "light_set_stops") { light_night_set_stops = d; light_ev_said = 1e9; }
        else if (k == "night_lights") { Headlights::Setting("headlights", v); TailLight::Setting("tail_light", v); }
        else if (WindChars::Setting(k, v)) {}   // wind_chars, wind_chars_gain, wind_chars_mode, wind_chars_max
        else if (PhotoMode::Setting(k, v)) {}   // photo_freeze, photo_debug (photo_mode.hpp)
        else if (SkyExtras::Setting(k, v)) {}   // rainbows, bolts, ground_light, and the test knobs
        else if (DayNight::Setting(k, v)) {}    // day_night, day_minutes, time_now (daynight.hpp)
        else if (VClouds::Setting(k, v)) {}     // vclouds, vclouds_bottom_km, vclouds_height_km, vclouds_view_scale, vclouds_density, vclouds_sun
        else { Log("setting: unknown " + k); return; }
        Log("setting " + k + " = " + v);
    }
}

// Weather core: every visual and audible change the mod makes, driven once a frame at the game-thread safe point.
//
// * Channels: one value per effect (sun scale, exposure offset, fog scale, wetness, ...), each moving toward its
//   target at its own rate, so a front rolls in over minutes and nothing pops. Lua (the climate) sets targets only.
// * Exact restore: the first time the core touches a sky object it records the game's own value; when every channel
//   is back at neutral and Clear was asked for, it writes those values back exactly and lets go of everything.
// * Ownership: effects and sounds are spawned attached to the player (their actor keeps them alive) and kept as Refs;
//   every call checks the Ref first. Assets swapped out of the level (sky textures) are root-set until restored.
// * Lightning: strike curves sampled every frame (probe 2 drove them from Lua at ~12 fps, which stepped).
#pragma once
#include "reflect.hpp"
#include "slow.hpp"
#include "context.hpp"
#include "wet_extra.hpp"
#include "sky_extras.hpp"
#include "wind_chars.hpp"
#include "headlights.hpp"
#include "town_lamps.hpp"
#include "guiding_light.hpp"
#include "vclouds.hpp"

namespace WeatherNative::PlantWind { void Set(float strength, float dir_x, float dir_y, float gust); }
namespace WeatherNative::SettingsMenu { void Frame(double now); }
namespace WeatherNative::GroundWet { void Set(float wetness, bool immediate); void SetPlace(const std::string& location); }
namespace WeatherNative::HudMarks { inline void RestoreAll(); }   // hud_marks.hpp
namespace WeatherNative::PhotoMode { bool Frame(double now); bool Setting(const std::string& k, const std::string& v); }   // photo_mode.hpp

#include <algorithm>
#include <cstring>
#include <cmath>
#include <unordered_map>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace WeatherNative
{
    void Log(const std::string& line);
    double Now();
    extern std::filesystem::path mod_dir;   // dllmain.cpp

    RC::Unreal::UObject* AssetReady(const std::string& path);   // loaded and kept by the loader, or null
    bool AssetFailed(const std::string& path);                  // asked for and could not be loaded
}

namespace WeatherNative::Director
{
    void Tick(double now);
    void Setting(const std::string& k, const std::string& v);
    double SoundVolume();   // the Weather sounds setting (thunder)
    int SoundCopies();      // each weather sound plays as this many copies (louder: the game caps a sound's volume at 1)
}

namespace WeatherNative::Core
{
    using namespace R;

    enum Ch { SunScale, ExposureAdd, FogScale, Wetness, FlashGain, Tint, Wind, ChCount };
    constexpr const char* ChName[ChCount] = {"sun", "exposure", "fog", "wet", "flash_gain", "tint", "wind"};
    constexpr double Neutral[ChCount] = {1.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0};

    struct Channel
    {
        double cur = 0, target = 0, rate = 0;
    };

    struct Sun
    {
        Ref c; float base = 0;
        // the game's own values the time of day (daynight.hpp) moves, recorded at the scan
        std::wstring level;        // its sky set's level ("0001-WORLD_GrassSky_Day_Low")
        float temp = 6500; bool use_temp = false, has_temp = false;
        float rot[3]{};            // pitch, yaw, roll
        bool has_rot = false;
        uint8_t mobility = 1;      // EComponentMobility (Stationary); a turned sun is made Movable (game test 2026-12-12)
        bool moved = false;        // made Movable by us
        uint8_t colour[4]{255, 255, 255, 255};   // LightColor (FColor: B, G, R, A)
        bool has_colour = false;
        double w_mul = 1, w_temp = -1, w_rot[2]{1e30, 1e30}, w_rgb[3]{1, 1, 1};   // what the time of day last wrote
    };
    struct Pp
    {
        Ref a;
        bool local = false;        // an area TimeSet box that overrides exposure only (villages, caves, under cliffs)
        float exposure = 0;
        bool o_wet = false, o_ripple = false, o_trickle = false;
        float wet = 0, ripple = 0, trickle = 0;
        bool o_tint = false, has_tint = false;
        float tint[4]{1, 1, 1, 1};  // Settings.SceneColorTint (FLinearColor)
        int off_exposure = -1, off_tint = -1;   // byte offsets of the fields written per frame (found at the scan)
        std::wstring level;        // the sky set's level (sky volume) or the area box's map
        double born = 0;           // when the scan found it
        float lo[3]{}, hi[3]{};    // an area box's bounds (BoxOverSky), read when first asked
        int8_t bounds = 0;         // 0 not read yet, 1 read, -1 no bounds
        float prio = 0;            // a sky volume's Priority and bUnbound (RulingSky), read with its bounds
        bool unbound = true;
    };
    struct Fog
    {
        Ref c;
        float density = 0;
        Ref texture;               // the level's own sky texture
        uint8_t albedo[4]{};       // the level's own fog colour (FColor: B, G, R, A)
        bool has_albedo = false;
        bool texture_rooted = false;
        float bias = 0;            // the level's own sky brightness (Environment.TextureExposureBias)
        bool has_bias = false;
        int off_density = -1, off_albedo = -1, off_bias = -1;   // byte offsets of the fields written per frame (found at the scan)
        std::wstring level;        // its "0001-WORLD_...Sky_..." outer (the loaded sky set), "" if none; for the director
        bool base_fog = false;     // the set's sky picture (not a cloud patch): the time of day reads its brightness
        float fall_h = 0;          // the level's own Distance.FallbackHeight (the black horizon band, Write)
        int off_fall_h = -1;
    };

    // A field's byte offset in an object, resolved once when the object is found. The per-frame writes (93 area boxes
    // and 106 fogs at Bill's Ranch, game test 2026-12-11) then skip the path look-up: a string built and a map searched
    // per object per frame while a value fades or a flash runs.
    int OffsetOf(UObject* o, const std::wstring& path)
    {
        const Field f = Resolve(o, path);
        return f.ok() ? f.container + f.prop->GetOffset_Internal() : -1;
    }
    template<class T> T* AtOff(UObject* o, int off) { return (o && off >= 0) ? reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(o) + off) : nullptr; }

    struct Owned                   // an effect or sound the core spawned
    {
        std::string key;
        bool sound = false;
        Ref comp;
        double stop_at = -1;       // when set: fading out, destroyed at this time
        double volume = -1;        // the last volume sent (sounds)
        double base = -1;          // the volume the weather asks for, before shelter muffles it
        bool held = false;         // an effect paused under shelter
        double tilt = -1;          // rain: the lean last set, degrees (-1: not leaning yet)
        std::string path;          // the asset it was started from (a rain is started afresh after shelter)
        // Sounds fade by our own steps of SetVolumeMultiplier: the sound engine's AdjustVolume does nothing on these
        // components, so a sound started silent to fade in stayed silent (game test 2026-12-12: the rain loop started
        // with a fade measured -49 dB, the quiet scene; started at full volume, -32 dB). That was the owner's "weather
        // sound effects ... quite subtle": only the thunder, started without a fade, was heard.
        double vol_now = 0, vol_to = 0, vol_rate = 0, vol_sent = -1;
    };

    struct Strike
    {
        Ref curve;
        double t0 = 0, length = 0, gain = 1;
        std::string thunder;       // sound asset path, played at t0 + delay
        double thunder_at = -1;
        double peak = 0;
    };

    struct Cmd
    {
        std::string op;
        std::vector<std::string> s;
        std::vector<double> d;
    };

    // ---- state (game thread only, except the command queue and the status line) ----
    std::mutex cmd_mutex;
    std::deque<Cmd> cmds;
    std::mutex status_mutex;
    std::string status_line = "idle";

    Channel ch[ChCount];
    bool initialised = false;
    bool clearing = false;         // restore exactly once everything is neutral
    bool active = false;           // anything changed from the game's own
    std::vector<Sun> suns;
    std::vector<Pp> pps;
    std::vector<Fog> fogs;
    bool scanned = false;
    std::string sky_texture;       // target sky texture path, "" = the level's own
    Ref sky_texture_applied;
    std::vector<Owned> owned;
    std::vector<Strike> strikes;
    std::map<std::string, std::string> wet_packs;   // class prefix (PC0000) -> material pack path
    std::vector<Ref> wet_actors;
    bool wet_party = false;
    uint8_t tint_rgb[3] = {255, 255, 255};   // the weather's fog colour (R, G, B), blended in by the Tint channel
    Ref world_context;             // the object of the safe point's ProcessEvent (camera manager)
    double last_frame = 0, last_fog_refresh = 0, last_status = 0, last_lost_check = 0;
    double written[ChCount + 2]{};
    double last_flash = 0;         // the flash Write had last frame
    bool force_write = false;
    bool fog_dirty = false;        // every fog must be rebuilt (sky texture swapped, a snap); see FogRefreshDue
    // The sky picture is one texture slot on the fogs, with nothing to blend two: swapped as it was, the sky jumped at
    // one moment while the light and fog faded around it (owner 2026-12-11: "gradually change for a few seconds ...
    // then suddenly change all at once ... as if at a tipping point"; the jump came when the new texture finished
    // loading). Now a change of weather dims the old sky (TextureExposureBias, in stops), swaps the picture while it is
    // dim and only once the new one has loaded, and brings the new sky up.
    double sky_dim = 0, sky_dim_target = 0, sky_dim_rate = 0, sky_rise = 4;
    bool sky_swap_pending = false;
    std::string sky_next;
    double sky_written = 1e30, sky_shown = 0;
    double tod_tint_written = 0;

    // ---- the time of day (daynight.hpp): the clock's look laid on the sky set on screen, under the weather ----
    // Every value is relative to that set's own (the set at its own hour is exactly the game's), and only that set's
    // objects take it: the next set swaps in at its own look, so a late scan of the new objects shows nothing wrong.
    struct TimeLook
    {
        bool on = false;
        std::wstring label;        // "WORLD_GrassSky_Day": the sky set's levels contain it
        double sun_mul = 1, temp = 0, pitch_add = 0, yaw_add = 0, ev_add = 0, bias_add = 0;   // temp 0 = the set's own
        double box_ev_add = 0;
        double night_lift = 0;
        double sun_rgb[3]{1, 1, 1};   // the sun's colour, x its own     // stops added for the moonlight the weather takes away (x the share of sun cut)     // the area's own exposure boxes: moved only toward a night set, which has none
        double tint[3]{1, 1, 1};   // the fog colour (R, G, B) of the time of day's own set, x
    };
    TimeLook tod, tod_target;
    double tod_since = -1;         // when tod's set last changed
    double tod_swap_at = -1;       // when day/night last asked for a set swap: area boxes found after it wait for the new set
    bool tod_left = false;         // the time of day's look has gone and the restore is still owed (SetTime)
    bool tod_in_play = false;      // anything the time of day changed is still written
    bool TodSky(const std::wstring& level) { return tod.on && !tod.label.empty() && level.find(tod.label) != std::wstring::npos; }
    // The incoming set's look, given at the swap while the set is preloaded and not yet shown (PreDress): its objects,
    // found by the paths learnt the first time it showed, are dressed before its first frame. A set showed undressed
    // for a few frames before (the video of 2026-12-13: a purple flash at nightfall, white frames at dawn).
    TimeLook pre;
    double pre_at = -100;
    bool PreSky(const std::wstring& level) { return pre.on && !pre.label.empty() && !TodSky(level) && level.find(pre.label) != std::wstring::npos; }
    // The outgoing set's last look, kept until its levels unload: the old set stayed loaded ~1.5 s after a swap, and its
    // area boxes, back on their own exposure, lit the ranch at 48 between the dressed sunset's 18 and the night's 26
    // (game test 2026-12-13, per-frame OBS samples).
    TimeLook old;
    double old_at = -100;
    double old_scale_written = 1.0;   // Write: the outgoing set's sun and fog colour, x
    // The gap after a swap to night in which the region's own night level (its area boxes, lights and light
    // environments) has not streamed in yet: the old one goes at once, the new one came ~2 s later, the ranch at 15
    // between 24 and 26 with no moonlight (game test 2026-12-13, OBS frames). The sky's exposure fills it, until anything
    // of the new level is found (4 s at most).
    double swap_gap_ev = 0;   // set by day/night at each swap
    double swap_watch_until = -1;   // day/night: area boxes looked for every frame until then (Frame)
    // Nightfall on a real night set, where areas with no night set stay on day lighting: their light environments
    // are hidden 2.5 s after the swap (day/night's ShadeEnvs: hidden at once, the land had no environment until the
    // night's streamed in). For that wait the night set's exposure, 15 stops over the dressed sunset's, burnt them
    // white: the Grasslands tour, pure white from the swap's frame to the frame they were hidden (#136, #141; 2.4 s).
    // Day/night holds the exposure on screen for the wait: every sky volume keeps the value the outgoing set showed,
    // the new set's area boxes come down by as much, and the outgoing set's sun and fog are left as they are.
    double night_hold_until = -1;
    double night_hold_ev = std::nan("");
    // Stops over the outgoing set's exposure the hold stands at: at the set's own the screen was near black for the
    // hold's 2.6 to 3 s at two of five Grasslands spots (tour 2026-12-16: lows of 5 and 7 against 12 to 14 at the
    // others, where the night after it shows at 13 to 37). dev: dn_hold_lift
    double night_hold_lift = 2.0;
    bool night_hold_take = false, night_hold_was = false;
    // Stops over the whole picture while the player walks through Kalm's gate at night (day/night's GateFade): the town's
    // own night is some four stops brighter on screen than the dark night outside, and the change was a cut.
    // Going out (gate_out) it is on the night set's own sky volume alone, which keeps its own exposure under it until it is
    // gone: brought to the dark set's, as an outgoing set's is, the town was black for a frame or two (game test 2026-12-23).
    double gate_ev = 0;
    bool gate_out = false;
    void SetGateEv(double ev, bool out)
    {
        if (std::abs(ev - gate_ev) > 1e-6 || out != gate_out) force_write = true;
        gate_ev = ev; gate_out = out;
    }
    void HoldExposure(double until) { if (!(night_hold_until > Now())) night_hold_take = true; night_hold_until = until; force_write = true; }
    // (let go two frames on: the environments' hiding shows a frame after it is asked)
    void ReleaseExposure() { if (night_hold_until >= 0) night_hold_until = std::min(night_hold_until, Now() + 0.07); }
    bool day_watch_tex = true;
    bool pre_hold = false;       // the pre look is the day watch's: its sky volume holds the shown set's exposure (Write)
    bool band_fix = true;        // dev: dn_band 0 (Write)
    bool floor_written = false;
    bool night_floor = false;    // the director: a dressed night is on (SetDressedNight)
    bool night_floor_real = false;   // day/night: a night set of its own is mostly night (dn_band_real)
    // Off since 2eda676a (game test 2026-12-19, #60): with the priorities alone (RaiseOutgoing) there is no white frame,
    // no block and no dark stretch (23-29 against 32-37 for 1.1-1.4 s, one odd sample at its end); with this cap as
    // well the Day boxes stayed held for the 2.0 s the outgoing objects outlive their light, 3-14 on screen, 7 of 7.
    bool dawn_box = false;       // dev: dn_dawn_box 1 (Write)
    bool dawn_cap_was = false;
    double dawn_split = 0, dawn_done_for = -1;
    std::wstring dawn_box_pkg;   // the package of the outgoing box that rules where the player stands
    bool dawn_sky_drawn = true, dawn_box_drawn = true;
    // Whether a streaming level (by the tail of its package name) is drawn now; true where it cannot be told.
    UObject* Pawn();
    bool LevelDrawn(const std::wstring& tail)
    {
        static std::map<std::wstring, Ref> cache;
        if (tail.empty()) return true;
        if (cache.size() > 8) cache.clear();
        const bool known = cache.count(tail) != 0;
        Ref& found = cache[tail];
        if (!known) {
            UObject* pawn = Pawn();
            UObject* level = pawn ? pawn->GetOuterPrivate() : nullptr;
            UObject* world = level ? level->GetOuterPrivate() : nullptr;
            struct Arr { UObject** data; int32_t num, max; };
            auto* arr = world ? At<Arr>(world, L"StreamingLevels") : nullptr;
            if (arr) for (int32_t i = 0; i < arr->num && arr->data && i < 2048; ++i) {
                UObject* st = arr->data[i];
                if (!st) continue;
                const R::Result r = Call(st, L"GetWorldAssetPackageFName", {});
                if (!r.called || !r.ret || r.ret->GetElementSize() != int(sizeof(FName))) continue;
                const std::wstring n = reinterpret_cast<const FName*>(r.params.data() + r.ret->GetOffset_Internal())->ToString();
                if (n.size() >= tail.size() && n.compare(n.size() - tail.size(), tail.size(), tail) == 0) { found.Set(st); break; }
            }
            Log(std::string("time of day: the outgoing level ") + Narrow(tail) + (found.Get() ? " found among the streaming levels" : " NOT found among the streaming levels"));
        }
        UObject* st = found.Get();
        return st ? Call(st, L"IsLevelVisible", {}).Bool() : true;
    }
    // The package an object's level belongs to ("/Game/.../2200-TimeSet_Sunset").
    std::wstring PackageOf(UObject* o)
    {
        UObject* top = o;
        for (int i = 0; top && i < 8; ++i) { UObject* up = top->GetOuterPrivate(); if (!up) break; top = up; }
        return top ? top->GetName() : std::wstring();
    }
    // At the request back to Day, before the Day set's levels arrive: the outgoing set's volumes are given a priority
    // above any the Day set's have. The engine places a new volume by the priorities it finds then, so the Day set's
    // come before them and the outgoing ones keep the screen's exposure for as long as they are drawn, from the Day
    // set's first frame (one white frame at 218-233, 30-60% white, before any scan of ours saw the Day boxes; game
    // test 2026-12-18, #60) to the frame their level goes (the block of 135 for 1.4 s after `no longer drawn`, the
    // same test on 6d2f6bf8: the sky level's flag ran 1.5 s ahead of the area level's light). They unload with their
    // set; nothing is put back. dev: dn_dawn_prio 0
    bool dawn_prio = true;
    // Off: no difference at Kalm (62-82 for 2.0-2.8 s, 4 of 4 with it, 2 of 2 without) or in the Grasslands (22-25
    // against 33-36 for 5-10 s either way); game test 2026-12-19 on ead4bdbe. That swap's fault is another one.
    bool morning_prio = false;   // dev: dn_morning_prio 1 (day/night's swap to Morning)
    double raised_at = -100;
    std::vector<std::pair<Ref, float>> raised;   // what was raised, and its own priority
    // Their own priorities back 8 s after the request: the outgoing set is gone by then (6.5 s at the latest), and a
    // level the game keeps loaded and shows again must not come back with the raised value. A number alone moves
    // nothing in the engine's order; it only counts when a volume is placed.
    void LowerRaised(bool now_)
    {
        if (raised.empty() || (!now_ && Now() - raised_at < 8.0)) return;
        int n = 0;
        for (auto& r : raised) if (UObject* a = r.first.Get()) { SetFloat(a, L"Priority", r.second); ++n; }
        if (n) Log("time of day: " + std::to_string(n) + " raised volumes still loaded: their own priority back");
        raised.clear();
    }
    void RaiseOutgoing()
    {
        const double now = Now();
        if (!dawn_prio || now - raised_at < 1.0 || !tod.on || tod.label.empty() || tod.label.find(L"Day") != std::wstring::npos) return;
        LowerRaised(true);
        raised_at = now;
        const std::wstring phase = tod.label.substr(tod.label.rfind(L'_') + 1);   // "Sunset"
        int n = 0, boxes = 0;
        std::string said;
        for (auto& p : pps) {
            UObject* a = p.a.Get();
            if (!a) continue;
            const std::wstring pkg = p.local ? PackageOf(a) : std::wstring();
            if (p.local ? pkg.find(phase) == std::wstring::npos : !TodSky(p.level)) continue;
            float pr = 0;
            if (!GetFloat(a, L"Priority", pr) || pr >= 1000) continue;
            SetFloat(a, L"Priority", pr + 1000);
            raised.emplace_back(Ref(a), pr);
            ++n; boxes += p.local;
            if (n <= 3) said += " " + Narrow(a->GetName()) + " of " + Narrow(pkg.empty() ? p.level : pkg.substr(pkg.rfind(L'/') + 1)) + " (" + std::to_string(pr).substr(0, 4) + ")";
        }
        Log("time of day: a swap asked: " + std::to_string(n) + " volumes of the " + Narrow(phase) + " set (" + std::to_string(boxes) + " boxes) given priority +1000:" + said);
    }
    double dawn_sky = 1.0;       // dev: dn_dawn_sky <share>
    double dawn_over_written = 0;
    double old_cut = 1.0;        // dev: dn_old_cut <share> (Write)
    double old_hold = 2.0;       // dev: dn_old_hold <seconds>: how long the outgoing set's look is held before it eases
    bool dawn_resend = true;     // dev: dn_dawn_resend 0 (Frame)
    bool day_watch_pre = true;   // dev: dn_dawn_pre 0 (the day watch)
    bool day_watch_fogs = true;  // dev: dn_dawn_fogs 0 (the day watch)
    bool pp_own_keep = true;       // dev: dn_pp_own 0 (AddPp)
    bool box_own_keep = true;      // dev: dn_box_own 0 (AddPp)
    bool dawn_trace = false;       // dev: dn_dawn_trace 1: what every sky volume and sun holds, 5 times a second while a set is on its way back to Day
    double day_watch_until = -1;    // day/night: a set on its way back to Day: its sun, boxes and fogs looked for every frame
    TimeLook day_next;              // day/night: the sky's Day look, taken the frame the day watch finds its sun
    double day_taken_at = -100;     // when it was taken (day/night then reads the sky as Day until it shows)
    bool gap_on = false;
    bool SwapGap(double now)
    {
        if (swap_gap_ev == 0 || !tod.on || now - tod_swap_at > 4 || now < tod_swap_at) return false;
        for (auto& p : pps) if (p.local && p.a.Get() && p.born > tod_swap_at + 0.5) return false;
        return true;
    }
    bool OldSky(const std::wstring& level) { return old.on && !old.label.empty() && !TodSky(level) && level.find(old.label) != std::wstring::npos; }
    // the look an object of this level takes: the time of day's, the incoming set's, the outgoing set's, or none
    const TimeLook* LookAt(const std::wstring& level) { return TodSky(level) ? &tod : PreSky(level) ? &pre : OldSky(level) ? &old : nullptr; }
    bool TodBox(const Pp& p) { return tod.on && (p.born < tod_swap_at || tod_since > tod_swap_at); }
    inline constexpr double SkyDip = 3.0;   // stops: the old sky at an eighth of its brightness when the picture changes
    double fog_shown = 1.0, tint_shown = 0.0;   // the fog scale and tint the last fog rebuild showed (the game's own: neutral)
    uint64_t frames = 0;

    void Push(Cmd c)
    {
        std::lock_guard g(cmd_mutex);
        cmds.push_back(std::move(c));
    }
    std::string Status()
    {
        std::lock_guard g(status_mutex);
        return status_line;
    }

    void Init()
    {
        if (initialised) return;
        for (int i = 0; i < ChCount; ++i) ch[i].cur = ch[i].target = Neutral[i];
        for (int i = 0; i < ChCount + 2; ++i) written[i] = 1e30;
        initialised = true;
    }

    bool AllNeutral()
    {
        for (int i = 0; i < ChCount; ++i)
            if (std::abs(ch[i].cur - Neutral[i]) > 1e-6 || std::abs(ch[i].target - Neutral[i]) > 1e-6) return false;
        return true;
    }

    // ---- sky objects: the loaded "...Sky_..." lighting sublevel ----
    template<class T> bool Tracked(const std::vector<T>& v, UObject* o, Ref T::* field)
    {
        for (auto& x : v) if ((x.*field).Same(o) && (x.*field).Get()) return true;
        return false;
    }

    // The world's actors of one class (GameplayStatics.GetAllActorsOfClass): a walk over the world's actors, far
    // cheaper than FindAllOf's walk over every object (core test 2026-12-11: 680-860 ms for three FindAllOf).
    std::vector<UObject*> ActorsOf(UObject* cls)
    {
        std::vector<UObject*> out;
        static Ref statics;
        if (!statics.Get()) statics.Set(Find(STR("/Script/Engine.Default__GameplayStatics")));
        UObject* ctx = world_context.Get();
        if (!statics.Get() || !cls || !ctx) return out;
        auto r = Call(statics.Get(), L"GetAllActorsOfClass", {O(L"WorldContextObject", ctx), O(L"ActorClass", cls)});
        if (const uint8_t* p = r.Param(L"OutActors", 16)) {
            struct Arr { UObject** data; int32_t num, max; };
            Arr a;
            std::memcpy(&a, p, sizeof(a));
            if (a.num > 0) out.reserve(size_t(a.num));
            for (int32_t i = 0; i < a.num && a.data; ++i) if (a.data[i]) out.push_back(a.data[i]);
            if (a.data) FMemory::Free(a.data);
        }
        return out;
    }

    // The classes the scan looks for: engine classes, found once and kept. Every scan used to find all three by path
    // again (StaticFindObject walks the object table), every 10 s: scans took 4-9 ms in one frame (game test
    // 2026-12-11, Kalm and the Grasslands). A class not found is looked for again a minute later, never every scan.
    struct ScanKind { const wchar_t* path; Ref cls; double looked = -100; };
    ScanKind scan_kinds[3] = {{STR("/Script/Engine.DirectionalLight")}, {STR("/Script/Engine.PostProcessVolume")},
                              {STR("/Script/Engine.ExponentialHeightFog")}};
    UObject* ScanClass(int k)
    {
        ScanKind& s = scan_kinds[k];
        if (UObject* c = s.cls.Get()) return c;
        const double t = Now();
        if (t - s.looked < 60) return nullptr;
        s.looked = t;
        s.cls.Set(Find(s.path));
        return s.cls.Get();
    }

    // Actors the scan turned down (not in a sky level; an area box that does not set exposure). The answer depends only
    // on the actor's name, class and outers, so it is kept while the object in that slot is the same one: the same
    // class, name and outer as when it was turned down. Every scan used to read their outers' names again (GetName
    // builds a string each time): at Bill's Ranch 92 of 93 post-process volumes are area boxes.
    std::unordered_map<UObject*, Ref> scan_skip;
    double scan_skip_reset = 0;
    bool Skipped(UObject* o)
    {
        auto it = scan_skip.find(o);
        if (it == scan_skip.end()) return false;
        // UObjectBase (UE 4.26): ClassPrivate +0x10, NamePrivate +0x18, OuterPrivate +0x20; the Ref keeps a copy
        if (it->second.Get() == o && std::memcmp(reinterpret_cast<const uint8_t*>(o) + 0x10, it->second.header + 0x10, 0x18) == 0) return true;
        scan_skip.erase(it);
        return false;
    }
    void Skip(UObject* o) { scan_skip[o] = Ref(o); }

    void ApplySkyTexture();
    double last_scan = -100, last_scan_line = -100, scan_wait = 2.0;
    // rescans asked for at set times, past the 2 s limit: day/night's set swap, whose new boxes waited up to 3 s for
    // the next scan and showed undressed meanwhile (game test 2026-12-13, Bill's Ranch: dawn 32 to 51 for 3 s, then 26)
    std::vector<double> scan_at;
    int scan_stage = -1;           // a staged rescan: the class it does next; -1 = none under way
    int scan_added = 0, scan_frames = 0;
    double scan_ms = 0, scan_worst_ms = 0;
    std::string scan_said;         // the counts the last scan line gave
    std::vector<Ref> fog_new;      // fogs found since the last rebuild: only they need one
    bool SkyName(UObject* o)
    {
        // the object or one of its outers lives in a "...Sky_..." lighting sublevel
        for (UObject* x = o; x; x = x->GetOuterPrivate())
            if (x->GetName().find(L"Sky_") != std::wstring::npos) return true;
        return false;
    }
    // the loaded sky set a fog belongs to: the first outer named "0001-WORLD_...Sky_..." (the director's ReadSky test)
    std::wstring SkyLevelOf(UObject* c)
    {
        for (UObject* x = c; x; x = x->GetOuterPrivate()) {
            std::wstring n = x->GetName();
            if (n.find(L"Sky_") != std::wstring::npos && n.find(L"0001-WORLD_") == 0) return n;
        }
        return {};
    }

    // Sky objects by their sets: each sky set's sun, volume and fogs, by path, learnt when the set shows and kept in
    // SetObjects.txt beside the mod, so the next swap to that set finds them while it is only preloaded (PreDress).
    std::map<std::wstring, std::set<std::wstring>> set_paths;   // sky level ("0001-WORLD_GrassSky_Night") -> object paths
    bool set_paths_read = false, set_paths_dirty = false;
    std::filesystem::path SetPathsFile() { return mod_dir / "SetObjects.txt"; }
    void ReadSetPaths()
    {
        set_paths_read = true;
        std::wifstream f(SetPathsFile());
        std::wstring line;
        while (std::getline(f, line)) {
            const size_t tab = line.find(L'\t');
            if (tab != std::wstring::npos && tab > 0 && tab + 1 < line.size()) set_paths[line.substr(0, tab)].insert(line.substr(tab + 1));
        }
    }
    void Learn(UObject* o, const std::wstring& level)
    {
        if (level.empty() || mod_dir.empty()) return;
        if (!set_paths_read) ReadSetPaths();
        std::wstring full = o->GetFullName();
        const size_t sp = full.find(L' ');
        if (sp == std::wstring::npos) return;
        if (set_paths[level].insert(full.substr(sp + 1)).second) set_paths_dirty = true;
    }
    void SaveSetPaths()
    {
        if (!set_paths_dirty) return;
        set_paths_dirty = false;
        std::wofstream f(SetPathsFile(), std::ios::trunc);
        for (auto& [level, paths] : set_paths) for (auto& path : paths) f << level << L'\t' << path << L'\n';
    }

    bool AddSun(UObject* actor)
    {
        if (Skipped(actor)) return false;
        UObject** comp = ObjectField(actor, L"LightComponent");
        UObject* o = comp ? *comp : nullptr;
        if (!o || Tracked(suns, o, &Sun::c)) return false;
        if (!SkyName(actor)) { Skip(actor); return false; }
        Sun s; s.c.Set(o);
        if (!GetFloat(o, L"Intensity", s.base)) return false;
        s.level = SkyLevelOf(o);
        s.has_temp = GetFloat(o, L"Temperature", s.temp);
        GetBool(o, L"bUseTemperature", s.use_temp);
        if (auto* lc = At<uint8_t>(o, L"LightColor")) { std::memcpy(s.colour, lc, 4); s.has_colour = true; }
        if (auto* m = At<uint8_t>(o, L"Mobility")) s.mobility = *m;
        {
            const Result r = Call(o, L"K2_GetComponentRotation", {});
            if (r.called && r.ret && r.ret->GetElementSize() == 12) { std::memcpy(s.rot, r.params.data() + r.ret->GetOffset_Internal(), 12); s.has_rot = true; }
        }
        Learn(actor, s.level);
        suns.push_back(s); ++scan_added;
        return true;
    }
    bool AddPp(UObject* o)
    {
        if (Tracked(pps, o, &Pp::a) || Skipped(o)) return false;
        bool local = false;
        if (!SkyName(o)) {
            // the area's own exposure boxes win over the sky's volume inside them (region-skies.md section 1):
            // offset them by the same amount, or the weather's exposure and the lightning stop at their edge
            bool timeset = false, overrides = false;
            // (and a lighting level's: Gongaga's village stands in 80 boxes of 2400-GONGA_01SeaSide_Light, and no
            // exposure reached it, so its night was brighter than its dusk; game test 2026-12-13)
            for (UObject* x = o; x; x = x->GetOuterPrivate()) {
                const std::wstring n = x->GetName();
                if (n.find(L"_TimeSet") != std::wstring::npos || (n.size() > 6 && n.compare(n.size() - 6, 6, L"_Light") == 0)) { timeset = true; break; }
            }
            const bool got = GetBool(o, L"Settings.bOverride_ExposureBias", overrides);
            // A box that holds the exposure where it stands but is no area set's: the day/night dressing does not reach
            // the screen inside it (tour 2026-12-14: daylight at 23:00 at Gongaga's Training Facility and Junon's Wrack
            // and Ruin, both Phenomenon Intel sites, with every area set swapped). Named once per level, to find them.
            if (!timeset && got && overrides) {
                static std::set<std::wstring> said;
                UObject* top = o; while (UObject* up = top->GetOuterPrivate()) top = up;
                float bias = 0; GetFloat(o, L"Settings.ExposureBias", bias);
                if (said.size() < 200 && said.insert(top->GetName()).second)
                    Log("lights: an exposure box outside the area sets, not dressed: " + Narrow(top->GetName()) + " (" + Narrow(o->GetName()) + ", bias " + std::to_string(bias).substr(0, 6) + ")");
            }
            if (!timeset || !got || !overrides) { Skip(o); return false; }
            local = true;
        }
        Pp p; p.a.Set(o); p.local = local;
        if (!GetFloat(o, L"Settings.ExposureBias", p.exposure)) return false;
        GetBool(o, L"Settings.bOverride_WetnessIntensity", p.o_wet);
        GetBool(o, L"Settings.bOverride_WetnessRippleIntensity", p.o_ripple);
        GetBool(o, L"Settings.bOverride_WetnessTrickleIntensity", p.o_trickle);
        GetFloat(o, L"Settings.WetnessIntensity", p.wet);
        GetFloat(o, L"Settings.WetnessRippleIntensity", p.ripple);
        GetFloat(o, L"Settings.WetnessTrickleIntensity", p.trickle);
        GetBool(o, L"Settings.bOverride_SceneColorTint", p.o_tint);
        if (auto* c = At<float>(o, L"Settings.SceneColorTint")) { std::memcpy(p.tint, c, 16); p.has_tint = true; }
        p.off_exposure = OffsetOf(o, L"Settings.ExposureBias");
        p.off_tint = p.has_tint ? OffsetOf(o, L"Settings.SceneColorTint") : -1;
        p.born = Now();
        if (!local) { p.level = SkyLevelOf(o); Learn(o, p.level); }
        // A sky volume seen again holding another value than at its first sight in this game: the value is ours (the
        // set's level went out of the world and came back with the same object, still dressed), and read as the
        // game's own it stood 8 stops off for the whole day (game test 2026-12-18, #60's dawn: the Day volume found
        // at -13.5 against -6.0, the outgoing set down 0.42 stops for 7.9, 60% of the screen white, the day at 144
        // against 107). The first value seen is kept. dev: dn_pp_own 0
        if (!local && pp_own_keep) {
            static std::map<std::wstring, float> first;
            auto [it, fresh] = first.emplace(o->GetFullName(), p.exposure);
            if (!fresh && std::abs(it->second - p.exposure) > 0.05f) {
                Log("scan: a sky volume came back holding " + std::to_string(p.exposure).substr(0, 6) + ", first seen at " + std::to_string(it->second).substr(0, 6) + ": the first value kept (" + Narrow(p.level) + ")");
                p.exposure = it->second;
            }
        }
        // The same for an area box (a guess at the lasting overexposure at #60, 175-200 from a dusk on through the next
        // dawn and dusk, begun between the Sunset set's preload and its swap 30 s after that set had left at a dawn;
        // game test 2026-12-19 on 8eda02ad, and the white day of 2026-12-18 on f32b2dfc: a box that left dressed and
        // came back would be read 2-3 stops off and stay so, with the mod off too). Said each time. dev: dn_box_own 0
        if (local && box_own_keep) {
            static std::map<std::wstring, float> first;
            static int said = 0;
            auto [it, fresh] = first.emplace(o->GetFullName(), p.exposure);
            if (!fresh && std::abs(it->second - p.exposure) > 0.05f) {
                if (said++ < 60) Log("scan: an area box came back holding " + std::to_string(p.exposure).substr(0, 6) + ", first seen at " + std::to_string(it->second).substr(0, 6) + ": the first value kept (" + Narrow(o->GetName()) + " of " + Narrow(PackageOf(o)) + ")");
                p.exposure = it->second;
            }
        }
        pps.push_back(p); ++scan_added;
        return true;
    }
    bool AddFog(UObject* actor, bool rebuild)
    {
        if (Skipped(actor)) return false;
        UObject** comp = ObjectField(actor, L"Component");
        UObject* o = comp ? *comp : nullptr;
        if (!o || Tracked(fogs, o, &Fog::c)) return false;
        if (!SkyName(actor)) { Skip(actor); return false; }
        Fog f; f.c.Set(o);
        if (!GetFloat(o, L"ContextA.DensityBasis", f.density)) return false;
        if (auto** tex = ObjectField(o, L"Environment.Texture")) f.texture.Set(*tex);
        f.has_bias = GetFloat(o, L"Environment.TextureExposureBias", f.bias);
        f.off_bias = f.has_bias ? OffsetOf(o, L"Environment.TextureExposureBias") : -1;
        if (auto* a = At<uint8_t>(o, L"ContextA.Albedo")) { std::memcpy(f.albedo, a, 4); f.has_albedo = true; }
        f.off_density = OffsetOf(o, L"ContextA.DensityBasis");
        if (GetFloat(o, L"Distance.FallbackHeight", f.fall_h)) f.off_fall_h = OffsetOf(o, L"Distance.FallbackHeight");
        f.off_albedo = f.has_albedo ? OffsetOf(o, L"ContextA.Albedo") : -1;
        f.level = SkyLevelOf(o);
        if (auto* t = f.texture.Get()) { const std::wstring tn = t->GetName(); f.base_fog = tn.find(L"Sky_") != std::wstring::npos && tn.find(L"Cloud") == std::wstring::npos; }
        Learn(actor, f.level);
        if (rebuild) fog_new.push_back(f.c);   // (a preloaded set's fog takes its values when it registers)
        fogs.push_back(std::move(f)); ++scan_added;
        return true;
    }

    // one class of the scan
    void ScanKindStep(int k)
    {
        UObject* cls = ScanClass(k);
        if (!cls) return;
        const std::vector<UObject*> found = ActorsOf(cls);
        for (UObject* o : found) {
            if (k == 0) AddSun(o);
            else if (k == 1) AddPp(o);
            else AddFog(o, true);
        }
    }

    // The swap's incoming set, preloaded: its objects found by their learnt paths and given its look before it shows.
    // (StaticFindObject per path: a hash look-up; the objects of a preloaded level exist, its actors are not yet in
    // the world, so the scan's actor walk cannot see them.)
    // The same look-up without the look or a log line, for the day watch: how many objects were new.
    int PreFind(const TimeLook& look)
    {
        if (!look.on || look.label.empty() || mod_dir.empty()) return 0;
        if (!set_paths_read) ReadSetPaths();
        int added = 0;
        const int scan_added_was = scan_added;
        UObject* c0 = ScanClass(0); UObject* c1 = ScanClass(1); UObject* c2 = ScanClass(2);
        for (auto& [level, list] : set_paths) {
            if (level.find(look.label) == std::wstring::npos) continue;
            for (auto& path : list) {
                UObject* o = Find(path.c_str());
                if (!o) continue;
                if (c0 && o->IsA(static_cast<UClass*>(c0))) added += AddSun(o);
                else if (c1 && o->IsA(static_cast<UClass*>(c1))) added += AddPp(o);
                else if (c2 && o->IsA(static_cast<UClass*>(c2))) added += AddFog(o, false);
            }
        }
        scan_added = scan_added_was;
        return added;
    }
    void PreDress(const TimeLook& look)
    {
        if (!look.on || look.label.empty() || mod_dir.empty()) return;
        if (!set_paths_read) ReadSetPaths();
        const double t0 = Now();
        int found = 0, added = 0, paths = 0;
        const int scan_added_was = scan_added;
        for (auto& [level, list] : set_paths) {
            if (level.find(look.label) == std::wstring::npos) continue;
            for (auto& path : list) {
                ++paths;
                UObject* o = Find(path.c_str());
                if (!o) continue;
                ++found;
                UObject* c0 = ScanClass(0); UObject* c1 = ScanClass(1); UObject* c2 = ScanClass(2);
                if (c0 && o->IsA(static_cast<UClass*>(c0))) added += AddSun(o);
                else if (c1 && o->IsA(static_cast<UClass*>(c1))) added += AddPp(o);
                else if (c2 && o->IsA(static_cast<UClass*>(c2))) added += AddFog(o, false);
            }
        }
        scan_added = scan_added_was;
        pre = look; pre_at = Now(); force_write = true; pre_hold = false;
        char b[200];
        std::snprintf(b, sizeof(b), "pre-dress %s: %d of %d objects found, %d new, %.1f ms", Narrow(look.label).c_str(), found, paths, added, (Now() - t0) * 1000);
        Log(b);
    }

    // The incoming set's look alone, at the swap: its objects take it the frame the scan finds them. The look followed
    // the set the sky reads as shown, a frame or more after the new set's first one, and for those frames its volume
    // showed its own exposure and the outgoing set's volume held its own over the new light (tour 2026-12-14: one white
    // frame at a dawn swap, Mako Pipe Junction 90 to 156 to 73; Junon's sunset in at 106 against 81 settled).
    void PreLook(const TimeLook& look)
    {
        if (!look.on || look.label.empty()) return;
        pre = look; pre_at = Now(); force_write = true; pre_hold = false;
    }

    void ScanEnd()
    {
        scanned = true;
        SaveSetPaths();
        // new objects get the weather's values (Write with force_write); only new fogs are rebuilt (fog_new). Before,
        // anything found rebuilt every fog of the area.
        if (scan_added) { force_write = true; if (!sky_texture.empty()) ApplySkyTexture(); }
        const double t = Now();
        // an area with no sky fogs: look less often while nothing turns up
        scan_wait = (scan_added == 0 && fogs.empty()) ? 4.0 : 2.0;
        const auto local = std::count_if(pps.begin(), pps.end(), [](const Pp& p) { return p.local; });
        char counts[160];
        std::snprintf(counts, sizeof(counts), "%zu suns, %zu post-process (%zu area boxes), %zu fogs", suns.size(), pps.size(), size_t(local), fogs.size());
        // a line when something changed, else once a minute (it was every 10 s; each line is a file write)
        if (scan_added || scan_said != counts || t - last_scan_line >= 60) {
            char buf[288];
            std::snprintf(buf, sizeof(buf), "scan: +%d; %s; %.1f ms over %d frame%s (worst %.1f ms)", scan_added, counts, scan_ms, scan_frames,
                          scan_frames == 1 ? "" : "s", scan_worst_ms);
            Log(buf);
            scan_said = counts;
            last_scan_line = t;
        }
        if (scan_skip.size() > 4096 || t - scan_skip_reset > 300) { scan_skip.clear(); scan_skip_reset = t; }
    }

    void WorkScan();
    void Scan()
    {
        if (scan_stage >= 0) return;   // a rescan is under way
        if (scanned && Now() < day_watch_until) return;   // the day watch looks every frame (Frame)
        const double t = Now();
        if (t - last_scan < scan_wait) return;   // never more than once every 2 s, whatever asks
        last_scan = t;
        Slow s_("scan");
        // forget objects that are gone (sublevel unloaded); their values went with them
        std::erase_if(suns, [](Sun& s) { return !s.c.Get(); });
        std::erase_if(pps, [](Pp& p) { return !p.a.Get(); });
        std::erase_if(fogs, [](Fog& f) { if (!f.c.Get()) { if (f.texture_rooted) if (auto* x = f.texture.Get()) x->ClearRootSet(); return true; } return false; });

        if (!world_context.Get()) { Log("scan: no world yet"); last_scan = -100; return; }
        scan_added = 0; scan_frames = 0; scan_ms = 0; scan_worst_ms = 0;
        if (!scanned) {
            // the first look in an area (a load, an arrival, after a restore): all three at once, as before
            for (int k = 0; k < 3; ++k) ScanKindStep(k);
            scan_ms = scan_worst_ms = (Now() - t) * 1000.0;
            scan_frames = 1;
            ScanEnd();
            return;
        }
        // a rescan (the director's every 10 s, or a sky object lost): one class a frame (Core::Frame's WorkScan)
        scan_stage = 0;
        WorkScan();
    }
    void WorkScan()
    {
        if (scan_stage < 0) return;
        Slow s_("scan");
        if (!world_context.Get()) { scan_stage = -1; return; }
        const double t = Now();
        ScanKindStep(scan_stage);
        const double ms = (Now() - t) * 1000.0;
        scan_ms += ms;
        scan_worst_ms = std::max(scan_worst_ms, ms);
        ++scan_frames;
        if (++scan_stage >= 3) { scan_stage = -1; ScanEnd(); }
    }

    // A fog only takes new values when its render state is rebuilt (hidden and shown again): there is no setter.
    // Rebuilding all of an area's fogs at once cost 150-250 ms (106 fogs at Bill's Ranch, game test 2026-12-11), and
    // during a fade that happened every quarter second: the owner's "hitch about every second when it rains". So a
    // refresh is a queue worked through a little each frame, within a small time budget.
    std::vector<Ref> fog_queue;
    size_t fog_next = 0;
    double fog_pass_ms = 0, fog_pass_worst = 0;
    int fog_passes = 0;

    void RefreshFogs()   // queue a pass over every fog (a pass already under way restarts once it ends)
    {
        if (fog_next < fog_queue.size()) return;   // keep fog_dirty: the next pass starts when this one ends
        fog_queue.clear();
        for (auto& f : fogs) fog_queue.push_back(f.c);
        fog_new.clear();   // this pass covers them
        fog_next = 0;
        fog_pass_ms = 0;
        last_fog_refresh = Now();
        fog_dirty = false;
        fog_shown = written[2];
        tint_shown = written[4];
        sky_shown = sky_written;
    }

    // Fogs a scan found: only they are rebuilt (with the values Write gave them), not the whole area.
    void QueueNewFogs()
    {
        if (fog_new.empty()) return;
        if (fog_next >= fog_queue.size()) { fog_queue.clear(); fog_next = 0; fog_pass_ms = 0; last_fog_refresh = Now(); }
        for (auto& r : fog_new) fog_queue.push_back(r);
        fog_new.clear();
    }

    // Whether the fogs need a rebuild pass now. During a fade every fog was rebuilt four times a second (a pass of
    // 106 fogs, 1.2-1.7 ms, every 0.25 s: about 6 ms a second for the whole fade, game test 2026-12-11). Now a pass
    // starts when the fog scale moved 1.5% (relative) or the tint 0.01 since the last one, and once more when both
    // channels have settled, so the end value is exact. A 1.5% density step or a colour step of at most 3/255 is not
    // visible; a quick fade (20 s) still rebuilds four times a second, a slow front (1-3 minutes) about once a second.
    bool FogRefreshDue()
    {
        if (fog_dirty) return true;
        const double df = std::abs(written[2] - fog_shown), dt = std::abs(written[4] - tint_shown);
        const double ds = sky_written < 1e29 ? std::abs(sky_written - sky_shown) : 0.0;
        const bool tod_settled = std::abs(tod.bias_add - tod_target.bias_add) < 1e-3;
        if (ds >= 0.12 || (ds > 1e-6 && sky_dim == sky_dim_target && tod_settled)) return true;   // the sky's brightness fading
        if (df <= 1e-6 && dt <= 1e-6) return false;   // the fogs show what was written
        const bool settled = ch[FogScale].cur == ch[FogScale].target && ch[Tint].cur == ch[Tint].target;
        return settled || df >= 0.015 * std::max(std::abs(fog_shown), 0.05) || dt >= 0.01;
    }

    void WorkFogQueue()
    {
        if (fog_next >= fog_queue.size()) return;
        const double t0 = Now(), budget = 0.002;   // 2 ms a frame
        int done = 0;
        while (fog_next < fog_queue.size()) {
            if (UObject* c = fog_queue[fog_next].Get()) {
                Call(c, L"SetVisibility", {B(L"bNewVisibility", false), B(L"bPropagateToChildren", false)});
                Call(c, L"SetVisibility", {B(L"bNewVisibility", true), B(L"bPropagateToChildren", false)});
            }
            ++fog_next; ++done;
            if (Now() - t0 >= budget) break;
        }
        const double ms = (Now() - t0) * 1000;
        fog_pass_ms += ms;
        fog_pass_worst = std::max(fog_pass_worst, ms);
        if (fog_next >= fog_queue.size()) {
            ++fog_passes;
            if (fog_passes <= 3 || fog_passes % 25 == 0) {
                char b[160];
                std::snprintf(b, sizeof(b), "fogs refreshed: %zu in %.1f ms over %.1f s (worst frame %.2f ms; pass %d)",
                              fog_queue.size(), fog_pass_ms, Now() - last_fog_refresh, fog_pass_worst, fog_passes);
                Log(b);
            }
            fog_pass_worst = 0;
            fog_queue.clear(); fog_next = 0;
        }
    }

    // A new sky over `seconds`: dimmed out, swapped, brought up (see sky_dim). Short changes swap at once.
    void SkyTo(const std::string& path, double seconds)
    {
        const bool same = sky_swap_pending ? path == sky_next : path == sky_texture;
        if (same) return;
        if (seconds < 2.0 || fogs.empty()) {
            sky_swap_pending = false;
            sky_texture = path;
            ApplySkyTexture();
            sky_dim_target = 0;
            sky_dim_rate = SkyDip;
            return;
        }
        const double d = std::clamp(seconds * 0.3, 1.5, 8.0);
        sky_next = path;
        sky_swap_pending = true;
        sky_dim_target = -SkyDip;
        sky_dim_rate = SkyDip / d;
        sky_rise = d;
    }

    // ---- the sky texture: swap on every sky fog, keep the level's own alive until it is back ----
    void ApplySkyTexture()
    {
        UObject* want = sky_texture.empty() ? nullptr : AssetReady(sky_texture);
        if (!sky_texture.empty() && !want) return;   // not loaded yet
        int n = 0;
        for (auto& f : fogs) {
            UObject* c = f.c.Get();
            UObject** slot = c ? ObjectField(c, L"Environment.Texture") : nullptr;
            if (!slot) continue;
            UObject* own = f.texture.Get();
            if (want) {
                if (own && !f.texture_rooted && !own->HasAnyInternalFlags(EInternalObjectFlags::RootSet)) {
                    own->SetRootSet();
                    f.texture_rooted = true;
                }
                if (*slot != want) { *slot = want; ++n; }
            } else if (own && *slot != own) {
                *slot = own; ++n;
            }
        }
        if (!want)
            for (auto& f : fogs)
                if (f.texture_rooted) { if (auto* x = f.texture.Get()) x->ClearRootSet(); f.texture_rooted = false; }
        sky_texture_applied.Set(want);
        if (n) { fog_dirty = true; Log("sky texture " + (want ? NameOf(want) : std::string("level's own")) + " on " + std::to_string(n) + " fogs"); }
    }

    // ---- effects and sounds, attached to the player so the player's actor keeps them alive ----
    UObject* Pawn()
    {
        UObject* ctx = world_context.Get();
        static Ref statics;
        if (!statics.Get()) statics.Set(Find(STR("/Script/Engine.Default__GameplayStatics")));
        if (!ctx || !statics.Get()) return nullptr;
        return Call(statics.Get(), L"GetPlayerPawn", {O(L"WorldContextObject", ctx), I(L"PlayerIndex", 0)}).Object();
    }
    // Player 0's camera manager. The safe point's object is a world context but not always the camera manager
    // (game test 2026-12-11: view reads failed in sky extras and townsfolk), so ask GameplayStatics and keep it.
    UObject* CameraManager()
    {
        static Ref pcm;
        if (UObject* c = pcm.Get()) return c;
        UObject* ctx = world_context.Get();
        static Ref statics;
        if (!statics.Get()) statics.Set(Find(STR("/Script/Engine.Default__GameplayStatics")));
        if (!ctx || !statics.Get()) return nullptr;
        UObject* c = Call(statics.Get(), L"GetPlayerCameraManager", {O(L"WorldContextObject", ctx), I(L"PlayerIndex", 0)}).Object();
        if (c) pcm.Set(c);
        return c;
    }
    UObject* PawnRoot()
    {
        UObject* p = Pawn();
        UObject** root = p ? ObjectField(p, L"RootComponent") : nullptr;
        return root ? *root : nullptr;
    }
    Owned* FindOwned(const std::string& key)
    {
        for (auto& o : owned) if (o.key == key && o.stop_at < 0) return &o;
        return nullptr;
    }

    void StartOwned(const std::string& key, const std::string& path, bool sound, double volume, double fade)
    {
        if (auto* o = FindOwned(key); o && o->comp.Get()) return;   // already running
        UObject* asset = AssetReady(path);
        UObject* root = PawnRoot();
        if (!asset || !root) { Log("start " + key + ": " + (asset ? "no player" : "asset not loaded")); return; }
        UObject* comp = nullptr;
        if (sound) {
            static Ref lib;
            if (!lib.Get()) lib.Set(Find(STR("/Script/SQEXSEAD.Default__SQEXSEADStatics")));
            if (lib.Get())
                comp = Call(lib.Get(), L"SpawnSoundAttached", {O(L"Sound", asset), O(L"AttachToComponent", root),
                    N(L"AttachPointName", STR("None")), F(L"VolumeMultiplier", fade > 0 ? 0.02 : volume), F(L"PitchMultiplier", 1.0),
                    B(L"bStopWhenAttachedToDestroyed", true), F(L"VibrationVolumeMultiplier", 1.0)}).Object();
        } else {
            static Ref lib;
            if (!lib.Get()) lib.Set(Find(STR("/Script/Niagara.Default__NiagaraFunctionLibrary")));
            if (lib.Get())
                comp = Call(lib.Get(), L"SpawnSystemAttached", {O(L"SystemTemplate", asset), O(L"AttachToComponent", root),
                    N(L"AttachPointName", STR("None")), B(L"bAutoActivate", true)}).Object();
        }
        Owned o;
        o.key = key;
        o.path = path;
        o.sound = sound;
        o.comp.Set(comp);
        o.volume = volume;
        o.base = volume;
        if (sound) {
            o.vol_now = o.vol_sent = fade > 0 ? 0.02 : volume;
            o.vol_to = volume;
            o.vol_rate = fade > 0 ? std::abs(volume - o.vol_now) / fade : 0;
        }
        owned.push_back(o);
        Log("start " + key + " " + NameOf(comp));
    }

    void FadeOwned(Owned& o, double to, double seconds)
    {
        o.vol_to = to;
        o.vol_rate = seconds > 0.05 ? std::abs(to - o.vol_now) / seconds : 0.0;
    }

    void StopOwned(const std::string& key, double fade)
    {
        Owned* o = FindOwned(key);
        if (!o) return;
        UObject* c = o->comp.Get();
        if (c) {
            if (o->sound) FadeOwned(*o, 0.0, std::max(fade, 0.05));
            else Call(c, L"Deactivate", {});   // spawning stops; the drops already falling finish
        }
        o->stop_at = Now() + std::max(fade, 0.05) + (o->sound ? 0.2 : 6.0);
        Log("stop " + key + (c ? "" : " (already gone)"));
    }

    // The first rain of a session hitched about ten times (200-420 ms frames in 10 s; the weather's own cost under
    // 5 ms) while a second rain in the same session started smoothly (game test 2026-12-11): the game prepares an
    // effect the first time it draws it. So once per session each effect is drawn for a moment at 1% of its size at
    // the player's feet, far too small to see, and removed 1.5 s later by ReapOwned.
    void WarmEffects(const std::vector<std::string>& paths)
    {
        static Ref lib;
        if (!lib.Get()) lib.Set(Find(STR("/Script/Niagara.Default__NiagaraFunctionLibrary")));
        UObject* root = PawnRoot();
        if (!lib.Get() || !root) return;
        int n = 0;
        for (const auto& path : paths) {
            UObject* asset = AssetReady(path);
            if (!asset) continue;
            UObject* comp = Call(lib.Get(), L"SpawnSystemAttached", {O(L"SystemTemplate", asset), O(L"AttachToComponent", root),
                N(L"AttachPointName", STR("None")), B(L"bAutoActivate", false)}).Object();
            if (!comp) continue;
            Call(comp, L"SetWorldScale3D", {V(L"NewScale", 0.01f, 0.01f, 0.01f)});
            Call(comp, L"Activate", {B(L"bReset", true)});
            Owned o;
            o.key = "warm:" + path;
            o.comp.Set(comp);
            o.stop_at = Now() + 1.5;
            owned.push_back(o);
            ++n;
        }
        Log("effects warmed: " + std::to_string(n) + " of " + std::to_string(paths.size()));
    }

    // ---- puddles: the game's own wet puddle meshes on flat open ground near the player, in rain ----
    // They grow while it rains hard (about 40 s) and shrink away after it stops (about 2 minutes), then go.
    // Placement: a trace down at a random point 4-22 m away; flat (normal z > 0.97), near the player's height, and
    // open to the sky. Far ones (over 45 m) are reused. Spawned as movable StaticMeshActors without collision.
    struct Puddle { Ref actor; double grow = 0; double size = 1; double shown = -1; };
    std::vector<Puddle> puddles;
    double last_puddle = 0, last_puddle_log = 0;
    double puddle_sink = 2.0, puddle_min = 0.5, puddle_span = 0.6;   // cm below the ground; size range (tunable)
    int puddle_mesh = -1;                                             // -1 any of the four, else that one
    int pt_tries = 0, pt_nohit = 0, pt_steep = 0, pt_height = 0, pt_covered = 0, pt_nopawn = 0;
    uint32_t puddle_seed = 0x9E3779B9u;
    // The wet decal mesh (Decal_N_WaterPuddle_01A_Wet) drew as dark opaque slabs with hard edges (game test
    // 2026-12-11): the pooled-water meshes the game places in its towns instead.
    const wchar_t* const PuddleMeshes[] = {
        L"/Game/Environment/Nature/Model/Water_Puddle_01A.Water_Puddle_01A",
        L"/Game/Environment/Nature/Model/Water_Puddle_01B.Water_Puddle_01B",
        L"/Game/Environment/Nature/Model/Water_Puddle_01C.Water_Puddle_01C",
        L"/Game/Environment/Nature/Model/Water_Puddle_01D.Water_Puddle_01D",
    };
    constexpr int PuddleMeshCount = 4;
    double PuddleRand() { puddle_seed = puddle_seed * 1664525u + 1013904223u; return (puddle_seed >> 8) / double(1u << 24); }

    void ClearPuddles() { for (auto& p : puddles) if (UObject* a = p.actor.Get()) Call(a, L"K2_DestroyActor", {}); puddles.clear(); }

    bool TraceDown(float x, float y, float z_from, float z_to, float out_point[3], float out_normal[3])
    {
        static Ref kis;
        if (!kis.Get()) kis.Set(Find(STR("/Script/Engine.Default__KismetSystemLibrary")));
        UObject* p = Pawn();
        if (!p || !kis.Get()) return false;
        const R::Result r = Call(kis.Get(), L"LineTraceSingle", {O(L"WorldContextObject", p), V(L"Start", x, y, z_from),
            V(L"End", x, y, z_to), B(L"bTraceComplex", false), B(L"bIgnoreSelf", true)});
        const uint8_t* h = r.Param(L"OutHit", 0x90);
        if (!r.Bool() || !h) return false;
        std::memcpy(out_point, h + 0x1C, 12);
        std::memcpy(out_normal, h + 0x34, 12);
        return true;
    }

    bool OpenSky(const float at[3])
    {
        static Ref kis;
        if (!kis.Get()) kis.Set(Find(STR("/Script/Engine.Default__KismetSystemLibrary")));
        UObject* p = Pawn();
        if (!p || !kis.Get()) return false;
        return !Call(kis.Get(), L"LineTraceSingle", {O(L"WorldContextObject", p), V(L"Start", at[0], at[1], at[2] + 60),
            V(L"End", at[0], at[1], at[2] + 3000), B(L"bTraceComplex", false), B(L"bIgnoreSelf", true)}).Bool();
    }

    UObject* SpawnPuddle(const float at[3])
    {
        static Ref statics, cls;
        if (!statics.Get()) statics.Set(Find(STR("/Script/Engine.Default__GameplayStatics")));
        if (!cls.Get()) cls.Set(Find(STR("/Script/Engine.StaticMeshActor")));
        const int m = puddle_mesh >= 0 ? puddle_mesh % PuddleMeshCount : int(PuddleRand() * PuddleMeshCount) % PuddleMeshCount;
        UObject* mesh = AssetReady(Narrow(PuddleMeshes[m]));
        UObject* ctx = Pawn();
        if (!statics.Get() || !cls.Get() || !mesh || !ctx) return nullptr;
        alignas(16) float xf[12] = {0, 0, 0, 1, at[0], at[1], at[2], 0, 1, 1, 1, 0};   // FTransform: quat, location, scale
        UObject* a = Call(statics.Get(), L"BeginDeferredActorSpawnFromClass", {O(L"WorldContextObject", ctx),
            O(L"ActorClass", cls.Get()), R::Struct(L"SpawnTransform", xf, 48), Byte(L"CollisionHandlingOverride", 1)}).Object();
        if (!a) return nullptr;
        Call(a, L"SetMobility", {Byte(L"InMobility", 2)});   // movable: a runtime mesh can be set and scaled
        a = Call(statics.Get(), L"FinishSpawningActor", {O(L"Actor", a), R::Struct(L"SpawnTransform", xf, 48)}).Object();
        UObject** comp = a ? ObjectField(a, L"StaticMeshComponent") : nullptr;
        if (!comp || !*comp) return a;
        Call(*comp, L"SetCollisionEnabled", {Byte(L"NewType", 0)});
        Call(*comp, L"SetCastShadow", {B(L"NewCastShadow", false)});
        Call(*comp, L"SetStaticMesh", {O(L"NewMesh", mesh)});
        return a;
    }

    // Mesh puddles drew as dark slabs with hard edges at any depth (game test 2026-12-11); puddles move into the
    // ground shader. Kept for tests only: setting puddle_meshes 1.
    bool puddle_meshes = false;

    void Puddles(double now, double dt)
    {
        if (!puddle_meshes) { if (!puddles.empty()) ClearPuddles(); return; }
        const double wet = active ? std::clamp(ch[Wetness].cur, 0.0, 1.0) : 0.0;
        const double amount = std::clamp((wet - 0.8) / 0.2, 0.0, 1.0);   // rain about a quarter, heavy rain all
        const size_t want = size_t(std::lround(20 * amount));
        // grow or dry, and drop the ones gone
        for (auto& p : puddles) {
            const double target = amount > 0 ? 1.0 : 0.0;
            p.grow = target > p.grow ? std::min(1.0, p.grow + dt / 40.0) : std::max(0.0, p.grow - dt / 120.0);
            UObject* a = p.actor.Get();
            if (!a) { p.grow = 0; continue; }
            const double s = p.size * (0.25 + 0.75 * p.grow);
            if (p.grow <= 0) { Call(a, L"K2_DestroyActor", {}); p.actor.Set(nullptr); continue; }
            if (std::abs(s - p.shown) > 0.02) { Call(a, L"SetActorScale3D", {V(L"NewScale3D", float(s), float(s), 1.0f)}); p.shown = s; }
        }
        std::erase_if(puddles, [](Puddle& p) { return !p.actor.Get(); });
        if (amount <= 0 || now - last_puddle < 1.0) return;
        last_puddle = now;
        UObject* pawn = Pawn();
        const R::Result at = pawn ? Call(pawn, L"K2_GetActorLocation", {}) : R::Result{};
        const uint8_t* v = at.Param(L"ReturnValue", 12);
        if (!v) { ++pt_nopawn; return; }
        float me[3];
        std::memcpy(me, v, 12);
        if (now - last_puddle_log > 15) {
            last_puddle_log = now;
            char b[200];
            std::snprintf(b, sizeof(b), "puddles: %zu placed; tries %d: no ground %d, steep %d, height %d, covered %d; no player %d",
                          puddles.size(), pt_tries, pt_nohit, pt_steep, pt_height, pt_covered, pt_nopawn);
            Log(b);
        }
        // reuse one that is far behind
        Puddle* reuse = nullptr;
        size_t close_by = 0;
        for (auto& p : puddles) {
            UObject* a = p.actor.Get();
            const R::Result l = a ? Call(a, L"K2_GetActorLocation", {}) : R::Result{};
            const uint8_t* q = l.Param(L"ReturnValue", 12);
            if (!q) continue;
            float pl[3];
            std::memcpy(pl, q, 12);
            const double d = std::hypot(pl[0] - me[0], pl[1] - me[1]);
            if (d > 4500) reuse = &p; else ++close_by;
        }
        if (close_by >= want) return;
        for (int tries = 0; tries < 3; ++tries) {
            const double ang = PuddleRand() * 6.2831853, dist = 400 + PuddleRand() * 1800;
            const float x = float(me[0] + std::cos(ang) * dist), y = float(me[1] + std::sin(ang) * dist);
            float hit[3], n[3];
            ++pt_tries;
            if (!TraceDown(x, y, me[2] + 400, me[2] - 600, hit, n)) { ++pt_nohit; continue; }
            if (n[2] < 0.97f) { ++pt_steep; continue; }
            if (std::abs(hit[2] - me[2]) > 300) { ++pt_height; continue; }
            if (!OpenSky(hit)) { ++pt_covered; continue; }
            hit[2] -= float(puddle_sink);   // sunk a little: the ground's own bumps break the edge, as the game's do
            const float yaw = float(PuddleRand() * 360);
            if (reuse) {
                UObject* a = reuse->actor.Get();
                Call(a, L"K2_SetActorLocation", {V(L"NewLocation", hit[0], hit[1], hit[2])});
                Call(a, L"K2_SetActorRotation", {Rot(L"NewRotation", 0, yaw, 0)});
                reuse->grow = 0; reuse->shown = -1; reuse->size = puddle_min + PuddleRand() * puddle_span;
            } else {
                UObject* a = SpawnPuddle(hit);
                if (!a) { static int said = 0; if (said++ < 3) Log("puddles: spawn failed (mesh not loaded yet?)"); return; }
                Call(a, L"K2_SetActorRotation", {Rot(L"NewRotation", 0, yaw, 0)});
                Puddle p;
                p.actor.Set(a);
                p.size = puddle_min + PuddleRand() * puddle_span;
                puddles.push_back(p);
                if (puddles.size() == 1 || puddles.size() % 10 == 0) Log("puddles: " + std::to_string(puddles.size()));
            }
            return;
        }
    }

    // ---- shelter: under a roof the rain around the player stops and its sound is muffled ----
    // A trace straight up from the player every 0.4 s (1 ms in probe 2); two answers in a row change the state, so a
    // beam or a gap in a roof doesn't flicker it. The drops already falling finish; stepping out starts them again.
    void SetOwnedVolume(const std::string& key, double volume, double seconds);
    bool sheltered = false;
    int shelter_streak = 0;
    double last_shelter = 0;
    bool IsRainKey(const std::string& k) { return k == "fx:rain1" || k == "fx:rain2" || k == "fx:splash"; }
    double ShelterGain(const std::string& key) { return sheltered && key == "snd:rain" ? 0.45 : 1.0; }

    // Under cover: five rays straight up, 12 m long, from the head and from 1.2 m out to each side; at least four must
    // hit. One ray, 25 m, took a palm tree's crown or a branch for a roof (owner 2026-12-11: "just walking under a palm
    // tree out in the open was enough to turn the rain off"). What the centre ray hit is kept for the log.
    std::string cover_what, cover_logged;
    int cover_hits = 0;
    std::string HitWhat(const R::Result& trace)
    {
        static Ref statics;
        if (!statics.Get()) statics.Set(Find(STR("/Script/Engine.Default__GameplayStatics")));
        const R::ParamInfo* hp = trace.fn ? InfoOf(trace.fn).Of(L"OutHit") : nullptr;
        const uint8_t* hit = hp ? trace.Param(L"OutHit", hp->size) : nullptr;
        if (!hit || !statics.Get()) return "?";
        const R::Result b = Call(statics.Get(), L"BreakHitResult", {Struct(L"Hit", hit, hp->size)});
        auto obj = [&](const wchar_t* n) -> UObject* { const uint8_t* q = b.Param(n, 8); return q ? *reinterpret_cast<UObject* const*>(q) : nullptr; };
        auto shortname = [](UObject* o) { if (!o) return std::string("-"); const std::string f = NameOf(o); const size_t sp = f.find(' '); const size_t dot = f.rfind('.'); return f.substr(0, sp) + " " + (dot == std::string::npos ? f : f.substr(dot + 1)); };
        return "actor " + shortname(obj(L"HitActor")) + ", component " + shortname(obj(L"HitComponent")) + ", surface " + shortname(obj(L"PhysMat"));
    }
    // Rain leans with the wind (owner 2026-12-11: "the rain always falls straight down no matter how much wind is
    // blowing"): the two rain effects get a world rotation that tips their up axis away from the wind, rain_tilt degrees
    // at full wind (setting rain_tilt; 0 = upright). The splashes stay upright.
    double rain_tilt = 30.0;   // game test 2026-12-11: 40 clearly slanted, 0 straight down
    void RainTilt(double wind, float wx, float wy)
    {
        const double deg = std::clamp(rain_tilt * wind, 0.0, 45.0);
        const double yaw = std::atan2(double(wy), double(wx)) * 57.29577951308232;
        for (auto& o : owned) {
            if ((o.key != "fx:rain1" && o.key != "fx:rain2") || o.stop_at >= 0) continue;
            UObject* c = o.comp.Get();
            if (!c || std::abs(o.tilt - deg) < 0.25) continue;
            if (o.tilt < 0) Call(c, L"SetUsingAbsoluteRotation", {B(L"bInAbsoluteRotation", true)});
            Call(c, L"K2_SetWorldRotation", {Rot(L"NewRotation", float(deg), float(yaw), 0.f), B(L"bSweep", false), B(L"bTeleport", true)});
            if (o.tilt < 0) Log("rain: leaning " + std::to_string(int(deg + 0.5)) + " degrees with the wind");
            o.tilt = deg;
        }
    }

    // test: what an object-type trace (types 6 and 15 hit over open ground too, 2026-12-12) meets straight up
    void ObjectRayLog(UObject* p, const float l[3])
    {
        static Ref kis;
        if (!kis.Get()) kis.Set(Find(STR("/Script/Engine.Default__KismetSystemLibrary")));
        if (!kis.Get()) return;
        std::string out;
        for (int ot : {0, 1, 6, 15}) {
            static uint8_t type[1];
            type[0] = uint8_t(ot);
            struct { void* data; int32_t num, max; } arr{type, 1, 1};
            R::Result r = Call(kis.Get(), L"LineTraceSingleForObjects", {O(L"WorldContextObject", p), V(L"Start", l[0], l[1], l[2] + 120),
                V(L"End", l[0], l[1], l[2] + 1320), Struct(L"ObjectTypes", &arr, 16), B(L"bTraceComplex", true), B(L"bIgnoreSelf", true)});
            const bool h = r.called && r.Bool();
            out += " type" + std::to_string(ot) + "=" + (r.called ? (h ? "hit" : "-") : "call failed:" + r.why);
            if (h) {
                const R::ParamInfo* hp = InfoOf(r.fn).Of(L"OutHit");
                const uint8_t* hit = hp ? r.Param(L"OutHit", hp->size) : nullptr;
                float dist = -1;
                static Ref statics;
                if (!statics.Get()) statics.Set(Find(STR("/Script/Engine.Default__GameplayStatics")));
                if (hit && statics.Get()) {
                    const R::Result b = Call(statics.Get(), L"BreakHitResult", {Struct(L"Hit", hit, hp->size)});
                    if (const uint8_t* q = b.Param(L"Distance", 4)) std::memcpy(&dist, q, 4);
                }
                out += " (" + std::to_string(int(dist)) + " cm, " + HitWhat(r) + ")";
            }
        }
        // multi traces: overlaps as well as the blocking hit
        static Ref statics;
        if (!statics.Get()) statics.Set(Find(STR("/Script/Engine.Default__GameplayStatics")));
        UFunction* bhr = statics.Get() ? R::FindFunction(statics.Get(), L"BreakHitResult") : nullptr;
        const R::ParamInfo* hitp = bhr ? InfoOf(bhr).Of(L"Hit") : nullptr;
        auto list = [&](const R::Result& r, const char* what) {
            const uint8_t* q = r.Param(L"OutHits", 16);
            if (!r.called || !q || !hitp) { out += std::string(" ") + what + ": call failed " + r.why; return; }
            struct { uint8_t* data; int32_t num, max; } a{};
            std::memcpy(&a, q, 16);
            out += std::string(" ") + what + ": " + std::to_string(a.num) + " hits";
            for (int32_t i = 0; i < a.num && a.data && i < 12; ++i) {
                const uint8_t* h = a.data + size_t(i) * size_t(hitp->size);
                const R::Result b = Call(statics.Get(), L"BreakHitResult", {Struct(L"Hit", h, hitp->size)});
                float dist = -1;
                if (const uint8_t* d = b.Param(L"Distance", 4)) std::memcpy(&dist, d, 4);
                bool blocking = false;
                if (const uint8_t* bh = b.Param(L"bBlockingHit", 1)) blocking = *bh != 0;
                UObject* act = nullptr;
                if (const uint8_t* ao = b.Param(L"HitActor", 8)) act = *reinterpret_cast<UObject* const*>(ao);
                out += " [" + std::to_string(int(dist)) + " cm " + (blocking ? "block " : "overlap ") + (act ? NameOf(act) : std::string("-")) + "]";
            }
            if (a.data) FMemory::Free(a.data);
        };
        {
            static uint8_t types[6] = {0, 1, 2, 3, 4, 5};
            struct { void* data; int32_t num, max; } arr{types, 6, 6};
            list(Call(kis.Get(), L"LineTraceMultiForObjects", {O(L"WorldContextObject", p), V(L"Start", l[0], l[1], l[2] + 120),
                V(L"End", l[0], l[1], l[2] + 1320), Struct(L"ObjectTypes", &arr, 16), B(L"bTraceComplex", true), B(L"bIgnoreSelf", true)}), "multi objects 0-5");
        }
        for (int ch : {0, 1}) list(Call(kis.Get(), L"LineTraceMulti", {O(L"WorldContextObject", p), V(L"Start", l[0], l[1], l[2] + 120),
                V(L"End", l[0], l[1], l[2] + 1320), Byte(L"TraceChannel", ch), B(L"bTraceComplex", true), B(L"bIgnoreSelf", true)}), ch ? "multi camera" : "multi visibility");
        Log("shelter object rays at " + std::to_string(int(l[0])) + "," + std::to_string(int(l[1])) + ":" + out);
    }
    int shelter_rays = 4;          // rays of five that must hit for "under cover"
    int shelter_complex = 0;       // 1: trace the drawn geometry, not only the collision (test knob)
    int shelter_debug = 0;         // 1: log each ray's answer when it changes (test knob)
    std::string ray_pattern;
    bool TraceUp()
    {
        UObject* p = Pawn();
        static Ref kis;
        if (!kis.Get()) kis.Set(Find(STR("/Script/Engine.Default__KismetSystemLibrary")));
        if (!p || !kis.Get()) return false;
        const R::Result at = Call(p, L"K2_GetActorLocation", {});
        const uint8_t* v = at.Param(L"ReturnValue", 12);
        if (!v) return false;
        float l[3];
        std::memcpy(l, v, 12);
        static const float off[5][2] = {{0, 0}, {120, 0}, {-120, 0}, {0, 120}, {0, -120}};
        int hits = 0;
        std::string pattern;
        bool centre = false;
        R::Result centre_trace;
        for (int i = 0; i < 5; ++i) {
            const float x = l[0] + off[i][0], y = l[1] + off[i][1];
            R::Result r = Call(kis.Get(), L"LineTraceSingle", {O(L"WorldContextObject", p),
                V(L"Start", x, y, l[2] + 120), V(L"End", x, y, l[2] + 1320), B(L"bTraceComplex", shelter_complex != 0),
                B(L"bIgnoreSelf", true)});
            const bool h = r.called && r.Bool();
            hits += h ? 1 : 0;
            if (i == 0) { centre = h; if (h) centre_trace = std::move(r); }
            if (i == 1 && !centre && hits == 0 && !shelter_debug) break;   // nothing over the head nor the first side: in the open
            if (shelter_debug) pattern += h ? (i == 0 ? "C" : "x") : ".";
        }
        static double last_obj_log = 0;
        if (shelter_debug && (pattern != ray_pattern || Now() - last_obj_log > 2.0)) {
            last_obj_log = Now();
            ray_pattern = pattern;
            ObjectRayLog(p, l);
            Log("shelter rays: " + pattern + " at " + std::to_string(int(l[0])) + "," + std::to_string(int(l[1])) + "," + std::to_string(int(l[2]))
                + (shelter_complex ? " (complex)" : " (simple)") + (centre ? " over the head: " + HitWhat(centre_trace) : ""));
        }
        cover_hits = hits;
        if (centre && cover_logged.empty()) cover_what = HitWhat(centre_trace);
        if (!centre) { cover_logged.clear(); cover_what = "open sky"; }
        return hits >= shelter_rays;
    }

    // ---- parked rain: under cover the rain keeps falling outside it ----
    // The rain is one small local-space effect that follows the player, so stopping it under a roof stopped the rain
    // everywhere in view (owner 2026-12-12: "does the rain continue outside while we're under the shelter?"). Under
    // cover, copies of the rain effects stand at up to park_count open-sky points round the cover, each with
    // park_clear_m of open sky on four sides so its drops don't fall through the roof. A parked rain stays put while
    // it is near; when it isn't, or the player steps out, it stops and the drops already falling finish.
    int shelter_rain = 1;           // 0: under cover the rain stops everywhere (1.0.1)
    double park_clear_m = 4.0;      // half-width of the rain's column, kept open round each point
    int park_count = 3;
    double park_far_m = 16.0;       // a parked rain further than this from the player is moved
    int rain_detach_test = 0;       // test knob: 1 leaves the rain where it is now (to see its column), 0 brings it back
    int rain_detached = 0;
    struct Park { float at[3]; std::vector<std::string> keys; };
    std::vector<Park> parks;
    int park_serial = 0;
    double last_park = 0;
    std::unordered_map<int64_t, bool> open_cache;   // 1 m cells at the player's height band: open sky above?
    int trace_budget = 0;

    static bool ReadV(const R::Result& r, float out[3]) { const uint8_t* v = r.Param(L"ReturnValue", 12); if (!v) return false; std::memcpy(out, v, 12); return true; }

    // 1: open sky over (x, y) from z + 1.2 m to z + 13 m; 0: covered; -1: not traced yet (out of this tick's budget)
    int OpenAt(float x, float y, float z)
    {
        const int64_t cx = int64_t(std::floor(x / 100.0)), cy = int64_t(std::floor(y / 100.0)), cz = int64_t(std::floor(z / 300.0));
        const int64_t key = (cx & 0x1FFFFF) | ((cy & 0x1FFFFF) << 21) | ((cz & 0x1FFFFF) << 42);
        if (auto it = open_cache.find(key); it != open_cache.end()) return it->second ? 1 : 0;
        if (trace_budget <= 0) return -1;
        --trace_budget;
        static Ref kis;
        if (!kis.Get()) kis.Set(Find(STR("/Script/Engine.Default__KismetSystemLibrary")));
        UObject* p = Pawn();
        if (!p || !kis.Get()) return -1;
        const float px = float(cx) * 100 + 50, py = float(cy) * 100 + 50;
        R::Result r = Call(kis.Get(), L"LineTraceSingle", {O(L"WorldContextObject", p), V(L"Start", px, py, z + 120),
            V(L"End", px, py, z + 1320), B(L"bTraceComplex", false), B(L"bIgnoreSelf", true)});
        const bool open = !(r.called && r.Bool());
        if (open_cache.size() > 20000) open_cache.clear();
        open_cache[key] = open;
        return open ? 1 : 0;
    }
    // A rain column at (x, y): open over its centre and park_clear_m out on four sides.
    int ColumnOpen(float x, float y, float z)
    {
        const float w = float(park_clear_m * 100);
        const float pts[5][2] = {{0, 0}, {w, 0}, {-w, 0}, {0, w}, {0, -w}};
        int res = 1;
        for (auto& d : pts) {
            const int o = OpenAt(x + d[0], y + d[1], z);
            if (o == 0) return 0;
            if (o < 0) res = -1;
        }
        return res;
    }
    void RetirePark(Park& pk, const char* why)
    {
        for (auto& k : pk.keys) StopOwned(k, 0.0);
        Log(std::string("shelter: parked rain at ") + std::to_string(int(pk.at[0])) + "," + std::to_string(int(pk.at[1])) + " stopped (" + why + ")");
        pk.keys.clear();
    }
    bool SpawnPark(const float at[3])
    {
        static Ref lib;
        if (!lib.Get()) lib.Set(Find(STR("/Script/Niagara.Default__NiagaraFunctionLibrary")));
        UObject* root = PawnRoot();
        if (!lib.Get() || !root) return false;
        Park pk;
        std::memcpy(pk.at, at, 12);
        std::vector<Owned> made;
        for (auto& o : owned) {
            if (!IsRainKey(o.key) || o.stop_at >= 0 || o.path.empty()) continue;
            UObject* asset = AssetReady(o.path);
            if (!asset) continue;
            float rot[3] = {0, 0, 0};
            if (UObject* src = o.comp.Get()) ReadV(Call(src, L"K2_GetComponentRotation", {}), rot);
            UObject* comp = Call(lib.Get(), L"SpawnSystemAttached", {O(L"SystemTemplate", asset), O(L"AttachToComponent", root),
                N(L"AttachPointName", STR("None")), B(L"bAutoActivate", true)}).Object();
            if (!comp) continue;
            Call(comp, L"K2_DetachFromComponent", {Byte(L"LocationRule", 1), Byte(L"RotationRule", 1), Byte(L"ScaleRule", 1), B(L"bCallModify", false)});
            Call(comp, L"K2_SetWorldLocationAndRotation", {V(L"NewLocation", at[0], at[1], at[2]), Rot(L"NewRotation", rot[0], rot[1], rot[2]),
                B(L"bSweep", false), B(L"bTeleport", true)});
            Owned n;
            n.key = "park" + std::to_string(++park_serial) + ":" + o.key;
            n.path = o.path;
            n.comp.Set(comp);
            made.push_back(n);
            pk.keys.push_back(n.key);
        }
        for (auto& n : made) owned.push_back(n);
        if (pk.keys.empty()) return false;
        parks.push_back(pk);
        Log("shelter: rain parked at " + std::to_string(int(at[0])) + "," + std::to_string(int(at[1])) + " (" + std::to_string(pk.keys.size()) + " effects)");
        return true;
    }
    void ParkRain(double now, bool want)
    {
        if (!want) {
            for (auto& pk : parks) RetirePark(pk, sheltered ? "rain over" : "player out in the rain");
            parks.clear();
            return;
        }
        const bool full = int(parks.size()) >= park_count;
        if (now - last_park < (full ? 1.0 : 0.25)) return;
        last_park = now;
        UObject* root = PawnRoot();
        float me[3];
        if (!root || !ReadV(Call(root, L"K2_GetComponentLocation", {}), me)) return;
        trace_budget = 40;
        for (auto& pk : parks) {
            const float dx = pk.at[0] - me[0], dy = pk.at[1] - me[1];
            if (std::sqrt(dx * dx + dy * dy) > park_far_m * 100) RetirePark(pk, "far behind");
            else if (std::abs(pk.at[2] - me[2]) > 300) RetirePark(pk, "another floor");
        }
        std::erase_if(parks, [](const Park& pk) { return pk.keys.empty(); });
        if (int(parks.size()) >= park_count) return;
        // where the camera looks, flat: parked rain in view is what shows
        float cf[2] = {0, 0}, cam[3] = {me[0], me[1], me[2]};
        if (UObject* cm = CameraManager()) {
            float rot[3];
            if (ReadV(Call(cm, L"GetCameraRotation", {}), rot)) { cf[0] = float(std::cos(rot[1] / 57.2957795)); cf[1] = float(std::sin(rot[1] / 57.2957795)); }
            ReadV(Call(cm, L"GetCameraLocation", {}), cam);
        }
        struct Cand { float at[3]; double score; };
        std::vector<Cand> cands;
        const double w = park_clear_m * 100;
        for (double r = w + 100; r <= park_far_m * 100 - 200; r += 200)
            for (int i = 0; i < 16; ++i) {
                const double a = i * 3.14159265358979 / 8;
                Cand c{{float(me[0] + r * std::cos(a)), float(me[1] + r * std::sin(a)), me[2]}, 0};
                const double vx = c.at[0] - cam[0], vy = c.at[1] - cam[1];
                const double vl = std::sqrt(vx * vx + vy * vy) + 1;
                c.score = r / 100 - 4 * ((vx * cf[0] + vy * cf[1]) / vl);
                cands.push_back(c);
            }
        std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.score < b.score; });
        for (auto& c : cands) {
            if (int(parks.size()) >= park_count) break;
            bool spaced = true;
            for (auto& pk : parks) {
                const double dx = pk.at[0] - c.at[0], dy = pk.at[1] - c.at[1];
                if (std::sqrt(dx * dx + dy * dy) < 1.8 * w) { spaced = false; break; }
            }
            if (!spaced) continue;
            if (ColumnOpen(c.at[0], c.at[1], c.at[2]) == 1) SpawnPark(c.at);
            if (trace_budget <= 0) break;
        }
    }
    void DetachTest()
    {
        if (rain_detach_test == rain_detached) return;
        rain_detached = rain_detach_test;
        std::vector<std::pair<std::string, std::string>> fresh;
        for (auto& o : owned) {
            if (!IsRainKey(o.key) || o.stop_at >= 0) continue;
            UObject* c = o.comp.Get();
            if (!c) continue;
            if (rain_detached) {
                Call(c, L"K2_DetachFromComponent", {Byte(L"LocationRule", 1), Byte(L"RotationRule", 1), Byte(L"ScaleRule", 1), B(L"bCallModify", false)});
                float at[3] = {0, 0, 0};
                ReadV(Call(c, L"K2_GetComponentLocation", {}), at);
                Log("rain test: " + o.key + " left at " + std::to_string(int(at[0])) + "," + std::to_string(int(at[1])) + "," + std::to_string(int(at[2])));
            } else {
                fresh.emplace_back(o.key, o.path);
                o.key += " (test)";
                o.stop_at = Now();
            }
        }
        for (const auto& [key, path] : fresh) if (!path.empty()) StartOwned(key, path, false, 1.0, 0.0);
    }

    void Shelter(double now)
    {
        DetachTest();
        bool rain = false;
        for (auto& o : owned) if (IsRainKey(o.key) && o.stop_at < 0) rain = true;
        if (!rain) { sheltered = false; shelter_streak = 0; ParkRain(now, false); }
        else if (now - last_shelter >= 0.4) {
            last_shelter = now;
            const bool covered = TraceUp();
            if (covered != sheltered) {
                if (++shelter_streak >= 2) {
                    sheltered = covered;
                    shelter_streak = 0;
                    Log(std::string("shelter: ") + (sheltered ? "under cover, rain held (" + std::to_string(cover_hits)
                        + " of 5 rays; over the head: " + cover_what + ")" : "in the open, rain again"));
                    if (sheltered) cover_logged = cover_what;
                    for (auto& o : owned) if (o.sound && o.base >= 0 && o.stop_at < 0) SetOwnedVolume(o.key, o.base, 0.6);
                }
            } else shelter_streak = 0;
            if (!sheltered && cover_hits > 0 && cover_hits < 4 && cover_what != "open sky" && !cover_what.empty() && cover_logged != cover_what) {
                cover_logged = cover_what;   // once per thing, for tuning: partial cover the rain falls through
                Log("shelter: open sky through partial cover (" + std::to_string(cover_hits) + " of 5 rays; over the head: " + cover_what + ")");
            }
        }
        // Under cover the rain stops spawning (Deactivate: the drops already falling finish). Out again, the rain is
        // started afresh: a deactivated rain whose emitters have completed stays off through Activate, with or without
        // a reset (owner 2026-12-11: "when I come back out its still stopped"; game test 2026-12-11: Activate(bReset)
        // left it off too). The old one goes to the reaper under another key.
        std::vector<std::pair<std::string, std::string>> fresh;
        for (auto& o : owned) {
            if (!IsRainKey(o.key) || o.stop_at >= 0) continue;
            const bool hold = sheltered;
            if (hold == o.held) continue;
            if (hold) {
                if (UObject* c = o.comp.Get()) Call(c, L"Deactivate", {});
                o.held = true;
            } else {
                fresh.emplace_back(o.key, o.path);
                o.key += " (sheltered)";
                o.stop_at = Now();
            }
        }
        for (const auto& [key, path] : fresh) if (!path.empty()) StartOwned(key, path, false, 1.0, 0.0);
        if (!fresh.empty()) Log("shelter: rain started afresh (" + std::to_string(fresh.size()) + " effects)");
        ParkRain(now, rain && sheltered && shelter_rain != 0);
    }

    // The exposure box the player stands in, in stops over the sky's own exposure (0 outside every box). Inside a box
    // that holds the exposure far over the sky's (the Grasslands Port's cove: a dark place exposed for its shade), the
    // wet look's gloss mirrors the sky and reads pure white on every character (tour 2026-12-15, P45; game probe the
    // same day: white in rain at noon, right with the wet look off, white still with day and night off). Asked once a
    // second; the boxes' bounds are read a few at a time.
    // A sky set can carry several exposure volumes: the South Sea's Day set has three, at -6.0, -5.5 and -13.5, and the
    // one that holds the screen depends on where the player stands (-13.5 at Cactuar Rock, #60). The first one found
    // was taken for the set's: at #60 the outgoing night set was given the wrong one's exposure, 7.5 stops over, and
    // the whole screen stood in day lighting for the 1.2-2 s until it unloaded, at every dawn (game test 2026-12-18,
    // 14 of 14 with a fast sampler; tour\frames\base_blocks_sheet.jpg; the published 1.1.1 too). The one that rules:
    // among those the player is in (unbound, or inside its bounds), the highest Priority, then the smallest.
    // which: 0 the look shown, 1 the outgoing one, 2 the one pre-dressed. dev: dn_sky_rule 0 (the first found)
    bool sky_rule = true;
    float rule_me[3]{};
    double rule_me_at = -100;
    bool rule_me_ok = false;
    Pp* RulingSky(int which)
    {
        auto of = [&](const Pp& p) { return !p.local && p.a.Get() && (which == 0 ? TodSky(p.level) : which == 1 ? OldSky(p.level) : PreSky(p.level)); };
        Pp* first = nullptr;
        int count = 0;
        for (auto& p : pps) if (of(p)) { if (!first) first = &p; ++count; }
        if (count < 2 || !sky_rule) return first;
        const double now = Now();
        if (now - rule_me_at > 0.5) {
            rule_me_at = now;
            UObject* pawn = Pawn();
            const R::Result at = pawn ? Call(pawn, L"K2_GetActorLocation", {}) : R::Result{};
            const uint8_t* v = at.Param(L"ReturnValue", 12);
            rule_me_ok = v != nullptr;
            if (v) std::memcpy(rule_me, v, 12);
        }
        if (!rule_me_ok) return first;
        Pp* best = nullptr;
        double best_size = 0;
        for (auto& p : pps) {
            if (!of(p)) continue;
            UObject* a = p.a.Get();
            if (p.bounds == 0) {
                GetFloat(a, L"Priority", p.prio);
                GetBool(a, L"bUnbound", p.unbound);
                const R::Result b = Call(a, L"GetActorBounds", {B(L"bOnlyCollidingComponents", false)});
                const uint8_t* o = b.called ? b.Param(L"Origin", 12) : nullptr;
                const uint8_t* e = b.called ? b.Param(L"BoxExtent", 12) : nullptr;
                if (!o || !e) p.bounds = -1;
                else {
                    float of3[3], ef[3];
                    std::memcpy(of3, o, 12); std::memcpy(ef, e, 12);
                    for (int k = 0; k < 3; ++k) { p.lo[k] = of3[k] - ef[k]; p.hi[k] = of3[k] + ef[k]; }
                    p.bounds = 1;
                }
                char b2[260];
                std::snprintf(b2, sizeof(b2), "lights: sky volume %s of %s: own %.2f, priority %.1f, %s, bounds %.0f..%.0f / %.0f..%.0f / %.0f..%.0f", Narrow(a->GetName()).c_str(),
                    Narrow(p.level).c_str(), p.exposure, p.prio, p.unbound ? "unbound" : "bounded", p.lo[0], p.hi[0], p.lo[1], p.hi[1], p.lo[2], p.hi[2]);
                Log(b2);
            }
            bool inside = p.unbound;
            if (!inside && p.bounds == 1) { inside = true; for (int k = 0; k < 3; ++k) if (rule_me[k] < p.lo[k] || rule_me[k] > p.hi[k]) inside = false; }
            if (!inside) continue;
            const double size = p.unbound || p.bounds != 1 ? 1e30 : double(p.hi[0] - p.lo[0]) * double(p.hi[1] - p.lo[1]);
            if (!best || p.prio > best->prio || (p.prio == best->prio && size < best_size)) { best = &p; best_size = size; }
        }
        return best ? best : first;
    }
    double box_over_sky = 0, box_over_at = -100;
    double box_over_own = 0, box_over_now = 0;   // the dawn trace: the box the player is in, its own value and what it holds
    bool box_over_new = false;
    std::wstring box_over_level;
    double BoxOverSky()
    {
        const double now = Now();
        if (now - box_over_at < 1.0) return box_over_sky;
        box_over_at = now;
        UObject* pawn = Pawn();
        const R::Result at = pawn ? Call(pawn, L"K2_GetActorLocation", {}) : R::Result{};
        const uint8_t* v = at.Param(L"ReturnValue", 12);
        if (!v) return box_over_sky;
        float me[3];
        std::memcpy(me, v, 12);
        double sky = std::nan("");
        if (Pp* r = RulingSky(0)) sky = r->exposure;
        if (std::isnan(sky)) for (auto& p : pps) if (!p.local && p.a.Get()) { sky = p.exposure; break; }
        int budget = 24;
        double best = 0, best_size = -1;
        const Pp* in = nullptr;
        for (auto& p : pps) {
            if (!p.local) continue;
            UObject* a = p.a.Get();
            if (!a) continue;
            if (p.bounds == 0) {
                if (budget-- <= 0) continue;
                const R::Result b = Call(a, L"GetActorBounds", {B(L"bOnlyCollidingComponents", false)});
                const uint8_t* o = b.called ? b.Param(L"Origin", 12) : nullptr;
                const uint8_t* e = b.called ? b.Param(L"BoxExtent", 12) : nullptr;
                if (!o || !e) { p.bounds = -1; continue; }
                float of[3], ef[3];
                std::memcpy(of, o, 12); std::memcpy(ef, e, 12);
                for (int k = 0; k < 3; ++k) { p.lo[k] = of[k] - ef[k]; p.hi[k] = of[k] + ef[k]; }
                p.bounds = 1;
            }
            if (p.bounds != 1) continue;
            bool inside = true;
            for (int k = 0; k < 3; ++k) if (me[k] < p.lo[k] || me[k] > p.hi[k]) inside = false;
            if (!inside) continue;
            const double size = double(p.hi[0] - p.lo[0]) * double(p.hi[1] - p.lo[1]);
            if (best_size < 0 || size < best_size) { best_size = size; best = p.exposure; in = &p; }   // the smallest holds the screen
        }
        box_over_own = in ? in->exposure : 0.0;
        box_over_now = 0; box_over_new = in && in->born > tod_swap_at;
        if (in) if (const float* bv = AtOff<float>(in->a.Get(), in->off_exposure)) box_over_now = *bv;
        box_over_sky = in && !std::isnan(sky) ? best - sky : 0.0;
        box_over_level = in ? in->level : std::wstring();
        return box_over_sky;
    }

    void SetOwnedVolume(const std::string& key, double volume, double seconds)
    {
        // called every second while a weather holds: only a real change reaches the sound engine
        Owned* o = FindOwned(key);
        if (!o || !o->sound) return;
        o->base = volume;
        volume *= ShelterGain(key);
        if (std::abs(o->volume - volume) > 0.005)
            if (UObject* c = o->comp.Get()) {
                (void)c;
                FadeOwned(*o, volume, std::max(seconds, 0.05));
                o->volume = volume;
            }
    }

    // ---- sound volumes, stepped each frame (see Owned::vol_now) ----
    void StepVolumes(double now)
    {
        static double last = 0;
        const double dt = last > 0 ? std::min(now - last, 0.25) : 0.0;
        last = now;
        for (auto& o : owned) {
            if (!o.sound) continue;
            UObject* c = o.comp.Get();
            if (!c) continue;
            if (o.vol_now != o.vol_to) {
                const double step = o.vol_rate * dt;
                o.vol_now = o.vol_rate <= 0 || std::abs(o.vol_to - o.vol_now) <= step ? o.vol_to
                          : o.vol_now + (o.vol_to > o.vol_now ? step : -step);
            }
            if (std::abs(o.vol_now - o.vol_sent) > 0.01 || (o.vol_now == o.vol_to && o.vol_now != o.vol_sent)) {
                Call(c, L"SetVolumeMultiplier", {F(L"NewVolumeMultiplier", std::max(o.vol_now, 0.0))});
                o.vol_sent = o.vol_now;
            }
        }
    }

    void ReapOwned(double now)
    {
        std::erase_if(owned, [now](Owned& o) {
            UObject* c = o.comp.Get();
            if (!c) return true;   // its actor took it with it
            if (o.stop_at < 0 || now < o.stop_at) return false;
            if (o.sound) Call(c, L"Stop", {});
            // DestroyComponent is not reflected in this build; K2_DestroyComponent(owner) is (sky-extras research)
            if (UObject* owner = Call(c, L"GetOwner", {}).Object()) Call(c, L"K2_DestroyComponent", {O(L"Object", owner)});
            return true;
        });
    }

    // ---- wet outfits: the game's own wet material packs, where a member has one ----
    void ApplyWetParty(bool on)
    {
        if (on) {
            std::vector<UObject*> found;
            R::PartyMembers(found);   // no FindAllOf fallback: 130-360 ms a call
            Log("party: " + std::to_string(found.size()) + " members");
            int n = 0;
            for (UObject* a : found) {
                if (!a || WetExtra::Owns(a)) continue;   // wet_extra.hpp wets these itself, a step per frame
                const std::string cls = Narrow(a->GetClassPrivate()->GetName());
                auto it = wet_packs.find(cls.substr(0, 6));
                if (it == wet_packs.end()) continue;
                UObject* pack = AssetReady(it->second);
                if (!pack) continue;
                bool known = false;
                for (auto& r : wet_actors) if (r.Same(a) && r.Get()) known = true;
                if (known) continue;
                if (Call(a, L"SetMaterialPack", {O(L"InMaterialPack", pack)}).called) { wet_actors.emplace_back(a); ++n; }
            }
            if (n) Log("wet outfits on " + std::to_string(n));
        } else {
            int n = 0;
            for (auto& r : wet_actors) if (UObject* a = r.Get()) { Call(a, L"ResetMaterialPack", {}); ++n; }
            wet_actors.clear();
            if (n) Log("wet outfits off " + std::to_string(n));
            WetExtra::RestoreAll();   // Aerith: the runtime wet twins (wet_extra.hpp)
        }
        wet_party = on;
    }

    // ---- lightning ----
    double Flash(double now)
    {
        double v = 0;
        static Ref seead;
        for (auto& s : strikes) {
            UObject* c = s.curve.Get();
            const double t = now - s.t0;
            if (c && t >= 0 && t <= s.length) {
                const double x = Call(c, L"GetFloatValue", {F(L"InTime", t)}).Float() * s.gain;
                s.peak = std::max(s.peak, x);
                v = std::max(v, x);
            }
            if (s.thunder_at >= 0 && now >= s.thunder_at) {
                s.thunder_at = -1;
                const std::string key = "snd:thunder" + std::to_string(int64_t(s.t0 * 1000));
                // thunderclaps follow the Weather sounds setting like the rest (docs review 2026-12-11)
                if (const double tv = Director::SoundVolume(); tv > 0.01)
                    for (int i = 0; i < Director::SoundCopies(); ++i) {
                        const std::string k = key + (i ? "#" + std::to_string(i + 1) : "");
                        StartOwned(k, s.thunder, true, tv, 0.0);
                        if (Owned* o = FindOwned(k)) o->stop_at = now + 40.0;   // let it ring out, then tidy up
                    }
            }
        }
        std::erase_if(strikes, [now](Strike& s) {
            if (now - s.t0 <= s.length || s.thunder_at >= 0) return false;
            char buf[96];
            std::snprintf(buf, sizeof(buf), "strike done; peak %.2f", s.peak);
            Log(buf);
            return true;
        });
        return std::clamp(v, 0.0, 1.5);
    }

    void AddStrike(const std::string& curve_path, const std::string& thunder, double delay, double gain)
    {
        UObject* c = AssetReady(curve_path);
        if (!c) { Log("strike: curve not loaded " + curve_path); return; }
        Strike s;
        s.curve.Set(c);
        s.t0 = Now();
        s.gain = gain;
        auto r = Call(c, L"GetTimeRange", {});
        const float max_t = r.Out(L"MaxTime", FindFunction(c, L"GetTimeRange"));
        s.length = (r.called && max_t > 0.1f && max_t < 120.f) ? max_t : 32.0;
        if (!thunder.empty() && AssetReady(thunder)) { s.thunder = thunder; s.thunder_at = s.t0 + std::max(delay, 0.0); }
        strikes.push_back(s);
        SkyExtras::OnStrike(std::max(delay, 0.0) * 343.0);   // the thunder delay gives the strike's distance
        char buf[128];
        std::snprintf(buf, sizeof(buf), "strike: %.1f s curve, thunder in %.2f s, gain %.2f", s.length, delay, gain);
        Log(buf);
    }

    // A strike runs its whole flash curve (about 29 s) and its thunder rings for 40 s. When "Weather now" changes a
    // storm into a weather with no lightning, both are cut (owner 2026-12-12: lightning and thunder went on into a
    // sandstorm).
    void EndStrikes(double fade)
    {
        const size_t n = strikes.size();
        strikes.clear();
        int sounds = 0;
        const double now = Now();
        for (auto& o : owned) {
            if (o.key.rfind("snd:thunder", 0) != 0) continue;   // the claps are marked to ring out already (stop_at set)
            if (o.comp.Get()) FadeOwned(o, 0.0, std::max(fade, 0.05));
            o.stop_at = std::min(o.stop_at < 0 ? 1e18 : o.stop_at, now + std::max(fade, 0.05) + 0.2);
            ++sounds;
        }
        if (n || sounds) Log("strikes cut: " + std::to_string(n) + " strikes, " + std::to_string(sounds) + " thunder sounds");
    }

    // ---- the time of day on the sun: its colour temperature and direction (intensity goes with the weather's) ----
    // A Stationary sun does not turn; Movable turns with its shadows, at no cost seen on this PC (game test 2026-12-12:
    // 29.6 against 29.4 fps, GPU-bound) and looks the same at its own angle. Made Movable only once it is turned.
    void WriteSunTime(bool all)
    {
        for (auto& s : suns) {
            UObject* c = s.c.Get();
            if (!c) continue;
            const TimeLook* lk = LookAt(s.level);
            const bool in = lk != nullptr;
            const TimeLook& L = in ? *lk : tod;
            // colour temperature: the look's, or the set's own
            const double temp = in && L.temp > 0 ? L.temp : (s.use_temp ? s.temp : -1);
            if (all || std::abs(temp - s.w_temp) > 2) {
                if (temp > 0) {
                    if (!s.use_temp || s.w_temp < 0) SetBool(c, L"bUseTemperature", true);
                    Call(c, L"SetTemperature", {F(L"NewTemperature", temp)});
                } else if (s.w_temp > 0) {
                    if (s.has_temp) Call(c, L"SetTemperature", {F(L"NewTemperature", s.temp)});
                    SetBool(c, L"bUseTemperature", s.use_temp);
                }
                s.w_temp = temp;
            }
            // colour: the set's own, x the look's (a deep orange sun at the end of the afternoon, a blue moon at the
            // end of dusk: the colour that reaches the ground; game test 2026-12-12)
            if (s.has_colour) {
                double rgb[3];
                for (int i = 0; i < 3; ++i) rgb[i] = in ? L.sun_rgb[i] : 1.0;
                if (all || std::abs(rgb[0] - s.w_rgb[0]) + std::abs(rgb[1] - s.w_rgb[1]) + std::abs(rgb[2] - s.w_rgb[2]) > 0.004) {
                    float lin[4];
                    for (int i = 0; i < 3; ++i) lin[i] = float(std::clamp(s.colour[2 - i] / 255.0 * rgb[i], 0.0, 1.0));
                    lin[3] = 1.0f;
                    Call(c, L"SetLightColor", {Struct(L"NewLightColor", lin, 16), B(L"bSRGB", true)});
                    for (int i = 0; i < 3; ++i) s.w_rgb[i] = rgb[i];
                }
            }
            if (!s.has_rot) continue;
            const double pitch = s.rot[0] + (in ? L.pitch_add : 0.0), yaw = s.rot[1] + (in ? L.yaw_add : 0.0);
            if (!all && std::abs(pitch - s.w_rot[0]) < 0.01 && std::abs(yaw - s.w_rot[1]) < 0.01) continue;
            const bool own = std::abs(pitch - s.rot[0]) < 1e-3 && std::abs(yaw - s.rot[1]) < 1e-3;
            if (own && !s.moved) { s.w_rot[0] = pitch; s.w_rot[1] = yaw; continue; }
            if (!s.moved && s.mobility != 2) { Call(c, L"SetMobility", {Byte(L"NewMobility", 2)}); s.moved = true; }
            Call(c, L"K2_SetWorldRotation", {Rot(L"NewRotation", float(pitch), float(yaw), s.rot[2]), B(L"bSweep", false), B(L"bTeleport", true)});
            s.w_rot[0] = pitch; s.w_rot[1] = yaw;
        }
    }
    void RestoreSunTime()
    {
        for (auto& s : suns) {
            UObject* c = s.c.Get();
            if (!c) continue;
            if (s.w_temp > 0 || s.w_temp != (s.use_temp ? s.temp : -1)) {
                if (s.has_temp) Call(c, L"SetTemperature", {F(L"NewTemperature", s.temp)});
                SetBool(c, L"bUseTemperature", s.use_temp);
            }
            if (s.has_colour && (s.w_rgb[0] != 1 || s.w_rgb[1] != 1 || s.w_rgb[2] != 1)) {
                float lin[4];
                for (int i = 0; i < 3; ++i) lin[i] = s.colour[2 - i] / 255.0f;
                lin[3] = 1.0f;
                Call(c, L"SetLightColor", {Struct(L"NewLightColor", lin, 16), B(L"bSRGB", true)});
                for (double& x : s.w_rgb) x = 1;
            }
            if (s.moved) {
                Call(c, L"K2_SetWorldRotation", {Rot(L"NewRotation", s.rot[0], s.rot[1], s.rot[2]), B(L"bSweep", false), B(L"bTeleport", true)});
                Call(c, L"SetMobility", {Byte(L"NewMobility", s.mobility)});
                s.moved = false;
            }
        }
    }

    // ---- writing the channels to the game ----
    void Write(double flash)
    {
        const double sun = ch[SunScale].cur * (1.0 + 3.0 * flash);
        const double exposure = ch[ExposureAdd].cur + (gate_out ? 0.0 : gate_ev) + 2.5 * flash + (tod.on ? tod.night_lift * std::clamp(1.0 - ch[SunScale].cur, 0.0, 1.0) : 0.0);
        const double fog = ch[FogScale].cur;
        const double wet = ch[Wetness].cur;
        // The outgoing set, while it is still loaded beside the new one, has its sky volume moved to the new exposure
        // (below). Its sun and its fogs' colour come down by as many stops, so they look as they did: at nightfall the
        // sunset set's air was seen ~15 stops brighter for the overlap, a purple glow over the land (game tests
        // 2026-12-13, nf2-nf11; cause found by the swaps review). Only ever down (a dawn's old night set is darker).
        bool holding = night_hold_until > Now();
        if (!holding && night_hold_until >= 0) {
            if (!std::isnan(night_hold_ev)) Log("time of day: the exposure held for nightfall is let go");
            night_hold_until = -1; night_hold_ev = std::nan(""); night_hold_take = false;
        }
        if (holding && night_hold_take) {
            // the lowest a sky volume shows now: the outgoing set's, as dressed (the incoming night's own is ~+1)
            night_hold_take = false;
            night_hold_ev = std::nan("");
            for (auto& p : pps) if (!p.local) if (const float* v = AtOff<float>(p.a.Get(), p.off_exposure))
                if (std::isnan(night_hold_ev) || *v < night_hold_ev) night_hold_ev = *v;
            if (!std::isnan(night_hold_ev)) night_hold_ev += night_hold_lift;
            if (!std::isnan(night_hold_ev)) Log("time of day: exposure held at " + std::to_string(night_hold_ev).substr(0, 6) + " for nightfall, until the day light environments go");
        }
        if (std::isnan(night_hold_ev)) holding = false;
        if (holding || night_hold_was) force_write = true;   // each frame of the hold, and the frame it ends
        night_hold_was = holding;
        double old_scale = 1.0;
        // (not while the dawn's cap holds the exposure at the outgoing set's: its light then shows as it did, and 0.4
        // stops down read 25.6 against 34 for 1.2 s; game test 2026-12-18 on 02b28127)
        if (old.on && !holding && !dawn_cap_was) {
            double new_ev = std::nan(""), old_ev = std::nan("");
            if (Pp* r = RulingSky(0)) new_ev = r->exposure + tod.ev_add;
            if (Pp* r = RulingSky(1)) old_ev = r->exposure + old.ev_add;
            if (!std::isnan(new_ev) && !std::isnan(old_ev)) old_scale = std::exp2(-std::max(0.0, new_ev - old_ev));
            // A test of a reading (game test 2026-12-18, #60 on f24ec9a7, two traced dawns): from the frame the Day set's
            // sun is found to 1.7-2.0 s later the screen stands at 137-168 against 31-54 after, both sets' suns lit (54,000
            // and 120,000 against one of 72,000) and both sets' skies; it ends in one frame, with nothing of ours changing
            // then. If that is the two sets drawn together until the game hides the outgoing one, cutting the outgoing
            // set's sun, fog colour and sky to this share for those seconds removes it. dev: dn_old_cut <share> (1 = off)
            if (old_cut < 1.0 && Now() - day_taken_at < 6.0) old_scale *= old_cut;
        }
        // (a fog pass per change: the scale eases with the old look, so only a change of a quarter stop or more, or the end)
        if (std::abs(std::log2(old_scale) - std::log2(old_scale_written)) > 0.25 || (old_scale == 1.0 && old_scale_written != 1.0)) {
            if (old_scale < 0.999 && old_scale_written >= 0.999) Log("time of day: the outgoing set's sun and fog down by " + std::to_string(-std::log2(old_scale)).substr(0, 5) + " stops while it is loaded");
            old_scale_written = old_scale; force_write = true; fog_dirty = true;
        }
        // The dawn's day-lit block (game test 2026-12-18, #60, traced on c3695455): for the 1.8-2.8 s that the Sunset and
        // Day sets are both loaded, the Day set's area box the player stands in (PostProcessVolume_saboten, own -7,
        // priority 10) rules the screen over the Sunset set's (own -10, priority 3): 3.6 stops more exposure over the
        // Sunset set's light, 132-173 against 31-42 before and after, starting the frame the Day boxes are found and
        // ending as the Sunset set goes. Cutting the Sunset set's sun and fog did not remove it (its other light stays).
        // So while the outgoing set is there, no volume of the incoming set holds more exposure than the outgoing
        // volume that ruled where the player stands. dev: dn_dawn_box 0
        double dawn_cap = std::nan("");
        double dawn_over = 0;
        // From the moment the Day look is taken, by its sun or by an area that reads Day first: the Day boxes showed
        // up to 0.8 s before the sun was found, a block of 170 till then (game test 2026-12-18 on 6f4d7f1f, runs 2, 5).
        // It ends when the outgoing sky level is no longer drawn: its objects outlive that by up to 2 s, the screen
        // at 4-12 meanwhile (the same test, runs 2, 4, 5).
        if (dawn_box && old.on && tod.on && Now() - old_at < 8.0 && dawn_done_for != old_at && tod.label.find(L"Day") != std::wstring::npos) {
            const double split = dawn_split = old_at - 1.0;
            Pp* os = RulingSky(1);
            const bool sky_drawn = os && LevelDrawn(os->level);
            const bool box_drawn = !dawn_box_pkg.empty() && LevelDrawn(dawn_box_pkg);
            if (sky_drawn != dawn_sky_drawn || box_drawn != dawn_box_drawn)
                Log(std::string("time of day: outgoing levels drawn: sky ") + (sky_drawn ? "yes" : "no") + ", the ruling box's (" + Narrow(dawn_box_pkg.substr(dawn_box_pkg.rfind(L'/') + 1)) + ") " + (box_drawn ? "yes" : "no"));
            dawn_sky_drawn = sky_drawn; dawn_box_drawn = box_drawn;
            if (!sky_drawn && !box_drawn && (os || !dawn_box_pkg.empty()) && dawn_cap_was) dawn_done_for = old_at;
        }
        if (dawn_box && old.on && tod.on && Now() - old_at < 8.0 && dawn_done_for != old_at && tod.label.find(L"Day") != std::wstring::npos) {
            const double split = dawn_split;
            UObject* pawn = Pawn();
            const R::Result at = pawn ? Call(pawn, L"K2_GetActorLocation", {}) : R::Result{};
            if (const uint8_t* pv = at.Param(L"ReturnValue", 12)) {
                float me[3]; std::memcpy(me, pv, 12);
                const Pp* best = nullptr; float best_prio = 0; double best_size = 0;
                const Pp* old_best = nullptr; float old_prio = 0;
                for (int newer = 0; newer < 2; ++newer) {
                if (newer) { old_best = best; old_prio = best_prio; best = nullptr; best_prio = 0; best_size = 0; }
                for (auto& p : pps) {
                    if ((p.born >= split) != (newer != 0)) continue;
                    UObject* a = p.a.Get();
                    if (!a) continue;
                    if (!p.local && LookAt(p.level) != (newer ? &tod : &old)) continue;   // a sky volume of another set
                    // (a box's bounds are read where the director asks, by day; here they are needed at once: without
                    // them the outgoing sky's volume was taken for the ruling one, -16.50 for -13.20, and the screen
                    // stood at 3-5 for 1.5-2 s; game test 2026-12-18 on 02b28127, four dawns of five)
                    if (p.local && p.bounds == 0) {
                        const R::Result bb = Call(a, L"GetActorBounds", {B(L"bOnlyCollidingComponents", false)});
                        const uint8_t* o = bb.called ? bb.Param(L"Origin", 12) : nullptr;
                        const uint8_t* e = bb.called ? bb.Param(L"BoxExtent", 12) : nullptr;
                        if (!o || !e) p.bounds = -1;
                        else {
                            float of[3], ef[3];
                            std::memcpy(of, o, 12); std::memcpy(ef, e, 12);
                            for (int k = 0; k < 3; ++k) { p.lo[k] = of[k] - ef[k]; p.hi[k] = of[k] + ef[k]; }
                            p.bounds = 1;
                        }
                    }
                    bool inside = !p.local && p.unbound;
                    if (!inside && p.bounds == 1) { inside = true; for (int k = 0; k < 3; ++k) if (me[k] < p.lo[k] || me[k] > p.hi[k]) inside = false; }
                    if (!inside) continue;
                    float pr = p.prio; if (p.local) GetFloat(a, L"Priority", pr);
                    const double size = p.bounds == 1 ? double(p.hi[0] - p.lo[0]) * double(p.hi[1] - p.lo[1]) : 1e30;
                    if (!best || pr > best_prio || (pr == best_prio && size < best_size)) { best = &p; best_prio = pr; best_size = size; }
                }
                }
                const Pp* new_best = best;
                best = old_best; best_prio = old_prio;
                if (best && !dawn_cap_was) Log("time of day: the outgoing volume that rules here: " + Narrow(best->a.Get()->GetName()) + (best->local ? " (box" : " (sky") + ", own " + std::to_string(best->exposure).substr(0, 6) + ", priority " + std::to_string(best_prio).substr(0, 4) + ")");
                if (best) dawn_cap = best->exposure + ch[ExposureAdd].cur + (best->local ? old.box_ev_add : old.ev_add);
                if (best && best->local && dawn_box_pkg.empty()) dawn_box_pkg = PackageOf(best->a.Get());
                // The Day set's own sky is drawn under that cap too, as many stops darker as the cap takes off its ruling
                // volume (26 against the night's 35 for the 1.7 s; game test 2026-12-18 on 6f4d7f1f): its sky picture is
                // lifted by that much meanwhile. dev: dn_dawn_sky <share> (0 = off)
                if (best && new_best) dawn_over = std::max(0.0, new_best->exposure + ch[ExposureAdd].cur + (new_best->local ? tod.box_ev_add : tod.ev_add) - dawn_cap) * dawn_sky;
            }
        }
        if (!std::isnan(dawn_cap) || dawn_cap_was) force_write = true;   // each frame of it, and the frame it ends
        if (!std::isnan(dawn_cap) != dawn_cap_was) Log(std::isnan(dawn_cap) ? std::string("time of day: the outgoing set is gone: the Day set's volumes on their own look")
                                                       : "time of day: the Day set's volumes held at " + std::to_string(dawn_cap).substr(0, 6) + " while the outgoing set is loaded");
        dawn_cap_was = !std::isnan(dawn_cap);
        if (!dawn_cap_was) { dawn_box_pkg.clear(); dawn_sky_drawn = dawn_box_drawn = true; }
        if (std::abs(dawn_over - dawn_over_written) > 0.05) {
            if (dawn_over > 0 && dawn_over_written == 0) Log("time of day: the Day set's sky picture up " + std::to_string(dawn_over).substr(0, 4) + " stops under the cap");
            dawn_over_written = dawn_over; fog_dirty = true;
        }
        LowerRaised(false);
        const bool all = force_write;
        force_write = false;
        // The sun is a game call per light: while it fades, a call when it moved 0.2% (an invisible step) rather than
        // every frame; a flash under way and the settled value are sent exactly as before.
        const bool flashing = flash > 0 || last_flash > 0;
        const bool sun_settled = ch[SunScale].cur == ch[SunScale].target && !flashing;
        const double sun_key = sun * (tod.on ? tod.sun_mul : 1.0);   // the time of day's share is in the key too
        const double sun_d = std::abs(sun_key - written[0]);
        if (all || (flashing ? sun_d > 1e-4 : sun_settled ? sun_d > 0 : sun_d > std::max(1e-4, 0.002 * std::abs(written[0])))) {
            for (auto& s : suns) if (UObject* c = s.c.Get()) {
                const TimeLook* l = LookAt(s.level);
                Call(c, L"SetIntensity", {F(L"NewIntensity", s.base * sun * (l ? l->sun_mul : 1.0) * (l == &old ? old_scale : 1.0))});
            }
            written[0] = sun_key;
        }
        WriteSunTime(all);
        last_flash = flash;
        const double ev_key = exposure + (tod.on ? tod.ev_add + tod.box_ev_add * 0.37 : 0.0) + (tod.on && tod_swap_at > tod_since ? 1e-3 : 0.0);
        if (all || std::abs(ev_key - written[1]) > 1e-4) {
            // While the outgoing set is still loaded beside the new one, its sky volume holds the screen's exposure over
            // the new set's light: it takes the new volume's exposure as dressed (a dip from 23 to 15 for 0.8 s at the
            // ranch's nightfall otherwise; game test 2026-12-13). Until the new volume is found it keeps its old look.
            double tod_base = std::nan("");
            if (old.on) if (Pp* r = RulingSky(0)) tod_base = r->exposure;
            // The incoming set's volume, found before the look has moved to it (PreLook): where it is the darker, the
            // set still shown comes down to it at once, so its volume does not hold a night's exposure over a morning's
            // light for those frames. Only down: up, the outgoing set's sun and air would show as many stops brighter.
            double pre_ev = std::nan("");
            if (pre.on) if (Pp* r = RulingSky(2)) pre_ev = r->exposure + exposure + pre.ev_add;
            // The Day set's volume, found by the day watch before its look is taken, holds the exposure of the set
            // still shown: on its own (or its dressed) value it put a day's exposure over the night set's sun the
            // moment it showed, the whole screen white until the look moved (game test 2026-12-18, #60:
            // tour\frames\dt5_whitest1.jpg; every dawn with a fast sampler, 1.1.1 too).
            double hold_ev = std::nan("");
            if (pre.on && pre_hold) if (Pp* r = RulingSky(0)) hold_ev = r->exposure + exposure + tod.ev_add;
            // (the hold at nightfall: how far the highest sky volume would stand over the held value)
            double hold_down = 0;
            if (holding) for (auto& p : pps) if (!p.local && p.a.Get()) {
                const TimeLook* l = LookAt(p.level);
                hold_down = std::max(hold_down, p.exposure + exposure + (l ? l->ev_add : 0.0) - night_hold_ev);
            }
            for (auto& p : pps) if (float* v = AtOff<float>(p.a.Get(), p.off_exposure)) {
                if (gate_out && !p.local && p.level.find(L"_Night") != std::wstring::npos) { *v = float(p.exposure + exposure + gate_ev); continue; }
                if (holding && !p.local) { *v = float(night_hold_ev); continue; }
                if (holding && p.born >= tod_swap_at) { *v = float(p.exposure + exposure + (TodBox(p) ? tod.box_ev_add : 0.0) - hold_down); continue; }
                if (!p.local && !std::isnan(tod_base) && OldSky(p.level)) { *v = float(tod_base + exposure + tod.ev_add); continue; }
                if (!p.local && !std::isnan(hold_ev) && PreSky(p.level)) { *v = float(hold_ev); continue; }
                if (!p.local && !std::isnan(pre_ev) && TodSky(p.level) && pre_ev < p.exposure + exposure + tod.ev_add) { *v = float(pre_ev); continue; }
                // (the old region's area boxes hold the screen in the gap where the player stands in one: the sky's
                // volume moved nothing; they go with their level, so the fill ends with it)
                const double gap = p.local && gap_on && p.born < tod_swap_at ? swap_gap_ev : 0.0;
                if (!std::isnan(dawn_cap) && p.born >= dawn_split && (p.local || TodSky(p.level))) {
                    *v = float(std::min(dawn_cap, p.exposure + exposure + (p.local ? (TodBox(p) ? tod.box_ev_add : 0.0) : tod.ev_add)));
                    continue;
                }
                *v = float(p.exposure + exposure + gap + (p.local ? (old.on && p.born < tod_swap_at && tod_since >= tod_swap_at ? old.box_ev_add : TodBox(p) ? tod.box_ev_add : 0.0)
                                                            : [&] { const TimeLook* l = LookAt(p.level); return l ? l->ev_add : 0.0; }()));
            }
            written[1] = ev_key;
        }
        if (all || std::abs(fog - written[2]) > 1e-4) {
            // the fogs show it at their next rebuild (FogRefreshDue)
            for (auto& f : fogs) if (float* v = AtOff<float>(f.c.Get(), f.off_density)) *v = float(f.density * fog);
            written[2] = fog;
        }
        // The black horizon band of a dressed night (owner, 2026-12-18: required for 1.1.2): the night sky picture is
        // black in the rows under its horizon, and from any height a strip of it shows between the far edge of the
        // water and the sky (8 rows at Prospect Tower, #176: 8 against a sky of 12). No fog light, density, colour or
        // distance moves it; the fogs' Distance.FallbackHeight below zero takes it away and changes nothing else in
        // view (game test 2026-12-18, #176 at 23:00: -1000, -10000 and -100000 alike; tour\frames\hb_env_sheet.jpg).
        // Only on a dressed night (the director's word, whatever the weather's sky picture: under mist and rain the
        // row stayed while this followed the clear night's picture, game test 2026-12-18 on b2208e22), and only on fogs
        // whose own value is not already below zero: by day it lifts the sky 13%. -10000: -1000 left a row at dusk's
        // end (20:00, 73 against 93), -10000 and -100000 did not; at 23:00 all three are alike. dev: dn_band 0
        const bool floor_on = band_fix && (night_floor || night_floor_real) && tod.on;
        if (all || floor_on != floor_written) {
            int n = 0;
            for (auto& f : fogs) if (float* v = AtOff<float>(f.c.Get(), f.off_fall_h)) {
                const float want = floor_on && f.fall_h >= 0 ? -10000.0f : f.fall_h;
                if (*v != want) { *v = want; ++n; }
            }
            if (n) fog_dirty = true;
            if (floor_on != floor_written) Log(std::string("lights: the night picture's horizon floor ") + (floor_on ? "on" : "off") + " (" + std::to_string(n) + " fogs)");
            floor_written = floor_on;
        }
        const double sky_key = sky_dim + (tod.on ? tod.bias_add : 0.0);
        if (all || std::abs(sky_key - sky_written) > 1e-3) {
            for (auto& f : fogs) if (f.has_bias) if (float* v = AtOff<float>(f.c.Get(), f.off_bias))
                *v = float(f.bias + sky_dim + [&] { const TimeLook* l = LookAt(f.level); return (l ? l->bias_add : 0.0) + (l == &tod ? dawn_over : 0.0) + (l == &old && old_cut < 1.0 && old_scale < 1.0 ? std::log2(std::max(old_scale, 1e-4)) : 0.0); }());
            sky_written = sky_key;
        }
        // plants: the wind writer applies what it is given, so the channel's fade keeps them from snapping upright
        const double wind = std::clamp(ch[Wind].cur, 0.0, 1.0);
        const float wind_x = 0.8f, wind_y = 0.6f;   // one direction for plants and the party (wind_chars.hpp)
        PlantWind::Set(float(wind), wind_x, wind_y, float(std::clamp((wind - 0.3) * 1.6, 0.2, 1.0)));
        { Slow s_("wind chars"); WindChars::Tick(Now(), float(wind), wind_x, wind_y, active && (Context::cur.free_roam || Context::cur.battle)); }
        RainTilt(wind, wind_x, wind_y);
        const double tint = std::clamp(ch[Tint].cur, 0.0, 1.0);
        // The time of day's colour goes on the fog colour of its own set (the sky picture takes it; the engine's colour
        // grading does nothing in this game: daynight.hpp). It moves in steps of 1/100 at most, each step one fog
        // rebuild, and once more when it settles.
        const double tod_tint_key = tod.on ? (tod.tint[0] - 1) * 3 + (tod.tint[1] - 1) * 5 + (tod.tint[2] - 1) * 7 : 0.0;
        const double tod_tint_d = std::abs(tod_tint_key - tod_tint_written);
        const bool tod_tint_settled = tod.tint[0] == tod_target.tint[0] && tod.tint[1] == tod_target.tint[1] && tod.tint[2] == tod_target.tint[2];
        if (all || std::abs(tint - written[4]) > 1e-4 || tod_tint_d >= 0.01 || (tod_tint_d > 1e-9 && tod_tint_settled)) {
            if (tod_tint_d > 1e-9) fog_dirty = true;
            tod_tint_written = tod_tint_key;
            for (auto& f : fogs) {
                uint8_t* a = f.has_albedo ? AtOff<uint8_t>(f.c.Get(), f.off_albedo) : nullptr;
                if (!a) continue;
                const TimeLook* tl = LookAt(f.level);
                const double dim = tl == &old ? old_scale : 1.0;
                // FColor is B, G, R, A
                for (int i = 0; i < 3; ++i)
                    a[2 - i] = uint8_t(std::clamp(std::lround((f.albedo[2 - i] + (tint_rgb[i] - f.albedo[2 - i]) * tint) * (tl ? tl->tint[i] : 1.0) * dim), 0L, 255L));
            }
            // the fog colour alone hardly showed (sandstorm, game test 2026-12-11): tint the sky volume's picture too,
            // by half as much, toward the weather's colour scaled to keep its brightest channel at 1
            const double mx = std::max({1.0, double(tint_rgb[0]), double(tint_rgb[1]), double(tint_rgb[2])});
            for (auto& p : pps) {
                UObject* a = p.a.Get();
                float* c = (!p.local && p.has_tint) ? AtOff<float>(a, p.off_tint) : nullptr;
                if (!c) continue;
                if (tint > 1e-4) {
                    SetBool(a, L"Settings.bOverride_SceneColorTint", true);
                    for (int i = 0; i < 3; ++i) c[i] = float(p.tint[i] * (1.0 + (tint_rgb[i] / mx - 1.0) * tint * 0.5));
                } else {
                    std::memcpy(c, p.tint, 16);
                    SetBool(a, L"Settings.bOverride_SceneColorTint", p.o_tint);
                }
            }
            written[4] = tint;   // the fogs show it at their next rebuild (FogRefreshDue)
        }
        if (all || std::abs(wet - written[3]) > 1e-4) {
            for (auto& p : pps) {
                UObject* a = p.a.Get();
                if (!a || p.local) continue;
                if (wet > 1e-4) {
                    SetBool(a, L"Settings.bOverride_WetnessIntensity", true);
                    SetBool(a, L"Settings.bOverride_WetnessRippleIntensity", true);
                    SetBool(a, L"Settings.bOverride_WetnessTrickleIntensity", true);
                    SetFloat(a, L"Settings.WetnessIntensity", float(p.wet + (1.0 - p.wet) * wet));
                    SetFloat(a, L"Settings.WetnessRippleIntensity", float(p.ripple + (1.0 - p.ripple) * wet));
                    SetFloat(a, L"Settings.WetnessTrickleIntensity", float(p.trickle + (1.0 - p.trickle) * wet));
                } else {
                    SetBool(a, L"Settings.bOverride_WetnessIntensity", p.o_wet);
                    SetBool(a, L"Settings.bOverride_WetnessRippleIntensity", p.o_ripple);
                    SetBool(a, L"Settings.bOverride_WetnessTrickleIntensity", p.o_trickle);
                    SetFloat(a, L"Settings.WetnessIntensity", p.wet);
                    SetFloat(a, L"Settings.WetnessRippleIntensity", p.ripple);
                    SetFloat(a, L"Settings.WetnessTrickleIntensity", p.trickle);
                }
            }
            written[3] = wet;
        }
    }

    // Everything back exactly as the game had it, and nothing kept.
    void RestoreExact()
    {
        SkyExtras::RestoreAll();   // ground light, bolt card, rainbow
        VClouds::RestoreAll();     // the volumetric cloud test (vclouds.hpp) and the sun's atmosphere-light flag
        PlantWind::Set(0, 0, 0, 0);
        WindChars::RestoreAll();   // hair and cloth: our Bonamik wind off every party member
        Headlights::RestoreAll();  // the buggy's lamps
        TailLight::RestoreAll();   // Red XIII's tail light
        TownLamps::RestoreAll();   // the towns' lamps
        GuidingLight::RestoreAll();   // the familiar and its light
        HudMarks::RestoreAll();    // the minimap's and tracker's marks
        for (auto& s : suns) if (UObject* c = s.c.Get()) Call(c, L"SetIntensity", {F(L"NewIntensity", s.base)});
        RestoreSunTime();
        tod = tod_target = pre = old = TimeLook{};
        tod_in_play = false;
        for (auto& p : pps) if (UObject* a = p.a.Get()) {
            SetFloat(a, L"Settings.ExposureBias", p.exposure);
            if (p.has_tint && !p.local) if (auto* c = At<float>(a, L"Settings.SceneColorTint")) {
                std::memcpy(c, p.tint, 16);
                SetBool(a, L"Settings.bOverride_SceneColorTint", p.o_tint);
            }
        }
        for (auto& f : fogs) if (UObject* c = f.c.Get()) {
            SetFloat(c, L"ContextA.DensityBasis", f.density);
            if (f.has_bias) SetFloat(c, L"Environment.TextureExposureBias", f.bias);
            if (f.has_albedo) if (auto* a = At<uint8_t>(c, L"ContextA.Albedo")) std::memcpy(a, f.albedo, 4);
        }
        sky_texture.clear();
        sky_swap_pending = false;
        sky_dim = sky_dim_target = 0;
        sky_written = 0;
        ApplySkyTexture();
        for (int i = 0; i < ChCount; ++i) ch[i].cur = ch[i].target = Neutral[i];
        Write(0.0);   // wetness flags and values back
        fog_next = fog_queue.size();   // drop a pass under way: this one covers every fog
        RefreshFogs();
        suns.clear(); pps.clear(); fogs.clear();
        scan_stage = -1;   // a rescan under way stops; the next scan looks at everything again
        scanned = false;
        active = false;
        clearing = false;
        tod_left = false;
        Log("restored: every value back as the game had it");
    }

    // ---- the time of day's door (daynight.hpp, game thread) ----
    static void EaseLook(TimeLook& a, const TimeLook& b, double k)
    {
        auto ease = [&](double& x, double y) { x += (y - x) * k; };
        a.sun_mul = std::exp(std::log(std::max(a.sun_mul, 1e-9)) + (std::log(std::max(b.sun_mul, 1e-9)) - std::log(std::max(a.sun_mul, 1e-9))) * k);
        if (b.temp <= 0 || a.temp <= 0) a.temp = b.temp; else ease(a.temp, b.temp);
        ease(a.pitch_add, b.pitch_add);
        ease(a.yaw_add, b.yaw_add);
        ease(a.ev_add, b.ev_add);
        ease(a.box_ev_add, b.box_ev_add);
        ease(a.night_lift, b.night_lift);
        for (int i = 0; i < 3; ++i) ease(a.sun_rgb[i], b.sun_rgb[i]);
        ease(a.bias_add, b.bias_add);
        for (int i = 0; i < 3; ++i) ease(a.tint[i], b.tint[i]);
    }
    // The time of day's look has gone and the restore is still owed: asked once as the look ended, with the dressed
    // night's sky picture still up 0.15 s into a scene, the restore never came, and the values read before the scene
    // were written over the game's own for as long as the game ran (tour 2026-12-16, chapter 12's opening scene from
    // Chapter Select at night: full white from the scene's last shot on, with the mod switched off as well).
    void SetTime(const TimeLook& t)
    {
        tod_target = t;
        if (t.on) {
            if (!active) { active = true; clearing = false; }
            if (!scanned) Scan();
            tod_in_play = true;
            tod_left = false;
        } else if (tod_in_play) {
            tod_in_play = false;
            tod_left = true;
        }
        if (tod_left && AllNeutral() && owned.empty() && strikes.empty() && sky_texture.empty()) {   // nothing of the weather's: restore all
            tod_left = false;
            if (active && !clearing) clearing = true;
        }
    }
    // The exposure bias of the sky's volume on screen now (the set the time of day dresses, else any sky volume), as the
    // game reads it: a light of ours looks 2^bias as bright, so lights scale by it (a real night's set is ~7 stops
    // over a dressed one: Red XIII's tail light whited out the ranch at night, game test 2026-12-13). NaN if none.
    double SkyEv()
    {
        double any = std::nan("");
        const bool ending = night_hold_until >= 0 && !std::isnan(night_hold_ev) && night_hold_until - Now() < 0.25;
        for (auto& p : pps) {
            if (p.local) continue;
            const float* v = AtOff<float>(p.a.Get(), p.off_exposure);
            if (!v) continue;
            // The hold at nightfall about to end: the value the volume takes then, not the held one. Our lights are set
            // from this before the frame's write, so on the frame the hold was let go they still stood at their strength
            // for the held exposure (x0.32) under the night set's own (+1.2, where they belong at x0.0002): Red XIII's
            // tail light white over 12% of the screen for a frame (game test 2026-12-16, #141, 19 > 127 > 21).
            if (TodSky(p.level)) return ending ? p.exposure + ch[ExposureAdd].cur + tod.ev_add : *v;
            if (std::isnan(any)) any = ending ? p.exposure + ch[ExposureAdd].cur : *v;
        }
        return any;
    }
    // the game's own values of a sky set on screen (its levels contain `label`), as the scan recorded them
    struct SetVals { double lux = 0, temp = 0, ev = 0, bias = 0, pitch = 0, yaw = 0; bool sun = false, pp = false, fog = false; };
    SetVals SetValues(const std::wstring& label)
    {
        SetVals v;
        for (auto& s : suns) if (s.c.Get() && s.level.find(label) != std::wstring::npos && s.base > v.lux) {
            v.lux = s.base; v.temp = s.use_temp ? s.temp : 0; v.pitch = s.rot[0]; v.yaw = s.rot[1]; v.sun = s.has_rot;
        }
        for (auto& p : pps) if (!p.local && p.a.Get() && p.level.find(label) != std::wstring::npos) { v.ev = p.exposure; v.pp = true; break; }
        for (auto& f : fogs) if (f.base_fog && f.has_bias && f.c.Get() && f.level.find(label) != std::wstring::npos) { v.bias = f.bias; v.fog = true; break; }
        return v;
    }

    // ---- commands from Lua ----
    void Run(const Cmd& c)
    {
        auto Arg_s = [&](size_t i) { return i < c.s.size() ? c.s[i] : std::string(); };
        auto Arg_d = [&](size_t i, double dflt = 0) { return i < c.d.size() ? c.d[i] : dflt; };
        if (c.op != "scan" && c.op != "clear" && c.op != "setting" && !scanned) Scan();
        if (c.op == "set") {
            for (int i = 0; i < ChCount; ++i)
                if (Arg_s(0) == ChName[i]) {
                    ch[i].target = Arg_d(0, Neutral[i]);
                    ch[i].rate = std::abs(ch[i].target - ch[i].cur) / std::max(Arg_d(1, 0), 1e-3);
                    clearing = false;
                    active = true;
                    return;
                }
            Log("set: unknown channel " + Arg_s(0));
        } else if (c.op == "sky") {
            sky_texture = Arg_s(0);
            clearing = false;
            active = true;
            ApplySkyTexture();
        } else if (c.op == "fx") {
            if (Arg_s(1).empty()) StopOwned("fx:" + Arg_s(0), Arg_d(0)); else { StartOwned("fx:" + Arg_s(0), Arg_s(1), false, 1.0, 0.0); active = true; }
        } else if (c.op == "sound") {
            if (Arg_s(1).empty()) StopOwned("snd:" + Arg_s(0), Arg_d(1)); else { StartOwned("snd:" + Arg_s(0), Arg_s(1), true, Arg_d(0, 1.0), Arg_d(1)); active = true; }
        } else if (c.op == "volume") {
            SetOwnedVolume("snd:" + Arg_s(0), Arg_d(0), Arg_d(1));
        } else if (c.op == "wetpack") {
            wet_packs[Arg_s(0)] = Arg_s(1);
        } else if (c.op == "wetparty") {
            ApplyWetParty(Arg_d(0) != 0);
            if (Arg_d(0) != 0) active = true;
        } else if (c.op == "strike") {
            AddStrike(Arg_s(0), Arg_s(1), Arg_d(0), Arg_d(1, 1.0));
            active = true;
        } else if (c.op == "setting") {
            Director::Setting(Arg_s(0), Arg_s(1));
        } else if (c.op == "scan") {
            Scan();
        } else if (c.op == "clear") {
            const double secs = Arg_d(0, 0);
            for (int i = 0; i < ChCount; ++i) {
                ch[i].target = Neutral[i];
                ch[i].rate = std::abs(ch[i].target - ch[i].cur) / std::max(secs, 1e-3);
            }
            for (auto& o : owned) if (o.stop_at < 0 && o.key.rfind("snd:thunder", 0) != 0) StopOwned(o.key, secs);
            if (wet_party) ApplyWetParty(false);
            clearing = true;
            Log("clear over " + std::to_string(secs) + " s");
        }
    }

    // ---- once a frame, on the game thread ----
    // Hitch log: our own cost per frame against the frame interval, so a periodic stutter can be put on us or not.
    // The 30-s line also gives our ms a second (the project's budget unit) and each part's own share (slow.hpp Parts).
    struct Cost
    {
        double t0, interval;
        static inline double avg = 0.016, prev_cost = 0, sum = 0, worst = 0, last_line = 0, last_summary = 0;
        static inline int lines = 0, n = 0, hitches = 0;   // lines: hitch lines in this 30-s window (at most 40), so a long session keeps its log
        Cost(double now, double interval) : t0(now), interval(interval) {}
        ~Cost()
        {
            const double t1 = Now(), cost = t1 - t0;
            Parts::EndFrame();
            if (interval > 0) {
                if (interval > std::max(0.06, avg * 2.5)) {
                    ++hitches;
                    if (lines < 40 && t1 - last_line > 0.5) {
                        char b[160];
                        std::snprintf(b, sizeof(b), "hitch: frame %.0f ms (usual %.1f); weather's own cost %.2f ms last frame, %.2f ms this frame",
                                      interval * 1000, avg * 1000, prev_cost * 1000, cost * 1000);
                        Log(b); ++lines; last_line = t1;
                    }
                } else avg += (interval - avg) * 0.02;
            }
            prev_cost = cost; sum += cost; worst = std::max(worst, cost); ++n;
            if (t1 - last_summary > 30) {
                const double window = last_summary > 0 ? t1 - last_summary : 0.0;
                char b[200];
                std::snprintf(b, sizeof(b), "cost: weather %.3f ms a frame on average, worst %.2f ms; %d hitches; frame %.1f ms; %.1f ms a second",
                              n ? sum / n * 1000 : 0.0, worst * 1000, hitches, avg * 1000, window > 0 ? sum * 1000 / window : 0.0);
                Log(std::string(b) + "; " + Parts::Report(n, int64_t(sum * 1e9)));
                lines = 0;
                last_summary = t1; sum = 0; worst = 0; n = 0; hitches = 0;
            }
        }
    };

    void Frame(UObject* context)
    {
        Init();
        const double now = Now();
        Cost cost_(now, last_frame > 0 ? now - last_frame : 0.0);
        const double dt = last_frame > 0 ? std::min(now - last_frame, 0.25) : 0.0;
        last_frame = now;
        ++frames;
        if (context) world_context.Set(context);

        {
            std::deque<Cmd> todo;
            {
                std::lock_guard g(cmd_mutex);
                if (!cmds.empty()) todo.swap(cmds);
            }
            for (auto& c : todo) {
                try { Slow s_("command", &c.op); Run(c); } catch (...) { Log("command failed: " + c.op); }
            }
        }
        if (now - Context::last >= 0.25) {
            try { Slow s_("context"); Context::Update(Pawn(), world_context.Get()); } catch (...) { Log("context read failed"); Context::last = now; }
        }
        // game paused (photo mode, menus): the weather holds still and nothing below runs (photo_mode.hpp)
        try { Slow s_("settings menu"); SettingsMenu::Frame(now); } catch (...) { Log("settings menu failed"); }
        try { Slow s_("photo mode"); if (PhotoMode::Frame(now)) return; } catch (...) { Log("photo mode failed"); }
        // While a set is on its way back to Day the watch below looks at every class itself, each frame: a staged
        // rescan held it off for its three frames, and one that found the Day sun first left the Day look untaken
        // (the Day set's first frames show undressed: tour 2026-12-14, 19, 43, 19 at 03:36). One under way is dropped.
        if (now < day_watch_until && scanned) scan_stage = -1;
        if (!scan_at.empty() && scan_stage < 0 && now >= scan_at.front()) { scan_at.erase(scan_at.begin()); last_scan = -100; Scan(); }
        WorkScan();   // a staged rescan: one class a frame (Scan)
        // For 5 s after a set swap, the area boxes are looked for every frame: a region's new level streamed in up to
        // 2.3 s after the swap and showed its own exposure (Corel's dawn: 109 against 24) until the next timed rescan
        // (game test 2026-12-13, OBS frames). One class, one call a frame (~0.1-0.3 ms) for those seconds only.
        // A sky going back to its Day default (a plain switch: it cannot be preloaded) shows about 3 s later, on a frame
        // nobody knows ahead: Corel's dawn showed the desert's day sun (100,000 lux), fogs and exposure undressed for
        // 0.03-2.3 s until the next scan, 100-109 against 24 (game test 2026-12-13, OBS frames; cause found by the
        // swaps review). Suns and boxes are looked for every frame until it is in; the fogs (5-7 ms) once, when its sun is.
        if (now < day_watch_until && scan_stage < 0 && scanned && world_context.Get()) {
            Slow s3_("scan: day watch");
            // The Day set's objects are looked up by their learnt paths each frame and given the Day look before they
            // are in the world: the actor walk below finds them only once the level is fully in, and the white dawn is
            // over by then (game test 2026-12-18, #60: white from 0.2-0.6 s after "back to Day" for 0.3-0.9 s, over
            // 0.2 s BEFORE the walk found the sun; the published 1.1.1 has it too, 1 dawn in 3). dev: dn_dawn_pre 0
            if (day_watch_pre && day_next.on) {
                if (!pre.on || pre.label != day_next.label) { pre = day_next; force_write = true; }
                pre_at = now; pre_hold = true;
                // (no look-up by path here: it found nothing before the walk did and held the game thread 12-14 s a
                // call, game test 2026-12-18 on 6ae167e3: a path that does not resolve is not a hash look-up)
            }
            const int was = scan_added;
            scan_added = 0;
            ScanKindStep(0);
            const int suns_added = scan_added;
            ScanKindStep(1);
            // The Day set's fogs are looked for every frame too, not only with its sun: the level's actors come into the
            // world over several frames, and fogs that came before the sun showed the Day set's own bright sky under
            // the night's exposure until the sun was found (a guess from game test 2026-12-18, #60 on 0e32263a: one
            // dawn in six white at its first bright sample, 235 with 66% white, all logged values equal to a plain
            // dawn's). 5-7 ms a frame for the second or two of the watch. dev: dn_dawn_fogs 0
            int fogs_early = 0;
            if (day_watch_fogs && !suns_added) { const int b4 = scan_added; ScanKindStep(2); fogs_early = scan_added - b4; }
            if (fogs_early) Log("scan: day watch: " + std::to_string(fogs_early) + " fogs found apart from the sun");
            if (suns_added) {
                ScanKindStep(2); day_watch_until = now + 1.0;   // a second more for late boxes
                // The Day set is dressed the frame its sun is found: the look followed the shown set, which read Day
                // ~0.13 s and a frame later, and Corel's desert showed its day sun undressed till then, 105-112 against
                // 26 for 0.15-0.25 s (game test 2026-12-13, sw/ca1-3; cause found by the swaps review). The look block
                // below takes it this frame, with the outgoing set as `old`.
                if (day_next.on) { tod_target = day_next; day_next = TimeLook{}; day_taken_at = now; Log("time of day: the Day set's look taken with its sun"); }
                pre_hold = false;
            }
            // The weather's sky picture goes on the Day set's fogs the frame they are found: it waited for the next timed
            // scan, and a dressed dawn showed the Day set's own bright sky for the 1.5 to 3 s between (game test
            // 2026-12-18, Cactuar Rock III: 138 from `the Day set's look taken with its sun` to `sky texture ... on 245
            // fogs`, 218 with 30% white in one run). dev: dn_dawn_tex 0
            if (scan_added && day_watch_tex && !sky_texture.empty()) ApplySkyTexture();
            if (scan_added) { force_write = true; Log("scan: day watch: +" + std::to_string(scan_added) + (suns_added ? " (its sun)" : "")); }
            scan_added = was;
        }
        // For 4 s after the Day look is taken, everything is written again each frame. The look is taken with the Day
        // set's sun 0.6-0.8 s before its level shows (its sky volumes are found then), and the screen stood in full
        // day lighting for the 1.3-1.7 s after that, then went dark by itself (game test 2026-12-18, #60, 7341c80a with
        // dn_dawn_pre 0: 40 > 231 > 165 for 1.3 s > 58, the exposures right all the while). A guess to test: what was
        // sent to the sun before its component was in the world (its turn, its colour) did not take, and was not sent
        // again because it had not changed. dev: dn_dawn_resend 0
        if (dawn_resend && now - day_taken_at < 4.0 && scanned) force_write = true;
        if (now < swap_watch_until && scan_stage < 0 && scanned && world_context.Get()) {
            Slow s2_("scan: swap watch");
            const int was = scan_added;
            scan_added = 0;
            ScanKindStep(1);
            if (scan_added) { force_write = true; Log("scan: swap watch: +" + std::to_string(scan_added) + " post-process"); }
            scan_added = was;
        }
        try { Slow s_("director"); Director::Tick(now); } catch (...) { Log("director failed"); }
        { Slow s_("fog queue"); QueueNewFogs(); WorkFogQueue(); }
        if (puddle_meshes || !puddles.empty()) { Slow s_("puddles"); Puddles(now, dt); }
        {
            Slow s_("ground wet");
            GroundWet::SetPlace(Context::cur.location);   // town values in towns (ground_wet.hpp)
            GroundWet::Set(active ? float(std::clamp(ch[Wetness].cur, 0.0, 1.0)) : 0.f, false);   // the ground shader: dries slowly by itself
        }
        if (!active && owned.empty() && strikes.empty()) return;

        double flash = 0;
        {
            Slow s_("channels");
            // a sky object went away (area change): drop it and look for the new ones. Four times a second is soon
            // enough (the scan itself waits 2 s between looks); every object is checked before each use anyway.
            if (now - last_lost_check >= 0.25) {
                last_lost_check = now;
                bool lost = false;
                for (auto& s : suns) if (!s.c.Get()) { lost = true; break; }
                if (!lost) for (auto& f : fogs) if (!f.c.Get()) { lost = true; break; }
                if (lost && active) Scan();   // rate-limited inside
            }

            for (int i = 0; i < ChCount; ++i) {
                Channel& k = ch[i];
                if (k.cur == k.target) continue;
                const double step = k.rate * dt;
                k.cur = (std::abs(k.target - k.cur) <= step || k.rate <= 0) ? k.target : k.cur + (k.target > k.cur ? step : -step);
            }
        }
        if (pre.on && now - pre_at > 20) { pre = TimeLook{}; force_write = true; }   // a swap that never showed
        if (old.on && now - old_at > 6) { old = TimeLook{}; force_write = true; }   // the old set gone, or eased into the new
        if (const bool g = SwapGap(now); g != gap_on) { gap_on = g; force_write = true; }
        // the time of day eases to the look day/night asks for every 0.5 s, so light and sun move each frame
        if (tod_target.on || tod.on) {
            if (!tod_target.on) { tod = old = TimeLook{}; force_write = true; }
            else if (!tod.on || tod.label != tod_target.label) {
                if (tod.on && !tod.label.empty()) { old = tod; old_at = now; } else old = TimeLook{};
                tod = tod_target; tod_since = now; force_write = true;
                if (pre.label == tod.label) pre = TimeLook{};
                if (old.label == tod.label) old = TimeLook{};
            }
            else EaseLook(tod, tod_target, std::min(1.0, dt / 0.5));
        }
        // the outgoing set's look: held 2 s (its levels unloaded in ~1.5 s), then eased into the time of day's for what
        // stays loaded (an area box of a level that is not swapped)
        // (written each frame meanwhile: the write keys follow the time of day's look only)
        // (under the dawn's cap the outgoing look is held until its set is gone: eased, its sun turned away from the
        // moon's place and the screen stood at 8 for the 0.8 s before the set went; game test 2026-12-18 on 02b28127)
        if (old.on && now - old_at > old_hold && tod.on && !dawn_cap_was) { EaseLook(old, tod, std::min(1.0, dt / 0.7)); if (now - old_at < 6) force_write = true; }
        if (sky_dim != sky_dim_target) {
            const double step = sky_dim_rate * dt;
            sky_dim = std::abs(sky_dim_target - sky_dim) <= step || sky_dim_rate <= 0 ? sky_dim_target
                    : sky_dim + (sky_dim_target > sky_dim ? step : -step);
        }
        if (sky_swap_pending && sky_dim == sky_dim_target) {   // dim: change the picture once it has loaded, then rise
            if (sky_texture != sky_next) { sky_texture = sky_next; ApplySkyTexture(); }
            if (sky_texture.empty() || sky_texture_applied.Get()) {
                sky_swap_pending = false;
                sky_dim_target = 0;
                sky_dim_rate = SkyDip / sky_rise;
            }
        }
        if (!sky_texture.empty() && !sky_texture_applied.Get()) { Slow s_("sky texture"); ApplySkyTexture(); }   // waiting for the load
        { Slow s_("flash"); flash = strikes.empty() ? 0.0 : Flash(now) * std::clamp(ch[FlashGain].cur, 0.0, 1.0); }
        { Slow s_("write"); Write(flash); }
        if (dawn_trace && (now < day_watch_until + 6 || old.on)) {
            static double said = -1;
            if (now - said >= 0.1) {
                said = now;
                char b[512];
                std::snprintf(b, sizeof(b), "dawn trace: tod %s ev %+.2f sun x%.4f box %+.2f | old %s ev %+.2f sun x%.4f | old scale %.3f, exposure ch %+.2f",
                              tod.on ? Narrow(tod.label).c_str() : "-", tod.ev_add, tod.sun_mul, tod.box_ev_add,
                              old.on ? Narrow(old.label).c_str() : "-", old.ev_add, old.sun_mul, old_scale_written, ch[ExposureAdd].cur);
                std::string line = b;
                for (auto& p : pps) if (!p.local && p.a.Get()) if (const float* v = AtOff<float>(p.a.Get(), p.off_exposure)) {
                    std::snprintf(b, sizeof(b), " | pp %s own %.2f now %.2f", Narrow(p.level).c_str(), p.exposure, *v);
                    line += b;
                }
                for (auto& sn : suns) if (UObject* c = sn.c.Get()) {
                    float i = -1;
                    GetFloat(c, L"Intensity", i);
                    std::snprintf(b, sizeof(b), " | sun %s own %.1f now %.3f", Narrow(sn.level).c_str(), sn.base, i);
                    line += b;
                    const TimeLook* lk = LookAt(sn.level);
                    const float* rr = At<float>(c, L"RelativeRotation");
                    std::snprintf(b, sizeof(b), " look %s rot own %.1f/%.1f sent %.1f/%.1f is %.1f/%.1f%s vis %d", lk == &tod ? "tod" : lk == &old ? "old" : lk == &pre ? "pre" : "none",
                                  sn.rot[0], sn.rot[1], sn.w_rot[0] > 1e29 ? 0.0 : sn.w_rot[0], sn.w_rot[1] > 1e29 ? 0.0 : sn.w_rot[1], rr ? rr[0] : 0.f, rr ? rr[1] : 0.f,
                                  sn.moved ? " movable" : "", int(Call(c, L"IsVisible", {}).Bool()));
                    line += b;
                }
                {
                    int boxes = 0, born_after = 0, off = 0;
                    for (auto& p : pps) if (p.local && p.a.Get()) {
                        ++boxes; born_after += p.born > tod_swap_at;
                        if (const float* v = AtOff<float>(p.a.Get(), p.off_exposure)) off += std::abs(*v - p.exposure) < 0.01f;
                    }
                    box_over_at = -100;
                    const double over = BoxOverSky();
                    std::snprintf(b, sizeof(b), " | boxes %d, %d born after the swap, %d on their own value; the player's box %+.2f over the sky (%s) | fog queue %d of %d, new %d | sky picture %s",
                                  boxes, born_after, off, over, box_over_level.empty() ? "none" : Narrow(box_over_level).c_str(),
                                  int(fog_queue.size() - std::min(fog_next, fog_queue.size())), int(fog_queue.size()), int(fog_new.size()), sky_texture.empty() ? "own" : sky_texture.substr(sky_texture.rfind('/') + 1).c_str());
                    line += b;
                    std::snprintf(b, sizeof(b), " | the player's box own %.2f now %.2f%s", box_over_own, box_over_now, box_over_new ? " (born after the swap)" : "");
                    line += b;
                    // every volume the player stands in, sky or box: which of them rules the screen is the question
                    if (UObject* pawn = Pawn()) {
                        const R::Result at = Call(pawn, L"K2_GetActorLocation", {});
                        if (const uint8_t* v = at.Param(L"ReturnValue", 12)) {
                            float me[3]; std::memcpy(me, v, 12);
                            int said_in = 0;
                            for (auto& q : pps) {
                                UObject* a = q.a.Get();
                                if (!a) continue;
                                bool inside = !q.local && q.unbound;
                                if (!inside && q.bounds == 1 && (q.local || !q.unbound)) { inside = true; for (int k = 0; k < 3; ++k) if (me[k] < q.lo[k] || me[k] > q.hi[k]) inside = false; }
                                if (!inside || said_in++ >= 8) continue;
                                const float* now_v = AtOff<float>(a, q.off_exposure);
                                const TimeLook* lk = LookAt(q.level);
                                float pr = q.prio; GetFloat(a, L"Priority", pr);
                                std::snprintf(b, sizeof(b), " | in %s %s (%s, %s) own %.2f now %.2f prio %.1f born %+.2f s", q.local ? "box" : "sky", Narrow(a->GetName()).c_str(),
                                              Narrow(q.level).c_str(), lk == &tod ? "tod" : lk == &old ? "old" : lk == &pre ? "pre" : "none", q.exposure, now_v ? *now_v : 0.f, pr, q.born - day_taken_at);
                                line += b;
                            }
                        }
                    }
                    int shown_tod = 0, shown_old = 0;
                    for (auto& f : fogs) if (UObject* c = f.c.Get()) {
                        const TimeLook* lk = LookAt(f.level);
                        if (lk != &tod && lk != &old) continue;
                        int& n = lk == &tod ? shown_tod : shown_old;
                        if (!f.base_fog || n++ >= 1) continue;
                        const float* bias = AtOff<float>(c, f.off_bias);
                        const float* den = AtOff<float>(c, f.off_density);
                        const uint8_t* al = f.has_albedo ? AtOff<uint8_t>(c, f.off_albedo) : nullptr;
                        UObject** tex = ObjectField(c, L"Environment.Texture");
                        std::snprintf(b, sizeof(b), " | fog %s bias own %.2f now %.2f, density x%.3f, colour own %u/%u/%u now %u/%u/%u, picture %s, vis %d", lk == &tod ? "tod" : "old",
                                      f.bias, bias ? *bias : 0.f, den && f.density > 0 ? *den / f.density : 0.f, f.albedo[2], f.albedo[1], f.albedo[0],
                                      al ? al[2] : 0, al ? al[1] : 0, al ? al[0] : 0, tex && *tex ? Narrow((*tex)->GetName()).c_str() : "-", int(Call(c, L"IsVisible", {}).Bool()));
                        line += b;
                    }
                }
                Log(line);
            }
        }
        {
            Slow s_("sky extras");   // ground light, rare bolts, rainbows (sky_extras.hpp)
            SkyExtras::In in;
            in.now = now;
            in.flash = flash;
            in.camera = CameraManager();
            double best = -1;
            for (auto& s : suns) if (UObject* c = s.c.Get(); c && s.base > best) { best = s.base; in.sun = c; }
            in.sun_lux = std::max(best, 0.0) * ch[SunScale].cur * (tod.on ? tod.sun_mul : 1.0);
            in.sun_scale = ch[SunScale].cur;
            for (auto& o : owned) if ((o.key == "fx:rain1" || o.key == "fx:rain2") && o.stop_at < 0) in.raining = true;
            in.sheltered = sheltered;
            in.battle = Context::cur.battle;
            SkyExtras::Tick(in);
        }
        if (now - last_fog_refresh > 0.25 && FogRefreshDue()) { Slow s_("fog queue"); RefreshFogs(); }
        { Slow s_("volumes"); StepVolumes(now); }
        { Slow s_("reap"); ReapOwned(now); }
        { Slow s_("shelter"); Shelter(now); }

        if (clearing && AllNeutral() && strikes.empty() && !tod.on && !tod_target.on) {
            bool fading = false;
            for (auto& o : owned) if (o.stop_at >= 0 && !o.sound) fading = true;
            RestoreExact();
            (void)fading;
        }

        if (now - last_status > 0.5) {
            last_status = now;
            char buf[320];
            std::snprintf(buf, sizeof(buf), "%s; sun %.3f exposure %+.2f fog %.2f wet %.2f flash %.2f; sky %s; %zu effects/sounds, %zu strikes; %zu suns %zu pp %zu fogs; frames %llu",
                active ? (clearing ? "clearing" : "active") : "idle", ch[SunScale].cur, ch[ExposureAdd].cur, ch[FogScale].cur,
                ch[Wetness].cur, flash, sky_texture.empty() ? "own" : sky_texture.substr(sky_texture.rfind('.') + 1).c_str(),
                owned.size(), strikes.size(), suns.size(), pps.size(), fogs.size(), (unsigned long long)frames);
            std::lock_guard g(status_mutex);
            status_line = buf;
        }
    }
}

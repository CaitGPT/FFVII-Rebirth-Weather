// Day and night (issue 890; owner 2026-12-12: "the day night cycle has to stick to the same rules as weather - not
// enabled unless fast travel is enabled").
//
// The game has no clock: its time of day is which lighting levels are loaded (docs/DAYNIGHT-RESEARCH.md). Each open
// region's sky is an EndStreamingSwitchVolume in 0001-WORLD_SkySetting (Sky_Grass, Sky_Junon, Sky_Mount, ...) whose
// switch sets are its Morning, Sunset and Night skies; each area has its own volume for its lighting (1200_TimeSet,
// Kalm_TimeSet, ...). The story picks them by chapter progress through UEndWorldAPI::SwitchStreamingVolume. We keep a
// clock and switch the same volumes the same way, with the game's own sets:
//
//   * only while Context says free roam (fast travel available, no scene); the clock stops otherwise, and every volume
//     we changed goes back to its default at once (probe 3: "None" brings 1200-GRASA_TimeSet_Day back);
//   * only volumes whose default is loaded or ours: if the game has put a volume on another set (a story sky), that
//     volume is the game's until it is back on its default;
//   * the sky and the area lighting together (probe 3: a night sky over the day area lighting is a white frame);
//   * Preload, then SwitchToPreloaded once the new levels are in (probe 3: no hitch at the swap);
//   * where a region has no set for a time it keeps the nearest one it has (Night -> Sunset, Morning -> Day), and an
//     area with day lighting only (no volume: 1100-MIDGA) has no night: its region shows sunset then (probe 3: a night
//     sky over 1100-MIDGA's day lighting was white).
// The clock follows the game's own world time (it stops when the game pauses) and is kept in DayNight.txt.
#pragma once
#include "weather.hpp"
#include "director.hpp"
#include "photo_mode.hpp"
#include <Unreal/FMemory.hpp>
#include <algorithm>
#include <Unreal/Property/FArrayProperty.hpp>

#include <cmath>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace WeatherNative::DayNight
{
    using namespace R;
    enum Phase : int { Morning = 0, Day = 1, Sunset = 2, Night = 3 };
    inline const char* PhaseName(int p) { static const char* n[] = {"Morning", "Day", "Sunset", "Night"}; return p >= 0 && p < 4 ? n[p] : "-"; }
    inline const wchar_t* PhaseSuffix(int p) { static const wchar_t* n[] = {L"_Morning", L"_Day", L"_Sunset", L"_Night"}; return n[p]; }

    struct Settings
    {
        bool on = true;
        double day_minutes = 60;   // real minutes for 24 hours (owner 2026-12-12: about an hour)
        int hold = -1;             // a phase held ("Time now"), -1 = the clock
    };
    inline Settings settings;
    inline double hour = 9.0;      // the clock, 0..24
    inline bool clock_read = false;
    inline double free_since = -1;
    inline bool loading_seen = false;
    // The arrival's curtain: after a loading screen the camera stays black until the sets for the hour are in, then
    // fades in, so the change happens out of sight (owner's play 2026-12-13: the lighting changed about 5 s after each
    // load, plainly). Held at most curtain_max seconds.
    inline bool curtain_due = false;          // a loading screen was seen: the arrival is covered
    inline double curtain_since = -1;         // the camera held black since
    inline double curtain_max = 6.0;         // seconds after the loading screen
    inline double curtain_load_max = 20.0;   // and at most this long while the game has no player (dev: dn_curtain_load)
    inline bool curtain_spent = false;        // it reached that limit during this stretch with no player: not dropped again
    inline bool curtain_on = true;            // dev: dn_curtain 0/1
    // A trip moves the clock on: a loading screen entered from free roam (fast travel, a door to another map) adds
    // this many hours, behind the arrival's curtain (owner 2026-12-13). Setting travel_hours, 0 to 3.
    inline double travel_hours = 1.0;
    inline double free_seen_at = -1;          // free roam last seen
    // The curtain is the game's own fade filter (UEndMenuAPI::AddFadeFilter, the black the game fades through); the
    // engine's camera fade does nothing in this game (game test 2026-12-13).
    inline Ref menu_api;
    inline bool curtain_shown = false;
    inline int curtain_z = 0;                 // dev: dn_curtain_z
    inline UObject* MenuApi()
    {
        if (!menu_api.Get()) menu_api.Set(Find(STR("/Script/EndGame.Default__EndMenuAPI")));
        return menu_api.Get();
    }
    inline void CurtainBlack()
    {
        if (curtain_shown) return;
        UObject* api = MenuApi();
        UObject* ctx = Core::world_context.Get();
        if (!api || !ctx) return;
        const float black[4] = {0, 0, 0, 1};
        const Result r = Call(api, L"AddFadeFilter", {O(L"WorldContextObject", ctx), N(L"Name", L"WeatherArrival"), I(L"ZOrder", curtain_z),
            Struct(L"FromColor", black, 16), Struct(L"ToColor", black, 16), F(L"FadeTime", 0.0), B(L"bAutoDestroy", false), B(L"bPauseable", false)});
        curtain_shown = r.called;
    }
    inline void CurtainClear(double seconds)
    {
        if (!curtain_shown) return;
        curtain_shown = false;
        UObject* api = MenuApi();
        if (!api) return;
        const float clear[4] = {0, 0, 0, 0};
        if (seconds > 0)
            Call(api, L"ChangeFadeFilter", {N(L"Name", L"WeatherArrival"), Struct(L"ToColor", clear, 16), F(L"FadeTime", seconds), B(L"bAutoDestroy", true), B(L"bPauseable", false)});
        else Call(api, L"RemoveFadeFilter", {N(L"Name", L"WeatherArrival"), I(L"removeDelayFrame", 0)});
    }
    inline bool swap_cover_on = false;  // dev: dn_swap_cover (off: the owner does not want a black cover; it also came after the white, 2026-12-13)
    inline bool swap_cover_shown = false;
    inline double swap_cover_at = -1;
    inline void SwapCover(bool on, double seconds)
    {
        UObject* api = MenuApi();
        UObject* ctx = Core::world_context.Get();
        if (!api) return;
        const float black[4] = {0, 0, 0, 1}, clear[4] = {0, 0, 0, 0};
        if (on) {
            if (swap_cover_shown || !ctx) return;
            const Result r = Call(api, L"AddFadeFilter", {O(L"WorldContextObject", ctx), N(L"Name", L"WeatherSwap"), I(L"ZOrder", curtain_z),
                Struct(L"FromColor", black, 16), Struct(L"ToColor", black, 16), F(L"FadeTime", 0.0), B(L"bAutoDestroy", false), B(L"bPauseable", false)});
            swap_cover_shown = r.called;   // (a fade from clear to black never showed: game test 2026-12-13; black at once does, as the arrival curtain)
            Log(std::string("day/night: dawn swap under cover (") + (r.called ? "called" : r.why) + ", context " + NameOf(ctx) + ")");
        } else {
            if (!swap_cover_shown) return;
            swap_cover_shown = false;
            Call(api, L"ChangeFadeFilter", {N(L"Name", L"WeatherSwap"), Struct(L"ToColor", clear, 16), F(L"FadeTime", seconds), B(L"bAutoDestroy", true), B(L"bPauseable", false)});
        }
    }
    inline void CurtainUp(double now, const char* why)
    {
        if (curtain_since < 0) return;
        CurtainClear(0.6);
        Log(std::string("day/night: arrival shown after ") + std::to_string(now - curtain_since).substr(0, 4) + " s (" + why + ")");
        curtain_since = -1;
    }
    inline std::string day_only_area, held_by;   // the day-only level that holds back night now, for the status line   // when free roam began: a fast travel's arrival settles first (old sky still read)
    inline double no_sky_since = -1;
    inline double last_save = 0, last_tick = 0, last_world = -1, last_refresh = -100;
    inline std::string state = "not started", last_logged;


    // Labels whose levels are cut (research: the set names a level that is not in the game).
    inline bool Cut(const std::wstring& label) { return label == L"MountSky_Morning" || label == L"SouthSeaSky_Night"; }

    struct Vol
    {
        Ref actor;
        std::wstring label, base, def;          // VolumeLabel; NoneSwitchLabel without "_Day"; NoneSwitchLabel
        std::wstring day_label;                 // the day set when it is not the default ("None"): see TakePresent
        std::string name;                       // for the log
        bool sky = false;
        bool has[4]{};                          // a set for that phase (Day = the default, always)
        std::vector<std::set<std::wstring>> sets[4];   // each switch set's level packages (/Game/...): one per quality
        int ours = -1;                          // the phase we put it on (never Day), -1 = none
        int mine = -1;                          // the set of ours it was last seen showing: a swap of ours that does not
                                                // take leaves it there, and it is still ours (see the play loop)
        int pending = -1;                       // a phase preloaded, waiting to swap
        double pending_at = 0;
        bool day_with_swap = false;             // on its way back to Day for the region's swap, which waits until it shows
        bool game_owned = false;                // the game has it on another set
        double swapped_at = -1; int swapped_to = -1;   // our last SwitchToPreloaded, to see it take
        int refusals = 0; double rest_until = 0; int restore_tries = 0;   // a volume that does not take a switch (game test 2026-12-12: two in Corel)
    };
    inline std::vector<Vol> vols;
    // The set of ours a volume last showed, by name: a fast travel can drop an area volume and bring it back as a new
    // object, still on the set we had it on (tour 2026-12-14: 2200-TimeSet2 "on the game's Night set" on arriving in the
    // Corel desert from North Corel, "on the game's Sunset set" 3 s after arriving from Costa del Sol at 23:00)
    inline std::map<std::string, int> mine_by_name;
    inline bool sibling_follow = true;   // a sky on the same sets as the player's follows it (see the play loop); dev: dn_sibling
    inline void Mine(Vol& v, int set) { v.mine = set; if (set >= 0) mine_by_name[v.name] = set; else mine_by_name.erase(v.name); }
    inline Ref api, statics, vol_class;

    inline std::wstring NameText(const FName& n) { return n.ToString(); }

    inline void Save()
    {
        std::ofstream f(mod_dir / "DayNight.txt", std::ios::trunc);
        f << hour << "\n";
    }
    inline void Load()
    {
        clock_read = true;
        std::ifstream f(mod_dir / "DayNight.txt");
        double h;
        if (f >> h && h >= 0 && h < 24) { hour = h; Log("day/night: clock " + std::to_string(h) + " from DayNight.txt"); }
    }

    // A sky with no night of its own borrows another region's (owner 2026-12-13, Costa del Sol: "can another
    // region's night sky be reused?"). Sky_SouthSea keeps an entry SouthSeaSky_Night whose level was cut; its level
    // list is given the Grasslands sky's night levels, so the game's own switch loads a real night sky, moon, fog and
    // reflection there. Done once per volume actor; a new actor (a reload) is done again. dev: dn_borrow 1 = on
    // (from the next load). OFF: game test 2026-12-13 at Costa del Sol: the game loads the borrowed night, a real
    // moonlit night with stars, but the town's day-only light environments (2110-COSTT_TimeSet_Day) white the screen
    // out under the night's exposure, and with them hidden the sea is whiter still: the sea's brightness follows only
    // the exposure (not the reflection capture's brightness, the moon, the fog or screen reflections).
    inline bool borrow_on = false;
    inline std::vector<Ref> borrowed;   // weak: a new actor at a freed one's address is a new volume
    inline bool IsBorrowed(UObject* a) { for (auto& r : borrowed) if (r.Get() == a) return true; return false; }
    struct SetsView { uint8_t* base = nullptr; int esz = 0; int off_label = 0, off_levels = 0; };
    inline bool ViewSets(UObject* a, SetsView& out)
    {
        const Field f = Resolve(a, L"SwitchLevelSets");
        if (!f.ok() || !f.prop->IsA<FArrayProperty>()) return false;
        FProperty* inner = static_cast<FArrayProperty*>(f.prop)->GetInner();
        if (!inner || !inner->IsA<FStructProperty>()) return false;
        UStruct* st = static_cast<FStructProperty*>(inner)->GetStruct();
        FProperty* p_label = FindProperty(st, L"SwitchLabel");
        FProperty* p_levels = FindProperty(st, L"StreamingLevels");
        if (!p_label || !p_levels || !p_levels->IsA<FArrayProperty>()) return false;
        FProperty* soft = static_cast<FArrayProperty*>(p_levels)->GetInner();
        if (!soft || soft->GetElementSize() != 0x28) return false;
        out.base = reinterpret_cast<uint8_t*>(a) + f.container + f.prop->GetOffset_Internal();
        out.esz = inner->GetElementSize();
        out.off_label = p_label->GetOffset_Internal();
        out.off_levels = p_levels->GetOffset_Internal();
        return true;
    }
    struct LevelsArr { uint8_t* data; int32_t num, max; };
    inline LevelsArr* EntryLevels(const SetsView& sv, const std::wstring& label)
    {
        struct Arr { uint8_t* data; int32_t num, max; };
        const Arr sets = *reinterpret_cast<const Arr*>(sv.base);
        for (int32_t i = 0; i < sets.num && sets.data && i < 256; ++i) {
            uint8_t* e = sets.data + size_t(i) * sv.esz;
            if (NameText(*reinterpret_cast<const FName*>(e + sv.off_label)) == label) return reinterpret_cast<LevelsArr*>(e + sv.off_levels);
        }
        return nullptr;
    }
    inline std::string LevelList(const LevelsArr& l)
    {
        std::string out;
        for (int32_t j = 0; j < l.num && l.data && j < 64; ++j) out += " " + Narrow(NameText(*reinterpret_cast<const FName*>(l.data + size_t(j) * 0x28 + 0x10)));
        return out;
    }
    // the FSoftObjectPath's SubPathString (FString at +0x18) must be empty: it is the only heap part of an element
    inline bool NoSubPaths(const LevelsArr& l)
    {
        for (int32_t j = 0; j < l.num; ++j) if (*reinterpret_cast<void* const*>(l.data + size_t(j) * 0x28 + 0x18)) return false;
        return true;
    }
    inline void Borrow(UObject* sea, UObject* grass)
    {
        if (!borrow_on || !sea || !grass || IsBorrowed(sea)) return;
        std::erase_if(borrowed, [](Ref& r) { return !r.Get(); });
        borrowed.emplace_back(); borrowed.back().Set(sea);
        SetsView a, b;
        if (!ViewSets(sea, a) || !ViewSets(grass, b)) { Log("day/night: borrow: no sets"); return; }
        LevelsArr* to = EntryLevels(a, L"SouthSeaSky_Night");
        LevelsArr* from = EntryLevels(b, L"GrassSky_Night");
        if (!to || !from || from->num <= 0 || from->num > 16 || !from->data) { Log("day/night: borrow: no night entries"); return; }
        Log("day/night: borrow: SouthSeaSky_Night had" + LevelList(*to) + "; GrassSky_Night has" + LevelList(*from));
        if (!NoSubPaths(*from) || !NoSubPaths(*to)) { Log("day/night: borrow: sub-paths, left alone"); return; }
        auto* data = static_cast<uint8_t*>(FMemory::Malloc(size_t(from->num) * 0x28, 8));
        if (!data) return;
        std::memcpy(data, from->data, size_t(from->num) * 0x28);
        uint8_t* old = to->data;
        to->data = data; to->num = from->num; to->max = from->num;
        if (old) FMemory::Free(old);
        Log("day/night: borrow: Sky_SouthSea's night now the Grasslands sky's night");
    }

    // A volume whose default is a flashback's lighting (…_Before_…_Day) and that carries a present-day day set with
    // another time beside it: the present base (Mt. Nibel: 2660-NIBLM_TimeSet_Day and _Sunset). Day/night runs only
    // while fast travel is available, never in the flashback.
    inline bool PresentBase(UObject* a, std::wstring& out)
    {
        SetsView sv;
        if (!ViewSets(a, sv)) return false;
        struct Arr { uint8_t* data; int32_t num, max; };
        const Arr sets = *reinterpret_cast<const Arr*>(sv.base);
        std::set<std::wstring> labels;
        for (int32_t i = 0; i < sets.num && sets.data && i < 64; ++i)
            labels.insert(NameText(*reinterpret_cast<const FName*>(sets.data + size_t(i) * sv.esz + sv.off_label)));
        for (auto& l : labels) {
            if (l.find(L"_Before_") != std::wstring::npos || l.size() < 5 || l.compare(l.size() - 4, 4, L"_Day") != 0) continue;
            const std::wstring base = l.substr(0, l.size() - 4);
            for (const wchar_t* t : {L"_Morning", L"_Sunset", L"_Night"})
                if (labels.count(base + t) && !Cut(base + t)) { out = base; return true; }
        }
        return false;
    }

    // One volume from its reflected fields: the label, the default and the sets named <base>_Morning/_Sunset/_Night.
    inline bool ReadVol(UObject* a, Vol& v, const std::wstring* present = nullptr)
    {
        auto* label = At<FName>(a, L"VolumeLabel");
        auto* none = At<FName>(a, L"NoneSwitchLabel");
        bool disabled = false;
        GetBool(a, L"bDisabled", disabled);
        if (!label || !none || disabled) return false;
        v.label = NameText(*label);
        v.def = NameText(*none);
        if (v.def.size() < 5 || v.def.compare(v.def.size() - 4, 4, L"_Day") != 0) return false;   // no day default
        v.base = v.def.substr(0, v.def.size() - 4);
        std::wstring found;
        if (!present && v.def.find(L"_Before_") != std::wstring::npos && PresentBase(a, found)) present = &found;   // the flashback's default
        if (present) { v.base = *present; v.day_label = *present + L"_Day"; }
        v.sky = v.label.rfind(L"Sky_", 0) == 0;
        v.name = Narrow(v.label);
        v.actor.Set(a);
        const Field f = Resolve(a, L"SwitchLevelSets");
        if (!f.ok() || !f.prop->IsA<FArrayProperty>()) return false;
        FProperty* inner = static_cast<FArrayProperty*>(f.prop)->GetInner();
        if (!inner || !inner->IsA<FStructProperty>()) return false;
        UStruct* st = static_cast<FStructProperty*>(inner)->GetStruct();
        FProperty* p_label = FindProperty(st, L"SwitchLabel");
        FProperty* p_levels = FindProperty(st, L"StreamingLevels");
        if (!p_label || !p_levels || !p_levels->IsA<FArrayProperty>()) return false;
        FProperty* soft = static_cast<FArrayProperty*>(p_levels)->GetInner();
        // TSoftObjectPtr<UWorld>: FWeakObjectPtr (8), int32 tag (+pad), then FSoftObjectPath {FName AssetPathName, ...}
        if (!soft || soft->GetElementSize() != 0x28) return false;
        struct Arr { uint8_t* data; int32_t num, max; };
        const Arr sets = *reinterpret_cast<const Arr*>(reinterpret_cast<uint8_t*>(a) + f.container + f.prop->GetOffset_Internal());
        const int esz = inner->GetElementSize();
        for (int32_t i = 0; i < sets.num && sets.data && i < 256; ++i) {
            const uint8_t* e = sets.data + size_t(i) * esz;
            const std::wstring sl = NameText(*reinterpret_cast<const FName*>(e + p_label->GetOffset_Internal()));
            int phase = -1;
            for (int ph : {Morning, Sunset, Night}) if (sl == v.base + PhaseSuffix(ph)) phase = ph;
            if (phase < 0 || (Cut(sl) && !IsBorrowed(a))) continue;
            const Arr lv = *reinterpret_cast<const Arr*>(e + p_levels->GetOffset_Internal());
            std::set<std::wstring> one;
            for (int32_t j = 0; j < lv.num && lv.data && j < 64; ++j) {
                std::wstring path = NameText(*reinterpret_cast<const FName*>(lv.data + size_t(j) * 0x28 + 0x10));
                if (const size_t dot = path.find(L'.'); dot != std::wstring::npos) path.resize(dot);
                if (!path.empty() && path != L"None") one.insert(path);
            }
            if (!one.empty()) { v.sets[phase].push_back(std::move(one)); v.has[phase] = true; }
        }
        v.has[Day] = true;
        return true;
    }

    struct RawArr { UObject** data; int32_t num, max; };

    // Every managed volume in the world now. Our state carries over by actor; a volume that is gone takes it along
    // (its level was unloaded, or a save was loaded: the game's own default comes back with it).
    inline void Refresh(UObject* world_context)
    {
        if (!statics.Get()) statics.Set(Find(STR("/Script/Engine.Default__GameplayStatics")));
        if (!vol_class.Get()) vol_class.Set(Find(STR("/Script/EndGame.EndStreamingSwitchVolume")));
        if (!statics.Get() || !vol_class.Get() || !world_context) return;
        const Result r = Call(statics.Get(), L"GetAllActorsOfClass", {O(L"WorldContextObject", world_context), O(L"ActorClass", vol_class.Get())});
        const uint8_t* p = r.called ? r.Param(L"OutActors", 16) : nullptr;
        if (!p) return;
        RawArr a;
        std::memcpy(&a, p, sizeof(a));
        std::vector<Vol> next;
        if (borrow_on) {
            UObject *sea = nullptr, *grass = nullptr;
            for (int32_t i = 0; i < a.num && a.data && i < 512; ++i) {
                UObject* actor = a.data[i];
                auto* label = actor ? At<FName>(actor, L"VolumeLabel") : nullptr;
                if (!label) continue;
                const std::wstring l = NameText(*label);
                if (l == L"Sky_SouthSea") sea = actor; else if (l == L"Sky_Grass") grass = actor;
            }
            Borrow(sea, grass);
        }
        for (int32_t i = 0; i < a.num && a.data && i < 512; ++i) {
            UObject* actor = a.data[i];
            if (!actor) continue;
            Vol v;
            std::wstring present;
            for (auto& old : vols) if (old.actor.Get() == actor && !old.day_label.empty()) present = old.base;
            if (!ReadVol(actor, v, present.empty() ? nullptr : &present)) continue;
            for (auto& old : vols) if (old.actor.Get() == actor) { v.ours = old.ours; v.mine = old.mine; v.pending = old.pending; v.pending_at = old.pending_at; v.game_owned = old.game_owned; v.swapped_at = old.swapped_at; v.swapped_to = old.swapped_to; v.refusals = old.refusals; v.rest_until = old.rest_until; v.restore_tries = old.restore_tries; }
            if (v.mine < 0 && !v.sky) if (auto it = mine_by_name.find(v.name); it != mine_by_name.end()) v.mine = it->second;
            next.push_back(std::move(v));
        }
        if (a.data) FMemory::Free(a.data);
        if (next.size() != vols.size()) {
            std::string list;
            for (auto& v : next) {
                list += v.name + "(";
                for (int ph : {Morning, Sunset, Night}) if (v.has[ph]) list += PhaseName(ph)[0];
                list += ") ";
            }
            Log("day/night: " + std::to_string(next.size()) + " volumes: " + list);
        }
        vols.swap(next);
    }

    // The packages of the world's visible streaming levels (and those loaded, for a preload).
    inline bool EndsWith(const std::wstring& s, const wchar_t* t) { const size_t n = wcslen(t); return s.size() >= n && s.compare(s.size() - n, n, t) == 0; }
    // the area folder of a level package: /Game/Level/Game/Field/<1230-MYTHM>/...
    inline std::wstring AreaOf(const std::wstring& pkg)
    {
        const size_t f = pkg.find(L"/Field/");
        if (f == std::wstring::npos) return {};
        const size_t b = f + 7, e = pkg.find(L'/', b);
        return pkg.substr(b, e == std::wstring::npos ? std::wstring::npos : e - b);
    }
    // `day_levels`: visible area lighting levels that have a day version only (…_TimeSet_Day), and their levels
    inline std::map<UObject*, std::string> day_level_objs;
    inline void Levels(UObject* pawn, std::set<std::wstring>& visible, std::set<std::wstring>& loaded, std::set<std::wstring>* day_levels = nullptr)
    {
        UObject* level = pawn ? pawn->GetOuterPrivate() : nullptr;
        UObject* world = level ? level->GetOuterPrivate() : nullptr;
        if (!world) return;
        auto* arr = At<RawArr>(world, L"StreamingLevels");
        if (!arr) return;
        static std::map<UObject*, std::pair<Ref, std::wstring>> names;   // a streaming level's package, asked once
        if (day_levels) day_level_objs.clear();
        std::set<std::wstring> wanted, night_areas;
        for (auto& v : vols) for (auto& ph : v.sets) for (auto& one : ph) wanted.insert(one.begin(), one.end());
        for (auto& v : vols) if (!v.sky) for (auto& one : v.sets[Night]) for (auto& l : one) night_areas.insert(AreaOf(l));
        for (int32_t i = 0; i < arr->num && arr->data && i < 2048; ++i) {
            UObject* s = arr->data[i];
            if (!s) continue;
            auto it = names.find(s);
            if (it == names.end() || !it->second.first.Get()) {
                const Result r = Call(s, L"GetWorldAssetPackageFName", {});
                std::wstring n;
                if (r.called && r.ret && r.ret->GetElementSize() == int(sizeof(FName)))
                    n = reinterpret_cast<const FName*>(r.params.data() + r.ret->GetOffset_Internal())->ToString();
                it = names.insert_or_assign(s, std::make_pair(Ref(s), n)).first;
            }
            const std::wstring& n = it->second.second;
            // an area lighting level (any time of day) of an area no night set covers: its boxes hold night back.
            // Read in every phase, so the choice is made before night goes in (its day version only shows at night).
            if (day_levels && n.find(L"_TimeSet") != std::wstring::npos && n.find(L"/0000-COMON/") == std::wstring::npos) {
                const std::wstring area = AreaOf(n);
                if (!area.empty() && !night_areas.count(area) && Call(s, L"IsLevelVisible", {}).Bool()) {
                    day_levels->insert(n);
                    if (UObject* lv = Call(s, L"GetLoadedLevel", {}).Object()) day_level_objs[lv] = Narrow(n.substr(n.rfind(L'/') + 1));
                }
            }
            if (!wanted.count(n)) continue;
            if (Call(s, L"IsLevelLoaded", {}).Bool()) loaded.insert(n);
            if (Call(s, L"IsLevelVisible", {}).Bool()) visible.insert(n);
        }
        if (names.size() > 4096) names.clear();
    }

    // Whether every level of one of a phase's sets is in `have` (a set may share levels with the default: the swamp's
    // Sunset set, game test 2026-12-12, so one visible level is not enough).
    inline bool AnySetIn(const Vol& v, int ph, const std::set<std::wstring>& have)
    {
        for (auto& one : v.sets[ph]) {
            bool all = !one.empty();
            for (auto& p : one) if (!have.count(p)) { all = false; break; }
            if (all) return true;
        }
        return false;
    }
    // The phase a volume shows: the set whose levels are all visible, else its default.
    inline int Current(const Vol& v, const std::set<std::wstring>& visible)
    {
        for (int ph : {Morning, Sunset, Night}) if (AnySetIn(v, ph, visible)) return ph;
        return Day;
    }
    inline bool Loaded(const Vol& v, int ph, const std::set<std::wstring>& loaded) { return ph == Day || AnySetIn(v, ph, loaded); }

    // ---- the set a volume shows ----
    // Not reflected: the volume keeps it as an FName in its native part (game test 2026-12-12, Steam 1.005: +0x37C,
    // 0 = the default; +0x374 holds the set last asked for, preloaded or shown). A preloaded set's levels read as
    // visible, so the levels cannot tell. The offset is found at run time, never taken from a table: on our first
    // swap from a volume's default, the one word that was 0 before the preload, still 0 after it, and holds the new
    // label after the swap. Until then a volume shows what we put it on, or a set whose levels are all visible.
    inline int shown_off = -1;
    // and the set last asked for (game test: +0x374 on Steam 1.005), found on the same swap: 0 before the preload, the
    // new label after it. A volume the player is not in (a region left by fast travel) keeps showing its set until the
    // player is back in it, then takes the one asked for (game test 2026-12-12: the Grasslands sky came back in day).
    inline int asked_off = -1;
    struct Calib { Ref actor; uint32_t label = 0; int stage = 0, lo = 0, hi = 0; double at = 0; std::vector<uint32_t> before, mid; };
    inline Calib calib;
    inline uint32_t Word(UObject* a, int off) { uint32_t w; std::memcpy(&w, reinterpret_cast<uint8_t*>(a) + off, 4); return w; }
    inline uint32_t LabelIndex(const Vol& v, int ph)
    {
        if (ph == Day && v.day_label.empty()) return 0;
        const FName n((ph == Day ? v.day_label : v.base + PhaseSuffix(ph)).c_str(), FNAME_Find);
        return n.GetComparisonIndex();
    }
    inline void NativeRange(UObject* a, int& lo, int& hi)
    {
        UStruct* cls = static_cast<UStruct*>(a->GetClassPrivate());
        lo = 0;
        for (FProperty* p : cls->ForEachPropertyInChain()) lo = std::max(lo, p->GetOffset_Internal() + p->GetElementSize() * std::max(1, int(p->GetArrayDim())));
        lo = (lo + 3) & ~3;
        hi = cls->GetPropertiesSize() & ~3;
    }
    inline std::vector<uint32_t> Words(UObject* a, int lo, int hi)
    {
        std::vector<uint32_t> w;
        for (int o = lo; o + 4 <= hi; o += 4) w.push_back(Word(a, o));
        return w;
    }
    // the set we asked for is recorded (a volume the player is not in takes it when the player is next there)
    inline bool AskedIs(const Vol& v, int ph)
    {
        UObject* a = v.actor.Get();
        return asked_off >= 0 && a && Word(a, asked_off) == LabelIndex(v, ph);
    }
    // our request for the default is recorded: the volume takes it now, or once the player is back in it
    inline bool AskedDefault(const Vol& v)
    {
        UObject* a = v.actor.Get();
        return asked_off >= 0 && a && Word(a, asked_off) == LabelIndex(v, Day);
    }
    constexpr int Other = -2;   // a set that is none of the volume's times (a story sky): the game's
    inline int Shown(const Vol& v, const std::set<std::wstring>& visible)
    {
        UObject* a = v.actor.Get();
        if (shown_off >= 0 && a) {
            const uint32_t idx = Word(a, shown_off);
            if (idx == LabelIndex(v, Day)) return Day;
            for (int ph : {Morning, Sunset, Night}) if (v.has[ph] && idx == LabelIndex(v, ph)) return ph;
            return Other;
        }
        if (v.pending == Day) return Now() - v.pending_at > 3 ? Day : (v.ours >= 0 ? v.ours : Day);
        if (v.ours >= 0) return v.ours;
        if (v.pending >= 0) return Day;   // our preload's levels read as visible: we only preload from what we know
        return Current(v, visible);
    }
    // the label of the set a volume shows, and all its labels, for the log
    inline std::string ShownLabel(const Vol& v)
    {
        UObject* a = v.actor.Get();
        SetsView sv;
        if (!a || shown_off < 0 || !ViewSets(a, sv)) return "?";
        const uint32_t idx = Word(a, shown_off);
        struct Arr { uint8_t* data; int32_t num, max; };
        const Arr sets = *reinterpret_cast<const Arr*>(sv.base);
        std::string out = idx == 0 ? "None" : "?", all;
        for (int32_t i = 0; i < sets.num && sets.data && i < 64; ++i) {
            const FName& n = *reinterpret_cast<const FName*>(sets.data + size_t(i) * sv.esz + sv.off_label);
            all += " " + Narrow(NameText(n));
            if (n.GetComparisonIndex() == idx) out = Narrow(NameText(n));
        }
        return out + " (of" + all + ")";
    }
    // A volume whose default is a story's lighting can carry the present day's sets beside it, under another base:
    // Mt. Nibel's 2660_TimeSet defaults to the flashback's NIBLM_Before_TimeSet_Day (with its Morning and Night), and
    // the present-day game puts it on 2660-NIBLM_TimeSet_Day, with a 2660-NIBLM_TimeSet_Sunset beside it (game test
    // 2026-12-13, Nibel Port). Such a volume is cycled on the present base: its day is the set the game chose, not the
    // default. Only when the set the game shows ends in _Day and another time of that base exists; otherwise the
    // volume stays the game's (Other).
    // Before the shown set's offset is known (no swap yet this run), a _Day set whose levels are all visible.
    inline bool TakePresent(Vol& v, const std::set<std::wstring>& visible)
    {
        UObject* a = v.actor.Get();
        SetsView sv;
        if (!a || !ViewSets(a, sv)) return false;
        const uint32_t idx = shown_off >= 0 ? Word(a, shown_off) : 0;
        if (shown_off >= 0 && idx == 0) return false;
        struct Arr { uint8_t* data; int32_t num, max; };
        const Arr sets = *reinterpret_cast<const Arr*>(sv.base);
        std::wstring shown;
        std::set<std::wstring> labels;
        for (int32_t i = 0; i < sets.num && sets.data && i < 64; ++i) {
            const uint8_t* e = sets.data + size_t(i) * sv.esz;
            const FName& n = *reinterpret_cast<const FName*>(e + sv.off_label);
            const std::wstring l = NameText(n);
            labels.insert(l);
            if (shown_off >= 0) { if (n.GetComparisonIndex() == idx) shown = l; continue; }
            if (!shown.empty() || !EndsWith(l, L"_Day") || l == v.def) continue;
            const LevelsArr& lv = *reinterpret_cast<const LevelsArr*>(e + sv.off_levels);
            bool all = lv.num > 0 && lv.data;
            for (int32_t j = 0; all && j < lv.num && j < 64; ++j) {
                std::wstring path = NameText(*reinterpret_cast<const FName*>(lv.data + size_t(j) * 0x28 + 0x10));
                if (const size_t dot = path.find(L'.'); dot != std::wstring::npos) path.resize(dot);
                if (!visible.count(path)) all = false;
            }
            if (all) shown = l;
        }
        if (!EndsWith(shown, L"_Day") || shown == v.day_label) return false;
        const std::wstring base = shown.substr(0, shown.size() - 4);
        bool other_time = false;
        for (int ph : {Morning, Sunset, Night}) if (labels.count(base + PhaseSuffix(ph)) && !Cut(base + PhaseSuffix(ph))) other_time = true;
        if (!other_time) return false;
        Vol nv;
        if (!ReadVol(a, nv, &base)) return false;
        Log("day/night: " + v.name + " is on the present day's " + Narrow(shown) + ": cycled on " + Narrow(base) + "_*");
        v = std::move(nv);
        return true;
    }
    // Called around our own Preload and SwitchToPreloaded of a volume that showed its default.
    inline void CalibPreload(const Vol& v, int target)
    {
        if (shown_off >= 0 || calib.stage != 0 || v.ours >= 0) return;
        UObject* a = v.actor.Get();
        if (!a) return;
        NativeRange(a, calib.lo, calib.hi);
        if (calib.hi <= calib.lo || calib.hi - calib.lo > 0x200) { calib.stage = 9; Log("day/night: no native range to read the shown set from"); return; }
        calib.actor.Set(a); calib.label = LabelIndex(v, target); calib.before = Words(a, calib.lo, calib.hi); calib.stage = 1;
    }
    inline void CalibSwap(const Vol& v)
    {
        UObject* a = v.actor.Get();
        if (calib.stage != 1 || !a || !calib.actor.Same(a)) return;
        calib.mid = Words(a, calib.lo, calib.hi); calib.stage = 2; calib.at = Now();
    }
    inline void CalibCheck()
    {
        if (calib.stage != 2 || Now() - calib.at < 0.4) return;
        UObject* a = calib.actor.Get();
        if (!a) { calib = {}; return; }
        const std::vector<uint32_t> after = Words(a, calib.lo, calib.hi);
        std::vector<int> hits, asked;
        for (size_t i = 0; i < after.size() && i < calib.before.size() && i < calib.mid.size(); ++i) {
            if (calib.before[i] == 0 && calib.mid[i] == 0 && after[i] == calib.label && calib.label != 0) hits.push_back(calib.lo + int(i) * 4);
            if (calib.before[i] == 0 && calib.mid[i] == calib.label && after[i] == calib.label && calib.label != 0) asked.push_back(calib.lo + int(i) * 4);
        }
        if (asked.size() == 1) asked_off = asked[0];
        char b[160];
        if (hits.size() == 1) {
            shown_off = hits[0];
            std::snprintf(b, sizeof(b), "day/night: a volume keeps the set it shows at +0x%X, the set asked for at +0x%X (found on the first swap)", shown_off, asked_off >= 0 ? asked_off : 0);
            calib.stage = 3;
        } else {
            std::snprintf(b, sizeof(b), "day/night: %zu words matched the shown set (need 1): trying again on the next swap", hits.size());
            calib = {};
        }
        Log(b);
    }

    // UEndWorldAPI::SwitchStreamingVolume(VolumeLabel, SwitchLabel, Type): 0 Simple, 1 Seamless, 2 Preload, 3 SwitchToPreloaded
    inline bool Switch(const Vol& v, int ph, int type)
    {
        if (!api.Get()) api.Set(Find(STR("/Script/EndGame.Default__EndWorldAPI")));
        if (!api.Get()) return false;
        const std::wstring set = ph == Day ? (v.day_label.empty() ? std::wstring(L"None") : v.day_label) : v.base + PhaseSuffix(ph);
        const Result r = Call(api.Get(), L"SwitchStreamingVolume", {N(L"VolumeLabel", v.label.c_str()), N(L"SwitchLabel", set.c_str()), Byte(L"SwitchType", type)});
        return r.called;
    }

    // Everything we changed back to the game's own, now.
    // Called every 0.5 s while the cycle is held. A volume counts as back only once it shows its default: a switch
    // asked during a fast travel's loading did not take (game test 2026-12-12, the Grasslands sky stayed on Night).
    // So it is asked again, 5 s apart, three times; in a scene only once, so a story switch that comes after ours
    // is never undone. A volume on a set that is neither ours nor its default is the game's: left as it is.
    inline void Restore(const std::string& why, const std::set<std::wstring>& visible, double now)
    {
        SwapCover(false, 0.2); swap_cover_at = -1;
        int n = 0;
        const int tries = Context::cur.scene ? 1 : 3;
        for (auto& v : vols) {
            if (v.ours < 0 && v.pending < 0) continue;
            const int cur = Shown(v, visible);
            const bool asked = v.pending == Day && v.restore_tries > 0;
            // (the set of ours last seen showing counts too: the loading screen's switch from Night to Sunset does not
            // always take, and the volume, still on Night, was then forgotten where it stood)
            const bool still_ours = v.ours >= 0 ? (cur == v.ours || (v.mine >= 0 && cur == v.mine)) : false;
            if (!asked) {
                if (still_ours || v.pending >= 0) { Switch(v, Day, 1); ++n; }
                if (!still_ours) { v.ours = -1; Mine(v, -1); v.pending = -1; v.restore_tries = 0; continue; }
                v.pending = Day; v.pending_at = now; v.restore_tries = 1;
                continue;
            }
            if (cur == Day || !still_ours || AskedDefault(v)) { v.ours = -1; Mine(v, -1); v.pending = -1; v.restore_tries = 0; continue; }
            if (now - v.pending_at < 5) continue;
            if (v.restore_tries >= tries) {
                Log("day/night: " + v.name + " did not go back to its default; left to the game");
                v.ours = -1; v.pending = -1; v.restore_tries = 0; continue;
            }
            Switch(v, Day, 1); v.pending_at = now; ++v.restore_tries;
            Log("day/night: " + v.name + " asked again to go back to its default");
        }
        if (n) { Log("day/night: " + std::to_string(n) + " volumes back to the game's own (" + why + ")"); Save(); }
    }

    // ---- the gradual cycle (owner 2026-12-12: "morning becomes afternoon becomes evening becomes night becomes dawn
    // ... gradually just like in real life") ----
    // The game has four lighting sets, not a clock. Each phase has a stretch of the day where its set shows as the game
    // made it (its hold). Between two holds the set on screen moves toward the next set's look: the sun's strength,
    // colour temperature and direction, the exposure and the sky's brightness. The rest of a set's look (its grade,
    // baked light and sky light) no value can blend (game test 2026-12-12), so the next set swaps in at the start of
    // its own hold, when the screen is as close to it as those values bring it; or, for an `early` transition, at the
    // start of the blend, dressed as the set before.
    inline const double HoldStart[4] = {6.0, 10.5, 18.0, 21.5};
    inline const double HoldEnd[4] = {7.0, 14.5, 18.75, 3.5};
    inline double Ahead(double from, double to) { return std::fmod(to - from + 48.0, 24.0); }
    inline double HoldMid(int p) { return std::fmod(HoldStart[p] + Ahead(HoldStart[p], HoldEnd[p]) / 2, 24.0); }
    struct Plan { int a = Day, b = Day; double u = 0; };
    inline Plan PlanAt(double h, const bool present[4])
    {
        int list[4], n = 0;
        for (int p = 0; p < 4; ++p) if (present[p]) list[n++] = p;
        Plan r;
        if (n == 0) return r;
        if (n == 1) { r.a = r.b = list[0]; return r; }
        // the phase whose stretch (its hold start to the next present phase's) holds the hour
        for (int i = 0; i < n; ++i) {
            const int x = list[i], y = list[(i + 1) % n];
            const double into = Ahead(HoldStart[x], h), len = Ahead(HoldStart[x], HoldStart[y]);
            if (into >= len) continue;
            const double hold = Ahead(HoldStart[x], HoldEnd[x]);
            r.a = x; r.b = y;
            if (into > hold && len > hold) { const double t = (into - hold) / (len - hold); r.u = t * t * (3 - 2 * t); }
            return r;
        }
        return r;
    }

    // A set's look: the values the blend moves. Read from the set on screen (the scan's record of the game's own
    // values) once seen; before that from the sky data (research section 2; Steam 1.005 Low read in game 2026-12-12).
    struct Look { double lux = 0, temp = 0, ev = 0, bias = 0, pitch = 0, yaw = 0; };   // temp 0 = none (6500 K)
    inline std::map<std::wstring, Look> seen;
    inline const std::map<std::wstring, Look>& Table()
    {
        static const std::map<std::wstring, Look> t = {
            {L"GrassSky_Morning", {70000, 3800, -13.5, 13, -26, 273}},
            {L"GrassSky_Day", {70000, 5000, -13.7, 14, -35, 232}},
            {L"GrassSky_Sunset", {25000, 3000, -12.0, 12, -20, 5}},
            {L"GrassSky_Night", {0.5, 5000, 1.0, 1, -42.1, 210.8}},
            {L"JunonSky_Day", {70000, 5000, -13.7, 14, -35, 232}},
            {L"JunonSky_Sunset", {25000, 3000, -12.0, 12, -20, 5}},
            {L"MountSky_Day", {120000, 4400, -14.0, 15, -40, 270}},
            {L"MountSky_Sunset", {40000, 3400, -12.5, 13.5, -25, 179}},
            {L"MountSky_Night", {0.5, 5200, 1.0, 1, -35, 34}},
            {L"SouthSeaSky_Morning", {90000, 4300, -13.3, 13, -30, 273}},
            {L"SouthSeaSky_Day", {100000, 0, -13.5, 15, -39, 310}},
            {L"SouthSeaSky_Sunset", {60000, 3200, -13.3, 13, -15, 168}},
        };
        return t;
    }
    // Exposure and sky for the end of a blend (set on screen x -> the next set y), in stops added to x's own. The
    // sky data's exposure works only between two day sets: each set's baked light (no value reaches it) is most of
    // its look, so x dressed in y's exposure is far off where their baked light differs (game test 2026-12-12: the
    // sunset set at night exposure burned white; the night set at morning exposure stayed dark). Those ends are
    // matched on screen instead (mean brightness of the frame and of the sky against y's own); NaN = from the data.
    inline double dusk_swap_add = 0.5;   // dev: dn_dusk_add
    // off: filled on the old area boxes, the region's dip went 15 -> 19 (0.7) but a flash fading over 0.6 s came with it,
    // more often the more was filled (none of 4 swaps at 0, 1 of 4 at 0.7, 2 of 2 at 1.0, to 182; OBS frames 2026-12-13)
    inline double night_gap_ev = 0.0;    // dev: dn_gap (Core::swap_gap_ev)
    inline double ev_end[4][4], sky_end[4][4];   // sky_end: the sky picture's stops on screen (exposure + sky)
    inline double lux_end[4][4];                 // the sun at the end, lux (the night set has almost no sky light:
                                                 // a full morning sun on it threw black shadows, game test 2026-12-12)
    inline double box_end[4][4];                 // the area exposure boxes' exposure at the end, stops (nan: see TimeFor)
    inline double fog_end[4][4][3];              // the fog colour at the end, x the set's own (1 = as it is)
    inline double sun_end[4][4][3];              // the sun's colour at the end, x its own
    inline bool ends_set = [] {
        for (auto& r : fog_end) for (auto& c : r) for (double& x : c) x = 1.0;
        for (auto& r : sun_end) for (auto& c : r) for (double& x : c) x = 1.0;
        for (auto& r : ev_end) for (double& x : r) x = std::nan("");
        for (auto& r : sky_end) for (double& x : r) x = std::nan("");
        for (auto& r : lux_end) for (double& x : r) x = std::nan("");
        for (auto& r : box_end) for (double& x : r) x = std::nan("");
        // matched on screen at Bill's Ranch, Steam 1.005 Low (game test 2026-12-12)
        // Afternoon into sunset: the day set's sun strong, low and deep orange lights the ground as the sunset set's
        // does (its own exposure boxes keep the brightness); dusk into night: the sunset set darker, with a blue moon
        // where the night set's stands (game test 2026-12-12, Bill's Ranch: frames side by side with the next set)
        lux_end[Day][Sunset] = 100000;
        ev_end[Day][Sunset] = 0.7;   // the data's +1.7 overexposed Junon, where no area box holds the exposure
        sky_end[Day][Sunset] = 0.7;  // the sky as bright as the scene: the data's -2 made Junon's sky a flat grey band
        auto sun = [](int x, int y, double r, double g, double b) { sun_end[x][y][0] = r; sun_end[x][y][1] = g; sun_end[x][y][2] = b; };
        sun(Day, Sunset, 1.0, 110 / 255.0, 45 / 255.0);
        box_end[Day][Sunset] = -0.35;   // the ranch's boxes, screen mean 88 at the end against the sunset set's 77 (-0.3: 79; game test 2026-12-13)
        ev_end[Sunset][Night] = -3.2; sky_end[Sunset][Night] = -6.0; lux_end[Sunset][Night] = 30000;
        sun(Sunset, Night, 80 / 255.0, 130 / 255.0, 1.0);
        sun(Day, Night, 80 / 255.0, 130 / 255.0, 1.0);   // the stand-in moon on the day set at dawn (Corel desert went orange at the swap)
        ev_end[Morning][Night] = -2.3; sky_end[Morning][Night] = -3.5; lux_end[Morning][Night] = 0.5;
        ev_end[Day][Night] = -2.3; sky_end[Day][Night] = -3.5; lux_end[Day][Night] = 0.5;   // dawn where there is no morning set
        auto fog = [](int x, int y, double r, double g, double b) { fog_end[x][y][0] = r; fog_end[x][y][1] = g; fog_end[x][y][2] = b; };
        fog(Day, Sunset, 1.12, 0.9, 0.72);   // stronger turned Junon's bright sky pink
        fog(Sunset, Night, 0.45, 0.75, 1.15);
        return true;
    }();
    // Transitions whose next set swaps in at the start of the blend, dressed as the set before, rather than at its
    // end: the night set has almost no sky light, so a dawn sun on it threw black shadows (game test 2026-12-12);
    // the morning set dressed as night has the sky light to take the sun as it rises.
    inline bool early[4][4] = {};
    inline bool early_set = [] { early[Night][Morning] = true; early[Night][Day] = true; return true; }();
    // A night the region has no set for has no night moon: the stand-in is a share of the shown set's own sun, so each
    // dressed night is its own set's look times one constant (Costa del Sol port, game test 2026-12-13: an absolute
    // 5,000 lux with +2 stops of exposure left the sea at 105 against the dock's 35; 1.2 of the sunset set's sun with
    // no trim gave sea 47, dock 25 and moon shadows)
    inline double moon_share[4] = {1.2, 2.0, 1.2, 1.2};   // by the set shown; dev: dn_mshare "<phase> <share>"
    inline double dressed_dawn_ev = -2.6, dressed_dawn_sky = -4.8;   // the day set dressed as night; dev: dn_ddawn "<ev> <sky>"
    // and by sky: Nibel's day set is a stop brighter under it (Nibel Port 39 against the night's 26; -1: 27; game test
    // 2026-12-13); dev: dn_dtrim "<sky> <ev>"
    inline std::map<std::string, double> dawn_trim = {{"Sky_Nibel", -1.0}};
    // The day set's end against the sunset set, by sky: stops added to the afternoon's last look. Junon's sunset set
    // swapped in a step brighter than the day set dressed for it at every open Junon spot (tour 2026-12-14: 64 to 81,
    // 77 to 99, 111 to 129, 123 to 143, 109 to 126; about 0.5 stops on screen at the median). A first value from
    // those numbers: to be matched in the game. dev: dn_etrim "<sky> <ev>"
    inline std::map<std::string, double> dusk_end_trim = {{"Sky_Junon", 0.5}};
    // A night's trim by the place the game names (Context location), where one sky's regions differ: Gongaga's
    // village under its jungle took little of the moon (14 at midnight against Costa del Sol port's 25, game test
    // 2026-12-13). Eased, as the location changes while walking. dev: dn_ptrim "<location> <ev>"
    inline std::map<std::string, double> place_trim = {{"2400-GONGA", 1.0}, {"1300-JUNOA", 2.5}};
    // ... on the area's exposure boxes only, not the sky's exposure, which also carries the one sea drawn everywhere:
    // Junon's +2.5 made its sea glow white at night (tower: far sea 149 against the sky's 50; on the boxes only 70
    // against 25, while Under Junon, inside its boxes, kept 129 of its 132; game test 2026-12-14). dev: dn_pboxes 0
    inline bool place_boxes_only = true;
    inline double place_eased = 0;
    inline double PlaceTrim()
    {
        auto it = place_trim.find(Context::cur.location);
        const double want = it == place_trim.end() ? 0.0 : it->second;
        place_eased += std::clamp(want - place_eased, -0.1, 0.1);
        return place_eased;
    }
    inline double virtual_moon = 1e9;   // lux, a cap; dev: dn_moon
    inline double virtual_lift = 2.0;    // stops added to a night on a dressed set (Cosmo Canyon 14 -> 32, the ranch's real night; game test 2026-12-13); dev: dn_vlift
    // The lift by the place the game names: it was set in Cosmo Canyon's village (2510-CSMOC), which stands in shade.
    // The same hold covers the whole region (one day-only level, CSMOA_TimeSet_Around_Day), and on its open ground the
    // lifted night read as day: 30 of 32 spots at 43 to 121, a median of 77, #233 at 107 against a noon of 106, the
    // village 29 (tour 2026-12-14, P38). Two stops less is about half on screen: a median near 41. First cut, not seen
    // in the game. Eased, as the location changes while walking. dev: dn_hlift "<location> <stops>" (-9 forgets it)
    inline std::map<std::string, double> held_lift_place = {{"2500-CSMOA", 0.0}};
    inline double held_lift_eased = -100;
    inline double HeldLift()
    {
        auto it = held_lift_place.find(Context::cur.location);
        const double want = it == held_lift_place.end() ? virtual_lift : it->second;
        if (held_lift_eased < -50) held_lift_eased = want;
        held_lift_eased += std::clamp(want - held_lift_eased, -0.1, 0.1);
        return held_lift_eased;
    }
    inline double night_lift = 0.7;   // stops; dev: dn_wx (1.5 at Bill's Ranch made a storm night as light as a clear one; the owner wants weather nights darker, 2026-12-13)
    inline bool blend_on = true;   // dev: "dn_blend 0" swaps sets at their hold starts with no blend (the stepped cycle)
    inline std::wstring SetLabel(const Vol& sky, int ph) { return ph == Day ? (sky.day_label.empty() ? sky.def : sky.day_label) : sky.base + PhaseSuffix(ph); }
    inline bool LookOf(const Vol& sky, int ph, Look& out)
    {
        const std::wstring l = SetLabel(sky, ph);
        if (auto it = seen.find(l); it != seen.end()) { out = it->second; return true; }
        if (auto it = Table().find(l); it != Table().end()) { out = it->second; return true; }
        // a phase the region has no set for (its night is the sunset set dressed as night): the grasslands' values
        // stand in for the sun's direction and colour temperature
        if (!sky.has[ph]) if (auto it = Table().find(std::wstring(L"GrassSky") + PhaseSuffix(ph)); it != Table().end()) { out = it->second; return true; }
        return false;
    }
    // The set a volume shows for a phase: its own, the sunset set for a night it has no set for, else its default
    // Sets left out: an area's own set that is a scene's lighting, not a time of day (dev: dn_skip "<volume> <phase>")
    // Gongaga's morning set (Sky_SouthSea) is a white haze: 117 against the day set's 66 at the village, where the
    // exposure does not reach (the village's own post-process holds it); 90 on the day set dressed as morning
    // Kalm's own morning set is a dark early dawn: 7 am in the plaza at a mean of 29 against 55 on its day set under
    // the Grasslands' morning sky (game test 2026-12-13)
    // Nibel's night set is left out: present-day Nibel's areas have day and sunset sets only, and under the real night set
    // they kept their day lighting, 15 stops too bright (Nibel Port 79 at 22:30; the sunset set dressed as night: 26,
    // game test 2026-12-13)
    inline std::set<std::pair<std::string, int>> skipped = {{"Kalm_TimeSet", 0}, {"Sky_SouthSea", 0}, {"Sky_Nibel", 3}};
    // Sets brighter than the region's day by much (measured against the day set at the same spot, game test
    // 2026-12-13): Junon's sunset set 143 against its day's 110, hazy white. And nights on a dressed set darker or
    // lighter than the ranch's real night (32): Costa del Sol 15 (Junon is 32 as it is).
    // Stops added while that set's time is the hour's, eased with the blend (dev: dn_trim "<volume> <phase> <ev>")
    // (Junon's sunset was still brighter than its noon at every open spot of the tour, 2026-12-14: 100-141 against
    // 85-119, about half a stop: -0.7 is now -1.2. With the day set's end +0.5 above, the afternoon ends where noon
    // stands. First values from the tour's numbers, to be matched in the game.)
    inline std::map<std::pair<std::string, int>, double> trim = {{{"Sky_Junon", 2}, -1.2}, {{"Sky_Nibel", 3}, 0.7}};
    inline bool night_sky_held = false;   // inside a day-only lighting box: the sky's night set stays out (see below)
    // The mountain sky's night set is left out over Corel (North Corel, the old mine): it is right for Cosmo Canyon,
    // whose areas have night sets, but at Corel what stays on day lighting stood 15 stops too bright under its
    // exposure (+1 against the day's -14). Tour 2026-12-14, the only three spots it ran at: the Suspension Bridge
    // pure white (255) from the frame of the swap to the 03:30 swap back, North Corel 71-77 all night against 38 at
    // 05:00, the Old South Corel Mine in daylight (120) behind the camera. The rest of Corel has the sunset set
    // dressed as night (13-40 at 40 spots), and so does this part now. dev: dn_mount_night 1 gives the night set back.
    inline bool corel_in_play = false;    // a Corel area volume is loaded (set each frame)
    inline bool mount_night_own = false;
    inline bool CorelArea(const std::string& n) { return n.rfind("2200-TimeSet", 0) == 0 || n.rfind("2360_TimeSet", 0) == 0; }
    inline bool Has(const Vol& v, int ph)
    {
        if (ph == Night && v.sky && v.name == "Sky_Mount" && corel_in_play && !mount_night_own) return false;
        return v.has[ph] && !skipped.count({v.name, ph}) && !(ph == Night && v.sky && night_sky_held);
    }
    // An area's set is the same kind of light as the sky's. Under the sky's real night set an area with no night set
    // goes to its default, as on the game's own nights: on its sunset set the far land and the swamp burned white under
    // the night's exposure, 14 stops above the day's (owner's play 2026-12-13, Grasslands and the Midgar outskirts:
    // the mountains first, then the screen). Under a sky dressed as night (its sunset set: Corel, Costa del Sol, Junon,
    // a held night) an area shows its sunset set, never its own night set: Corel's night sets under the sunset sky were
    // pitch black, the Dustbowl's white, and crossing their bounds flipped the screen between them.
    inline double night_sky = 0;          // dev: stops on the sky alone at night (dn_nsky)
    inline bool sky_real_night = false;   // the sky's own night set is the night (set each frame)
    // And a morning: where the sky's morning set is left out (the South Sea's), its areas stay on their day sets too.
    // On their morning sets under the day sky they stepped at 10:30, when they alone went back to Day: the Training Gym
    // 77 to 49 in one sample, Twilight Hill 88 to 64, The Borderland 102 to 119, and the morning stood brighter than
    // noon (85 against 48; tour 2026-12-14). dev: dn_area_morning 1 gives the areas their morning sets back.
    inline bool sky_morning_out = false;  // the sky has a morning set that is left out (set each frame)
    inline bool area_morning_own = false;   // (on, the desert's mornings are near black to 10:30 once its areas are no longer left on the game's sets: game test 2026-12-16, Cactuar Rock III 10-22 against 1.1.0's 105-129)
    inline int SetFor(const Vol& v, int ph)
    {
        if (ph == Morning && !v.sky && sky_morning_out && !area_morning_own) return Day;
        if (ph != Night) return Has(v, ph) ? ph : Day;
        if (v.sky) return Has(v, Night) ? Night : Has(v, Sunset) ? Sunset : Day;
        if (sky_real_night) return Has(v, Night) ? Night : Day;
        return Has(v, Sunset) ? Sunset : Day;
    }
    inline double Wrap180(double d) { return std::fmod(std::fmod(d + 180.0, 360.0) + 360.0, 360.0) - 180.0; }
    inline Look Mix(const Look& x, const Look& y, double u)
    {
        Look m;
        m.lux = std::exp(std::log(std::max(x.lux, 1e-3)) * (1 - u) + std::log(std::max(y.lux, 1e-3)) * u);
        const double tx = x.temp > 0 ? x.temp : 6500, ty = y.temp > 0 ? y.temp : 6500;
        m.temp = (x.temp > 0 || y.temp > 0) ? tx + (ty - tx) * u : 0;
        m.ev = x.ev + (y.ev - x.ev) * u;
        m.bias = x.bias + (y.bias - x.bias) * u;
        m.pitch = x.pitch + (y.pitch - x.pitch) * u;
        m.yaw = x.yaw + Wrap180(y.yaw - x.yaw) * u;
        return m;
    }
    inline std::string look_line;
    // The look for the hour laid on the set the sky shows (`shown`); off when that set's values are not known.
    inline Core::TimeLook TimeFor(const Vol& sky, int shown, const Plan& plan)
    {
        Core::TimeLook t;
        const std::wstring label = SetLabel(sky, shown);
        if (!seen.count(label)) {
            const Core::SetVals v = Core::SetValues(L"WORLD_" + label);
            if (v.sun && v.pp && v.fog) {
                seen[label] = Look{v.lux, v.temp, v.ev, v.bias, v.pitch, v.yaw};
                char b[200];
                std::snprintf(b, sizeof(b), "day/night: %s read: sun %.1f lux %.0f K at %.1f/%.1f, exposure %.2f, sky %.2f",
                              Narrow(label).c_str(), v.lux, v.temp, v.pitch, v.yaw, v.ev, v.bias);
                Log(b);
            }
        }
        Look own, la, lb;
        if (!LookOf(sky, shown, own) || !LookOf(sky, plan.a, la) || !LookOf(sky, plan.b, lb) || own.lux <= 0) { look_line = "look: values unknown"; return t; }
        // A morning left out keeps the day set's exposure: a set's exposure belongs to its own post-process (the
        // South Sea's morning set is 7.3 stops under its day set's, which turned the sky's exposure -7.3 on the day
        // set at 6 am, game test 2026-12-13); the sun's light, colour and direction still come from the morning's
        for (auto [ph, l] : {std::pair<int, Look*>{plan.a, &la}, {plan.b, &lb}})
            if (ph == Morning && SetFor(sky, Morning) == Day) if (Look d; LookOf(sky, Day, d)) { l->ev = d.ev; l->bias = d.bias; }
        const Look L = blend_on ? Mix(la, lb, plan.u) : la;
        t.on = true;
        t.label = L"WORLD_" + label;
        t.sun_mul = L.lux / own.lux;
        const double own_t = own.temp > 0 ? own.temp : 6500;
        t.temp = (L.temp > 0 && std::abs(L.temp - own_t) > 1) ? L.temp : 0;
        t.pitch_add = L.pitch - own.pitch;
        t.yaw_add = Wrap180(L.yaw - own.yaw);
        t.ev_add = L.ev - own.ev;
        t.bias_add = L.bias - own.bias;
        // a matched end: the share of the blend done on this set, from its own look (shown = a) or from b's when the
        // swap is late (shown = the set before a)
        // (shown = b when the swap is early: b dressed as a, easing to its own look)
        // A morning left out (Kalm, Gongaga) is the day set dressed as morning: the day set stands in for it, so the
        // dawn eases on it from the night's dressing to the morning's look (taken as neither end, it held the night's
        // light all through the dawn and jumped to the morning's at 6 am: a mean of 35 to 90, game test 2026-12-13)
        const auto as = [&](int ph) { return shown == ph || (ph == Morning && shown == Day && SetFor(sky, Morning) == Day); };
        const bool is_a = as(plan.a), is_b = !is_a && as(plan.b);
        const int x = shown, y = is_a ? plan.b : plan.a;
        double w = is_a ? (blend_on ? plan.u : 0) : is_b ? 1.0 - plan.u : 1.0;
        // Dawn straight into the day set (no morning set: Cosmo Canyon, Nibel): the light rises early, as a sunrise
        // does, not evenly in stops (game test 2026-12-13, Cosmo Canyon: 7 am at 1/500 of the day's sun, a mean of 33
        // against the ranch's 99)
        // (only there: where the day set stands in for a morning left out, the South Sea's, the dawn is the 2.5 hours to
        // 6:00, not the 7 to 10:30, and the squared share left 12% of the night at 5:00: the Corel coast went from night
        // to full daylight in one game hour, 27 at 03:30, 59 at 04:24, 126 at 05:00 against a noon of 113; tour
        // 2026-12-14, eight spots. Evenly, as on a morning set: 35% at 5:00.)
        if (x == Day && y == Night && plan.b == Day) w = w * w;
        if (!std::isnan(lux_end[x][y]) && own.lux > 0) {
            // A night the region has no set for: the stand-in moon, a share of the set's own sun (see moon_share); on the
            // day set at dawn a share of the sunset set's, whose look the night is (Nibel's day sun is 3 times its
            // sunset's, the South Sea's 1.7: its dawn swap went 26 to 41 on the day set's own, game test 2026-12-13)
            double base = own.lux;
            if (x == Day) if (Look ss; LookOf(sky, Sunset, ss) && ss.lux > 0) base = ss.lux;
            const double end = (y == Night && !Has(sky, Night)) ? std::min(moon_share[x] * base, virtual_moon) : lux_end[x][y];
            const double a0 = std::log(own.lux), a1 = std::log(std::max(end, 1e-3));
            t.sun_mul = std::exp(a0 + (a1 - a0) * w) / own.lux;
        }
        // The day set dressed as night where the region has no night set (the dawn swap): its own ends, matched to the
        // sunset set's night (Costa del Sol port, game test 2026-12-13: the shared -2.3/-3.5 with the stand-in moon
        // went from a dock of 25 to 61 at the swap; -2.6/-4.8 and the blue moon: within 1-3 of the night at Costa del Sol, Gongaga, the Dustbowl)
        double ev_e = ev_end[x][y], sky_e = sky_end[x][y];
        // where the night set swaps in, the dusk's end meets it: -3.2 left the ranch at 18 against the night set's 26,
        // -2.7 went 23 to 26 (OBS frames, 2026-12-13). Regions with no night set keep theirs (their nights are tuned).
        if (x == Sunset && y == Night && Has(sky, Night) && !std::isnan(ev_e)) ev_e += dusk_swap_add;
        if (x == Day && y == Sunset)
            if (auto it = dusk_end_trim.find(sky.name); it != dusk_end_trim.end()) {
                if (!std::isnan(ev_e)) ev_e += it->second;
                if (!std::isnan(sky_e)) sky_e += it->second;
            }
        if (x == Day && y == Night && !Has(sky, Night)) {
            auto it = dawn_trim.find(sky.name);
            const double d = it == dawn_trim.end() ? 0.0 : it->second;
            ev_e = dressed_dawn_ev + d; sky_e = dressed_dawn_sky + d;
        }
        if (!std::isnan(ev_e)) {
            // A night held back by day-only lighting (the sunset set dressed as night all night) is lifted, as the real
            // night set is brighter than a dressed one (game test 2026-12-13: Cosmo Canyon 14 against the ranch's 32;
            // a region with no night set at all takes its own trim instead: Junon was 73 with the lift, 32 without)
            // (on the day set a stop less: Cosmo Canyon's dawn swap at 3:30 went 31 to 49 with the full lift, 31 to 31.5
            // with one stop; game test 2026-12-13)
            const double held = HeldLift();
            const double lift = y == Night && sky.has[Night] && night_sky_held ? (x == Day ? std::max(0.0, held - 1.0) : held) : 0.0;
            t.ev_add = (ev_e + lift) * w;
            if (!std::isnan(sky_e)) t.bias_add = sky_e * w - t.ev_add;
        }
        // The area's exposure boxes: the next day set brings boxes of its own, whose values are not known here;
        // moving these with the sky's exposure made the ranch too bright at the end of the day (game test 2026-12-12).
        // A night set has none, so on the way to night they follow the sky's, or the inside of one goes black.
        // (the pair being blended decides, not the plan: a late swap to sunset counted as "on the way to night" and lifted
        // the ranch's boxes +0.7 stops for the seconds before it, game test 2026-12-13)
        // box_end: a matched end for the boxes of their own, where one is set
        t.box_ev_add = !std::isnan(box_end[x][y]) ? box_end[x][y] * w : (y == Night && x != Night) ? t.ev_add : 0.0;
        // Clouds take the moonlight, the night set's only direct light: rain or a storm at night was near black
        // (game test 2026-12-12, Bill's Ranch: a mean of 10/19/26 against the clear night's 22/32/36; the weather's
        // own exposure cut was little of it). The exposure rises by the share of moonlight the weather takes.
        {
            const double night = (x == Night ? 1.0 - w : 0.0) + (y == Night ? w : 0.0);
            // only on a real night: a night dressed from the sunset set keeps its sky and air, and the lift made a rainy
            // Cosmo Canyon night brighter than a clear one (owner's play 2026-12-13); weather nights are darker than clear
            t.night_lift = Has(sky, Night) ? night_lift * night : 0.0;
        }
        {
            auto T = [&](int ph) { auto it = trim.find({sky.name, ph}); return it == trim.end() ? 0.0 : it->second; };
            // a night's trim with the night's own share (a dawn's is shaped), the others with the hour's
            const double night = (x == Night ? 1.0 - w : 0.0) + (y == Night ? w : 0.0);
            const double tp = PlaceTrim();
            const double tn = T(Night) + (place_boxes_only ? 0.0 : tp);
            const double add = (plan.a == Night ? 0.0 : T(plan.a) * (1.0 - plan.u)) + (plan.b == Night ? 0.0 : T(plan.b) * plan.u) + tn * night;
            t.ev_add += add;   // the sky with it (its brightness is exposure + bias) ...
            t.bias_add -= tn * night;   // ... but a night's lift is for the ground: lifted, Costa del Sol's sunset sky glowed at midnight
            t.bias_add += night_sky * night;   // dev: the sky alone at night (dn_nsky)
            if (place_boxes_only) t.box_ev_add += tp * night;   // the place's trim on its boxes only: the sky's exposure carries the one sea
            t.box_ev_add += add;   // and the area boxes, which hold the exposure where they stand (Gongaga: -1.5 on the sky alone moved nothing)
        }
        // Colour: this game's post-process ignores the engine's colour grading (scene tint, white balance, gain: game
        // test 2026-12-12) and there is no sky light; the fog colour, which colours the sky, is what moves.
        for (int i = 0; i < 3; ++i) t.tint[i] = 1.0 + (fog_end[x][y][i] - 1.0) * w;
        for (int i = 0; i < 3; ++i) t.sun_rgb[i] = 1.0 + (sun_end[x][y][i] - 1.0) * w;
        char b[400];
        std::snprintf(b, sizeof(b), "look %s>%s %.2f on %s: sun x%.3g %.0f K %+.1f/%+.1f deg, exposure %+.2f (boxes %+.2f), sky %+.2f, fog x%.2f %.2f %.2f, sun colour x%.2f %.2f %.2f",
                      PhaseName(plan.a), PhaseName(plan.b), plan.u, PhaseName(shown), t.sun_mul, t.temp, t.pitch_add, t.yaw_add, t.ev_add, t.box_ev_add, t.bias_add, t.tint[0], t.tint[1], t.tint[2], t.sun_rgb[0], t.sun_rgb[1], t.sun_rgb[2]);
        look_line = b;
        return t;
    }

    // ---- day-only lighting boxes ----
    // An area lighting level with a day version only (the Mythril Mine's by the Abandoned Dock, the swamp's) stays in
    // at night and brings post-process boxes with day exposure. Inside one, a night sky burns the screen white (game
    // test 2026-12-12, the dock); at Bill's Ranch, outside them, the same levels look right at night. So night gives
    // way to sunset while the player is inside such a box, and comes back 20 s after leaving it.
    struct Box { float lo[3], hi[3]; std::string level; };
    inline std::vector<Box> day_boxes;
    inline double day_boxes_at = -100, night_held_until = 0;
    inline Ref ppv_class;
    inline void ReadDayBoxes(UObject* ctx)
    {
        day_boxes.clear();
        if (day_level_objs.empty()) return;
        if (!ppv_class.Get()) ppv_class.Set(Find(STR("/Script/Engine.PostProcessVolume")));
        if (!statics.Get() || !ppv_class.Get() || !ctx) return;
        const Result r = Call(statics.Get(), L"GetAllActorsOfClass", {O(L"WorldContextObject", ctx), O(L"ActorClass", ppv_class.Get())});
        const uint8_t* p = r.called ? r.Param(L"OutActors", 16) : nullptr;
        if (!p) return;
        RawArr a;
        std::memcpy(&a, p, sizeof(a));
        for (int32_t i = 0; i < a.num && a.data && i < 1024; ++i) {
            UObject* actor = a.data[i];
            if (!actor) continue;
            auto lv = day_level_objs.find(actor->GetOuterPrivate());
            if (lv == day_level_objs.end()) continue;
            const Result b = Call(actor, L"GetActorBounds", {B(L"bOnlyCollidingComponents", false)});
            const uint8_t* o = b.Param(L"Origin", 12);
            const uint8_t* e = b.Param(L"BoxExtent", 12);
            if (!o || !e) continue;
            float of[3], ef[3];
            std::memcpy(of, o, 12); std::memcpy(ef, e, 12);
            Box x;
            for (int k = 0; k < 3; ++k) { x.lo[k] = of[k] - ef[k]; x.hi[k] = of[k] + ef[k]; }
            x.level = lv->second;
            day_boxes.push_back(x);
        }
    }
    // Two sky volumes can share one family's sets: Sky_Mount and Sky_Nibel both run MountSky_* (game test 2026-12-13,
    // Nibel Port: we switched Sky_Mount while the player stood in Sky_Nibel, and the sky stayed on day). The one whose
    // bounds hold the player, the smallest if several do; asked twice a second.
    inline Ref inner_sky; inline double inner_at = -100;
    inline Vol* InnermostSky(const std::vector<Vol*>& family, UObject* pawn, double now)
    {
        if (now - inner_at < 0.5) for (Vol* v : family) if (v->actor.Get() && v->actor.Same(inner_sky.Get())) return v;
        inner_at = now;
        Vol* best = family[0];
        float at[3];
        const Result p = pawn ? Call(pawn, L"K2_GetActorLocation", {}) : Result{};
        if (!p.called || !p.ret || p.ret->GetElementSize() != 12) { inner_sky.Set(best->actor.Get()); return best; }
        std::memcpy(at, p.params.data() + p.ret->GetOffset_Internal(), 12);
        double best_size = -1;
        for (Vol* v : family) {
            UObject* a = v->actor.Get();
            if (!a) continue;
            const Result r = Call(a, L"GetActorBounds", {B(L"bOnlyCollidingComponents", false), B(L"bIncludeFromChildActors", false)});
            const uint8_t* o = r.called ? r.Param(L"Origin", 12) : nullptr;
            const uint8_t* e = r.called ? r.Param(L"BoxExtent", 12) : nullptr;
            if (!o || !e) continue;
            float c[3], x[3];
            std::memcpy(c, o, 12); std::memcpy(x, e, 12);
            bool in = true;
            for (int i = 0; i < 3; ++i) if (at[i] < c[i] - x[i] || at[i] > c[i] + x[i]) in = false;
            const double size = double(x[0]) * x[1];
            if (in && (best_size < 0 || size < best_size)) { best = v; best_size = size; }
        }
        if (!inner_sky.Same(best->actor.Get())) Log("day/night: the player is in " + best->name + " (of " + std::to_string(family.size()) + " skies on " + Narrow(best->base) + "_*)");
        inner_sky.Set(best->actor.Get());
        return best;
    }
    // the day-only level whose box the player is in, or empty
    inline std::string InDayBox(UObject* pawn)
    {
        if (day_boxes.empty() || !pawn) return {};
        const Result r = Call(pawn, L"K2_GetActorLocation", {});
        if (!r.called || !r.ret || r.ret->GetElementSize() != 12) return {};
        float at[3];
        std::memcpy(at, r.params.data() + r.ret->GetOffset_Internal(), 12);
        for (auto& x : day_boxes)
            if (at[0] >= x.lo[0] && at[0] <= x.hi[0] && at[1] >= x.lo[1] && at[1] <= x.hi[1] && at[2] >= x.lo[2] && at[2] <= x.hi[2]) return x.level;
        return {};
    }

    // An area lighting level with no night set keeps its precomputed light environment (its day indirect light) under
    // a real night set, and the night's exposure, about 14 stops above the day's, burns it white: the swamp's mist seen
    // from Bill's Ranch, the far land's mountains (game test 2026-12-13: 130 against 34 with it hidden). At a real
    // night these environments are hidden for the volumes on another set; an area level the game runs (no volume of
    // ours) keeps its own, so the land always has one (all hidden, it falls back to a flat, lit look: 137).
    inline Ref env_class;
    inline std::vector<Ref> envs_hidden;
    inline double envs_at = -100;
    inline bool env_shade_on = true;   // dev: dn_envs
    // How long a region's swap waits for an area's preloaded set (the sky's: 20 s). An area set that never read as
    // loaded held the whole swap for the full 20 s at four Grasslands spots, with the day and sunset skies loaded
    // together meanwhile (tour 2026-12-15, #8 #139 #144 #152; elsewhere the sets are in within 0.4 to 3 s). The swap
    // then went on without it and nothing was refused. dev: dn_area_wait
    inline double area_wait = 6.0;
    // (0.5 s, from 2.5: under the exposure held for this wait the night set showed near black for the whole of it at
    // two of five Grasslands spots, lows of 5 and 7 for 2.4 s; at 1.0 s 0.8 s of it, at 0.5 s 0.3 s and none, with no
    // purple and no white at about 4 samples a second; tour 2026-12-16, Bill's Ranch and #139)
    inline bool trace_on = false;      // dev: dn_trace 1 (what each volume in play reads, logged when it changes)
    inline double env_wait = 0.5;      // dev: dn_env_wait (s after a swap to night before they are hidden)
    inline std::wstring env_keep;      // dev: dn_env_keep <part of a level's name>: its environments are not hidden
    // dev: dn_env_hide <part of a level's name>: its environments are hidden too. Game probe 2026-12-15, Mako Pipe
    // Junction at 23:00 (98, flat and bright): the eight hidden are the mine's, the swamp's and the far land's, showing
    // them again changed nothing (98 to 100), and Kalm's own night set's three stay shown over the open land.
    inline std::wstring env_hide;
    inline bool night_hold_on = true;  // dev: dn_night_hold (the exposure held for that wait; Core::HoldExposure)
    inline void ShowEnvs()
    {
        for (auto& r : envs_hidden) if (UObject* c = r.Get()) Call(c, L"SetVisibility", {B(L"bNewVisibility", true), B(L"bPropagateToChildren", false)});
        if (!envs_hidden.empty()) Log("day/night: " + std::to_string(envs_hidden.size()) + " day light environments shown again");
        envs_hidden.clear();
    }
    inline void ShadeEnvs(UObject* ctx, const std::set<std::wstring>& packages, double now, double period)
    {
        if (packages.empty() || !env_shade_on) { ShowEnvs(); return; }
        if (now - envs_at < period && !envs_hidden.empty()) return;   // at once when night begins, then every period
        envs_at = now;
        if (!env_class.Get()) env_class.Set(Find(STR("/Script/Engine.PrecomputedLightEnvironmentActor")));
        if (!statics.Get() || !env_class.Get() || !ctx) return;
        const Result r = Call(statics.Get(), L"GetAllActorsOfClass", {O(L"WorldContextObject", ctx), O(L"ActorClass", env_class.Get())});
        const uint8_t* p = r.called ? r.Param(L"OutActors", 16) : nullptr;
        if (!p) return;
        RawArr a;
        std::memcpy(&a, p, sizeof(a));
        struct E { UObject* comp; bool mine, far_land; std::wstring level; };
        std::vector<E> found;
        for (int32_t i = 0; i < a.num && a.data && i < 256; ++i) {
            UObject* actor = a.data[i];
            if (!actor) continue;
            UObject** comp = At<UObject*>(actor, L"PrecomputedLightEnvironmentComponent");
            if (!comp || !*comp) continue;
            const std::wstring full = actor->GetFullName();
            bool mine = false;
            for (auto& pkg : packages) if (full.find(pkg + L".") != std::wstring::npos) { mine = true; break; }
            // (its level, for the log: "... /Game/.../1200_TimeSet_Far_Sunset.1200_TimeSet_Far_Sunset:PersistentLevel...")
            std::wstring level = full.substr(0, full.find(L'.'));
            if (const size_t slash = level.rfind(L'/'); slash != std::wstring::npos) level = level.substr(slash + 1);
            if (!env_hide.empty() && level.find(env_hide) != std::wstring::npos) mine = true;
            if (!env_keep.empty() && level.find(env_keep) != std::wstring::npos) mine = false;
            found.push_back({*comp, mine, full.find(L"_Far_") != std::wstring::npos, level});
        }
        // never all of them: with none the land is lit flat (game test 2026-12-13: 137). The far land's stays, which
        // lights the whole region by design (kept alone at Bill's Ranch: 30, no glow), else the first one's.
        if (!found.empty() && std::all_of(found.begin(), found.end(), [](const E& e) { return e.mine; })) {
            const bool any_far = std::any_of(found.begin(), found.end(), [](const E& e) { return e.far_land; });
            for (auto& e : found) if (any_far ? e.far_land : &e == &found.front()) e.mine = false;
        }
        std::vector<Ref> now_hidden;
        int fresh = 0;
        for (auto& e : found) {
            const bool was = std::any_of(envs_hidden.begin(), envs_hidden.end(), [&](Ref& h) { return h.Get() == e.comp; });
            if (e.mine) {
                if (!was || Call(e.comp, L"IsVisible", {}).Bool()) { Call(e.comp, L"SetVisibility", {B(L"bNewVisibility", false), B(L"bPropagateToChildren", false)}); ++fresh; }
                Ref h; h.Set(e.comp); now_hidden.push_back(h);
            } else if (was) Call(e.comp, L"SetVisibility", {B(L"bNewVisibility", true), B(L"bPropagateToChildren", false)});
        }
        if (a.data) FMemory::Free(a.data);
        if (fresh) Log("day/night: night: " + std::to_string(fresh) + " day light environments hidden (" + std::to_string(now_hidden.size()) + " in all)");
        // Which ones, said when the list changes: near Kalm eight go where six do elsewhere, and the night there is a
        // flat, lit day (tour 2026-12-14 and -15: #145-#147, #149, #150 at 53-66 against #148's 18 with six).
        if (fresh) {
            std::string hid, kept;
            for (auto& e : found) (e.mine ? hid : kept) += Narrow(e.level) + " ";
            static std::string said;
            if (said != hid + "|" + kept) { said = hid + "|" + kept; Log("day/night: night: hidden: " + hid + "; kept: " + (kept.empty() ? std::string("none") : kept)); }
        }
        envs_hidden.swap(now_hidden);
    }

    // Dev (setting "daynight_dump 1"): the native words after the reflected fields of each volume in play, and the
    // name indexes of its labels, to find where the volume keeps the set it shows (not reflected; research 1.3).
    inline bool dump_next = false;
    inline void Dump()
    {
        for (auto& v : vols) {
            UObject* a = v.actor.Get();
            if (!a) continue;
            const int size = static_cast<UStruct*>(a->GetClassPrivate())->GetPropertiesSize();
            std::string words;
            char b[24];
            for (int o = 0x340; o + 4 <= size && o < 0x3A0; o += 4) {
                uint32_t w; std::memcpy(&w, reinterpret_cast<uint8_t*>(a) + o, 4);
                std::snprintf(b, sizeof(b), "%03X:%X ", o, w); words += b;
            }
            std::string names;
            auto idx = [&](const std::wstring& t) { FName n(t.c_str(), FNAME_Find); std::snprintf(b, sizeof(b), "=%X ", n.GetComparisonIndex()); names += Narrow(t) + b; };
            idx(v.def); idx(L"None");
            for (int ph : {Morning, Sunset, Night}) if (v.has[ph]) idx(v.base + PhaseSuffix(ph));
            Log("day/night dump " + v.name + " size " + std::to_string(size) + ": " + words + "| " + names);
        }
    }

    inline std::string Line()
    {
        return state;
    }

    // Game thread, at the safe point, after Core::Frame.
    inline bool fast_tick = false;
    inline std::string game_area;   // the volume whose own lighting holds the region, for the log
    inline std::string arrival_sky;       // the sky whose sets a loading screen laid
    inline double load_end = -1;          // when the last loading screen ended
    inline std::set<UObject*> load_old;   // the volumes there when a loading screen began
    // The game without a player is not always a loading screen: a battle's cinematic (a limit break) and the combat
    // simulator's party choice take the player away for 20 to 100 s in the same place (a player's report, 2026-12-16:
    // each counted as a trip, the clock an hour on, the arrival's curtain black over the fight). So a stretch with no
    // player is only "away" at first: the clock, the sets and the look stay as they are and nothing is drawn over the
    // game. It becomes a loading screen when the sets around change (levels streamed: volumes come or go) or, outside
    // a fight, when the view stands more than trip_m from where the player last stood. Never confirmed and the player
    // back somewhere else: the clock moves on then, with no curtain.
    inline double gap_since = -1;         // the player went away at; -1 none
    inline bool gap_battle = false;       // a fight was on when the player went
    inline bool gap_free = false;         // free roam within the two minutes before
    inline bool gap_at_ok = false;
    inline float gap_at[3]{};             // where the player last stood
    inline std::set<UObject*> gap_old;    // the volumes then
    inline double gap_checked = 0;
    inline bool last_battle = false;      // the last answers read with a player
    inline bool last_at_ok = false;
    inline float last_at[3]{};
    inline double trip_m = 200.0;         // dev: dn_trip_m
    // The combat simulator has loading screens of its own, in and out (owner 2026-12-16): never a trip. Its flag may
    // come after the loading screen began, so an hour added is taken back when the flag follows within a minute; a
    // stretch that begins within 30 s of the flag (the way out) adds no hour and drops no curtain.
    inline double vr_seen_at = -1;
    // Out of the simulator the game shows its list over the world with the menu locked, then Chadley's talk with no
    // player: the sets, given back for the simulator, waited for control and the talk played in daylight at night,
    // with the swap in plain view after it (tour 2026-12-16, Bill's Ranch at 02:54: 88 for 10 s, then 7, then 24).
    // They go in under the list instead: no wait for control from the simulator's end until control is next seen.
    inline bool sim_out = false, sim_out_said = false;
    inline bool dawn_early = true, dawn_wait = false, dawn_air = false;   // dev: dn_dawn "<early> <wait> <air>" (the return to Day). Early alone is the best of the game tests 2026-12-16 at Corel's 03:30 (no white, plain day 1 to 3 s); wait and air made it longer
    inline bool area_day_said = false;   // the Day look taken with an area, said once per return to Day
    inline bool day_returning = false;   // the sky is on its way back to Day: the air follows when it is
    inline double trip_at = -1;           // when the clock last moved on for a trip
    inline double trip_added = 0;
    inline bool gap_sim = false;
    inline double Metres(const float a[3], const float b[3])
    {
        const double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
        return std::sqrt(x * x + y * y + z * z) / 100.0;
    }
    // Each area volume's sky, learnt in play (every region's six skies are always loaded, so a loading screen cannot
    // tell the destination's sky by itself); seeded with those seen together in swaps (game logs, 2026-12-12/13).
    inline std::map<std::string, std::string> area_sky = {
        {"1200_TimeSet", "Sky_Grass"}, {"1200_TimeSet_Far", "Sky_Grass"}, {"1220-SWAMP", "Sky_Grass"}, {"Kalm_TimeSet", "Sky_Grass"},
        {"1300-TimeSet", "Sky_Junon"}, {"1310-TimeSet", "Sky_Junon"},
        {"2200-TimeSet", "Sky_SouthSea"}, {"2200-TimeSet2", "Sky_SouthSea"}, {"2200-TimeSet3", "Sky_SouthSea"}, {"2360_TimeSet", "Sky_SouthSea"},
        {"2610_TimeSet", "Sky_Nibel"}, {"2660_TimeSet", "Sky_Nibel"}};
    // areas left to the game: on a set that is none of their times. (Nibelheim's village was named here while Nibel's
    // real night put the flashback's Night on it, with blown-out lamps and haze; with that night left out it cycles
    // on its present-day sets, game test 2026-12-13)
    inline std::set<std::string> game_lit = {};
    inline double last_swap = -100;
    // off: the preloaded set's objects were not found by their paths (0 of 3 at the ranch), and the look-up cost a
    // 300 ms hitch at the swap (91 ms without; game test 2026-12-13)
    inline bool predress_on = false;   // dev: dn_predress 0/1
    inline void Frame(double now)
    {
        if (now - last_tick < (fast_tick ? 0.0 : 0.5)) return;   // every frame while a swap waits on a default set
        last_tick = now;
        if (!clock_read && !mod_dir.empty()) Load();
        UObject* pawn = Core::Pawn();
        UObject* ctx = Core::world_context.Get();
        const bool free = settings.on && Context::cur.free_roam && pawn && ctx;
        // Whatever path this frame takes, the arrival's black never outlives its limits (every early return below
        // comes after this).
        if (curtain_since >= 0 && now - curtain_since > curtain_load_max + curtain_max + 4) CurtainUp(now, "up for too long");
        if (pawn && Context::cur.pawn) {
            last_battle = Context::cur.battle;
            const Result at = Call(pawn, L"K2_GetActorLocation", {});
            if (const uint8_t* v = at.Param(L"ReturnValue", 12)) { std::memcpy(last_at, v, 12); last_at_ok = true; }
        }

        // the world's clock: stops while the game pauses (menus, photo mode)
        double world_t = -1;
        if (!statics.Get()) statics.Set(Find(STR("/Script/Engine.Default__GameplayStatics")));
        if (statics.Get() && ctx) {
            const Result r = Call(statics.Get(), L"GetTimeSeconds", {O(L"WorldContextObject", ctx)});
            if (r.called) world_t = r.Out(L"ReturnValue", r.fn);
        }
        double dt = (last_world >= 0 && world_t >= last_world) ? world_t - last_world : 0;
        if (dt > 2) dt = 0;   // a new world or a long pause
        last_world = world_t;

        // a loading screen (fast travel, a new area): nothing shows, so our sets stay; a trip inside the region then
        // arrives at the same time of day with no change on screen (game test 2026-12-12: a restore here meant the
        // game's daylight for 3 s after each arrival)
        // The combat simulator is the game's own from its first frame, with or without a player: no sets or look of ours
        // stay through its loading, and no curtain (a player's report, 2026-12-14: the simulator black for about 30 s,
        // then blinding white). The curtain had no limit while the game had no player, and the look and the sets stayed
        // for as long; everything goes back below, as for any place outside free roam.
        const bool vr = Context::cur.vr;
        if (vr) {
            curtain_due = false; free_seen_at = -1; vr_seen_at = now; sim_out = true; sim_out_said = false;
            if (curtain_since >= 0) CurtainUp(now, "combat simulator");
            if (trip_at >= 0 && now - trip_at < 60 && trip_added > 0) {
                hour = std::fmod(hour - trip_added + 24.0, 24.0);
                Log("day/night: that loading screen was the combat simulator's: the clock back to " + std::to_string(hour).substr(0, 5) + "h");
            }
            trip_at = -1;
        }
        if (vr || !settings.on) gap_since = -1;
        if (settings.on && (!pawn || !Context::cur.pawn) && !vr) {
            // (the dawn cover is not left up over a scene or a menu)
            if (swap_cover_shown) { SwapCover(false, 0.2); swap_cover_at = -1; }
            if (!loading_seen) {
                if (gap_since < 0) {
                    gap_since = now; gap_checked = 0;
                    gap_battle = last_battle;
                    gap_sim = vr_seen_at >= 0 && now - vr_seen_at < 30;
                    gap_free = !gap_sim && free_seen_at >= 0 && now - free_seen_at < 120;
                    gap_at_ok = last_at_ok; std::memcpy(gap_at, last_at, sizeof(gap_at));
                    gap_old.clear();
                    for (auto& v : vols) if (UObject* a = v.actor.Get()) gap_old.insert(a);
                    Log(std::string("day/night: the player is away") + (gap_battle ? " (in a fight)" : "") + ": held as it is until a loading screen shows");
                }
                std::string why;
                if (ctx && now - gap_checked > 1.0) {
                    gap_checked = now;
                    // (no look for volumes where none were known: the game's first load closed the game on that, 2026-12-13)
                    if (!gap_old.empty()) {
                        last_refresh = now;
                        Refresh(ctx);
                        size_t live = 0, fresh = 0;
                        for (auto& v : vols) if (UObject* a = v.actor.Get()) { ++live; if (!gap_old.count(a)) ++fresh; }
                        if (fresh || live < gap_old.size()) why = "the sets around changed";
                    }
                    if (why.empty() && !gap_battle && gap_at_ok) {
                        float cam[3];
                        UObject* cm = Core::CameraManager();
                        const Result r = cm ? Call(cm, L"GetCameraLocation", {}) : Result{};
                        const uint8_t* v = r.Param(L"ReturnValue", 12);
                        if (v) std::memcpy(cam, v, 12);
                        if (v && (cam[0] != 0 || cam[1] != 0 || cam[2] != 0) && Metres(cam, gap_at) > trip_m)
                            why = "the view is " + std::to_string(int(Metres(cam, gap_at))) + " m away";
                    }
                }
                if (why.empty()) {
                    state = std::string("day/night: ") + std::to_string(int(hour)) + "h, player away";
                    return;
                }
                Log("day/night: a loading screen (" + why + ", " + std::to_string(now - gap_since).substr(0, 4) + " s after the player went)" +
                    (gap_sim ? ": out of the combat simulator, no trip and no curtain" : ""));
                if (gap_sim) curtain_spent = true;
            }
            free_since = -1;
            if (curtain_on && !gap_sim) curtain_due = true;
            // never black for longer than curtain_load_max: a stretch with no player is not always a loading screen
            if (curtain_since >= 0 && now - curtain_since > curtain_load_max) { CurtainUp(now, "no player for too long"); curtain_spent = true; }
            // (a fast travel leaves free roam for the map first: free roam within the last two minutes counts)
            if (!loading_seen && gap_free && settings.hold < 0 && travel_hours > 0) {
                hour = std::fmod(hour + travel_hours, 24.0);
                trip_at = now; trip_added = travel_hours;
                Log("day/night: a trip: the clock on " + std::to_string(travel_hours).substr(0, 4) + " h to " + std::to_string(hour).substr(0, 5) + "h");
            }
            free_seen_at = -1;
            // Night goes to sunset while the screen is out: the arrival may be inside a day-only area, where night
            // burns white from the first frame (game test 2026-12-12, the Abandoned Dock). Night comes back after
            // the arrival where it can.
            if (!loading_seen) {
                loading_seen = true;
                load_old = gap_old;   // (as they were when the player went: the new place's may be in already)
                // A preload that has not swapped yet is dropped: kept across the load, the next preload (the trip moves
                // the clock, so often another set) was not taken and neither was its swap, and the volume, still on the
                // set before, was then read as the game's for the rest of the session (tour 2026-12-14, Bill's Ranch:
                // "Sky_Grass is on the game's Morning set" 3 s after our own swap; no night until a restart). The set
                // for the hour is asked afresh after the arrival.
                for (auto& v : vols) if (v.pending >= 0 && v.pending != Day) { v.pending = -1; v.swapped_to = -1; }
                // The hold on night from a day-only lighting box ends with the trip: carried along, it kept the sunset set
                // for the rest of its 20 s at the new place, and the real night then swapped in after the curtain had
                // lifted, in plain view (tour 2026-12-14, Thorin's Card Shop from the Abandoned Dock: the swap 8 s after
                // the arrival, a white screen for 0.6 s). The boxes are read again on the arrival's first frame.
                night_held_until = 0; held_by.clear(); day_boxes.clear(); day_boxes_at = -100;
                int n = 0;
                for (auto& v : vols) {
                    if (v.ours != Night || !v.actor.Get()) continue;
                    if (v.has[Sunset]) { Switch(v, Sunset, 1); v.ours = Sunset; }
                    else { Switch(v, Day, 1); v.ours = -1; }
                    v.pending = -1; v.swapped_to = -1; ++n;
                }
                if (n) Log("day/night: loading: " + std::to_string(n) + " volumes from Night to Sunset until the arrival");
            }
            // Black under the loading screen at any hour but plain day, sets laid or not: Cosmo Canyon's sky volume came
            // only after the load, and its night swap ran 2 s into free roam in plain view (87, 70, then 30; game test
            // 2026-12-13, OBS frames). It lifts once the hour's sets show dressed (below), 4 s at most.
            if (curtain_on && curtain_since < 0 && !curtain_spent && !load_old.empty()) {
                const bool all[4] = {true, true, true, true};
                const Plan p0 = PlanAt(hour, all);
                if (!(p0.a == Day && (p0.b == Day || p0.u <= 0))) {
                    CurtainBlack();
                    if (curtain_shown) { curtain_since = now; Log(std::string("day/night: arrival curtain down (") + PhaseName(p0.a) + ")"); }
                }
            }
            // The arrival's sets go in behind the loading screen: a region reached by a trip showed its day for the
            // 2 s before free roam and the 3.6 s of a swap (game test 2026-12-13, Corel at 23:00: 126 then 24).
            // With one new sky among the volumes (the destination's), the new volumes take their sets for the hour by a
            // plain switch; night as sunset, as above (night follows after the arrival where it can).
            // (not the game's first load, where nothing is known yet: the game closed on the first try, 2026-12-13)
            if (ctx && !load_old.empty() && now - last_refresh > 0.5) {
                last_refresh = now;
                Refresh(ctx);
                // the destination's sky: the one its new area volumes belong to
                std::set<std::string> want;
                for (auto& v : vols)
                    if (!v.sky && v.actor.Get() && !load_old.count(v.actor.Get()))
                        if (auto it = area_sky.find(v.name); it != area_sky.end()) want.insert(it->second);
                Vol* only = nullptr; int skies = 0;
                for (auto& v : vols) if (v.sky && v.actor.Get() && want.count(v.name)) { only = &v; ++skies; }
                if (skies == 1 && !game_lit.count(only->name)) {
                    corel_in_play = false;
                    for (auto& v : vols) if (!v.sky && v.actor.Get() && !load_old.count(v.actor.Get()) && CorelArea(v.name)) corel_in_play = true;
                    bool present[4] = {only->has[Morning], true, only->has[Sunset], Has(*only, Night) || only->has[Sunset]};
                    sky_real_night = false;
                    sky_morning_out = only->has[Morning] && !Has(*only, Morning);
                    const Plan plan = PlanAt(hour, present);
                    const int region = (blend_on && early[plan.a][plan.b] && plan.u > 0) ? plan.b : plan.a;
                    int n = 0;
                    for (auto& v : vols) {
                        if (!v.actor.Get() || (v.sky ? &v != only : load_old.count(v.actor.Get()) > 0) || game_lit.count(v.name)) continue;
                        int target = SetFor(v, region);
                        if (target == Night) target = v.has[Sunset] ? Sunset : Day;
                        const int now_on = v.ours >= 0 ? v.ours : Day;
                        if (target == now_on) continue;
                        Switch(v, target, 1);
                        v.ours = target == Day ? -1 : target; v.pending = -1; v.swapped_to = -1; v.game_owned = false;
                        ++n;
                    }
                    if (n) Log("day/night: loading: " + std::to_string(n) + " volumes on " + PhaseName(region) + " for the arrival (" + only->name + ")");
                    arrival_sky = only->name; load_end = -1;
                    // black from here until the hour's sets show dressed: the world appears about 1.5 s before the
                    // game hands back control, while the sets are still swapping (owner 2026-12-13: "the lighting
                    // for the time of day then loads, very noticeable")
                    if (curtain_on && n && curtain_since < 0 && !curtain_spent) { CurtainBlack(); if (curtain_shown) { curtain_since = now; Log("day/night: arrival curtain down"); } }
                }
            }
            // and their look: the world shows about 1.5 s before the game has a player again (game test 2026-12-13)
            if (!arrival_sky.empty() && !load_old.empty())
                for (auto& v : vols)
                    if (v.sky && v.name == arrival_sky && v.actor.Get()) {
                        bool present[4] = {v.has[Morning], true, v.has[Sunset], Has(v, Night) || v.has[Sunset]};
                        Core::SetTime(TimeFor(v, v.ours >= 0 ? v.ours : Day, PlanAt(hour, present)));
                    }
            state = std::string("day/night: ") + std::to_string(int(hour)) + "h, loading";
            return;
        }
        if (gap_since >= 0) {
            if (!loading_seen && settings.on && !vr) {
                const double moved = gap_at_ok && last_at_ok ? Metres(last_at, gap_at) : 0;
                if (!gap_battle && moved > trip_m) {
                    // a trip no loading screen was seen for: the clock moves on now; no curtain over a world that shows
                    if (gap_free && settings.hold < 0 && travel_hours > 0) { hour = std::fmod(hour + travel_hours, 24.0); trip_at = now; trip_added = travel_hours; }
                    Log("day/night: a trip seen on the arrival only (" + std::to_string(int(moved)) + " m): the clock at " + std::to_string(hour).substr(0, 5) + "h, no curtain");
                    night_held_until = 0; held_by.clear(); day_boxes.clear(); day_boxes_at = -100;
                } else
                    Log("day/night: the player is back after " + std::to_string(now - gap_since).substr(0, 4) + " s, " + std::to_string(int(moved)) +
                        " m away" + (gap_battle ? ", in a fight" : "") + ": no trip, nothing changed");
            }
            gap_since = -1;
        }
        if (loading_seen) load_end = now;
        loading_seen = false;
        curtain_spent = false;
        if (!free) curtain_due = false;
        // the dawn cover never outlives free roam (a menu, a fight, a scene or the mod switched off)
        if (swap_cover_shown && (!free || !settings.on || PhotoMode::paused)) { SwapCover(false, 0.2); swap_cover_at = -1; }
        // (control comes back about 1.5 s after the world shows: the curtain waits for it, up to curtain_max)
        if (curtain_since >= 0 && (!settings.on || PhotoMode::paused || now - std::max(curtain_since, load_end) > curtain_max))
            CurtainUp(now, !settings.on ? "switched off" : PhotoMode::paused ? "paused" : "no free roam");
        if (!free) {
            if (!vols.empty() && (now - last_refresh > 2 || std::any_of(vols.begin(), vols.end(), [](const Vol& v) { return !v.actor.Get(); }))) {
                if (ctx) { last_refresh = now; Refresh(ctx); }
            }
            std::set<std::wstring> visible, loaded;
            if (pawn) Levels(pawn, visible, loaded);
            // just after a loading screen whose sets we laid, the look for them at once: free roam begins about 2 s after
            // the world shows (game test 2026-12-13, Corel at midnight: 3 s of a plain sunset, 55, before the night's 24)
            Vol* arrived = nullptr;
            if (settings.on && pawn && !vr && !arrival_sky.empty() && load_end >= 0 && now - load_end < 8)
                for (auto& v : vols) if (v.sky && v.name == arrival_sky && v.actor.Get()) arrived = &v;
            if (arrived) {
                bool present[4] = {arrived->has[Morning], true, arrived->has[Sunset], Has(*arrived, Night) || arrived->has[Sunset]};
                const int shown = Shown(*arrived, visible);
                Core::SetTime(shown >= 0 ? TimeFor(*arrived, shown, PlanAt(hour, present)) : Core::TimeLook{});
                state = std::string("day/night: ") + std::to_string(int(hour)) + "h, arriving";
                return;
            }
            arrival_sky.clear();
            Core::SetTime(Core::TimeLook{});   // the light back as the sets have it, at once
            Director::SetAirClock(false, 0, 0);
            Director::night_share = 0;
            Director::SetDressedNight(false);
            ShowEnvs();
            Restore(!settings.on ? "switched off" : vr ? "combat simulator" : !Context::cur.free_roam ? "fast travel not available" : "no player", visible, now);
            free_since = -1;
            state = std::string("day/night: held at ") + std::to_string(int(hour)) + "h (" + (!settings.on ? "off" : "not free roam") + ")";
            return;
        }
        if (PhotoMode::paused) { state = "day/night: paused"; return; }
        if (free_since < 0) free_since = now;   // nothing swaps under a paused game
        free_seen_at = now;
        curtain_due = false;   // (a curtain dropped after the world shows would itself be seen: only the loading branch drops it)
        const bool curtain = curtain_since >= 0;
        if (curtain && now - std::max(curtain_since, load_end) > curtain_max) CurtainUp(now, "held long enough");
        if (settings.hold < 0) {
            hour += dt * 24.0 / std::max(1.0, settings.day_minutes * 60.0);
            if (hour >= 24) hour -= 24;
        }
        if (now - last_save > 60) { last_save = now; Save(); }
        if (now - last_refresh > 2 || std::any_of(vols.begin(), vols.end(), [](const Vol& v) { return !v.actor.Get(); })) {
            last_refresh = now;
            Refresh(ctx);
        }
        std::set<std::wstring> visible, loaded, day_levels;
        Levels(pawn, visible, loaded, &day_levels);
        if (dump_next) {
            dump_next = false; Dump();
            // dev: the world's streaming levels that hold TimeSet, as the helper reads them
            UObject* level = pawn->GetOuterPrivate();
            UObject* world = level ? level->GetOuterPrivate() : nullptr;
            auto* arr = world ? At<RawArr>(world, L"StreamingLevels") : nullptr;
            std::string all;
            int total = 0;
            for (int32_t i = 0; arr && arr->data && i < arr->num && i < 2048; ++i) {
                UObject* st = arr->data[i];
                if (!st) continue;
                ++total;
                const Result r = Call(st, L"GetWorldAssetPackageFName", {});
                if (!r.called || !r.ret) continue;
                const std::wstring n = reinterpret_cast<const FName*>(r.params.data() + r.ret->GetOffset_Internal())->ToString();
                if (n.find(L"TimeSet") == std::wstring::npos) continue;
                all += Narrow(n.substr(n.rfind(L'/') + 1)) + (Call(st, L"IsLevelVisible", {}).Bool() ? "(v) " : " ");
            }
            Log("day/night dump world " + (world ? Narrow(world->GetFullName()) : std::string("-")) + ": " + std::to_string(total) + " streaming levels; TimeSet: " + all + "| day-only seen: " + std::to_string(day_levels.size()) + ", boxes " + std::to_string(day_boxes.size()) + ", in " + InDayBox(pawn));
        }
        CalibCheck();

        // the region's sky: the sky volume whose sets (or default) the player sees now
        Vol* sky = nullptr;
        {
            // the game's sky only: our own last pick can be another region's, just after a fast travel (game test)
            std::vector<Vol*> family;
            for (auto& v : vols) if (v.sky && Director::sky_ok && Wide(Director::sky_family) == v.base) family.push_back(&v);
            if (family.size() == 1) sky = family[0];
            else if (family.size() > 1) sky = InnermostSky(family, pawn, now);
        }
        if (!sky) {
            // the sky reads as none for a moment while a set swaps (game test 2026-12-12): the look stays, touching
            // only its own set's objects; gone for 5 s (another kind of place), it is taken off
            if (no_sky_since < 0) no_sky_since = now;
            if (now - no_sky_since > 5) ShowEnvs();
            if (now - no_sky_since > 5) Core::SetTime(Core::TimeLook{});
            // none at all (inside): up at once; skies but not yet the region's (a first load reads it ~9 s in): a while
            if (curtain && now - no_sky_since > (vols.empty() ? 0.5 : 3.0)) CurtainUp(now, "no sky with times here");
            state = std::string("day/night: ") + std::to_string(int(hour)) + "h, no open-world sky with times here";
            return;
        }
        no_sky_since = -1;
        for (auto& v : vols) if (!v.sky && v.actor.Get()) area_sky[v.name] = sky->name;
        // the phases this region's sky has; no night inside an area with day lighting only
        day_only_area.clear();
        if (now - day_boxes_at > 2) { day_boxes_at = now; ReadDayBoxes(ctx); }
        if (const std::string box = InDayBox(pawn); !box.empty()) { night_held_until = now + 20; held_by = box; }
        // A region with a sunset set but no night set (Junon, Corel) still has a night: its sunset set dressed as
        // night (darker, a blue moon; game test 2026-12-12, Junon: the sunset set held all night looked like a pale day)
        // Inside a day-only box the night set stays out and the sunset set is dressed as night, as in a region with no
        // night set; with no sunset set either, night gives way. (Taking night away altogether left the sunset set
        // blending into day across the night: Cosmo Canyon sunny at 3 am, game test 2026-12-13.)
        corel_in_play = false;
        for (auto& v : vols) if (!v.sky && v.actor.Get() && CorelArea(v.name)) corel_in_play = true;
        night_sky_held = now < night_held_until && sky->has[Night];
        if (night_sky_held) day_only_area = held_by;
        // said once per box: across Cosmo Canyon the night was held at every spot of the tour, open desert too, and
        // nothing in the log named the box (tour 2026-12-14, P38)
        if (night_sky_held) { static std::string said; if (said != held_by) { said = held_by; Log("day/night: " + sky->name + "'s night set is held back by day-only lighting: " + held_by); } }
        bool present[4] = {sky->has[Morning], true, sky->has[Sunset], Has(*sky, Night) || sky->has[Sunset]};
        sky_real_night = Has(*sky, Night);
        sky_morning_out = sky->has[Morning] && !Has(*sky, Morning);
        if (!present[Night] && now < night_held_until) day_only_area = held_by;
        const Plan plan = PlanAt(settings.hold >= 0 ? HoldMid(settings.hold) : hour, present);
        {
            auto share = [&](int ph) { return plan.a == plan.b ? (plan.a == ph ? 1.0 : 0.0) : (plan.a == ph ? 1.0 - plan.u : 0.0) + (plan.b == ph ? plan.u : 0.0); };
            Director::SetAirClock(true, share(Morning), share(Sunset));
            Director::night_share = share(Night);
            // a night with no night set of its own: the night sky picture (Director::SetDressedNight)
            const double ns = share(Night);
            Director::SetDressedNight(!sky_real_night && !sky->game_owned && (Director::dressed_night ? ns > 0.4 : ns > 0.6),
                                      curtain_since >= 0 || free_since < 0 || now - free_since < 3);
        }
        const int want = plan.a;
        int region = (blend_on && early[plan.a][plan.b] && plan.u > 0) ? plan.b : plan.a;
        // Just arrived, or no control yet (a loading screen can still show with a player in the world: game test
        // 2026-12-12, a load that never finished while the sun was being turned): change nothing; the look laid
        // before the trip stays on its own set, which is all it touches.
        // (behind the arrival's curtain the sets go in at once, before control: nothing shows)
        if (Context::cur.menu || Context::cur.battle || now - vr_seen_at > 600) sim_out = false;
        const bool under_list = sim_out && now - free_since > 3;
        if (under_list && !sim_out_said) { sim_out_said = true; Log("day/night: out of the combat simulator: the hour's sets go in before control is back"); }
        if (now - free_since < (curtain ? 0.3 : 2) || (!curtain && !Context::cur.menu && !Context::cur.battle && !under_list)) {
            state = std::string("day/night: ") + std::to_string(int(hour)) + "h, settling; " + look_line;
            return;
        }
        // the look follows the set the sky shows now, whatever is swapping (only that set's objects take it)
        {
            int shown = sky->game_owned ? Other : Shown(*sky, visible);
            // the Day look already taken with the Day set's sun (Core::Frame's day watch): kept until the set reads Day
            if (shown >= 0 && shown != Day && sky->pending == Day && Core::day_taken_at > sky->pending_at) shown = Day;
            // An area asked back to Day with the sky shows its day set first (about 1 s against the sky's 4), and
            // objects already known are not "found" by the day watch: Corel's desert stood undressed under the
            // outgoing night until the sky read Day, white for 2 s, then plain day, then the dressed dawn (game test
            // 2026-12-16, Cactuar Rock III at 03:30: 35, 223, 140, 34). The Day look is taken when the first area
            // of that request reads Day.
            if (dawn_early && shown >= 0 && shown != Day && sky->pending == Day)
                for (auto& v : vols)
                    if (!v.sky && v.actor.Get() && v.pending_at >= sky->pending_at - 1.0 && Shown(v, visible) == Day) {
                        if (!area_day_said) { area_day_said = true; Log("day/night: " + v.name + " reads Day before the sky: the Day look taken with it"); }
                        shown = Day; break;
                    }
            if (sky->pending != Day) area_day_said = false;
            // The air (fog, tint, the weather's sky picture) follows the Day look the frame it is taken: it waited for
            // the sky read to see the Day set's fogs, 1.5 s after its sun, and the place stood in plain daylight till
            // then (game test 2026-12-16, Cactuar Rock III: 140 against 34 until `air for Day`). The set swaps do
            // the same at their swap (below).
            if (sky->pending == Day) day_returning = true; else if (sky->pending >= 0) day_returning = false;
            if (dawn_air && day_returning && shown == Day) { Director::TimeSwapped("Day"); day_returning = false; }
            Core::SetTime(shown >= 0 ? TimeFor(*sky, shown, plan) : Core::TimeLook{});
        }

        // volumes no longer in play (another region)
        for (auto& v : vols) {
            const bool in_play = &v == sky || !v.sky;
            // Another region's sky keeps our set: it shows only in its own region, where it is set again on arrival
            // (and a restore asks it back to its default, which it takes when the player is next there).
            if (in_play) continue;
            if (v.pending >= 0 && v.pending != Day) v.pending = -1;   // a preload that never swapped
            // ... but not a sky that runs the same sets as the player's (Sky_Mount beside Sky_Nibel, both MountSky_*):
            // the two overlap, and the one left behind held its set on the screen over the other's. Coming from Cosmo
            // Canyon at night, Sky_Mount stayed on Sunset; from Nidhogg Grotto on, Sky_Nibel was asked back to Day
            // every 20 s all day and never showed it, the day and sunset levels stood loaded together, the dusk's look
            // went to a set not on screen and night came in one step (tour 2026-12-14, P40/P41: 43 to 17 in a second;
            // a restarted game, Sky_Mount on its default, was right). It follows the player's sky: a plain switch, asked
            // again at most every 20 s. dev: dn_sibling 0
            if (sibling_follow && sky && v.sky && v.actor.Get() && !v.base.empty() && v.base == sky->base && !sky->game_owned && !Context::cur.battle) {
                int want = SetFor(*sky, region);
                if (want != Day && !v.has[want]) want = Day;
                const int cur = Shown(v, visible);
                static std::map<std::string, std::pair<int, double>> asked;   // by name: the set asked and when
                auto& a = asked[v.name];
                if (cur != Other && cur != want && (a.first != want || now - a.second > 20)) {
                    if (a.first != want) Log("day/night: " + v.name + " follows " + sky->name + " (the same sets): " + PhaseName(want));
                    a = {want, now};
                    Switch(v, want, 1);
                    v.ours = want == Day ? -1 : want;
                }
            }
        }

        std::vector<Vol*> play;
        if (sky) play.push_back(sky);
        for (auto& v : vols) if (!v.sky) play.push_back(&v);
        // An area whose lighting the game runs itself (a set of its own that is none of the times, as post-game
        // Nibelheim's 2660_TimeSet) is left to the game, the whole region with it: the game took Nibelheim's sets
        // back and forth under ours, and our sky beside its sets burned the screen white at sunset and at night (game
        // test 2026-12-13: 208 and 197 against a dark 17; 7 am stuck on night). Nibelheim's two are known by name.
        for (Vol* v : play) {
            const int sh = Shown(*v, visible);
            if (sh == Other) { if (!TakePresent(*v, visible)) game_lit.insert(v->name); continue; }
            // no swap yet this run, so the shown set's offset is unknown: the present day's set by its levels, a
            // volume once a second
            if (shown_off < 0 && sh == Day && v->day_label.empty() && v->ours < 0 && v->pending < 0) {
                static std::map<UObject*, double> tried;
                double& t = tried[v->actor.Get()];
                if (now - t >= 1) { t = now; TakePresent(*v, visible); }
            }
        }
        for (Vol* v : play) {
            if (!game_lit.count(v->name)) continue;
            Core::SetTime(Core::TimeLook{});
            Director::SetAirClock(false, 0, 0);
            Director::night_share = 0;
            Director::SetDressedNight(false);
            if (game_area != v->name) { game_area = v->name; Log("day/night: " + v->name + " is on the game's own lighting (" + ShownLabel(*v) + "): the region is left to the game"); }
            ShowEnvs();
            Restore("the game's own lighting", visible, now);
            if (curtain) CurtainUp(now, "left to the game");
            state = std::string("day/night: ") + std::to_string(int(hour)) + "h, " + v->name + " on the game's own lighting: left to the game";
            return;
        }
        game_area.clear();
        std::string summary;
        bool waiting = false;
        for (Vol* v : play) {
            int cur = Shown(*v, visible);
            // the set of ours it shows, remembered: see `refused` below
            if (cur == Day && v->ours < 0 && v->pending < 0) { if (v->mine >= 0) Mine(*v, -1); }
            else if (cur >= 0 && cur != Day && cur == v->ours && v->mine != cur) Mine(*v, cur);
            if (v->ours >= 0 && cur != v->ours && AskedIs(*v, v->ours)) cur = v->ours;   // ours is asked for, not in yet
            // a volume the player stands in can show a preloaded set at once (Nibelheim's 2610_TimeSet, game test
            // 2026-12-13): the set we asked for is ours, not the game's
            if (cur != Day && cur != v->ours && v->pending == cur) {
                v->ours = cur; v->pending = -1; v->swapped_to = -1;
                Log("day/night: " + v->name + " took the preloaded " + PhaseName(cur) + " at once");
            }
            // the game put it on another set: hands off until it is back on its default
            // (not while our own swap shows: the old set reads for a moment after it, and the review saw two of Corel's
            // three volumes taken for the game's 28 ms after our swap and left out of every later one; 2026-12-13)
            const bool own_swap_showing = v->swapped_to >= 0 && now - v->swapped_at < 3;
            // A swap or switch of ours that did not take leaves the volume on the set we had it on before: that set is
            // still ours, not the game's (tour 2026-12-14: the Grasslands stayed on Morning all session after a trip
            // with a preload pending; a switch asked during a loading screen is not always taken either). A swap under
            // way goes on to its plain switch below; otherwise the volume is taken as it shows and set for the hour.
            const bool refused = cur >= 0 && cur != Day && cur != v->ours && cur == v->mine;
            if (refused && v->swapped_to < 0 && !own_swap_showing) {
                Log("day/night: " + v->name + " still shows our " + PhaseName(cur) + " set (a switch did not take): set again for the hour");
                v->ours = cur; v->pending = -1; v->game_owned = false;
            }
            if (cur != Day && cur != v->ours && !own_swap_showing && !refused) {
                if (!v->game_owned) Log("day/night: " + v->name + " is on the game's " + (cur == Other ? std::string("own") : std::string(PhaseName(cur))) + " set: left as it is");
                v->game_owned = true; v->ours = -1; v->pending = -1;
                summary += v->name + "=game ";
                continue;
            }
            if (cur == Day && v->ours < 0) v->game_owned = false;
            if (v->game_owned) continue;
            if (now < v->rest_until) { summary += v->name + "=resting "; continue; }
            // our swap: give it 3 s to show; then one plain switch; then leave the volume a minute
            if (v->swapped_to >= 0 && v->swapped_to != Day && cur != v->swapped_to) {
                if (now - v->swapped_at < 3) { summary += v->name + "=swapping "; continue; }
                if (++v->refusals == 1) {
                    Switch(*v, v->swapped_to, 1); v->swapped_at = now;
                    Log("day/night: " + v->name + " did not take the preloaded " + PhaseName(v->swapped_to) + ": a plain switch");
                } else {
                    Log("day/night: " + v->name + " does not take " + PhaseName(v->swapped_to) + ": left a minute");
                    // (still on the set we had it on: that one stays ours, and the hour's set is asked again after the rest)
                    v->rest_until = now + 60; v->swapped_to = -1; v->refusals = 0; v->ours = refused ? cur : -1; v->pending = -1;
                }
                continue;
            }
            if (v->swapped_to >= 0 && cur == v->swapped_to) { v->swapped_to = -1; v->refusals = 0; }
            const int target = SetFor(*v, region);
            summary += v->name + "=" + PhaseName(cur) + (target != cur ? std::string("->") + PhaseName(target) : "") + " ";
            if (target == cur) {
                // (a default recorded for later, above, would still be taken on entering the volume: the set it is to
                // keep is asked again, so the record is that set)
                if (cur != Day && v->pending == Day && AskedDefault(*v)) Switch(*v, cur, 1);
                v->pending = -1; v->ours = cur == Day ? -1 : cur; continue;
            }
            if (target == Day) {
                // The default cannot be preloaded (game test 2026-12-12: Preload of None is ignored): a plain switch.
                // The volume shows our set until the default is in, so `ours` stays until it reads Day.
                if (v->pending == Day && now - v->pending_at < 20) continue;
                // An area goes back to Day after the sky's Day set is in (its sun found, the Day look taken): asked
                // with the sky, the area showed its day set about 3 s before the sky's and stood undressed under the
                // outgoing night, white for 2 s (game test 2026-12-16, Cactuar Rock III at 03:30: 35, 223, 140, 34).
                // 8 s at most: a sky that never reads Day (Nibel's) does not hold its areas.
                if (dawn_wait && v != sky && sky && sky->pending == Day && Core::day_taken_at <= sky->pending_at && now - sky->pending_at < 8) continue;
                // A volume the player is not in keeps showing its set and takes the default when the player is next in
                // it: the request is recorded, and asking again changes nothing. It was asked every 20 s all day, each
                // time with 8 s of per-frame scans (tour 2026-12-14, Junon: "1300-TimeSet back to Day" from 03:30 to 18:00).
                if (v->pending == Day && AskedDefault(*v)) continue;
                // A volume with no set for the region's phase goes back to Day with the others' swap. The default
                // cannot be preloaded and a plain switch takes about 2 s to show, so it starts now and the swap waits
                // for it, then follows on the same frame (game test 2026-12-13, Bill's Ranch: the far land and the
                // swamp in day a second before the morning sky, 32 to 50 to 28; switched with the sky, 2 s dark)
                bool swap_coming = false;
                for (Vol* o : play) if (o != v && !o->game_owned && SetFor(*o, region) != Day && SetFor(*o, region) != o->ours) swap_coming = true;
                if (!Context::cur.battle) {
                    Switch(*v, Day, 1); v->pending = Day; v->pending_at = now; Core::tod_swap_at = now;
                    Core::day_watch_until = now + 8.0;   // its sun, boxes and fogs found the frame they show (Core::Frame)
                    if (v == sky) Core::day_next = TimeFor(*sky, Day, plan);   // its look, taken with them
                    if (v->ours < 0) v->ours = cur;
                    v->day_with_swap = swap_coming;
                    Log("day/night: " + v->name + " back to Day" + (swap_coming ? ", the swap waits for it" : ""));
                }
                continue;
            }
            if (v->pending != target) {
                CalibPreload(*v, target);
                Switch(*v, target, 2);   // Preload
                v->pending = target; v->pending_at = now;
                Log("day/night: " + v->name + " preloading " + PhaseName(target) + " (" + std::to_string(hour).substr(0, 5) + "h)");
            }
            if (!Loaded(*v, target, loaded)) {
                const double limit = v->sky ? 20.0 : area_wait;
                if (now - v->pending_at < limit) waiting = true;
                else {
                    // (the Grasslands' sunset swap came 20 s late at two tour spots, 2026-12-15: which set held it)
                    static std::map<std::string, double> said;
                    if (said[v->name] != v->pending_at) { said[v->name] = v->pending_at; Log("day/night: " + v->name + "'s preloaded " + PhaseName(target) + " did not read as loaded in " + std::to_string(int(limit)) + " s: the swap went on without it"); }
                }
            }
        }
        // a default set on its way in: the swap waits for it (up to 20 s)
        fast_tick = false;
        for (Vol* v : play)
            // (its word reads Day at once; the set it leaves stays visible until the default is in, about 3 s)
            if (v->day_with_swap && v->ours >= 0 && AnySetIn(*v, v->ours, visible) && now - v->pending_at < 20) { waiting = true; fast_tick = true; }
        // A dawn swap in the dark goes under a short black cover (the game's fade filter): a region's new morning level
        // shows on its own exposure for the 0.2-0.4 s before its actors can be found (Corel's dawn: 18, then 100-109,
        // then 24, in 4 of 4 swaps; game test 2026-12-13, OBS frames). Black at once, the swap, up 0.8 s later over 0.5 s.
        bool hold_for_cover = false;
        if (!waiting && !Context::cur.battle && swap_cover_on && curtain_since < 0 && Director::night_share > 0.3) {
            bool dawn = false;
            for (Vol* v : play) if (v->pending == Morning && !v->game_owned) dawn = true;
            if (dawn) {
                if (swap_cover_at < 0) { SwapCover(true, 0.0); swap_cover_at = now; }
                hold_for_cover = swap_cover_shown && now - swap_cover_at < 0.15;
            }
        }
        if (swap_cover_shown && (now - swap_cover_at > 3.0 || (now - last_swap >= 0.8 && last_swap >= swap_cover_at))) {
            SwapCover(false, 0.5);
            swap_cover_at = -1;
        }
        // swap the whole region in one frame, once every new set is in, and not in a fight
        if (!waiting && !Context::cur.battle && !hold_for_cover) {
            for (Vol* v : play) v->day_with_swap = false;
            bool swapped = false, region_to_night = false;
            for (Vol* v : play) {
                if (v->pending < 0 || v->pending == Day || v->game_owned) continue;
                swapped = true;
                if (v != sky && v->pending == Night) region_to_night = true;
                CalibSwap(*v);
                // the sky's incoming set dressed while it is preloaded, before its first frame (Core::PreDress)
                // (PreDress also looks the objects up by path, which found none and cost a hitch: off. The look alone is
                // given, for the frame the scan finds them.)
                if (v == sky) { if (predress_on) Core::PreDress(TimeFor(*sky, v->pending, plan)); else Core::PreLook(TimeFor(*sky, v->pending, plan)); }
                Switch(*v, v->pending, 3);   // SwitchToPreloaded
                if (v == sky) Director::TimeSwapped(PhaseName(v->pending), curtain_since >= 0);
                v->swapped_at = now; v->swapped_to = v->pending;
                // (only the sky's swap makes new area boxes wait for the new look: a region's own swap under the same
                // sky left its new boxes on their own exposure, Corel's dawn at 103 against 24 for up to 1.6 s;
                // game test 2026-12-13, OBS frames)
                if (v == sky) Core::tod_swap_at = now;
                Log("day/night: " + v->name + " now " + PhaseName(v->pending));
                // the new set's boxes, found at once (and through the 2-3 s in which its other levels stream in)
                Core::scan_at = {now + 0.05, now + 0.3, now + 0.6, now + 1.0, now + 1.5, now + 2.0, now + 2.5, now + 3.0, now + 4.0};
                last_swap = now;
                v->ours = v->pending == Day ? -1 : v->pending;
                v->pending = -1;
            }
            if (swapped) { Core::swap_gap_ev = region_to_night ? night_gap_ev : 0.0; Core::swap_watch_until = now + 5.0; }
        }
        // (after the swap, which sets last_swap: the swap's own frame used to keep the half-second tick)
        if (now - last_swap < 1.5) fast_tick = true;   // the new set's look within a frame of showing
        // at a real night, the day light environments of the areas on another set go (see ShadeEnvs)
        {
            std::set<std::wstring> pkgs;
            // (on the swap's own frame, both ways: the sky's set we put it on, not yet the one it shows)
            // (from 2.5 s after the swap: hidden at the swap's own frame, the region was lit by nothing until the night
            // set's environment came in, a purple flash fading over 0.6 s at the ranch; game test 2026-12-13, OBS frames)
            if (sky_real_night && !sky->game_owned && sky->ours == Night)
                for (Vol* v : play) {
                    if (v->sky || v->game_owned || v->has[Night]) continue;
                    // its sets' levels, and the default's by name (…_TimeSet_Sunset beside …_TimeSet_Day; the default
                    // set's list is not read)
                    for (int ph : {Morning, Sunset}) for (auto& one : v->sets[ph]) for (auto& l : one) {
                        pkgs.insert(l);
                        for (const wchar_t* t : {L"_Sunset", L"_Morning"})
                            if (EndsWith(l, t)) pkgs.insert(l.substr(0, l.size() - wcslen(t)) + L"_Day");
                    }
                }
            // ten times a second for 5 s after a swap: a level of the region's set streamed in ~2 s after the swap with
            // its day light environments, and the frames until the next look lit the ranch at 77 against 36 (game test
            // 2026-12-13, per-frame OBS samples)
            // (for the wait the exposure on screen is held, from the swap's own frame: the night's exposure over those
            // environments was pure white for the 2.5 s at eight of nine Grasslands tour spots, 2026-12-15)
            if (!pkgs.empty() && now - last_swap <= env_wait) {
                if (last_swap == now && night_hold_on && env_shade_on) Core::HoldExposure(now + env_wait + 1.0);
                pkgs.clear();
            } else Core::ReleaseExposure();
            ShadeEnvs(ctx, pkgs, now, now - last_swap < 6 ? 0.1 : 1.0);
        }
        // the curtain lifts once the hour's sets are in and dressed
        // (2.5 s after a swap: the swapped set showed at 70 for 0.8 s and settled to 30 over 2 s after the curtain
        // lifted 0.46 s after Cosmo Canyon's arrival swap; game test 2026-12-13, OBS frames)
        if (curtain_since >= 0 && now - free_since > 0.5 && now - last_swap > 2.5) {
            bool ready = !waiting;
            for (Vol* v : play) {
                if (v->game_owned) continue;
                if (v->pending >= 0 && v->pending != Day) ready = false;
                if (v->swapped_to >= 0) ready = false;
                if (v->pending == Day && v->ours >= 0 && now - v->pending_at < 4) ready = false;
            }
            if (ready) CurtainUp(now, "sets in");
        }
        char head[96];
        std::snprintf(head, sizeof(head), "day/night: %05.2fh %s%s, region %s; ", hour, PhaseName(want), settings.hold >= 0 ? " (held)" : "", PhaseName(region));
        if (trace_on) {
            // (a probe for a volume asked back to Day all day that never reads Day: Nibel's sky, tour 2026-12-16)
            std::string t;
            char b2[512];
            for (Vol* v : play) {
                UObject* a = v->actor.Get();
                std::snprintf(b2, sizeof(b2), " shown=%s asked=%u day=%u ours=%d mine=%d pending=%d swapped=%d game=%d;", ShownLabel(*v).c_str(),
                    a && asked_off >= 0 ? Word(a, asked_off) : 0u, LabelIndex(*v, Day), v->ours, v->mine, v->pending, v->swapped_to, int(v->game_owned));
                t += " " + v->name + (v == sky ? "(sky)" : "") + b2;
            }
            static std::string last;
            if (t != last) { last = t; Log("day/night: trace " + std::to_string(hour).substr(0, 5) + "h:" + t + " | " + summary); }
        }
        state = head + (day_only_area.empty() ? std::string() : "no night over " + day_only_area + "'s day lighting; ") + summary + "; " + look_line;
    }

    // Settings from the Lua mod (k = v), through Director::Setting.
    inline bool Setting(const std::string& k, const std::string& v)
    {
        if (k == "daynight_dump") { dump_next = true; return true; }
        if (k == "day_night") { settings.on = std::atof(v.c_str()) != 0; return true; }
        if (k == "dn_borrow") { borrow_on = std::atof(v.c_str()) != 0; return true; }
        if (k == "dn_envs") { env_shade_on = std::atof(v.c_str()) != 0; return true; }
        if (k == "dn_area_wait") { area_wait = std::clamp(std::atof(v.c_str()), 1.0, 20.0); return true; }
        if (k == "dn_trace") { trace_on = v == "1"; return true; }
        if (k == "dn_dawn") { int a = 0, b = 1, c = 1; if (std::sscanf(v.c_str(), "%d %d %d", &a, &b, &c) == 3) { dawn_early = a; dawn_wait = b; dawn_air = c; Log("day/night: dn_dawn early " + std::to_string(a) + " wait " + std::to_string(b) + " air " + std::to_string(c)); } return true; }
        if (k == "dn_env_wait") { env_wait = std::clamp(std::atof(v.c_str()), 0.0, 6.0); return true; }
        if (k == "dn_env_keep") { env_keep = v == "0" ? std::wstring() : std::wstring(v.begin(), v.end()); return true; }
        if (k == "dn_env_hide") { env_hide = v == "0" ? std::wstring() : std::wstring(v.begin(), v.end()); envs_at = -100; return true; }
        if (k == "dn_night_hold") { night_hold_on = std::atof(v.c_str()) != 0; return true; }
        if (k == "dn_hold_lift") { Core::night_hold_lift = std::clamp(std::atof(v.c_str()), 0.0, 8.0); return true; }
        if (k == "dn_nsky") { night_sky = std::atof(v.c_str()); return true; }
        if (k == "dn_curtain") { curtain_on = std::atof(v.c_str()) != 0; return true; }
        if (k == "dn_trip_m") { trip_m = std::clamp(std::atof(v.c_str()), 20.0, 5000.0); return true; }
        if (k == "dn_curtain_load") { curtain_load_max = std::atof(v.c_str()); return true; }
        if (k == "dn_curtain_z") { curtain_z = std::atoi(v.c_str()); return true; }
        if (k == "dn_swap_cover") { swap_cover_on = std::atof(v.c_str()) != 0; return true; }
        if (k == "dn_gap") { night_gap_ev = std::atof(v.c_str()); return true; }
        if (k == "dn_dusk_add") { dusk_swap_add = std::atof(v.c_str()); return true; }
        if (k == "dn_predress") { predress_on = std::atof(v.c_str()) != 0; return true; }
        if (k == "dn_blend") { blend_on = std::atof(v.c_str()) != 0; return true; }
        if (k == "dn_hour") { const double h = std::atof(v.c_str()); if (h >= 0 && h < 24) hour = h; return true; }   // dev: set the clock
        if (k == "dn_mount_night") { mount_night_own = std::atof(v.c_str()) != 0; return true; }
        if (k == "dn_area_morning") { area_morning_own = std::atof(v.c_str()) != 0; return true; }
        if (k == "dn_ddawn") { std::sscanf(v.c_str(), "%lf %lf", &dressed_dawn_ev, &dressed_dawn_sky); return true; }
        if (k == "dn_ptrim") { char n[128] = {}; double e = 0; if (std::sscanf(v.c_str(), "%127s %lf", n, &e) == 2) { if (e != 0) place_trim[n] = e; else place_trim.erase(n); } return true; }
        if (k == "dn_etrim") { char n[128] = {}; double e = 0; if (std::sscanf(v.c_str(), "%127s %lf", n, &e) == 2) { if (e != 0) dusk_end_trim[n] = e; else dusk_end_trim.erase(n); } return true; }
        if (k == "dn_dtrim") { char n[128] = {}; double e = 0; if (std::sscanf(v.c_str(), "%127s %lf", n, &e) == 2) dawn_trim[n] = e; return true; }
        if (k == "dn_mshare") { int x = -1; double e = 0; if (std::sscanf(v.c_str(), "%d %lf", &x, &e) == 2 && x >= 0 && x < 4) moon_share[x] = e; return true; }
        if (k == "dn_pboxes") { place_boxes_only = std::atof(v.c_str()) != 0; return true; }
        if (k == "dn_moon") { virtual_moon = std::max(std::atof(v.c_str()), 0.01); return true; }
        if (k == "dn_wx") { night_lift = std::clamp(std::atof(v.c_str()), 0.0, 4.0); return true; }
        if (k == "dn_sun") {   // dev: "x y r g b", the sun's colour at a blend's end, x its own
            int x = -1, y = -1; double r = 1, g = 1, b = 1;
            if (std::sscanf(v.c_str(), "%d %d %lf %lf %lf", &x, &y, &r, &g, &b) == 5 && x >= 0 && x < 4 && y >= 0 && y < 4) { sun_end[x][y][0] = r; sun_end[x][y][1] = g; sun_end[x][y][2] = b; }
            return true;
        }
        if (k == "dn_fog") {   // dev: "x y r g b", the fog colour at a blend's end, x the set's own
            int x = -1, y = -1; double r = 1, g = 1, b = 1;
            if (std::sscanf(v.c_str(), "%d %d %lf %lf %lf", &x, &y, &r, &g, &b) == 5 && x >= 0 && x < 4 && y >= 0 && y < 4) { fog_end[x][y][0] = r; fog_end[x][y][1] = g; fog_end[x][y][2] = b; }
            return true;
        }
        if (k == "dn_skip") {   // dev: "<volume> <phase 0-3>" leaves the set out; "<volume> <phase> 0" takes it back
            char n[128] = {}; int ph = -1, on = 1;
            if (std::sscanf(v.c_str(), "%127s %d %d", n, &ph, &on) >= 2 && ph >= 0 && ph < 4) { if (on) skipped.insert({n, ph}); else skipped.erase({n, ph}); }
            return true;
        }
        if (k == "dn_trim") {   // dev: "<volume> <phase 0-3> <ev>"; 0 takes it out
            char n[128] = {}; int ph = -1; double e = 0;
            if (std::sscanf(v.c_str(), "%127s %d %lf", n, &ph, &e) == 3 && ph >= 0 && ph < 4) { if (e != 0) trim[{n, ph}] = e; else trim.erase({n, ph}); }
            return true;
        }
        if (k == "dn_hlift") { char n[128] = {}; double e = 0; if (std::sscanf(v.c_str(), "%127s %lf", n, &e) == 2) { if (e > -9) held_lift_place[n] = std::clamp(e, -4.0, 4.0); else held_lift_place.erase(n); } return true; }
        if (k == "dn_sibling") { sibling_follow = std::atof(v.c_str()) != 0; return true; }
        if (k == "dn_vlift") { virtual_lift = std::clamp(std::atof(v.c_str()), -4.0, 4.0); return true; }
        if (k == "dn_box") {   // dev: "x y ev", the boxes' matched end (nan: none)
            int x = -1, y = -1; char e[32] = {};
            if (std::sscanf(v.c_str(), "%d %d %31s", &x, &y, e) == 3 && x >= 0 && x < 4 && y >= 0 && y < 4) box_end[x][y] = std::string(e) == "nan" ? std::nan("") : std::atof(e);
            return true;
        }
        if (k == "dn_end") {   // dev: "x y ev sky", a blend's matched end (sky "nan" = from the data)
            int x = -1, y = -1; char e[32] = {}, k2[32] = {}, l[32] = {};
            auto num = [](const char* t) { return std::string(t) == "nan" || !*t ? std::nan("") : std::atof(t); };
            if (std::sscanf(v.c_str(), "%d %d %31s %31s %31s", &x, &y, e, k2, l) >= 4 && x >= 0 && x < 4 && y >= 0 && y < 4) { ev_end[x][y] = num(e); sky_end[x][y] = num(k2); lux_end[x][y] = num(l); }
            return true;
        }
        if (k == "travel_hours") { travel_hours = std::clamp(std::atof(v.c_str()), 0.0, 3.0); return true; }
        if (k == "day_minutes") { settings.day_minutes = std::clamp(std::atof(v.c_str()), 4.0, 24.0 * 60); return true; }
        if (k == "time_now") {
            int h = -1;
            if (v == "morning") h = Morning; else if (v == "day") h = Day; else if (v == "sunset") h = Sunset; else if (v == "night") h = Night;
            if (h >= 0) hour = HoldMid(h);
            else if (settings.hold >= 0) hour = HoldMid(settings.hold);   // back to the clock from where it was held
            settings.hold = h;
            return true;
        }
        return false;
    }
}

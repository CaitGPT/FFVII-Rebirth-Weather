// Townsfolk: fewer ambient passers-by in bad weather (DESIGN.md 4c; research: build-research/townsfolk.md).
//
// Owner rule (2026-12-11): thin out ambient crowd only; never hide or move anyone with a function (Talk prompts,
// shops, quests, Queen's Blood players, story NPCs, chocobo stables, anyone the minimap marks). Unsure means keep
// them. They come back when the rain stops, out of the player's view. A few fewer in drizzle, many fewer in heavy
// rain or a storm; only while the weather mod runs (free roam).
//
// Who counts as crowd (fail closed, every test must pass):
// 1. The game's crowd system names each person it spawns "<ObjectMob row>_-_<MobId>" (game test 2026-12-10, Kalm
//    character inventory: obm1110_SquareArea_551_-_Mob1). The name comes from UEndBattleAPI::GetActorName; its exec
//    thunk reads it through an interface at AEndCharacterBase+0x4B8 with no AEndCharacter-only field (read offline in
//    the 1.005 exe), so it is valid for every AEndCharacterBase, the modular citizens included.
// 2. The row must be in Rows (townsfolk_rows.hpp): ObjectMob rows only (functional NPCs are ObjectActor rows, named
//    Npc.../oba..., and never reach this list), in a weather-region field, no passer-by line, no response area, not
//    Important or ForceCreateActor, no quest/story/event/shop/guard/card/animal word in the row or its prefab class.
// 3. Every person of the group must be a citizen class (M<letter><4 digits>_, not MA animals, nothing "Unique",
//    "Staff", "Shop", "Soldier" or "Guard"); one odd member keeps the whole group.
// A group (all people of one row: a talking pair, a family) goes in and comes back together.
//
// How: SetActorHiddenInGame(true) and SetActorEnableCollision(false) on each person and on actors attached to them
// (bags, boxes), only those that were visible / colliding; nothing is moved, ticks and AI are left alone. Back: only
// what we changed and only while it is still as we left it. A person the game showed again, despawned or reused is
// the game's; we let go.
//
// Cost: nothing at all in clear weather with nobody hidden. Otherwise one GetAllActorsOfClass(EndCharacterBase) every
// 2 s (the engine's per-class object list, not FindAllOf's walk of every object), then names and view checks spread
// over frames in 0.3 ms slices. Game-thread only (the core's safe point). Nothing here has run in the game yet.
#pragma once
#include "reflect.hpp"
#include "townsfolk_rows.hpp"
#include <Unreal/FMemory.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace WeatherNative
{
    void Log(const std::string& line);
    double Now();
}

namespace WeatherNative::Townsfolk
{
    using namespace R;

    // ---- tuning ----
    constexpr double MaxShare = 1.0;            // a storm, heavy rain or a sandstorm sends every crowd group indoors (owner 2026-12-13)
    constexpr double ScanEvery = 2.0;           // s between character list fetches
    constexpr double SliceSeconds = 0.0003;     // work per frame
    constexpr double RampUp = 1.0 / 90.0;       // share per second: a front empties the streets over ~1.5 min
    constexpr double RampDown = 1.0 / 45.0;     // and they come back a little faster
    constexpr float MinHideCm = 600.f;          // never someone within 6 m
    constexpr float FarCm = 15000.f;            // past 150 m: a few pixels tall; the crowd system rarely keeps
                                                // anyone this far (CharaPop spawns near the player)
    constexpr float ConeMarginDeg = 20.f;       // added to half the camera's field of view
    constexpr double ShowDeadline = 120.0;      // weather cleared: back even in view after this long
    constexpr double StandDownDeadline = 15.0;  // weather mod off here (story lock, no climate): back soon
    constexpr double Grace = 30.0;              // a talk or short scene: hold as is before standing down

    inline bool enabled = true;                 // Lua setting "townsfolk"

    // ---- the list ----
    inline const Row* FindRow(const char* name)
    {
        const Row* b = Rows;
        const Row* e = Rows + sizeof(Rows) / sizeof(Rows[0]);
        const Row* it = std::lower_bound(b, e, name, [](const Row& r, const char* n) { return std::strcmp(r.name, n) < 0; });
        return (it != e && std::strcmp(it->name, name) == 0) ? it : nullptr;
    }
    // A stable place in the queue per row (FNV-1a): the same people go in first and come out last. The game's own
    // Performance-mode thinning rows (perf_hide) go a little earlier.
    inline double KeyOf(const Row& r)
    {
        uint32_t h = 2166136261u;
        for (const char* p = r.name; *p; ++p) { h ^= uint8_t(*p); h *= 16777619u; }
        const double x = double(h) / 4294967296.0;
        return r.perf_hide ? x * 0.6 : x;
    }

    // ---- state ----
    struct Piece                                // one actor we changed
    {
        Ref actor;
        UObject* person = nullptr;              // the person it belongs to (itself, or the person it is attached to)
        bool hid = false, collision_off = false;
        std::string row;                        // the row it was hidden for
        double orphan_since = -1;               // its group no longer wants it hidden (or it was reused)
    };
    struct Group
    {
        const Row* row = nullptr;
        double key = 1;
        std::vector<Ref> people;
        bool odd = false;                       // a member is not a plain citizen: the group stays
        bool hidden = false;
        double show_since = -1;                 // when we started wanting it back
    };

    enum Phase { Idle, Naming, Deciding };
    inline Phase phase = Idle;
    inline std::vector<Ref> list;               // characters fetched this scan
    inline size_t cursor = 0;
    inline std::map<std::string, Group> found;  // this scan: row -> its people
    inline std::map<UObject*, std::string> row_now;   // this scan: person -> row ("" unnamed / not crowd)
    inline std::set<UObject*> unnamed_now;
    inline std::map<std::string, Group> groups;       // the last complete scan
    inline std::vector<std::string> decide_order;
    inline std::vector<Piece> pieces;
    inline double share = 0, target = 0, last_tick = 0, next_scan = 0, scan_started = 0, scan_ms = 0;
    inline bool stand_down = false;
    inline double inactive_since = -1;
    inline int seen_chars = 0, seen_named = 0, seen_crowd = 0, seen_unnamed = 0, seen_unnamed_hidden = 0;
    inline int game_hides_parked = -1;          // -1 unknown, 0 the game leaves unnamed (parked) people visible, 1 hides them
    inline std::set<std::string> said;
    inline std::string last_summary;
    inline bool broken = false;                 // a function or field is missing: do nothing, say why once

    inline void Once(const std::string& s) { if (said.insert(s).second) Log("townsfolk: " + s); }

    // ---- game calls (all reflected, found by name) ----
    inline UObject* Statics()
    {
        static Ref r;
        if (!r.Get()) r.Set(Find(L"/Script/Engine.Default__GameplayStatics"));
        return r.Get();
    }
    inline UObject* BattleApi()
    {
        static Ref r;
        if (!r.Get()) r.Set(Find(L"/Script/EndGame.Default__EndBattleAPI"));
        return r.Get();
    }
    inline UObject* CharacterClass()
    {
        static Ref r;
        if (!r.Get()) r.Set(Find(L"/Script/EndGame.EndCharacterBase"));
        return r.Get();
    }

    struct RawArr { UObject** data; int32_t num, max; };
    // A TArray<AActor*> out parameter: copied out, then the game's allocation freed.
    inline void TakeActors(const Result& r, std::vector<UObject*>& out)
    {
        const uint8_t* p = r.Param(L"OutActors", 16);
        if (!p) return;
        RawArr a;
        std::memcpy(&a, p, sizeof(a));
        for (int32_t i = 0; i < a.num && a.data && i < 4096; ++i) if (a.data[i]) out.push_back(a.data[i]);
        if (a.data) FMemory::Free(a.data);
    }

    inline bool Characters(UObject* world_context, std::vector<UObject*>& out)
    {
        UObject* s = Statics();
        UObject* cls = CharacterClass();
        if (!s || !cls || !world_context) return false;
        const Result r = Call(s, L"GetAllActorsOfClass", {O(L"WorldContextObject", world_context), O(L"ActorClass", cls)});
        if (!r.called) return false;
        TakeActors(r, out);
        return true;
    }

    // The crowd system's name for a person ("" when it has none: not crowd, or parked in the game's pool).
    inline std::wstring CrowdName(UObject* person)
    {
        UObject* api = BattleApi();
        if (!api) return {};
        const Result r = Call(api, L"GetActorName", {O(L"InChara", person)});
        if (!r.called || !r.ret || r.ret->GetElementSize() != int(sizeof(FName))) return {};
        FName n;
        std::memcpy(&n, r.params.data() + r.ret->GetOffset_Internal(), sizeof(FName));
        if (n.GetComparisonIndex() == 0) return {};   // None
        return n.ToString();
    }

    // Plain citizens only: M + a letter (not A: animals) + 4 digits + "_" (MM1400_04_MidgarPlateCitizen04_C,
    // MW2600_01_Ferry1stPassenger01_C, MB2300_00_KalmCitizen00_C); never a unique, staff, shop, soldier or guard class.
    inline bool CitizenClass(UObject* person)
    {
        const std::wstring c = person->GetClassPrivate()->GetName();
        if (c.size() < 8 || c[0] != L'M' || c[1] < L'B' || c[1] > L'Z') return false;
        for (int i = 2; i < 6; ++i) if (c[i] < L'0' || c[i] > L'9') return false;
        if (c[6] != L'_') return false;
        for (const wchar_t* w : {L"Unique", L"Staff", L"Shop", L"Soldier", L"Guard", L"Keibi", L"Shinra"})
            if (c.find(w) != std::wstring::npos) return false;
        return true;
    }

    inline bool Hidden(UObject* a, bool& out) { return GetBool(a, L"bHidden", out); }
    inline bool Colliding(UObject* a) { return Call(a, L"GetActorEnableCollision", {}).Bool(); }

    // ---- the camera: in view or not ----
    struct View { bool ok = false; float at[3]{}, fwd[3]{}; float cos_limit = 0; };
    inline View view;
    inline bool ReadVec(const Result& r, float out[3])
    {
        if (!r.called || !r.ret || r.ret->GetElementSize() != 12) return false;
        std::memcpy(out, r.params.data() + r.ret->GetOffset_Internal(), 12);
        return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
    }
    inline void ReadView(UObject* camera)
    {
        view.ok = false;
        if (!camera) return;
        float rot[3];
        if (!ReadVec(Call(camera, L"GetCameraLocation", {}), view.at)) return;
        if (!ReadVec(Call(camera, L"GetCameraRotation", {}), rot)) return;   // pitch, yaw, roll (degrees)
        float fov = Call(camera, L"GetFOVAngle", {}).Float();
        if (!(fov > 10.f && fov < 170.f)) fov = 90.f;
        const double d2r = 3.14159265358979 / 180.0;
        const double p = rot[0] * d2r, y = rot[1] * d2r;
        view.fwd[0] = float(std::cos(p) * std::cos(y));
        view.fwd[1] = float(std::cos(p) * std::sin(y));
        view.fwd[2] = float(std::sin(p));
        const double half = std::min(89.0, fov * 0.5 + ConeMarginDeg);
        view.cos_limit = float(std::cos(half * d2r));
        view.ok = true;
    }
    // where: 0 in view, 1 out of view, 2 out of view but too close to hide
    inline int Where(UObject* a, bool hiding)
    {
        if (!view.ok) return 0;
        float at[3];
        if (!ReadVec(Call(a, L"K2_GetActorLocation", {}), at)) return 0;
        const float d[3] = {at[0] - view.at[0], at[1] - view.at[1], at[2] - view.at[2]};
        const float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (hiding && dist < MinHideCm) return 2;
        if (dist > FarCm) return 1;
        const float c = dist > 1.f ? (d[0] * view.fwd[0] + d[1] * view.fwd[1] + d[2] * view.fwd[2]) / dist : 1.f;
        if (c >= view.cos_limit) return 0;             // inside the cone
        // outside the cone; while hiding also ask the renderer (a shadow or a mirror still shows them)
        if (hiding && Call(a, L"WasRecentlyRendered", {F(L"Tolerance", 0.5)}).Bool()) return 0;
        return 1;
    }
    inline bool AllOut(const std::vector<Ref>& people, bool hiding)
    {
        for (auto& r : people) if (UObject* a = r.Get()) if (Where(a, hiding) != 1) return false;
        return true;
    }

    // ---- hide and show ----
    inline Piece* PieceOf(UObject* a)
    {
        for (auto& p : pieces) if (p.actor.Same(a) && p.actor.Get()) return &p;
        return nullptr;
    }
    inline void HideActor(UObject* a, UObject* person, const std::string& row)
    {
        if (!a || PieceOf(a)) return;
        bool was = false;
        if (!Hidden(a, was)) { Once("bHidden not readable on " + Narrow(a->GetClassPrivate()->GetName()) + "; left alone"); return; }
        if (was) return;                               // already hidden by the game: not ours to manage
        Piece p;
        p.actor.Set(a);
        p.person = person;
        p.row = row;
        if (!Call(a, L"SetActorHiddenInGame", {B(L"bNewHidden", true)}).called) { Once("SetActorHiddenInGame failed"); broken = true; return; }
        bool now = false;
        p.hid = Hidden(a, now) && now;
        if (!p.hid) { Once("SetActorHiddenInGame did not take; left alone"); return; }
        if (Colliding(a)) {
            Call(a, L"SetActorEnableCollision", {B(L"bNewActorEnableCollision", false)});
            p.collision_off = !Colliding(a);
        }
        pieces.push_back(p);
    }
    inline void HidePerson(UObject* person, const std::string& row)
    {
        HideActor(person, person, row);
        std::vector<UObject*> attached;                // bags, boxes, umbrellas: separate actors attached to them
        TakeActors(Call(person, L"GetAttachedActors", {B(L"bResetArray", true)}), attached);
        for (UObject* x : attached) if (x && x != person) HideActor(x, person, row);
    }
    // Puts back exactly what we changed, if it is still as we left it. False if the game holds the actor now.
    inline void ShowPiece(Piece& p)
    {
        UObject* a = p.actor.Get();
        if (!a) return;
        bool h = false;
        if (p.hid && Hidden(a, h) && h) Call(a, L"SetActorHiddenInGame", {B(L"bNewHidden", false)});
        if (p.collision_off && !Colliding(a)) Call(a, L"SetActorEnableCollision", {B(L"bNewActorEnableCollision", true)});
        p.hid = p.collision_off = false;
    }
    inline int ShowPerson(UObject* person)
    {
        int n = 0;
        for (auto& p : pieces) if (p.person == person && (p.hid || p.collision_off)) { ShowPiece(p); ++n; }
        std::erase_if(pieces, [](const Piece& p) { return !p.hid && !p.collision_off; });
        return n;
    }

    // ---- restore everything now (mod switched off, settings off, unload) ----
    inline void RestoreAll(const char* why = "restore")
    {
        int n = 0, dropped = 0;
        for (auto& p : pieces) {
            UObject* person = p.person;
            // a person parked in the game's pool (unnamed): if the game hides parked people itself, their state is
            // the game's now and showing them would put a pool actor on screen
            if (game_hides_parked == 1 && p.actor.Get() && unnamed_now.count(person)) { ++dropped; continue; }
            if (p.actor.Get()) { ShowPiece(p); ++n; }
        }
        if (!pieces.empty())
            Log("townsfolk: " + std::string(why) + ": " + std::to_string(n) + " actors back" +
                (dropped ? ", " + std::to_string(dropped) + " parked by the game left to it" : std::string()));
        pieces.clear();
        for (auto& [k, g] : groups) g.hidden = false;
        groups.clear(); found.clear(); list.clear(); row_now.clear(); decide_order.clear();
        phase = Idle; cursor = 0;
        share = 0;
    }

    // ---- one scan: fetch, name (sliced), commit, decide (sliced) ----
    inline void StartScan(UObject* world_context, double now)
    {
        std::vector<UObject*> chars;
        const double t0 = Now();
        if (!Characters(world_context, chars)) { Once("GetAllActorsOfClass(EndCharacterBase) unavailable; nothing thinned"); return; }
        list.clear();
        for (UObject* c : chars) list.emplace_back(c);
        found.clear(); row_now.clear(); unnamed_now.clear();
        seen_chars = int(list.size()); seen_named = seen_crowd = seen_unnamed = seen_unnamed_hidden = 0;
        cursor = 0;
        phase = Naming;
        scan_started = now;
        scan_ms = (Now() - t0) * 1000.0;
    }

    inline void NameSome(double t0)
    {
        while (cursor < list.size()) {
            UObject* c = list[cursor++].Get();
            if (c) {
                const std::wstring n = CrowdName(c);
                if (n.empty()) {
                    ++seen_unnamed;
                    unnamed_now.insert(c);
                    if (!PieceOf(c)) { bool h = false; if (Hidden(c, h) && h) ++seen_unnamed_hidden; }
                    row_now[c] = "";
                } else {
                    ++seen_named;
                    const size_t sep = n.find(L"_-_");
                    std::string row = sep == std::wstring::npos ? std::string() : Narrow(n.substr(0, sep));
                    const Row* r = row.empty() ? nullptr : FindRow(row.c_str());
                    if (r) {
                        ++seen_crowd;
                        Group& g = found[row];
                        g.row = r;
                        g.key = KeyOf(*r);
                        g.people.emplace_back(c);
                        if (!CitizenClass(c)) {
                            if (!g.odd) Once("group " + row + " kept: member class " + Narrow(c->GetClassPrivate()->GetName()));
                            g.odd = true;
                        }
                        row_now[c] = row;
                    } else row_now[c] = "";
                }
            }
            if (Now() - t0 >= SliceSeconds) return;
        }
        // commit: carry over what we know about each group
        for (auto& [row, g] : found) {
            if (auto it = groups.find(row); it != groups.end()) { g.hidden = it->second.hidden; g.show_since = it->second.show_since; }
        }
        // a hidden group the game took away entirely: nothing of it to keep
        groups.swap(found);
        found.clear();
        // what we changed: drop what the game took back, mark people whose group no longer wants them (reused, parked)
        if (seen_unnamed > 0) {
            const int verdict = seen_unnamed_hidden > 0 ? 1 : 0;
            if (verdict != game_hides_parked) {
                game_hides_parked = verdict;
                Log("townsfolk: unnamed (pooled) characters: " + std::to_string(seen_unnamed) + ", hidden by the game: " +
                    std::to_string(seen_unnamed_hidden) + (verdict ? " (the game hides its pool: never show a pooled one)" : " (the game leaves its pool visible)"));
            }
        }
        std::set<UObject*> game_took;                                 // people the game showed again itself
        for (auto& p : pieces) {
            UObject* a = p.actor.Get();
            if (!a) { p.hid = p.collision_off = false; continue; }   // gone with its level or the pool
            bool h = false;
            if (p.hid && Hidden(a, h) && !h) {                        // the game showed it: its own now
                p.hid = false;
                if (p.person == p.actor.raw) game_took.insert(p.person);
            }
            if (p.collision_off && Colliding(a)) p.collision_off = false;
            const auto it = row_now.find(p.person);
            const std::string now_row = it == row_now.end() ? std::string("?") : it->second;
            const bool wanted = now_row == p.row && groups.count(now_row) && groups[now_row].hidden;
            if (wanted) p.orphan_since = -1;
            else if (p.orphan_since < 0) p.orphan_since = Now();
        }
        // their bags and boxes go with them
        for (auto& p : pieces) if (p.person != p.actor.raw && game_took.count(p.person)) ShowPiece(p);
        std::erase_if(pieces, [](const Piece& p) { return !p.hid && !p.collision_off; });
        decide_order.clear();
        for (auto& [row, g] : groups) decide_order.push_back(row);
        cursor = 0;
        phase = Deciding;
    }

    inline void DecideSome(double t0, double now)
    {
        // groups: in or out
        while (cursor < decide_order.size()) {
            auto it = groups.find(decide_order[cursor++]);
            if (it == groups.end()) continue;
            Group& g = it->second;
            const bool want = !g.odd && share > 0 && g.key < share;
            if (want) {
                g.show_since = -1;
                if (!g.hidden) {
                    if (AllOut(g.people, true)) {
                        for (auto& r : g.people) if (UObject* a = r.Get()) HidePerson(a, it->first);
                        g.hidden = true;
                    }
                } else {
                    // already in: someone of the group who arrived since (spawned, came into range) follows when unseen
                    for (auto& r : g.people)
                        if (UObject* a = r.Get(); a && !PieceOf(a) && Where(a, true) == 1) HidePerson(a, it->first);
                }
            } else if (g.hidden) {
                if (g.show_since < 0) g.show_since = now;
                const double deadline = stand_down ? StandDownDeadline : ShowDeadline;
                if (now - g.show_since >= deadline || AllOut(g.people, false)) {
                    for (auto& r : g.people) if (UObject* a = r.Get()) ShowPerson(a);
                    g.hidden = false;
                    g.show_since = -1;
                }
            }
            if (Now() - t0 >= SliceSeconds) return;
        }
        // people we hid whose group no longer wants them (reused by the pool for another row, or the row gone)
        for (auto& p : pieces) {
            if (p.orphan_since < 0 || p.person != p.actor.raw) continue;   // persons only; their props follow
            UObject* a = p.actor.Get();
            if (!a) continue;
            if (unnamed_now.count(a)) {
                if (game_hides_parked == 1) { p.hid = false; p.collision_off = false; }   // the pool's now
                continue;                                                              // else wait for a new name
            }
            const double deadline = stand_down ? StandDownDeadline : ShowDeadline;
            if (now - p.orphan_since >= deadline || Where(a, false) == 1) ShowPerson(a);
            if (Now() - t0 >= SliceSeconds) break;
        }
        std::erase_if(pieces, [](const Piece& p) { return !p.hid && !p.collision_off; });
        phase = Idle;
    }

    // Once a frame from the core's safe point.
    //   amount  how bad the weather is: 0 none .. 1 thunderstorm
    //   active  the weather mod runs here (free roam, a weather region, the mod and this part switched on)
    //   hold    change nothing now: a battle, a talk, a scene, a menu
    //   camera  the player's camera manager (also the world context); null while loading
    inline void Tick(double now, double amount, bool active, bool hold, UObject* camera)
    {
        if (broken) return;
        const double dt = last_tick > 0 ? std::clamp(now - last_tick, 0.0, 0.25) : 0.0;
        last_tick = now;
        if (!enabled) { share = target = 0; return; }   // switched off: RestoreAll already put everyone back
        if (active) inactive_since = -1;
        else if (inactive_since < 0) inactive_since = now;
        const bool grace = !active && now - inactive_since < Grace;   // a talk or a short scene: keep things as they are
        stand_down = !active && !grace;
        if (share <= 0 && pieces.empty() && phase == Idle && (!active || amount <= 0)) { groups.clear(); return; }   // no work
        if (hold || grace || !camera) return;
        target = stand_down ? 0.0 : std::clamp(amount, 0.0, 1.0) * MaxShare;
        share = stand_down ? 0.0 : share < target ? std::min(target, share + RampUp * dt) : std::max(target, share - RampDown * dt);

        const double t0 = Now();
        if (phase == Idle) {
            if (now < next_scan) return;
            next_scan = now + ScanEvery;
            StartScan(camera, now);
            return;
        }
        if (phase == Naming) { NameSome(t0); return; }
        if (phase == Deciding) {
            ReadView(camera);   // fresh each frame: three calls
            DecideSome(t0, now);
            int in = 0, people = 0;
            for (auto& [k, g] : groups) if (g.hidden) ++in;
            for (auto& p : pieces) if (p.person == p.actor.raw) ++people;
            char b[200];
            std::snprintf(b, sizeof(b), "share %.2f; %d crowd groups near, %d in; %d people + %zu props hidden",
                          share, int(groups.size()), in, people, pieces.size() - size_t(people));
            if (last_summary != b) {
                static double last_line = -100;
                if (now - last_line > 10) { Log(std::string("townsfolk: ") + b); last_line = now; last_summary = b; }
            }
        }
    }

    inline void SetEnabled(bool on)
    {
        if (enabled == on) return;
        enabled = on;
        if (!on) RestoreAll("switched off");
        share = target = 0;
    }

    inline std::string Status()
    {
        int in = 0, people = 0;
        for (auto& [k, g] : groups) if (g.hidden) ++in;
        for (auto& p : pieces) if (p.person == p.actor.raw) ++people;
        char b[320];
        std::snprintf(b, sizeof(b), "townsfolk: %s%s, share %.2f of %.2f; last scan %d characters, %d named, %d crowd in %zu groups (%d in), %d unnamed (%d hidden by the game); %d people + %zu props hidden; fetch %.2f ms",
                      broken ? "broken" : enabled ? "on" : "off", stand_down ? " (standing down)" : "", share, target,
                      seen_chars, seen_named, seen_crowd, groups.size(), in, seen_unnamed, seen_unnamed_hidden, people,
                      pieces.size() - size_t(people), scan_ms);
        return b;
    }
}

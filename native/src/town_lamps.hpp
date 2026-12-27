// The towns' lamps on a darkened night.
//
// Most regions have no night lighting of their own, so their night is the sunset set darkened (daynight.hpp). The picture's
// exposure stays near the sunset's (a bias of about -16), while the game's lamps are built for its own night sets (+1):
// nearly every placed lamp in every town is 0.1 to 50 lumens, some 130,000 times too weak to see there. They were lit and
// cast nothing (a player's pictures of Kalm on 1.1.2, 2026-12-22; Crow's Nest, Costa del Sol and Gongaga stand the same in
// the tour's). A second kind, the loose lights of Junon and Costa del Sol (10,000 to 400,000 lumens), is built for the
// sunset's exposure and shows by itself.
//
// So while such a night is on screen each weak lamp comes up to the strength at which a lamp reads as one: about 230
// candela at a bias of -15.2, a little more or less by its own, as many stops more or less by the exposure where the
// player stands (an area box included). A lamp already stronger is left as it is. First built as the stops between the
// night sets' exposure and the one on screen, alike for all: Under Junon was pure white (its 20 and 50 lumen spotlights
// stand close to the ground), Costa del Sol 138 against 29. Seven to nine stops under that Costa del Sol's inn was a
// lamp-lit evening (40 to 53), which is what the 230 are taken from (game test 2026-12-23).
// Lamps come on one by one through the dusk and go out through the dawn; by day, at a real night, outside free roam and
// when the mod is off every one has the game's own value back. The lamp's glass follows by its own, smaller step.
//
// Which lights: the point, spot and rect lights of loaded levels with "_Light" in their name (1300-JUNOA_Light,
// 2110-COSTT_Light, ...), the game's lamp levels. Found through the world's StreamingLevels and each level's own actor list, a few
// hundred actors a frame; only lamps within reach of the player are touched.
//
// Dev: town_lamps 0/1, town_lamps_gain <stops>, town_lamps_glass <stops>, town_lamps_cd <candela at -15.2>, town_lamps_spread <0..1>,
// town_lamps_dump 1
#pragma once
#include "reflect.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace WeatherNative { void Log(const std::string& line); double Now(); }

namespace WeatherNative::TownLamps
{
    using namespace R;

    // For one place only, the inn at Costa del Sol (owner, 2026-12-23: "Yes for that one place"). Under Junon, readable
    // without it, was blown out by its spotlights even with one modest strength for all (99 against 24, game test
    // 2026-12-23), so a place gets this only after its own look and the owner's word.
    inline bool enabled = true;
    inline double gain = 0;             // stops on top
    inline double glass_stops = 3;      // the glass, stops at a full night
    inline double goal_cd = 230;        // the strength a lamp of OwnRef candela comes up to at a bias of EvRef
    inline double spread = 0.35;        // how much of the difference between two lamps' own strengths is kept (in stops)
    inline double reach_cm = 15000;
    inline const double EvRef = -15.2, OwnRef = 0.8;

    struct Glass { Ref mid; float own[4]{}; };
    struct Lamp {
        Ref comp;
        float own = 0;           // the game's intensity
        double cd = 0;           // the same in candela at the middle of its beam
        float at[3]{};
        double turn = 0;         // its moment in the dusk, 0 to 1
        double sent = 0;         // stops on it now; 0 = the game's own
        double less = 0;         // and stops off the light for the leader beside it (Near)
        std::vector<Glass> glass;
    };
    struct Level { Ref level; std::wstring name; std::vector<Lamp> lamps; size_t cursor = 0; bool done = false; int actors = 0; };
    inline std::vector<Level> levels;
    inline double look_at = -100, said_at = -100;
    inline size_t walk_level = 0, walk_lamp = 0;
    inline bool dump_next = false, layout_bad = false;
    inline int lit = 0;

    struct Arr { UObject** data = nullptr; int32_t num = 0, max = 0; };

    // A level's own actor list. It is not a reflected field; it stands before OwningWorld, two arrays ahead (UE 4.26:
    // Actors, ActorsForGC, OwningWorld). Checked before use: sane sizes, and every actor seen has this level as its outer.
    inline bool ActorList(UObject* level, Arr& out)
    {
        const Field f = Resolve(level, L"OwningWorld");
        if (!f.ok()) return false;
        const uint8_t* p = reinterpret_cast<const uint8_t*>(level) + f.container + f.prop->GetOffset_Internal() - 0x20;
        std::memcpy(&out, p, sizeof(Arr));
        if (out.num < 0 || out.max < out.num || out.max > 500000 || (out.num > 0 && !out.data)) return false;
        int seen = 0;
        for (int32_t i = 0; i < out.num && seen < 8; ++i)
            if (UObject* a = out.data[i]) { if (a->GetOuterPrivate() != level) return false; ++seen; }
        return true;
    }
    inline UObject* World(UObject* pawn)
    {
        UObject* level = pawn ? pawn->GetOuterPrivate() : nullptr;
        if (!level) return nullptr;
        UObject** w = ObjectField(level, L"OwningWorld");
        return w ? *w : nullptr;
    }
    // less: stops taken off the light alone, for somebody right beside it (Near)
    inline void Send(Lamp& l, double stops, double less = 0)
    {
        UObject* c = l.comp.Get();
        if (!c) return;
        const double mul = std::exp2(stops - less);
        Call(c, L"SetIntensity", {F(L"NewIntensity", stops == 0 ? double(l.own) : double(l.own) * mul)});
        const double g = stops == 0 ? 1.0 : std::exp2(std::min(stops, glass_stops + 1.4 * less));   // a lamp turned down for the one beside it glows itself, or it looks switched off
        for (auto& m : l.glass) if (UObject* mid = m.mid.Get()) {
            const float v[4] = {float(m.own[0] * g), float(m.own[1] * g), float(m.own[2] * g), m.own[3]};
            Call(mid, L"SetVectorParameterValue", {N(L"ParameterName", L"ExternalEmissiveContext"), Struct(L"Value", v, 16)});
        }
        l.sent = stops;
        l.less = stops == 0 ? 0.0 : less;
    }
    inline void RestoreAll()
    {
        int n = 0;
        for (auto& lv : levels) for (auto& l : lv.lamps) if (l.sent != 0) { Send(l, 0); ++n; }
        if (n) Log("town lamps: " + std::to_string(n) + " back as the game had them");
        levels.clear();
        look_at = -100;
        walk_level = walk_lamp = 0;
        lit = 0;
    }

    // A lamp lit for what lies some metres off burns whoever stands against it white (Cloud at a lantern of Costa's inn,
    // game test 2026-12-23: 40 cm is 5 stops over 2.5 m). So the light, not its glass, comes down as the leader comes close.
    // dev: town_lamps_near <cm> <most stops>
    inline double near_cm = 280, near_most = 5;
    inline double Near(const Lamp& l, const float at[3])
    {
        const double up = std::max(0.0, std::abs(double(l.at[2] - at[2])) - 80.0);   // a body reaches some 80 cm up and down from its middle
        const double d = std::max(30.0, std::hypot(double(l.at[0] - at[0]), double(l.at[1] - at[1]), up));
        return d >= near_cm ? 0.0 : std::min(near_most, 2 * std::log2(near_cm / d));
    }

    // the stops a lamp needs at an exposure bias on screen
    inline double Stops(const Lamp& l, double ev)
    {
        const double own = std::max(l.cd, 1e-3);
        const double goal = goal_cd * std::exp2(std::clamp(spread * std::log2(own / OwnRef), -1.3, 1.0));
        return std::clamp(std::log2(goal / own) + EvRef - ev + gain, 0.0, 20.0);
    }

    inline void Take(Level& lv, UObject* actor, UObject* comp)
    {
        Lamp l;
        l.comp.Set(comp);
        if (!GetFloat(comp, L"Intensity", l.own) || l.own <= 0) return;
        const uint8_t* u = At<uint8_t>(comp, L"IntensityUnits");   // 0 unitless (625 to the candela), 1 candela, 2 lumens
        // (lumens spread over a spotlight's cone, as the engine does it; over the whole sphere for the others)
        float cone = 0;
        const bool spot = comp->GetClassPrivate()->GetName() == L"SpotLightComponent" && GetFloat(comp, L"OuterConeAngle", cone);
        const double sr = spot ? 6.28319 * (1.0 - std::cos(std::clamp(double(cone), 1.0, 80.0) * 0.0174533)) : 12.566;
        l.cd = l.own * (!u || *u == 0 ? 1.0 / 625.0 : *u == 1 ? 1.0 : 1.0 / sr);
        UObject** root = ObjectField(actor, L"RootComponent");
        if (const float* p = root && *root ? At<float>(*root, L"RelativeLocation") : nullptr) std::memcpy(l.at, p, 12);
        l.turn = double((uint32_t(reinterpret_cast<uintptr_t>(comp) >> 4) * 2654435761u) >> 16) / 65535.0;
        if (root && *root) if (Arr* m = At<Arr>(*root, L"OverrideMaterials"); m && m->num > 0 && m->num < 64 && m->data)
            for (int32_t i = 0; i < m->num; ++i) {
                UObject* mid = m->data[i];
                if (!mid || mid->GetClassPrivate()->GetName() != L"MaterialInstanceDynamic") continue;
                const Result r = Call(mid, L"K2_GetVectorParameterValue", {N(L"ParameterName", L"ExternalEmissiveContext")});
                const uint8_t* v = r.Param(L"ReturnValue", 16);
                if (!v) continue;
                Glass g;
                std::memcpy(g.own, v, 16);
                if (g.own[0] + g.own[1] + g.own[2] <= 0) continue;
                g.mid.Set(mid);
                l.glass.push_back(g);
            }
        lv.lamps.push_back(std::move(l));
    }
    // a slice of one level's actors
    inline void Search(Level& lv, double until)
    {
        static std::unordered_map<UClass*, int> kind;   // 0 no light, 1 a light component
        UObject* level = lv.level.Get();
        Arr a;
        if (!level || !ActorList(level, a)) { lv.done = true; return; }
        lv.actors = a.num;
        auto light = [&](UObject* c) {
            UClass* k = c->GetClassPrivate();
            auto it = kind.find(k);
            if (it == kind.end()) {
                const auto n = k->GetName();
                it = kind.emplace(k, n == L"PointLightComponent" || n == L"SpotLightComponent" || n == L"RectLightComponent" ? 1 : 0).first;
            }
            return it->second == 1;
        };
        for (int k = 0; lv.cursor < size_t(a.num); ++k) {
            if ((k & 15) == 15 && Now() > until) return;
            UObject* actor = a.data[lv.cursor++];
            if (!actor) continue;
            if (UObject** lc = ObjectField(actor, L"LightComponent"); lc && *lc && light(*lc)) { Take(lv, actor, *lc); continue; }
            for (const wchar_t* list : {L"InstanceComponents", L"BlueprintCreatedComponents"}) {
                Arr* cs = At<Arr>(actor, list);
                if (!cs || cs->num <= 0 || cs->num > 512 || !cs->data) continue;
                const Arr copy = *cs;
                for (int32_t i = 0; i < copy.num; ++i) if (UObject* c = copy.data[i]; c && light(c)) Take(lv, actor, c);
            }
        }
        lv.done = true;
        int glass = 0;
        for (auto& l : lv.lamps) glass += int(l.glass.size());
        if (!lv.lamps.empty()) Log("town lamps: " + Narrow(lv.name) + ": " + std::to_string(lv.lamps.size()) + " lamps, " + std::to_string(glass) + " glasses among " + std::to_string(lv.actors) + " actors");
    }
    // Only the places looked at in the game, one by one: raised everywhere alike, the lamps made some towns white (game
    // test 2026-12-23; the owner the same day: "raising all the lights everywhere like that was always going to cause
    // problems"). Everywhere else they stay as the game has them. dev: town_lamps_all 1
    inline bool all_places = false;
    inline std::vector<std::wstring> places = {L"2110-COSTT"};
    // the inn: lamps within this many cm of its middle, whole up to there. dev: town_lamps_zone "<x> <y> <radius>"
    inline double zone[3] = {203300, -105250, 2600};
    inline bool InZone(const float p[3]) { return all_places || (zone[2] > 0 && std::hypot(p[0] - zone[0], p[1] - zone[1]) < zone[2]); }
    inline bool Listed(const std::wstring& name)
    {
        return all_places || std::any_of(places.begin(), places.end(), [&](const std::wstring& p) { return name.rfind(p, 0) == 0; });
    }
    inline void Look(UObject* pawn)
    {
        UObject* world = World(pawn);
        Arr* s = world ? At<Arr>(world, L"StreamingLevels") : nullptr;
        if (!s || s->num < 0 || s->num > 50000 || !s->data) { static bool said = false; if (!said) { said = true; Log("town lamps: no list of streaming levels; the lamps stay as they are"); } return; }
        levels.erase(std::remove_if(levels.begin(), levels.end(), [](Level& l) { return !l.level.Get(); }), levels.end());
        for (int32_t i = 0; i < s->num; ++i) {
            UObject* st = s->data[i];
            UObject** ll = st ? ObjectField(st, L"LoadedLevel") : nullptr;
            if (!ll || !*ll) continue;
            static std::unordered_map<UObject*, Ref> no;   // levels looked at and turned down
            if (auto it = no.find(*ll); it != no.end()) { if (it->second.Get() == *ll) continue; no.erase(it); }
            if (std::any_of(levels.begin(), levels.end(), [&](Level& l) { return l.level.Same(*ll); })) continue;
            UObject* w = (*ll)->GetOuterPrivate();
            const std::wstring name = w ? std::wstring(w->GetName()) : std::wstring();
            if (name.find(L"_Light") == std::wstring::npos || !Listed(name)) { no.emplace(*ll, Ref(*ll)); continue; }
            Level l;
            l.level.Set(*ll);
            l.name = name;
            levels.push_back(std::move(l));
        }
    }

    // night: the clock's share of night; dressed: a darkened night (no night set of its own) is on screen;
    // ev: the exposure bias on screen where the player stands
    inline void Tick(double now, UObject* (*pawn)(), double night, bool active, bool dressed, double ev)
    {
        if (!enabled) { if (!levels.empty()) RestoreAll(); return; }
        const bool on = active && dressed && night > 0.1 && !std::isnan(ev);
        if (!on && lit == 0) return;
        const double until = now + 0.0004;   // 0.4 ms of searching a frame
        UObject* p = nullptr;
        if (on && now - look_at >= 3) { look_at = now; p = pawn(); if (p) Look(p); }
        if (on) for (auto& lv : levels) if (!lv.done) { Search(lv, until); break; }
        static float at[3]{};
        static double at_at = -100;
        static double last = -1;
        const double dt = last < 0 ? 0.0 : std::clamp(now - last, 0.0, 0.1);
        last = now;
        if (now - at_at >= (lit > 0 ? 0.1 : 0.5)) {
            at_at = now;
            if (!p) p = pawn();
            if (p) if (const Result r = Call(p, L"K2_GetActorLocation", {}); const uint8_t* q = r.Param(L"ReturnValue", 12)) std::memcpy(at, q, 12);
        }
        // a walk over the lamps, up to 1,500 looked at and 24 written a frame (160 when they go back)
        int looked = 0, sent = 0, change = 0;
        size_t total = 0;
        for (auto& lv : levels) total += lv.lamps.size();
        const size_t budget = std::min<size_t>(total, 1500);
        const int most = on ? 24 : 160;   // back to the game's own at once: a real night takes the raised ones for white
        while (size_t(looked) < budget && sent < most) {
            if (walk_level >= levels.size()) { walk_level = 0; walk_lamp = 0; if (levels.empty()) break; }
            Level& lv = levels[walk_level];
            if (walk_lamp >= lv.lamps.size()) { ++walk_level; walk_lamp = 0; if (total == 0) break; continue; }
            Lamp& l = lv.lamps[walk_lamp++];
            ++looked;
            double want = 0, less = 0;
            if (on && night >= 0.15 + 0.45 * l.turn - (l.sent != 0 ? 0.05 : 0.0)) {
                const double dx = l.at[0] - at[0], dy = l.at[1] - at[1], dz = l.at[2] - at[2];
                const double r = l.sent != 0 ? reach_cm * 1.2 : reach_cm;
                if (dx * dx + dy * dy + dz * dz < r * r && InZone(l.at)) { want = Stops(l, ev); less = Near(l, at); }
            }
            if (want != 0 && l.sent != 0) {
                const double step = 7 * dt;   // stops a frame: eased, a runner comes up in under half a second
                less = std::clamp(less, l.less - step, l.less + step);
                if (std::abs(want - l.sent) < 0.2) { if (std::abs(less - l.less) < 0.02) continue; want = l.sent; }
            } else if (want == l.sent) continue;
            if (!l.comp.Get()) { l.sent = 0; continue; }
            change += (l.sent == 0) ? 1 : want == 0 ? -1 : 0;
            Send(l, want, less);
            ++sent;
        }
        lit = std::max(0, lit + change);
        if (!on && lit > 0 && looked && sent == 0) { lit = 0; for (auto& lv : levels) for (auto& l : lv.lamps) if (l.sent != 0 && l.comp.Get()) ++lit; }
        if (sent && now - said_at > 20) { said_at = now; Log("town lamps: " + std::to_string(lit) + " of " + std::to_string(total) + " raised, exposure here " + std::to_string(ev).substr(0, 6)); }
        if (dump_next) {
            dump_next = false;
            for (auto& lv : levels) for (auto& l : lv.lamps) {
                const double d = std::hypot(double(l.at[0] - at[0]), double(l.at[1] - at[1])) / 100;
                if (d < 40) Log("town lamps: " + Narrow(lv.name) + " " + NameOf(l.comp.Get()).substr(0, 220) + " own " + std::to_string(l.own) + ", " + std::to_string(l.cd) + " cd, " + std::to_string(int(d)) + " m, at " + std::to_string(int(l.at[0])) + " " + std::to_string(int(l.at[1])) + " " + std::to_string(int(l.at[2])) + ", stops " + std::to_string(l.sent) + ", less " + std::to_string(l.less) + ", glass " + std::to_string(l.glass.size()));
            }
        }
    }

    inline bool Setting(const std::string& k, const std::string& v)
    {
        const double d = std::atof(v.c_str());
        if (k == "town_lamps") { enabled = d != 0; return true; }
        if (k == "town_lamps_gain") { gain = std::clamp(d, -10.0, 10.0); return true; }
        if (k == "town_lamps_glass") { glass_stops = std::clamp(d, 0.0, 18.0); for (auto& lv : levels) for (auto& l : lv.lamps) if (l.sent != 0) Send(l, l.sent, l.less); return true; }
        if (k == "town_lamps_cd") { goal_cd = std::clamp(d, 1.0, 100000.0); return true; }
        if (k == "town_lamps_all") { all_places = d != 0; RestoreAll(); return true; }
        if (k == "town_lamps_zone") { std::sscanf(v.c_str(), "%lf %lf %lf", &zone[0], &zone[1], &zone[2]); return true; }
        if (k == "town_lamps_near") { std::sscanf(v.c_str(), "%lf %lf", &near_cm, &near_most); near_cm = std::clamp(near_cm, 1.0, 2000.0); near_most = std::clamp(near_most, 0.0, 8.0); return true; }
        if (k == "town_lamps_spread") { spread = std::clamp(d, 0.0, 1.0); return true; }
        if (k == "town_lamps_dump") { dump_next = true; return true; }
        return false;
    }
}

// Headlights on the buggy at night.
//
// The buggy's blueprint (VE0024_00_Buggy_Standard, and _01_Buggy_Clean from it) carries six spot lights on bones of
// the same name; L_LightA_a and R_LightA_a sit in the headlamps. The game leaves all six at intensity 1 (unitless),
// attenuation 1000 and shadows on: switched on, lighting nothing (game test 2026-12-13, Corel desert at night).
//
// What this does: while the player rides the buggy (the player controller's ActiveVehicleCoordinator is the buggy's,
// and its VehicleChara the buggy) and the day/night clock says night, the two headlamps get a road light: 15000
// unitless, 50 m reach, cones 25/60, 4300 K, no shadows (a shadowed spot costs 0.5-1.5 ms a frame on a laptop) and no
// volumetric haze (with it the beam was a white fog bank in front of the camera). Matched on screen at the Corel
// desert waypoint at 23:00: the sand lit 10-40 m ahead, nothing white (200000 burned the ground white; 1e7 flooded the
// screen). The strength follows the night's share, so they come on through dusk and go at dawn. Off the buggy, by day
// or when the mod is off, each lamp gets back the values read from it before the first change.
//
// Cost: one read of the controller every 2 s; a few setters when the strength moves by more than 3 %.
#pragma once
#include "reflect.hpp"
#include "wet_extra.hpp"   // R::PartyMembers
#include <vector>

#include <algorithm>
#include <cmath>
#include <string>

namespace WeatherNative
{
    void Log(const std::string& line);
}

namespace WeatherNative::Headlights
{
    using namespace R;

    inline bool enabled = true;           // setting "headlights"
    inline double intensity = 15000;      // dev: "headlights_intensity"

    struct Lamp {
        Ref c;
        float intensity = 1, radius = 1000, inner = 0, outer = 0, temp = 6500, scatter = 1;
        bool shadows = true, use_temp = false, has_inner = false, has_outer = false, saved = false;
    };
    inline Lamp lamps[2];
    inline Ref buggy;
    inline double read_at = -100, sent = -1;
    inline bool riding = false;

    inline void Save(Lamp& l, UObject* c)
    {
        l.c.Set(c);
        GetFloat(c, L"Intensity", l.intensity);
        GetFloat(c, L"AttenuationRadius", l.radius);
        l.has_inner = GetFloat(c, L"InnerConeAngle", l.inner);
        l.has_outer = GetFloat(c, L"OuterConeAngle", l.outer);
        GetFloat(c, L"Temperature", l.temp);
        GetFloat(c, L"VolumetricScatteringIntensity", l.scatter);
        GetBool(c, L"CastShadows", l.shadows);
        GetBool(c, L"bUseTemperature", l.use_temp);
        l.saved = true;
    }
    inline void Put(const Lamp& l)   // the game's own values back on the lamp
    {
        if (UObject* c = l.c.Get(); c && l.saved) {
            Call(c, L"SetIntensity", {F(L"NewIntensity", l.intensity)});
            Call(c, L"SetAttenuationRadius", {F(L"NewRadius", l.radius)});
            if (l.has_inner) Call(c, L"SetInnerConeAngle", {F(L"NewInnerConeAngle", l.inner)});
            if (l.has_outer) Call(c, L"SetOuterConeAngle", {F(L"NewOuterConeAngle", l.outer)});
            Call(c, L"SetTemperature", {F(L"NewTemperature", l.temp)});
            Call(c, L"SetUseTemperature", {B(L"bNewValue", l.use_temp)});
            Call(c, L"SetVolumetricScatteringIntensity", {F(L"NewIntensity", l.scatter)});
            Call(c, L"SetCastShadows", {B(L"bNewValue", l.shadows)});
        }
    }
    inline void Restore(Lamp& l) { Put(l); l = Lamp{}; }
    inline void RestoreAll()
    {
        const bool any = lamps[0].saved || lamps[1].saved;
        for (auto& l : lamps) Restore(l);
        if (any) Log("headlights: the buggy's lamps back as the game had them");
        buggy.Clear();
        sent = -1;
    }
    inline void Dress(Lamp& l)
    {
        UObject* c = l.c.Get();
        if (!c) return;
        Call(c, L"SetAttenuationRadius", {F(L"NewRadius", 5000.0)});
        Call(c, L"SetInnerConeAngle", {F(L"NewInnerConeAngle", 25.0)});
        Call(c, L"SetOuterConeAngle", {F(L"NewOuterConeAngle", 60.0)});
        Call(c, L"SetTemperature", {F(L"NewTemperature", 4300.0)});
        Call(c, L"SetUseTemperature", {B(L"bNewValue", true)});
        Call(c, L"SetVolumetricScatteringIntensity", {F(L"NewIntensity", 0.0)});
        Call(c, L"SetCastShadows", {B(L"bNewValue", false)});
    }

    // The buggy the player rides, or null.
    inline UObject* Ridden(UObject* ctx)
    {
        static Ref statics;
        if (!statics.Get()) statics.Set(Find(STR("/Script/Engine.Default__GameplayStatics")));
        if (!statics.Get() || !ctx) return nullptr;
        // the two fields by offset, found once (a lookup by name walks the controller's properties: up to 8 ms)
        static Ref pc_ref;
        static UClass* pc_cls = nullptr;
        static std::ptrdiff_t coord_off = -1, chara_off = -1;
        UObject* pc = pc_ref.Get();
        if (!pc) { pc = Call(statics.Get(), L"GetPlayerController", {O(L"WorldContextObject", ctx), I(L"PlayerIndex", 0)}).Object(); pc_ref.Set(pc); }
        if (!pc) return nullptr;
        if (pc->GetClassPrivate() != pc_cls) {
            pc_cls = pc->GetClassPrivate();
            UObject** f = ObjectField(pc, L"ActiveVehicleCoordinator");
            coord_off = f ? reinterpret_cast<uint8_t*>(f) - reinterpret_cast<uint8_t*>(pc) : -1;
        }
        if (coord_off < 0) return nullptr;
        UObject* coord = *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(pc) + coord_off);
        if (!coord || coord->GetClassPrivate()->GetName().find(L"Buggy") == std::wstring::npos) return nullptr;
        if (chara_off < 0) {
            UObject** v = ObjectField(coord, L"VehicleChara");
            if (!v) return nullptr;
            chara_off = reinterpret_cast<uint8_t*>(v) - reinterpret_cast<uint8_t*>(coord);
        }
        return *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(coord) + chara_off);
    }

    // night: 0 by day, 1 at night (the day/night clock's share of night); active: free roam with the mod on
    // k: the exposure's share (Director: 2^(reference bias - bias on screen)), so the beam looks the same at every night
    inline void Tick(double now, UObject* (*pawn)(), double night, bool active, double k)
    {
        if (!enabled || !active) { if (buggy.Get() || lamps[0].saved || lamps[1].saved) RestoreAll(); return; }
        if (now - read_at >= 2) {
            read_at = now;
            UObject* b = Ridden(pawn());   // the pawn read here only: it is a call into the game
            if (b != buggy.Get()) {
                for (auto& l : lamps) Restore(l);
                buggy.Clear();
                sent = -1;
                if (b) {
                    buggy.Set(b);
                    UObject** l = ObjectField(b, L"L_LightA_a");
                    UObject** r = ObjectField(b, L"R_LightA_a");
                    Log(std::string("headlights: riding ") + Narrow(b->GetName()) + ", lamps " + (l && *l ? "L" : "-") + (r && *r ? "R" : "-"));
                    if (l && *l) Save(lamps[0], *l);
                    if (r && *r) Save(lamps[1], *r);
                }
            }
        }
        if (!buggy.Get()) return;
        // on from a fifth of the way into the night, full by four fifths
        const double s = std::clamp((night - 0.2) / 0.6, 0.0, 1.0);
        const double want = s <= 0 ? -1.0 : intensity * k * s * s * (3 - 2 * s);
        if (want < 0) {
            if (sent >= 0) { for (auto& l : lamps) Put(l); sent = -1; Log("headlights: off (day)"); }
            return;
        }
        if (sent >= 0 && std::abs(want - sent) <= 0.03 * std::max(sent, 1.0)) return;
        for (auto& l : lamps) {
            UObject* c = l.c.Get();
            if (!c) continue;
            if (sent < 0) Dress(l);
            Call(c, L"SetIntensity", {F(L"NewIntensity", want)});
        }
        if (sent < 0) Log("headlights: on");
        sent = want;
    }

    inline bool Setting(const std::string& k, const std::string& v)
    {
        if (k == "headlights") { enabled = std::atof(v.c_str()) != 0; return true; }
        if (k == "headlights_intensity") { intensity = std::max(0.0, std::atof(v.c_str())); sent = -2; return true; }
        return false;
    }
}

// Red XIII's tail flame: a small soft light at night.
//
// The flame is an effect with no light of its own: his actor carries no light component (game test 2026-12-13, Corel
// desert at night). This spawns one point light and attaches it to the flame's bone while it is night and he walks in
// free roam: orange (255,120,40), no shadows, no haze, 8 m reach, strength by the night's share. A light component
// added to his own actor drew nothing; the game's lights need large values: 150,000 candela gives a small warm pool at
// his feet, 1,000,000 a bright one, 3,000 nothing visible (game test 2026-12-13, Corel desert at 23 h). It is
// taken off by day, on the buggy (he rides inside it), outside free roam and when the mod is off; a new actor (a
// costume change, a load) gets a new one. Cost: the party read every 2 s (the party API, a few microseconds).
namespace WeatherNative::TailLight
{
    using namespace R;

    inline bool enabled = true;          // setting "tail_light"
    // 75,000 (from 150,000): at a real night (Bill's Ranch, 23 h) the ground under the flame burnt out white, 1,906
    // near-white pixels around him against 45 at half, with a clear warm pool kept; on a dressed night (Corel desert)
    // the pool is soft at both (game test 2026-12-17). 40,000 was weaker than wanted. The old look: 150000.
    inline double intensity = 75000;     // candela; setting/dev: "tail_light_intensity"
    inline double radius = 800;          // dev: "tail_light_radius"
    inline float offset[3] = {0, 0, 0};  // cm from the flame's bone, in the bone's axes; dev: "tail_light_offset x y z"
    inline double source = 0;            // cm, the light's source radius (softer close by); dev: "tail_light_source"
    // The light never comes nearer the ground than this: when he sits or crouches with the party gathered, the flame
    // is a hand above the dirt and the pool under it burnt out white at half the strength too (Bill's Ranch at a real
    // night, game test 2026-12-17: 234 near-white pixels around him against 6 with the light off; standing alone it
    // was 45). The light is held this far above his feet, straight up from the flame. 0 = at the flame always.
    inline double floor_cm = 70;         // dev: "tail_light_floor"
    inline bool lifted = false;
    inline const wchar_t* bone_name = nullptr;
    inline Ref who, comp, actor;   // a spawned PointLight: a light component added to him drew nothing (game test 2026-12-13)
    inline double read_at = -100, sent = -1;

    inline void Remove()
    {
        if (UObject* a = actor.Get()) { Call(a, L"K2_DestroyActor", {}); Log("tail light: off"); }
        actor.Clear();
        comp.Clear();
        sent = -1;
    }
    inline void RestoreAll() { Remove(); who.Clear(); }

    inline UObject* Make(UObject* actor)
    {
        UObject** mesh = ObjectField(actor, L"Mesh");
        if (!mesh || !*mesh) return nullptr;
        const wchar_t* bone = nullptr;
        for (const wchar_t* b : {L"C_FireA_a", L"C_FireA_End", L"Attach_Fire01"})
            if (Call(*mesh, L"DoesSocketExist", {N(L"InSocketName", b)}).Bool()) { bone = b; break; }
        if (!bone) { static bool said = false; if (!said) { said = true; Log("tail light: no flame bone on " + Narrow(actor->GetName())); } return nullptr; }
        UObject* la = SkyExtras::Spawn(L"/Script/Engine.PointLight", L"LightComponent");
        UObject** lc = la ? ObjectField(la, L"LightComponent") : nullptr;
        if (!lc || !*lc) { if (la) Call(la, L"K2_DestroyActor", {}); return nullptr; }
        UObject* c = *lc;
        TailLight::actor.Set(la);
        bone_name = bone;
        Call(c, L"K2_AttachToComponent", {O(L"Parent", *mesh), N(L"SocketName", bone), Byte(L"LocationRule", 2),
            Byte(L"RotationRule", 2), Byte(L"ScaleRule", 1), B(L"bWeldSimulatedBodies", false)});
        Call(c, L"SetCastShadows", {B(L"bNewValue", false)});
        Call(c, L"SetVolumetricScatteringIntensity", {F(L"NewIntensity", 0.0)});
        Call(c, L"SetIntensityUnits", {Byte(L"NewIntensityUnits", 1)});   // candela
        Call(c, L"SetAttenuationRadius", {F(L"NewRadius", radius)});
        if (offset[0] != 0 || offset[1] != 0 || offset[2] != 0)
            Call(c, L"K2_SetRelativeLocation", {V(L"NewLocation", offset[0], offset[1], offset[2]), B(L"bSweep", false), B(L"bTeleport", true)});
        if (source > 0) { Call(c, L"SetSourceRadius", {F(L"bNewValue", float(source))}); Call(c, L"SetSoftSourceRadius", {F(L"bNewValue", float(source))}); }
        const float col[4] = {1.0f, 120 / 255.0f, 40 / 255.0f, 1.f};
        Call(c, L"SetLightColor", {Struct(L"NewLightColor", col, 16), B(L"bSRGB", true)});
        Call(c, L"SetIntensity", {F(L"NewIntensity", 0.0)});
        Log("tail light: on " + Narrow(actor->GetName()) + " at " + Narrow(bone));
        return c;
    }

    inline void Tick(double now, double night, bool active, double k)
    {
        if (!enabled || !active) { if (comp.Get()) Remove(); return; }
        if (now - read_at >= 2) {
            read_at = now;
            UObject* red = nullptr;
            std::vector<UObject*> party;
            if (PartyMembers(party))
                for (UObject* m : party) if (m->GetClassPrivate()->GetName().rfind(L"PC0004", 0) == 0) { red = m; break; }
            if (red != who.Get()) { Remove(); who.Clear(); if (red) who.Set(red); }
        }
        UObject* red = who.Get();
        const double s = std::clamp((night - 0.2) / 0.6, 0.0, 1.0);
        const double want = intensity * k * s * s * (3 - 2 * s);
        if (!red || want <= 0) { if (comp.Get()) Remove(); return; }
        if (!comp.Get()) { UObject* c = Make(red); if (!c) { who.Clear(); return; } comp.Set(c); lifted = false; }
        if (floor_cm > 0 || lifted) {
            UObject** mesh = ObjectField(red, L"Mesh");
            const Result at = mesh && *mesh && bone_name ? Call(*mesh, L"GetSocketLocation", {N(L"InSocketName", bone_name)}) : Result{};
            const Result feet = mesh && *mesh ? Call(*mesh, L"K2_GetComponentLocation", {}) : Result{};
            const uint8_t* a = at.called ? at.Param(L"ReturnValue", 12) : nullptr;
            const uint8_t* f = feet.called ? feet.Param(L"ReturnValue", 12) : nullptr;
            if (a && f) {
                float p[3], g[3];
                std::memcpy(p, a, 12); std::memcpy(g, f, 12);
                const float low = g[2] + float(floor_cm);
                if (floor_cm > 0 && p[2] < low) {
                    Call(comp.Get(), L"K2_SetWorldLocation", {V(L"NewLocation", p[0], p[1], low), B(L"bSweep", false), B(L"bTeleport", true)});
                    if (!lifted) lifted = true;
                    if (static bool said = false; !said) { said = true; Log("tail light: held " + std::to_string(int(floor_cm)) + " cm above the ground (the flame is lower)"); }
                } else if (lifted) {
                    Call(comp.Get(), L"K2_SetRelativeLocation", {V(L"NewLocation", offset[0], offset[1], offset[2]), B(L"bSweep", false), B(L"bTeleport", true)});
                    lifted = false;
                }
            }
        }
        if (sent >= 0 && std::abs(want - sent) <= 0.03 * std::max(sent, 1.0)) return;
        Call(comp.Get(), L"SetIntensity", {F(L"NewIntensity", want)});
        sent = want;
    }

    inline bool Setting(const std::string& k, const std::string& v)
    {
        if (k == "tail_light") { enabled = std::atof(v.c_str()) != 0; return true; }
        if (k == "tail_light_intensity") { intensity = std::max(0.0, std::atof(v.c_str())); sent = -1; return true; }
        if (k == "tail_light_radius") { radius = std::max(0.0, std::atof(v.c_str())); Remove(); return true; }
        if (k == "tail_light_offset") { float x = 0, y = 0, z = 0; if (std::sscanf(v.c_str(), "%f %f %f", &x, &y, &z) == 3) { offset[0] = x; offset[1] = y; offset[2] = z; Remove(); } return true; }
        if (k == "tail_light_floor") { floor_cm = std::max(0.0, std::atof(v.c_str())); return true; }
        if (k == "tail_light_source") { source = std::max(0.0, std::atof(v.c_str())); Remove(); return true; }
        return false;
    }
}

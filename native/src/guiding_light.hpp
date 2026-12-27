// The guiding light: Aerith's Fleeting Familiar, called up on foot to light the way on a dark night.
//
// The owner's idea (2026-12-22). In battle the familiar is one effect of the game's, a glowing butterfly that Aerith's
// charged Tempest calls (FX_PC0003_SAttack_Servant_01, bound by the status AerithAssist). Its own light is made for a
// battle's exposure and far too weak here, so the light is ours: one point light like Red XIII's tail light, which the
// effect rides on. It flies beside and a little ahead of the player, above head height (a light close to the ground
// burns it white), and drifts as it goes.
//
// Called and sent away with a key (U) or by pressing both sticks at once (Hide Field Icons has the free D-pad button). Only while the player walks
// rides or fights in free roam (in a fight it goes to the character in control): a scene or the buggy sends it away for as
// long, and it comes back after.
//
// Its brightness is the player's to choose, in the settings window (owner, 2026-12-23): guiding_light_level 0 (off), 0.3, 1, 3.
// It follows the character the player controls (the player's pawn, asked for each frame), whoever that is.
//
// Aerith calls it (owner, 2026-12-23: "I'd like it if Aerith did an animation when we summon the familiar and if it travelled
// over to the leading character from her"): with her near and free she plays the casting gesture the game has for her out of
// battle (N_MagCure01), the butterfly leaves her raised hand where that gesture lets the magic go, and it flies over to the
// character in control. In a fight or on a chocobo it leaves her without the gesture; without her it comes from the
// leader's own hands, as before.
//
// Dev: guiding_light_cast "<motion> <bone> <release s>", guiding_light_trip <s>. guiding_light 0/1 (off / on), guiding_light_call 0/1, guiding_light_cd <candela>, guiding_light_radius <cm>,
// guiding_light_color <r> <g> <b>, guiding_light_at <ahead> <right> <up> (cm), guiding_light_scale <x>,
// guiding_light_fx 0/1 (0: the light alone, a faint glow with nothing to see), guiding_light_key <letter>
#pragma once
#include "reflect.hpp"
#include "sky_extras.hpp"   // Spawn, CameraView
#include "wet_extra.hpp"    // PartyMembers
#include <Windows.h>
#include <Xinput.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace WeatherNative { void Log(const std::string& line); RC::Unreal::UObject* AssetReady(const std::string& path); bool AssetFailed(const std::string& path); }

namespace WeatherNative::GuidingLight
{
    using namespace R;

    inline const std::string Effect = "/Game/Effect/Character/Player/PC0003_Aerith/Particle/FX_PC0003_SAttack_Servant_01.FX_PC0003_SAttack_Servant_01";
    inline bool enabled = true, called = false, with_fx = true;
    inline constexpr double NormalCd = 1000000;
    inline double candela = NormalCd, radius = 1800, scale = 1.0;
    // a slight purple, like the butterfly's own wings (owner, 2026-12-23: plain white "doesn't exactly look right", not overdone).
    // The strengths were set with the cool white 0.72 0.86 1.0, so Hue keeps the light as bright to the eye in any colour.
    inline float color[3] = {0.66f, 0.64f, 1.0f};
    inline double Hue() { return 0.840 / std::max(0.05, 0.2126 * color[0] + 0.7152 * color[1] + 0.0722 * color[2]); }
    inline double ahead = 165, right = 100, up = 145;   // the light, from the player's middle, by the camera's direction; up: about 2.4 m over the ground
    // the butterfly under its light: at the light's own height it flew over the picture's edge, and a light at its height
    // burnt the ground in front (game test 2026-12-23)
    inline double below = 70;
    // On the game's own night sets (Kalm, the Corel desert) the share that suits Red XIII's flame is far too much for this
    // light: white at a million candela, a warm pool at 12,000 (Cactuar Rock III, game test 2026-12-23). dev: guiding_light_own
    inline double own_night = 0.012;
    inline double mount_up = 130, mount_ahead = 110;   // more of each while riding
    inline int key = 'U';

    inline Ref actor, comp, fx;
    inline float pos[3]{}, vel[3]{};
    inline double shown = 0, sent = -1, last = -1, born = 0, leaving = -1, fx_look = 0;
    inline float yaw = 0;
    inline int restarts = 0;

    // ---- Aerith's part ----
    // the game's own part motion: from the spine up, over whatever her legs do. (A montage in her DefaultSlot runs but never shows in the field.)
    inline std::string cast_motion = "N_MagCure01", cast_bone = "C_Spine_a";
    inline double cast_release = 0.9;                     // her right hand is up, some 1.8 m over the ground, from 0.8 to 1.4 s of its 2.6
    inline double trip_s = 2.4;                           // the flight from her to its place
    inline bool cast_want = false;                        // called by a press: hers to answer, once
    inline double cast_at = -1, trip_at = -100;
    inline Ref caster, battle_api;
    inline bool Where(UObject* a, float out[3])
    {
        const Result r = a ? Call(a, L"K2_GetActorLocation", {}) : Result{};
        const uint8_t* q = r.Param(L"ReturnValue", 12);
        if (q) std::memcpy(out, q, 12);
        return q != nullptr;
    }
    inline UObject* Aerith(const float me[3])
    {
        std::vector<UObject*> party;
        PartyMembers(party);
        for (UObject* a : party) {
            if (a->GetClassPrivate()->GetName().find(L"PC0003") == std::wstring::npos) continue;
            float at[3];
            bool hidden = false;
            if (!Where(a, at) || (GetBool(a, L"bHidden", hidden) && hidden)) continue;
            if (std::hypot(at[0] - me[0], at[1] - me[1], at[2] - me[2]) < 2500) return a;
        }
        return nullptr;
    }
    inline UObject* MeshOf(UObject* a) { UObject** m = a ? ObjectField(a, L"Mesh") : nullptr; return m ? *m : nullptr; }
    // where the butterfly leaves her: the higher of her hands, or her middle
    inline void HandOf(UObject* a, float out[3])
    {
        if (!Where(a, out)) return;
        const float mid = out[2];
        out[2] += 30;
        UObject* mesh = MeshOf(a);
        float top = -1e9f;
        std::string said;
        for (const wchar_t* b : {L"R_Hand_a", L"L_Hand_a", L"R_Hand", L"L_Hand"}) {
            if (!mesh || !Call(mesh, L"DoesSocketExist", {N(L"InSocketName", b)}).Bool()) continue;
            const Result r = Call(mesh, L"GetSocketLocation", {N(L"InSocketName", b)});
            const uint8_t* q = r.Param(L"ReturnValue", 12);
            float v[3];
            if (!q) continue;
            std::memcpy(v, q, 12);
            said += " " + Narrow(b) + " " + std::to_string(int(v[2] - mid));
            if (v[2] > top) { top = v[2]; std::memcpy(out, v, 12); }
        }
        Log("guiding light: leaves Aerith's hand (heights from her middle:" + said + ")");
    }
    // true while the butterfly has to wait for her; from: where it starts, once it need not
    inline bool Waiting(double now, const float me[3], bool fight, float from[3], bool& hers)
    {
        hers = false;
        if (!cast_want) return false;
        if (cast_at < 0) {   // not begun
            UObject* a = Aerith(me);
            if (!a) { cast_want = false; Log("guiding light: Aerith is not here, it comes from the leader"); return false; }
            caster.Set(a);
            if (!battle_api.Get()) battle_api.Set(Find(STR("/Script/EndGame.Default__EndBattleAPI")));
            if (!fight && battle_api.Get() && !Call(a, L"GetAttachParentActor", {}).Object()) {
                const std::wstring m(cast_motion.begin(), cast_motion.end()), b(cast_bone.begin(), cast_bone.end());
                Call(battle_api.Get(), L"PlayPartMotion", {O(L"Character", a), N(L"MotionName", m.c_str()), N(L"BoneName", b.c_str()), Byte(L"Layer", 0),
                    F(L"overrideBlendIn", 0.25), F(L"overrideBlendOut", 0.4)});
                cast_at = now;
                Log("guiding light: Aerith calls it (" + cast_motion + ")");
                return true;
            }
        } else if (now - cast_at < cast_release && caster.Get()) return true;
        cast_want = false; cast_at = -1;
        if (!caster.Get()) return false;
        HandOf(caster.Get(), from);
        hers = true;
        return false;
    }

    // ---- the key and the pad (as Hide Field Icons reads them) ----
    inline bool key_was = true, pad_was = true;
    inline double pad_look = 0;
    inline DWORD pad_slot = 0;
    inline bool pad_found = false;
    inline bool Pressed(double now)
    {
        DWORD pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        if (pid != GetCurrentProcessId()) { key_was = pad_was = true; return false; }
        const auto is = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
        const bool k = key && is(key) && !is(VK_CONTROL) && !is(VK_MENU) && !is(VK_LWIN) && !is(VK_RWIN);
        bool press = k && !key_was;
        key_was = k;
        using GetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
        static GetStateFn get = [] {   // the game has XInput loaded; never loaded from here
            for (const wchar_t* n : {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"})
                if (HMODULE m = GetModuleHandleW(n)) if (auto f = reinterpret_cast<GetStateFn>(GetProcAddress(m, "XInputGetState"))) return f;
            return GetStateFn(nullptr);
        }();
        constexpr WORD Both = XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB;
        bool p = false;
        if (get) {
            XINPUT_STATE st{};
            if (pad_found) { if (get(pad_slot, &st) == ERROR_SUCCESS) p = (st.Gamepad.wButtons & Both) == Both; else pad_found = false; }
            else if (now >= pad_look) { pad_look = now + 2; pad_slot = (pad_slot + 1) % 4; pad_found = get(pad_slot, &st) == ERROR_SUCCESS; }   // an empty slot is slow to ask: one every 2 s
        }
        if (p && !pad_was) press = true;
        pad_was = p;
        return press;
    }

    inline void Destroy()
    {
        if (UObject* f = fx.Get()) Call(f, L"K2_DestroyComponent", {O(L"Object", f)});
        if (UObject* a = actor.Get()) Call(a, L"K2_DestroyActor", {});
        actor.Clear(); comp.Clear(); fx.Clear();
        sent = -1; shown = 0; leaving = -1;
    }
    inline void RestoreAll() { if (actor.Get()) Destroy(); called = false; }

    inline bool Make(double now)
    {
        UObject* a = SkyExtras::Spawn(L"/Script/Engine.PointLight", L"LightComponent");
        UObject** lc = a ? ObjectField(a, L"LightComponent") : nullptr;
        if (!lc || !*lc) { if (a) Call(a, L"K2_DestroyActor", {}); return false; }
        UObject* c = *lc;
        actor.Set(a);
        comp.Set(c);
        Call(c, L"SetCastShadows", {B(L"bNewValue", false)});
        Call(c, L"SetVolumetricScatteringIntensity", {F(L"NewIntensity", 0.0)});
        Call(c, L"SetIntensityUnits", {Byte(L"NewIntensityUnits", 1)});   // candela
        Call(c, L"SetAttenuationRadius", {F(L"NewRadius", radius)});
        const float col[4] = {color[0], color[1], color[2], 1.f};
        Call(c, L"SetLightColor", {Struct(L"NewLightColor", col, 16), B(L"bSRGB", false)});
        Call(c, L"SetIntensity", {F(L"NewIntensity", 0.0)});
        Call(c, L"K2_SetWorldLocation", {V(L"NewLocation", pos[0], pos[1], pos[2]), B(L"bSweep", false), B(L"bTeleport", true)});
        born = now;
        sent = 0;
        restarts = 0;
        return true;
    }
    inline void MakeFx()
    {
        UObject* c = comp.Get();
        UObject* asset = with_fx ? AssetReady(Effect) : nullptr;
        if (!c || !asset) return;
        static Ref lib;
        if (!lib.Get()) lib.Set(Find(STR("/Script/Niagara.Default__NiagaraFunctionLibrary")));
        UObject* f = lib.Get() ? Call(lib.Get(), L"SpawnSystemAttached", {O(L"SystemTemplate", asset), O(L"AttachToComponent", c),
            N(L"AttachPointName", STR("None")), B(L"bAutoActivate", true)}).Object() : nullptr;
        if (!f) { static bool said = false; if (!said) { said = true; Log("guiding light: the familiar's effect did not start"); } with_fx = false; return; }
        fx.Set(f);
        Call(f, L"K2_SetRelativeLocation", {V(L"NewLocation", 0.f, 0.f, float(-below)), B(L"bSweep", false), B(L"bTeleport", true)});
        if (scale != 1.0) Call(f, L"SetWorldScale3D", {V(L"NewScale", float(scale), float(scale), float(scale))});
        Log("guiding light: the familiar is here");
    }

    // The exposure's share where the player stands: an area box over the sky's holds its own exposure there, and without it the
    // light that suits Mt Corel's dark whited out the ground at Cactuar Rock III (game test 2026-12-23).
    inline double box_share = 1.0;                        // how much of the box's stops count; dev: guiding_light_box
    inline double Share(bool own_set, double k, double over_dressed, double box)
    {
        const double s = own_set ? k * own_night * std::exp2(-std::clamp(box_share * box, -4.0, 8.0)) : std::exp2(-std::clamp(over_dressed + box_share * box, 0.0, 8.0));
        static double said = -1;
        if (called && std::abs(std::log2(std::max(s, 1e-6) / std::max(said, 1e-6))) > 0.4) {
            said = s;
            char b[200];
            std::snprintf(b, sizeof(b), "guiding light: strength x%.4f here (%s, sky %+.1f stops over a dressed night, area box %+.1f)", s, own_set ? "the game's own night" : "a darkened night", over_dressed, box);
            Log(b);
        }
        return s;
    }

    // allowed: on foot, riding or fighting in free roam, no buggy; k: the exposure's share (Director), as the tail light's
    inline void Tick(double now, UObject* (*pawn)(), bool allowed, double k, bool fight)
    {
        const double dt = last < 0 ? 0 : std::clamp(now - last, 0.0, 0.1);
        last = now;
        if (!enabled) { if (actor.Get()) Destroy(); called = false; return; }
        if (Pressed(now)) {
            if (allowed) { called = !called; cast_want = called; cast_at = -1; Log(called ? "guiding light: called" : "guiding light: sent away"); }
            else Log("guiding light: a press here does nothing (a scene, a menu or the buggy)");
        }
        const bool want = called && allowed;
        if (!want) { cast_want = false; cast_at = -1; }
        if (called) {   // said when the character in control changes
            static std::string who;
            static double who_at = -100;
            if (now - who_at >= 0.5) {
                who_at = now;
                UObject* q = pawn();
                const std::string n = q ? Narrow(q->GetName()) : std::string();
                if (!n.empty() && n != who) { who = n; Log("guiding light: follows " + n); }
            }
        }
        if (!want && !actor.Get()) return;
        if (want && with_fx) AssetReady(Effect);   // asked for when first called
        UObject* p = pawn();
        const Result r = p ? Call(p, L"K2_GetActorLocation", {}) : Result{};
        const uint8_t* q = r.Param(L"ReturnValue", 12);
        if (!q) { if (actor.Get()) Destroy(); return; }
        float me[3], cam[3], rot[3]{};
        std::memcpy(me, q, 12);
        SkyExtras::CameraView(cam, rot);
        const double a = rot[1] * 3.14159265 / 180.0, fwd[2] = {std::cos(a), std::sin(a)};
        const double t = now;
        // where it wants to be: ahead and to the right of the player, with a slow drift of its own
        // On a chocobo the rider sits up where the light flies on foot, and it burnt him white from half a metre (game test
        // 2026-12-23): higher and further ahead there, eased in and out.
        static double mounted = 0;
        mounted += std::clamp((Call(p, L"GetAttachParentActor", {}).Object() ? 1.0 : 0.0) - mounted, -dt / 0.8, dt / 0.8);
        const double aa = ahead + mount_ahead * mounted + 22 * std::sin(t * 0.61), rr = right + 26 * std::sin(t * 0.83 + 1.3), uu = up + mount_up * mounted + 14 * std::sin(t * 1.27 + 0.6) + 5 * std::sin(t * 3.1);
        // A spring that follows a moving goal stays 2 v / w behind it: at a chocobo's run the light flew after the bird
        // instead of ahead (game test 2026-12-23), so the goal leads by most of that.
        static double run[3]{}, was[3]{};
        static bool was_ok = false;
        if (dt > 1e-4) {
            for (int i = 0; i < 3; ++i) {
                const double v = was_ok ? (me[i] - was[i]) / dt : 0.0;
                run[i] += ((std::abs(v) > 4000 ? 0.0 : v) - run[i]) * std::min(1.0, dt * 4);
                was[i] = me[i];
            }
            was_ok = true;
        }
        // from Aerith it starts slowly and closes in on its place
        const double trip = std::clamp((now - trip_at) / std::max(0.1, trip_s), 0.0, 1.0);
        const double w = 1.3 + 3.7 * trip * trip * (3 - 2 * trip);
        const double lead = 0.85 * 2 / w;
        const double goal[3] = {me[0] + fwd[0] * aa - fwd[1] * rr + run[0] * lead, me[1] + fwd[1] * aa + fwd[0] * rr + run[1] * lead, me[2] + uu + run[2] * lead * 0.5};
        const double far2 = std::pow(goal[0] - pos[0], 2) + std::pow(goal[1] - pos[1], 2) + std::pow(goal[2] - pos[2], 2);
        if (!actor.Get()) {
            float from[3];
            bool hers = false;
            if (Waiting(now, me, fight, from, hers)) return;
            pos[0] = me[0] + float(fwd[0] * 30); pos[1] = me[1] + float(fwd[1] * 30); pos[2] = me[2] + 60;   // out of the player's hands, up to its place
            vel[0] = vel[1] = vel[2] = 0;
            trip_at = -100;
            if (hers) { pos[0] = from[0]; pos[1] = from[1]; pos[2] = from[2] + float(below); vel[2] = 90; trip_at = now; }
            if (!Make(now)) { called = false; Log("guiding light: no light could be made"); return; }
        } else if (far2 > std::pow(trip < 1 ? 4000.0 : 2000.0, 2)) {   // a teleport or a fall: at once
            for (int i = 0; i < 3; ++i) { pos[i] = float(goal[i]); vel[i] = 0; }
        }
        // a soft spring, critically damped: it never jerks
        double left = dt;
        while (left > 1e-6) {
            const double h = std::min(left, 0.02);
            for (int i = 0; i < 3; ++i) { vel[i] += float((w * w * (goal[i] - pos[i]) - 2 * w * vel[i]) * h); pos[i] += float(vel[i] * h); }
            left -= h;
        }
        UObject* c = comp.Get();
        if (!c) { Destroy(); return; }
        if (vel[0] * vel[0] + vel[1] * vel[1] > 60.f * 60.f) {
            const float to = std::atan2(vel[1], vel[0]) * 57.29578f;
            yaw += float(std::remainder(double(to - yaw), 360.0) * std::min(1.0, dt * 4));
        }
        Call(c, L"K2_SetWorldLocationAndRotation", {V(L"NewLocation", pos[0], pos[1], pos[2]), Rot(L"NewRotation", 0, yaw, 0), B(L"bSweep", false), B(L"bTeleport", true)});
        if (want) {
            leaving = -1;
            if (!fx.Get()) { if (with_fx) MakeFx(); }
            else if (now - fx_look > 0.5) {   // the effect may end by itself (it is a 30 s status in battle): started again
                fx_look = now;
                if (!Call(fx.Get(), L"IsActive", {}).Bool()) { Call(fx.Get(), L"Activate", {B(L"bReset", true)}); if (++restarts <= 5 || restarts % 20 == 0) Log("guiding light: the effect had ended after " + std::to_string(now - born).substr(0, 5) + " s; started again (" + std::to_string(restarts) + ")"); }
            }
        } else if (leaving < 0) {
            leaving = now;
            if (UObject* f = fx.Get()) Call(f, L"Deactivate", {});
        }
        shown += std::clamp((want ? 1.0 : 0.0) - shown, -dt / 0.8, dt / (trip < 1 ? 2.0 : 1.2));   // (slower from Aerith: at full strength an arm away it would burn her white)
        // it breathes a little, like a living thing
        const double strength = candela * Hue() * k * shown * shown * (1.0 + 0.05 * std::sin(t * 2.3) + 0.03 * std::sin(t * 5.9));
        if (std::abs(strength - sent) > 0.015 * std::max(sent, 1e-3)) { Call(c, L"SetIntensity", {F(L"NewIntensity", strength)}); sent = strength; }
        if (leaving >= 0 && now - leaving > 2.5) Destroy();
    }

    inline bool Setting(const std::string& k, const std::string& v)
    {
        const double d = std::atof(v.c_str());
        if (k == "guiding_light") { enabled = d != 0; return true; }
        if (k == "guiding_light_level") { enabled = d > 0; if (d > 0) candela = NormalCd * std::clamp(d, 0.05, 10.0); return true; }   // the settings window's row
        if (k == "guiding_light_call") { called = d != 0; cast_want = called; cast_at = -1; return true; }
        if (k == "guiding_light_trip") { trip_s = std::clamp(d, 0.1, 20.0); return true; }
        if (k == "guiding_light_cast") { char n[96]{}, b[96]{}; double at = cast_release; if (std::sscanf(v.c_str(), "%95s %95s %lf", n, b, &at) >= 2) { cast_motion = n; cast_bone = b; cast_release = std::max(0.0, at); } return true; }
        if (k == "guiding_light_cd") { candela = std::max(0.0, d); return true; }
        if (k == "guiding_light_radius") { radius = std::clamp(d, 50.0, 10000.0); if (UObject* c = comp.Get()) Call(c, L"SetAttenuationRadius", {F(L"NewRadius", radius)}); return true; }
        if (k == "guiding_light_color") {
            float r, g, b;
            if (std::sscanf(v.c_str(), "%f %f %f", &r, &g, &b) == 3) { color[0] = r; color[1] = g; color[2] = b; const float col[4] = {r, g, b, 1.f}; if (UObject* c = comp.Get()) Call(c, L"SetLightColor", {Struct(L"NewLightColor", col, 16), B(L"bSRGB", false)}); }
            return true;
        }
        if (k == "guiding_light_at") { std::sscanf(v.c_str(), "%lf %lf %lf", &ahead, &right, &up); return true; }
        if (k == "guiding_light_below") { below = d; if (UObject* f = fx.Get()) Call(f, L"K2_SetRelativeLocation", {V(L"NewLocation", 0.f, 0.f, float(-below)), B(L"bSweep", false), B(L"bTeleport", true)}); return true; }
        if (k == "guiding_light_box") { box_share = std::clamp(d, 0.0, 2.0); return true; }
        if (k == "guiding_light_own") { own_night = std::clamp(d, 0.0, 10.0); return true; }
        if (k == "guiding_light_mount") { std::sscanf(v.c_str(), "%lf %lf", &mount_up, &mount_ahead); return true; }
        if (k == "guiding_light_scale") { scale = std::clamp(d, 0.05, 20.0); if (UObject* f = fx.Get()) Call(f, L"SetWorldScale3D", {V(L"NewScale", float(scale), float(scale), float(scale))}); return true; }
        if (k == "guiding_light_fx") { with_fx = d != 0; if (!with_fx) if (UObject* f = fx.Get()) { Call(f, L"K2_DestroyComponent", {O(L"Object", f)}); fx.Clear(); } return true; }
        if (k == "guiding_light_key") { key = v.size() == 1 && std::isalpha(uint8_t(v[0])) ? std::toupper(uint8_t(v[0])) : 0; key_was = true; return true; }
        return false;
    }
}

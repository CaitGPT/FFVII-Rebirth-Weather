// Volumetric clouds: a game test of the engine's own volumetric cloud in this game (owner-approved 2026-12-11,
// DESIGN.md 4c: keep it only if it looks native and fits the budget, else drop it with the reason recorded).
// Research: build-research/volumetric-clouds.md.
//
// What exists in the game: AVolumetricCloud / UVolumetricCloudComponent are reflected with all their setters; the
// engine material /Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud(_Inst) and its textures are cooked, and
// the shader archive holds its ray-march shaders. No level places a VolumetricCloud or a SkyAtmosphere (0 of 10,497
// maps), and there is no SkyLight anywhere (the sky light comes from the fog environment).
//
// The probe (off unless `vclouds 1`): in the open world, while the director's gate is open (free roam, a region with
// a climate, an open-world sky), ONE AVolumetricCloud actor is spawned (GameplayStatics deferred spawn, as the sky
// extras' cards), its layer set from the settings (km: the engine's units for these fields) with low sample counts,
// and its material set to a dynamic instance of the game's cooked m_SimpleVolumetricCloud_Inst. The sky's sun is made
// the atmosphere sun light (SetAtmosphereSunLight): the cloud shader is lit only by atmosphere lights, and the
// game's suns are not flagged as one (no SkyAtmosphere in the game). Without a SkyAtmosphere the engine puts the
// cloud layer's planet centre at (0, 0, -PlanetRadius): the layer altitude counts from world Z = 0.
//
// Cover follows the weather through the sun channel (1 clear ... 0.06 storm), so it moves with a front: the material
// has no coverage parameter (coverage is its CloudWeatherTexture), so cover is its density (ExtinctionScale, default
// 0.05) and its colour (Albedo, greyer in storms). Parameter names from the cooked engine material (20 scalars:
// ExtinctionScale, WeatherUVScale, BaseNoiseScale, ErosionStength, PhaseG, MultiScattering*, ...; vectors Extinction,
// Albedo, WindVector).
//
// Removed (and the sun's flag put back) on `vclouds 0`, at loading screens, when the gate closes (outside free roam
// etc.) and in the core's RestoreExact. Battles keep it as it is (the weather holds in battles).
//
// Cost on the CPU: once a second a few comparisons; on spawn about 20 reflected calls and one class look-up by path
// (once a session). GPU: the ray march, the unknown. Each spawn and removal logs the smoothed frame time 20 s later.
#pragma once
#include "reflect.hpp"
#include "sky_extras.hpp"   // Statics(), ClassAt(), Vec(), FStr

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace WeatherNative
{
    void Log(const std::string& line);
    double Now();
    RC::Unreal::UObject* AssetReady(const std::string& path);
    bool AssetFailed(const std::string& path);
}

namespace WeatherNative::VClouds
{
    using namespace R;

    inline const std::string CloudMat = "/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst.m_SimpleVolumetricCloud_Inst";

    struct Config
    {
        bool on = false;              // vclouds: off by default (a test)
        double bottom_km = 1.5;       // vclouds_bottom_km: above world Z = 0 (the Grasslands lie about 0-200 m up)
        double height_km = 2.5;       // vclouds_height_km: the layer's thickness (1.5-4 km)
        double view_scale = 0.35;     // vclouds_view_scale: ViewSampleCountScale (engine default 1)
        double density = 1.0;         // vclouds_density: x the cover's extinction (test knob)
        bool sun = true;              // vclouds_sun: make the sky's sun the clouds' atmosphere light (test knob)
    };
    inline Config cfg;

    inline Ref actor, comp, mid, sun_ref;
    inline bool sun_was = false, sun_set = false;
    inline double asked_at = -1, next_try = 0;
    inline double cover_sent = -1, cover_logged = -1, ext_sent = 0, albedo_sent = 1;
    inline float base_ext = 0.05f;
    inline float base_albedo[4] = {1, 1, 1, 1};
    inline int spawns = 0;
    inline std::string state = "off";
    inline double measure_at = -1, frame_before = 0, last_frame = 0;
    inline std::string measure_label;

    inline std::string Fmt(const char* f, double a) { char b[48]; std::snprintf(b, sizeof(b), f, a); return b; }

    inline UObject* Kis()
    {
        static Ref k;
        if (!k.Get()) k.Set(Find(L"/Script/Engine.Default__KismetSystemLibrary"));
        return k.Get();
    }
    inline UObject* Kml()
    {
        static Ref k;
        if (!k.Get()) k.Set(Find(L"/Script/Engine.Default__KismetMaterialLibrary"));
        return k.Get();
    }

    // a console variable's value, or "?" (GetConsoleVariableIntValue: 0 and a warning in the game's log if unknown)
    inline std::string CVar(const wchar_t* name)
    {
        UObject* k = Kis();
        if (!k) return "?";
        const SkyExtras::FStr s = SkyExtras::Str(name);
        const Result r = Call(k, L"GetConsoleVariableIntValue", {Struct(L"VariableName", &s, 16)});
        return r.called ? std::to_string(r.Int()) : "?";
    }

    // the sky's sun as the atmosphere light the cloud shader is lit by; its own value is put back on removal
    inline void UnlinkSun()
    {
        if (!sun_set) return;
        if (UObject* s = sun_ref.Get()) Call(s, L"SetAtmosphereSunLight", {B(L"bNewValue", sun_was)});
        sun_set = false;
        sun_ref.Clear();
    }
    // "" when nothing changed
    inline std::string LinkSun(UObject* sun)
    {
        if (!cfg.sun) { if (!sun_set) return ""; UnlinkSun(); return "sun link off: the sun's own atmosphere-light flag is back"; }
        if (!sun || (sun_set && sun_ref.Get() == sun)) return "";
        UnlinkSun();
        bool was = false;
        const bool read = GetBool(sun, L"bUsedAsAtmosphereSunLight", was);
        const Result r = Call(sun, L"SetAtmosphereSunLight", {B(L"bNewValue", true)});
        bool now = false;
        GetBool(sun, L"bUsedAsAtmosphereSunLight", now);
        sun_ref.Set(sun);
        sun_was = was;
        sun_set = true;
        std::string s = "sun " + NameOf(sun) + " atmosphere light " + (read ? std::to_string(int(was)) : std::string("?")) + " -> " + std::to_string(int(now));
        if (!r.called) s += " (SetAtmosphereSunLight: " + r.why + ")";
        else if (!now) s += " (SetAtmosphereSunLight refused)";
        return s;
    }

    // the layer and sample counts; returns the setters that failed (not found, or the field reads back otherwise)
    inline std::string Layer(UObject* c)
    {
        std::string failed;
        auto set = [&](const wchar_t* fn, const wchar_t* field, double v) {
            const Result r = Call(c, fn, {F(L"NewValue", v)});
            float back = 0;
            const bool read = GetFloat(c, field, back);
            if (r.called && read && std::abs(back - v) <= 1e-4 * std::max(1.0, std::abs(v))) return;
            failed += " " + Narrow(fn) + (!r.called ? " (" + r.why + ")" : !read ? " (no field)" : " (reads " + Fmt("%g", back) + ")");
        };
        set(L"SetLayerBottomAltitude", L"LayerBottomAltitude", cfg.bottom_km);
        set(L"SetLayerHeight", L"LayerHeight", cfg.height_km);
        set(L"SetViewSampleCountScale", L"ViewSampleCountScale", cfg.view_scale);
        set(L"SetReflectionSampleCountScale", L"ReflectionSampleCountScale", 0.25);
        set(L"SetShadowViewSampleCountScale", L"ShadowViewSampleCountScale", 0.25);
        set(L"SetShadowReflectionSampleCountScale", L"ShadowReflectionSampleCountScale", 0.25);
        return failed;
    }

    // cover 0-1 (from the sun channel) to density and colour; written when it moved 1 %
    inline void Cover(double cover, const char* weather, bool force)
    {
        UObject* m = mid.Get();
        if (!m) return;
        const double k = std::clamp(cover, 0.0, 1.0);
        if (!force && cover_sent >= 0 && std::abs(k - cover_sent) < 0.01) return;
        ext_sent = base_ext * cfg.density * (0.4 + 2.6 * k);   // clear 0.4x, cloudy ~1.8x, storm 3x the material's own
        albedo_sent = 1.0 - 0.55 * k * k;                      // storms greyer (0.45)
        Call(m, L"SetScalarParameterValue", {N(L"ParameterName", L"ExtinctionScale"), F(L"Value", ext_sent)});
        const float col[4] = {float(base_albedo[0] * albedo_sent), float(base_albedo[1] * albedo_sent), float(base_albedo[2] * albedo_sent), base_albedo[3]};
        Call(m, L"SetVectorParameterValue", {N(L"ParameterName", L"Albedo"), Struct(L"Value", col, 16)});
        cover_sent = k;
        if (cover_logged < 0 || std::abs(k - cover_logged) >= 0.1 || force) {
            cover_logged = k;
            char b[160];
            std::snprintf(b, sizeof(b), "vclouds: cover %.2f (%s), ExtinctionScale %.4f, Albedo x%.2f", k, weather, ext_sent, albedo_sent);
            Log(b);
        }
    }

    inline void Measure(double now, double frame, const char* label)
    {
        frame_before = frame;
        measure_at = now + 20;
        measure_label = label;
    }

    // measured: log the frame time 20 s later (an A/B for the GPU cost); not for loading screens or a lost world
    inline void Remove(const std::string& reason, bool measured = false)
    {
        const double frame = last_frame;
        const bool had = actor.raw != nullptr;
        if (UObject* a = actor.Get()) Call(a, L"K2_DestroyActor", {});
        actor.Clear(); comp.Clear(); mid.Clear();
        UnlinkSun();
        cover_sent = cover_logged = -1;
        asked_at = -1;
        state = cfg.on ? "waiting (" + reason + ")" : "off";
        if (!had) return;
        Log("vclouds: removed (" + reason + ")" + (frame > 0 ? Fmt("; frame %.1f ms with clouds", frame * 1000) : std::string()));
        if (measured && frame > 0) Measure(Now(), frame, "removal");
        else measure_at = -1;
    }

    inline void Spawn(double now, UObject* ctx, UObject* sun, double cover, const char* weather, double frame)
    {
        // the material through the loader (queued at the loading screen when vclouds is on); waited for up to 10 s
        UObject* mat = AssetReady(CloudMat);
        if (!mat && !AssetFailed(CloudMat)) {
            if (asked_at < 0) asked_at = now;
            if (now - asked_at < 10) { state = "waiting for the material"; return; }
        }
        const double t0 = Now();
        UObject* st = SkyExtras::Statics();
        UObject* cls = SkyExtras::ClassAt(L"/Script/Engine.VolumetricCloud");
        if (!ctx || !st || !cls) {
            state = std::string("cannot spawn: ") + (!cls ? "class /Script/Engine.VolumetricCloud not found" : !st ? "no GameplayStatics" : "no world context");
            Log("vclouds: " + state);
            next_try = now + 60;
            return;
        }
        float loc[3]{};
        SkyExtras::Vec(Call(ctx, L"GetCameraLocation", {}), loc);   // AInfo: where it stands does not matter to the layer
        alignas(16) float xf[12] = {0, 0, 0, 1, loc[0], loc[1], loc[2], 0, 1, 1, 1, 0};
        UObject* a = Call(st, L"BeginDeferredActorSpawnFromClass", {O(L"WorldContextObject", ctx), O(L"ActorClass", cls),
            Struct(L"SpawnTransform", xf, 48), Byte(L"CollisionHandlingOverride", 1)}).Object();
        UObject** root = a ? ObjectField(a, L"VolumetricCloudComponent") : nullptr;
        if (root && *root) Call(*root, L"SetMobility", {Byte(L"NewMobility", 2)});   // movable: the setters refuse a static one
        if (a) a = Call(st, L"FinishSpawningActor", {O(L"Actor", a), Struct(L"SpawnTransform", xf, 48)}).Object();
        UObject** cp = a ? ObjectField(a, L"VolumetricCloudComponent") : nullptr;
        if (!cp || !*cp) {
            state = a ? "spawned without a VolumetricCloudComponent" : "spawn failed";
            Log("vclouds: " + state);
            if (a) Call(a, L"K2_DestroyActor", {});
            next_try = now + 60;
            return;
        }
        UObject* c = *cp;
        actor.Set(a);
        comp.Set(c);
        ++spawns;
        std::string failed = Layer(c);

        // the material: a dynamic instance of the game's cooked m_SimpleVolumetricCloud_Inst (or of the component's own)
        UObject** mf = ObjectField(c, L"Material");
        UObject* own = mf ? *mf : nullptr;
        UObject* parent = mat ? mat : own;
        UObject* m = nullptr;
        if (parent && Kml())
            m = Call(Kml(), L"CreateDynamicMaterialInstance", {O(L"WorldContextObject", a), O(L"Parent", parent)}).Object();
        if (!m) failed += " CreateDynamicMaterialInstance";
        std::string defaults;
        if (m) {
            mid.Set(m);
            const float e = Call(m, L"K2_GetScalarParameterValue", {N(L"ParameterName", L"ExtinctionScale")}).Float();
            const float uv = Call(m, L"K2_GetScalarParameterValue", {N(L"ParameterName", L"WeatherUVScale")}).Float();
            const Result al = Call(m, L"K2_GetVectorParameterValue", {N(L"ParameterName", L"Albedo")});
            float alb[4]{};
            if (const uint8_t* p = al.Param(L"ReturnValue", 16)) std::memcpy(alb, p, 16);
            if (e > 0) base_ext = e; else failed += " ExtinctionScale(missing)";
            if (alb[0] > 0 || alb[1] > 0 || alb[2] > 0) std::memcpy(base_albedo, alb, 16); else failed += " Albedo(missing)";
            char b[160];
            std::snprintf(b, sizeof(b), "material defaults ExtinctionScale %.4g, WeatherUVScale %.4g, Albedo %.2f/%.2f/%.2f", e, uv, alb[0], alb[1], alb[2]);
            defaults = b;
        }
        if (UObject* use = m ? m : parent) {
            const Result r = Call(c, L"SetMaterial", {O(L"NewValue", use)});
            if (!r.called || !mf || *mf != use) failed += " SetMaterial" + (r.called ? std::string(" (field not set)") : " (" + r.why + ")");
        } else failed += " (no material at all)";

        std::string sun_line = LinkSun(sun);
        if (sun_line.empty()) sun_line = !cfg.sun ? "sun link off (vclouds_sun 0)" : sun ? "sun already linked" : "no sun found (lit by nothing but the sky)";
        float tmax = 0, tstart = 0, planet = 0, shadow = 0, occl = 0;
        GetFloat(c, L"TracingMaxDistance", tmax);
        GetFloat(c, L"TracingStartMaxDistance", tstart);
        GetFloat(c, L"PlanetRadius", planet);
        GetFloat(c, L"ShadowTracingDistance", shadow);
        GetFloat(c, L"SkyLightCloudBottomOcclusion", occl);
        const std::string cvars = "r.VolumetricCloud=" + CVar(L"r.VolumetricCloud") + " r.VolumetricRenderTarget=" + CVar(L"r.VolumetricRenderTarget") +
                                  " r.VolumetricRenderTarget.Mode=" + CVar(L"r.VolumetricRenderTarget.Mode") + " r.SupportSkyAtmosphere=" + CVar(L"r.SupportSkyAtmosphere");
        char b[640];
        std::snprintf(b, sizeof(b),
            "vclouds: spawned %s (%.1f ms); material %s as %s (component's own: %s); %s; layer %.2f-%.2f km above Z 0, samples view %.2f reflection/shadow 0.25, "
            "tracing start %.0f km max %.0f km, shadow %.0f km, planet %.0f km, sky-light bottom occlusion %.2f; %s; %s; failed:%s",
            NameOf(a).c_str(), (Now() - t0) * 1000.0, mat ? "m_SimpleVolumetricCloud_Inst" : (AssetFailed(CloudMat) ? "(load failed)" : "(not loaded in 10 s)"),
            m ? NameOf(m).c_str() : "-", own ? NameOf(own).c_str() : "none", defaults.empty() ? "no material defaults" : defaults.c_str(),
            cfg.bottom_km, cfg.bottom_km + cfg.height_km, cfg.view_scale, tstart, tmax, shadow, planet, occl,
            sun_line.c_str(), cvars.c_str(), failed.empty() ? " none" : failed.c_str());
        Log(b);
        state = "on";
        Cover(cover, weather, true);
        Measure(now, frame, "spawn");
    }

    // ---- interface ----
    // Once a second from the director. gate: its weather gate is open (free roam, a region with a climate, an
    // open-world sky, the mod on). hold: a battle (kept as it is). cover 0-1. frame: the smoothed frame interval (s).
    inline void Tick(double now, bool gate, bool hold, UObject* ctx, UObject* sun, double cover, const char* weather, double frame)
    {
        last_frame = frame;
        if (measure_at > 0 && now >= measure_at) {
            measure_at = -1;
            char b[200];
            std::snprintf(b, sizeof(b), "vclouds: frame %.1f ms 20 s after the %s (%.1f ms just before, %+.1f ms); stand still for a fair A/B",
                          frame * 1000, measure_label.c_str(), frame_before * 1000, (frame - frame_before) * 1000);
            Log(b);
        }
        if (hold) return;
        if (!cfg.on || !gate) {
            if (actor.raw || sun_set) Remove(!cfg.on ? "switched off" : "weather gate closed", true);
            else state = cfg.on ? "waiting (weather gate closed)" : "off";
            return;
        }
        if (actor.raw && !actor.Get()) Remove("cloud actor gone");   // the world it was in went away
        if (!actor.Get()) { if (now >= next_try) Spawn(now, ctx, sun, cover, weather, frame); return; }
        if (const std::string s = LinkSun(sun); !s.empty()) Log("vclouds: " + s);   // the sky's sun changed
        Cover(cover, weather, false);
    }

    // the director's loading-screen preload
    inline void Preload() { if (cfg.on) AssetReady(CloudMat); }

    // the core's exact restore
    inline void RestoreAll() { Remove("weather restored"); }

    // Settings; false if the key is not ours.
    inline bool Setting(const std::string& k, const std::string& v)
    {
        const double d = std::atof(v.c_str());
        bool layer = false;
        if (k == "vclouds") { cfg.on = d != 0; next_try = 0; if (cfg.on) AssetReady(CloudMat); else Remove("switched off", true); }
        else if (k == "vclouds_bottom_km") { cfg.bottom_km = std::clamp(d, 0.1, 20.0); layer = true; }
        else if (k == "vclouds_height_km") { cfg.height_km = std::clamp(d, 0.1, 20.0); layer = true; }
        else if (k == "vclouds_view_scale") { cfg.view_scale = std::clamp(d, 0.05, 2.0); layer = true; }
        else if (k == "vclouds_density") { cfg.density = std::clamp(d, 0.0, 10.0); cover_sent = -1; }
        else if (k == "vclouds_sun") { cfg.sun = d != 0; if (!cfg.sun) UnlinkSun(); }
        else return false;
        if (layer) if (UObject* c = comp.Get()) {
            const std::string failed = Layer(c);
            char b[200];
            std::snprintf(b, sizeof(b), "vclouds: layer %.2f-%.2f km, view samples %.2f; failed:%s", cfg.bottom_km, cfg.bottom_km + cfg.height_km,
                          cfg.view_scale, failed.empty() ? " none" : failed.c_str());
            Log(b);
        }
        return true;
    }

    inline std::string Status()
    {
        char b[200];
        std::snprintf(b, sizeof(b), "vclouds: %s; cover %.2f, extinction %.4f; sun link %s; spawns %d", state.c_str(), cover_sent < 0 ? 0.0 : cover_sent,
                      ext_sent, sun_set ? "on" : "off", spawns);
        return b;
    }
}

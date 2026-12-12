// Sky extras: lightning that lights the ground, rare distant vertical bolts, and rainbows after a shower.
//
// Everything is the game's own, found by path at runtime (research: build-research/additions.md 1-2, sky-extras.md):
//
// * Ground light. Ghost Square's storm (2350-GOLDS_SQGhost_Light) lights the square with shadowless SpotLights whose
//   intensity follows the strike curves LT_Level_Thnder_B/C, colour 516AFF. Here: one movable SpotLight actor, no
//   shadows, hidden between strikes. On each stroke (a rise of the core's flash value) it is placed 250 m above the
//   ground at the stroke's spot, pointing down, and its intensity follows the flash value frame by frame, so it keeps
//   the curve's double-flash shape. Brightness is relative to the sky's own sun at that moment (night moon 0.5 lux,
//   day sun 70 000 lux in GrassSky_*), so it reads the same in a day storm and at night. Skipped under a roof (a
//   light without shadows would shine through it).
// * Vertical bolt. Ghost Square's bolt cards: the engine Plane with the game's material M_Thunder_01A or _01B (painted
//   bolt, masked, emissive through the vector ExternalEmissiveContext = colour x intensity, 100 000 x 516AFF there).
//   Rare (about one stroke in five, at most one per 40 s), only far strikes (450 m and more) roughly where the camera
//   looks, standing on the ground at the stroke's spot and turned to face the camera; its glow follows the flash
//   (squared: a bolt is gone faster than the cloud light).
// * Rainbow. The only rainbow in the game, the Junon cut's FX_EV_JUNOE_8090_Rainbow_01 (Niagara, two local-space
//   burst emitters drawing the ring mesh FX_R_Ring_01_M, radius 50 cm, with the particle material
//   RMI_Particle_Emit_Visibility and a colour LUT). Rare: at most one roll per clearing, after rain stops and the sun
//   comes back (sun channel 0.45+, within 15 minutes of the rain), daytime only, sun 2-40 degrees up. Placed around
//   the anti-solar point (opposite the sun) at a 42 degree radius, following the camera. The system has no user
//   parameters, so it fades with its own particle life: it plays in, is paused at `rainbow_hold` seconds of age while
//   it holds, then plays out. Gone at once in a battle; plays out when rain returns, the sun goes or the weather
//   stands down.
//
// Cost: nothing between strikes and without a rainbow (a few comparisons a frame). A stroke: one camera read and one
// downward trace, then one SetIntensity and one material parameter a frame while it glows. A rainbow: one camera read
// and one move ten times a second. No object-list scans. Spawns happen when a strike starts (seconds before its first
// flash) or when a rainbow starts, never in a flash frame.
//
// Fail safe: a missing class, function or asset turns that part off and says why once. Game-thread only (the core's
// safe point).
//
// Game test 1 (Steam, Bill's Ranch, 2026-12-11): strokes and the ground light work (after the camera fix); bolts were
// never in view; the rainbow never drew. Diagnostics for the next launch (dev console, see Setting):
// * bolt_test N puts the next N strokes within 15 degrees of the view; bolt_hold S keeps a test bolt lit S seconds.
// * rainbow_test ignores the sun channel and the weather gate; rainbow_front / rainbow_sun put it where it can be seen.
// * rainbow_probe D spawns six labelled variants D m ahead (a 3 x 2 grid) and logs each one's state for 30 s.
#pragma once
#include "reflect.hpp"

#include <Unreal/FMemory.hpp>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace WeatherNative
{
    void Log(const std::string& line);
    double Now();
    RC::Unreal::UObject* AssetReady(const std::string& path);   // loaded and kept (root set) by the loader, or null
    bool AssetFailed(const std::string& path);
}

namespace WeatherNative::SkyExtras
{
    using namespace R;

    // ---- assets (the game's own) ----
    inline const std::string PlaneMesh = "/Engine/BasicShapes/Plane.Plane";
    inline const std::string BoltMat[2] = {"/Game/Lighting/Material/M_Thunder_01A.M_Thunder_01A",
                                           "/Game/Lighting/Material/M_Thunder_01B.M_Thunder_01B"};
    inline const std::string RainbowFx =
        "/Game/Effect/Cut/8200-JUNOE/EV_JUNOE_8090/Particle/FX_EV_JUNOE_8090_Rainbow_01.FX_EV_JUNOE_8090_Rainbow_01";
    // the rainbow's own ring mesh and particle material, for the static-mesh probe (diagnostics only)
    inline const std::string RingMesh = "/Game/Effect/Resident/Model/FX_R_Ring_01_M.FX_R_Ring_01_M";
    inline const std::string RingMat = "/Game/Renderer/MaterialInstance/Particle/RMI_Particle_Emit_Visibility.RMI_Particle_Emit_Visibility";

    // Ghost Square's lightning colour 516AFF (sRGB) in linear terms
    constexpr float BoltColour[3] = {0.0823f, 0.1441f, 1.0f};
    constexpr double PI = 3.14159265358979323846;

    // ---- what the core passes each frame ----
    struct In
    {
        double now = 0;
        double flash = 0;            // the core's flash this frame (strike curves x the photosensitivity gain), 0-1.5
        UObject* camera = nullptr;   // the player camera manager (the safe point's object): world context and view
        UObject* sun = nullptr;      // the sky's directional light component (the strongest one), or null
        double sun_lux = 0;          // its own intensity x the weather's sun scale (lux; no flash)
        double sun_scale = 1;        // the weather's sun channel
        bool raining = false;        // a rain effect is running
        bool sheltered = false;      // under a roof (the core's shelter trace)
        bool battle = false;
    };

    // ---- settings ----
    struct Config
    {
        bool rainbows = false;           // owner 2026-12-11: not wanted for now (the effect would not draw in tests)
        bool bolts = true;
        double ground_light = 1.0;   // 0 off; 1 = a pool six times the sky's own sun light at the flash peak
        double bolt_glow = 1.0;      // x Ghost Square's 100 000
        // tuning for the game test (dev console only)
        double rainbow_distance = 600;   // m to the anti-solar point; the bow itself is at distance / cos 42
        double rainbow_scale = 1.0;      // x the size the ring mesh needs if its particle is drawn at scale 1
        double rainbow_roll = 0;         // degrees about the ring's axis
        double rainbow_hold = 4.0;       // particle age (s) at which it is held; 0 = never held (its own life)
        double rainbow_bounds = 0;       // > 0: fixed local bounds (half size, cm) if dynamic bounds cull it
        double rainbow_chance = 0.4;     // per clearing
        double bolt_chance = 0.2;        // per stroke that qualifies
        bool bolt_flip = true;           // game test 2026-12-11: only the flipped card faces the camera
        double bolt_height = 0.4;        // x its distance (0.4: the top about 22 degrees above the horizon), 250-900 m
        double bolt_hold = 0;            // test bolts stay lit this many seconds after the stroke (for a screenshot)
        double rainbow_sun = -1;         // test bows: as if the sun stood this many degrees up (-1: the real sun)
        bool rainbow_front = false;      // test bows: the anti-solar point straight ahead of the camera
        bool rainbow_nocull = false;     // bows opt out of Niagara scalability culling (SetAllowScalability false)
        bool rainbow_particles = true;   // diagnostics read the particles through the reflected *_DebugOnly getters
    };
    inline Config cfg;

    // ---- state ----
    inline std::mt19937 rng{std::random_device{}()};
    inline double Rand(double a, double b) { return std::uniform_real_distribution<double>(a, b)(rng); }
    inline std::set<std::string> said;
    inline void Once(const std::string& s) { if (said.insert(s).second) Log("sky extras: " + s); }

    inline Ref camera;               // last camera manager seen
    inline bool gate_running = false, daylight = false;

    // lightning
    inline Ref light_actor, light_comp, bolt_actor, bolt_comp, bolt_mid;
    inline int bolt_variant = -1;
    inline bool cell_new = false, stroke_on = false, light_on = false, bolt_on = false;
    inline double cell_dist = 1000, cell_az = 0, stroke_lit = 0, light_peak = 0, light_sent = -1, last_bolt = -100;
    inline double bolt_hold_until = -1;   // a held test bolt stays lit until then
    inline int strokes = 0, lights = 0, bolts = 0, bolt_test = 0;
    inline float stroke_at[3]{};

    // rainbow
    enum class Bow { Off, Rising, Held, Out };
    inline Bow bow = Bow::Off;
    inline Ref bow_comp;
    // The rainbow particle draws its 50 cm ring at its own Scale 1.5e4 (game test 2026-12-11, debug getters):
    // at component scale 1 the ring is already ~7.5 km across. Without this the bow was thousands of km wide.
    constexpr double BowParticleScale = 15000.0;
    inline double bow_t0 = 0, bow_hold_until = 0, bow_out_until = 0, bow_last_move = 0, bow_last_check = 0, bow_scale = 1;
    inline double last_rain = -1e9;
    inline bool rolled = true, rainbow_test = false, bow_test = false;
    inline int rainbows = 0, bow_logged = 0;
    inline float bow_rot[3]{};       // pitch, yaw, roll
    inline double bow_dir[3]{};      // unit vector from the camera to the bow's centre

    // ---- small helpers ----
    inline bool Vec(const Result& r, float out[3])
    {
        const uint8_t* p = r.Param(L"ReturnValue", 12);
        if (!p) return false;
        std::memcpy(out, p, 12);
        return true;
    }
    inline UObject* Statics()
    {
        static Ref s;
        if (!s.Get()) s.Set(Find(L"/Script/Engine.Default__GameplayStatics"));
        return s.Get();
    }
    // The safe point's object is a world context, not always the camera manager (game test 2026-12-11: every
    // stroke failed here): ask GameplayStatics for player 0's camera manager and keep it.
    inline bool CameraView(float loc[3], float rot[3])
    {
        static Ref pcm;
        UObject* c = pcm.Get();
        if (!c) {
            UObject* ctx = camera.Get();
            UObject* gs = Statics();
            if (!ctx || !gs) return false;
            c = Call(gs, L"GetPlayerCameraManager", {O(L"WorldContextObject", ctx), I(L"PlayerIndex", 0)}).Object();
            if (!c) {
                static int said = 0;
                if (said++ < 3) Log("sky extras: no camera manager for the strike");
                return false;
            }
            pcm.Set(c);
        }
        return Vec(Call(c, L"GetCameraLocation", {}), loc) && Vec(Call(c, L"GetCameraRotation", {}), rot);
    }

    // straight down at (x, y); true with the hit point's height
    inline bool GroundAt(float x, float y, float z_from, float z_to, float& z)
    {
        static Ref kis;
        if (!kis.Get()) kis.Set(Find(L"/Script/Engine.Default__KismetSystemLibrary"));
        UObject* c = camera.Get();
        if (!kis.Get() || !c) return false;
        const Result r = Call(kis.Get(), L"LineTraceSingle", {O(L"WorldContextObject", c), V(L"Start", x, y, z_from),
            V(L"End", x, y, z_to), B(L"bTraceComplex", false), B(L"bIgnoreSelf", true)});
        const uint8_t* h = r.Param(L"OutHit", 0x90);   // FHitResult 4.26: ImpactPoint at +0x1C
        if (!r.Bool() || !h) return false;
        float p[3];
        std::memcpy(p, h + 0x1C, 12);
        z = p[2];
        return true;
    }

    // a deferred spawn so the root component can be made movable before it is finished
    // engine classes by path, found once and kept (a path look-up walks the object table; a load that took the light
    // away found its class again at the next strike's onset)
    inline UObject* ClassAt(const wchar_t* class_path)
    {
        static std::vector<std::pair<std::wstring, Ref>> kept;
        for (auto& [p, r] : kept) if (p == class_path) { if (UObject* c = r.Get()) return c; r.Set(Find(class_path)); return r.Get(); }
        kept.emplace_back(class_path, Ref(Find(class_path)));
        return kept.back().second.Get();
    }

    inline UObject* Spawn(const wchar_t* class_path, const wchar_t* root_field)
    {
        UObject* ctx = camera.Get();
        UObject* st = Statics();
        UObject* cls = ClassAt(class_path);
        if (!ctx || !st || !cls) { Once(std::string("cannot spawn ") + Narrow(class_path) + (cls ? "" : " (class not found)")); return nullptr; }
        float loc[3]{}, rot[3]{};
        CameraView(loc, rot);
        alignas(16) float xf[12] = {0, 0, 0, 1, loc[0], loc[1], loc[2] - 100000.f, 0, 1, 1, 1, 0};   // FTransform, out of sight
        UObject* a = Call(st, L"BeginDeferredActorSpawnFromClass", {O(L"WorldContextObject", ctx), O(L"ActorClass", cls),
            Struct(L"SpawnTransform", xf, 48), Byte(L"CollisionHandlingOverride", 1)}).Object();
        if (!a) { Once(std::string("spawn of ") + Narrow(class_path) + " failed"); return nullptr; }
        if (UObject** root = ObjectField(a, root_field); root && *root) Call(*root, L"SetMobility", {Byte(L"NewMobility", 2)});
        return Call(st, L"FinishSpawningActor", {O(L"Actor", a), Struct(L"SpawnTransform", xf, 48)}).Object();
    }

    inline void Place(UObject* comp, const float at[3], float pitch, float yaw, float roll)
    {
        Call(comp, L"K2_SetWorldLocationAndRotation", {V(L"NewLocation", at[0], at[1], at[2]), Rot(L"NewRotation", pitch, yaw, roll),
            B(L"bSweep", false), B(L"bTeleport", true)});
    }
    inline void Show(UObject* comp, bool on)
    {
        if (comp) Call(comp, L"SetVisibility", {B(L"bNewVisibility", on), B(L"bPropagateToChildren", false)});
    }

    // ---- the ground light: one SpotLight, shadowless, hidden between strokes ----
    inline UObject* EnsureLight()
    {
        if (UObject* c = light_comp.Get(); c && light_actor.Get()) return c;
        light_comp.Clear();
        UObject* a = Spawn(L"/Script/Engine.SpotLight", L"LightComponent");
        UObject** comp = a ? ObjectField(a, L"LightComponent") : nullptr;
        if (!comp || !*comp) return nullptr;
        UObject* c = *comp;
        Call(c, L"SetCastShadows", {B(L"bNewValue", false)});
        Call(c, L"SetIntensityUnits", {Byte(L"NewIntensityUnits", 1)});   // candelas, as Ghost Square's lights
        Call(c, L"SetAttenuationRadius", {F(L"NewRadius", 45000.0)});      // 450 m: reaches the ground 250 m below and the pool's edge
        if (!Call(c, L"SetInnerFullConeAngle", {F(L"NewInnerFullConeAngle", 60.0)}).called)
            Once("SetInnerFullConeAngle not found; the light keeps its default cone");
        Call(c, L"SetOuterFullConeAngle", {F(L"NewOuterFullConeAngle", 100.0)});
        const float col[4] = {BoltColour[0], BoltColour[1], BoltColour[2], 1.f};
        Call(c, L"SetLightColor", {Struct(L"NewLightColor", col, 16), B(L"bSRGB", false)});
        Call(c, L"SetIntensity", {F(L"NewIntensity", 0.0)});
        Show(c, false);
        light_actor.Set(a);
        light_comp.Set(c);
        light_on = false;
        light_sent = -1;
        Log("sky extras: ground light ready " + NameOf(c));
        return c;
    }

    // ---- the bolt card: the engine Plane with Ghost Square's bolt material ----
    inline UObject* EnsureBolt()
    {
        if (UObject* c = bolt_comp.Get(); c && bolt_actor.Get()) return c;
        bolt_comp.Clear();
        bolt_mid.Clear();
        bolt_variant = -1;
        UObject* mesh = AssetReady(PlaneMesh);
        if (!mesh) { if (AssetFailed(PlaneMesh)) Once("no bolts: the Plane mesh could not be loaded"); return nullptr; }
        UObject* a = Spawn(L"/Script/Engine.StaticMeshActor", L"StaticMeshComponent");
        UObject** comp = a ? ObjectField(a, L"StaticMeshComponent") : nullptr;
        if (!comp || !*comp) return nullptr;
        UObject* c = *comp;
        Call(c, L"SetCollisionEnabled", {Byte(L"NewType", 0)});
        Call(c, L"SetCastShadow", {B(L"NewCastShadow", false)});
        if (!Call(c, L"SetStaticMesh", {O(L"NewMesh", mesh)}).Bool()) { Once("no bolts: SetStaticMesh refused the Plane"); return nullptr; }
        Show(c, false);
        bolt_actor.Set(a);
        bolt_comp.Set(c);
        bolt_on = false;
        Log("sky extras: bolt card ready " + NameOf(c));
        return c;
    }

    inline bool BoltMaterial(UObject* comp, int variant)
    {
        if (bolt_variant == variant && bolt_mid.Get()) return true;
        UObject* mat = AssetReady(BoltMat[variant]);
        if (!mat) { if (AssetFailed(BoltMat[variant])) Once("bolt material could not be loaded: " + BoltMat[variant]); return false; }
        UObject* mid = Call(comp, L"CreateDynamicMaterialInstance", {I(L"ElementIndex", 0), I(L"LayerIndex", 0), O(L"SourceMaterial", mat)}).Object();
        if (!mid) { Once("no bolts: CreateDynamicMaterialInstance failed"); return false; }
        bolt_mid.Set(mid);
        bolt_variant = variant;
        return true;
    }

    inline void BoltGlow(double v)
    {
        UObject* mid = bolt_mid.Get();
        if (!mid) return;
        static const FName name(L"ExternalEmissiveContext", FNAME_Add);
        const float k = float(100000.0 * cfg.bolt_glow * v);
        const float col[4] = {BoltColour[0] * k, BoltColour[1] * k, BoltColour[2] * k, 0.f};
        Call(mid, L"SetVectorParameterValue", {Struct(L"ParameterName", &name, sizeof(FName)), Struct(L"Value", col, 16)});
    }

    // a new strike timeline began (the core's AddStrike); its strokes come in the next seconds
    inline void OnStrike(double distance_m)
    {
        cell_dist = std::clamp(distance_m, 150.0, 1800.0);
        cell_new = true;
        if (!camera.Get()) return;
        if (cfg.ground_light > 0) EnsureLight();    // spawned now, seconds before the curve's first flash
        if (cfg.bolts) EnsureBolt();
    }

    inline void Onset(const In& in)
    {
        ++strokes;
        float cam[3], rot[3];
        if (!CameraView(cam, rot)) return;
        if (cell_new) { cell_az = rot[1] + Rand(-110, 110); cell_new = false; }   // a storm cell, mostly where the player looks
        const bool forced = bolt_test > 0 && cfg.bolts;
        // a test stroke stands within 15 degrees of the view and far enough for a bolt (game test 1: forced bolts fell
        // up to 85 degrees off view and were never seen)
        const double az = forced ? rot[1] + Rand(-15, 15) : cell_az + Rand(-12, 12);
        const double dist = forced ? std::clamp(cell_dist, 600.0, 1500.0) * Rand(0.9, 1.1) : cell_dist * Rand(0.85, 1.15);
        const double rad = az * PI / 180.0;
        stroke_at[0] = float(cam[0] + std::cos(rad) * dist * 100.0);
        stroke_at[1] = float(cam[1] + std::sin(rad) * dist * 100.0);
        float ground = cam[2] - 300.f;
        const bool hit = GroundAt(stroke_at[0], stroke_at[1], cam[2] + 200000.f, cam[2] - 200000.f, ground);
        stroke_at[2] = ground;

        // the light on the ground
        if (cfg.ground_light > 0 && !in.sheltered) {
            if (UObject* c = EnsureLight()) {
                constexpr double h = 250.0;   // m above the ground
                const float at[3] = {stroke_at[0], stroke_at[1], float(ground + h * 100.0)};
                Place(c, at, -90.f, 0.f, 0.f);
                const double sun = in.sun_lux > 0 ? in.sun_lux : 0.05;
                light_peak = std::clamp(6.0 * cfg.ground_light * sun * h * h, 500.0, 5e9);   // candelas: E = I / h^2
                light_sent = -1;
                Show(c, true);
                light_on = true;
                ++lights;
            }
        }

        // a rare vertical bolt, far off, roughly in view
        double off = std::fmod(az - rot[1] + 540.0, 360.0) - 180.0;
        if (cfg.bolts && dist >= 450 && (forced || (std::abs(off) <= 50 && in.now - last_bolt >= 40 && Rand(0, 1) < cfg.bolt_chance))) {
            UObject* c = EnsureBolt();
            if (!c || !BoltMaterial(c, Rand(0, 1) < 0.5 ? 0 : 1)) {
                if (forced) Log(std::string("sky extras: test bolt skipped: ") + (c ? "its material is not loaded yet" : "no bolt card yet"));
            } else {
                if (forced) --bolt_test;
                // m; Ghost Square's cards are 95-122 m, nearer. 0.55 x distance (game test 1: 640 m at 1.1 km) stands
                // about 30 degrees tall, above the storm-cloud band of these skies; 0.4 tops out about 22 degrees up.
                const double height = std::clamp(dist * cfg.bolt_height, 250.0, 900.0);
                const double dx = cam[0] - stroke_at[0], dy = cam[1] - stroke_at[1], len = std::max(1.0, std::hypot(dx, dy));
                double yaw = std::atan2(-dx / len, dy / len) * 180.0 / PI;   // the plane's face (local Z, rolled 90) toward the camera
                float roll = 90.f;
                if (cfg.bolt_flip) { yaw += 180.0; roll = -90.f; }
                const float at[3] = {stroke_at[0], stroke_at[1], float(ground + height * 100.0 * 0.47)};   // base a little into the ground
                Place(c, at, 0.f, float(yaw), roll);
                Call(c, L"SetWorldScale3D", {V(L"NewScale", float(height), float(height), 1.f)});   // Plane: 1 m at scale 1
                BoltGlow(0);
                Show(c, true);
                bolt_on = true;
                last_bolt = in.now;
                bolt_hold_until = forced && cfg.bolt_hold > 0 ? in.now + cfg.bolt_hold : -1;
                ++bolts;
                // how it stands on screen: the angles of its foot and top from the camera
                const double foot = std::atan2((ground - cam[2]) / 100.0, dist) * 180.0 / PI;
                const double top = std::atan2((ground - cam[2]) / 100.0 + height, dist) * 180.0 / PI;
                char b[260];
                std::snprintf(b, sizeof(b), "sky extras: bolt %d%s at %.0f m, %.0f deg off view, %.0f m tall (%.0f to %.0f deg up), ground %s%s",
                              bolts, forced ? " (test)" : "", dist, off, height, foot, top, hit ? "traced" : "guessed",
                              bolt_hold_until > 0 ? ", held lit" : "");
                Log(b);
            }
        }
        if (strokes <= 5 || strokes % 25 == 0) {
            char b[200];
            std::snprintf(b, sizeof(b), "sky extras: stroke %d at %.0f m (ground %s), light %s %.3g cd", strokes, dist, hit ? "traced" : "guessed",
                          light_on ? "on" : (in.sheltered ? "off (sheltered)" : "off"), light_on ? light_peak : 0.0);
            Log(b);
        }
    }

    // all = also a held test bolt (bolt_hold)
    inline void EndStroke(bool all = true)
    {
        stroke_on = false;
        if (light_on) { Show(light_comp.Get(), false); light_on = false; }
        if (bolt_on && !all && Now() < bolt_hold_until) { BoltGlow(1); return; }
        if (bolt_on) { BoltGlow(0); Show(bolt_comp.Get(), false); bolt_on = false; }
        bolt_hold_until = -1;
    }

    inline void Lightning(const In& in)
    {
        const double f = in.flash;
        if (!stroke_on) {
            if (bolt_on && in.now >= bolt_hold_until) EndStroke();   // a held test bolt's time is up
            if (f > 0.12) { stroke_on = true; stroke_lit = in.now; Onset(in); }
            else return;
        }
        if (f >= 0.03) stroke_lit = in.now;
        else if (in.now - stroke_lit > 0.2) { EndStroke(false); return; }
        if (light_on) {
            if (UObject* c = light_comp.Get()) {
                const double v = light_peak * std::min(f, 1.2);
                if (light_sent < 0 || std::abs(v - light_sent) > 0.02 * light_peak) {
                    Call(c, L"SetIntensity", {F(L"NewIntensity", v)});
                    light_sent = v;
                }
            } else light_on = false;
        }
        if (bolt_on) {
            if (bolt_comp.Get()) BoltGlow(in.now < bolt_hold_until ? 1.0 : f * f); else bolt_on = false;
        }
    }

    // ---- the rainbow ----
    // the rotation that turns the ring's axis (local Z) to dir, with its local Y as near world up as it can be
    inline void RingRotation(const double z[3], double roll_deg, float out[3])
    {
        double y[3] = {-z[2] * z[0], -z[2] * z[1], 1.0 - z[2] * z[2]};   // up minus its part along z
        double n = std::sqrt(y[0] * y[0] + y[1] * y[1] + y[2] * y[2]);
        if (n < 1e-6) { y[0] = 1; y[1] = 0; y[2] = 0; n = 1; }
        for (double& v : y) v /= n;
        double x[3] = {y[1] * z[2] - y[2] * z[1], y[2] * z[0] - y[0] * z[2], y[0] * z[1] - y[1] * z[0]};   // y ^ z
        const double r = roll_deg * PI / 180.0, cr = std::cos(r), sr = std::sin(r);
        double x2[3], y2[3];
        for (int i = 0; i < 3; ++i) { x2[i] = x[i] * cr + y[i] * sr; y2[i] = -x[i] * sr + y[i] * cr; }
        // FMatrix::Rotator
        const double pitch = std::atan2(x2[2], std::sqrt(x2[0] * x2[0] + x2[1] * x2[1]));
        const double yaw = std::atan2(x2[1], x2[0]);
        const double sy[3] = {-std::sin(yaw), std::cos(yaw), 0.0};   // FRotationMatrix(pitch, yaw, 0) Y axis
        const double roll = std::atan2(z[0] * sy[0] + z[1] * sy[1] + z[2] * sy[2], y2[0] * sy[0] + y2[1] * sy[1] + y2[2] * sy[2]);
        out[0] = float(pitch * 180.0 / PI);
        out[1] = float(yaw * 180.0 / PI);
        out[2] = float(roll * 180.0 / PI);
    }

    // ---- rainbow diagnostics (game test 1: the bow never drew) ----
    inline std::string Fmt(const char* f, ...)
    {
        char b[400];
        va_list a;
        va_start(a, f);
        std::vsnprintf(b, sizeof(b), f, a);
        va_end(a);
        return b;
    }
    struct FStr { const wchar_t* data; int32_t num, max; };   // an FString passed by value: the callee copies it
    inline FStr Str(const wchar_t* s) { const int32_t n = int32_t(wcslen(s) + 1); return {s, n, n}; }
    // a returned TArray: its count, and its first element (size bytes) copied out; the array is the game's, freed here
    inline int TakeArray(const Result& r, void* first, int size)
    {
        const uint8_t* p = r.Param(L"ReturnValue", 16);
        if (!p) return -1;
        struct { uint8_t* data; int32_t num, max; } a;
        std::memcpy(&a, p, 16);
        const int n = a.data && a.num > 0 && a.num <= a.max ? a.num : 0;
        if (n) std::memcpy(first, a.data, size);
        if (a.data) RC::Unreal::FMemory::Free(a.data);
        return n;
    }
    inline const wchar_t* const Emitters[2] = {L"Rainbow", L"Rainbow001"};

    // One line about a component: active, paused, visible, drawn lately, distance, scale, bounds and (Niagara, if
    // rainbow_particles) each emitter's particle count, first particle's local position, Scale, NormalizedAge, Lifetime.
    inline std::string Diag(UObject* c, bool niagara, bool& read_said, const std::string& label)
    {
        if (!c) return "gone";
        std::string s;
        const Result act = Call(c, L"IsActive", {});
        s += Fmt("active %d", act.called ? int(act.Bool()) : -1);
        if (niagara) { const Result p = Call(c, L"IsPaused", {}); s += Fmt(", paused %d", p.called ? int(p.Bool()) : -1); }
        s += Fmt(", visible %d", int(Call(c, L"IsVisible", {}).Bool()));
        const Result wr = Call(c, L"WasRecentlyRendered", {F(L"Tolerance", 0.5)});
        s += Fmt(", drawn lately %d", wr.called ? int(wr.Bool()) : -1);
        float loc[3]{}, sc[3]{}, cam[3], rot[3];
        if (Vec(Call(c, L"K2_GetComponentLocation", {}), loc) && CameraView(cam, rot))
            s += Fmt(", %.1f m away", std::sqrt(double(loc[0] - cam[0]) * (loc[0] - cam[0]) + double(loc[1] - cam[1]) * (loc[1] - cam[1]) +
                                                 double(loc[2] - cam[2]) * (loc[2] - cam[2])) / 100.0);
        if (Vec(Call(c, L"K2_GetComponentScale", {}), sc)) s += Fmt(", scale %.3g", double(sc[0]));
        static Ref kis;
        if (!kis.Get()) kis.Set(Find(L"/Script/Engine.Default__KismetSystemLibrary"));
        if (kis.Get()) {
            const Result b = Call(kis.Get(), L"GetComponentBounds", {O(L"Component", c)});
            const uint8_t *o = b.Param(L"Origin", 12), *e = b.Param(L"BoxExtent", 12), *r = b.Param(L"SphereRadius", 4);
            if (o && e && r) {
                float of[3], ef[3], rf;
                std::memcpy(of, o, 12); std::memcpy(ef, e, 12); std::memcpy(&rf, r, 4);
                s += Fmt(", bounds radius %.1f m, extent %.1f/%.1f/%.1f m, centre %.1f m off", rf / 100.0, ef[0] / 100.0, ef[1] / 100.0,
                         ef[2] / 100.0, std::sqrt(double(of[0] - loc[0]) * (of[0] - loc[0]) + double(of[1] - loc[1]) * (of[1] - loc[1]) +
                                                  double(of[2] - loc[2]) * (of[2] - loc[2])) / 100.0);
            }
        }
        if (!niagara) return s;
        const Result al = Call(c, L"GetAllowScalability", {});
        if (al.called) s += Fmt(", scalability %d", int(al.Bool()));
        if (!cfg.rainbow_particles || !act.Bool()) return s;
        if (!read_said) { read_said = true; Log("sky extras: reading the particles of " + label + " (debug getters)"); }   // a crash right after: the getters
        static const FStr scale_n = Str(L"Scale"), age_n = Str(L"NormalizedAge"), life_n = Str(L"Lifetime");
        for (const wchar_t* em : Emitters) {
            const FStr e = Str(em);
            float p[3]{}, k[3]{}, age = -1, life = -1;
            const int n = TakeArray(Call(c, L"GetNiagaraParticlePositions_DebugOnly", {Struct(L"InEmitterName", &e, 16)}), p, 12);
            s += Fmt("; %s: %d", Narrow(em).c_str(), n);
            if (n <= 0) continue;
            TakeArray(Call(c, L"GetNiagaraParticleValueVec3_DebugOnly", {Struct(L"InEmitterName", &e, 16), Struct(L"InValueName", &scale_n, 16)}), k, 12);
            TakeArray(Call(c, L"GetNiagaraParticleValues_DebugOnly", {Struct(L"InEmitterName", &e, 16), Struct(L"InValueName", &age_n, 16)}), &age, 4);
            TakeArray(Call(c, L"GetNiagaraParticleValues_DebugOnly", {Struct(L"InEmitterName", &e, 16), Struct(L"InValueName", &life_n, 16)}), &life, 4);
            s += Fmt(" at %.0f/%.0f/%.0f cm, Scale %.3g/%.3g/%.3g, age %.2f of %.2f s", p[0], p[1], p[2], k[0], k[1], k[2], age, life);
        }
        return s;
    }
    inline constexpr double DiagAt[] = {0.3, 1, 2, 4, 7, 11, 15, 20, 26};   // s after a spawn

    // out of Niagara's scalability culling (distance, instance count, visibility), as a player effect, rendering on
    inline void NoCull(UObject* c)
    {
        Call(c, L"SetAllowScalability", {B(L"bAllow", false)});
        Call(c, L"SetForceLocalPlayerEffect", {B(L"bIsPlayerEffect", true)});
        Call(c, L"SetRenderingEnabled", {B(L"bInRenderingEnabled", true)});
    }

    inline bool BowPlace(bool spawn_now, const In& in)
    {
        float cam[3], rot[3];
        if (!CameraView(cam, rot)) return false;
        const double d = cfg.rainbow_distance * 100.0;
        const float at[3] = {float(cam[0] + bow_dir[0] * d), float(cam[1] + bow_dir[1] * d), float(cam[2] + bow_dir[2] * d)};
        if (!spawn_now) {
            if (UObject* c = bow_comp.Get()) Place(c, at, bow_rot[0], bow_rot[1], bow_rot[2]);
            return true;
        }
        static Ref lib;
        if (!lib.Get()) lib.Set(Find(L"/Script/Niagara.Default__NiagaraFunctionLibrary"));
        UObject* fx = AssetReady(RainbowFx);
        if (!lib.Get() || !fx) { Once(fx ? "no NiagaraFunctionLibrary" : "rainbow effect not loaded yet"); return false; }
        const float s = float(bow_scale);
        UObject* c = Call(lib.Get(), L"SpawnSystemAtLocation", {O(L"WorldContextObject", camera.Get()), O(L"SystemTemplate", fx),
            V(L"Location", at[0], at[1], at[2]), Rot(L"Rotation", bow_rot[0], bow_rot[1], bow_rot[2]), V(L"Scale", s, s, s),
            B(L"bAutoDestroy", false), B(L"bAutoActivate", true), Byte(L"PoolingMethod", 0), B(L"bPreCullCheck", false)}).Object();
        if (!c) { Once("rainbow: SpawnSystemAtLocation returned nothing"); return false; }
        if (cfg.rainbow_nocull) NoCull(c);
        if (cfg.rainbow_bounds > 0) {
            const float b = float(cfg.rainbow_bounds);
            struct { float min[3], max[3]; uint8_t valid; uint8_t pad[3]; } box{{-b, -b, -b}, {b, b, b}, 1, {}};
            Call(c, L"SetSystemFixedBounds", {Struct(L"LocalBounds", &box, int(sizeof(box)))});
        }
        bow_comp.Set(c);
        (void)in;
        return true;
    }

    inline void BowKill(const char* why)
    {
        if (UObject* c = bow_comp.Get()) {
            Show(c, false);
            // the reflected name is K2_DestroyComponent(Object): it destroys the component when Object is its owner
            // (SpawnSystemAtLocation's owner is the world settings actor)
            UObject* owner = Call(c, L"GetOwner", {}).Object();
            Call(c, L"K2_DestroyComponent", {O(L"Object", owner)});
        }
        bow_comp.Clear();
        if (bow != Bow::Off) Log(std::string("sky extras: rainbow gone (") + why + ")");
        bow = Bow::Off;
        bow_test = false;
    }

    inline void BowRelease(const char* why, double now)
    {
        if (bow == Bow::Off || bow == Bow::Out) return;
        if (UObject* c = bow_comp.Get()) Call(c, L"SetPaused", {B(L"bInPaused", false)});
        bow = Bow::Out;
        bow_out_until = now + 20.0;
        Log(std::string("sky extras: rainbow fading (") + why + ")");
    }

    inline void BowStart(const In& in, bool test)
    {
        UObject* sun = in.sun;
        float r[3];
        if (!sun || !Vec(Call(sun, L"K2_GetComponentRotation", {}), r)) {
            if (!test) { Log("sky extras: no rainbow (no sun light)"); return; }
            r[0] = -20.f; r[1] = 0.f; r[2] = 0.f;   // a test without a sun light: as if the sun stood 20 degrees up
        }
        // test geometry (game test 1: sun 35 degrees up leaves a bow at most 7 degrees above the horizon, behind the
        // ranch's trees and roofs): rainbow_sun sets the sun's height, rainbow_front puts the bow straight ahead
        if (test && cfg.rainbow_sun >= 0) r[0] = -float(cfg.rainbow_sun);
        if (test && cfg.rainbow_front) {
            float cam[3], crot[3];
            if (CameraView(cam, crot)) r[1] = crot[1];   // sunlight going the way the camera looks: the sun behind the player
        }
        const double p = r[0] * PI / 180.0, y = r[1] * PI / 180.0;
        const double f[3] = {std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), std::sin(p)};   // the way the sunlight goes
        const double elevation = -r[0];
        if (!test && (elevation < 2 || elevation > 40)) {
            char b[120];
            std::snprintf(b, sizeof(b), "sky extras: no rainbow (sun %.0f deg up; a bow needs 2-40)", elevation);
            Log(b);
            return;
        }
        std::memcpy(bow_dir, f, sizeof(f));
        const double axis[3] = {-f[0], -f[1], -f[2]};   // the ring faces back toward the camera
        RingRotation(axis, cfg.rainbow_roll, bow_rot);
        // a 42 degree bow: ring radius = distance x tan 42; the mesh's radius is 50 cm
        const double radius_cm = cfg.rainbow_distance * 100.0 * std::tan(42.0 * PI / 180.0);
        bow_scale = radius_cm / (50.0 * BowParticleScale) * cfg.rainbow_scale;
        if (!BowPlace(true, in)) return;
        bow = Bow::Rising;
        bow_t0 = bow_last_move = in.now;
        bow_test = test;
        bow_logged = 0;
        ++rainbows;
        char b[220];
        std::snprintf(b, sizeof(b), "sky extras: rainbow %d%s; sun %.0f deg up, anti-solar point %.0f m, scale %.0f, ring rot %.0f/%.0f/%.0f%s; "
                      "top of the bow %.0f deg above the horizon", rainbows, test ? " (test)" : "", elevation, cfg.rainbow_distance, bow_scale,
                      bow_rot[0], bow_rot[1], bow_rot[2], cfg.rainbow_nocull ? ", no culling" : "", 42.0 - elevation);
        Log(b);
    }

    inline void Rainbow(const In& in)
    {
        if (in.raining) {
            last_rain = in.now;
            rolled = false;
            if (bow == Bow::Rising || bow == Bow::Held) BowRelease("rain again", in.now);
        }
        const bool ok = cfg.rainbows && gate_running && daylight && !in.battle;
        if (bow == Bow::Off) {
            if (rainbow_test) { rainbow_test = false; BowStart(in, true); return; }
            if (!ok || rolled || in.raining || in.now - last_rain > 900 || in.sun_scale < 0.45) return;
            rolled = true;   // one roll per clearing
            if (Rand(0, 1) < cfg.rainbow_chance) BowStart(in, false);
            else Log("sky extras: the sky cleared after rain; no rainbow this time");
            return;
        }
        if (in.battle) { BowKill("battle"); return; }
        if (!bow_comp.Get()) { BowKill("its component went away (load)"); return; }
        // a test bow ignores the weather gate and the sun channel (game test 1: the storm's sun was still ramping up
        // and released the test bow at once)
        if (bow_test && bow_logged < int(std::size(DiagAt)) && in.now - bow_t0 >= DiagAt[bow_logged]) {
            static bool read_said = false;
            Log(Fmt("sky extras: rainbow %d at %.1f s: ", rainbows, in.now - bow_t0) + Diag(bow_comp.Get(), true, read_said, "the test rainbow"));
            ++bow_logged;
        }
        if (bow_test) {}
        else if (bow != Bow::Out && (!gate_running || !daylight || !cfg.rainbows)) BowRelease("weather off here", in.now);
        else if (bow != Bow::Out && in.sun_scale < 0.3) BowRelease("the sun went in", in.now);
        if (in.now - bow_last_move >= 0.1) { bow_last_move = in.now; BowPlace(false, in); }   // it stays opposite the sun as the camera moves
        switch (bow) {
            case Bow::Rising:
                if (cfg.rainbow_hold > 0 && in.now - bow_t0 >= cfg.rainbow_hold) {
                    Call(bow_comp.Get(), L"SetPaused", {B(L"bInPaused", true)});
                    bow = Bow::Held;
                    bow_hold_until = in.now + Rand(60, 150);
                } else if (cfg.rainbow_hold <= 0 && in.now - bow_t0 > 60) BowKill("own life over");
                break;
            case Bow::Held:
                if (in.now >= bow_hold_until) BowRelease("time", in.now);
                break;
            case Bow::Out:
                if (in.now >= bow_out_until) BowKill("played out");
                else if (in.now - bow_last_check >= 1.0) {   // finished early: the system deactivates itself
                    bow_last_check = in.now;
                    if (!Call(bow_comp.Get(), L"IsActive", {}).Bool()) BowKill("its own life ended");
                }
                break;
            default: break;
        }
    }

    // ---- rainbow probes: six labelled variants in a 3 x 2 grid ahead of the camera, each logged for 30 s ----
    // rainbow_probe D (m) spawns them D m out; again with another D for the distance fade; rainbow_probe 0 clears.
    //   A upper left    the effect as a cut would spawn it: scale 1, no rotation
    //   B upper middle  scale k (ring radius 6 degrees if its particle is drawn at scale 1), facing the camera
    //   C upper right   as B, turned edge-on (ring axis across the view): shows if the renderer turns the mesh itself
    //   D lower left    as B, out of scalability culling, a local player effect, fixed bounds
    //   E lower middle  as D, attached to the player's pawn (SpawnSystemAttached) instead of at a location
    //   F lower right   no Niagara: the ring mesh as a StaticMeshActor with the particle material, facing the camera
    struct Probe { std::string name; Ref comp, actor; bool niagara = true, read_said = false; int logged = 0; };
    inline std::vector<Probe> probes;
    inline double probe_t0 = 0, probe_dist = 0, probe_asked = 0;   // probe_dist > 0 while a request waits for its assets

    inline void ProbeClear(const char* why)
    {
        for (Probe& p : probes) {
            if (UObject* a = p.actor.Get()) Call(a, L"K2_DestroyActor", {});
            else if (UObject* c = p.comp.Get()) {
                Show(c, false);
                Call(c, L"K2_DestroyComponent", {O(L"Object", Call(c, L"GetOwner", {}).Object())});
            }
        }
        if (!probes.empty()) Log(std::string("sky extras: rainbow probes cleared (") + why + ")");
        probes.clear();
    }

    inline void ProbeSpawn(double d_m)
    {
        float cam[3], rot[3];
        static Ref lib;
        if (!lib.Get()) lib.Set(Find(L"/Script/Niagara.Default__NiagaraFunctionLibrary"));
        UObject* fx = AssetReady(RainbowFx);
        UObject* ring = AssetReady(RingMesh);
        UObject* mat = AssetReady(RingMat);
        if (!CameraView(cam, rot) || !lib.Get() || !fx) { Log("sky extras: rainbow probe: no camera, library or effect"); return; }
        const double d = d_m * 100.0;
        const double k = d * std::tan(6.0 * PI / 180.0) / (50.0 * BowParticleScale);
        const double cy = rot[1] * PI / 180.0;
        const double right[3] = {-std::sin(cy), std::cos(cy), 0.0};
        struct Slot { const char* name; double yaw, pitch; };
        const Slot slots[6] = {{"A", -30, 10}, {"B", 0, 10}, {"C", 30, 10}, {"D", -30, -10}, {"E", 0, -10}, {"F", 30, -10}};
        for (int i = 0; i < 6; ++i) {
            const double py = (rot[0] + slots[i].pitch) * PI / 180.0, yy = (rot[1] + slots[i].yaw) * PI / 180.0;
            const double dir[3] = {std::cos(py) * std::cos(yy), std::cos(py) * std::sin(yy), std::sin(py)};
            const float at[3] = {float(cam[0] + dir[0] * d), float(cam[1] + dir[1] * d), float(cam[2] + dir[2] * d)};
            const double facing[3] = {-dir[0], -dir[1], -dir[2]};
            float r[3]{};
            if (i == 2) RingRotation(right, 0, r);
            else if (i != 0) RingRotation(facing, 0, r);
            const float s = i == 0 ? 1.f : float(k);
            Probe p;
            p.name = slots[i].name;
            UObject* c = nullptr;
            if (i == 4) {   // E: attached to the pawn, kept where it is
                UObject* pawn = Call(Statics(), L"GetPlayerPawn", {O(L"WorldContextObject", camera.Get()), I(L"PlayerIndex", 0)}).Object();
                UObject* root = pawn ? Call(pawn, L"K2_GetRootComponent", {}).Object() : nullptr;
                if (root)
                    c = Call(lib.Get(), L"SpawnSystemAttached", {O(L"SystemTemplate", fx), O(L"AttachToComponent", root), V(L"Location", at[0], at[1], at[2]),
                        Rot(L"Rotation", r[0], r[1], r[2]), Byte(L"LocationType", 1), B(L"bAutoDestroy", false), B(L"bAutoActivate", true),
                        Byte(L"PoolingMethod", 0), B(L"bPreCullCheck", false)}).Object();
                if (c) { Call(c, L"SetWorldScale3D", {V(L"NewScale", s, s, s)}); NoCull(c); }
                else Log(std::string("sky extras: rainbow probe E: ") + (root ? "SpawnSystemAttached returned nothing" : "no player pawn"));
            } else if (i == 5) {   // F: the ring mesh with the particle material, no Niagara
                p.niagara = false;
                if (!ring || !mat) { Log(std::string("sky extras: rainbow probe F: ") + (ring ? "material" : "ring mesh") + " not loaded"); }
                else if (UObject* a = Spawn(L"/Script/Engine.StaticMeshActor", L"StaticMeshComponent")) {
                    UObject** mc = ObjectField(a, L"StaticMeshComponent");
                    if (mc && *mc) {
                        c = *mc;
                        Call(c, L"SetCollisionEnabled", {Byte(L"NewType", 0)});
                        Call(c, L"SetCastShadow", {B(L"NewCastShadow", false)});
                        Call(c, L"SetStaticMesh", {O(L"NewMesh", ring)});
                        Call(c, L"SetMaterial", {I(L"ElementIndex", 0), I(L"LayerIndex", 0), O(L"Material", mat)});
                        Place(c, at, r[0], r[1], r[2]);
                        Call(c, L"SetWorldScale3D", {V(L"NewScale", s, s, s)});
                        p.actor.Set(a);
                    }
                }
            } else {
                c = Call(lib.Get(), L"SpawnSystemAtLocation", {O(L"WorldContextObject", camera.Get()), O(L"SystemTemplate", fx),
                    V(L"Location", at[0], at[1], at[2]), Rot(L"Rotation", r[0], r[1], r[2]), V(L"Scale", s, s, s), B(L"bAutoDestroy", false),
                    B(L"bAutoActivate", true), Byte(L"PoolingMethod", 0), B(L"bPreCullCheck", false)}).Object();
                if (!c) Log(std::string("sky extras: rainbow probe ") + p.name + ": SpawnSystemAtLocation returned nothing");
                else if (i == 3) {
                    NoCull(c);
                    struct { float min[3], max[3]; uint8_t valid; uint8_t pad[3]; } box{{-200, -200, -200}, {200, 200, 200}, 1, {}};   // local cm
                    Call(c, L"SetSystemFixedBounds", {Struct(L"LocalBounds", &box, int(sizeof(box)))});
                }
            }
            if (!c) continue;
            p.comp.Set(c);
            Log(Fmt("sky extras: rainbow probe %s: %s, %.0f m out, %+.0f/%+.0f deg from the view, scale %.3g, rot %.0f/%.0f/%.0f", p.name.c_str(),
                    NameOf(c).c_str(), d_m, slots[i].yaw, slots[i].pitch, double(s), r[0], r[1], r[2]));
            probes.push_back(p);
        }
        probe_t0 = Now();
    }

    inline void ProbeTick(const In& in)
    {
        if (probe_dist > 0) {   // wait (up to 10 s) for the effect, ring mesh and material to load, then spawn
            const bool fx = AssetReady(RainbowFx) != nullptr;
            const bool ring = AssetReady(RingMesh) || AssetFailed(RingMesh);
            const bool mat = AssetReady(RingMat) || AssetFailed(RingMat);
            if ((fx && ring && mat) || AssetFailed(RainbowFx) || in.now - probe_asked > 10) {
                const double d = probe_dist;
                probe_dist = 0;
                ProbeClear("new probe");
                ProbeSpawn(d);
            }
        }
        if (probes.empty()) return;
        const double t = in.now - probe_t0;
        if (in.battle) { ProbeClear("battle"); return; }
        if (t > 30) { ProbeClear("30 s over"); return; }
        for (Probe& p : probes) {
            if (p.logged >= int(std::size(DiagAt)) || t < DiagAt[p.logged]) continue;
            ++p.logged;
            Log(Fmt("sky extras: probe %s at %.1f s: ", p.name.c_str(), t) + Diag(p.comp.Get(), p.niagara, p.read_said, "probe " + p.name));
        }
    }

    // ---- interface ----
    // The director's gate, once a second: the mod's weather is running here, and it is day (not the night sky).
    inline void Gate(bool running, bool is_day) { gate_running = running; daylight = is_day; }

    // Every frame from the core, after the flash is known.
    inline void Tick(const In& in)
    {
        if (in.camera) camera.Set(in.camera);
        if (!camera.Get()) return;
        Lightning(in);
        Rainbow(in);
        ProbeTick(in);
    }

    // Asked for during loading screens (the director's Preload).
    inline void Preload()
    {
        AssetReady(PlaneMesh);
        AssetReady(BoltMat[0]);
        AssetReady(BoltMat[1]);
        AssetReady(RainbowFx);
    }

    // Everything off and let go (the core's exact restore).
    inline void RestoreAll()
    {
        EndStroke();
        BowKill("weather restored");
        ProbeClear("weather restored");
        probe_dist = 0;
        for (Ref* r : {&light_actor, &bolt_actor})
            if (UObject* a = r->Get()) Call(a, L"K2_DestroyActor", {});
        light_actor.Clear(); light_comp.Clear(); bolt_actor.Clear(); bolt_comp.Clear(); bolt_mid.Clear();
        bolt_variant = -1;
        cell_new = false;
    }

    // Settings; false if the key is not ours.
    inline bool Setting(const std::string& k, const std::string& v)
    {
        const double d = std::atof(v.c_str());
        if (k == "rainbows") { cfg.rainbows = d != 0; if (!cfg.rainbows) BowRelease("switched off", Now()); }
        else if (k == "bolts") cfg.bolts = d != 0;
        else if (k == "ground_light") cfg.ground_light = std::clamp(d, 0.0, 3.0);
        else if (k == "bolt_glow") cfg.bolt_glow = std::clamp(d, 0.0, 10.0);
        else if (k == "rainbow_test") { rainbow_test = d != 0; if (rainbow_test && bow != Bow::Off) BowKill("replaced by a test"); }
        else if (k == "rainbow_stop") BowRelease("asked", Now());
        else if (k == "bolt_test") bolt_test = std::clamp(int(d), 0, 20);
        else if (k == "bolt_chance") cfg.bolt_chance = std::clamp(d, 0.0, 1.0);
        else if (k == "bolt_flip") cfg.bolt_flip = d != 0;
        else if (k == "rainbow_chance") cfg.rainbow_chance = std::clamp(d, 0.0, 1.0);
        else if (k == "rainbow_distance") cfg.rainbow_distance = std::clamp(d, 50.0, 5000.0);
        else if (k == "rainbow_scale") cfg.rainbow_scale = std::clamp(d, 0.001, 1000.0);
        else if (k == "rainbow_roll") cfg.rainbow_roll = d;
        else if (k == "rainbow_hold") cfg.rainbow_hold = std::clamp(d, 0.0, 60.0);
        else if (k == "rainbow_bounds") cfg.rainbow_bounds = std::max(0.0, d);
        else if (k == "bolt_height") cfg.bolt_height = std::clamp(d, 0.1, 1.0);
        else if (k == "bolt_hold") cfg.bolt_hold = std::clamp(d, 0.0, 30.0);
        else if (k == "rainbow_sun") cfg.rainbow_sun = std::clamp(d, -1.0, 40.0);
        else if (k == "rainbow_front") cfg.rainbow_front = d != 0;
        else if (k == "rainbow_nocull") cfg.rainbow_nocull = d != 0;
        else if (k == "rainbow_particles") cfg.rainbow_particles = d != 0;
        else if (k == "rainbow_probe") {
            if (d > 0) { probe_dist = std::clamp(d, 2.0, 5000.0); probe_asked = Now(); AssetReady(RainbowFx); AssetReady(RingMesh); AssetReady(RingMat); }
            else { probe_dist = 0; ProbeClear("asked"); }
        }
        else return false;
        return true;
    }

    inline std::string Status()
    {
        static const char* bows[] = {"off", "rising", "held", "fading"};
        char b[260];
        std::snprintf(b, sizeof(b), "sky extras: strokes %d, lit %d, bolts %d, rainbows %d (%s%s); gate %s%s; light %s, bolt %s; probes %d",
                      strokes, lights, bolts, rainbows, bows[int(bow)], bow_test ? " test" : "", gate_running ? "on" : "off",
                      daylight ? " day" : " night", light_comp.Get() ? (light_on ? "on" : "ready") : "-",
                      bolt_comp.Get() ? (bolt_on ? "on" : "ready") : "-", int(probes.size()));
        return b;
    }
}

// Time and weather marks on the game's own minimap and tracker (owner 2026-12-13: "really subtle ... the outline
// changes depending on the weather and an indicator traverses the compass/minimap clockwise depending on the time").
//
// No new widget: the game's own images only (review of 2026-12-13, design B on the minimap, A on the tracker).
// - Minimap (NaviMap_End2_C, NaviMap_C): its rim's crisp ring (Img_FrameEff4), shrunk to a small ring on the outer
//   track, goes round like a clock's hour hand (12 hours: 12 at the top, 3 on the right; owner 2026-12-14) in the
//   time of day's colour: blue at night, pink at dawn, yellow in the morning, gold by day, orange at dusk, violet in
//   the twilight (the colour tells day from night on a 12-hour face). The frame's base image takes the weather's
//   colour, a small shift from white: grey in cloud, blue-grey in rain, sand in a sandstorm.
// - Tracker (Compass_C, the bar Ims_Compass): a faint tint for the time (warm at dawn and dusk, cool and a little
//   dimmer at night) and the weather.
// With navigation set to None neither widget shows, so nothing does. The game's own values are kept and put back when
// the setting is off, outside free roam (the widgets hide there anyway) and when the mod clears.
// Cost: one setter per change, at most twice a second. The widgets are looked for only behind a loading screen or under
// a menu: GetAllWidgetsOfClass walks every object (31-205 ms on this PC, game test 2026-12-13, a hitch every 5 s while
// the minimap did not exist). The tracker belongs to the game instance and lives the whole session; the minimap is
// made when the player chooses it in the options (a menu).
#pragma once

#include "reflect.hpp"
#include "context.hpp"
#include "photo_mode.hpp"

#include <cmath>
#include <string>
#include <vector>

namespace WeatherNative::HudMarks
{
    using namespace R;

    inline bool enabled = true;          // setting "hud_marks"
    inline bool dump_next = false;       // dev: "hud_dump 1" logs the widgets' children
    inline double glint_offset = 0;      // dev: degrees, where the glow image's own glow sits (0 = at the top)
    inline double tint_amount = 1.0;     // dev: "hud_tint" scale of every tint
    inline double vis_read_at = 0;
    // A minimap the game has just made, seen at its Construct (dllmain's ProcessEvent hook, game thread): a load makes a
    // new one some seconds into play, where a walk of every object would show as a hitch (game test 2026-12-14)
    inline UObject* made_navi = nullptr;
    inline void Constructed(UObject* o)
    {
        UClass* c = o ? o->GetClassPrivate() : nullptr;
        if (!c) return;
        const auto n = c->GetName();
        if (n == L"NaviMap_End2_C" || n == L"NaviMap_C") made_navi = o;
    }
    inline double glint_alpha = 1.0;     // dev: "hud_glint_alpha", the hour mark's opacity (the game keeps the image hidden, alpha 0)
    inline double dot_scale = 0.10;      // dev: "hud_dot_scale", the rim ring shrunk to a small mark (132 units across: ~13)
    inline double dot_radius = 118;      // dev: "hud_dot_radius", its distance from the centre, on the outer track

    struct Kept
    {
        Ref img;
        float col[4]{1, 1, 1, 1};
        float angle = 0;
        bool col_saved = false, angle_saved = false, wrote_col = false;
        float xf[7]{0, 0, 1, 1, 0, 0, 0};   // the game's render transform (translation, scale, shear, angle)
        bool xf_saved = false, wrote_xf = false;
        int vis = -1;   // the game's visibility, when we showed it (the glint is hidden between the game's own animations)
        float w_col[4]{-1, -1, -1, -1};
        float w_angle = 1e9f;
        float w_xf[7]{};
    };
    inline std::vector<Kept> kept;
    inline Ref navi, compass;
    inline double last_find = -100, last_apply = -100;
    inline std::string said;

    inline Kept& Slot(UObject* img)
    {
        for (auto& k : kept) if (k.img.Same(img) && k.img.Get()) return k;
        Kept k; k.img.Set(img);
        if (auto* c = At<float>(img, L"ColorAndOpacity")) { std::memcpy(k.col, c, 16); k.col_saved = true; }
        if (auto* a = At<float>(img, L"RenderTransform.Angle")) { k.angle = *a; k.angle_saved = true; }
        if (auto* x = At<float>(img, L"RenderTransform")) { std::memcpy(k.xf, x, 28); k.xf_saved = true; }
        kept.push_back(k);
        return kept.back();
    }
    inline void Colour(UObject* img, const float rgba[4], bool own_alpha = false)
    {
        if (!img) return;
        Kept& k = Slot(img);
        if (!k.col_saved) return;
        float c[4];
        for (int i = 0; i < 4; ++i) c[i] = k.col[i] * rgba[i];
        if (own_alpha) c[3] = rgba[3];
        // the game's animations may write the colour too: ours again only when it differs from what we wrote
        const float* now_c = At<float>(img, L"ColorAndOpacity");
        bool same = now_c && std::abs(now_c[0] - c[0]) + std::abs(now_c[1] - c[1]) + std::abs(now_c[2] - c[2]) + std::abs(now_c[3] - c[3]) < 0.004f;
        if (same) return;
        Call(img, L"SetColorAndOpacity", {Struct(L"InColorAndOpacity", c, 16)});
        std::memcpy(k.w_col, c, 16);
        k.wrote_col = true;
    }
    // shown (HitTestInvisible) while we draw it; the game's visibility back on restore
    inline void Show(UObject* img)
    {
        if (!img) return;
        Kept& k = Slot(img);
        const int v = int(Call(img, L"GetVisibility", {}).Int());
        if (v == 3) return;
        if (k.vis < 0) k.vis = v;
        Call(img, L"SetVisibility", {Byte(L"InVisibility", 3)});
    }
    // the image moved and scaled (its own render transform; the game's back on restore)
    inline void Place(UObject* img, float x, float y, float scale)
    {
        if (!img) return;
        Kept& k = Slot(img);
        if (!k.xf_saved) return;
        const float t[7] = {x, y, scale, scale, 0, 0, 0};
        if (k.wrote_xf && std::abs(t[0] - k.w_xf[0]) + std::abs(t[1] - k.w_xf[1]) + std::abs(t[2] - k.w_xf[2]) < 0.05f) return;
        Call(img, L"SetRenderTransform", {Struct(L"InTransform", t, 28)});
        std::memcpy(k.w_xf, t, 28);
        k.wrote_xf = true;
    }
    inline void Angle(UObject* img, double deg)
    {
        if (!img) return;
        Kept& k = Slot(img);
        if (!k.angle_saved) return;
        const float a = float(k.angle + deg);
        if (std::abs(a - k.w_angle) < 0.2f) return;
        Call(img, L"SetRenderTransformAngle", {F(L"Angle", a)});
        k.w_angle = a;
    }
    inline void RestoreAll()
    {
        int n = 0;
        for (auto& k : kept) {
            UObject* img = k.img.Get();
            if (!img) continue;
            if (k.col_saved && k.wrote_col) { Call(img, L"SetColorAndOpacity", {Struct(L"InColorAndOpacity", k.col, 16)}); ++n; }
            if (k.angle_saved && k.w_angle < 1e8f) { Call(img, L"SetRenderTransformAngle", {F(L"Angle", k.angle)}); ++n; }
            if (k.xf_saved && k.wrote_xf) { Call(img, L"SetRenderTransform", {Struct(L"InTransform", k.xf, 28)}); ++n; }
            if (k.vis >= 0) { Call(img, L"SetVisibility", {Byte(L"InVisibility", k.vis)}); ++n; }
        }
        if (n) Log("hud marks: the minimap and tracker back as the game had them");
        kept.clear();
    }

    inline UObject* FindWidget(UObject* ctx, const wchar_t* cls_path)
    {
        static Ref lib;
        if (!lib.Get()) lib.Set(Find(STR("/Script/UMG.Default__WidgetBlueprintLibrary")));
        UObject* cls = Find(cls_path);
        if (!lib.Get() || !cls) return nullptr;
        UObject* found = nullptr;
        const Result r = Call(lib.Get(), L"GetAllWidgetsOfClass", {O(L"WorldContextObject", ctx), O(L"WidgetClass", cls), B(L"TopLevelOnly", false)});
        if (const uint8_t* p = r.Param(L"FoundWidgets", 16)) {
            struct Arr { UObject** data; int32_t num, max; };
            auto* a = reinterpret_cast<Arr*>(const_cast<uint8_t*>(p));
            for (int32_t i = 0; i < a->num && !found; ++i) found = a->data[i];
            if (a->data) FMemory::Free(a->data);
            a->data = nullptr; a->num = a->max = 0;
        }
        return found;
    }
    inline UObject* Child(UObject* w, const wchar_t* name) { UObject** f = w ? ObjectField(w, name) : nullptr; return f ? *f : nullptr; }

    inline void Dump(UObject* w, const char* what)
    {
        if (!w) { Log(std::string("hud dump: ") + what + ": none"); return; }
        std::string line = std::string("hud dump: ") + what + " " + NameOf(w) + " vis " + std::to_string(Call(w, L"GetVisibility", {}).Int()) + ":";
        for (const wchar_t* n : {L"Img_Base_00", L"Img_Base_01", L"Img_Base_Light", L"Img_Frame", L"Img_FrameEff", L"Img_FrameEff3", L"Img_FrameEff4", L"Ims_Compass", L"BlackBg"}) {
            UObject* c = Child(w, n);
            if (!c) continue;
            const float* col = At<float>(c, L"ColorAndOpacity");
            const float* ang = At<float>(c, L"RenderTransform.Angle");
            const float* piv = At<float>(c, L"RenderTransformPivot");
            const Result ro = Call(c, L"GetRenderOpacity", {});
            char b[200];
            std::snprintf(b, sizeof(b), " %s[vis %d op %.2f col %.2f,%.2f,%.2f,%.2f ang %.1f piv %.2f,%.2f]", Narrow(n).c_str(), int(Call(c, L"GetVisibility", {}).Int()),
                          ro.called ? ro.Out(L"ReturnValue", ro.fn) : -1.0, col ? col[0] : -1, col ? col[1] : -1, col ? col[2] : -1, col ? col[3] : -1,
                          ang ? *ang : -1, piv ? piv[0] : -1, piv ? piv[1] : -1);
            line += b;
        }
        Log(line);
    }

    // the weather's colour on the frame: a small shift from white
    inline void WeatherColour(int w, float out[4])
    {
        // clear, fair, cloudy, overcast, mist, drizzle, rain, heavy rain, thunderstorm, sandstorm, sea mist
        static const float c[11][3] = {{1, 1, 1}, {1, 1, 1}, {.86f, .88f, .9f}, {.78f, .8f, .84f}, {.86f, .88f, .9f}, {.76f, .82f, .92f},
                                       {.7f, .78f, .92f}, {.64f, .72f, .9f}, {.62f, .66f, .86f}, {1.f, .84f, .6f}, {.86f, .9f, .92f}};
        const int i = (w >= 0 && w < 11) ? w : 0;
        for (int k = 0; k < 3; ++k) out[k] = float(1.0 + (c[i][k] - 1.0) * tint_amount);
        out[3] = 1;
    }
    // the time's colour on the tracker: warm at dawn and dusk, cool and a little dimmer at night
    // The hour mark's colour for the time of day (0-24 h): keyframes blended linearly round the clock.
    inline void HourColour(double hour, float out[3])
    {
        static const double K[][4] = {
            {0.0, 0.62, 0.80, 1.00},   // night: light blue (a darker blue was lost on the night map: game test 2026-12-14)
            {4.5, 0.62, 0.80, 1.00},
            {6.0, 1.00, 0.55, 0.65},   // dawn: pink
            {8.0, 1.00, 0.90, 0.50},   // morning: yellow
            {12.0, 1.00, 0.78, 0.25},  // day: gold
            {16.0, 1.00, 0.78, 0.25},
            {18.0, 1.00, 0.45, 0.20},  // dusk: orange
            {19.5, 0.80, 0.62, 1.00},  // twilight: violet
            {21.0, 0.62, 0.80, 1.00},  // night
            {24.0, 0.62, 0.80, 1.00},
        };
        const double h = std::fmod(std::fmod(hour, 24.0) + 24.0, 24.0);
        for (size_t i = 1; i < sizeof(K) / sizeof(K[0]); i++) {
            if (h > K[i][0]) continue;
            const double t = (h - K[i - 1][0]) / (K[i][0] - K[i - 1][0]);
            for (int c = 0; c < 3; c++) out[c] = float(K[i - 1][c + 1] + (K[i][c + 1] - K[i - 1][c + 1]) * t);
            return;
        }
        out[0] = 0.62f; out[1] = 0.80f; out[2] = 1.0f;
    }

    inline void TimeColour(double hour, double night, float out[4])
    {
        const double warm = std::max(0.0, 1.0 - std::min(std::abs(hour - 6.5), std::abs(hour - 18.5)) / 1.5);   // 1 at 6:30 and 18:30
        double r = 1, g = 1 - 0.08 * warm, b = 1 - 0.2 * warm;   // amber
        r -= 0.22 * night; g -= 0.14 * night;                    // blue
        const double dim = 1.0 - 0.12 * night;
        out[0] = float(1 + (r * dim - 1) * tint_amount); out[1] = float(1 + (g * dim - 1) * tint_amount); out[2] = float(1 + (b * dim - 1) * tint_amount); out[3] = 1;
    }

    // hour 0-24, night 0-1 (the night's share), weather the Director's index, active: the mod's time and weather run
    inline void Tick(double now, UObject* ctx, double hour, double night, int weather, bool active)
    {
        // (the minimap lives through loads: a reload made no new one, game test 2026-12-14; the first is made some
        // seconds into the session's first play, caught at its Construct)
        if (made_navi) {
            if (made_navi != navi.Get()) { navi.Set(made_navi); Log("hud marks: minimap made, " + NameOf(made_navi)); }
            made_navi = nullptr;
        }
        // the look-up, where it cannot be seen: a loading screen or a menu, at most every 10 s
        // (the game pauses under its menus. The tracker is made some seconds into the first play of a session, not under
        // the loading screen nor in the first 2 s: found at the first menu or loading screen after it; a walk of every
        // object costs 100-270 ms, so never in play. Game test 2026-12-13)
        const bool unseen = !Context::cur.pawn || PhotoMode::paused;
        // (only one of the two exists at a time, by the navigation option: once one is found, the other is looked for
        // behind loading screens only, every 30 s; the walk cost 690 ms under a menu, game test 2026-12-13)
        const bool have_one = navi.Get() || compass.Get();
        // Switching the navigation display in the options makes the other widget there and then, with no loading screen:
        // when the one we hold goes from shown to hidden in free roam, look once more at the next menu or pause
        // (the minimap was never found after a switch in the options: game test 2026-12-14)
        static int held_vis = -1;
        static bool look_again = false;
        if (have_one && !(navi.Get() && compass.Get()) && !unseen && Context::cur.free_roam && !Context::cur.battle && now - vis_read_at >= 1.0) {
            vis_read_at = now;
            UObject* w = navi.Get() ? navi.Get() : compass.Get();
            const int v = int(Call(w, L"GetVisibility", {}).Int());
            const bool hidden = v == 1 || v == 2;
            if (hidden && held_vis >= 0 && held_vis != 1 && held_vis != 2) { look_again = true; Log("hud marks: the " + std::string(navi.Get() ? "minimap" : "tracker") + " went hidden, the other is looked for at the next menu"); }
            held_vis = v;
        }
        const bool may_search = !have_one ? now - last_find >= 10.0 : ((look_again || !Context::cur.pawn) && now - last_find >= (look_again ? 2.0 : 30.0));
        if (look_again && may_search && unseen) look_again = false;
        if (enabled && unseen && (!navi.Get() || !compass.Get()) && may_search && ctx) {
            last_find = now;
            // The tracker (Compass_C) and the minimap (NaviMap_End2_C) belong to the game instance and are drawn on the
            // game's own layer (no parent, not "in the viewport"): the widget library's search returned neither (game
            // test 2026-12-13; the minimap only exists once the navigation option is set to Minimap). One walk of every
            // object, behind a loading screen or a pause, until both are found; they live the whole session.
            // (FindFirstOf by class name did not return them: the class's template, Default__..., comes first)
            {
                static Ref cls_compass, cls_navi2, cls_navi;
                if (!cls_compass.Get()) cls_compass.Set(Find(STR("/Game/Menu/Resident/Field/Compass.Compass_C")));
                if (!cls_navi2.Get()) cls_navi2.Set(Find(STR("/Game/Menu/Resident/Field/NaviMap_End2.NaviMap_End2_C")));
                if (!cls_navi.Get()) cls_navi.Set(Find(STR("/Game/Menu/Resident/Field/NaviMap.NaviMap_C")));
                UObject* got_compass = compass.Get();
                UObject* got_navi = navi.Get();
                int named = 0;
                auto live = [](UObject* o) { return o->GetName().rfind(L"Default__", 0) != 0; };
                UObjectGlobals::ForEachUObject([&](UObject* o, int32, int32) {
                    if (!o) return LoopAction::Continue;
                    UClass* c = o->GetClassPrivate();
                    if (!c) return LoopAction::Continue;
                    const UObject* co = static_cast<UObject*>(c);
                    if (!got_compass && (co == cls_compass.Get() || c->GetName() == L"Compass_C")) { ++named; if (live(o)) got_compass = o; }
                    else if (!got_navi && (co == cls_navi2.Get() || co == cls_navi.Get() || c->GetName() == L"NaviMap_End2_C" || c->GetName() == L"NaviMap_C")) {
                        ++named; if (live(o)) got_navi = o;
                    }
                    return got_compass && got_navi ? LoopAction::Break : LoopAction::Continue;
                });
                if (got_compass) compass.Set(got_compass);
                if (got_navi) navi.Set(got_navi);
                static int tries = 0;
                if (++tries <= 6) Log(std::string("hud marks: search, ") + std::to_string(named) + " of their classes");
            }
            const std::string s = std::string("minimap ") + (navi.Get() ? NameOf(navi.Get()) : "none") + ", tracker " + (compass.Get() ? NameOf(compass.Get()) : "none");
            if (s != said) { said = s; Log("hud marks: " + s); }
        }
        if (!enabled || !active || !Context::cur.free_roam || Context::cur.battle) { if (!kept.empty()) RestoreAll(); return; }
        if (dump_next) { dump_next = false; Dump(navi.Get(), "minimap"); Dump(compass.Get(), "tracker"); }
        if (now - last_apply < 0.5) return;
        last_apply = now;
        float wc[4], tc[4];
        WeatherColour(weather, wc);
        TimeColour(hour, night, tc);
        if (UObject* n = navi.Get()) {
            Colour(Child(n, L"Img_Base_01"), wc);
            // The hour mark: the rim's crisp ring (Img_FrameEff4, hidden by the game between its animations) shrunk to a
            // small ring on the outer track, where a clock's hour hand points (12 hours), in the time of day's colour.
            // (Every glow image of the minimap is a whole ring, so turning one shows nothing: game test 2026-12-13.)
            const double th = std::fmod(std::fmod(hour, 12.0) / 12.0 * 360.0 + glint_offset + 360.0, 360.0) * 3.14159265358979 / 180.0;
            const float x = float(dot_radius * std::sin(th)), y = float(-dot_radius * std::cos(th));
            float hc[3];
            HourColour(hour, hc);
            UObject* g = Child(n, L"Img_FrameEff4");
            Place(g, x, y, float(dot_scale));
            const float gc[4] = {hc[0], hc[1], hc[2], float(glint_alpha)};
            Show(g);
            Colour(g, gc, true);   // its own alpha: the game keeps it at 0 between animations (hud_dump)
        }
        if (UObject* c = compass.Get()) {
            const float mix[4] = {tc[0] * wc[0], tc[1] * wc[1], tc[2] * wc[2], 1};
            Colour(Child(c, L"Ims_Compass"), mix);
        }
    }

    inline bool Setting(const std::string& k, const std::string& v)
    {
        if (k == "hud_marks") { enabled = std::atof(v.c_str()) != 0; return true; }
        if (k == "hud_dump") { dump_next = true; return true; }
        if (k == "hud_glint_offset") { glint_offset = std::atof(v.c_str()); return true; }
        if (k == "hud_dot_scale") { dot_scale = std::atof(v.c_str()); return true; }
        if (k == "hud_dot_radius") { dot_radius = std::atof(v.c_str()); return true; }
        if (k == "hud_glint_alpha") { glint_alpha = std::atof(v.c_str()); return true; }
        if (k == "hud_tint") { tint_amount = std::atof(v.c_str()); return true; }
        return false;
    }
}

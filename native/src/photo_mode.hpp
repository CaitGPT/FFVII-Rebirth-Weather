// Photo mode (owner-approved 2026-12-11): the weather stays on and holds still while the game is paused,
// so a photo keeps the rain, the dark sky and even a lightning flash under way.
//
// How the game does it (research build-research/photo-mode.md): photo mode opens from the Main Menu (field) or the
// pause menu (battle) with G, and the game stays paused under it (UGameplayStatics.IsGamePaused; the harness checks it
// before every photo). Its menu is one resident widget, /Game/Menu/Resident/System/Screenshot.Screenshot_C (a native
// UEndCameraModeMenu), kept by the game instance (its texts read at <GameInstance>.Screenshot.WidgetTree...). The
// Blueprint has no functions or events of its own (decompiled 2026-12-11): there is nothing to bind to.
//
// Before this, the helper did nothing different under a pause: the director never reads it, our safe point keeps
// firing under a paused menu (Steam log 2026-12-11, the 19:24 slot-10 save: 10-second scans went on through the Main
// Menu), and every timer is real time (Now()). Fades and fronts went on, strikes flashed and thundered over the frozen
// world, a front could arrive mid-photo, and townsfolk were hidden or shown as the photo camera turned.
//
// Now:
// * Freeze: while the game is paused (photo_freeze 2, the default; 1 = only once photo mode has shown in this pause;
//   0 = off) the core writes nothing. Sun, exposure, fog, tint, wetness, sky texture and a flash under way stay exactly
//   as on the last frame before the pause; no strikes, fronts, fades, parts, shelter, townsfolk or elements. The rain is
//   left as the game holds it (a paused world does not tick Niagara). When the game runs again every deadline moves on
//   by the paused time (fronts, staged rain, strikes and their thunder, fading parts, sky extras), so the weather goes
//   on from where it stopped. A gap with no safe point over 2 s (a pause or load we did not see) counts the same way.
// * "Weather now" (force) chosen while frozen applies at once (the Ctrl+Shift+W window pauses the game itself).
// * photo_weather: a weather only for photo mode, put on when photo mode shows and taken off when it goes. Effects the
//   scene had are hidden, not stopped, so leaving photo mode puts back exactly what was there, frozen drops included.
//   Only where the director runs (the owner's rule: our weather only while fast travel is available).
// Cost: one IsGamePaused call every 0.1 s; while paused, one IsVisible call every 0.1 s; one widget lookup.
#pragma once
#include "director.hpp"

#include <map>

namespace WeatherNative::PhotoMode
{
    using namespace R;
    using namespace Core;
    using Director::W;

    struct Config
    {
        int freeze = 2;              // 2 any pause, 1 only once photo mode has shown in this pause, 0 off
        std::string weather;         // photo_weather: a weather name, "" = as it is
    } cfg;

    bool paused = false, photo = false, frozen = false, seen_photo = false;
    double frozen_at = 0, frozen_total = 0, last_seen = 0, last_widget_check = 0, last_find = -100, hidden_since = -1, last_pause_check = -100;
    int pauses = 0, photos = 0, gaps = 0;
    Ref widget;
    std::string widget_how = "not looked for", force_seen;
    std::mutex status_mutex;
    std::string status_line = "photo: not started";

    // photo_weather: what it changed, to put back
    bool override_on = false;
    W override_w = Director::WCount;
    struct Saved
    {
        std::string sky;
        Channel ch[ChCount];
        uint8_t tint[3]{};
        bool wet_party = false;
        double flash = 0;
    } saved;
    std::vector<std::string> started, hidden;   // parts the override started; effects it hid
    std::map<std::string, double> sounds;       // sounds it changed: their volume before

    UObject* Statics()
    {
        static Ref s;
        if (!s.Get()) s.Set(Find(STR("/Script/Engine.Default__GameplayStatics")));
        return s.Get();
    }

    bool IsPaused(UObject* ctx)
    {
        UObject* s = Statics();
        return s && ctx && Call(s, L"IsGamePaused", {O(L"WorldContextObject", ctx)}).Bool();
    }

    // The photo mode menu: a live UEndCameraModeMenu (the game keeps one, "Screenshot", for the session), found with the
    // game's own GetAllWidgetsOfClass (a walk over the user widgets by class) and then kept as a Ref.
    // Never UE4SS's StaticFindObject/FindObject with an outer: in UE4SS 3.0.1 that walks every object and reads
    // Outer->GetOuterPrivate() past the end of the outer chain, a null read at +0x20 on the first object with no outer
    // (UEPseudo UObjectGlobals.cpp FindObject, lines 144-155). That crashed the game test of 2026-12-11 20:11:07Z.
    // Only looked for when something needs it (photo_freeze 1 or a photo_weather), at most every 5 s while paused.
    bool NeedWidget() { return cfg.freeze == 1 || !cfg.weather.empty(); }
    UObject* Widget(UObject* ctx, double now)
    {
        if (UObject* w = widget.Get()) return w;
        if (!ctx || !NeedWidget() || now - last_find < 5.0) return nullptr;
        last_find = now;
        static Ref cls_ref, lib;
        static bool cls_looked = false;
        if (!cls_ref.Get() && !cls_looked) {
            Slow s_("photo: class lookup");
            cls_looked = true;   // once: a full-path Find with no outer (the form the rest of the helper uses)
            cls_ref.Set(Find(STR("/Script/EndGame.EndCameraModeMenu")));
        }
        UObject* cls = cls_ref.Get();
        if (!cls) { widget_how = "class EndCameraModeMenu not found"; return nullptr; }
        if (!lib.Get()) lib.Set(Find(STR("/Script/UMG.Default__WidgetBlueprintLibrary")));
        if (!lib.Get()) { widget_how = "WidgetBlueprintLibrary not found"; return nullptr; }
        UObject* found = nullptr;
        {
            Slow s_("photo: widget search");
            const Result r = Call(lib.Get(), L"GetAllWidgetsOfClass", {O(L"WorldContextObject", ctx),
                O(L"WidgetClass", cls), B(L"TopLevelOnly", false)});
            if (const uint8_t* p = r.Param(L"FoundWidgets", 16)) {
                struct Arr { UObject** data; int32_t num, max; };
                auto* a = reinterpret_cast<Arr*>(const_cast<uint8_t*>(p));
                for (int32_t i = 0; i < a->num && !found; ++i) found = a->data[i];
                if (a->data) FMemory::Free(a->data);
                a->data = nullptr; a->num = a->max = 0;
            } else if (!r.called) widget_how = "GetAllWidgetsOfClass not called: " + r.why;
        }
        if (found) {
            widget.Set(found);
            if (!widget.Get()) { widget.Clear(); return nullptr; }   // not a live object after all
            widget_how = "GetAllWidgetsOfClass";
            Log("photo mode: menu widget " + NameOf(found));
        } else if (widget_how.rfind("GetAllWidgetsOfClass not called", 0) != 0) widget_how = "not found yet";
        return widget.Get();
    }
    // Shown: visible (the game paused). Logged when it changes, for the game test.
    // The game shows its photo mode menu without putting it in the viewport or a panel (game test 2026-12-11: visible
    // 1, in viewport 0, in a panel 0 while photo mode was up), and the widget only exists from the first time photo
    // mode opens; with the game paused, visible is the test. The other two reads (two game calls ten times a second
    // while paused) only fed the log line, and are gone.
    bool Shown(UObject* w)
    {
        const bool visible = Call(w, L"IsVisible", {}).Bool();
        static int last = -1;
        if (int(visible) != last) {
            last = int(visible);
            Log(std::string("photo mode: menu visible ") + (visible ? "1" : "0"));
        }
        return visible;
    }

    // ---- time: every deadline moves on by the time the game stood still ----
    void Shift(double d)
    {
        Director::until += d;
        Director::next_strike += d;
        for (auto& p : Director::pending) p.at += d;
        for (auto& t : Director::remembered_until) if (t > 0) t += d;
        for (auto& s : strikes) { s.t0 += d; if (s.thunder_at >= 0) s.thunder_at += d; }
        for (auto& o : owned) if (o.stop_at >= 0) o.stop_at += d;
        namespace X = SkyExtras;
        X::last_bolt += d; X::stroke_lit += d;
        if (X::bolt_hold_until > 0) X::bolt_hold_until += d;
        X::bow_t0 += d; X::bow_hold_until += d; X::bow_out_until += d; X::bow_last_move += d; X::bow_last_check += d;
        if (X::last_rain > -1e8) X::last_rain += d;
    }

    // ---- effects in a paused world ----
    // A new Niagara system in a paused world draws nothing (it never ticks): run it on by a little over a second
    // (the asset's own warm-up call), so the air is full of drops at once.
    void Prewarm(UObject* comp)
    {
        if (!comp) return;
        Slow s_("photo: prewarm");
        const Result r = Call(comp, L"AdvanceSimulationByTime", {F(L"SimulateTime", 1.2), F(L"TickDeltaSeconds", 0.05)});
        if (!r.called) Call(comp, L"AdvanceSimulation", {I(L"TickCount", 24), F(L"TickDeltaSeconds", 0.05)});
    }
    std::vector<UObject*> LiveEffects()
    {
        std::vector<UObject*> v;
        for (auto& o : owned) if (!o.sound && o.stop_at < 0) if (UObject* c = o.comp.Get()) v.push_back(c);
        return v;
    }
    // ---- the party hidden ----
    // Photo mode's "hide party" hides Cloud's actor, and the rain and sand go with it: they are attached to him, and an
    // actor's hidden flag hides every component it owns (owner report 2026-12-12; game test: the effects still active
    // and visible, nothing drawn). While the player's actor is hidden, copies owned by the world (SpawnSystemAtLocation:
    // the world settings actor owns them) stand where each effect is, run on by Prewarm so the air is full at once.
    std::vector<Ref> stand_ins;
    bool stand_in_on = false;
    double last_hide_check = 0;
    void KillStandIns(const char* why)
    {
        int n = 0;
        for (auto& r : stand_ins) if (UObject* c = r.Get()) {
            Call(c, L"SetVisibility", {B(L"bNewVisibility", false), B(L"bPropagateToChildren", true)});
            Call(c, L"K2_DestroyComponent", {O(L"Object", Call(c, L"GetOwner", {}).Object())});
            ++n;
        }
        stand_ins.clear();
        if (stand_in_on) Log("photo: party shown again, " + std::to_string(n) + " stand-in effects removed (" + why + ")");
        stand_in_on = false;
    }
    void StandIns(double now)
    {
        if (now - last_hide_check < 0.25) return;
        last_hide_check = now;
        UObject* p = Pawn();
        bool hidden = false;
        if (p) GetBool(p, L"bHidden", hidden);
        if (!hidden) { if (stand_in_on) KillStandIns("party visible"); return; }
        if (stand_in_on) return;
        stand_in_on = true;
        static Ref lib;
        if (!lib.Get()) lib.Set(Find(STR("/Script/Niagara.Default__NiagaraFunctionLibrary")));
        int n = 0;
        for (auto& o : owned) {
            if (o.sound || o.stop_at >= 0 || o.path.empty()) continue;
            UObject* c = o.comp.Get();
            UObject* asset = AssetReady(o.path);
            if (!c || !asset || !lib.Get()) continue;
            const Result lr = Call(c, L"K2_GetComponentLocation", {});
            const Result rr = Call(c, L"K2_GetComponentRotation", {});
            const uint8_t* lv = lr.Param(L"ReturnValue", 12);
            const uint8_t* rv = rr.Param(L"ReturnValue", 12);
            if (!lv || !rv) continue;
            float l[3], r[3];
            std::memcpy(l, lv, 12);
            std::memcpy(r, rv, 12);
            UObject* s = Call(lib.Get(), L"SpawnSystemAtLocation", {O(L"WorldContextObject", c), O(L"SystemTemplate", asset),
                V(L"Location", l[0], l[1], l[2]), Rot(L"Rotation", r[0], r[1], r[2]), V(L"Scale", 1, 1, 1),
                B(L"bAutoDestroy", false), B(L"bAutoActivate", true), Byte(L"PoolingMethod", 0), B(L"bPreCullCheck", false)}).Object();
            if (!s) continue;
            Prewarm(s);
            Ref ref; ref.Set(s);
            stand_ins.push_back(ref);
            ++n;
        }
        Log("photo: party hidden; " + std::to_string(n) + " stand-in effects keep the weather in view");
    }

    // Effects stopped while frozen would keep their drops hanging in the paused world: remove the ones that were
    // running before (`before`) and are stopping now. Game time stands at frozen_at, so parts that were already fading
    // out when the game paused keep the rest of their fade for after it.
    void KillJustStopped(const std::vector<UObject*>& before)
    {
        for (auto& o : owned)
            if (!o.sound && o.stop_at >= 0 && std::find(before.begin(), before.end(), o.comp.raw) != before.end())
                o.stop_at = frozen_at - 1;
        ReapOwned(frozen_at);
    }

    // "Weather now" while frozen: the director's own change, but at once
    void Snap(W w, double now)
    {
        const auto before = LiveEffects();
        Director::Begin(w, 0.05, false);   // targets, sky texture, parts started and stopped
        if (stand_in_on) { KillStandIns("weather changed"); last_hide_check = 0; }   // built again from the new effects
        if (Director::Looks[w].strikes_per_min <= 0) EndStrikes(0.5);
        Director::pending.clear();
        for (auto& k : ch) k.cur = k.target;
        KillJustStopped(before);
        for (UObject* c : LiveEffects()) if (std::find(before.begin(), before.end(), c) == before.end()) Prewarm(c);
        force_write = true;
        Write(0.0);
        GroundWet::Set(float(std::clamp(ch[Wetness].cur, 0.0, 1.0)), true);
        Log(std::string("photo: weather now ") + Director::WName[w] + ", at once (game paused)");
    }

    // ---- photo_weather ----
    void Save()
    {
        saved.sky = sky_texture;
        for (int i = 0; i < ChCount; ++i) saved.ch[i] = ch[i];
        std::memcpy(saved.tint, tint_rgb, 3);
        saved.wet_party = wet_party;
        saved.flash = Flash(frozen_at) * std::clamp(ch[FlashGain].cur, 0.0, 1.0);   // the flash on screen when it froze
        started.clear(); hidden.clear(); sounds.clear();
    }

    void SetVisible(const std::string& key, bool on)
    {
        if (Owned* o = FindOwned(key)) if (UObject* c = o->comp.Get())
            Call(c, L"SetVisibility", {B(L"bNewVisibility", on), B(L"bPropagateToChildren", true)});
    }

    // The parts weather w has: the same table as Director::Parts (keep the two in step).
    void OverrideParts(W w, double now)
    {
        using namespace Director;
        const Look& l = Looks[w];
        const double v = std::clamp(settings.volume, 0.0, 1.0);
        const auto before = LiveEffects();
        auto fx = [&](const char* name, bool on, const std::string& path) {
            const std::string k = std::string("fx:") + name;
            const bool ours = std::find(started.begin(), started.end(), k) != started.end();
            const auto hid = std::find(hidden.begin(), hidden.end(), k);
            if (on) {
                if (hid != hidden.end()) { SetVisible(k, true); hidden.erase(hid); }
                else if (!FindOwned(k)) { StartOwned(k, path, false, 1.0, 0.0); started.push_back(k); if (Owned* o = FindOwned(k)) Prewarm(o->comp.Get()); }
            } else if (FindOwned(k)) {
                if (ours) { StopOwned(k, 0.05); std::erase(started, k); }
                else if (hid == hidden.end()) { SetVisible(k, false); hidden.push_back(k); }
            }
        };
        auto snd = [&](const char* name, double vol, const std::string& path) {
            const std::string k = std::string("snd:") + name;
            const bool ours = std::find(started.begin(), started.end(), k) != started.end();
            Owned* o = FindOwned(k);
            if (o && !ours && !sounds.count(k)) sounds[k] = o->base;
            if (vol > 0.01) { if (!o) { StartOwned(k, path, true, vol, 0.3); started.push_back(k); } else SetOwnedVolume(k, vol, 0.3); }
            else if (o) { if (ours) { StopOwned(k, 0.3); std::erase(started, k); } else SetOwnedVolume(k, 0.0, 0.3); }
        };
        fx("rain1", l.rain == 1 || l.rain >= 3, RainLight);
        fx("rain2", l.rain >= 2, RainDense);
        fx("splash", l.rain >= 2, Splash);
        fx("sand", l.sand, SandFx);
        fx("dust", l.sand, DustFx);
        fx("dust2", l.sand, DustFx);
        const double lv = v * Director::Loud;
        snd("rain", (l.rain == 0 ? 0.0 : l.rain == 1 ? 0.45 : l.rain == 2 ? 0.8 : 1.0) * lv, RainSnd);
        snd("wind", l.wind * 0.8 * lv, WindSnd);
        snd("gale", (l.wind >= 0.7 ? (l.wind - 0.5) * 1.6 : 0.0) * lv, GaleSnd);
        snd("sand", (l.sand ? 1.0 : 0.0) * lv, SandSnd);
        snd("roll", (l.strikes_per_min > 0 ? 0.35 : 0.0) * lv, RollSnd);
        KillJustStopped(before);
        const bool wet = settings.wet_outfits && l.rain >= 2;
        if (wet != wet_party) ApplyWetParty(wet);
    }

    void Override(W w, double now)
    {
        if (!Director::Ready(w)) return;   // the loader serves one asset a frame, paused or not
        if (!override_on) Save();
        using namespace Director;
        const Look& l = Looks[w];
        double fog = l.fog, amount = l.tint_amount;
        uint32_t tint = l.tint;
        TimeOfDayAir(w, fog, tint, amount);
        const double want[ChCount] = {l.sun, l.exposure, fog, l.wet, ch[FlashGain].cur, amount, l.wind};
        for (int i = 0; i < ChCount; ++i) ch[i].cur = ch[i].target = want[i];
        if (amount > 0) { tint_rgb[0] = uint8_t(tint >> 16); tint_rgb[1] = uint8_t(tint >> 8); tint_rgb[2] = uint8_t(tint); }
        SkyTo(SkyTexture(l.sky), 0.0);
        OverrideParts(w, now);
        active = true;
        clearing = false;
        force_write = true;
        Write(0.0);
        GroundWet::Set(float(l.wet), true);
        override_on = true;
        override_w = w;
        Log(std::string("photo: weather for the photo: ") + WName[w]);
    }

    void Restore(double now)
    {
        const auto before = LiveEffects();
        for (auto& k : started) StopOwned(k, k.rfind("snd:", 0) == 0 ? 0.3 : 0.05);
        KillJustStopped(before);
        for (auto& k : hidden) SetVisible(k, true);
        for (auto& [k, base] : sounds) SetOwnedVolume(k, base, 0.3);
        if (wet_party != saved.wet_party) ApplyWetParty(saved.wet_party);
        for (int i = 0; i < ChCount; ++i) ch[i] = saved.ch[i];
        std::memcpy(tint_rgb, saved.tint, 3);
        sky_texture = saved.sky;
        ApplySkyTexture();
        force_write = true;
        Write(saved.flash);
        GroundWet::Set(float(std::clamp(ch[Wetness].cur, 0.0, 1.0)), true);
        started.clear(); hidden.clear(); sounds.clear();
        override_on = false;
        override_w = Director::WCount;
        Log("photo: the weather as it was");
    }

    // ---- once a frame, from Core::Frame after the context read; true = frozen (the caller does nothing more) ----
    std::string Line();
    void Publish(double now)
    {
        static double last = 0;
        if (now - last < 0.5) return;
        last = now;
        std::string s = Line();
        std::lock_guard g(status_mutex);
        status_line = std::move(s);
    }

    // photo_debug 1 (test knob, owner report 2026-12-12: "in photo mode weather disappears after a few seconds"):
    // once a second while frozen, what the effects, the fog and the world clock are doing, to see who takes it away
    int debug = 0;
    double last_debug = 0;
    void Debug(double now, UObject* ctx)
    {
        if (!debug || now - last_debug < 1.0) return;
        last_debug = now;
        std::string s = "photo debug: held " + std::to_string(int(now - frozen_at)) + " s";
        if (UObject* st = Statics(); st && ctx) {
            char b[96];
            std::snprintf(b, sizeof(b), "; world time %.2f, real %.2f, dilation %.2f",
                Call(st, L"GetTimeSeconds", {O(L"WorldContextObject", ctx)}).Float(),
                Call(st, L"GetRealTimeSeconds", {O(L"WorldContextObject", ctx)}).Float(),
                Call(st, L"GetGlobalTimeDilation", {O(L"WorldContextObject", ctx)}).Float());
            s += b;
        }
        for (auto& o : owned) {
            UObject* c = o.comp.Get();
            if (o.sound || o.stop_at >= 0) continue;
            s += "; " + o.key + (c ? std::string(" active ") + (Call(c, L"IsActive", {}).Bool() ? "1" : "0") +
                 " visible " + (Call(c, L"IsVisible", {}).Bool() ? "1" : "0") + " paused " + (Call(c, L"IsPaused", {}).Bool() ? "1" : "0")
                 : std::string(" gone"));
        }
        if (!fogs.empty()) if (UObject* f = fogs[0].c.Get()) if (float* v = AtOff<float>(f, fogs[0].off_density)) {
            char b[64]; std::snprintf(b, sizeof(b), "; fog0 density %.5f (level %.5f)", *v, fogs[0].density); s += b;
        }
        Log(s);
    }

    bool Frame(double now)
    {
        Publish(now);
        UObject* ctx = world_context.Get();
        const auto& c = Context::cur;
        if (last_seen > 0 && !frozen && now - last_seen > 2.0) {
            const double d = now - last_seen;
            Shift(d);
            if (++gaps <= 20) { char b[96]; std::snprintf(b, sizeof(b), "photo: no frames for %.1f s; the weather waited", d); Log(b); }
        }
        last_seen = now;
        // ten times a second, not every frame: a freeze or a thaw a tenth of a second late is not visible (the fades
        // take seconds to minutes; the screen keeps the values written until then)
        if (now - last_pause_check >= 0.1 || !c.pawn || !ctx) {
            last_pause_check = now;
            paused = c.pawn && ctx && IsPaused(ctx);
        }

        if (!paused) { photo = false; hidden_since = -1; }
        else if (now - last_widget_check >= 0.1) {
            last_widget_check = now;
            UObject* w = Widget(ctx, now);   // a live Ref or null
            const bool shown = w && Shown(w);
            if (shown) {
                hidden_since = -1;
                if (!photo) { photo = true; ++photos; Log("photo mode: open"); }
            } else if (photo) {
                if (hidden_since < 0) hidden_since = now;
                else if (now - hidden_since >= 0.5) { photo = false; Log("photo mode: closed"); }
            }
        }
        if (photo) seen_photo = true;
        const bool want = cfg.freeze >= 2 ? paused : cfg.freeze == 1 ? (paused && seen_photo) : false;
        if (!paused) seen_photo = false;

        if (want && !frozen) {
            frozen = true;
            frozen_at = now;
            ++pauses;
            force_seen = Director::settings.force;
            Log(std::string("photo: game paused; the weather holds still") + (Director::running ? "" : " (no weather of ours here)"));
        }
        if (!want && frozen) {
            KillStandIns("game runs again");
            if (override_on) Restore(now);
            frozen = false;
            const double d = now - frozen_at;
            Shift(d);
            frozen_total += d;
            char b[96];
            std::snprintf(b, sizeof(b), "photo: game runs again; the weather goes on after %.1f s", d);
            Log(b);
        }
        if (!frozen) return false;

        const W pw = (photo && !cfg.weather.empty()) ? Director::Named(cfg.weather) : Director::WCount;
        if (pw != Director::WCount && Director::running) {
            if (!override_on || pw != override_w) Override(pw, now);
        } else if (override_on) {
            Restore(now);
        } else if (Director::settings.force != force_seen) {
            const W f = Director::Named(Director::settings.force);
            if (Director::settings.force.empty() || f == Director::WCount || !Director::running) force_seen = Director::settings.force;
            else if (Director::Ready(Director::Effective(f))) {
                Snap(Director::Effective(f), now);
                Director::until = now + 1e9;   // as the director's own "set now"
                force_seen = Director::settings.force;
            }
        }
        try { Debug(now, ctx); } catch (...) {}
        try { StandIns(now); } catch (...) { Log("photo: stand-ins failed"); }
        if (now - last_fog_refresh > 0.25 && FogRefreshDue()) RefreshFogs();   // a snap's fog values reach the screen
        { Slow s_("fog queue"); WorkFogQueue(); }
        return true;
    }

    bool Setting(const std::string& k, const std::string& v)
    {
        if (k == "photo_debug") { debug = std::atoi(v.c_str()); return true; }
        if (k == "photo_freeze") { cfg.freeze = std::clamp(std::atoi(v.c_str()), 0, 2); return true; }
        if (k == "photo_weather") {
            if (v == "auto" || v == "-" || v.empty()) cfg.weather.clear();
            else if (Director::Named(v) != Director::WCount) cfg.weather = v;
            else Log("photo_weather: unknown weather " + v);
            return true;
        }
        return false;
    }

    std::string Line()
    {
        char b[256];
        std::snprintf(b, sizeof(b), "photo: freeze %d, paused %d, photo mode %d, %s%s; pauses %d, photo modes %d, gaps %d, held %.0f s; menu widget %s",
                      cfg.freeze, paused, photo, frozen ? "frozen" : "running",
                      override_on ? (std::string(", photo weather ") + Director::WName[override_w]).c_str() : "",
                      pauses, photos, gaps, frozen_total + (frozen ? Now() - frozen_at : 0.0), widget_how.c_str());
        return b;
    }
    // read from Lua's thread: a copy made on the game thread
    std::string Status() { std::lock_guard g(status_mutex); return status_line; }
}

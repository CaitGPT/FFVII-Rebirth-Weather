// Wind on the party's hair and cloth, scaled by the weather's Wind channel.
//
// How the game moves hair, capes and skirts: Square Enix's Bonamik physics, run per character by a
// USQEX_KBD_Component (KBDRt) that the character's skeletal mesh asks for through its SQEX_KBD_AssetUserData (Cloud's
// PC0000_00 lists PC0000_00_BNM). Not Chaos/APEX cloth, not AnimDynamics, not a WindDirectionalSource: nothing placed
// in the open world feeds those. Bonamik wind comes in two kinds per KBD component, both kept in one list keyed by an
// "Outer" object (exe 1.005, read offline; research build-research\wind-characters.md):
//   * local winds  SQEX_Bonamik_AddOrSetWind(Direct): the Offset is relative to the given component (anim notifies);
//   * world winds  SQEX_Bonamik_AddOrSetWorldWind: the Offset is a world transform. The game's own world wind is one of
//     these: each frame the KBD asks the game's wind source for a vector at the character, shapes it with the area's
//     Bonamik wind asset (Grasslands: Wind_Directional_Lv2) and calls AddOrSetWorldWind with the vector's orientation
//     as the Offset rotation (no inverse of the character's rotation: world space), keyed by the mesh's owner.
//   A local wind with bDisableWorldWind (cutscene notifies) mutes every world wind, ours included.
//
// What this does: adds one world wind of our own to each party member's KBD component, keyed by the KBD class default
// object (never a key the game uses), with a FSQEX_BonamikWind_Desc copied from the game's own presets
// /Game/Motion/BonamikWind/Wind_Directional_Lv1/2/3/5 and its speeds, pulse and noise interpolated by level
// (level = 5 * strength * gain: rain 0.4 -> 2 (a breeze between Lv2 and Lv3), heavy 0.7 -> 3.5, storm 0.8 -> 4,
// sandstorm 1.0 -> 5 = the game's gale). Lv4 is left out: its 5 Hz pulse and spatial noise 10 are a special effect,
// not a stronger wind. The rotation is the plant wind's direction (the source blows along its +X). Taking it off is
// SQEX_Bonamik_RemoveWind(Component, Outer) with the same key: the game's own winds are never touched, nothing of
// theirs is written, so the restore is exact by construction.
//
// Fallback (setting wind_chars_mode 2): the same desc as a local wind (AddOrSetWindDirect) relative to the mesh, its
// Offset yaw refreshed as the character turns. For the case the world-wind path turns out to be muted in the field.
//
// Cost: one ProcessEvent per member when the level or direction moved enough (at most one member per frame), a
// refresh every 8 s, a party read every 2 s (GetAllPartyMembers; never FindAllOf). Game-thread only (the core's frame).
// Fail safe: a missing class, function, parameter or struct layout disables the feature and says why once.
#pragma once
#include "reflect.hpp"
#include "wet_extra.hpp"   // R::PartyMembers
#include <Unreal/FMemory.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <set>
#include <string>
#include <vector>

namespace WeatherNative
{
    void Log(const std::string& line);
    double Now();
    RC::Unreal::UObject* AssetReady(const std::string& path);
    bool AssetFailed(const std::string& path);
}

namespace WeatherNative::WindChars
{
    using namespace R;

    // ---- settings (director: "wind_chars", "wind_chars_gain", "wind_chars_mode", "wind_chars_max") ----
    inline bool enabled = true;
    inline double gain = 0.75;      // level = 5 * strength * gain; 0.75 (owner 2026-12-11: hair blew far harder than the
                                    // sand and the plants in a sandstorm): rain 1.5, heavy 2.6, storm 3, sandstorm 3.75
    inline int mode = 1;            // 1 world wind (default), 2 local wind relative to the mesh
    inline double max_level = 5.0;  // cap (5 = the game's Lv5 gale)

    // ---- the game's presets (the anchors of the level scale) ----
    struct Anchor { int level; const char* path; };
    constexpr Anchor Anchors[] = {
        {1, "/Game/Motion/BonamikWind/Wind_Directional_Lv1.Wind_Directional_Lv1"},
        {2, "/Game/Motion/BonamikWind/Wind_Directional_Lv2.Wind_Directional_Lv2"},
        {3, "/Game/Motion/BonamikWind/Wind_Directional_Lv3.Wind_Directional_Lv3"},
        {5, "/Game/Motion/BonamikWind/Wind_Directional_Lv5.Wind_Directional_Lv5"},
    };
    constexpr int AnchorCount = int(sizeof(Anchors) / sizeof(Anchors[0]));

    // the desc's floats we interpolate (reflected names of FSQEX_BonamikWind_Desc)
    constexpr const wchar_t* LerpFields[] = {L"mWindSpeed", L"mWindConstantSpeed", L"mPulseFrequency", L"mPulseLength",
                                             L"mNoiseStrength", L"mNoiseSpatial", L"mNoiseTemporal"};
    constexpr int LerpCount = int(sizeof(LerpFields) / sizeof(LerpFields[0]));
    constexpr int DescSize = 0x260;   // 1.005; checked against the reflected struct
    constexpr int XfSize = 0x30;      // FTransform: FQuat, FVector + pad, FVector + pad

    struct RawArray { uint8_t* data; int32_t num; int32_t max; };

    // ---- resolved once ----
    struct Api
    {
        bool tried = false;
        std::string broken;         // why the feature is off for this session ("" = usable)
        Ref kbd_class, key;         // USQEX_KBD_Component's class and its default object (our wind's key)
        int off[LerpCount]{};       // offsets of LerpFields in the desc
        int off_enable = -1;
    };
    inline Api api;

    struct Kbd { Ref kbd, comp; };
    struct Member
    {
        Ref actor;
        std::string who;
        std::vector<Kbd> kbds;
        bool looked = false;        // components searched
        bool applied = false;
        float sent_level = -1, sent_yaw = 1e9f;
        double sent_at = -100;
    };
    inline std::vector<Member> members;
    inline std::set<std::string> said;
    inline double last_party = -100;
    inline size_t cursor = 0;
    inline float level_now = 0, yaw_now = 0, strength_now = 0;
    inline bool active_now = false;
    inline int calls = 0, failures = 0;

    inline void Once(const std::string& s) { if (said.insert(s).second) Log("wind chars: " + s); }
    inline std::string ShortName(UObject* o) { return o ? Narrow(o->GetName()) : std::string("-"); }

    inline bool ParamIs(UFunction* fn, const wchar_t* name, int size)
    {
        for (FProperty* p : fn->ForEachProperty())
            if (_wcsicmp(p->GetName().c_str(), name) == 0) return p->GetElementSize() == size;
        return false;
    }

    inline bool Resolve()
    {
        if (api.tried) return api.broken.empty();
        api.tried = true;
        auto fail = [](const std::string& why) { api.broken = why; Log("wind chars: off this session: " + why); return false; };
        UObject* cls = Find(L"/Script/KBDRt.SQEX_KBD_Component");
        UObject* cdo = Find(L"/Script/KBDRt.Default__SQEX_KBD_Component");
        if (!cls || !cdo) return fail("SQEX_KBD_Component not found");
        api.kbd_class.Set(cls);
        api.key.Set(cdo);
        struct F { const wchar_t* fn; std::vector<std::pair<const wchar_t*, int>> params; };
        const F need[] = {
            {L"SQEX_Bonamik_AddOrSetWorldWind", {{L"Component", 8}, {L"Winds", 16}, {L"Offset", XfSize}, {L"Scale", 4}, {L"Outer", 8}}},
            {L"SQEX_Bonamik_AddOrSetWindDirect", {{L"Component", 8}, {L"Wind", DescSize}, {L"Offset", XfSize}, {L"Scale", 4}, {L"Outer", 8}}},
            {L"SQEX_Bonamik_RemoveWind", {{L"Component", 8}, {L"Outer", 8}}},
        };
        for (auto& f : need) {
            UFunction* fn = FindFunction(cdo, f.fn);
            if (!fn) return fail("no " + Narrow(f.fn));
            for (auto& [n, sz] : f.params)
                if (!ParamIs(fn, n, sz)) return fail(Narrow(f.fn) + ": parameter " + Narrow(n) + " is not " + std::to_string(sz) + " bytes");
        }
        if (!ParamIs(FindFunction(cdo, L"SQEX_Bonamik_AddOrSetWindDirect"), L"bDisableWorldWind", 1)) return fail("AddOrSetWindDirect: no bDisableWorldWind");
        auto* desc = UObjectGlobals::StaticFindObject<UScriptStruct*>(nullptr, nullptr, L"/Script/BonamikRt.SQEX_BonamikWind_Desc");
        if (!desc) return fail("SQEX_BonamikWind_Desc not found");
        if (desc->GetStructureSize() != DescSize) return fail("SQEX_BonamikWind_Desc is " + std::to_string(desc->GetStructureSize()) + " bytes, not 0x260");
        for (int i = 0; i < LerpCount; ++i) {
            FProperty* p = FindProperty(desc, LerpFields[i]);
            if (!p || p->GetElementSize() != 4) return fail("desc field " + Narrow(LerpFields[i]) + " missing");
            api.off[i] = p->GetOffset_Internal();
        }
        FProperty* en = FindProperty(desc, L"mEnable");
        if (!en || en->GetElementSize() != 1) return fail("desc field mEnable missing");
        api.off_enable = en->GetOffset_Internal();
        return true;
    }

    // the first desc of a preset, or null (asset not loaded yet, or not the expected shape)
    inline const uint8_t* PresetDesc(int anchor)
    {
        UObject* a = AssetReady(Anchors[anchor].path);
        if (!a) {
            if (AssetFailed(Anchors[anchor].path)) Once(std::string("could not load ") + Anchors[anchor].path);
            return nullptr;
        }
        auto* arr = At<RawArray>(a, L"mWinds");
        if (!arr || arr->num < 1 || arr->num > 16 || !arr->data) { Once(std::string("no mWinds in ") + Anchors[anchor].path); return nullptr; }
        return arr->data;
    }

    inline void Preload() { for (auto& a : Anchors) AssetReady(a.path); }

    // Builds our desc for a level: a byte copy of the nearest preset's first desc (its curves and strings are shared
    // with the asset, which the loader keeps; the game deep-copies what it is given and never frees our buffer), the
    // interpolated floats written over it. False while a preset is still loading.
    inline bool BuildDesc(float level, uint8_t (&out)[DescSize])
    {
        level = std::clamp(level, 0.0f, 5.0f);
        int lo = 0;   // anchors[lo].level <= level <= anchors[lo+1].level (below Lv1: Lv1 scaled down)
        while (lo + 1 < AnchorCount - 1 && float(Anchors[lo + 1].level) <= level) ++lo;
        const uint8_t* a = PresetDesc(lo);
        const uint8_t* b = PresetDesc(std::min(lo + 1, AnchorCount - 1));
        if (!a || !b) return false;
        const float la = float(Anchors[lo].level), lb = float(Anchors[std::min(lo + 1, AnchorCount - 1)].level);
        const float t = lb > la ? std::clamp((level - la) / (lb - la), 0.0f, 1.0f) : 0.0f;
        std::memcpy(out, t < 0.5f ? a : b, DescSize);
        for (int i = 0; i < LerpCount; ++i) {
            float va, vb;
            std::memcpy(&va, a + api.off[i], 4);
            std::memcpy(&vb, b + api.off[i], 4);
            float v = va + (vb - va) * t;
            if (level < la && i != 2 && i != 3 && i != 5 && i != 6) v = va * (level / la);   // below Lv1: speeds and noise fade to 0
            if (!std::isfinite(v)) v = 0;
            std::memcpy(out + api.off[i], &v, 4);
        }
        out[api.off_enable] = 1;
        return true;
    }

    inline void YawXf(float yaw_deg, float (&xf)[12])
    {
        const float h = yaw_deg * 3.14159265f / 360.0f;   // half angle, radians
        const float q[12] = {0, 0, std::sin(h), std::cos(h), 0, 0, 0, 0, 1, 1, 1, 0};
        std::memcpy(xf, q, sizeof(q));
    }

    inline bool IsKbd(UObject* o)
    {
        if (!o) return false;
        UObject* target = api.kbd_class.Get();
        for (UStruct* c = o->GetClassPrivate(); c; c = c->GetSuperStruct())
            if (c == target) return true;
        return false;
    }

    // the character's KBD components (normally one, on the body mesh); their attach parent is the wind's component
    inline void FindKbds(Member& m, UObject* actor)
    {
        m.looked = true;
        m.kbds.clear();
        std::vector<UObject*> found;
        if (UObject* cls = api.kbd_class.Get()) {
            const Result r = Call(actor, L"K2_GetComponentsByClass", {O(L"ComponentClass", cls)});
            if (const uint8_t* p = r.Param(L"ReturnValue", 16)) {
                RawArray arr;
                std::memcpy(&arr, p, sizeof(arr));
                for (int i = 0; i < arr.num && i < 16 && arr.data; ++i) found.push_back(reinterpret_cast<UObject**>(arr.data)[i]);
                if (arr.data) FMemory::Free(arr.data);
            }
        }
        UObject** meshp = ObjectField(actor, L"Mesh");
        UObject* mesh = meshp ? *meshp : nullptr;
        if (found.empty() && mesh) {   // not registered with the actor: look under the mesh
            if (auto* ch = At<RawArray>(mesh, L"AttachChildren"); ch && ch->num > 0 && ch->num < 256 && ch->data)
                for (int i = 0; i < ch->num; ++i) if (UObject* c = reinterpret_cast<UObject**>(ch->data)[i]; IsKbd(c)) found.push_back(c);
        }
        for (UObject* k : found) {
            if (!IsKbd(k) || m.kbds.size() >= 4) continue;
            UObject** parent = ObjectField(k, L"AttachParent");
            UObject* comp = (parent && *parent) ? *parent : (mesh ? mesh : k);
            Kbd x;
            x.kbd.Set(k);
            x.comp.Set(comp);
            m.kbds.push_back(x);
        }
        if (m.kbds.empty()) Once(m.who + " has no SQEX_KBD_Component; no wind on it");
        else Log("wind chars: " + m.who + ": " + std::to_string(m.kbds.size()) + " KBD component(s), wind on " + ShortName(m.kbds[0].comp.Get()));
    }

    inline bool Remove(Member& m)
    {
        bool any = false;
        if (m.applied)
            for (auto& k : m.kbds)
                if (UObject* kbd = k.kbd.Get()) {
                    UObject* key = api.key.Get();
                    // the component only names the entry; the key alone finds it (Outer wins over Component)
                    if (Call(kbd, L"SQEX_Bonamik_RemoveWind", {O(L"Component", k.comp.Get()), O(L"Outer", key)}).called) { ++calls; any = true; }
                }
        m.applied = false;
        m.sent_level = -1;
        m.sent_yaw = 1e9f;
        return any;
    }

    inline bool Apply(Member& m, float level, float yaw, double now)
    {
        uint8_t desc[DescSize];
        if (!BuildDesc(level, desc)) return false;   // presets still loading: try again later
        UObject* key = api.key.Get();
        if (!key) { ++failures; return false; }
        bool ok = false;
        for (auto& k : m.kbds) {
            UObject* kbd = k.kbd.Get();
            UObject* comp = k.comp.Get();
            if (!kbd || !comp) continue;
            float xf[12];
            Result r;
            if (mode == 2) {
                // local wind: relative to the component, so turn the yaw by the component's own
                const Result rot = Call(comp, L"K2_GetComponentRotation", {});
                const uint8_t* p = rot.Param(L"ReturnValue", 12);
                float pyr[3]{};
                if (p) std::memcpy(pyr, p, 12);
                YawXf(yaw - pyr[1], xf);
                r = Call(kbd, L"SQEX_Bonamik_AddOrSetWindDirect",
                         {O(L"Component", comp), Struct(L"Wind", desc, DescSize), Struct(L"Offset", xf, XfSize), F(L"Scale", 1.0),
                          B(L"bDisableWorldWind", false), O(L"Outer", key)});
            } else {
                YawXf(yaw, xf);
                const RawArray winds{desc, 1, 1};
                r = Call(kbd, L"SQEX_Bonamik_AddOrSetWorldWind",
                         {O(L"Component", comp), Struct(L"Winds", &winds, 16), Struct(L"Offset", xf, XfSize), F(L"Scale", 1.0),
                          O(L"Outer", key)});
            }
            ++calls;
            if (r.called) ok = true; else { ++failures; Once("call failed on " + m.who + ": " + r.why); }
        }
        if (ok) {
            if (!m.applied) {
                char b[128];
                std::snprintf(b, sizeof(b), " (level %.2f, toward %.0f deg, %s wind)", level, yaw, mode == 2 ? "local" : "world");
                Log("wind chars: on " + m.who + b);
            }
            m.applied = true;
            m.sent_level = level;
            m.sent_yaw = yaw;
            m.sent_at = now;
        }
        return ok;
    }

    inline void RestoreAll()
    {
        int n = 0;
        for (auto& m : members) if (m.applied) { Remove(m); ++n; }
        if (n) Log("wind chars: removed from " + std::to_string(n) + " member(s)");
        members.clear();
        cursor = 0;
        last_party = -100;
        active_now = false;
    }

    // Once a frame from the core (game thread). strength01: the Wind channel; dir: the plant wind's direction (world
    // x/y, blowing toward); active: the weather is on and the party is in the field (or a battle).
    inline void Tick(double now, float strength01, float dir_x, float dir_y, bool active)
    {
        float level = float(std::clamp(5.0 * std::clamp(double(strength01), 0.0, 1.0) * gain, 0.0, std::clamp(max_level, 0.0, 5.0)));
        const bool want = enabled && active && level >= 0.05f;
        strength_now = strength01;
        level_now = want ? level : 0.0f;
        if (!want) {
            if (active_now || !members.empty()) {
                // one removal per frame keeps the frame cost bounded; RestoreAll (exact restore) does them all at once
                for (auto it = members.begin(); it != members.end(); ++it)
                    if (it->applied) { Remove(*it); return; }
                Log("wind chars: off");
                members.clear();
                active_now = false;
            }
            return;
        }
        if (!Resolve()) return;
        active_now = true;
        const float len = std::sqrt(dir_x * dir_x + dir_y * dir_y);
        if (!(len > 1e-3f) || !std::isfinite(len)) { dir_x = 0.8f; dir_y = 0.6f; }
        const float yaw = std::atan2(dir_y, dir_x) * 57.2957795f;
        yaw_now = yaw;

        // the party: every 2 s (loads, swaps). Gone actors are dropped (their KBD went with them).
        if (now - last_party >= 2.0) {
            last_party = now;
            std::erase_if(members, [](Member& m) { return !m.actor.Get(); });
            std::vector<UObject*> party;
            if (!R::PartyMembers(party)) { Once("party API not found; waiting"); }
            for (UObject* a : party) {
                bool known = false;
                for (auto& m : members) if (m.actor.Same(a)) known = true;
                if (known || members.size() >= 8) continue;
                Member m;
                m.actor.Set(a);
                m.who = Narrow(a->GetClassPrivate()->GetName());
                members.push_back(std::move(m));
            }
        }
        if (members.empty()) return;

        // one member per frame: find components, or send an update when it moved enough, or refresh every 8 s
        for (size_t tries = 0; tries < members.size(); ++tries) {
            Member& m = members[cursor++ % members.size()];
            UObject* actor = m.actor.Get();
            if (!actor) continue;
            if (!m.looked) { FindKbds(m, actor); return; }
            bool alive = false;
            for (auto& k : m.kbds) if (k.kbd.Get()) alive = true;
            if (!alive) { if (!m.kbds.empty()) { m.looked = false; m.applied = false; } continue; }   // respawned mesh: look again
            float dyaw = std::fmod(std::abs(yaw - m.sent_yaw), 360.0f);
            dyaw = std::min(dyaw, 360.0f - dyaw);
            const bool turned = mode == 2 && m.applied;   // a local wind follows the character: refresh its yaw
            const bool need = !m.applied || std::abs(level - m.sent_level) > 0.08f || dyaw > 2.0f || now - m.sent_at > 8.0 ||
                              (turned && now - m.sent_at > 0.1);
            if (!need) continue;
            Apply(m, level, yaw, now);
            return;
        }
    }

    // The director's settings; true if the key is ours. Called at the safe point (core commands), so a mode change can
    // take the old entries off at once.
    inline bool Setting(const std::string& k, const std::string& v)
    {
        const double d = std::atof(v.c_str());
        if (k == "wind_chars") enabled = d != 0;
        else if (k == "wind_chars_gain") gain = std::clamp(d, 0.0, 2.0);
        else if (k == "wind_chars_max") max_level = std::clamp(d, 0.0, 5.0);
        else if (k == "wind_chars_mode") {
            const int m = d >= 1.5 ? 2 : 1;
            if (m != mode) { for (auto& x : members) Remove(x); mode = m; }
        }
        else return false;
        return true;
    }

    inline std::string Status()
    {
        if (!api.broken.empty()) return "wind chars: unavailable (" + api.broken + ")";
        if (!enabled) return "wind chars: switched off";
        if (!active_now) return "wind chars: idle";
        int on = 0;
        for (auto& m : members) if (m.applied) ++on;
        char b[200];
        std::snprintf(b, sizeof(b), "wind chars: %s wind level %.2f (strength %.2f) toward %.0f deg, %d/%zu members, %d calls, %d failed",
                      mode == 2 ? "local" : "world", level_now, strength_now, yaw_now, on, members.size(), calls, failures);
        return b;
    }
}

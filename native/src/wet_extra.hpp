// Wet characters: every party member and the townsfolk near the camera get wet in rain, built from the game's own
// wet materials at runtime and spread over frames.
//
// How the game wets a character: UEndMaterialPack maps each dry MaterialInstanceConstant to a wet one that keeps every
// texture and scalar of the dry instance, swaps its parent to the `Wetness_` twin of the same RM_Surface permutation
// (Standard_Wide -> Standard_Wetness_Wide, Skin_Wide_Detail -> Skin_Wetness_Wide_Detail, ...) and adds a `Wetness`
// mask texture. Hair and skin twins also drop `Metallic` (research 2026-12-11, wet-aerith.md: 61 dry/wet pairs).
// How wet a pixel looks depends only on that mask: the shader writes w = saturate(16 * mask) to the G-buffer and the
// lighting passes use w (wet-characters.md). There is no scalar for it; the View's WetnessIntensity is on/off.
//
// What this header does, per mesh element (layer 0) of every mesh component of a character:
//   pack route   Cloud, Barret, Tifa, Yuffie, Zack, Sephiroth: the game's wet instance for the dry one, found by name
//                (PC0000_00_TopsB -> PC0000_22_TopsB) once the game's pack is loaded. At "full" it is set as it is
//                (Tifa: a dynamic instance over it with Cloud-like masks, her pack is a faint Gongaga one); at "light"
//                a dynamic instance over it with a lighter constant mask.
//   twin route   anyone else (Aerith, costumes, townsfolk): a UMaterialInstanceDynamic parented to the game's wet twin
//                of the element's RM_Surface permutation, the dry chain's overrides copied in, a game mask set.
//   fur route    Red XIII, Cait Sith, the moogle: fur permutations (Fabric_Identifier_*) have no wet twin and no scalar
//                or colour parameter, only textures. A dynamic instance over the dry fur with a lower constant
//                Roughness (the game's own constant textures) is the most that can be done without new shaders.
// Every swap is SetMaterial(Element, Layer, Material), taken off exactly (an element that had no override gets none).
// Built dynamic instances are cached per (dry material, parent, mask) and reused for the session (rooted; dropped when
// their dry material is unloaded), so a character coming back or the rain returning costs only the swaps.
//
// Cost: all game calls happen in Frame(), once per frame at the director's safe point, in steps until budget_ms
// (WetCharacters.ini, 0.25 ms) is used; at least one step runs. A step is one game call or a few (create one dynamic
// instance, set one parameter, swap one element, check one element, check one townsperson). Nothing walks the object
// list: the party comes from EndPartyAPI.GetAllPartyMembers, townsfolk from GetAllActorsOfClass(EndCharacterBase)
// every 3 s (the engine's per-class list) while it rains. With nothing to do Frame() returns at once.
//
// Fail safe: a missing asset, function or struct layout, or a material that is not the expected instance, leaves that
// element dry and logs why once. Elements the game changed meanwhile are never touched on restore. Game-thread only.
#pragma once
#include "reflect.hpp"
#include "wet_config.hpp"
#include <Unreal/FMemory.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace WeatherNative
{
    void Log(const std::string& line);
    double Now();
    RC::Unreal::UObject* AssetReady(const std::string& path);   // loaded and kept (root set) by the loader, or null
    bool AssetFailed(const std::string& path);
}

namespace WeatherNative::R
{
    // The field party, from the game's own party API: a few microseconds. FindAllOf walks every object in the game
    // (130-360 ms a call, game test 2026-12-11) and is not used here.
    inline Ref wet_party_api;   // resolved once (WetExtra::WarmUp, during a loading screen)
    inline bool wet_party_api_tried = false;
    inline UObject* PartyApi()
    {
        if (!wet_party_api_tried) { wet_party_api_tried = true; wet_party_api.Set(Find(L"/Script/EndGame.Default__EndPartyAPI")); }
        return wet_party_api.Get();
    }
    inline bool PartyMembers(std::vector<UObject*>& out)
    {
        out.clear();
        UObject* a = PartyApi();
        if (!a) return false;
        const Result r = Call(a, L"GetAllPartyMembers", {});
        const uint8_t* p = r.Param(L"ReturnValue", 16);
        if (!p) return false;
        struct Arr { UObject** data; int32_t num, max; };
        Arr arr;
        std::memcpy(&arr, p, sizeof(arr));
        for (int i = 0; i < arr.num && arr.data && i < 64; ++i) if (arr.data[i]) out.push_back(arr.data[i]);
        if (arr.data) RC::Unreal::FMemory::Free(arr.data);
        return true;
    }
}

namespace WeatherNative::WetExtra
{
    using namespace R;

    enum class Level { Full, Light };
    inline Level level = Level::Light;

    // ---- the game's assets (all resolved by path at runtime) ----
#define WX_RMI(n) "/Game/Renderer/MaterialInstance/Surface/" n "." n
    struct Twin { const wchar_t* dry; const char* wet; bool drop_metallic; };
    // every RM_Surface permutation with a Wetness_ twin in the 1.005 pak (11 twins; the Trickle ones are cutscene-only)
    inline const Twin kTwins[] = {
        {L"RMI_Surface_Standard", WX_RMI("RMI_Surface_Standard_Wetness"), false},
        {L"RMI_Surface_Standard_Wide", WX_RMI("RMI_Surface_Standard_Wetness_Wide"), false},
        {L"RMI_Surface_Standard_Wide_Detail", WX_RMI("RMI_Surface_Standard_Wetness_Wide_Detail"), false},
        {L"RMI_Surface_Standard_Coverage", WX_RMI("RMI_Surface_Standard_Coverage_Wetness"), false},
        {L"RMI_Surface_Standard_Coverage_Wide", WX_RMI("RMI_Surface_Standard_Coverage_Wetness_Wide"), false},
        {L"RMI_Surface_Hair_Wide", WX_RMI("RMI_Surface_Hair_Wetness_Wide"), true},
        {L"RMI_Surface_Skin_Wide_Detail", WX_RMI("RMI_Surface_Skin_Wetness_Wide_Detail"), true},
        {L"RMI_Surface_Fabric_Wide", WX_RMI("RMI_Surface_Fabric_Wetness_Wide"), false},
        {L"RMI_Surface_Fabric_Coverage_Wide", WX_RMI("RMI_Surface_Fabric_Coverage_Wetness_Wide"), false},
    };
#undef WX_RMI
#define WX_COMMON(n) "/Game/Character/Common/Wet/Texture/" n "." n
    inline const char* MaskSkin = WX_COMMON("Common_Wet_Skin_A");   // near-uniform, 0.05-0.08: w 0.8-1 anywhere
    inline const char* MaskHead = WX_COMMON("Common_Wet_Head_A");   // the player head template (eyes, mouth dry)
    inline const char* MaskHair = WX_COMMON("Common_Wet_Hair_A");   // 4x4 constant 128/255
#undef WX_COMMON
    // cloth at "full": a constant 0.098 (w = 1), the game's T_191919_BC4. Cloud's painted cloth masks average w 0.93.
    inline const char* MaskCloth = "/Game/Environment/Template/Texture/T_191919_BC4.T_191919_BC4";
    // fur roughness while wet: the game's constant BC4 textures
    inline const char* Gloss30 = "/Game/Renderer/Texture/4D4D4DFF_BC4.4D4D4DFF_BC4";
    inline const char* Gloss40 = "/Game/Renderer/Texture/666666FF_BC4.666666FF_BC4";
    inline const char* Gloss50 = "/Game/Renderer/Texture/808080FF_BC4.808080FF_BC4";

    struct Pack
    {
        const char* prefix;        // class name prefix (6 characters: the character, any outfit)
        const char* who;
        const wchar_t* dry;        // dry material name prefix the pack covers
        const wchar_t* wet;        // the wet instances' prefix
        const char* folder;        // where the wet instances are
        const char* pack;          // the pack asset (loading it loads the wet instances)
        bool remask;               // at "full", put our masks over the wet instance (Tifa's pack is faint)
    };
#define WX_PC(f) "/Game/Character/Player/" f "/Material/"
    inline const Pack kPacks[] = {
        {"PC0000", "Cloud", L"PC0000_00_", L"PC0000_22_", WX_PC("PC0000_22_Cloud_StandardWet"),
         WX_PC("PC0000_22_Cloud_StandardWet") "PC0000_22_MaterialPack.PC0000_22_MaterialPack", false},
        {"PC0001", "Barret", L"PC0001_00_", L"PC0001_09_", WX_PC("PC0001_09_Barret_StandardWet"),
         WX_PC("PC0001_09_Barret_StandardWet") "PC0001_09_MaterialPack.PC0001_09_MaterialPack", false},
        {"PC0002", "Tifa", L"PC0002_00_", L"PC0002_13_", WX_PC("PC0002_13_Tifa_StandardWet"),
         WX_PC("PC0002_13_Tifa_StandardWet") "PC0002_13_MaterialPack.PC0002_13_MaterialPack", true},
        {"PC0005", "Yuffie", L"PC0005_00_", L"PC0005_09_", WX_PC("PC0005_09_Yuffie_StandardWet"),
         WX_PC("PC0005_09_Yuffie_StandardWet") "PC0005_09_MaterialPack.PC0005_09_MaterialPack", false},
        {"PC0009", "Zack", L"PC0009_00_", L"PC0009_03_", WX_PC("PC0009_03_Zack_StandardWet"),
         WX_PC("PC0009_03_Zack_StandardWet") "PC0009_03_MaterialPack.PC0009_03_MaterialPack", false},
        {"PC0010", "Sephiroth", L"PC0010_00_", L"PC0010_01_", WX_PC("PC0010_01_Sephiroth_StandardWet"),
         WX_PC("PC0010_01_Sephiroth_StandardWet") "PC0010_01_MaterialPack.PC0010_01_MaterialPack", false},
    };
#undef WX_PC
    inline const char* WhoOf(const std::string& cls)
    {
        static const std::pair<const char*, const char*> names[] = {
            {"PC0000", "Cloud"}, {"PC0001", "Barret"}, {"PC0002", "Tifa"}, {"PC0003", "Aerith"}, {"PC0004", "Red XIII"},
            {"PC0005", "Yuffie"}, {"PC0007", "Cait Sith"}, {"PC0008", "Moogle"}, {"PC0009", "Zack"}, {"PC0010", "Sephiroth"}};
        for (auto& [p, n] : names) if (cls.rfind(p, 0) == 0) return n;
        return nullptr;
    }

    // ---- state ----
    enum Kind : uint8_t { Cloth, Skin, Head, Hair };
    struct Key
    {
        UObject* src; UObject* parent; UObject* mask;
        bool operator<(const Key& o) const { return std::tie(src, parent, mask) < std::tie(o.src, o.parent, o.mask); }
    };
    struct Op { uint8_t kind; uint8_t name[8]; UObject* tex; float f; uint8_t vec[16]; };   // 0 texture, 1 scalar, 2 vector
    struct Built
    {
        Ref mid, src, parent;
        std::vector<Op> ops;
        size_t next = 0;
        int state = 0;             // 0 to make, 1 setting parameters, 2 ready, 3 failed
        int users = 0;
        double used = 0;
        std::string what;
    };
    struct Elem
    {
        Ref comp;
        int index = 0;
        Ref original;              // the material that was there
        Ref target;                // what we put (a cached dynamic instance, or the game's wet instance)
        Key key{};
        bool cached = false;
        bool had_override = true;  // the element had an OverrideMaterials entry before (else it came from the mesh)
        bool on = false;
        bool dead = false;
        int reapplied = 0;
        std::wstring name;
        char route = 0;            // 'p' pack, 'm' pack + our mask, 't' twin, 'f' fur, 'g' mask on the game's own
                                   // dynamic instance, 'd' twin in place of a game dynamic instance
        Ref old_mask;              // 'g': the Wetness the game's instance had
        Ref mask;                  // 'g': ours
        std::vector<Op> live;      // 'd': the game instance's scalars/vectors last copied to ours
    };
    enum Phase { Plan, Apply, On, Restore, Gone, PackOn };
    struct Char
    {
        Ref actor;
        std::string who;
        bool npc = false;
        Phase phase = Plan;
        Ref asset;                 // the main mesh's SkeletalMesh when planned (an outfit swap changes it)
        std::vector<Ref> comps;
        bool comps_read = false;
        size_t comp_i = 0, i = 0;
        int comp_n = -1, elem_j = 0;   // planning: elements of comps[comp_i], the next one
        std::vector<Elem> elems;
        bool checking = false, mesh_changed = false, replan = false, waiting = false, restore_then_plan = false;
        double next_check = 0;
        double next_elem_check = 0;   // townsfolk: their elements are checked every 3 s (distance every second)
        double started = 0;
        int wait_rounds = 0;       // plans that waited for a loading asset (gives up waiting after 10)
        // a character whose elements are the game's own dynamic instances (the field leader's): the game's
        // SetMaterialPack wets those (it keeps its instances working); ResetMaterialPack takes it off
        bool use_pack = false, pack_applied = false, pack_failed = false;
    };

    inline std::vector<Char> chars;
    inline std::map<Key, Built> cache;
    inline std::vector<Ref> candidates;            // townsfolk to look at, one per step
    inline std::map<UObject*, bool> npc_class;     // class -> a townsperson class
    inline std::set<std::string> said;
    inline bool wanted = false, broken = false;
    inline size_t cursor = 0;
    inline double last_scan = -100, next_npc_scan = 0, last_sweep = 0, cam_read = -100;
    inline float cam[3]{};
    inline bool cam_ok = false;
    inline Ref camera_ref;
    inline Ref light_rt;                           // 4x4 R16f render target cleared to light_mask
    inline Ref game_instance;
    inline float light_rt_value = -1;
    inline bool light_rt_failed = false;
    // cost bookkeeping (logged when a character is done)
    inline int steps_since = 0, built_since = 0;
    inline double worst_ms = 0, sum_ms = 0;
    inline std::string worst_what;
    inline const char* step_what = "";

    inline void Once(const std::string& s) { if (said.insert(s).second) Log("wet characters: " + s); }

    // Engine objects found by path. StaticFindObject by path costs 5-80 ms a call in this build (game test
    // 2026-12-11: "plan element" steps of 20-80 ms), so every one is found once, in WarmUp (Preload: a loading screen).
    inline Ref h_statics, h_rendering, h_material_lib, h_mesh_class, h_char_class;
    inline bool warmed = false;
    inline std::string ShortName(UObject* o) { return o ? Narrow(o->GetName()) : std::string("-"); }
    inline std::string ClassName(UObject* o) { return o ? Narrow(o->GetClassPrivate()->GetName()) : std::string(); }
    inline bool Enabled() { return WetConfig::Get(WetConfig::Enabled) > 0.5f; }
    inline bool EndsWith(const std::wstring& s, const wchar_t* t)
    {
        const size_t n = wcslen(t);
        return s.size() >= n && s.compare(s.size() - n, n, t) == 0;
    }

    // ---- material parameter arrays, read through reflection (layouts checked against the build) ----
    struct RawArray { uint8_t* data; int32_t num; int32_t max; };
    struct ParamLayout { bool ok = false; int size = 0, name = 0, value = 0; };
    inline ParamLayout LayoutOf(const wchar_t* struct_path, int expected_size)
    {
        ParamLayout l;
        auto* s = UObjectGlobals::StaticFindObject<UScriptStruct*>(nullptr, nullptr, struct_path);
        if (!s) return l;
        FProperty* info = FindProperty(s, L"ParameterInfo");
        FProperty* value = FindProperty(s, L"ParameterValue");
        if (!info || !value || !info->IsA<FStructProperty>()) return l;
        FProperty* name = FindProperty(static_cast<FStructProperty*>(info)->GetStruct(), L"Name");
        if (!name || name->GetElementSize() != 8 || sizeof(FName) != 8) return l;
        l.size = s->GetStructureSize();
        if (l.size != expected_size) return l;   // FTextureParameterValue 0x28, FScalar 0x24, FVector 0x30 in 1.005
        l.name = info->GetOffset_Internal() + name->GetOffset_Internal();
        l.value = value->GetOffset_Internal();
        l.ok = true;
        return l;
    }
    struct Layouts { ParamLayout tex, scalar, vec; bool ok() const { return tex.ok && scalar.ok && vec.ok; } };
    inline const Layouts& Lay()
    {
        static Layouts l = [] {
            Layouts x;
            x.tex = LayoutOf(L"/Script/Engine.TextureParameterValue", 0x28);
            x.scalar = LayoutOf(L"/Script/Engine.ScalarParameterValue", 0x24);
            x.vec = LayoutOf(L"/Script/Engine.VectorParameterValue", 0x30);
            return x;
        }();
        return l;
    }
    inline const FName& NameWetness() { static const FName n(L"Wetness", FNAME_Add); return n; }
    inline const FName& NameMetallic() { static const FName n(L"Metallic", FNAME_Add); return n; }
    inline const FName& NameRoughness() { static const FName n(L"Roughness", FNAME_Add); return n; }
    inline bool SameName(const uint8_t* a, const FName& b) { return std::memcmp(a, &b, 8) == 0; }

    // Whether a character class is ours to wet (weather.hpp's ApplyWetParty skips these when this is active).
    inline bool Active() { return Enabled() && !broken && Lay().ok(); }
    inline bool Owns(UObject* character)
    {
        if (!character || !Active()) return false;
        return ClassName(character).rfind("PC00", 0) == 0;
    }

    // ---- the game's packs, read once per pack object: dry name -> wet instance (no lookups by path) ----
    struct PackState
    {
        Ref obj;
        int state = 0;             // 1 read, 2 unreadable
        std::map<std::wstring, Ref> dry_to_wet;
        std::set<UObject*> wets;
    };
    inline std::map<const void*, PackState> packs;
    // UEndMaterialPack.MaterialAssets is a TMap<FName, UMaterialInterface*> (0x50 bytes): a TSparseArray of 24-byte
    // elements {FName key, value, hash next, hash index} with its allocation bit array, then the hash. Checked:
    // the property size, the bit count equal to the element count, and every value a live object.
    inline bool ReadPack(UObject* pack, PackState& s)
    {
        const Field f = Resolve(pack, L"MaterialAssets");
        if (!f.ok() || f.prop->GetElementSize() != 0x50 || sizeof(FName) != 8) return false;
        const uint8_t* m = reinterpret_cast<const uint8_t*>(pack) + f.container + f.prop->GetOffset_Internal();
        const uint8_t* data = nullptr;
        int32_t num = 0, max = 0, num_bits = 0;
        const uint32_t* secondary = nullptr;
        std::memcpy(&data, m, 8);
        std::memcpy(&num, m + 8, 4);
        std::memcpy(&max, m + 12, 4);
        std::memcpy(&secondary, m + 0x20, 8);
        std::memcpy(&num_bits, m + 0x28, 4);
        if (num <= 0 || num > 1024 || max < num || !data || (reinterpret_cast<uintptr_t>(data) & 7) || num_bits != num) return false;
        if (num > 128 && !secondary) return false;
        const uint32_t* bits = secondary ? secondary : reinterpret_cast<const uint32_t*>(m + 0x10);
        int found = 0;
        for (int i = 0; i < num; ++i) {
            if (!((bits[i >> 5] >> (i & 31)) & 1u)) continue;
            const uint8_t* e = data + size_t(i) * 24;
            UObject* v = nullptr;
            std::memcpy(&v, e + 8, 8);
            if (!v || (reinterpret_cast<uintptr_t>(v) & 7)) return false;
            Ref r;
            r.Set(v);
            if (!r.Get()) return false;
            FName key;
            std::memcpy(&key, e, 8);
            s.dry_to_wet[key.ToString()] = r;
            s.wets.insert(v);
            ++found;
        }
        return found > 0;
    }
    inline PackState* PackMapOf(const Pack* p)
    {
        UObject* o = AssetReady(p->pack);
        if (!o) return nullptr;
        PackState& s = packs[p];
        if (s.state != 0 && s.obj.Same(o) && s.obj.Get()) return s.state == 1 ? &s : nullptr;
        s = PackState{};
        s.obj.Set(o);
        s.state = ReadPack(o, s) ? 1 : 2;
        if (s.state == 2) Once(std::string("could not read ") + p->pack + "; " + p->who + " gets runtime twins instead");
        else Log("wet characters: " + std::string(p->who) + "'s wet pack: " + std::to_string(s.dry_to_wet.size()) + " materials");
        return s.state == 1 ? &s : nullptr;
    }
    inline bool PackPending(const Pack* p) { return p && !AssetReady(p->pack) && !AssetFailed(p->pack); }

    // ---- small game calls ----
    inline UObject* MaterialAt(UObject* comp, int i) { return Call(comp, L"GetMaterial", {I(L"ElementIndex", i), I(L"Layer", 0)}).Object(); }
    inline bool SetAt(UObject* comp, int i, UObject* m)
    {
        return Call(comp, L"SetMaterial", {I(L"ElementIndex", i), I(L"LayerIndex", 0), O(L"Material", m)}).called;
    }
    inline UObject** OverrideSlot(UObject* comp, int i)
    {
        auto* a = At<RawArray>(comp, L"OverrideMaterials");
        if (!a || i < 0 || i >= a->num || !a->data || a->num > 1024) return nullptr;
        return reinterpret_cast<UObject**>(a->data) + i;
    }
    inline UObject* MeshAsset(UObject* actor)
    {
        UObject** meshp = actor ? ObjectField(actor, L"Mesh") : nullptr;
        UObject* mesh = meshp ? *meshp : nullptr;
        UObject** asset = mesh ? ObjectField(mesh, L"SkeletalMesh") : nullptr;
        return asset ? *asset : nullptr;
    }
    inline bool ReadVec(const Result& r, float out[3])
    {
        if (!r.called || !r.ret || r.ret->GetElementSize() != 12) return false;
        std::memcpy(out, r.params.data() + r.ret->GetOffset_Internal(), 12);
        return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
    }
    inline float DistanceToCamera(UObject* actor)
    {
        float at[3];
        if (!cam_ok || !ReadVec(Call(actor, L"K2_GetActorLocation", {}), at)) return 1e9f;
        const float d[3] = {at[0] - cam[0], at[1] - cam[1], at[2] - cam[2]};
        return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) / 100.f;   // metres
    }
    inline bool Hidden(UObject* a) { bool h = false; return GetBool(a, L"bHidden", h) && h; }

    // ---- masks ----
    inline UObject* GlossTexture()
    {
        const float g = WetConfig::Get(WetConfig::FurGloss);
        if (g <= 0) return nullptr;
        return AssetReady(g < 0.35f ? Gloss30 : g < 0.45f ? Gloss40 : Gloss50);
    }
    // the light level's mask: a 4x4 R16f render target cleared to light_mask (no game texture is in that range)
    inline bool LightRtStep(UObject* world_context)
    {
        const float want = WetConfig::Get(WetConfig::LightMask);
        UObject* rt = light_rt.Get();
        if (rt && light_rt_value == want) return false;
        if (light_rt_failed || !world_context) return false;
        step_what = "light mask";
        Ref& statics = h_statics;
        Ref& rendering = h_rendering;
        if (!game_instance.Get() && statics.Get())
            if (UObject* gi = Call(statics.Get(), L"GetGameInstance", {O(L"WorldContextObject", world_context)}).Object()) game_instance.Set(gi);
        UObject* gi = game_instance.Get();
        if (!rendering.Get() || !gi) { light_rt_failed = true; Once("light level unavailable: no KismetRenderingLibrary or GameInstance; light leaves characters dry"); return true; }
        const float color[4] = {want, want, want, 1.f};
        if (!rt) {
            // the outer is the GameInstance (lives for the session), rooted: it never holds a world
            const Result r = Call(rendering.Get(), L"CreateRenderTarget2D",
                                  {O(L"WorldContextObject", gi), I(L"Width", 4), I(L"Height", 4), Byte(L"Format", 4 /*RTF_R16f*/),
                                   Struct(L"ClearColor", color, 16), B(L"bAutoGenerateMipMaps", false)});
            rt = r.Object();
            if (!rt) { light_rt_failed = true; Once("light level unavailable: CreateRenderTarget2D failed (" + r.why + "); light leaves characters dry"); return true; }
            rt->SetRootSet();
            light_rt.Set(rt);
        } else {
            if (auto* cc = At<uint8_t>(rt, L"ClearColor")) std::memcpy(cc, color, 16);   // kept if the resource is rebuilt
            Call(rendering.Get(), L"ClearRenderTarget2D", {O(L"WorldContextObject", gi), O(L"TextureRenderTarget", rt), Struct(L"ClearColor", color, 16)});
        }
        light_rt_value = want;
        char b[96];
        std::snprintf(b, sizeof b, "light mask %.4f (w %.2f)", want, std::min(1.0, want * 16.0));
        Log(std::string("wet characters: ") + b);
        return true;
    }
    // null = not available yet (loading) or never (*never set)
    inline UObject* MaskFor(Kind k, bool npc, bool* never)
    {
        *never = false;
        if (level == Level::Light) {
            if (light_rt_failed) { *never = true; return nullptr; }
            return light_rt_value == WetConfig::Get(WetConfig::LightMask) ? light_rt.Get() : nullptr;
        }
        const char* p = k == Skin ? MaskSkin : k == Head ? (npc ? MaskSkin : MaskHead) : k == Hair ? MaskHair : MaskCloth;
        if (UObject* o = AssetReady(p)) return o;
        *never = AssetFailed(p);
        return nullptr;
    }

    // ---- planning one element ----
    inline UObject* ParentOf(UObject* m)
    {
        UObject** p = m ? ObjectField(m, L"Parent") : nullptr;
        return p ? *p : nullptr;
    }
    // the RM_Surface permutation (RMI_Surface_*) a material instance chain ends in, or null
    inline UObject* RmiOf(UObject* m)
    {
        for (int depth = 0; m && depth < 8; ++depth) {
            if (m->GetName().rfind(L"RMI_Surface_", 0) == 0) return m;
            m = ParentOf(m);
        }
        return nullptr;
    }
    inline Kind KindOf(const std::wstring& rmi, const std::wstring& name)
    {
        if (rmi.find(L"_Skin_") != std::wstring::npos) return name.find(L"Head") != std::wstring::npos ? Head : Skin;
        if (rmi.find(L"_Hair_") != std::wstring::npos) return Hair;
        if (name.find(L"Eyelash") != std::wstring::npos || name.find(L"Eyebrow") != std::wstring::npos) return Hair;
        return Cloth;
    }
    // every override along the instance chain from m up to (not including) the permutation, child first
    inline bool CollectParams(UObject* m, UObject* rmi, bool drop_metallic, std::vector<Op>& ops, std::string& why)
    {
        const Layouts& l = Lay();
        std::vector<std::array<uint8_t, 8>> seen;
        auto have = [&](const uint8_t* n) {
            for (auto& s : seen) if (std::memcmp(s.data(), n, 8) == 0) return true;
            std::array<uint8_t, 8> a;
            std::memcpy(a.data(), n, 8);
            seen.push_back(a);
            return false;
        };
        for (int depth = 0; m && m != rmi && depth < 8; ++depth, m = ParentOf(m)) {
            auto* tex = At<RawArray>(m, L"TextureParameterValues");
            auto* sc = At<RawArray>(m, L"ScalarParameterValues");
            auto* vec = At<RawArray>(m, L"VectorParameterValues");
            if (!tex || !sc || !vec) { why = "parameter arrays not found on " + ShortName(m); return false; }
            auto bad = [](const RawArray* a) { return a->num < 0 || a->num > 256 || (a->num > 0 && !a->data); };
            if (bad(tex) || bad(sc) || bad(vec)) { why = "parameter arrays unreadable on " + ShortName(m); return false; }
            for (int i = 0; i < tex->num; ++i) {
                const uint8_t* e = tex->data + size_t(i) * l.tex.size;
                const uint8_t* n = e + l.tex.name;
                if (SameName(n, NameWetness()) || (drop_metallic && SameName(n, NameMetallic())) || have(n)) continue;
                Op op{};
                op.kind = 0;
                std::memcpy(op.name, n, 8);
                op.tex = *reinterpret_cast<UObject* const*>(e + l.tex.value);
                ops.push_back(op);
            }
            for (int i = 0; i < sc->num; ++i) {
                const uint8_t* e = sc->data + size_t(i) * l.scalar.size;
                if (have(e + l.scalar.name)) continue;
                Op op{};
                op.kind = 1;
                std::memcpy(op.name, e + l.scalar.name, 8);
                op.f = *reinterpret_cast<const float*>(e + l.scalar.value);
                ops.push_back(op);
            }
            for (int i = 0; i < vec->num; ++i) {
                const uint8_t* e = vec->data + size_t(i) * l.vec.size;
                if (have(e + l.vec.name)) continue;
                Op op{};
                op.kind = 2;
                std::memcpy(op.name, e + l.vec.name, 8);
                std::memcpy(op.vec, e + l.vec.value, 16);
                ops.push_back(op);
            }
        }
        return true;
    }
    inline UObject* WetnessOf(UObject* m)
    {
        const Layouts& l = Lay();
        for (int depth = 0; m && depth < 4; ++depth, m = ParentOf(m)) {
            auto* tex = At<RawArray>(m, L"TextureParameterValues");
            if (!tex || tex->num < 0 || tex->num > 256 || (tex->num > 0 && !tex->data)) return nullptr;
            for (int i = 0; i < tex->num; ++i) {
                const uint8_t* e = tex->data + size_t(i) * l.tex.size;
                if (SameName(e + l.tex.name, NameWetness())) return *reinterpret_cast<UObject* const*>(e + l.tex.value);
            }
        }
        return nullptr;
    }
    inline bool SetWetness(UObject* mid, UObject* tex)
    {
        return Call(mid, L"SetTextureParameterValue", {Struct(L"ParameterName", &NameWetness(), 8), O(L"Value", tex)}).called;
    }
    // a game dynamic instance's own scalars and vectors (what the game animates), for copying onto ours
    inline void LiveParams(UObject* g, std::vector<Op>& out)
    {
        out.clear();
        const Layouts& l = Lay();
        auto* sc = At<RawArray>(g, L"ScalarParameterValues");
        auto* vec = At<RawArray>(g, L"VectorParameterValues");
        if (!sc || !vec || sc->num < 0 || sc->num > 256 || vec->num < 0 || vec->num > 256) return;
        for (int i = 0; i < sc->num && sc->data; ++i) {
            const uint8_t* e = sc->data + size_t(i) * l.scalar.size;
            Op op{};
            op.kind = 1;
            std::memcpy(op.name, e + l.scalar.name, 8);
            op.f = *reinterpret_cast<const float*>(e + l.scalar.value);
            out.push_back(op);
        }
        for (int i = 0; i < vec->num && vec->data; ++i) {
            const uint8_t* e = vec->data + size_t(i) * l.vec.size;
            Op op{};
            op.kind = 2;
            std::memcpy(op.name, e + l.vec.name, 8);
            std::memcpy(op.vec, e + l.vec.value, 16);
            out.push_back(op);
        }
    }
    // copies what changed since `had` onto ours (a few calls at most; the game animates one or two values)
    inline int SyncLive(UObject* g, UObject* mid, std::vector<Op>& had)
    {
        std::vector<Op> now_ops;
        LiveParams(g, now_ops);
        int n = 0;
        for (const Op& op : now_ops) {
            bool same = false;
            for (const Op& h : had)
                if (h.kind == op.kind && std::memcmp(h.name, op.name, 8) == 0)
                    same = op.kind == 1 ? h.f == op.f : std::memcmp(h.vec, op.vec, 16) == 0;
            if (same) continue;
            if (op.kind == 1) Call(mid, L"SetScalarParameterValue", {Struct(L"ParameterName", op.name, 8), F(L"Value", op.f)});
            else Call(mid, L"SetVectorParameterValue", {Struct(L"ParameterName", op.name, 8), Struct(L"Value", op.vec, 16)});
            ++n;
        }
        had = std::move(now_ops);
        return n;
    }
    inline Op TexOp(const FName& n, UObject* t) { Op op{}; op.kind = 0; std::memcpy(op.name, &n, 8); op.tex = t; return op; }

    // a cache entry for (src, parent, mask); the ops are filled on first use
    inline Built& Entry(const Key& k, UObject* src, UObject* parent, const std::string& what)
    {
        Built& b = cache[k];
        if (b.state == 0 && !b.mid.Get() && b.ops.empty()) { b.src.Set(src); b.parent.Set(parent); b.what = what; }
        return b;
    }

    // 0 nothing to do for this element, 1 planned, 2 wait (an asset is loading)
    inline int Decide(Char& c, UObject* comp, int index, UObject* m, const Pack* pack)
    {
        if (!m) return 0;
        const std::string cls = ClassName(m);
        const bool dyn = cls == "MaterialInstanceDynamic";   // the game's own (the field leader's elements are)
        if (!dyn && cls != "MaterialInstanceConstant") return 0;
        UObject* base = dyn ? ParentOf(m) : m;                 // a dynamic instance is judged by its parent
        if (!base || ClassName(base) != "MaterialInstanceConstant") return 0;
        const std::wstring name = base->GetName();
        if (EndsWith(name, L"Rock")) return 0;   // the petrify mesh
        // dry in every game pack: mouths; emissive parts (the game animates their glow by material name: Red XIII's tail)
        if (name.find(L"Mouth") != std::wstring::npos || name.find(L"Emissive") != std::wstring::npos) return 0;
        Elem e;
        e.comp.Set(comp);
        e.index = index;
        e.original.Set(m);
        e.name = name;
        bool never = false;
        const bool remask = level == Level::Light || (pack && pack->remask && WetConfig::Get(WetConfig::TifaFull) > 0.5f);
        PackState* ps = pack ? PackMapOf(pack) : nullptr;
        if (pack && !ps && PackPending(pack) && name.rfind(pack->dry, 0) == 0) return 2;   // the game's pack is loading
        if (ps) {
            if (ps->wets.count(base)) {   // the game's wet instance is on already (after SetMaterialPack)
                if (!remask) return 0;    // its own look
                UObject* rmi = RmiOf(base);
                const Kind k = KindOf(rmi ? rmi->GetName() : std::wstring(), name);
                UObject* mask = MaskFor(k, false, &never);
                if (!mask) return never ? 0 : 2;
                if (dyn) {                // the game's dynamic instance: change its mask in place, it keeps working
                    e.target.Set(m);
                    e.mask.Set(mask);
                    e.old_mask.Set(WetnessOf(m));
                    if (!e.old_mask.Get()) return 0;
                    e.route = 'g';
                    c.elems.push_back(e);
                    return 1;
                }
                e.key = {base, base, mask};
                Built& b = Entry(e.key, base, base, Narrow(name));
                if (b.state == 0 && b.ops.empty()) b.ops.push_back(TexOp(NameWetness(), mask));
                ++b.users;
                e.cached = true;
                e.route = 'm';
                c.elems.push_back(e);
                return 1;
            }
            if (auto it = ps->dry_to_wet.find(name); it != ps->dry_to_wet.end() && it->second.Get()) {
                if (dyn && !c.pack_failed) { c.use_pack = true; return 0; }   // SetMaterialPack, then plan again
                if (!dyn) {
                    UObject* w = it->second.Get();
                    if (!remask) {
                        e.target.Set(w);
                        e.route = 'p';
                        c.elems.push_back(e);
                        return 1;
                    }
                    UObject* rmi = RmiOf(w);
                    const Kind k = KindOf(rmi ? rmi->GetName() : std::wstring(), name);
                    UObject* mask = MaskFor(k, false, &never);
                    if (!mask) return never ? 0 : 2;
                    e.key = {w, w, mask};
                    Built& b = Entry(e.key, w, w, Narrow(it->second.Get()->GetName()));
                    if (b.state == 0 && b.ops.empty()) b.ops.push_back(TexOp(NameWetness(), mask));
                    ++b.users;
                    e.cached = true;
                    e.route = 'm';
                    c.elems.push_back(e);
                    return 1;
                }
            }
        }
        UObject* rmi = RmiOf(base);
        if (!rmi) return 0;
        const std::wstring rmi_name = rmi->GetName();
        for (const Twin& t : kTwins) {
            if (rmi_name != t.dry) continue;
            UObject* parent = AssetReady(t.wet);
            if (!parent) {
                if (AssetFailed(t.wet)) { Once(std::string("could not load ") + t.wet + "; those elements stay dry"); return 0; }
                return 2;
            }
            const Kind k = KindOf(t.dry, name);
            UObject* mask = MaskFor(k, c.npc, &never);
            if (!mask) return never ? 0 : 2;
            // a game dynamic instance with no pack: our twin takes its place; its live values are copied over
            e.key = {m, parent, mask};
            Built& b = Entry(e.key, m, parent, Narrow(name));
            if (b.state == 0 && b.ops.empty()) {
                std::string why;
                if (!CollectParams(m, rmi, t.drop_metallic, b.ops, why)) { b.state = 3; Once(c.who + ": " + Narrow(name) + " left dry: " + why); return 0; }
                b.ops.push_back(TexOp(NameWetness(), mask));
            }
            ++b.users;
            e.cached = true;
            e.route = dyn ? 'd' : 't';
            if (dyn) LiveParams(m, e.live);
            c.elems.push_back(e);
            return 1;
        }
        // fur: no wet twin, no scalar; a glossier constant roughness over the dry fur (party only, never a game instance)
        if (!c.npc && !dyn && (rmi_name.find(L"Fabric_Identifier") != std::wstring::npos || rmi_name.find(L"Skin_And_Fabric") != std::wstring::npos)) {
            if (WetConfig::Get(WetConfig::FurGloss) <= 0) return 0;
            UObject* gloss = GlossTexture();
            if (!gloss) return 2;
            e.key = {m, m, gloss};
            Built& b = Entry(e.key, m, m, Narrow(name));
            if (b.state == 0 && b.ops.empty()) b.ops.push_back(TexOp(NameRoughness(), gloss));
            ++b.users;
            e.cached = true;
            e.route = 'f';
            c.elems.push_back(e);
            return 1;
        }
        return 0;
    }

    // ---- building one cached dynamic instance, a step at a time ----
    inline UObject* NewMid(UObject* world_context, UObject* parent, std::string& why)
    {
        Ref& lib = h_material_lib;
        if (!lib.Get()) { why = "KismetMaterialLibrary not found"; return nullptr; }
        // CreationFlags 1 = Transient: the outer is the transient package, so rooting it never holds a world
        Result r = Call(lib.Get(), L"CreateDynamicMaterialInstance",
                        {O(L"WorldContextObject", world_context), O(L"Parent", parent), Byte(L"CreationFlags", 1)});
        UObject* mid = r.Object();
        if (!r.called || !mid) { why = "CreateDynamicMaterialInstance failed" + (r.why.empty() ? std::string() : " (" + r.why + ")"); return nullptr; }
        if (ParentOf(mid) != parent) { why = "new dynamic instance has the wrong parent"; return nullptr; }
        return mid;
    }
    inline bool BuildStep(Built& b, UObject* world_context, std::string& why)
    {
        UObject* src = b.src.Get();
        UObject* parent = b.parent.Get();
        if (!src || !parent) { why = "material unloaded"; b.state = 3; return true; }
        if (b.state == 0) {
            step_what = "create instance";
            UObject* mid = NewMid(world_context, parent, why);
            if (!mid) { b.state = 3; return true; }
            mid->SetRootSet();   // the component's own reference may not be one the collector follows in this build
            b.mid.Set(mid);
            b.state = 1;
            ++built_since;
            return true;
        }
        UObject* mid = b.mid.Get();
        if (!mid) { why = "dynamic instance gone"; b.state = 3; return true; }
        if (b.next >= b.ops.size()) { b.state = 2; return false; }
        step_what = "set parameter";
        const Op& op = b.ops[b.next++];
        bool ok = false;
        if (op.kind == 0) ok = Call(mid, L"SetTextureParameterValue", {Struct(L"ParameterName", op.name, 8), O(L"Value", op.tex)}).called;
        else if (op.kind == 1) ok = Call(mid, L"SetScalarParameterValue", {Struct(L"ParameterName", op.name, 8), F(L"Value", op.f)}).called;
        else ok = Call(mid, L"SetVectorParameterValue", {Struct(L"ParameterName", op.name, 8), Struct(L"Value", op.vec, 16)}).called;
        if (!ok) { why = "setting a parameter failed"; b.state = 3; mid->ClearRootSet(); b.mid.Clear(); return true; }
        if (b.next >= b.ops.size()) b.state = 2;
        return true;
    }
    inline void Release(Elem& e)
    {
        if (!e.cached) return;
        if (auto it = cache.find(e.key); it != cache.end() && it->second.users > 0) { --it->second.users; it->second.used = Now(); }
        e.cached = false;
    }

    // ---- restoring one element ----
    inline void UndoElem(Elem& e, bool mesh_changed)
    {
        if (e.on && e.route == 'g') {
            UObject* comp = e.comp.Get();
            UObject* g = e.target.Get();
            UObject* old = e.old_mask.Get();
            if (comp && g && old && MaterialAt(comp, e.index) == g) SetWetness(g, old);
            e.on = false;
            return;
        }
        if (e.on) {
            UObject* comp = e.comp.Get();
            UObject* target = e.target.Get();
            if (comp && target && MaterialAt(comp, e.index) == target) {
                UObject* orig = e.original.Get();
                if (!mesh_changed && orig) {
                    SetAt(comp, e.index, orig);
                    // exact: if the element had no override before, clear the entry SetMaterial just wrote. The render
                    // state already shows the same material (the mesh's own), so nothing changes on screen.
                    if (!e.had_override) if (UObject** s = OverrideSlot(comp, e.index); s && *s == orig) *s = nullptr;
                } else {
                    SetAt(comp, e.index, nullptr);   // outfit swapped under us: the new mesh's own material
                }
            }
        }
        e.on = false;
        Release(e);
    }

    inline void Drop(Char& c) { for (auto& e : c.elems) { e.on = false; Release(e); } c.elems.clear(); }

    // Everything dry now, at once (weather off, wet clothes off, stand down). Exact; costs a few game calls per element.
    inline void RestoreAll()
    {
        int n = 0, total = 0;
        for (auto& c : chars) {
            UObject* actor = c.actor.Get();
            if (!actor) { Drop(c); continue; }
            const bool changed = c.asset.Get() && MeshAsset(actor) != c.asset.Get();
            for (auto& e : c.elems) { if (e.on) { ++total; UObject* t = e.target.Get(); UObject* comp = e.comp.Get(); if (t && comp && MaterialAt(comp, e.index) == t) ++n; } UndoElem(e, changed); }
            if (c.pack_applied) { Call(actor, L"ResetMaterialPack", {}); c.pack_applied = false; ++n; ++total; }
        }
        if (!chars.empty()) Log("wet characters: dry again (" + std::to_string(n) + " of " + std::to_string(total) + " elements restored)");
        chars.clear();
        candidates.clear();
        wanted = false;
    }

    // ---- one step of work for a character; false if it had none ----
    inline const Pack* PackOf(const std::string& cls)
    {
        for (const Pack& p : kPacks) if (cls.rfind(p.prefix, 0) == 0) return &p;
        return nullptr;
    }
    inline void Done(Char& c, double now)
    {
        int on = 0, p = 0, m = 0, t = 0, f = 0;
        std::string names;
        for (auto& e : c.elems) {
            if (!e.on) continue;
            ++on;
            (e.route == 'p' ? p : (e.route == 'm' || e.route == 'g') ? m : (e.route == 't' || e.route == 'd') ? t : f)++;
            if (!c.npc && WetConfig::Get(WetConfig::LogElements) > 0.5f) names += (names.empty() ? "" : ", ") + Narrow(e.name);
        }
        char b[320];
        std::snprintf(b, sizeof b, "%s wet%s (%d elements: %d game, %d game+mask, %d twin, %d fur) in %.1f s; %d steps, %d new instances, "
                      "%.2f ms total, worst step %.2f ms (%s)", c.who.c_str(), c.pack_applied ? " (game pack)" : "", on, p, m, t, f,
                      now - c.started, steps_since, built_since, sum_ms, worst_ms, worst_what.c_str());
        static int npc_lines = 0;   // townsfolk: the first 20, enough to see the cost
        if (!c.npc || npc_lines++ < 20) Log(std::string("wet characters: ") + b + (names.empty() ? "" : ": " + names));
        steps_since = built_since = 0;
        sum_ms = worst_ms = 0;
        worst_what.clear();
    }

    inline bool CharStep(Char& c, double now)
    {
        UObject* actor = c.actor.Get();
        if (!actor) { if (c.phase != Gone) { Drop(c); c.phase = Gone; } return false; }
        switch (c.phase) {
        case Plan: {
            if (!c.comps_read) {
                step_what = "components";
                c.comps_read = true;
                c.started = c.started > 0 ? c.started : now;
                c.asset.Set(MeshAsset(actor));
                Ref& mesh_class = h_mesh_class;
                auto take = [&](const Result& r, const wchar_t* param, std::vector<UObject*>& out) {
                    const uint8_t* p = r.Param(param, 16);
                    if (!p) return false;
                    RawArray a;
                    std::memcpy(&a, p, sizeof a);
                    for (int i = 0; i < a.num && a.data && i < 64; ++i)
                        if (UObject* o = reinterpret_cast<UObject**>(a.data)[i]) out.push_back(o);
                    if (a.data) FMemory::Free(a.data);
                    return true;
                };
                std::vector<UObject*> owners{actor}, comps;
                // a party member's attached characters too (Cait Sith's moogle, if it is its own actor); never weapons
                if (!c.npc) {
                    std::vector<UObject*> attached;
                    take(Call(actor, L"GetAttachedActors", {B(L"bResetArray", true)}), L"OutActors", attached);
                    for (UObject* a : attached) if (a && ClassName(a).rfind("PC00", 0) == 0) owners.push_back(a);
                }
                for (UObject* o : owners)
                    if (!take(Call(o, L"K2_GetComponentsByClass", {O(L"ComponentClass", mesh_class.Get())}), L"ReturnValue", comps) && o == actor)
                        if (UObject** m = ObjectField(actor, L"Mesh"); m && *m) comps.push_back(*m);
                for (UObject* o : comps) c.comps.emplace_back(o);
                return true;
            }
            if (c.comp_i < c.comps.size()) {
                UObject* comp = c.comps[c.comp_i].Get();
                if (comp && c.comp_n < 0) {   // one step: how many elements
                    step_what = "plan component";
                    const Result nm = Call(comp, L"GetNumMaterials", {});
                    const int count = int(nm.Int());
                    c.comp_n = (nm.called && count > 0 && count <= 64) ? count : 0;
                    c.elem_j = 0;
                    return true;
                }
                if (!comp || c.elem_j >= c.comp_n) { ++c.comp_i; c.comp_n = -1; c.elem_j = 0; return true; }
                step_what = "plan element";   // one step per element
                const Pack* pack = c.npc ? nullptr : PackOf(ClassName(actor));
                const int j = c.elem_j++;
                if (Decide(c, comp, j, MaterialAt(comp, j), pack) == 2) c.waiting = true;
                return true;
            }
            if (c.use_pack && !c.pack_applied) {   // the game's own dynamic instances: its SetMaterialPack, then plan again
                for (auto& e : c.elems) Release(e);
                c.elems.clear();
                c.phase = PackOn;
                return true;
            }
            if (c.waiting && c.wait_rounds++ < 10) {   // an asset is still loading: plan again in a second, all at once
                for (auto& e : c.elems) Release(e);
                c.elems.clear();
                c.phase = On;
                c.next_check = now + 1;
                c.replan = true;
                return true;
            }
            if (c.elems.empty()) {
                if (c.pack_applied) { Done(c, now); c.phase = On; c.next_check = now + 1; return true; }
                if (!c.npc) Once(c.who + " (" + ClassName(actor) + "): nothing to wet");
                c.phase = On;
                c.next_check = now + 1e9;   // keep tracking (no rescans); dropped when it goes
                return true;
            }
            c.phase = Apply;
            c.i = 0;
            return true;
        }
        case Apply: {
            if (c.i >= c.elems.size()) {
                Done(c, now);
                c.phase = On;
                c.next_check = now + 1;
                return true;
            }
            Elem& e = c.elems[c.i];
            if (e.cached && !e.target.Get()) {
                auto it = cache.find(e.key);
                if (it == cache.end() || it->second.state == 3) { e.dead = true; Release(e); ++c.i; return true; }
                Built& b = it->second;
                if (b.state != 2) {
                    std::string why;
                    UObject* comp = e.comp.Get();
                    const bool did = BuildStep(b, comp ? comp : actor, why);
                    if (b.state == 3) Once(c.who + ": " + b.what + " left dry: " + why);
                    if (did) return true;
                }
                if (b.state != 2) return true;
                e.target.Set(b.mid.Get());
            }
            step_what = "swap";
            ++c.i;
            UObject* comp = e.comp.Get();
            UObject* target = e.target.Get();
            if (e.route == 'g') {   // the game's dynamic instance keeps its place; only its mask changes
                if (comp && target && MaterialAt(comp, e.index) == target && e.mask.Get() && SetWetness(target, e.mask.Get())) e.on = true;
                else e.dead = true;
                return true;
            }
            if (e.route == 'd' && target) if (UObject* g = e.original.Get()) { std::vector<Op> none; SyncLive(g, target, none); e.live.clear(); LiveParams(g, e.live); }
            if (!comp || !target) { e.dead = true; Release(e); return true; }
            if (MaterialAt(comp, e.index) != e.original.Get()) { e.dead = true; Release(e); return true; }   // the game changed it
            UObject** s = OverrideSlot(comp, e.index);
            e.had_override = s && *s == e.original.Get();
            if (SetAt(comp, e.index, target) && MaterialAt(comp, e.index) == target) e.on = true;
            else { Once(c.who + ": SetMaterial did not take on " + Narrow(e.name)); e.dead = true; Release(e); }
            return true;
        }
        case On: {
            if (now < c.next_check) return false;
            if (!c.checking) {
                step_what = "check";
                if (c.replan) {   // an asset was loading: plan again (nothing of ours is on yet)
                    c.replan = false;
                    c.phase = Restore;
                    c.i = 0;
                    c.mesh_changed = false;
                    c.restore_then_plan = true;
                    return true;
                }
                if (c.npc) {
                    const float d = DistanceToCamera(actor);
                    if (d > WetConfig::Get(WetConfig::NpcRadius) + 5.f || Hidden(actor)) { c.phase = Restore; c.i = 0; return true; }
                }
                if (c.asset.Get() && MeshAsset(actor) != c.asset.Get()) {   // outfit changed
                    Log("wet characters: " + c.who + " changed outfit; planning again");
                    c.phase = Restore;
                    c.mesh_changed = true;
                    c.i = 0;
                    c.restore_then_plan = true;
                    return true;
                }
                // Townsfolk elements (twins over constant materials, which the game seldom changes): every 3 s, not
                // every second. They were about 110 of 152 element checks a second in Kalm's rain (game test
                // 2026-12-11), one game call each. Their distance and outfit are still checked every second.
                if (c.npc) {
                    if (now < c.next_elem_check) { c.next_check = now + 1; return true; }
                    c.next_elem_check = now + 3;
                }
                c.checking = true;
                c.i = 0;
                return true;
            }
            if (c.i >= c.elems.size()) { c.checking = false; c.next_check = now + 1; return true; }
            while (c.i < c.elems.size() && !c.elems[c.i].on) ++c.i;
            if (c.i >= c.elems.size()) return true;
            Elem& e = c.elems[c.i++];
            step_what = "check element";
            UObject* comp = e.comp.Get();
            UObject* target = e.target.Get();
            if (!comp || !target) { e.on = false; Release(e); return true; }
            UObject* cur = MaterialAt(comp, e.index);
            if (e.route == 'g') {
                if (cur == target) return true;
                // the game made a new dynamic instance over the same wet instance: follow it
                if (cur && ClassName(cur) == "MaterialInstanceDynamic" && ParentOf(cur) == ParentOf(target) && ++e.reapplied <= 20) {
                    e.original.Set(cur);
                    e.target.Set(cur);
                    e.old_mask.Set(WetnessOf(cur));
                    if (e.mask.Get()) SetWetness(cur, e.mask.Get());
                    return true;
                }
                e.on = false;
                return true;
            }
            if (cur == target) {
                if (e.route == 'd') if (UObject* g = e.original.Get()) SyncLive(g, target, e.live);   // the game animates its own
                return true;
            }
            if (cur && e.original.Same(cur) && ++e.reapplied <= 5) { SetAt(comp, e.index, target); return true; }   // reset to dry
            Once(c.who + ": " + Narrow(e.name) + " taken over by " + ShortName(cur) + "; left to the game");
            e.on = false;
            Release(e);
            return true;
        }
        case Restore: {
            step_what = "restore";
            c.checking = false;
            if (c.i < c.elems.size()) { UndoElem(c.elems[c.i++], c.mesh_changed); return true; }
            c.elems.clear();
            if (c.pack_applied) {
                step_what = "reset pack";
                Call(actor, L"ResetMaterialPack", {});
                c.pack_applied = false;
                c.use_pack = false;
                return true;
            }
            if (c.restore_then_plan) {
                c.restore_then_plan = false;
                c.phase = Plan;
                c.comps_read = false;
                c.comps.clear();
                c.comp_i = 0;
                c.comp_n = -1;
                c.elem_j = 0;
                c.waiting = false;
                c.mesh_changed = false;
                c.started = 0;
                return true;
            }
            if (!c.npc) Log("wet characters: " + c.who + " dry again");
            c.phase = Gone;
            return true;
        }
        case PackOn: {
            step_what = "set pack";
            const Pack* pack = PackOf(ClassName(actor));
            UObject* p = pack ? AssetReady(pack->pack) : nullptr;
            if (p && Call(actor, L"SetMaterialPack", {O(L"InMaterialPack", p)}).called) c.pack_applied = true;
            else { c.pack_failed = true; Once(c.who + ": SetMaterialPack failed; runtime twins instead"); }
            c.use_pack = false;
            c.phase = Plan;
            c.comps_read = false;
            c.comps.clear();
            c.comp_i = 0;
            c.comp_n = -1;
            c.elem_j = 0;
            c.waiting = false;
            return true;
        }
        case Gone: return false;
        }
        return false;
    }

    // ---- townsfolk ----
    inline bool TownsClass(UObject* a)
    {
        UObject* cls = a->GetClassPrivate();
        if (auto it = npc_class.find(cls); it != npc_class.end()) return it->second;
        // M + a letter + 4 digits + "_": citizens (MB2300_00_KalmCitizen00_C), named townsfolk, shop staff, animals
        const std::wstring c = static_cast<UClass*>(cls)->GetName();
        bool ok = c.size() >= 8 && c[0] == L'M' && c[1] >= L'A' && c[1] <= L'Z' && c[6] == L'_';
        for (int i = 2; ok && i < 6; ++i) ok = c[i] >= L'0' && c[i] <= L'9';
        npc_class.emplace(cls, ok);
        return ok;
    }
    inline bool Tracked(UObject* a)
    {
        for (auto& c : chars) if (c.actor.Same(a) && c.phase != Gone) return true;
        return false;
    }
    inline int NpcCount()
    {
        int n = 0;
        for (auto& c : chars) if (c.npc && c.phase != Gone && c.phase != Restore) ++n;
        return n;
    }
    inline bool NpcScanStep(double now)
    {
        UObject* camera = camera_ref.Get();
        if (!camera) return false;
        step_what = "townsfolk scan";
        next_npc_scan = now + 3;
        Ref& statics = h_statics;
        Ref& char_class = h_char_class;
        if (!statics.Get() || !char_class.Get()) { Once("townsfolk: GameplayStatics or EndCharacterBase not found; they stay dry"); next_npc_scan = now + 1e9; return true; }
        const Result r = Call(statics.Get(), L"GetAllActorsOfClass", {O(L"WorldContextObject", camera), O(L"ActorClass", char_class.Get())});
        candidates.clear();
        if (const uint8_t* p = r.Param(L"OutActors", 16)) {
            RawArray a;
            std::memcpy(&a, p, sizeof a);
            for (int i = 0; i < a.num && a.data && i < 4096; ++i)
                if (UObject* o = reinterpret_cast<UObject**>(a.data)[i]) candidates.emplace_back(o);
            if (a.data) FMemory::Free(a.data);
        }
        return true;
    }
    inline bool CandidateStep(double now)
    {
        while (!candidates.empty()) {
            Ref r = candidates.back();
            candidates.pop_back();
            UObject* a = r.Get();
            if (!a || !TownsClass(a) || Tracked(a)) continue;   // no game call yet: keep looking this step
            step_what = "townsperson";
            if (NpcCount() >= int(WetConfig::Get(WetConfig::NpcMax))) { candidates.clear(); return true; }
            if (Hidden(a)) return true;
            if (DistanceToCamera(a) > WetConfig::Get(WetConfig::NpcRadius)) return true;
            Char c;
            c.actor.Set(a);
            c.npc = true;
            c.who = ClassName(a);
            c.started = now;
            chars.push_back(std::move(c));
            return true;
        }
        return false;
    }

    // ---- per frame: the work, in steps, within the budget ----
    inline bool Step(double now)
    {
        if (wanted && level == Level::Light && LightRtStep(camera_ref.Get())) return true;
        if (wanted && WetConfig::Get(WetConfig::Npc) > 0.5f && now >= next_npc_scan && camera_ref.Get() && candidates.empty())
            return NpcScanStep(now);
        if (wanted && CandidateStep(now)) return true;
        const size_t n = chars.size();
        for (size_t k = 0; k < n; ++k) {
            const size_t idx = (cursor + k) % n;
            if (CharStep(chars[idx], now)) { cursor = idx; return true; }   // stay on a character while it has work
        }
        return false;
    }

    inline void Frame(double now, UObject* camera_manager)
    {
        if (chars.empty() && !wanted) return;
        if (broken) return;
        if (camera_manager) camera_ref.Set(camera_manager); else camera_ref.Clear();
        if (now - cam_read > 0.5) {
            cam_read = now;
            cam_ok = camera_manager && ReadVec(Call(camera_manager, L"GetCameraLocation", {}), cam);
        }
        using clock = std::chrono::steady_clock;
        const auto t0 = clock::now();
        const double budget = WetConfig::Get(WetConfig::BudgetMs);
        for (int guard = 0; guard < 200; ++guard) {
            const auto s0 = clock::now();
            step_what = "";
            if (!Step(now)) break;
            const double ms = std::chrono::duration<double, std::milli>(clock::now() - s0).count();
            ++steps_since;
            sum_ms += ms;
            if (ms > worst_ms) { worst_ms = ms; worst_what = step_what; }
            if (std::chrono::duration<double, std::milli>(clock::now() - t0).count() >= budget) break;
        }
        chars.erase(std::remove_if(chars.begin(), chars.end(), [](Char& c) { if (c.phase == Gone) { Drop(c); return true; } return false; }),
                    chars.end());
        if (cursor >= chars.size()) cursor = 0;
    }

    // ---- about once a second (the director's Parts): wanted or not, party scan, settings, cache upkeep ----
    // everything found by path, once (StaticFindObject is slow here); call during a loading screen
    inline void WarmUp()
    {
        if (warmed) return;
        warmed = true;
        const double t = Now();
        auto get = [](Ref& r, const wchar_t* path) { if (!r.Get()) r.Set(Find(path)); };
        get(h_statics, L"/Script/Engine.Default__GameplayStatics");
        get(h_rendering, L"/Script/Engine.Default__KismetRenderingLibrary");
        get(h_material_lib, L"/Script/Engine.Default__KismetMaterialLibrary");
        get(h_mesh_class, L"/Script/Engine.MeshComponent");
        get(h_char_class, L"/Script/EndGame.EndCharacterBase");
        R::PartyApi();
        Lay();
        NameWetness(); NameMetallic(); NameRoughness();
        WetConfig::Poll(t);
        char b[64];
        std::snprintf(b, sizeof b, "wet characters: ready (%.1f ms)", (Now() - t) * 1000.0);
        Log(b);
    }
    inline void Preload()
    {
        WarmUp();
        for (const Pack& p : kPacks) AssetReady(p.pack);
        for (const Twin& t : kTwins) AssetReady(t.wet);
        for (const char* p : {MaskSkin, MaskHead, MaskHair, MaskCloth}) AssetReady(p);
        if (WetConfig::Get(WetConfig::FurGloss) > 0) GlossTexture();
    }
    // ---- WetCharacters.ini, watched off the game thread ----
    // WetConfig::Poll checks the file's time on the game thread every 2 s, wanted or not (a file stat's tail is
    // 50-100 ms on the owner's laptop: create-rebirth-mod performance.md). Once the file is known, a BelowNormal thread
    // checks it instead (as GroundWet.ini's watcher does) and the game thread reads it only after it changed.
    inline std::atomic<bool> ini_changed{false};
    inline std::atomic<int> ini_watch{0};   // 0 not started, 1 watching, -1 could not start (Poll every 2 s as before)
    inline std::wstring ini_watch_path;     // set once, before the thread starts
    inline DWORD WINAPI IniWatch(void*)
    {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        WIN32_FILE_ATTRIBUTE_DATA a{};
        bool had = GetFileAttributesExW(ini_watch_path.c_str(), GetFileExInfoStandard, &a) != 0;
        FILETIME last = had ? a.ftLastWriteTime : FILETIME{};
        for (;;) {
            Sleep(2000);
            const bool have = GetFileAttributesExW(ini_watch_path.c_str(), GetFileExInfoStandard, &a) != 0;
            if (have == had && (!have || CompareFileTime(&a.ftLastWriteTime, &last) == 0)) continue;
            had = have;
            if (have) last = a.ftLastWriteTime;
            ini_changed = true;
        }
    }
    // WetConfig::Poll, with its file check moved to the watcher once that runs; true when the values changed
    inline bool PollConfig(double now)
    {
        if (ini_watch.load() == 1) {
            if (!ini_changed.exchange(false)) return false;
            WetConfig::last_poll = -100;   // changed on disk: read it now
            return WetConfig::Poll(now);
        }
        const bool changed = WetConfig::Poll(now);
        if (ini_watch.load() == 0 && WetConfig::loaded && !WetConfig::path.empty()) {
            ini_watch_path = WetConfig::path;
            if (HANDLE t = CreateThread(nullptr, 0, &IniWatch, nullptr, 0, nullptr)) { CloseHandle(t); ini_watch = 1; }
            else { ini_watch = -1; Log("wet characters: could not start the WetCharacters.ini watcher; checked every 2 s instead"); }
        }
        return changed;
    }

    inline void ReplanAll()
    {
        for (auto& c : chars) {
            if (c.phase == Gone) continue;
            if (c.phase == Plan) { for (auto& e : c.elems) Release(e); c.elems.clear(); c.comps_read = false; c.comps.clear(); c.comp_i = 0; c.comp_n = -1; c.elem_j = 0; continue; }
            c.phase = Restore;
            c.i = 0;
            c.checking = false;
            c.restore_then_plan = true;
        }
    }
    inline void SetLevel(const std::string& v)
    {
        const Level l = v == "full" ? Level::Full : Level::Light;
        if (l == level) return;
        level = l;
        Log(std::string("wet characters: level ") + (l == Level::Light ? "light" : "full"));
        ReplanAll();
    }
    inline void Sweep(double now)
    {
        for (auto it = cache.begin(); it != cache.end();) {
            Built& b = it->second;
            const bool src_gone = !b.src.Get();
            const bool old = b.users <= 0 && cache.size() > 300 && now - b.used > 60;
            if ((src_gone || old || b.state == 3) && b.users <= 0) {
                if (UObject* m = b.mid.Get()) m->ClearRootSet();
                it = cache.erase(it);
            } else ++it;
        }
        if (npc_class.size() > 2000) npc_class.clear();
    }

    inline void Tick(bool want, double now)
    {
        if (!warmed && !want) return;   // nothing to do yet; the first look-ups wait for a loading screen or the rain
        WarmUp();
        if (PollConfig(now)) {   // the light mask updates in place (LightRtStep); what changes the plan replans
            static float tifa = -1, fur = -1;
            const float t = WetConfig::Get(WetConfig::TifaFull), f = WetConfig::Get(WetConfig::FurGloss);
            if ((tifa >= 0 && t != tifa) || (fur >= 0 && f != fur)) ReplanAll();
            tifa = t;
            fur = f;
            if (WetConfig::Get(WetConfig::Npc) < 0.5f)   // townsfolk off: dry them
                for (auto& c : chars) if (c.npc && c.phase != Gone && c.phase != Restore) { c.phase = Restore; c.i = 0; c.restore_then_plan = false; }
        }
        if (!Active()) {
            if (!chars.empty()) RestoreAll();
            wanted = false;
            return;
        }
        if (now - last_sweep > 10) { last_sweep = now; Sweep(now); }
        if (!want) {
            if (wanted) {   // the rain stopped: dry everyone, a step at a time
                wanted = false;
                candidates.clear();
                for (auto& c : chars) if (c.phase != Gone && c.phase != Restore) { c.phase = Restore; c.i = 0; c.checking = false; c.restore_then_plan = false; }
            }
            return;
        }
        if (!wanted) { wanted = true; last_scan = -100; next_npc_scan = now; Preload(); }
        if (now - last_scan >= 2.0) {   // party swaps and loads bring new actors
            last_scan = now;
            std::vector<UObject*> found;
            PartyMembers(found);
            for (UObject* a : found) {
                if (!a || Tracked(a) || Hidden(a)) continue;
                const std::string cls = ClassName(a);
                Char c;
                c.actor.Set(a);
                const char* who = WhoOf(cls);
                c.who = who ? who : cls;
                chars.push_back(std::move(c));
            }
        }
    }

    inline std::string Status()
    {
        int npcs = 0, elems = 0;
        std::string s = "wet characters: " + std::string(!Active() ? "inactive" : wanted ? "wanted" : "off") +
                        (level == Level::Light ? " (light)" : " (full)");
        for (auto& c : chars) {
            int live = 0;
            for (auto& e : c.elems) if (e.on) ++live;
            elems += live;
            if (c.npc) { ++npcs; continue; }
            s += ", " + c.who + " " + std::to_string(live);
        }
        s += ", townsfolk " + std::to_string(npcs) + ", " + std::to_string(elems) + " elements, " + std::to_string(cache.size()) + " cached";
        return s;
    }
}

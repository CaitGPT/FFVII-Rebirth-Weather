// Weather Native: the native half of the Weather mod.
//
// A UE4SS C++ mod for UE4SS 3.0.1 on FINAL FANTASY VII REBIRTH 1.005 (Epic or Steam). It does the engine work the Lua
// side must not do itself:
//
//   * Loads the game's own assets (rain systems, sounds, sky textures) on the game thread, at a safe point, and keeps
//     them alive (root set). Probe 1 (2026-12-11): a load made from an ExecuteInGameThread callback crashed the game
//     (access violation writing 0x39, the same crash Junon Colosseum traced to loads flushed from TaskGraph workers).
//     Sky textures (1-2 s each to load synchronously) go through the engine's own async loader instead (SkyAsync).
//   * Runs per-frame work at the same safe point (weather fronts, lightning; added as the design settles).
//
// The safe point is the ProcessEvent of a Blueprint ReceiveTick on the game thread, checked with the async loader's
// per-thread slot (game_thread.hpp, found by a byte pattern that must match once; no address table). If the slot is
// not found, the helper does no engine work at all and says why in WeatherNative.log.
//
// Lua API (registered for the Lua mod "Weather", and the dev probe "WeatherProbe"):
//   WeatherNativeStatus()             -> one-line status
//   WeatherNativeOnGameThread()       -> true only on the game thread (ExecuteInGameThread is not always there)
//   WeatherNativeLoad(path, class)    -> "ready" | "queued" | "loading" | "failed"; path is an object path such as
//                                        /Game/Lighting/SkyTexture/T_GrassSky_Day-Cloud3.T_GrassSky_Day-Cloud3, class
//                                        the asset class name (NiagaraSystem, Texture2D, SQEXSEADSound). Once "ready",
//                                        the object stays loaded for the session and StaticFindObject finds it.
#include <Windows.h>
#include <Mod/CppUserModBase.hpp>
#include <Unreal/UObject.hpp>
#include <Unreal/UClass.hpp>
#include <Unreal/UFunction.hpp>
#include <Unreal/UObjectGlobals.hpp>
#include <Unreal/FProperty.hpp>
#include <Unreal/NameTypes.hpp>
#include <Unreal/Property/FStructProperty.hpp>
#include <Unreal/Property/FObjectProperty.hpp>
#include <LuaMadeSimple/LuaMadeSimple.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "game_thread.hpp"
#include "weather.hpp"
#include "director.hpp"
#include "photo_mode.hpp"
#include "plant_tag.hpp"
#include "plant_wind.hpp"
#include "ground_wet.hpp"
#include "settings_menu.hpp"
#include "daynight.hpp"
#include "hud_marks.hpp"

namespace RC::Unreal::Hook
{
    using ProcessEventCallback = std::function<void(UObject*, UFunction*, void*)>;
    RC_UE_API auto RegisterProcessEventPreCallback(ProcessEventCallback) -> void;
}

namespace WeatherNative
{
    constexpr const char* Version = "1.1.2";

    // ---- Log (WeatherNative.log beside the mod; the first 2 MB of a session). Written from any thread. ----
    std::mutex log_mutex;
    std::filesystem::path mod_dir;
    void Log(const std::string& line)
    {
        std::lock_guard guard(log_mutex);
        static size_t written = 0;
        if (written > 2u << 20) return;
        SYSTEMTIME t;
        GetSystemTime(&t);
        char stamp[32];
        std::snprintf(stamp, sizeof(stamp), "%02d:%02d:%02d.%03dZ ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
        // The file is opened once and kept: opening and closing it for every line was file I/O on the game thread at
        // each line (a file open's tail is 50-100 ms on the owner's laptop). WriteFile hands the line to the system's
        // file cache at once, so a crash right after still leaves it in the log.
        static HANDLE file = INVALID_HANDLE_VALUE;
        if (file == INVALID_HANDLE_VALUE && !mod_dir.empty())
            file = CreateFileW((mod_dir / "WeatherNative.log").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        std::string out;
        out.reserve(line.size() + 16);
        out.append(stamp).append(line).append("\n");
        DWORD put = 0;
        if (file == INVALID_HANDLE_VALUE || !WriteFile(file, out.data(), DWORD(out.size()), &put, nullptr)) {
            std::ofstream f(mod_dir / "WeatherNative.log", std::ios::app);   // as before, if the kept handle fails
            f << out;
        }
        written += line.size() + 14;
    }
    std::string Narrow(const std::wstring& w) { return std::string(w.begin(), w.end()); }
    std::wstring Wide(const std::string& s) { return std::wstring(s.begin(), s.end()); }
    double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

    // ---- Loader: requests from Lua (any thread), served one per safe point on the game thread ----
    struct Asset
    {
        std::string cls;
        std::string state = "queued";   // queued -> loading -> ready | failed
        RC::Unreal::UObject* object = nullptr;
        double asked = 0, done = 0;
        bool sky = false;               // a sky texture: 1-2 s to load synchronously, so the engine's async loader
        bool wanted = false;            // asked for by AssetReady (a weather needs it), not only prefetched
        bool discard = false;           // released while its async load was under way: dropped when it lands
        bool no_async = false;          // its async loads were never seen landing: loading screens only (or a known freeze)
        bool said_deferred = false;
        int tries = 0;                  // async requests made
    };
    std::mutex loader_mutex;
    std::map<std::string, Asset> assets;   // by object path
    std::deque<std::string> queue;

    // ---- Sky textures through the engine's own asynchronous loader ----
    // Game test 2026-12-11: a sky texture loaded synchronously froze the game 0.9-2.3 s (T_Before_MountSky_Day 1284 ms,
    // T_IslandSky_Reunion 937 ms) where every other asset took 15-60 ms. UKismetSystemLibrary::LoadAsset (reflected; the
    // Blueprint "Async Load Asset" node) starts the load on the engine's async loader and registers a latent action that
    // only holds it; we never ask it to call anything back (Linkage INDEX_NONE, no OnLoaded binding). The loader then asks
    // Conv_SoftObjectReferenceToObject (FindObject by path, which skips objects still being loaded) about every 50 ms, and
    // keeps the texture (root set) once it is there and fully loaded. One request at a time; while one is under way in
    // play, no synchronous load is served (a synchronous load can flush the async loader and with it this texture).
    namespace SkyAsync
    {
        using namespace RC::Unreal;
        R::Ref kis;                      // Default__KismetSystemLibrary
        bool looked = false, usable = false, disabled = false;
        std::string why = "not tried yet";
        int link_off = -1, uuid_off = -1, target_off = -1;   // FLatentActionInfo fields (ExecutionFunction stays None)
        std::string pending;             // the path in flight, "" none
        double requested = 0, last_poll = 0;
        std::atomic<int> requests{0}, landed{0}, timeouts{0};
        std::atomic<bool> in_flight{false};
        std::atomic<const char*> state{"not tried yet"};   // for the status line (read from Lua's threads)
        int32_t next_uuid = 0x5E470000;
        constexpr double Timeout = 15.0;   // not landed by then: asked again once, then loading screens only
        constexpr int SoftSize = 0x28;     // TSoftObjectPtr (UE 4.26): FWeakObjectPtr 8, TagAtLastTest 4 (+4), FSoftObjectPath 0x18
        static_assert(sizeof(FName) == 8, "FName layout");

        // The functions and the parameter layout, once. False (with why) if anything is not as UE 4.26 has it.
        bool Look()
        {
            kis.Set(R::Find(L"/Script/Engine.Default__KismetSystemLibrary"));
            UObject* k = kis.Get();
            if (!k) { why = "KismetSystemLibrary not found"; return false; }
            UFunction* load = R::FindFunction(k, L"LoadAsset");
            UFunction* conv = R::FindFunction(k, L"Conv_SoftObjectReferenceToObject");
            if (!load || !conv) { why = "LoadAsset or Conv_SoftObjectReferenceToObject not found"; return false; }
            FProperty *ctx = nullptr, *asset = nullptr, *info = nullptr, *soft = nullptr, *ret = nullptr;
            for (FProperty* p : load->ForEachProperty()) {
                if (p->GetName() == STR("WorldContextObject")) ctx = p;
                else if (p->GetName() == STR("Asset")) asset = p;
                else if (p->GetName() == STR("LatentInfo")) info = p;
            }
            for (FProperty* p : conv->ForEachProperty()) {
                if (p->GetName() == STR("SoftObject")) soft = p;
                else if (p->HasAnyPropertyFlags(CPF_ReturnParm)) ret = p;
            }
            if (!ctx || ctx->GetElementSize() != 8 || !asset || asset->GetElementSize() != SoftSize || !soft ||
                soft->GetElementSize() != SoftSize || !info || !info->IsA<FStructProperty>() || info->GetElementSize() != 0x18 ||
                !ret || !ret->IsA<FObjectProperty>())
            { why = "parameters not as expected"; return false; }
            for (FProperty* p : static_cast<FStructProperty*>(info)->GetStruct()->ForEachProperty()) {
                const int off = p->GetOffset_Internal(), size = p->GetElementSize();
                if (p->GetName() == STR("Linkage") && size == 4) link_off = off;
                else if (p->GetName() == STR("UUID") && size == 4) uuid_off = off;
                else if (p->GetName() == STR("CallbackTarget") && size == 8) target_off = off;
            }
            if (link_off < 0 || uuid_off < 0 || target_off < 0 || link_off + 4 > 0x18 || uuid_off + 4 > 0x18 || target_off + 8 > 0x18)
            { why = "FLatentActionInfo not as expected"; return false; }
            return true;
        }
        bool Setup()
        {
            if (disabled) return false;
            if (usable) return kis.Get() != nullptr;
            if (looked) return false;
            looked = true;
            if (!Look()) {
                state = "off (setup failed)";
                Log("sky textures: no async loads (" + why + "); they load under loading screens");
                return false;
            }
            usable = true;
            why = "ready";
            state = "on";
            Log("sky textures: async loads through KismetSystemLibrary.LoadAsset");
            return true;
        }

        // A TSoftObjectPtr for path: the weak pointer explicitly null and a tag that never matches, so Get() always
        // resolves by path; SubPathString (an FString) stays empty, so nothing is allocated and nothing needs freeing.
        void FillSoft(uint8_t* out, const std::string& path)
        {
            std::memset(out, 0, SoftSize);
            const int32_t none = -1;
            std::memcpy(out + 0x0, &none, 4);   // FWeakObjectPtr.ObjectIndex = INDEX_NONE (serial 0)
            std::memcpy(out + 0x8, &none, 4);   // TagAtLastTest
            const FName name(Wide(path).c_str(), FNAME_Add);
            std::memcpy(out + 0x10, &name, sizeof(FName));   // FSoftObjectPath.AssetPathName
        }

        // Game thread; Setup() true. The world context and callback target is the player's camera manager (or the
        // safe point's object): the latent action lives with it. If it goes first (a level change), the request may
        // be dropped; the loader then asks again after Timeout.
        bool Request(const std::string& path, std::string& err)
        {
            UObject* ctx = Core::CameraManager();
            if (!ctx) ctx = Core::world_context.Get();
            if (!ctx) { err = "no world"; return false; }
            alignas(8) uint8_t soft[SoftSize];
            FillSoft(soft, path);
            alignas(8) uint8_t info[0x18]{};
            const int32_t link = -1, uuid = next_uuid++;
            std::memcpy(info + link_off, &link, 4);   // INDEX_NONE: the latent action triggers nothing when done
            std::memcpy(info + uuid_off, &uuid, 4);   // unique: LoadAsset ignores a request whose UUID is under way
            std::memcpy(info + target_off, &ctx, 8);
            const R::Result r = R::Call(kis.Get(), L"LoadAsset", {R::O(L"WorldContextObject", ctx), R::Struct(L"Asset", soft, SoftSize),
                                                                  R::Struct(L"LatentInfo", info, 0x18)});
            if (!r.called) { err = "LoadAsset: " + r.why; return false; }
            ++requests;
            return true;
        }

        // The texture once it is there and fully loaded (not being loaded, post-loaded), else null.
        UObject* Landed(const std::string& path)
        {
            UObject* k = kis.Get();
            if (!k) return nullptr;
            alignas(8) uint8_t soft[SoftSize];
            FillSoft(soft, path);
            UObject* o = R::Call(k, L"Conv_SoftObjectReferenceToObject", {R::Struct(L"SoftObject", soft, SoftSize)}).Object();
            if (!o) return nullptr;
            if (o->HasAnyFlags(static_cast<EObjectFlags>(RF_NeedLoad | RF_NeedPostLoad | RF_NeedPostLoadSubobjects))) return nullptr;
            if (o->HasAnyInternalFlags(EInternalObjectFlags::AsyncLoading | EInternalObjectFlags::Unreachable | EInternalObjectFlags::PendingKill)) return nullptr;
            return o;
        }

        // Any thread: atomics only (the strings above belong to the game thread).
        std::string Line()
        {
            return std::string("sky async ") + state.load() + ", requested " + std::to_string(requests.load()) + ", landed " +
                   std::to_string(landed.load()) + ", timeouts " + std::to_string(timeouts.load()) + (in_flight.load() ? ", one loading" : "");
        }
    }
    // the sea's night asks for a Day set's built data the same way (daynight.hpp)
    inline const bool sea_hooks = (DayNight::sea_load_request = [](const std::string& p) { std::string e; try { return SkyAsync::Setup() && SkyAsync::Request(p, e); } catch (...) { return false; } },
                                   DayNight::sea_load_landed = [](const std::string& p) -> RC::Unreal::UObject* { try { return SkyAsync::Landed(p); } catch (...) { return nullptr; } }, true);

    // AssetRegistryHelpers.GetAsset(FAssetData) loads by ObjectPath (LoadObject) even for assets the cooked registry
    // does not list, which UE4SS's own LoadAsset cannot do (probe 1). FAssetData starts with five FNames: ObjectPath,
    // PackageName, PackagePath, AssetName, AssetClass; the rest (tags, chunk ids) stays zero (empty).
    RC::Unreal::UObject* LoadNow(const std::string& path, const std::string& cls, std::string& why)
    {
        using namespace RC::Unreal;
        const std::wstring wpath = Wide(path);
        if (auto* found = UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, wpath.c_str())) return found;
        static UObject* helpers = UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, STR("/Script/AssetRegistry.Default__AssetRegistryHelpers"));
        static UFunction* get = UObjectGlobals::StaticFindObject<UFunction*>(nullptr, nullptr, STR("/Script/AssetRegistry.AssetRegistryHelpers:GetAsset"));
        if (!helpers || !get) { why = "AssetRegistryHelpers.GetAsset not found"; return nullptr; }
        const size_t dot = path.rfind('.'), slash = path.rfind('/');
        if (dot == std::string::npos || slash == std::string::npos || dot < slash) { why = "not an object path"; return nullptr; }
        const std::string package = path.substr(0, dot), package_path = path.substr(0, slash), name = path.substr(dot + 1);
        std::vector<uint8_t> params(get->GetPropertiesSize());
        FProperty *data = nullptr, *result = nullptr;
        for (auto* p : get->ForEachProperty()) {
            if (!p->HasAnyPropertyFlags(CPF_Parm)) continue;
            if (p->GetName() == STR("InAssetData")) data = p;
            else if (p->GetName() == STR("ReturnValue")) result = p;
        }
        if (!data || !result || !data->IsA<FStructProperty>() || !result->IsA<FObjectProperty>() ||
            data->GetElementSize() < 5 * int(sizeof(FName)) || data->GetOffset_Internal() + data->GetElementSize() > int(params.size()))
        { why = "GetAsset parameters not as expected"; return nullptr; }
        auto* d = reinterpret_cast<FName*>(params.data() + data->GetOffset_Internal());
        d[0] = FName(wpath.c_str(), FNAME_Add);
        d[1] = FName(Wide(package).c_str(), FNAME_Add);
        d[2] = FName(Wide(package_path).c_str(), FNAME_Add);
        d[3] = FName(Wide(name).c_str(), FNAME_Add);
        d[4] = FName(Wide(cls).c_str(), FNAME_Add);
        helpers->ProcessEvent(get, params.data());
        UObject* out = *reinterpret_cast<UObject**>(params.data() + result->GetOffset_Internal());
        // FAssetData is not destroyed: its FNames need no cleanup and its tag map / chunk array were never allocated.
        if (!out) why = "GetAsset returned nothing";
        return out;
    }

    // The sky texture in flight: kept once it has landed; asked again (once) or handed to the loading-screen path after
    // SkyAsync::Timeout. Game thread.
    void PollSky(double now)
    {
        const std::string path = SkyAsync::pending;
        RC::Unreal::UObject* o = nullptr;
        const double t = Now();
        try { o = SkyAsync::Landed(path); } catch (...) { o = nullptr; }
        const double poll_ms = (Now() - t) * 1000.0;
        char buf[96];
        if (o) {
            bool discard = false;
            {
                std::lock_guard guard(loader_mutex);
                auto it = assets.find(path);
                discard = it == assets.end() || it->second.discard;
                if (!discard) o->SetRootSet();   // kept for the session, as the synchronous path does
                if (it != assets.end()) {
                    if (discard) assets.erase(it);
                    else { it->second.object = o; it->second.state = "ready"; it->second.done = now; }
                }
            }
            ++SkyAsync::landed;
            SkyAsync::pending.clear();
            SkyAsync::in_flight = false;
            std::snprintf(buf, sizeof(buf), " after %.2f s (async; poll %.2f ms)", now - SkyAsync::requested, poll_ms);
            Log("loaded " + path + buf + (discard ? ", not kept (released while loading)" : ""));
            return;
        }
        if (poll_ms > 5.0) { std::snprintf(buf, sizeof(buf), "sky texture: slow poll %.1f ms", poll_ms); Log(buf); }
        if (now - SkyAsync::requested < SkyAsync::Timeout) return;
        ++SkyAsync::timeouts;
        SkyAsync::pending.clear();
        SkyAsync::in_flight = false;
        bool gave_up = false;
        {
            std::lock_guard guard(loader_mutex);
            auto it = assets.find(path);
            if (it != assets.end()) {
                if (it->second.discard) assets.erase(it);
                else {
                    it->second.state = "queued";
                    if (it->second.tries >= 2) { it->second.no_async = true; gave_up = true; }
                    queue.push_front(path);
                }
            }
        }
        std::snprintf(buf, sizeof(buf), " not landed after %.0f s", SkyAsync::Timeout);
        Log("sky texture: async load of " + path + buf + (gave_up ? "; loading screens only from now on" : "; asking again"));
        if (SkyAsync::landed == 0 && SkyAsync::timeouts >= 3) {
            SkyAsync::disabled = true;
            SkyAsync::why = "no async load ever landed";
            SkyAsync::state = "off (none landed)";
            Log("sky textures: async loads switched off for this session (none landed); sky textures load under loading screens");
        }
    }

    void ServeOneLoad()
    {
        const double now = Now();
        const bool in_play = Context::cur.pawn;   // a player in the world: a hitch would show (else a loading screen)
        if (!SkyAsync::looked && !in_play) SkyAsync::Setup();   // its one object search (5-80 ms) where it cannot show
        if (!SkyAsync::pending.empty()) {
            if (now - SkyAsync::last_poll >= 0.05) { SkyAsync::last_poll = now; PollSky(now); }
            if (!SkyAsync::pending.empty() && in_play) return;   // no synchronous load while it streams (see SkyAsync)
        }
        std::string path, cls;
        bool sky = false, wanted = false, no_async = false;
        {
            std::lock_guard guard(loader_mutex);
            if (queue.empty()) return;
            path = queue.front();
            queue.pop_front();
            auto it = assets.find(path);
            if (it == assets.end() || it->second.state != "queued") return;   // released, or a stale duplicate
            Asset& a = it->second;
            sky = a.sky; wanted = a.wanted; no_async = a.no_async; cls = a.cls;
            if (sky && !SkyAsync::pending.empty()) { queue.push_back(path); return; }   // one sky texture at a time
            a.state = "loading";
        }
        if (sky) {
            // the engine's async loader where it works; else a loading screen; else, if a weather needs it now, a
            // synchronous load in play (a known freeze, logged)
            std::string err;
            const double t0 = Now();
            bool asked = false;
            if (!no_async && SkyAsync::Setup()) {
                try { asked = SkyAsync::Request(path, err); } catch (...) { err = "LoadAsset threw"; }
                if (!asked && err == "no world") {   // between worlds: ask once there is one, never synchronously
                    std::lock_guard guard(loader_mutex);
                    if (auto it = assets.find(path); it != assets.end()) it->second.state = "queued";
                    queue.push_back(path);
                    return;
                }
                if (!asked) {
                    SkyAsync::disabled = true;
                    SkyAsync::why = err;
                    SkyAsync::state = "off (request failed)";
                    Log("sky textures: async loads switched off for this session (" + err + ")");
                }
            } else err = no_async ? "its async loads never landed" : SkyAsync::why;
            if (asked) {
                SkyAsync::pending = path;
                SkyAsync::in_flight = true;
                SkyAsync::requested = now;
                SkyAsync::last_poll = now;
                {
                    std::lock_guard guard(loader_mutex);
                    if (auto it = assets.find(path); it != assets.end()) ++it->second.tries;
                }
                char buf[64];
                std::snprintf(buf, sizeof(buf), " (%.2f ms)", (Now() - t0) * 1000.0);
                Log("sky texture: async load asked for " + path + buf);
                return;
            }
            if (in_play && !wanted) {
                std::lock_guard guard(loader_mutex);
                if (auto it = assets.find(path); it != assets.end()) {
                    it->second.state = "queued";
                    if (!it->second.said_deferred) { it->second.said_deferred = true; Log("sky texture: " + path + " waits for a loading screen (" + err + ")"); }
                }
                queue.push_back(path);
                return;
            }
            if (in_play) Log("sky texture: known freeze: loading " + path + " synchronously in play, a weather needs it now (" + err + ")");
        }
        const double t = Now();
        std::string why;
        RC::Unreal::UObject* object = nullptr;
        try { object = LoadNow(path, cls, why); } catch (...) { why = "exception"; }
        if (object) object->SetRootSet();   // kept for the session: probe 1 saw unreferenced loads collected within a minute
        const double ms = (Now() - t) * 1000.0;
        {
            std::lock_guard guard(loader_mutex);
            auto& a = assets[path];
            a.object = object;
            a.state = object ? "ready" : "failed";
            a.done = Now();
        }
        char buf[64];
        std::snprintf(buf, sizeof(buf), " %.1f ms", ms);
        Log(std::string(object ? "loaded " : "load failed ") + path + buf + (object ? "" : " (" + why + ")"));
    }

    bool AssetFailed(const std::string& path)
    {
        std::lock_guard guard(loader_mutex);
        auto it = assets.find(path);
        return it != assets.end() && it->second.state == "failed";
    }

    // A new request (loader_mutex held). cls: the class the registry lookup names, or "" for one from where it lives.
    void Enqueue(const std::string& path, const std::string& cls, bool wanted)
    {
        Asset a;
        a.sky = path.find("/Lighting/SkyTexture/") != std::string::npos;
        a.cls = !cls.empty() ? cls
              : a.sky ? "Texture2D"
              : path.find("/Effect/") != std::string::npos ? "NiagaraSystem"
              : path.find("/Sound/") != std::string::npos ? "SQEXSEADSound"
              : path.find("/AnimCurve/") != std::string::npos ? "CurveFloat"
              : path.find("MaterialPack") != std::string::npos ? "EndMaterialPack" : "Object";
        a.asked = Now();
        a.wanted = wanted;
        assets.emplace(path, a);
        if (wanted) queue.push_front(path); else queue.push_back(path);   // what a weather waits for goes first
    }

    RC::Unreal::UObject* AssetReady(const std::string& path)
    {
        std::lock_guard guard(loader_mutex);
        auto it = assets.find(path);
        if (it == assets.end()) {
            // not asked for yet: queue it, so callers can name assets without a separate load call
            Enqueue(path, "", true);
            return nullptr;
        }
        Asset& a = it->second;
        if (!a.wanted) {
            // only prefetched so far, and now a weather waits for it: to the front of the queue
            a.wanted = true;
            if (a.state == "queued") {
                if (auto q = std::find(queue.begin(), queue.end(), path); q != queue.end()) queue.erase(q);
                queue.push_front(path);
            }
        }
        return a.state == "ready" ? a.object : nullptr;
    }

    // Asked for ahead of need (the director's sky textures): loaded when the loader gets to it, and a sky texture is
    // never loaded synchronously in play for a prefetch alone.
    void AssetPrefetch(const std::string& path)
    {
        std::lock_guard guard(loader_mutex);
        if (assets.find(path) == assets.end()) Enqueue(path, "", false);
    }

    // A prefetched asset that is not needed after all (sky textures of the other quality setting): let it go. Game
    // thread. The caller makes sure nothing of ours still uses it; anything of the game's that references it keeps it.
    void AssetRelease(const std::string& path)
    {
        std::lock_guard guard(loader_mutex);
        auto it = assets.find(path);
        if (it == assets.end()) return;
        Asset& a = it->second;
        if (a.state == "loading") { a.discard = true; return; }   // in flight: dropped when it lands (PollSky)
        if (a.state == "ready" && a.object) a.object->ClearRootSet();
        if (auto q = std::find(queue.begin(), queue.end(), path); q != queue.end()) queue.erase(q);
        assets.erase(it);
        Log("released " + path);
    }

    // ---- Safe point: a Blueprint ReceiveTick's ProcessEvent on the game thread ----
    uint32_t receive_tick = 0, modify_camera = 0, construct = 0;
    std::atomic<uint64_t> safe_points{0}, game_thread_calls{0}, pe_calls{0}, name_hits{0};
    double last_frame = 0;
    // The game's own start-up (logos, its boot loads, the first shaders) is left alone: nothing of ours runs until the
    // frames have come steadily for a while. The helper used to begin at the session's first frame: some fifty
    // synchronous loads, one a frame, the sky textures' async loads and (1.1.0) a walk of every object for the minimap,
    // all within 3 s of the start. On our own rig 8 launches in 181 stopped in those 3 s, three of them on 1.1.0 on
    // 2026-12-14, one with the game's "GameThread timed out waiting for RenderThread" fatal error; a player reported
    // 1.1.0 failing 4 to 6 launches in a row with "Fatal Error" before one worked (Nexus, 2026-12-14).
    // Over once 15 s have passed since the first frame and the last 2 s had no frame over 100 ms; at 90 s whatever.
    bool boot_over = false;
    double boot_first = -1, boot_steady_since = -1, boot_prev = -1;
    bool BootOver(double now)
    {
        if (boot_over) return true;
        if (boot_first < 0) { boot_first = boot_steady_since = boot_prev = now; Log("start-up: waiting for the game's own start-up to end"); return false; }
        if (now - boot_prev > 0.1) boot_steady_since = now;
        boot_prev = now;
        const double waited = now - boot_first;
        if ((waited >= 15.0 && now - boot_steady_since >= 2.0) || waited >= 90.0) {
            boot_over = true;
            char buf[96];
            std::snprintf(buf, sizeof(buf), "start-up: over after %.1f s; the helper begins", waited);
            Log(buf);
        }
        return boot_over;
    }
    void AtSafePoint(RC::Unreal::UObject* context)
    {
        thread_local bool busy = false;   // our own ProcessEvent calls re-enter the callback
        if (busy) return;
        const double now = Now();
        if (now - last_frame < 0.012) return;   // at most once per frame (~80 Hz guard)
        last_frame = now;
        busy = true;
        ++safe_points;
        if (!BootOver(now)) { busy = false; return; }
        try { ServeOneLoad(); } catch (...) {}
        try { Core::Frame(context); } catch (...) { Log("frame failed"); }
        try { DayNight::Frame(now); } catch (...) { Log("day/night failed"); }
        try { Slow s_("hud marks"); HudMarks::Tick(now, Core::world_context.Get(), DayNight::hour, Director::night_share, int(Director::cur), DayNight::settings.on); } catch (...) { Log("hud marks failed"); }
        busy = false;
    }

    // ---- Lua ----
    int LuaStatus(const RC::LuaMadeSimple::Lua& lua)
    {
        size_t ready = 0, waiting = 0, failed = 0;
        {
            std::lock_guard guard(loader_mutex);
            for (auto& [_, a] : assets) {
                if (a.state == "ready") ++ready; else if (a.state == "failed") ++failed; else ++waiting;
            }
        }
        const std::string s = std::string("WeatherNative ") + Version + "; game thread check: " + GameThread::how +
            "; process events " + std::to_string(pe_calls.load()) + ", name hits " + std::to_string(name_hits.load()) +
            ", on game thread " + std::to_string(game_thread_calls.load()) + "; safe points " + std::to_string(safe_points.load()) + "; assets ready " + std::to_string(ready) +
            ", waiting " + std::to_string(waiting) + ", failed " + std::to_string(failed) + "; " + SkyAsync::Line() + "; " + DayNight::Line();
        lua.set_string(s);
        return 1;
    }
    // WeatherNativeOnGameThread() -> true only on the game thread. UE4SS's ExecuteInGameThread callbacks run inside
    // whichever thread's ProcessEvent comes next, and in this game that is sometimes a worker (probe 2, 2026-12-11:
    // an actor spawn and a world-wind write from such a callback stalled, the second one freezing the game). Engine
    // work from Lua must check this first and re-queue itself if false.
    int LuaOnGameThread(const RC::LuaMadeSimple::Lua& lua)
    {
        lua.set_bool(GameThread::On());
        return 1;
    }

    int LuaLoad(const RC::LuaMadeSimple::Lua& lua)
    {
        if (lua.get_stack_size() < 2 || !lua.is_string()) { lua.set_string("failed"); return 1; }
        const std::string path(lua.get_string());
        const std::string cls(lua.is_string() ? lua.get_string() : "Object");
        std::lock_guard guard(loader_mutex);
        auto it = assets.find(path);
        if (it == assets.end()) {
            if (!GameThread::slot) { lua.set_string("failed"); return 1; }
            Enqueue(path, cls, true);
            lua.set_string("queued");
            return 1;
        }
        lua.set_string(it->second.state.c_str());
        return 1;
    }

    // ---- Lua: weather commands (queued; run at the next safe point) ----
    // WeatherNativeSet(channel, value, seconds)   channels: sun (scale), exposure (EV added), fog (scale), wet (0-1),
    //                                             flash_gain (0-1, the photosensitivity setting)
    // WeatherNativeSky(texture_path | "")         sky texture on every sky fog; "" = the level's own
    // WeatherNativeFx(key, system_path | "", fade) Niagara effect attached to the player; "" stops it
    // WeatherNativeSound(key, sound_path | "", volume, fade)   SEAD sound attached to the player; "" fades it out
    // WeatherNativeVolume(key, volume, seconds)
    // WeatherNativeWetPack(class_prefix, pack_path), WeatherNativeWetParty(on)
    // WeatherNativeStrike(curve_path, thunder_path, thunder_delay, gain)
    // WeatherNativeClear(seconds)                 everything back to the game's own, then exact restore
    // WeatherNativeCore()                         status line of the core
    Core::Cmd TakeArgs(const RC::LuaMadeSimple::Lua& lua, const char* op)
    {
        Core::Cmd c;
        c.op = op;
        while (lua.get_stack_size() > 0) {
            if (lua.is_string()) c.s.emplace_back(lua.get_string());
            else if (lua.is_number()) c.d.push_back(lua.get_number());
            else if (lua.is_bool()) c.d.push_back(lua.get_bool() ? 1.0 : 0.0);
            else { lua.discard_value(); }
        }
        return c;
    }
    int LuaSet(const RC::LuaMadeSimple::Lua& lua) { Core::Push(TakeArgs(lua, "set")); return 0; }
    int LuaSky(const RC::LuaMadeSimple::Lua& lua) { Core::Push(TakeArgs(lua, "sky")); return 0; }
    int LuaFx(const RC::LuaMadeSimple::Lua& lua) { Core::Push(TakeArgs(lua, "fx")); return 0; }
    int LuaSound(const RC::LuaMadeSimple::Lua& lua) { Core::Push(TakeArgs(lua, "sound")); return 0; }
    int LuaVolume(const RC::LuaMadeSimple::Lua& lua) { Core::Push(TakeArgs(lua, "volume")); return 0; }
    int LuaWetPack(const RC::LuaMadeSimple::Lua& lua) { Core::Push(TakeArgs(lua, "wetpack")); return 0; }
    int LuaWetParty(const RC::LuaMadeSimple::Lua& lua) { Core::Push(TakeArgs(lua, "wetparty")); return 0; }
    int LuaStrike(const RC::LuaMadeSimple::Lua& lua) { Core::Push(TakeArgs(lua, "strike")); return 0; }
    int LuaClear(const RC::LuaMadeSimple::Lua& lua) { Core::Push(TakeArgs(lua, "clear")); return 0; }
    int LuaScan(const RC::LuaMadeSimple::Lua& lua) { Core::Push(TakeArgs(lua, "scan")); return 0; }
    int LuaCore(const RC::LuaMadeSimple::Lua& lua) { lua.set_string(Core::Status()); return 1; }
    // The settings window's sideways keys (settings_menu.hpp):
    //   WeatherNativeMenuRow(row, name, current, value words...)   rows and current values counted from 1
    //   WeatherNativeMenuArm(on, rows, focus_row, window_address, list) on when the window opens, off when it closes;
    //                                                                list: a value list (only the cursor is placed)
    //   WeatherNativeMenuPoll() -> "focus=<row>;<row>=<value>;..."   changes made with left/right since the last poll
    int LuaMenuRow(const RC::LuaMadeSimple::Lua& lua)
    {
        const Core::Cmd c = TakeArgs(lua, "menu row");
        if (c.d.size() < 2 || c.s.empty()) return 0;
        SettingsMenu::SetRow(int(c.d[0]), c.s[0], int(c.d[1]), std::vector<std::string>(c.s.begin() + 1, c.s.end()));
        return 0;
    }
    int LuaMenuArm(const RC::LuaMadeSimple::Lua& lua)
    {
        const Core::Cmd c = TakeArgs(lua, "menu arm");
        SettingsMenu::Arm(!c.d.empty() && c.d[0] != 0, c.d.size() > 1 ? int(c.d[1]) : 0, c.d.size() > 2 ? int(c.d[2]) : 0,
                          c.d.size() > 3 ? uint64_t(c.d[3]) : 0, c.d.size() > 4 && c.d[4] != 0);
        return 0;
    }
    int LuaMenuPoll(const RC::LuaMadeSimple::Lua& lua) { lua.set_string(SettingsMenu::Poll().c_str()); return 1; }
    //   WeatherNativeMenuKey(text) -> the chord as understood ("Ctrl+Shift+W"), or "" (not understood; unchanged)
    //   WeatherNativeMenuWanted() -> true once for each press of the settings key since the last call
    int LuaMenuKey(const RC::LuaMadeSimple::Lua& lua)
    {
        const Core::Cmd c = TakeArgs(lua, "menu key");
        lua.set_string(SettingsMenu::SetKey(c.s.empty() ? std::string() : c.s[0]).c_str());
        return 1;
    }
    int LuaMenuWanted(const RC::LuaMadeSimple::Lua& lua) { lua.set_bool(SettingsMenu::TakeOpen()); return 1; }

    int LuaContext(const RC::LuaMadeSimple::Lua& lua) { lua.set_string((Context::Line() + " | " + Director::Line() + " | " + PlantTag::Status() + " | " + PlantWind::Status() + " | " + GroundWet::Status() + " | " + WetExtra::Status() + " | " + SkyExtras::Status() + " | " + VClouds::Status() + " | " + Townsfolk::Status() + " | " + WindChars::Status() + " | " + PhotoMode::Status() + " | " + SettingsMenu::Status()).c_str()); return 1; }
    int LuaSetting(const RC::LuaMadeSimple::Lua& lua) { Core::Push(TakeArgs(lua, "setting")); return 0; }

    class Mod : public RC::CppUserModBase
    {
    public:
        Mod()
        {
            ModName = STR("WeatherNative");
            ModVersion = STR("1.1.2");
            ModAuthors = STR("CaitGPT");
            ModDescription = STR("Weather: game-thread asset loads and per-frame weather work");
            wchar_t path[MAX_PATH]{};
            HMODULE self{};
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&Log), &self);
            GetModuleFileNameW(self, path, MAX_PATH);
            mod_dir = std::filesystem::path(path).parent_path().parent_path();   // ...\WeatherNative\dlls\main.dll
        }

        void on_unreal_init() override
        {
            Log(std::string("start: Weather Native ") + Version);
            PlantTag::Install();
            PlantWind::Install();
            GroundWet::Install();   // after PlantWind: it listens on the same View fill hook
            GameThread::Find(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
            Log("game thread check: " + GameThread::how);
            if (!GameThread::slot) { Log("no engine work this session"); return; }
            // FNAME_Find: no name is added. Junon Colosseum's two safe points: a Blueprint ReceiveTick and the camera
            // manager's BlueprintModifyCamera, both called once a frame on the game thread.
            receive_tick = RC::Unreal::FName(STR("ReceiveTick"), RC::Unreal::FNAME_Find).GetComparisonIndex();
            modify_camera = RC::Unreal::FName(STR("BlueprintModifyCamera"), RC::Unreal::FNAME_Find).GetComparisonIndex();
            construct = RC::Unreal::FName(STR("Construct"), RC::Unreal::FNAME_Find).GetComparisonIndex();   // a widget made: the hour mark's minimap
            Log("names: ReceiveTick " + std::to_string(receive_tick) + ", BlueprintModifyCamera " + std::to_string(modify_camera));
            RC::Unreal::Hook::RegisterProcessEventPreCallback([](RC::Unreal::UObject* context, RC::Unreal::UFunction* function, void*) {
                ++pe_calls;
                if (!function) return;
                // UObjectBase::NamePrivate's comparison index at +0x18 (UE 4.26 layout; as Junon Colosseum reads it).
                const uint32_t n = *reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(function) + 0x18);
                if (n != 0 && n == construct && context) { if (boot_over && GameThread::On()) { try { HudMarks::Constructed(context); } catch (...) {} } return; }
                if (n == 0 || (n != receive_tick && n != modify_camera)) return;
                ++name_hits;
                if (!GameThread::On()) return;
                ++game_thread_calls;
                if (n == modify_camera && context) Core::world_context.Set(context);   // the player's camera manager
                AtSafePoint(nullptr);
            });
            Log("safe point: ReceiveTick / BlueprintModifyCamera on the game thread");
        }

        void on_lua_start(StringViewType mod_name, RC::LuaMadeSimple::Lua& lua, RC::LuaMadeSimple::Lua&,
                          RC::LuaMadeSimple::Lua&, std::vector<RC::LuaMadeSimple::Lua*>&) override
        {
            if (mod_name != STR("Weather") && mod_name != STR("WeatherProbe")) return;   // WeatherProbe: dev only
            lua.register_function("WeatherNativeStatus", LuaStatus);
            lua.register_function("WeatherNativeLoad", LuaLoad);
            lua.register_function("WeatherNativeOnGameThread", LuaOnGameThread);
            lua.register_function("WeatherNativeSet", LuaSet);
            lua.register_function("WeatherNativeSky", LuaSky);
            lua.register_function("WeatherNativeFx", LuaFx);
            lua.register_function("WeatherNativeSound", LuaSound);
            lua.register_function("WeatherNativeVolume", LuaVolume);
            lua.register_function("WeatherNativeWetPack", LuaWetPack);
            lua.register_function("WeatherNativeWetParty", LuaWetParty);
            lua.register_function("WeatherNativeStrike", LuaStrike);
            lua.register_function("WeatherNativeClear", LuaClear);
            lua.register_function("WeatherNativeScan", LuaScan);
            lua.register_function("WeatherNativeCore", LuaCore);
            lua.register_function("WeatherNativeContext", LuaContext);
            lua.register_function("WeatherNativeSetting", LuaSetting);
            lua.register_function("WeatherNativeMenuRow", LuaMenuRow);
            lua.register_function("WeatherNativeMenuArm", LuaMenuArm);
            lua.register_function("WeatherNativeMenuPoll", LuaMenuPoll);
            lua.register_function("WeatherNativeMenuKey", LuaMenuKey);
            lua.register_function("WeatherNativeMenuWanted", LuaMenuWanted);
        }
    };
}

#define MOD_EXPORT __declspec(dllexport)
extern "C"
{
    MOD_EXPORT RC::CppUserModBase* start_mod() { return new WeatherNative::Mod(); }
    MOD_EXPORT void uninstall_mod(RC::CppUserModBase* mod) { delete mod; }
}

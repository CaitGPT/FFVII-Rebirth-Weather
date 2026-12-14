// Weather Native: plant tag for build E's wind bend.
//
// MassiveEnvironment draws the open-world grass, shrubs and trees from CPU arrays that each render resource R uploads
// once, in R::InitRHI on the render thread. We swap R's one vtable slot for InitRHI (no code bytes change), and before
// the original runs we find the plant primitives of that R by their colour textures' asset paths and write the plant
// tag into their control points (plant_tag_core.hpp). The original InitRHI then uploads the tagged arrays.
//
//   Path A (R+0x14 == 0): arrays in the render data RD = [R+0x58], RD+0x318 (4 x FResourceArray), textures RD+0x440.
//   Path B (R+0x14 != 0): 4 holders at R+0x6B0 filled by async reads (we run the game's own wait first, as the upload
//                         would), textures R+0x28.
//   (1.005 values; every offset is read from the code at start-up, see plant_tag_core.hpp.)
//
// Fail closed: if any pattern or check fails, nothing is hooked and WeatherNative.log says why. A resource whose data
// cannot be read or written, or a texture whose name cannot be read, stays untagged (still). The tagger runs under
// SEH; the original InitRHI always runs. Nothing is written to the log file from the render thread: lines are queued
// and a low-priority thread writes them.
//
// Off switch for A/B tests: a file named PlantTag.off in the WeatherNative mod folder (beside dlls\).
#pragma once
#include <Windows.h>
#include <Unreal/UObject.hpp>
#include <Unreal/UObjectArray.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "foliage_pak.hpp"
#include "plant_tag_core.hpp"

namespace WeatherNative
{
    void Log(const std::string& line);
}

namespace WeatherNative::PlantTag
{
    bool Install();
    std::string Status();

    namespace Detail
    {
        using InitRhiFn = void (*)(void* resource);
        using WaitFn = void (*)(void* holder);
        using GetDataFn = const void* (*)(const void* resourceArray);
        using GetSizeFn = uint32_t (*)(const void* resourceArray);

        inline Pure::Image image;
        inline Pure::Layout layout;
        inline InitRhiFn original = nullptr;
        inline std::atomic<bool> hooked{false};
        inline std::string state = "not installed";   // written only by Install, before `hooked`

        inline std::atomic<uint64_t> resources{0}, pathA{0}, pathB{0}, taggedResources{0}, cps{0}, taggedCps{0},
            prims{0}, plantPrims{0}, plantByKind[3]{}, skipped{0}, faults{0}, waits{0}, texPlant{0}, texStill{0}, texUnreadable{0};
        inline std::atomic<const char*> lastSkip{nullptr};

        // ---- log queue (render thread -> logger thread) ----
        inline SRWLOCK logLock = SRWLOCK_INIT;
        inline std::deque<std::string> logQueue;
        inline std::atomic<int> resourceLines{0}, textureLines{0}, skipLines{0};
        constexpr int kMaxResourceLines = 300, kMaxTextureLines = 1500, kMaxSkipLines = 100;
        inline void Queue(std::string line)
        {
            AcquireSRWLockExclusive(&logLock);
            try { if (logQueue.size() < 4000) logQueue.push_back(std::move(line)); } catch (...) {}
            ReleaseSRWLockExclusive(&logLock);
        }

        // ---- texture verdicts, per UTexture*, checked against the object's index and name (address reuse) ----
        struct TexEntry { int32_t index; uint64_t name; int8_t kind; };
        inline SRWLOCK cacheLock = SRWLOCK_INIT;
        inline std::unordered_map<const void*, TexEntry> cache;

        inline bool CacheGet(const void* tex, int32_t index, uint64_t name, int8_t& kind)
        {
            bool hit = false;
            AcquireSRWLockShared(&cacheLock);
            const auto it = cache.find(tex);
            if (it != cache.end() && it->second.index == index && it->second.name == name) { kind = it->second.kind; hit = true; }
            ReleaseSRWLockShared(&cacheLock);
            return hit;
        }
        inline void CachePut(const void* tex, int32_t index, uint64_t name, int8_t kind)
        {
            AcquireSRWLockExclusive(&cacheLock);
            try { cache[tex] = TexEntry{index, name, kind}; } catch (...) {}
            ReleaseSRWLockExclusive(&cacheLock);
        }

        // The texture's path through UE4SS (FName resolution of the object and its outers). Separate functions so the
        // SEH frame holds no C++ objects.
        __declspec(noinline) inline void PathOfImpl(const void* tex, std::wstring* out, bool* valid)
        {
            auto* obj = static_cast<RC::Unreal::UObject*>(const_cast<void*>(tex));
            RC::Unreal::FUObjectItem* item = obj->GetObjectItem();
            if (!item || item->GetUObject() != obj) return;   // not a live object
            obj->GetPathName(nullptr, *out);
            *valid = true;
        }
        inline int PathOf(const void* tex, std::wstring* out)   // 1 read, 0 not an object, -1 fault
        {
            bool valid = false;
            __try { PathOfImpl(tex, out, &valid); }
            __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
            return valid ? 1 : 0;
        }

        inline Pure::Kind KindOfTexture(const void* tex)
        {
            if (!tex) return Pure::NotPlant;
            // UObjectBase (UE 4.26): InternalIndex +0x0C, NamePrivate +0x18 (as dllmain.cpp reads it).
            int32_t index;
            uint64_t name;
            std::memcpy(&index, static_cast<const uint8_t*>(tex) + 0x0C, 4);
            std::memcpy(&name, static_cast<const uint8_t*>(tex) + 0x18, 8);
            int8_t kind;
            if (CacheGet(tex, index, name, kind)) return Pure::Kind(kind);
            std::wstring w;
            const int read = PathOf(tex, &w);
            std::string path;
            path.reserve(w.size());
            for (wchar_t c : w) path.push_back(c > 0 && c < 128 ? char(c) : '?');
            const Pure::Kind k = read == 1 ? Pure::ClassifyTexturePath(path) : Pure::NotPlant;
            CachePut(tex, index, name, int8_t(k));
            if (read != 1) ++texUnreadable;
            else if (k == Pure::NotPlant) ++texStill;
            else ++texPlant;
            if (textureLines.fetch_add(1) < kMaxTextureLines)
                Queue(std::string("plant tag: texture ") + (read == 1 ? Pure::KindName(k) : read == 0 ? "not an object" : "unreadable") +
                      " " + (read == 1 ? path : std::string("-")));
            return k;
        }

        // ---- reading one resource's arrays ----
        inline const char* View(const void* resourceArray, const uint8_t*& data, uint32_t& bytes)
        {
            if (!resourceArray) return "a resource array is missing";
            const auto* vt = *static_cast<void* const* const*>(resourceArray);
            if (!image.InImage(uint64_t(vt)) || !image.InExecutable(uint64_t(vt[1])) || !image.InExecutable(uint64_t(vt[2])))
                return "a resource array has no game vtable";
            data = static_cast<const uint8_t*>(reinterpret_cast<GetDataFn>(vt[1])(resourceArray));
            bytes = reinterpret_cast<GetSizeFn>(vt[2])(resourceArray);
            return nullptr;
        }

        inline bool Writable(const uint8_t* p, size_t bytes)
        {
            const uint8_t* end = p + bytes;
            while (p < end) {
                MEMORY_BASIC_INFORMATION mbi{};
                if (!VirtualQuery(p, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return false;
                if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
                if (!(mbi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) return false;
                p = static_cast<const uint8_t*>(mbi.BaseAddress) + mbi.RegionSize;
            }
            return true;
        }

        inline void Skip(const char* why)
        {
            ++skipped;
            lastSkip = why;
            if (skipLines.fetch_add(1) < kMaxSkipLines) Queue(std::string("plant tag: resource left still: ") + why);
        }

        __declspec(noinline) inline void TagResource(void* resource)
        {
            const Pure::Layout& g = layout;
            uint8_t* r = static_cast<uint8_t*>(resource);
            ++resources;
            const bool streaming = r[g.offStreaming] != 0;
            const void* arrays[4];
            const uint8_t* texList;
            if (!streaming) {
                const uint8_t* rd = *reinterpret_cast<uint8_t* const*>(r + g.offRenderData);
                if (!rd) return Skip("path A without render data");
                for (int i = 0; i < 4; ++i) arrays[i] = rd + g.offRdInstance + i * Pure::kResourceArrayStride;
                texList = rd + g.offRdTextures;
                ++pathA;
            } else {
                void* const* holders = reinterpret_cast<void* const*>(r + g.offHolders);
                for (int i = 0; i < 4; ++i) {
                    if (!holders[i]) return Skip("path B holder missing");
                    arrays[i] = holders[i];
                }
                // The upload would wait for a pending read here anyway; we do it first, with the game's own function.
                for (int i = 0; i < 4; ++i)
                    if (*reinterpret_cast<void* const*>(static_cast<uint8_t*>(holders[i]) + g.offHolderRequest)) {
                        reinterpret_cast<WaitFn>(const_cast<uint8_t*>(image.base) + g.wait)(holders[i]);
                        ++waits;
                    }
                texList = r + g.offTextures;
                ++pathB;
            }

            Pure::Arrays a;
            const uint8_t* cpData = nullptr;
            if (const char* bad = View(arrays[0], cpData, a.cpBytes)) return Skip(bad);
            if (const char* bad = View(arrays[1], a.prims, a.primBytes)) return Skip(bad);
            if (const char* bad = View(arrays[2], a.meshes, a.meshBytes)) return Skip(bad);
            if (const char* bad = View(arrays[3], a.mats, a.matBytes)) return Skip(bad);
            a.cps = const_cast<uint8_t*>(cpData);

            // TArray<UObject*>: data, num, max. A low bit set on the data pointer means mapped (relative) data.
            const void* const* tex = *reinterpret_cast<const void* const* const*>(texList);
            const int32_t num = *reinterpret_cast<const int32_t*>(texList + 8);
            const int32_t max = *reinterpret_cast<const int32_t*>(texList + 12);
            if (!tex || num <= 0 || num > max || (reinterpret_cast<uintptr_t>(tex) & 7)) return Skip("no plain texture list");
            a.textures = uint32_t(num);
            if (const char* bad = Pure::CheckArrays(a)) return Skip(bad);

            thread_local std::vector<int8_t> kinds, cls;
            kinds.assign(a.textures, int8_t(-2));   // -2 = not looked up yet
            Pure::Counts n;
            Pure::ClassifyPrimitives(a, [&](uint32_t i) {
                if (kinds[i] == -2) kinds[i] = int8_t(KindOfTexture(tex[i]));
                return Pure::Kind(kinds[i]);
            }, cls, n);
            n.cps = a.cpBytes / Pure::kCP;
            if (n.plantPrims) {
                if (!Writable(a.cps, a.cpBytes)) return Skip("control points are not writable");
                Pure::TagArrays(a, cls, n);
            }

            cps += n.cps;
            taggedCps += n.tagged;
            prims += n.prims;
            plantPrims += n.plantPrims;
            for (int k = 0; k < 3; ++k) plantByKind[k] += n.byKind[k];
            if (n.tagged) ++taggedResources;
            if (resourceLines.fetch_add(1) < kMaxResourceLines) {
                char line[256];
                std::snprintf(line, sizeof line,
                              "plant tag: resource path %c, control points %u, primitives %u, plant %u (grass %u, shrub %u, tree %u), tagged %u%s",
                              streaming ? 'B' : 'A', n.cps, n.prims, n.plantPrims, n.byKind[0], n.byKind[1], n.byKind[2], n.tagged,
                              n.badMesh ? ", some mesh indices out of range" : "");
                Queue(line);
            }
        }

        inline void TagGuarded(void* resource)
        {
            __try { TagResource(resource); }
            __except (EXCEPTION_EXECUTE_HANDLER) { ++faults; lastSkip = "fault while reading or tagging"; }
        }

        inline void HookedInitRhi(void* resource)
        {
            if (resource) TagGuarded(resource);
            original(resource);
        }

        inline std::string Hex(uint64_t v) { char b[24]; std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(v)); return b; }

        inline void LoggerLoop()
        {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            uint64_t lastResources = 0;
            auto lastSummary = std::chrono::steady_clock::now();
            for (;;) {
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                std::deque<std::string> lines;
                AcquireSRWLockExclusive(&logLock);
                lines.swap(logQueue);
                ReleaseSRWLockExclusive(&logLock);
                for (auto& l : lines) Log(l);
                const auto now = std::chrono::steady_clock::now();
                if (now - lastSummary > std::chrono::seconds(60) && resources.load() != lastResources) {
                    lastResources = resources.load();
                    lastSummary = now;
                    Log(Status());
                }
            }
        }

        inline std::filesystem::path ModFolder()
        {
            wchar_t path[MAX_PATH]{};
            HMODULE self{};
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&HookedInitRhi), &self);
            GetModuleFileNameW(self, path, MAX_PATH);
            return std::filesystem::path(path).parent_path().parent_path();   // ...\WeatherNative\dlls\main.dll
        }

        __declspec(noinline) inline void ResolveImpl(const char** fail, std::string* detail)
        {
            *fail = Pure::Resolve(image, layout, *detail);
        }
        inline const char* ResolveGuarded(std::string* detail)   // reads only our own module image
        {
            const char* fail = "fault while resolving";
            __try { ResolveImpl(&fail, detail); }
            __except (EXCEPTION_EXECUTE_HANDLER) { return "fault while resolving"; }
            return fail;
        }

        inline bool InstallOnce()
        {
            std::error_code ec;
            if (std::filesystem::exists(ModFolder() / "PlantTag.off", ec)) {
                state = "off (PlantTag.off)";
                Log("plant tag: off (PlantTag.off in the mod folder); nothing hooked");
                return false;
            }
            if (!FoliagePak::Installed()) {
                state = "off (no Weather Foliage pak)";
                Log("plant tag: the Weather Foliage pak is not installed; nothing hooked");
                return false;
            }
            image.base = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
            image.valueBase = reinterpret_cast<uint64_t>(image.base);
            std::string detail;
            const auto t0 = std::chrono::steady_clock::now();
            const char* fail = ResolveGuarded(&detail);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (fail) {
                state = std::string("not hooked: ") + fail;
                Log("plant tag: no hook, nothing will be tagged: " + std::string(fail) + "; " + detail);
                return false;
            }
            void** slot = reinterpret_cast<void**>(const_cast<uint8_t*>(image.base) + layout.initRhiSlot);
            void* const want = const_cast<uint8_t*>(image.base) + layout.initRhi;
            if (*slot != want) {
                state = "not hooked: the InitRHI slot was already changed";
                Log("plant tag: no hook: R's InitRHI vtable slot no longer holds InitRHI (another hook?)");
                return false;
            }
            original = reinterpret_cast<InitRhiFn>(want);
            DWORD old = 0, tmp = 0;
            if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) {
                state = "not hooked: VirtualProtect failed";
                Log("plant tag: no hook: VirtualProtect on the vtable slot failed, error " + std::to_string(GetLastError()));
                return false;
            }
            InterlockedExchangePointer(slot, reinterpret_cast<void*>(&HookedInitRhi));
            VirtualProtect(slot, sizeof(void*), old, &tmp);
            if (*slot != reinterpret_cast<void*>(&HookedInitRhi)) {
                state = "not hooked: the slot did not take the hook";
                Log("plant tag: no hook: the vtable slot did not keep the new value");
                return false;
            }
            state = "hooked";
            hooked = true;
            std::thread(LoggerLoop).detach();
            char buf[512];
            std::snprintf(buf, sizeof buf,
                          "plant tag: hooked R::InitRHI (function rva 0x%x, vtable slot rva 0x%x; resolved in %.0f ms). Offsets read from the code: "
                          "streaming flag R+0x%x, render data R+0x%x, RD arrays +0x%x, RD textures +0x%x, holders R+0x%x, R textures +0x%x, "
                          "holder request +0x%x; wait rva 0x%x, upload A 0x%x, upload B 0x%x",
                          layout.initRhi, layout.initRhiSlot, ms, layout.offStreaming, layout.offRenderData, layout.offRdInstance,
                          layout.offRdTextures, layout.offHolders, layout.offTextures, layout.offHolderRequest, layout.wait,
                          layout.uploadA, layout.uploadB);
            Log(buf);
            return true;
        }
    }

    // Once, from the mod's start-up (any thread; later calls return the first result). Hook before the first level
    // streams in: resources initialised earlier stay untagged.
    inline bool Install()
    {
        static std::mutex m;
        static bool done = false, result = false;
        std::lock_guard guard(m);
        if (done) return result;
        done = true;
        try { result = Detail::InstallOnce(); }
        catch (...) { result = false; Detail::state = "not hooked: exception"; Log("plant tag: no hook: exception during install"); }
        return result;
    }

    inline std::string Status()
    {
        using namespace Detail;
        const char* last = lastSkip.load();
        const std::string lastPart = last ? std::string(" (last: ") + last + ")" : std::string();
        char buf[640];
        std::snprintf(buf, sizeof buf,
                      "plant tag: %s; resources %llu (path A %llu, path B %llu), with plants %llu; control points tagged %llu of %llu; "
                      "plant primitives %llu of %llu (grass %llu, shrub %llu, tree %llu); textures plant %llu, still %llu, unreadable %llu; "
                      "left still %llu%s; faults %llu; read waits %llu",
                      hooked ? "hooked" : state.c_str(),
                      (unsigned long long)resources.load(), (unsigned long long)pathA.load(), (unsigned long long)pathB.load(),
                      (unsigned long long)taggedResources.load(), (unsigned long long)taggedCps.load(), (unsigned long long)cps.load(),
                      (unsigned long long)plantPrims.load(), (unsigned long long)prims.load(), (unsigned long long)plantByKind[0].load(),
                      (unsigned long long)plantByKind[1].load(), (unsigned long long)plantByKind[2].load(), (unsigned long long)texPlant.load(),
                      (unsigned long long)texStill.load(), (unsigned long long)texUnreadable.load(), (unsigned long long)skipped.load(),
                      lastPart.c_str(), (unsigned long long)faults.load(),
                      (unsigned long long)waits.load());
        return buf;
    }
}

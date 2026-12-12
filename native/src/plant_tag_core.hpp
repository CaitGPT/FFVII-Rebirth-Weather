// Weather Native: plant tag, the part that needs no UE4SS (tested offline by foliage-test tools\planttag_test.py).
//
// Build E's mesh shaders bend a MassiveEnvironment instance only when its control point carries this tag AND the View
// wind slot holds the magic. The tag lives in the lowest 8 bits of the four quaternion floats (at most 255 ulp, no
// position change) and is a keyed hash of the rest of the record xor a 2-bit size class:
//
//   control point = u32 EncodedContext, float Position[3], float Quaternion[4]          (32 bytes)
//   h  = TagHash(q[0..3] & 0xFFFFFF00, position bits)
//   q[i].low8 = byte i of (h ^ sizeClass)                     check: d = payload ^ h; tagged iff d < 4, class = d
//
// Bit-exact with foliage-test tools\tagref.py and the shader built by tools\bend.py. Re-tagging gives the same bytes:
// the hash never reads the bits it writes.
//
// Everything about the game is resolved by byte pattern (each must match exactly once in .text) and every offset is
// read from the matched instruction bytes; no build addresses. Functions are found from the module's own exception
// directory (.pdata), so the same code runs on the live module and on an exe file mapped offline.
#pragma once
#include <Windows.h>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "scan.hpp"

namespace WeatherNative::PlantTag::Pure
{
    // ---------------------------------------------------------------- tag (shared with the shader)
    constexpr uint32_t kKey = 0x9E1A57C3u, kM1 = 0x9E3779B1u, kM2 = 0x85EBCA6Bu;

    inline uint32_t Mix(uint32_t h, uint32_t w)
    {
        h ^= w;
        h *= kM1;
        return h ^ (h >> 16);
    }

    // q: four quaternion bit patterns (low bytes ignored), p: three position bit patterns.
    inline uint32_t TagHash(const uint32_t q[4], const uint32_t p[3])
    {
        uint32_t h = kKey;
        for (int i = 0; i < 4; ++i) h = Mix(h, q[i] & 0xFFFFFF00u);
        for (int i = 0; i < 3; ++i) h = Mix(h, p[i]);
        h ^= h >> 13;
        h *= kM2;
        return h ^ (h >> 16);
    }

    // Writes the tag for size class 0..3 into a 32-byte control point. Only the quaternion low bytes change.
    inline void TagControlPoint(uint8_t* cp, uint32_t sizeClass)
    {
        uint32_t w[8];
        std::memcpy(w, cp, 32);
        const uint32_t payload = TagHash(w + 4, w + 1) ^ (sizeClass & 3u);
        for (int i = 0; i < 4; ++i) w[4 + i] = (w[4 + i] & 0xFFFFFF00u) | ((payload >> (8 * i)) & 0xFFu);
        std::memcpy(cp + 16, w + 4, 16);
    }

    // The shader's test: the size class if the record is tagged, else -1.
    inline int CheckControlPoint(const uint8_t* cp)
    {
        uint32_t w[8];
        std::memcpy(w, cp, 32);
        const uint32_t payload = (w[4] & 0xFFu) | (w[5] & 0xFFu) << 8 | (w[6] & 0xFFu) << 16 | (w[7] & 0xFFu) << 24;
        const uint32_t d = payload ^ TagHash(w + 4, w + 1);
        return d < 4 ? int(d) : -1;
    }

    // ---------------------------------------------------------------- classification by texture path
    // A primitive is a plant only if EVERY mesh's colour texture classifies as a plant; the larger kind wins (trunk +
    // branch = tree). Rules work on the asset name (last path segment), never on loose words anywhere in the path:
    // the 1.005 file list has ground, rock, cliff, terrain and tile textures with "Grass" or "Leaf" in their names
    // (T_Ground_Grass_*, T_Rock_Grass_*, T_Tile_GrassySoil_*, T_Trn_2600_GravelGrassHill_*, T_Tile_DeadLeafForest_*).
    enum Kind : int8_t { NotPlant = -1, Grass = 0, Shrub = 1, Tree = 2 };

    inline bool StartsWith(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }
    inline bool ContainsNoCase(std::string_view s, std::string_view w)
    {
        if (w.size() > s.size()) return false;
        for (size_t i = 0; i + w.size() <= s.size(); ++i) {
            size_t k = 0;
            while (k < w.size()) {
                char a = s[i + k], b = w[k];
                if (a >= 'A' && a <= 'Z') a = char(a - 'A' + 'a');
                if (b >= 'A' && b <= 'Z') b = char(b - 'A' + 'a');
                if (a != b) break;
                ++k;
            }
            if (k == w.size()) return true;
        }
        return false;
    }

    // Still things that share plant names or folders: tree roots and wood chips (ground), wall ivy (T_WallCover_,
    // T_Grass_Wall_*, T_Grass_Ivy*), lotus (water), coral (under water), epiphytes (grow on walls and trunks), cacti
    // (rigid), decals (flat).
    constexpr std::string_view kNeverPrefix[] = {"T_Tree_Root_", "T_Tree_WoodChips_", "T_WallCover_", "T_Flower_Lotus"};
    constexpr std::string_view kNeverWord[] = {"Wall", "Ivy", "Coral", "Epiphytic", "Cactus", "Decal"};
    struct PrefixRule { std::string_view prefix; Kind kind; };
    constexpr PrefixRule kPrefix[] = {
        {"T_GroundCover_", Grass}, {"T_Grass_", Grass},
        {"T_Plant_", Shrub}, {"T_Shrub_", Shrub}, {"T_Bush", Shrub},   // T_Bush_*, T_BushBranche_*, T_BushLeaf_*
        {"T_Tree_", Tree},
    };

    // path: an object or package path, e.g. /Game/Environment/Plant/Texture/T_Shrub_Cedar_Branch_C.T_Shrub_Cedar_Branch_C
    inline Kind ClassifyTexturePath(std::string_view path)
    {
        constexpr std::string_view env = "/Game/Environment/", plantFolder = "/Game/Environment/Plant/";
        if (!StartsWith(path, env)) return NotPlant;
        const size_t dot = path.find('.');
        const std::string_view package = path.substr(0, dot);
        const size_t slash = package.rfind('/');
        const std::string_view name = package.substr(slash + 1);
        for (auto p : kNeverPrefix) if (StartsWith(name, p)) return NotPlant;
        for (auto w : kNeverWord) if (ContainsNoCase(name, w)) return NotPlant;
        for (auto& r : kPrefix) if (StartsWith(name, r.prefix)) return r.kind;
        // The plan's loose words, only inside the Plant folder (which holds only plants in 1.005).
        if (StartsWith(package, plantFolder)) {
            if (name.find("Grass") != std::string_view::npos) return Grass;
            if (name.find("Bush") != std::string_view::npos || name.find("Foliage") != std::string_view::npos ||
                name.find("Leaf") != std::string_view::npos) return Shrub;
        }
        return NotPlant;
    }

    inline const char* KindName(int k) { return k == Grass ? "grass" : k == Shrub ? "shrub" : k == Tree ? "tree" : "still"; }

    // Size class 0..3 (bend gain and frequency in the shader): the texture family, refined by the primitive's height
    // (AABBMax.z in local cm).
    inline uint32_t SizeClass(Kind kind, float heightCm)
    {
        if (kind == Grass) return 0;
        if (kind == Shrub) return heightCm < 250.f ? 1 : 2;
        return heightCm < 1200.f ? 2 : 3;
    }

    // ---------------------------------------------------------------- the four CPU arrays of one render resource
    // Strides (cooked layout, version 0x33, checked against 1.005 .ubulk data and the upload code: 0x20, 0x90).
    constexpr uint32_t kCP = 32, kPrim = 144, kMesh = 112, kMat = 112;
    // PrimitiveInfo: u32 MeshBegin +0, u32 MeshEnd +4 (inclusive), float AABBMax.z +136.
    // MeshInfo: u32 MaterialIndex +0. MaterialInfo: u32 ColorTextureIndex +0 (into the resource's texture list).
    struct Arrays
    {
        uint8_t* cps = nullptr; uint32_t cpBytes = 0;
        const uint8_t* prims = nullptr; uint32_t primBytes = 0;
        const uint8_t* meshes = nullptr; uint32_t meshBytes = 0;
        const uint8_t* mats = nullptr; uint32_t matBytes = 0;
        uint32_t textures = 0;   // entries in the texture list
    };

    struct Counts
    {
        uint32_t cps = 0, prims = 0, plantPrims = 0, tagged = 0;
        uint32_t byKind[3] = {};   // plant primitives by kind
        uint32_t badMesh = 0;      // primitives with a mesh/material/texture index out of range
    };

    inline const char* CheckArrays(const Arrays& a)
    {
        if (!a.cps || !a.prims || !a.meshes || !a.mats) return "an array has no data";
        if (a.cpBytes % kCP || a.primBytes % kPrim || a.meshBytes % kMesh || a.matBytes % kMat) return "an array size is not a whole number of records";
        if (!a.cpBytes || !a.primBytes || !a.meshBytes || !a.matBytes) return "an array is empty";
        if (a.primBytes / kPrim > (1u << 20) || a.textures > (1u << 16)) return "implausible counts";
        return nullptr;
    }

    // Per primitive: -1 (still) or the size class. kindOfTexture(index) -> Kind for the resource's texture list entry.
    template <class KindOf>
    void ClassifyPrimitives(const Arrays& a, KindOf&& kindOfTexture, std::vector<int8_t>& cls, Counts& n)
    {
        const uint32_t nPrim = a.primBytes / kPrim, nMesh = a.meshBytes / kMesh, nMat = a.matBytes / kMat;
        cls.assign(nPrim, -1);
        n.prims = nPrim;
        for (uint32_t i = 0; i < nPrim; ++i) {
            const uint8_t* pr = a.prims + size_t(i) * kPrim;
            uint32_t mb, me;
            std::memcpy(&mb, pr, 4);
            std::memcpy(&me, pr + 4, 4);
            if (mb > me || me >= nMesh) { ++n.badMesh; continue; }
            Kind kind = NotPlant;
            bool all = true;
            for (uint32_t m = mb; m <= me; ++m) {
                uint32_t mi, ti;
                std::memcpy(&mi, a.meshes + size_t(m) * kMesh, 4);
                if (mi >= nMat) { all = false; ++n.badMesh; break; }
                std::memcpy(&ti, a.mats + size_t(mi) * kMat, 4);
                if (ti >= a.textures) { all = false; break; }   // includes the engine's "no texture" indices
                const Kind k = kindOfTexture(ti);
                if (k == NotPlant) { all = false; break; }
                if (k > kind) kind = k;
            }
            if (!all || kind == NotPlant) continue;
            float zMax;
            std::memcpy(&zMax, pr + 136, 4);
            if (!(zMax > -1e7f && zMax < 1e7f)) continue;   // NaN or absurd bounds: leave it still
            cls[i] = int8_t(SizeClass(kind, zMax));
            ++n.plantPrims;
            ++n.byKind[kind];
        }
    }

    // EncodedContext low 30 bits = primitive index within this resource.
    inline void TagArrays(const Arrays& a, const std::vector<int8_t>& cls, Counts& n)
    {
        const uint32_t nCP = a.cpBytes / kCP;
        n.cps = nCP;
        for (uint32_t c = 0; c < nCP; ++c) {
            uint8_t* cp = a.cps + size_t(c) * kCP;
            uint32_t ec;
            std::memcpy(&ec, cp, 4);
            const uint32_t prim = ec & 0x3FFFFFFFu;
            if (prim < cls.size() && cls[prim] >= 0) {
                TagControlPoint(cp, uint32_t(cls[prim]));
                ++n.tagged;
            }
        }
    }

    // ---------------------------------------------------------------- module image (live or mapped offline)
    struct Image
    {
        const uint8_t* base = nullptr;   // where the image is mapped
        uint64_t valueBase = 0;          // what absolute pointers inside it are relative to (live: == base; file mapped
                                         // offline without relocations: the header's ImageBase)
        const IMAGE_NT_HEADERS64* nt() const
        {
            return reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
        }
        const IMAGE_SECTION_HEADER* Section(const char* name) const
        {
            const auto* s = IMAGE_FIRST_SECTION(nt());
            for (unsigned i = 0; i < nt()->FileHeader.NumberOfSections; ++i, ++s)
                if (std::strncmp(reinterpret_cast<const char*>(s->Name), name, 8) == 0) return s;
            return nullptr;
        }
        bool InExecutable(uint64_t value) const   // an absolute pointer value -> inside an executable section?
        {
            if (value < valueBase) return false;
            const uint64_t rva = value - valueBase;
            const auto* s = IMAGE_FIRST_SECTION(nt());
            for (unsigned i = 0; i < nt()->FileHeader.NumberOfSections; ++i, ++s)
                if ((s->Characteristics & IMAGE_SCN_MEM_EXECUTE) && rva >= s->VirtualAddress && rva < s->VirtualAddress + s->Misc.VirtualSize) return true;
            return false;
        }
        bool InImage(uint64_t value) const { return value >= valueBase && value - valueBase < nt()->OptionalHeader.SizeOfImage; }
    };

    inline int32_t Rd32(const uint8_t* a) { int32_t v; std::memcpy(&v, a, 4); return v; }
    // The RVA a rel32 field (at RVA `field`) points to.
    inline uint32_t Rel32(const Image& im, uint32_t field) { return uint32_t(int64_t(field) + 4 + Rd32(im.base + field)); }

    // Start (and end) of the function holding `rva`, from the exception directory, following chained unwind info to
    // the primary entry (a hit can sit in a split-off cold part). 0 if none.
    inline uint32_t FunctionStart(const Image& im, uint32_t rva, uint32_t* end = nullptr)
    {
        const auto& dir = im.nt()->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
        const auto* rf = reinterpret_cast<const RUNTIME_FUNCTION*>(im.base + dir.VirtualAddress);
        size_t lo = 0, hi = dir.Size / sizeof(RUNTIME_FUNCTION);
        const RUNTIME_FUNCTION* f = nullptr;
        while (lo < hi) {
            const size_t mid = (lo + hi) / 2;
            if (rf[mid].EndAddress <= rva) lo = mid + 1;
            else if (rf[mid].BeginAddress > rva) hi = mid;
            else { f = &rf[mid]; break; }
        }
        for (int guard = 0; f && guard < 16; ++guard) {
            const uint8_t* ui = im.base + f->UnwindData;
            if (!((ui[0] >> 3) & UNW_FLAG_CHAININFO)) {
                if (end) *end = f->EndAddress;
                return f->BeginAddress;
            }
            const uint8_t codes = ui[2];
            f = reinterpret_cast<const RUNTIME_FUNCTION*>(ui + 4 + ((codes + 1) & ~1) * 2);
        }
        return 0;
    }

    // ---------------------------------------------------------------- patterns (1.005 Epic and Steam: one hit each)
    // 1 InitRHI (R's vfunc 3): cmp byte [rcx+14h],0 ... je (path A). Hit at function + 0x18.
    constexpr const char* kPatInitRhi = "80 79 14 00 48 8D 99 ?? ?? 00 00 48 8B F9 48 8D 91 ?? ?? 00 00 48 8B CB 0F 84";
    // 2 Same function, the path split: cmp byte [rdi+flag],0; lea rcx,[rdi+..]; lea rbx,[rdi+dst]; je pathA;
    //   ...; lea rdx,[rdi+holders]; mov rcx,rbx; call uploadB.
    constexpr const char* kPatSplit =
        "80 7F 14 00 48 8D 8F ?? ?? 00 00 48 8D 9F ?? ?? 00 00 0F 84 ?? ?? ?? ?? "
        "48 8D 97 ?? ?? 00 00 E8 ?? ?? ?? ?? 48 8D 97 ?? ?? 00 00 48 8B CB E8";
    // 3 Holder wait: WaitCompletion(0.0f) on holder+50h's request, delete it, holder+50h = 0.
    constexpr const char* kPatWait =
        "48 8B D9 48 8B 49 50 48 85 C9 74 ?? 48 8B 01 C5 F0 57 C9 FF 50 10 "
        "48 8B 4B 50 48 85 C9 74 ?? 48 8B 01 BA 01 00 00 00 FF 10 48 C7 43 50 00 00 00 00";
    // 4 R::Serialize (version 0x33), streaming branch: bulk data, then the texture list (TArray<UObject*>) and a
    //   second object list, both through the same list serializer.
    constexpr const char* kPatSerialize =
        "48 8D 8B ?? ?? 00 00 48 8B 7D 58 48 8B D6 4C 8B C7 E8 ?? ?? ?? ?? "
        "48 8D 53 ?? 48 8B CE E8 ?? ?? ?? ?? 48 8D 53 ?? 48 8B CE E8";
    // 5 Render-data serializer (path A data): texture list and second list through the same list serializer, then
    //   ... the four instance arrays (RD + 0x318 in 1.005, cross-checked against path A's upload argument).
    constexpr const char* kPatRenderData =
        "48 8B FA 48 8B D9 48 8B D1 48 8B CF E8 ?? ?? ?? ?? 48 8D 93 ?? ?? 00 00 48 8B CF E8 ?? ?? ?? ?? "
        "48 8D 93 ?? ?? 00 00 48 8B CF E8 ?? ?? ?? ?? 48 8D 4B ?? 48 8B D7 E8 ?? ?? ?? ?? 48 8D 4B ?? 48 8B D7 E8 ?? ?? ?? ?? "
        "48 8D 8B ?? ?? 00 00 48 8B D7 E8 ?? ?? ?? ?? 48 8D 8B ?? ?? 00 00 48 8B D7 E8";

    struct Layout
    {
        uint32_t initRhi = 0;          // RVA of R::InitRHI
        uint32_t initRhiSlot = 0;      // RVA of the one .rdata qword that holds it (R's vtable, slot 3)
        uint32_t wait = 0;             // RVA of the holder wait
        uint32_t uploadA = 0, uploadB = 0, listSerializer = 0;   // for the log only
        uint32_t offStreaming = 0;     // R + 0x14 (u8): 0 = path A (arrays in the render data), else path B (holders)
        uint32_t offRenderData = 0;    // R + 0x58 -> RD
        uint32_t offRdInstance = 0;    // RD + 0x318 -> 4 x FResourceArray (0x20 each)
        uint32_t offRdTextures = 0;    // RD + 0x440 -> TArray<UObject*> (path A texture list)
        uint32_t offHolders = 0;       // R + 0x6B0 -> 4 holder pointers
        uint32_t offTextures = 0;      // R + 0x28 -> TArray<UObject*> (path B texture list)
        uint32_t offHolderRequest = 0; // holder + 0x50 -> async read request (null once complete)
    };
    constexpr uint32_t kResourceArrayStride = 0x20;   // path A: ControlPoints, PrimitiveInfos, MeshInfos, MaterialInfos

    // Fills `out` or returns why not (nullptr = resolved). Reads only the image.
    inline const char* Resolve(const Image& im, Layout& out, std::string& detail)
    {
        Layout g{};
        const uintptr_t b = reinterpret_cast<uintptr_t>(im.base);
        int c1 = 0, c2 = 0, c3 = 0, c4 = 0, c5 = 0;
        const uint32_t h1 = uint32_t(Scan::UniqueInText(b, kPatInitRhi, &c1));
        const uint32_t h2 = uint32_t(Scan::UniqueInText(b, kPatSplit, &c2));
        const uint32_t h3 = uint32_t(Scan::UniqueInText(b, kPatWait, &c3));
        const uint32_t h4 = uint32_t(Scan::UniqueInText(b, kPatSerialize, &c4));
        const uint32_t h5 = uint32_t(Scan::UniqueInText(b, kPatRenderData, &c5));
        detail = "pattern matches: InitRHI " + std::to_string(c1) + ", split " + std::to_string(c2) + ", wait " +
                 std::to_string(c3) + ", serialize " + std::to_string(c4) + ", render data " + std::to_string(c5) + " (2 = more than one)";
        if (!h1 || !h2 || !h3 || !h4 || !h5) return "a pattern did not match exactly once";
        const uint8_t* p1 = im.base + h1;
        const uint8_t* p2 = im.base + h2;
        const uint8_t* p3 = im.base + h3;
        const uint8_t* p4 = im.base + h4;
        const uint8_t* p5 = im.base + h5;

        g.initRhi = FunctionStart(im, h1);
        if (!g.initRhi || FunctionStart(im, h2) != g.initRhi) return "the InitRHI patterns are not in one function";
        if (p1[2] != p2[2]) return "the two InitRHI patterns read different flag offsets";
        g.offStreaming = p2[2];                           // cmp byte ptr [rdi+14h], 0
        const uint32_t cold = Rel32(im, h2 + 20);         // je -> path A
        g.offHolders = uint32_t(Rd32(p2 + 39));           // lea rdx, [rdi+6B0h]
        g.uploadB = Rel32(im, h2 + 47);                   // mov rcx, rbx; call uploadB
        // Path A at the je target: mov rdx,[rdi+58h]; add rdx,48h; call; mov rdx,[rdi+58h]; mov rcx,rbx;
        // add rdx,318h; call uploadA.
        const uint8_t* a = im.base + cold;
        static const uint8_t movRdx[] = {0x48, 0x8B, 0x57};
        if (std::memcmp(a, movRdx, 3) != 0 || a[4] != 0x48 || a[5] != 0x83 || a[6] != 0xC2 || a[8] != 0xE8 ||
            std::memcmp(a + 13, movRdx, 3) != 0 || a[16] != a[3] || a[17] != 0x48 || a[18] != 0x8B || a[19] != 0xCB ||
            a[20] != 0x48 || a[21] != 0x81 || a[22] != 0xC2 || a[27] != 0xE8)
            return "path A code at the split's jump target is not as expected";
        g.offRenderData = a[3];
        g.offRdInstance = uint32_t(Rd32(a + 23));
        g.uploadA = Rel32(im, cold + 28);

        uint32_t waitEnd = 0;
        g.wait = FunctionStart(im, h3, &waitEnd);
        if (!g.wait || h3 - g.wait > 0x20 || waitEnd - g.wait > 0x80) return "the holder wait is not the small function expected";
        g.offHolderRequest = p3[6];                       // mov rcx, [rcx+50h]

        g.offTextures = p4[25];                           // lea rdx, [rbx+28h]
        g.listSerializer = Rel32(im, h4 + 30);
        if (Rel32(im, h4 + 42) != g.listSerializer) return "R::Serialize's two lists use different serializers";
        // Render data: the same list serializer twice, then the instance arrays at the offset path A uploads.
        if (Rel32(im, h5 + 28) != g.listSerializer || Rel32(im, h5 + 43) != g.listSerializer)
            return "the render-data texture list does not use R's list serializer";
        g.offRdTextures = uint32_t(Rd32(p5 + 20));
        if (uint32_t(Rd32(p5 + 89)) != g.offRdInstance) return "render-data instance offset differs from path A's upload argument";

        const uint32_t offs[] = {g.offStreaming, g.offRenderData, g.offRdInstance, g.offRdTextures, g.offHolders, g.offTextures, g.offHolderRequest};
        for (uint32_t o : offs)
            if (o == 0 || o > 0x2000) return "an offset read from the code is implausible";

        // The one .rdata qword holding InitRHI: R's vtable slot. Its neighbours must be code too.
        const auto* rdata = im.Section(".rdata");
        if (!rdata) return "no .rdata section";
        const uint64_t want = im.valueBase + g.initRhi;
        int found = 0;
        for (uint32_t k = 0; k + 8 <= rdata->Misc.VirtualSize; k += 8) {
            uint64_t v;
            std::memcpy(&v, im.base + rdata->VirtualAddress + k, 8);
            if (v == want) { ++found; g.initRhiSlot = rdata->VirtualAddress + k; }
        }
        if (found != 1) { detail += "; InitRHI in .rdata " + std::to_string(found) + " times"; return "InitRHI is not in exactly one vtable slot"; }
        for (int k = -3; k <= 3; ++k) {
            uint64_t v;
            std::memcpy(&v, im.base + g.initRhiSlot + 8 * k, 8);
            if (!im.InExecutable(v)) return "the vtable around InitRHI does not hold code pointers";
        }
        out = g;
        return nullptr;
    }
}

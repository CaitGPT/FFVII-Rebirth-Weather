// Offline check: map game exes from disk (sections at their RVAs, no relocations) and run the helper's own pure
// resolvers on them: the loader thread slot (game_thread.hpp), the plant tag (plant_tag_core.hpp) and the View fill
// (plant_wind.hpp). Reads files only; no game process.
// usage: offline_resolve.exe <label>=<path to ff7rebirth_.exe> [...]     exit 1 if anything fails to resolve.
#include <Windows.h>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

#include "../src/game_thread.hpp"
#include "../src/plant_wind.hpp"

namespace WeatherNative { void Log(const std::string&) {} }

using namespace WeatherNative;

static std::vector<uint8_t> MapImage(const char* path, uint64_t& imageBase)
{
    std::ifstream f(path, std::ios::binary);
    std::vector<uint8_t> file((std::istreambuf_iterator<char>(f)), {});
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(file.data());
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(file.data() + dos->e_lfanew);
    std::vector<uint8_t> img(nt->OptionalHeader.SizeOfImage);
    memcpy(img.data(), file.data(), nt->OptionalHeader.SizeOfHeaders);
    const auto* s = IMAGE_FIRST_SECTION(nt);
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++s)
        memcpy(img.data() + s->VirtualAddress, file.data() + s->PointerToRawData, min(s->SizeOfRawData, s->Misc.VirtualSize));
    imageBase = nt->OptionalHeader.ImageBase;
    return img;
}

int main(int argc, char** argv)
{
    int bad = 0;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        const auto eq = arg.find('=');
        const std::string label = arg.substr(0, eq), path = arg.substr(eq + 1);
        uint64_t ib = 0;
        std::vector<uint8_t> img = MapImage(path.c_str(), ib);
        const uintptr_t base = reinterpret_cast<uintptr_t>(img.data());

        GameThread::slot = nullptr;
        GameThread::Find(base);
        printf("%-6s game thread: %s", label.c_str(), GameThread::how.c_str());
        if (GameThread::slot) printf(" (slot rva %#llx)", (unsigned long long)(reinterpret_cast<uintptr_t>(GameThread::slot) - base));
        printf("\n");
        bad += GameThread::slot == nullptr;

        PlantTag::Pure::Image im{img.data(), ib};
        PlantTag::Pure::Layout t{};
        std::string detail;
        const char* why = PlantTag::Pure::Resolve(im, t, detail);
        printf("%-6s plant tag: %s; %s\n", label.c_str(), why ? why : "resolved", detail.c_str());
        if (!why)
            printf("       InitRHI %#x slot %#x wait %#x; R+%#x flag, R+%#x RD, RD+%#x inst, RD+%#x tex, R+%#x holders, R+%#x tex, holder+%#x req\n",
                   t.initRhi, t.initRhiSlot, t.wait, t.offStreaming, t.offRenderData, t.offRdInstance, t.offRdTextures,
                   t.offHolders, t.offTextures, t.offHolderRequest);
        bad += why != nullptr;

        PlantWind::Pure::Layout w{};
        why = PlantWind::Pure::Resolve(im, w, detail);
        printf("%-6s plant wind: %s; %s (fill %#x)\n", label.c_str(), why ? why : "resolved", detail.c_str(), w.fill);
        bad += why != nullptr;
    }
    printf(bad ? "%d failed\n" : "all resolved\n", bad);
    return bad ? 1 : 0;
}

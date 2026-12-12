// Weather Native: find code in the running game by a byte pattern ("48 8B 05 ?? ?? ?? ??", ?? = any byte).
// Same scan as Materia Loadouts' loader flush and Junon Colosseum's foyer helper.
#pragma once
#include <Windows.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace WeatherNative::Scan
{
    inline std::vector<int> Parse(const char* pattern)
    {
        std::vector<int> want;
        for (const char* p = pattern; *p;) {
            if (*p == ' ') { ++p; continue; }
            if (*p == '?') { want.push_back(-1); while (*p == '?') ++p; continue; }
            want.push_back(int(strtoul(p, nullptr, 16)));
            while (*p && *p != ' ') ++p;
        }
        return want;
    }

    // The one place in .text where the pattern matches (an RVA), or 0 for none; `count` says how many matched (0, 1 or 2
    // for "more than one").
    inline uintptr_t UniqueInText(uintptr_t base, const char* pattern, int* count = nullptr)
    {
        if (count) *count = 0;
        const std::vector<int> want = Parse(pattern);
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        const auto* section = IMAGE_FIRST_SECTION(nt);
        for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
            if (memcmp(section->Name, ".text", 5) != 0) continue;
            const uint8_t* start = reinterpret_cast<const uint8_t*>(base) + section->VirtualAddress;
            const size_t size = section->Misc.VirtualSize;
            if (want.empty() || want[0] < 0 || want.size() > size) return 0;
            const uint8_t* last = start + size - want.size();
            uintptr_t found = 0;
            int n = 0;
            for (const uint8_t* p = start; p <= last; ++p) {
                p = static_cast<const uint8_t*>(memchr(p, want[0], size_t(last - p) + 1));
                if (!p) break;
                size_t k = 1;
                while (k < want.size() && (want[k] < 0 || p[k] == uint8_t(want[k]))) ++k;
                if (k == want.size()) {
                    if (++n > 1) { if (count) *count = n; return 0; }
                    found = section->VirtualAddress + uintptr_t(p - start);
                }
            }
            if (count) *count = n;
            return found;
        }
        return 0;
    }
}

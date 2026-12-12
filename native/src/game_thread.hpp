// Weather Native (from Mastering Materia): is this the game thread? Ported from Materia Loadouts Native (dllmain.cpp, GameThread), which
// ported it from Junon Colosseum's helper: the async loader keeps per-thread state in a TLS slot only on the game thread
// and the loading thread. Proven in game by both mods. The loader's flush function is found by a byte pattern that
// must match once (no address table); the slot is read from its code and checked. tools/check_patterns.py checks this
// offline too.
#pragma once
#include <Windows.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "scan.hpp"

namespace WeatherNative
{
    namespace GameThread
    {
        constexpr const char* FlushPattern =
            "48 89 5C 24 08 48 89 6C 24 10 56 57 41 56 B8 40 00 00 00 E8 ?? ?? ?? ?? 48 2B E0 C5 F8 29 74 24 30 8B FA";
        const DWORD* slot = nullptr;
        std::string how = "not checked";

        bool ReadsSlot(const uint8_t* fn, const uint8_t* want)
        {
            __try {
                if (fn[0xac] != 0x8B || fn[0xad] != 0x0D) return false;
                int32_t disp;
                memcpy(&disp, fn + 0xae, 4);
                return fn + 0xac + 6 + disp == want;
            } __except (1) { return false; }
        }
        inline uintptr_t UniqueInText(uintptr_t base, const char* pattern) { return Scan::UniqueInText(base, pattern); }
        // Once, while the mod starts.
        void Find(uintptr_t base)
        {
            const auto* b = reinterpret_cast<const uint8_t*>(base);
            const uintptr_t flush = UniqueInText(base, FlushPattern);
            if (flush) {
                int32_t disp{};
                memcpy(&disp, b + flush + 0xae, 4);
                const uintptr_t derived = flush + 0xac + 6 + disp;
                if (ReadsSlot(b + flush, b + derived)) {
                    slot = reinterpret_cast<const DWORD*>(b + derived);
                    how = "loader thread slot found by pattern";
                    return;
                }
            }
            how = "the loader's thread slot wasn't found; no engine work is done";
        }
        // True on the game thread (and the loading thread, which never runs a ReceiveTick).
        bool On()
        {
            if (!slot) return false;
            DWORD index{};
            __try { index = *slot; } __except (1) { return false; }
            if (index >= 1088) return false;   // TLS_MINIMUM_AVAILABLE + expansion slots
            return TlsGetValue(index) != nullptr;
        }
    }

}

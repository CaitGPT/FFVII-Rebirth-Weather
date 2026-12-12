#pragma once
// Elements follow the weather (owner, 2026-12-11; own switch, off by default):
//   rain, heavy rain, thunderstorm: Fire-element damage x0.8, Thunder-element damage x1.2
//   sandstorm: the Petrify materia's Quake line x1.2
// How (research elements.md, route 2a): scale the int32 Power of the game's damage-source rows in memory, for
// everyone (enemies borrow the party's spell rows). Rows are found by name with UEndBattleAPI's reflected lookup;
// where Power sits in a row is found at run time from six rows whose GetPower is known; nothing is per build.
// Each row keeps {orig, written}: a row is restored only while it still holds our value, and a row whose value
// changed under us (a reloaded table) takes the new value as its original. Every pass looks each row up again, so
// a pointer is never used after its table unloaded. Nothing is saved: these are cooked data, not save fields.
#include "reflect.hpp"
#include "element_rows.hpp"

#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace WeatherNative
{
    void Log(const std::string& line);
    double Now();
}

namespace WeatherNative::Elements
{
    using namespace R;

    constexpr int AccSize = 0x20;      // FEndDataObjectBattleDamageSourceAccessor
    constexpr int RowScan = 0x400;     // bytes of a row searched for Power (it sits at +0x2B8 in 1.005: elements-accessor.md)

    inline bool SafeRead(void* dst, const void* src, size_t n)
    {
        __try { std::memcpy(dst, src, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    inline bool SafeWrite32(void* dst, int32_t v)
    {
        __try { *static_cast<volatile int32_t*>(dst) = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    struct State { uint8_t* row = nullptr; int32_t orig = 0, written = 0; int8_t check = 0; };   // check: 1 ok, -1 skip
    inline std::vector<State> states;
    inline Ref battle_api, blueprint;
    inline int slot = -1, offset = -1;          // the row pointer's place in the accessor, Power's place in the row
    inline bool broken = false;
    inline double applied[3] = {1, 1, 1};       // F, T, Q now in the rows
    inline bool any_written = false;

    inline bool Apis()
    {
        if (!battle_api.Get()) battle_api.Set(Find(L"/Script/EndGame.Default__EndBattleAPI"));
        if (!blueprint.Get()) blueprint.Set(Find(L"/Script/EndDataObject.Default__EndDataObjectBattleDamageSourceBlueprint"));
        return battle_api.Get() && blueprint.Get();
    }

    inline bool Lookup(const wchar_t* name, uint8_t (&acc)[AccSize])
    {
        Result r = Call(battle_api.Get(), L"GetDataObjectBattleDamageSource", {N(L"DamageSourceID", name)});
        if (!r.called || !r.Bool()) return false;
        const uint8_t* p = r.Param(L"dataObjectBattleDamageSource", AccSize);
        if (!p) return false;
        std::memcpy(acc, p, AccSize);
        return true;
    }
    inline int64_t Get(const wchar_t* fn, const uint8_t* acc, int index = -1)
    {
        Result r = index < 0 ? Call(blueprint.Get(), fn, {Struct(L"Instance", acc, AccSize)})
                             : Call(blueprint.Get(), fn, {Struct(L"Instance", acc, AccSize), I(L"index0", index)});
        return r.called ? r.Int() : INT64_MIN;
    }
    // Live 2026-12-11 the accessor read {0, table data, row byte offset (0x740), 1}: a base is a pointer slot, or a
    // pointer slot plus the next slot's value. Candidates 0-3 = slot pointers, 4-6 = slot s-4 pointer + slot s-3 value.
    inline uint8_t* Base(const uint8_t* acc, int c)
    {
        uint64_t p = 0, add = 0;
        if (c < 4) std::memcpy(&p, acc + c * 8, 8);
        else { std::memcpy(&p, acc + (c - 4) * 8, 8); std::memcpy(&add, acc + (c - 3) * 8, 8); if (add > (64u << 20)) return nullptr; }
        if (p < 0x10000) return nullptr;
        return reinterpret_cast<uint8_t*>(p + add);
    }
    inline uint8_t* RowOf(const uint8_t* acc) { return Base(acc, slot); }

    // Finds the row pointer's slot and Power's offset: the one pair that holds GetPower for all six known rows.
    inline bool FindPower(std::string& why)
    {
        static const wchar_t* known[] = {L"M_MAG_004_atk001_02", L"M_MAG_004_atk002_02", L"M_MAG_004_atk003_02",
                                         L"M_MAG_101_atk001_03", L"M_MAG_101_atk002_03", L"M_MAG_101_atk003_03"};
        std::vector<std::pair<int, int>> cands;
        bool first = true;
        for (const wchar_t* name : known) {
            uint8_t acc[AccSize];
            if (!Lookup(name, acc)) { why = "row not found: " + Narrow(name); return false; }
            const int64_t power = Get(L"GetPower", acc);
            if (power <= 0 || power == INT64_MIN) { why = "GetPower failed: " + Narrow(name); return false; }
            std::vector<std::pair<int, int>> here;
            for (int s = 0; s < 7; ++s) {
                uint8_t* p = Base(acc, s);
                if (!p || (reinterpret_cast<uintptr_t>(p) & 3)) continue;
                uint8_t buf[RowScan];
                if (!SafeRead(buf, p, RowScan)) continue;
                for (int o = 0; o + 4 <= RowScan; o += 4) {
                    int32_t v; std::memcpy(&v, buf + o, 4);
                    if (v == power) here.emplace_back(s, o);
                }
            }
            if (first) cands = here, first = false;
            else {
                std::vector<std::pair<int, int>> keep;
                for (auto& c : cands) for (auto& h : here) if (c == h) { keep.push_back(c); break; }
                cands.swap(keep);
            }
            if (cands.empty()) {
                // say what the accessor holds, so the layout can be read from the log
                std::string d = "no offset holds Power " + std::to_string(power) + " for " + Narrow(name) + "; accessor";
                char b[64];
                for (int s = 0; s < AccSize / 8; ++s) {
                    uint64_t q; std::memcpy(&q, acc + s * 8, 8);
                    std::snprintf(b, sizeof(b), " %016llX", (unsigned long long)q); d += b;
                }
                for (int s = 0; s < 7; ++s) {
                    uint8_t* p = Base(acc, s);
                    uint8_t buf[0x80];
                    if (!p || !SafeRead(buf, p, sizeof(buf))) continue;
                    d += "\n  slot " + std::to_string(s) + ":";
                    for (int o = 0; o < 0x80; ++o) { std::snprintf(b, sizeof(b), "%s%02X", o % 16 ? " " : (o ? " | " : " "), buf[o]); d += b; }
                    // a pointer inside the target (row data held behind a pointer)
                    for (int o = 0; o + 8 <= 0x80; o += 8) {
                        uint8_t* q = nullptr; std::memcpy(&q, buf + o, 8);
                        uint8_t buf2[RowScan];
                        if (reinterpret_cast<uintptr_t>(q) < 0x10000 || (reinterpret_cast<uintptr_t>(q) & 3) || !SafeRead(buf2, q, RowScan)) continue;
                        for (int k = 0; k + 4 <= RowScan; k += 2) {
                            int32_t v; std::memcpy(&v, buf2 + k, 4);
                            int16_t h; std::memcpy(&h, buf2 + k, 2);
                            float f; std::memcpy(&f, buf2 + k, 4);
                            if (v == power || h == power || f == float(power)) {
                                std::snprintf(b, sizeof(b), " [*(+%X)+%X %s]", o, k, v == power ? "i32" : h == power ? "i16" : "f32"); d += b;
                            }
                        }
                    }
                }
                why = d;
                return false;
            }
        }
        if (cands.size() != 1) { why = std::to_string(cands.size()) + " offsets hold Power"; return false; }
        slot = cands[0].first; offset = cands[0].second;
        return true;
    }

    // Puts the factors into every loaded row (1 = the row's own value). Returns false and latches off on any doubt.
    inline void Pass(const double want[3], const char* why_pass)
    {
        if (broken || !Apis()) return;
        const double t = Now();
        if (offset < 0) {
            std::string why;
            if (!FindPower(why)) { broken = true; Log("elements: off for this session (" + why + ")"); return; }
            Log("elements: Power at row +0x" + [](int o) { char b[16]; std::snprintf(b, sizeof(b), "%X", o); return std::string(b); }(offset) +
                " (row base " + std::to_string(slot) + ")");
        }
        constexpr size_t n = sizeof(ElementRows::All) / sizeof(ElementRows::All[0]);
        if (states.size() != n) states.assign(n, State{});
        int changed = 0, loaded = 0, skipped = 0;
        bool wrote_any = false;
        for (size_t i = 0; i < n; ++i) {
            const auto& row = ElementRows::All[i];
            State& st = states[i];
            const double f = want[row.rule == 'F' ? 0 : row.rule == 'T' ? 1 : 2];
            if (f == 1.0 && st.written == st.orig) continue;        // nothing of ours in this row
            uint8_t acc[AccSize];
            if (!Lookup(row.name, acc)) continue;                    // its table isn't loaded
            ++loaded;
            uint8_t* p = RowOf(acc);
            if (st.check == 0) {
                const int64_t type = Get(L"GetPowerType", acc);
                const int64_t attr = row.rule == 'Q' ? 1 : Get(L"GetAttribute", acc, row.rule == 'F' ? 0 : 2);
                st.check = (type == 0 && attr > 0 && attr != INT64_MIN) ? 1 : -1;
                if (st.check < 0) Log("elements: skipped " + Narrow(row.name) + " (power type " + std::to_string(type) +
                                      ", element " + std::to_string(attr) + ")");
            }
            if (st.check < 0) { ++skipped; continue; }
            int32_t cur;
            if (!SafeRead(&cur, p + offset, 4)) continue;
            if (p != st.row || cur != st.written) { st.row = p; st.orig = cur; st.written = cur; }   // new or reloaded
            const int32_t target = f == 1.0 ? st.orig : int32_t(std::lround(st.orig * f));
            if (target != cur) {
                if (!SafeWrite32(p + offset, target) || Get(L"GetPower", acc) != target) {
                    broken = true;
                    SafeWrite32(p + offset, cur);
                    Log("elements: write check failed at " + Narrow(row.name) + "; restoring and switching off");
                    const double one[3] = {1, 1, 1};
                    broken = false; Pass(one, "restore"); broken = true;
                    return;
                }
                ++changed;
            }
            st.written = target;
            if (target != st.orig) wrote_any = true;
        }
        any_written = wrote_any;
        std::memcpy(applied, want, sizeof(applied));
        char buf[200];
        std::snprintf(buf, sizeof(buf), "elements: %s: fire x%.1f, thunder x%.1f, quake x%.1f; %d rows changed (%d loaded, %d skipped), %.1f ms",
                      why_pass, want[0], want[1], want[2], changed, loaded, skipped, (Now() - t) * 1000.0);
        Log(buf);
    }

    // Called every director tick on the game thread. weather: 0 none, 1 rain or storm, 2 sandstorm.
    inline void Update(bool on, int weather, bool battle)
    {
        static bool was_battle = false;
        const bool battle_start = battle && !was_battle;
        was_battle = battle;
        if (battle && !battle_start) return;                                 // a battle keeps what it started with
        double want[3] = {1, 1, 1};
        if (on && weather == 1) { want[0] = 0.8; want[1] = 1.2; }
        if (on && weather == 2) want[2] = 1.2;
        const bool same = std::memcmp(want, applied, sizeof(want)) == 0;
        if (!same) Pass(want, on ? (weather == 2 ? "sandstorm" : weather == 1 ? "rain" : "clear") : "off");
        else if (battle_start && any_written) Pass(want, "battle start");    // picks up field tables loaded since
    }
}

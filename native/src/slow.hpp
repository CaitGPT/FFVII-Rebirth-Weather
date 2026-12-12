// Slow: a scoped timer for a named part of the helper's frame. It names itself in the log when it took over 20 ms, and
// it adds its own time (its time less the named parts inside it) to the part's total for the 30-s cost line.
#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace WeatherNative
{
    void Log(const std::string& line);
    double Now();

    // ---- per-part cost: fixed tables, no allocation per frame (2026-12-11 perf pass) ----
    // A part is a Slow name (a string literal). Time is the part's own: nested parts count to themselves only, so the
    // parts add up to the timed share of the frame. steady_clock is QueryPerformanceCounter in this runtime.
    namespace Parts
    {
        constexpr int Max = 64;
        struct Part
        {
            const char* name = nullptr;
            int64_t frame_ns = 0;      // this frame so far
            int64_t sum_ns = 0;        // this window
            int64_t worst_ns = 0;      // worst single frame of this part in this window
            int calls = 0;             // calls in this window
        };
        inline Part table[Max];
        inline int count = 0;
        inline int touched[Max];       // parts with time this frame
        inline int touched_n = 0;

        inline int64_t Ticks() { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

        inline int Index(const char* name)
        {
            for (int i = 0; i < count; ++i)
                if (table[i].name == name) return i;   // the same literal: the usual case
            for (int i = 0; i < count; ++i)
                if (std::strcmp(table[i].name, name) == 0) return i;
            if (count >= Max) return -1;
            table[count].name = name;
            return count++;
        }

        inline void Add(int i, int64_t ns)
        {
            if (i < 0) return;
            Part& p = table[i];
            if (p.frame_ns == 0 && touched_n < Max) touched[touched_n++] = i;
            p.frame_ns += ns > 0 ? ns : 1;   // never 0 once touched
            ++p.calls;
        }

        // the end of one helper frame (Core::Frame's cost timer)
        inline void EndFrame()
        {
            for (int k = 0; k < touched_n; ++k) {
                Part& p = table[touched[k]];
                p.sum_ns += p.frame_ns;
                p.worst_ns = std::max(p.worst_ns, p.frame_ns);
                p.frame_ns = 0;
            }
            touched_n = 0;
        }

        // "parts ms a frame: write 0.120, director 0.050, ...; worst part: scan 4.20 ms (x3)" for `frames` frames;
        // total_ns is the whole timed frame cost of the window, so the untimed rest shows as "other". Resets.
        inline std::string Report(int frames, int64_t total_ns)
        {
            if (frames <= 0) frames = 1;
            int order[Max];
            int n = 0;
            int64_t named = 0;
            for (int i = 0; i < count; ++i) if (table[i].sum_ns > 0) { order[n++] = i; named += table[i].sum_ns; }
            std::sort(order, order + n, [](int a, int b) { return table[a].sum_ns > table[b].sum_ns; });
            std::string s = "parts ms a frame:";
            char b[96];
            const int shown = std::min(n, 12);
            for (int k = 0; k < shown; ++k) {
                const Part& p = table[order[k]];
                std::snprintf(b, sizeof(b), "%s %s %.3f", k ? "," : "", p.name, double(p.sum_ns) / frames / 1e6);
                s += b;
            }
            int64_t rest = 0;
            for (int k = shown; k < n; ++k) rest += table[order[k]].sum_ns;
            if (rest > 0) { std::snprintf(b, sizeof(b), ", %d more %.3f", n - shown, double(rest) / frames / 1e6); s += b; }
            const int64_t other = total_ns - named;
            if (other > 0) { std::snprintf(b, sizeof(b), ", other %.3f", double(other) / frames / 1e6); s += b; }
            int w = -1;
            for (int k = 0; k < n; ++k) if (w < 0 || table[order[k]].worst_ns > table[w].worst_ns) w = order[k];
            if (w >= 0) {
                std::snprintf(b, sizeof(b), "; worst part: %s %.2f ms (%d calls)", table[w].name, double(table[w].worst_ns) / 1e6, table[w].calls);
                s += b;
            }
            for (int i = 0; i < count; ++i) { table[i].sum_ns = 0; table[i].worst_ns = 0; table[i].calls = 0; }
            return s;
        }
    }

    // A part of the helper's frame that took longer than 20 ms names itself in the log (hitch hunt, 2026-12-11).
    // Game thread only (the safe point); nested Slows hand their time to their parent so each part counts its own.
    struct Slow
    {
        const char* what; const std::string* detail; int64_t t0; int64_t child = 0; Slow* parent; int part;
        static inline int lines = 0;
        static inline thread_local Slow* top = nullptr;
        explicit Slow(const char* w, const std::string* d = nullptr)
            : what(w), detail(d), t0(Parts::Ticks()), parent(top), part(Parts::Index(w)) { top = this; }
        Slow(const Slow&) = delete;
        Slow& operator=(const Slow&) = delete;
        ~Slow()
        {
            const int64_t ns = Parts::Ticks() - t0;
            top = parent;
            if (parent) parent->child += ns;
            Parts::Add(part, ns - child);
            const double ms = ns / 1e6;
            if (ms > 20 && lines < 300) {
                ++lines;
                char b[96];
                std::snprintf(b, sizeof(b), "slow: %s %.1f ms", what, ms);
                Log(detail ? std::string(b) + " (" + *detail + ")" : std::string(b));
            }
        }
    };
}

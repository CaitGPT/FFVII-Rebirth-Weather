#pragma once
// The settings window's sideways keys (owner 2026-12-11: "use the d-pad or arrow keys to cycle through the options
// sideways ... rather than each press toggling onto the next option with no way to go back").
//
// The window is the game's own choice window (UEndMenuAPI.ShowMessageWindow, a Com_Window_01_C), opened by the Lua mod.
// It only reports a row when one is chosen, and does nothing with left and right. While it is open (the Lua mod arms
// this with each row's name, values and current value):
//   * the rows are the window's Com_Btn_01_C buttons whose text starts with a row's name and ": ", found by walking the
//     window's own widget tree (the Lua mod passes the window; a search of every widget took 150 ms, game test
//     2026-12-11; that search is kept only as a fallback);
//   * the highlighted row is read once a frame from the buttons (several signals; the first that names exactly one
//     row wins, logged when it changes);
//   * left or right (keyboard arrows or A/D, D-pad, left stick; through the player controller's own key state, and
//     the keyboard and an XInput pad directly as a fallback) steps the highlighted row's value, with key repeat, and
//     writes the new text into the row at once (UEndTextBlock.SetText, an FString);
//   * the Lua mod reads the changes (WeatherNativeMenuPoll) and applies and saves them.
// Nothing here runs while the window is closed but one flag check a frame.
#include "weather.hpp"

#include <Xinput.h>
#include <mutex>
#include <vector>

namespace WeatherNative::SettingsMenu
{
    using namespace R;
    using namespace Core;

    struct Row
    {
        std::wstring name;                 // "Rain"
        std::vector<std::wstring> words;   // "Normal", "Often", "Rarely"
        int cur = 0;                       // index into words
        Ref button;                        // the row's Com_Btn_01_C
    };

    // Threads: the Lua functions only leave messages in the inbox (in_mu) and read the outbox (out_mu); everything else
    // belongs to the frame, which holds no lock while it calls the game. (The first build held one lock throughout,
    // and a game call ran the Lua mod's game-thread hook, which called back in on the same thread: "resource deadlock
    // would occur", and the settings never reopened after a value list; game test 2026-12-11.)
    struct Msg
    {
        bool arm = false;                  // false: a row
        int index1 = 0, cur1 = 0;          // row
        std::string name;
        std::vector<std::string> words;
        bool on = false, only = false;     // arm
        int rows_count = 0, focus1 = 0;
        uint64_t addr = 0;
    };
    inline std::mutex in_mu, out_mu;
    inline std::vector<Msg> inbox;         // in_mu
    inline std::atomic<bool> inbox_waiting{false};
    inline std::string changes;            // out_mu: "row=value;" (1-based), taken by Poll
    inline std::string status = "closed";  // out_mu
    inline std::string buttons;            // out_mu: the window's row buttons' full names, "|" between, once found
    inline std::atomic<int> focused_seen{-1};

    // the frame's own
    inline std::vector<Row> rows;
    inline bool armed = false;
    inline int want_focus = -1;            // row to put the cursor on after a reopen (-1 none)
    inline bool found = false;
    inline double armed_at = 0, last_find = 0;
    inline int held = 0;                   // -1 left, 1 right, 0 none
    inline double next_repeat = 0;
    inline std::string last_signal;
    inline Ref btn_class;
    inline Ref window;                     // the open window, from Lua (its address)
    inline bool focus_only = false;        // a value list: no rows to step, only the cursor to place
    inline std::vector<Ref> order;         // focus_only: the window's buttons, top to bottom
    inline double found_at = 0, last_focus_try = 0;

    inline std::wstring FromUtf8(const std::string& s)
    {
        if (s.empty()) return {};
        const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
        std::wstring w(size_t(std::max(n, 0)), L'\0');
        if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
        return w;
    }
    inline void SetStatus(const std::string& st) { std::lock_guard g(out_mu); status = st; }
    inline std::string StatusText() { std::lock_guard g(out_mu); return status; }

    // ---- from Lua (any thread, the game thread included, even inside one of our own game calls) ----
    inline void SetRow(int index1, const std::string& name, int cur1, const std::vector<std::string>& words)
    {
        Msg m;
        m.index1 = index1; m.name = name; m.cur1 = cur1; m.words = words;
        std::lock_guard g(in_mu);
        inbox.push_back(std::move(m));
        inbox_waiting = true;
    }
    // on: the settings (rows_count rows) or, with only, a value list; focus1: the row to put the cursor on (from 1);
    // addr: the window object's address (UE4SS Lua GetAddress), 0 if unknown
    inline void Arm(bool on, int rows_count, int focus1, uint64_t addr, bool only)
    {
        Msg m;
        m.arm = true; m.on = on; m.rows_count = rows_count; m.focus1 = focus1; m.addr = addr; m.only = only;
        std::lock_guard g(in_mu);
        inbox.push_back(std::move(m));
        inbox_waiting = true;
    }
    inline std::string Poll()
    {
        std::lock_guard g(out_mu);
        std::string s = "focus=" + std::to_string(focused_seen.load() + 1) + ";" + changes;
        if (!buttons.empty()) s += "buttons=" + buttons + ";";
        changes.clear();
        return s;
    }
    inline std::string Status() { return "menu: " + StatusText(); }

    // ---- the frame: messages in order ----
    inline void ApplyRow(const Msg& m)
    {
        if (m.index1 < 1 || m.index1 > 64) return;
        if (int(rows.size()) < m.index1) rows.resize(size_t(m.index1));
        Row& r = rows[size_t(m.index1 - 1)];
        r.name = FromUtf8(m.name);
        r.words.clear();
        for (const auto& w : m.words) r.words.push_back(FromUtf8(w));
        r.cur = std::clamp(m.cur1 - 1, 0, std::max(0, int(r.words.size()) - 1));
        r.button.Clear();
    }
    inline void ApplyArm(const Msg& m)
    {
        if (m.on && !m.only && m.rows_count > 0 && int(rows.size()) > m.rows_count) rows.resize(size_t(m.rows_count));
        window.Clear();
        if (m.on && m.addr) window.Set(reinterpret_cast<UObject*>(m.addr));
        focus_only = m.on && m.only;
        order.clear();
        armed = m.on;
        found = false;
        held = 0;
        want_focus = m.on && m.focus1 >= 2 ? m.focus1 - 1 : -1;
        { std::lock_guard g(out_mu); buttons.clear(); }
        armed_at = Now();
        last_find = 0;
        if (!m.on) { for (auto& r : rows) r.button.Clear(); focused_seen = -1; }
        SetStatus(m.on ? "armed" : "closed");
    }

    // ---- game thread ----
    struct FStr { const wchar_t* data; int32_t num, max; };

    inline std::wstring TextOf(UObject* button)
    {
        UObject** txt = ObjectField(button, L"Txt");
        if (!txt || !*txt) return {};
        const FStr* s = At<FStr>(*txt, L"Text");
        if (!s || !s->data || s->num <= 1) return {};
        return std::wstring(s->data, size_t(s->num - 1));
    }
    inline void SetTextOf(UObject* button, const std::wstring& text)
    {
        UObject** txt = ObjectField(button, L"Txt");
        if (!txt || !*txt) return;
        // An FString argument by value: the game's thunk copies it, and Call never frees parameters.
        std::wstring copy = text;
        const FStr s{copy.c_str(), int32_t(copy.size() + 1), int32_t(copy.size() + 1)};
        Call(*txt, L"SetText", {Struct(L"InText", &s, int(sizeof(s)))});
    }

    // All live widgets of a class (the game's GetAllWidgetsOfClass; the array it allocates is freed here).
    inline std::vector<UObject*> WidgetsOf(UObject* ctx, UObject* cls, bool top_only)
    {
        std::vector<UObject*> out;
        static Ref lib;
        if (!lib.Get()) lib.Set(Find(STR("/Script/UMG.Default__WidgetBlueprintLibrary")));
        if (!lib.Get() || !ctx || !cls) return out;
        const Result r = Call(lib.Get(), L"GetAllWidgetsOfClass", {O(L"WorldContextObject", ctx), O(L"WidgetClass", cls),
            B(L"TopLevelOnly", top_only)});
        if (const uint8_t* p = r.Param(L"FoundWidgets", 16)) {
            struct Arr { UObject** data; int32_t num, max; };
            auto* a = reinterpret_cast<Arr*>(const_cast<uint8_t*>(p));
            for (int32_t i = 0; i < a->num; ++i) if (a->data[i]) out.push_back(a->data[i]);
            if (a->data) FMemory::Free(a->data);
            a->data = nullptr; a->num = a->max = 0;
        }
        return out;
    }

    // The window's buttons in tree order (rows top to bottom). Panels by GetChildrenCount/GetChildAt, user widgets
    // through their WidgetTree.RootWidget; a button (the class of the window's Btn_00) is not looked into.
    inline void TreeButtons(UObject* w, UObject* cls, std::vector<UObject*>& out, int depth)
    {
        if (!w || depth > 12 || out.size() > 64) return;
        if (cls && reinterpret_cast<UObject*>(w->GetClassPrivate()) == cls) { out.push_back(w); return; }
        if (UObject** tree = ObjectField(w, L"WidgetTree"); tree && *tree) {
            if (UObject** root = ObjectField(*tree, L"RootWidget"); root && *root) TreeButtons(*root, cls, out, depth + 1);
            return;
        }
        const Result n = Call(w, L"GetChildrenCount", {});
        if (!n.called) return;
        const int count = int(n.Int());
        for (int i = 0; i < count && i < 128; ++i) TreeButtons(Call(w, L"GetChildAt", {I(L"Index", i)}).Object(), cls, out, depth + 1);
    }

    inline bool FindButtons(UObject* ctx)
    {
        Slow s_("menu: find rows");
        if (UObject* w = window.Get()) {
            UObject** b0 = ObjectField(w, L"Btn_00");
            if (b0 && *b0 && !btn_class.Get()) btn_class.Set(reinterpret_cast<UObject*>((*b0)->GetClassPrivate()));
            std::vector<UObject*> all;
            if (btn_class.Get()) TreeButtons(w, btn_class.Get(), all, 0);
            std::vector<UObject*> shown;
            for (UObject* b : all) if (Call(b, L"IsVisible", {}).Bool()) shown.push_back(b);
            if (focus_only) {
                order.clear();
                for (UObject* b : shown) { order.emplace_back(); order.back().Set(b); }
                SetStatus("armed (list); buttons " + std::to_string(order.size()));
                return !order.empty();
            }
            int matched = 0;
            for (auto& r : rows) r.button.Clear();
            for (UObject* b : shown) {
                const std::wstring t = TextOf(b);
                for (auto& r : rows) {
                    if (r.button.Get() || r.name.empty() || t.size() <= r.name.size() + 2 || t.compare(0, r.name.size(), r.name) != 0
                        || t.compare(r.name.size(), 2, L": ") != 0) continue;
                    r.button.Set(b); ++matched;
                    break;
                }
            }
            SetStatus("armed; rows " + std::to_string(matched) + " of " + std::to_string(rows.size()) + " (window tree, "
                + std::to_string(all.size()) + " buttons)");
            return matched == int(rows.size()) && matched > 0;   // not yet: the window is still being filled; try again
        }
        if (focus_only || window.Get()) return false;
        if (!btn_class.Get()) {
            static Ref win_class;
            if (!win_class.Get()) win_class.Set(Find(STR("/Script/EndGame.EndMessageWindow")));
            for (UObject* w : WidgetsOf(ctx, win_class.Get(), false)) {
                UObject** b = ObjectField(w, L"Btn_00");
                if (b && *b) { btn_class.Set(reinterpret_cast<UObject*>((*b)->GetClassPrivate())); break; }
            }
            if (!btn_class.Get()) { SetStatus("armed; no message window yet"); return false; }
        }
        int matched = 0, dupes = 0;
        for (auto& r : rows) r.button.Clear();
        for (UObject* b : WidgetsOf(ctx, btn_class.Get(), false)) {
            if (!Call(b, L"IsVisible", {}).Bool()) continue;
            const std::wstring t = TextOf(b);
            for (auto& r : rows) {
                if (r.name.empty() || t.size() <= r.name.size() + 2 || t.compare(0, r.name.size(), r.name) != 0
                    || t.compare(r.name.size(), 2, L": ") != 0) continue;
                if (r.button.Get()) ++dupes; else { r.button.Set(b); ++matched; }
                break;
            }
        }
        SetStatus("armed; rows " + std::to_string(matched) + " of " + std::to_string(rows.size())
            + (dupes ? ", " + std::to_string(dupes) + " duplicates" : ""));
        return matched == int(rows.size()) && matched > 0;
    }

    // Which row is highlighted. Signals in order; the first that names exactly one row wins.
    inline UObject* ButtonAt(int i)
    {
        if (focus_only) return i < int(order.size()) ? order[size_t(i)].Get() : nullptr;
        return i < int(rows.size()) ? rows[size_t(i)].button.Get() : nullptr;
    }
    inline int Focused()
    {
        const int n = focus_only ? int(order.size()) : int(rows.size());
        auto pick = [&](const char* name, auto&& test) -> int {
            int hit = -1, count = 0;
            for (int i = 0; i < n; ++i) if (UObject* b = ButtonAt(i)) if (test(b)) { hit = i; ++count; }
            if (count != 1) return -1;
            if (last_signal != name) { last_signal = name; Log(std::string("menu: highlighted row read from ") + name); }
            return hit;
        };
        auto child = [](UObject* b, const wchar_t* f) -> UObject* { UObject** c = ObjectField(b, f); return c ? *c : nullptr; };
        int i = pick("focus", [](UObject* b) { return Call(b, L"HasFocusedDescendants", {}).Bool(); });
        if (i < 0) i = pick("button focus", [&](UObject* b) { UObject* c = child(b, L"Button_00"); return c && Call(c, L"HasAnyUserFocus", {}).Bool(); });
        if (i < 0) i = pick("cursor shown", [&](UObject* b) { UObject* c = child(b, L"Cursor_Left"); return c && Call(c, L"GetRenderOpacity", {}).Float() > 0.5f && Call(c, L"IsVisible", {}).Bool(); });
        if (i < 0) i = pick("hover light", [&](UObject* b) { UObject* c = child(b, L"Base_Hover"); return c && Call(c, L"GetRenderOpacity", {}).Float() > 0.5f && Call(c, L"IsVisible", {}).Bool(); });
        if (i < 0) i = pick("mouse over", [&](UObject* b) { UObject* c = child(b, L"Button_00"); return c && Call(c, L"IsHovered", {}).Bool(); });
        return i;
    }

    // UEndUserWidget::SetFocusToChild(widget, bool): its parameter names are read from the function (game test
    // 2026-12-12: SetFocusToChild(row button, false) moved the game's cursor; Down then went on from that row).
    inline void FocusRow(int row)
    {
        UObject* w = window.Get();
        UObject* b = ButtonAt(row);
        if (!w || !b) return;
        static std::wstring p_widget, p_flag;
        static bool looked = false;
        if (!looked) {
            looked = true;
            if (UFunction* fn = FindFunction(w, L"SetFocusToChild")) {
                std::vector<const ParamInfo*> in;
                for (const ParamInfo& p : InfoOf(fn).params) if (!p.prop->HasAnyPropertyFlags(CPF_ReturnParm)) in.push_back(&p);
                if (in.size() == 2) { p_widget = in[0]->name; p_flag = in[1]->name; }
            }
            Log("menu: SetFocusToChild(" + Narrow(p_widget) + ", " + Narrow(p_flag) + ")");
        }
        if (p_widget.empty()) return;
        Call(w, L"SetFocusToChild", {O(p_widget.c_str(), b), B(p_flag.c_str(), false)});
    }

    inline void TryFocus(int row)
    {
        UObject* b = ButtonAt(row);
        if (!b) return;
        UObject** pcf = ObjectField(world_context.Get(), L"PCOwner");
        UObject** btn = ObjectField(b, L"Button_00");
        UObject* target = btn && *btn ? *btn : b;
        if (pcf && *pcf) Call(target, L"SetUserFocus", {O(L"PlayerController", *pcf)});
        Call(target, L"SetKeyboardFocus", {});
    }

    // -1 left, 1 right, 0 neither (or both)
    inline int Direction()
    {
        bool left = false, right = false;
        if (UObject** pcf = ObjectField(world_context.Get(), L"PCOwner"); pcf && *pcf) {
            auto down = [&](const wchar_t* key) {
                uint8_t k[24]{};
                const FName n = CachedName(key);
                std::memcpy(k, &n, sizeof(FName));
                return Call(*pcf, L"IsInputKeyDown", {Struct(L"Key", k, 24)}).Bool();
            };
            left = down(L"Left") || down(L"A") || down(L"Gamepad_DPad_Left") || down(L"Gamepad_LeftStick_Left");
            right = down(L"Right") || down(L"D") || down(L"Gamepad_DPad_Right") || down(L"Gamepad_LeftStick_Right");
        }
        // Fallbacks the game's own key state may not see while its menu has the input: the keyboard (only while the
        // game's window is in front) and an XInput pad.
        DWORD fg_pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &fg_pid);
        if (fg_pid == GetCurrentProcessId()) {
            left = left || (GetAsyncKeyState(VK_LEFT) & 0x8000) || (GetAsyncKeyState('A') & 0x8000);
            right = right || (GetAsyncKeyState(VK_RIGHT) & 0x8000) || (GetAsyncKeyState('D') & 0x8000);
            using GetState = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
            static GetState get = [] {
                HMODULE m = LoadLibraryW(L"xinput1_4.dll");
                if (!m) m = LoadLibraryW(L"xinput9_1_0.dll");
                return m ? reinterpret_cast<GetState>(GetProcAddress(m, "XInputGetState")) : nullptr;
            }();
            static double pad_retry = 0;   // an empty slot is slow to ask: check the four once a second until one answers
            static int pad = -1;
            if (get) {
                XINPUT_STATE st{};
                if (pad >= 0 && get(DWORD(pad), &st) != ERROR_SUCCESS) pad = -1;
                if (pad < 0 && Now() >= pad_retry) {
                    pad_retry = Now() + 1.0;
                    for (DWORD i = 0; i < 4 && pad < 0; ++i) if (get(i, &st) == ERROR_SUCCESS) pad = int(i);
                }
                if (pad >= 0) {
                    left = left || (st.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) || st.Gamepad.sThumbLX < -20000;
                    right = right || (st.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) || st.Gamepad.sThumbLX > 20000;
                }
            }
        }
        return left == right ? 0 : (left ? -1 : 1);
    }

    // ---- the key that opens and closes the window ----
    // Read here, once a frame, rather than through UE4SS's RegisterKeyBind: players reported Ctrl+Shift+W doing nothing
    // beside other mods (owner 2026-12-12). The keyboard is read directly (GetAsyncKeyState), only while the game's
    // window is in front, so it does not depend on another mod's key handling. settings.txt `menu_key` changes it:
    // modifiers ctrl, shift, alt, joined by "+", then one key: a-z, 0-9, f1-f12, insert, home, end, pageup, pagedown,
    // pause, scrolllock. Modifiers not named must be up, so "f8" does not fire under Ctrl+F8.
    struct Chord { bool ctrl = false, shift = false, alt = false; int vk = 0; std::string text; };
    inline Chord ParseChord(std::string s)
    {
        Chord c;
        for (char& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        s.erase(std::remove_if(s.begin(), s.end(), [](char ch) { return ch == ' '; }), s.end());
        size_t at = 0;
        std::string key;
        while (at <= s.size()) {
            const size_t plus = s.find('+', at);
            const std::string part = s.substr(at, plus == std::string::npos ? std::string::npos : plus - at);
            if (part == "ctrl" || part == "control") c.ctrl = true;
            else if (part == "shift") c.shift = true;
            else if (part == "alt") c.alt = true;
            else if (!part.empty()) { if (!key.empty()) return Chord{}; key = part; }
            if (plus == std::string::npos) break;
            at = plus + 1;
        }
        if (key.size() == 1 && key[0] >= 'a' && key[0] <= 'z') c.vk = 'A' + (key[0] - 'a');
        else if (key.size() == 1 && key[0] >= '0' && key[0] <= '9') c.vk = key[0];
        else if (key.size() >= 2 && key[0] == 'f' && std::all_of(key.begin() + 1, key.end(), ::isdigit)) {
            const int n = std::atoi(key.c_str() + 1);
            if (n >= 1 && n <= 12) c.vk = VK_F1 + n - 1;
        }
        else if (key == "insert") c.vk = VK_INSERT;
        else if (key == "home") c.vk = VK_HOME;
        else if (key == "end") c.vk = VK_END;
        else if (key == "pageup") c.vk = VK_PRIOR;
        else if (key == "pagedown") c.vk = VK_NEXT;
        else if (key == "pause") c.vk = VK_PAUSE;
        else if (key == "scrolllock") c.vk = VK_SCROLL;
        if (!c.vk) return Chord{};
        c.text = std::string(c.ctrl ? "Ctrl+" : "") + (c.shift ? "Shift+" : "") + (c.alt ? "Alt+" : "");
        if (key.size() == 1) c.text += char(std::toupper(static_cast<unsigned char>(key[0])));
        else if (key[0] == 'f') c.text += "F" + key.substr(1);
        else { std::string k = key; k[0] = char(std::toupper(static_cast<unsigned char>(k[0]))); c.text += k; }
        return c;
    }
    inline std::mutex key_mu;
    inline Chord key_chord = ParseChord("ctrl+shift+w");   // key_mu
    inline std::atomic<int> open_wanted{0};
    inline bool chord_was_down = true;   // true: a chord held at start-up does not count

    // From Lua: the chord's text ("Ctrl+Shift+W"), or "" when the text names no key (the old chord stays)
    inline std::string SetKey(const std::string& text)
    {
        const Chord c = ParseChord(text);
        if (!c.vk) { Log("menu: key \"" + text + "\" not understood; it stays " + key_chord.text); return ""; }
        std::lock_guard g(key_mu);
        if (c.text != key_chord.text) Log("menu: the settings key is now " + c.text);
        key_chord = c;
        return c.text;
    }
    inline bool TakeOpen() { return open_wanted.exchange(0) > 0; }

    inline void KeyFrame()
    {
        DWORD fg_pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &fg_pid);
        bool down = false;
        if (fg_pid == GetCurrentProcessId()) {
            Chord c;
            { std::lock_guard g(key_mu); c = key_chord; }
            auto is = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
            down = c.vk && is(c.vk) && is(VK_CONTROL) == c.ctrl && is(VK_SHIFT) == c.shift && is(VK_MENU) == c.alt;
        }
        if (down && !chord_was_down) { open_wanted.fetch_add(1); Log("menu: settings key pressed"); }
        chord_was_down = down;
    }

    inline void Frame(double now)
    {
        try { KeyFrame(); } catch (...) {}
        if (inbox_waiting.load(std::memory_order_relaxed)) {
            std::vector<Msg> todo;
            { std::lock_guard g(in_mu); todo.swap(inbox); inbox_waiting = false; }
            for (const Msg& m : todo) { if (m.arm) ApplyArm(m); else ApplyRow(m); }
        }
        if (!armed || (!focus_only && rows.empty())) return;
        UObject* ctx = world_context.Get();
        if (!ctx) return;
        if (!found) {
            if (now - last_find < 0.15) return;
            last_find = now;
            found = FindButtons(ctx);
            if (!found) {
                if (now - armed_at > 3.0) { armed = false; Log("menu: " + StatusText() + "; sideways keys off for this window"); }
                return;
            }
            Log("menu: " + StatusText());
            found_at = now;
            last_focus_try = 0;
            std::string names;
            const int n = focus_only ? int(order.size()) : int(rows.size());
            for (int i = 0; i < n; ++i) { UObject* b = ButtonAt(i); names += (i ? "|" : "") + (b ? Narrow(b->GetFullName()) : std::string()); }
            { std::lock_guard g(out_mu); buttons = names; }
        }
        if (focus_only) { for (auto& o : order) if (!o.Get()) { armed = false; return; } }
        else for (auto& r : rows) if (!r.button.Get()) { found = false; return; }   // the window went away
        // Which row is highlighted: a game call per button and signal, so read a few times a second and on a key press,
        // not every frame (game test 2026-12-11: a 250 ms frame while the window was open).
        const int dir = Direction();
        static double last_read = 0;
        int f = focused_seen;
        if (dir != 0 || now - last_read >= 0.25) { last_read = now; f = Focused(); focused_seen = f; }
        // The cursor back on the row the player came from (or on a list's current value), with the window's own
        // SetFocusToChild (keyboard focus did not move the game's cursor; game test 2026-12-11). The game puts its
        // cursor on the first row as the window finishes opening, after a first try, so it is set again every 0.1 s
        // for the window's first second.
        if (want_focus >= 0) {
            if (now - found_at > 1.0) { Log("menu: cursor set on row " + std::to_string(want_focus + 1)); want_focus = -1; }
            else if (now - last_focus_try >= 0.1) { last_focus_try = now; FocusRow(want_focus); }
        }
        if (focus_only) return;
        int step = 0;
        if (dir == 0) held = 0;
        else if (dir != held) { held = dir; step = dir; next_repeat = now + 0.45; }
        else if (now >= next_repeat) { step = dir; next_repeat = now + 0.16; }
        if (step == 0 || f < 0) return;
        Row& r = rows[size_t(f)];
        const int n = int(r.words.size());
        if (n < 2) return;
        r.cur = (r.cur + step + n) % n;
        SetTextOf(r.button.Get(), r.name + L": " + r.words[size_t(r.cur)]);
        { std::lock_guard g(out_mu); changes += std::to_string(f + 1) + "=" + std::to_string(r.cur + 1) + ";"; }
    }
}

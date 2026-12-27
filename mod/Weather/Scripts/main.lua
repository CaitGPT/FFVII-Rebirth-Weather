-- Weather: the settings and the settings window (Ctrl+Shift+W, or settings.txt `menu_key`). Everything that moves the weather is in the native helper
-- (WeatherNative, ue4ss/Mods/WeatherNative): this Lua mod keeps the settings file and tells the helper.
--
-- * settings.txt beside these scripts (key = value), read at start, written when a setting changes.
-- * The settings key opens the game's own choice window (UEndMenuAPI.ShowMessageWindow, Junon Colosseum's way): one
--   row per setting with its value. Left and right (keys, D-pad, stick) step the highlighted row's value in place
--   (the native helper reads the keys and rewrites the row: settings_menu.hpp; owner 2026-12-11). Choosing a row opens
--   a second window with that setting's values; choosing one sets it and brings the settings back. Close closes it.
--   The game is paused while it is open. English and Japanese (game_lang.lua).
-- * Owner (2026-12-11): settings on a key, not in the game's Options menu.
local gate = require("game_thread_gate")
local game_lang = require("game_lang")

local VERSION = "1.1.3"
local MOD_DIR = package.path:match("([^;]*[\\/]Weather[\\/])[Ss]cripts[\\/]%?%.lua") or ""
local SETTINGS = MOD_DIR .. "settings.txt"

local function log(line) print("[Weather] " .. line .. "\n") end

-- ---- settings ----
-- each: its key, its values (what the helper is told), and the word for each value
local ROWS = {
    { key = "enabled", values = { "1", "0" }, words = { "on", "off" }, default = "1" },
    { key = "rain", values = { "1", "2", "0.4" }, words = { "normal", "wet", "dry" }, default = "1" },
    { key = "storms", values = { "1", "0" }, words = { "on", "off" }, default = "1" },
    { key = "flash", values = { "1", "0.5", "0.25", "0" }, words = { "full", "half", "low", "off" }, default = "1" },
    { key = "volume", values = { "1", "0.75", "0.5", "0.25", "0" }, words = { "p100", "p75", "p50", "p25", "p0" }, default = "1" },
    { key = "wet_outfits", values = { "1", "0" }, words = { "on", "off" }, default = "1" },
    { key = "townsfolk", values = { "1", "0" }, words = { "on", "off" }, default = "1" },
    { key = "elements", values = { "0", "1" }, words = { "off", "on" }, default = "0" },
    -- day and night (native daynight.hpp): like the weather, only where fast travel is available
    { key = "day_night", values = { "1", "0" }, words = { "on", "off" }, default = "1" },
    { key = "day_minutes", values = { "60", "120", "30" }, words = { "m60", "m120", "m30" }, default = "60" },
    { key = "time_now", values = { "auto", "morning", "day", "sunset", "night" },
      words = { "auto", "t_morning", "t_day", "t_sunset", "t_night" }, default = "auto" },
    -- the buggy's headlamps and Red XIII's tail flame light the ground at night (headlights.hpp)
    { key = "night_lights", values = { "1", "0" }, words = { "on", "off" }, default = "1" },
    -- Aerith's Fleeting Familiar as a light to walk by, called with U or both sticks pressed (guiding_light.hpp)
    { key = "guiding_light_level", values = { "1", "3", "0.3", "0" }, words = { "f_normal", "f_bright", "f_soft", "off" }, default = "1" },
    { key = "force", values = { "auto", "clear", "fair", "cloudy", "overcast", "mist", "drizzle", "rain", "heavy rain",
        "thunderstorm", "sandstorm", "sea mist" },
      words = { "auto", "w_clear", "w_fair", "w_cloudy", "w_overcast", "w_mist", "w_drizzle", "w_rain", "w_heavy",
        "w_storm", "w_sand", "w_seamist" }, default = "auto" },
}
-- Always on, with no row (owner 2026-12-21: the window was cramped): morning mist and evening haze (director.hpp),
-- the Grasslands and Kalm's dark nights (daynight.hpp) and the time and weather on the minimap (hud_marks.hpp).
-- Told to the helper as on at every start, so a settings.txt from an earlier version cannot keep one off.
local ALWAYS_ON = { "haze", "dark_grasslands", "hud_marks" }
local current = {}
-- the key that opens the window: settings.txt `menu_key`, read by the native helper itself (settings_menu.hpp), as
-- UE4SS's RegisterKeyBind did nothing for some players beside other mods (owner 2026-12-12)
local DEFAULT_MENU_KEY = "Ctrl+Shift+W"
local menu_key = DEFAULT_MENU_KEY
local menu_key_in_file = false -- the file is written once at start when it lacks the line, so players can find it

local function read_settings()
    for _, r in ipairs(ROWS) do current[r.key] = r.default end
    local f = io.open(SETTINGS, "r")
    if not f then return end
    for line in f:lines() do
        local k, v = line:match("^%s*([%w_]+)%s*=%s*(.-)%s*$")
        if k == "menu_key" then menu_key_in_file = true; if v ~= "" then menu_key = v end end
        if k and current[k] ~= nil then
            for _, r in ipairs(ROWS) do
                if r.key == k then for _, x in ipairs(r.values) do if x == v then current[k] = v end end end
            end
        end
    end
    f:close()
    current.force = "auto" -- "set the weather now" lasts until the game closes
    current.time_now = "auto" -- and a held time of day
end

local function write_settings()
    local tmp = SETTINGS .. ".tmp"
    local f = io.open(tmp, "w")
    if not f then log("could not write " .. SETTINGS) return end
    f:write("# Weather settings (the settings key in the game changes them)\n")
    f:write("# menu_key: the key that opens the settings, e.g. Ctrl+Shift+W, F8, Alt+W, Ctrl+F7\n")
    f:write("menu_key = " .. menu_key .. "\n")
    for _, r in ipairs(ROWS) do
        if r.key ~= "force" and r.key ~= "time_now" then f:write(r.key .. " = " .. current[r.key] .. "\n") end
    end
    f:close()
    os.remove(SETTINGS)
    os.rename(tmp, SETTINGS)
end

-- the helper takes settings from any thread (a queue, read at its safe point)
local function tell(key)
    if not WeatherNativeSetting then return false end
    WeatherNativeSetting(key, current[key])
    return true
end
local function tell_all()
    if not WeatherNativeSetting then return false end
    for _, r in ipairs(ROWS) do tell(r.key) end
    for _, k in ipairs(ALWAYS_ON) do WeatherNativeSetting(k, "1") end
    log("settings sent to the native helper")
    return true
end

-- ---- words ----
local L = game_lang.new({
    log = log,
    words = {
        title = { en = "Weather", ja = "天候" },
        prompt = { en = "Weather: left and right change a setting.",
            ja = "天候の設定（左右で切り替え）" },
        pick = { en = "%s. Now: %s. Choose a value.", ja = "%s（現在：%s）。選んでください。" },
        close = { en = "Close", ja = "閉じる" },
        enabled = { en = "Weather", ja = "天候" },
        rain = { en = "Rain", ja = "雨の頻度" },
        storms = { en = "Thunderstorms", ja = "雷雨" },
        flash = { en = "Lightning flashes", ja = "稲光" },
        volume = { en = "Weather sounds", ja = "天候の音量" },
        wet_outfits = { en = "Wet clothes in rain", ja = "雨で服が濡れる" },
        townsfolk = { en = "Fewer people in rain", ja = "雨の日は人通りが減る" },
        elements = { en = "Elements follow the weather", ja = "天候で属性が変化" },
        force = { en = "Weather now", ja = "現在の天候" },
        day_night = { en = "Day and night", ja = "昼と夜" },
        day_minutes = { en = "Length of a day", ja = "1日の長さ" },
        time_now = { en = "Time of day now", ja = "現在の時間帯" },
        night_lights = { en = "Headlights and Red XIII's flame at night", ja = "夜のヘッドライトとレッドXIIIの炎の明かり" },
        guiding_light_level = { en = "Guiding butterfly (U)", ja = "導きの蝶（U）" },
        f_normal = { en = "Normal", ja = "標準" }, f_bright = { en = "Bright", ja = "明るい" }, f_soft = { en = "Soft", ja = "弱い" },
        m30 = { en = "30 minutes", ja = "30分" }, m60 = { en = "1 hour", ja = "1時間" }, m120 = { en = "2 hours", ja = "2時間" },
        t_morning = { en = "Morning", ja = "朝" }, t_day = { en = "Day", ja = "昼" }, t_sunset = { en = "Evening", ja = "夕方" },
        t_night = { en = "Night", ja = "夜" },
        on = { en = "On", ja = "オン" }, off = { en = "Off", ja = "オフ" },
        normal = { en = "Normal", ja = "標準" }, wet = { en = "Often", ja = "多い" }, dry = { en = "Rarely", ja = "少ない" },
        full = { en = "Full", ja = "最大" }, half = { en = "Half", ja = "半分" }, low = { en = "Low", ja = "弱い" },
        p100 = { en = "100%", ja = "100%" }, p75 = { en = "75%", ja = "75%" }, p50 = { en = "50%", ja = "50%" },
        p25 = { en = "25%", ja = "25%" }, p0 = { en = "0%", ja = "0%" },
        auto = { en = "Changes by itself", ja = "自動" },
        w_clear = { en = "Clear", ja = "快晴" }, w_fair = { en = "Fair", ja = "晴れ" }, w_cloudy = { en = "Cloudy", ja = "くもり" },
        w_overcast = { en = "Overcast", ja = "曇天" }, w_mist = { en = "Mist", ja = "霧" }, w_drizzle = { en = "Drizzle", ja = "小雨" },
        w_rain = { en = "Rain", ja = "雨" }, w_heavy = { en = "Heavy rain", ja = "大雨" }, w_storm = { en = "Thunderstorm", ja = "雷雨" },
        w_sand = { en = "Sandstorm", ja = "砂嵐" }, w_seamist = { en = "Sea mist", ja = "海霧" },
    },
})

local function value_word(r)
    for i, v in ipairs(r.values) do if v == current[r.key] then return L:t(r.words[i]) end end
    return current[r.key]
end

-- ---- the window (game thread only) ----
local PAUSE_MENU = 2 -- EEndMenuMessageWindowFlags.PauseMenu
local window, paused = nil, false
local window_kind, values_row = nil, nil -- "main" (the settings) or "values" (one setting's values)
local open_requested = false
local pending, pending_at = {}, 0 -- settings stepped with left/right, told and saved once the keys rest

local function valid(o) return o ~= nil and o.IsValid and o:IsValid() end

local function pause(on)
    local statics = StaticFindObject("/Script/Engine.Default__GameplayStatics")
    if not valid(statics) then return end
    local context = FindFirstOf("PlayerController")
    if not valid(context) then return end
    -- Photo mode (or another menu) may have paused the game already: then it is theirs to resume, and Close must not
    -- set the game running under photo mode.
    if on then
        local okp, already = pcall(function() return statics:IsGamePaused(context) end)
        if okp and already then paused = false return end
    end
    local ok = pcall(function() statics:SetGamePaused(context, on) end)
    paused = on and ok
end

local function index_of(r)
    for j, v in ipairs(r.values) do if v == current[r.key] then return j end end
    return 1
end

local function flush()
    if next(pending) == nil then return end
    for key in pairs(pending) do
        tell(key)
        log("setting " .. key .. " = " .. current[key])
    end
    pending = {}
    write_settings()
end

-- the native helper's sideways keys: armed with each row's name, words and current value while the settings show
local function address_of(w)
    local ok, a = pcall(function() return w:GetAddress() end)
    return ok and type(a) == "number" and a or 0
end

-- (a failure here only loses the sideways keys for this window: never the window itself)
local function arm(on, focus)
    if not WeatherNativeMenuArm then return end
    local ok, err = pcall(function()
        if not on then WeatherNativeMenuArm(false, 0, 0, 0, 0) return end
        for i, r in ipairs(ROWS) do
            local words = {}
            for j, w in ipairs(r.words) do words[j] = L:t(w) end
            WeatherNativeMenuRow(i, L:t(r.key), index_of(r), table.unpack(words))
        end
        WeatherNativeMenuArm(true, #ROWS, focus or 0, address_of(window), 0)
    end)
    if not ok then log("sideways keys: " .. tostring(err)) end
end

-- the native helper's report: "focus=N;row=value;...;buttons=<full names, | between>;"
local function poll_native()
    if not WeatherNativeMenuPoll then return nil end
    local ok, s = pcall(WeatherNativeMenuPoll)
    if not ok or type(s) ~= "string" then return nil end
    return s
end

-- (The native helper puts the cursor back on the row, or on a list's current value: settings_menu.hpp FocusRow.)

local function sideways(s)
    if not s then return end
    for row, v in s:gmatch("(%d+)=(%d+);") do
        local r = ROWS[tonumber(row)]
        local val = r and r.values[tonumber(v)]
        if val then
            current[r.key] = val
            pending[r.key] = true
            pending_at = os.clock()
        end
    end
end

local function show(prompt, labels)
    local menu = StaticFindObject("/Script/EndGame.Default__EndMenuAPI")
    local api = StaticFindObject("/Script/EndGame.Default__EndBattleAPI")
    local context = valid(api) and api:GetPartyLeader() or nil
    if not valid(menu) or not valid(context) then log("window: menu API or party leader not found") return nil end
    local ok, w = pcall(function() return menu:ShowMessageWindow(context, prompt, labels, PAUSE_MENU) end)
    if ok and valid(w) then return w end
    log("window: could not open (" .. tostring(w) .. ")")
    return nil
end

local function close_all(hide)
    arm(false)
    if hide and window then
        local menu = StaticFindObject("/Script/EndGame.Default__EndMenuAPI")
        if valid(menu) then pcall(function() menu:HideMessageWindow(window) end) end
    end
    window, window_kind, values_row = nil, nil, nil
    flush()
    if paused then pause(false) end
end

local function open_main(focus)
    local labels = {}
    for i, r in ipairs(ROWS) do labels[i] = L:t(r.key) .. ": " .. value_word(r) end
    labels[#labels + 1] = L:t("close")
    window = show(L:t("prompt"), labels)
    if not window then close_all(false) return end
    window_kind = "main"
    if not paused then pause(true) end
    arm(true, focus)
end

local function open_values(i)
    local r = ROWS[i]
    local labels = {}
    for j, w in ipairs(r.words) do labels[j] = L:t(w) end
    window = show(string.format(L:t("pick"), L:t(r.key), value_word(r)), labels)
    if not window then close_all(false) return end
    window_kind, values_row = "values", i
    -- the cursor on the value it has now
    if WeatherNativeMenuArm then pcall(WeatherNativeMenuArm, true, 0, index_of(r), address_of(window), 1) end
end

-- The window has no Back: Esc reaches the field and opens the game's Main Menu under it (game test 2026-12-11).
-- When that happens, close the window as if Close was chosen; the Main Menu stays for the player to close.
-- The Main Menu is one widget the game keeps for the whole session (MainMenu_Base_C_2 under the game instance), so it is
-- looked up once and kept: FindAllOf walks every object in the game, 130-220 ms, and polling it every 250 ms while the
-- window was open made the game stutter (game test 2026-12-11).
local main_menu, main_menu_looked = nil, -1000
local function main_menu_open()
    if not valid(main_menu) then
        local now = os.clock()
        if now - main_menu_looked < 30 then return false end
        main_menu_looked = now
        main_menu = nil
        for _, o in ipairs(FindAllOf("MainMenu_Base_C") or {}) do
            local ok, default = pcall(function() return o:GetFullName():find("Default__", 1, true) ~= nil end)
            if ok and not default then main_menu = o break end
        end
        if not main_menu then return false end
    end
    local ok, shown = pcall(function() return main_menu:IsVisible() end)
    return ok and shown == true
end

local function poll_window()
    local menu = StaticFindObject("/Script/EndGame.Default__EndMenuAPI")
    if not valid(menu) then close_all(false) return end
    if main_menu_open() then
        log("window closed: the game's Main Menu opened (Esc)")
        close_all(true)
        return
    end
    local s = poll_native()
    if window_kind == "main" then
        sideways(s)
        if next(pending) ~= nil and os.clock() - pending_at >= 0.6 then flush() end
    end
    local okc, closed = pcall(function() return menu:IsMessageWindowClosed(window) end)
    if not okc then close_all(false) return end
    if closed ~= true then return end
    local oks, chosen = pcall(function() return menu:GetMessageWindowSelectedIndex(window) end)
    window = nil
    local i = oks and type(chosen) == "number" and chosen + 1 or nil
    arm(false)
    if window_kind == "main" then
        flush()
        if i and ROWS[i] then open_values(i) else close_all(false) end -- a setting, or Close (or Back)
    else
        local r = ROWS[values_row]
        local v = r and i and r.values[i]
        if v and v ~= current[r.key] then
            current[r.key] = v
            tell(r.key)
            write_settings()
            log("setting " .. r.key .. " = " .. v)
        end
        open_main(values_row) -- back to the settings, on the same row
    end
end

-- ---- start ----
read_settings()
if not menu_key_in_file then write_settings() end
gate.start(log)
local told = false
local waited, helper_missing_said = 0, false
LoopAsync(250, function()
    if not told then
        told = tell_all()
        -- The helper is a C++ mod built for one UE4SS interface (official 3.0.1, commit c0a8d4c). On another build
        -- UE4SS cannot load it, nothing of the weather runs and the settings key does nothing (player report,
        -- 2026-12-15: a later UE4SS build that also calls itself 3.0.1). Said once, 15 s in.
        if not told and not helper_missing_said then
            waited = waited + 1
            if waited >= 60 then
                helper_missing_said = true
                log("the native helper (WeatherNative) is not loaded, so the weather does not run and the settings key does nothing. "
                    .. "Check that mods.txt has \"WeatherNative : 1\" above \"Weather : 1\", and that UE4SS is the official 3.0.1 "
                    .. "(UE4SS.log starts with \"Git SHA #c0a8d4c\"); other UE4SS builds cannot load this helper. See the README.")
            end
        end
        if told and WeatherNativeMenuKey then
            local got = WeatherNativeMenuKey(menu_key)
            if got == "" then
                log("menu_key \"" .. menu_key .. "\" is not a key this mod knows; " .. DEFAULT_MENU_KEY .. " opens the settings")
                WeatherNativeMenuKey(DEFAULT_MENU_KEY)
            else
                log(got .. " opens and closes the settings")
            end
        end
    end
    if WeatherNativeMenuWanted and WeatherNativeMenuWanted() then open_requested = true end
    if (open_requested or window) and gate.ready then
        gate.run(function()
            if WeatherNativeOnGameThread and not WeatherNativeOnGameThread() then return end
            if open_requested then
                -- the same chord opens and closes the window (owner, 2026-12-11)
                open_requested = false
                if not window then open_main(0) else close_all(true) end
            elseif window then
                poll_window()
            end
        end)
    end
    return false
end)

log("Weather " .. VERSION .. " loaded")

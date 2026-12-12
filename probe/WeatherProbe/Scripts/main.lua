-- WeatherProbe (dev only, probes 1 and 2). Never ship.
-- Probe 2: any command p2_<name> runs <mod>/p2_<name>.lua on the game thread (dev/probe2/ in the repo); assets come
-- from the native helper WeatherNative (WeatherNativeLoad), never from a Lua load.
--
-- Commands: write one word per line to <mod>/cmd.txt; the loop reads it once a second (off the game thread),
-- empties it and runs each command in one game-thread call. Results go to <mod>/probe-log.txt.
--
--   status            pawn, camera, camera-manager root, sky objects found
--   rainA / rainB     toggle the Nibel field rain / the cutscene "Field_Rain" on the camera-manager root
--   rainA_pawn        toggle the Nibel rain on Cloud's root instead
--   snd1 / snd2       toggle Mp2660_NIBLM_Rain_01 / Fd2610_Rain as a 2D sound
--   snd1_att          toggle Mp2660 attached to Cloud (3D, its own attenuation)
--   scan              find the loaded sky's sun, post-process volume and height fogs (one search each)
--   overcast1         sun 1/7, exposure -13.0, sky texture T_GrassSky_Day-Cloud3
--   overcast2         the same with T_MidgrSky_DayRain_1040_3010_4160
--   overcast_norefresh  overcast1 values without the fog visibility refresh
--   fog5 / fog20      height fog density x5 / x20
--   clear             put every scanned value back exactly
--   shelter           trace 30 m up from the camera and log what it hits
local MOD_DIR = package.path:match("([^;]*[\\/]WeatherProbe[\\/])[Ss]cripts[\\/]%?%.lua")
    or (debug.getinfo(1, "S").source:match("^@(.*[\\/])[Ss]cripts[\\/]")) or ""
package.path = MOD_DIR .. "Scripts/?.lua;" .. package.path
local gate = require("game_thread_gate")

local log_file
local function log(line)
    log_file = log_file or io.open(MOD_DIR .. "probe-log.txt", "a")
    if log_file then
        log_file:write(os.date("!%Y-%m-%dT%H:%M:%SZ "), string.format("%.3f ", os.clock()), line, "\n")
        log_file:flush()
    end
end
print("[WeatherProbe] loaded from " .. MOD_DIR .. "\n")
log("loaded")

local function safe(f, ...) local ok, v = pcall(f, ...) if ok then return v end return nil end
local function valid(o) return o ~= nil and safe(function() return o:IsValid() end) == true end
local function name(o) if not valid(o) then return "-" end return safe(function() return o:GetFullName() end) or "?" end
local function v3(v)
    if v == nil then return "nil" end
    local x, y, z = safe(function() return v.X end), safe(function() return v.Y end), safe(function() return v.Z end)
    if type(x) ~= "number" then return "?" end
    return string.format("(%.0f,%.0f,%.0f)", x, y, z)
end

local S = {controller = nil, fx = {}, snd = {}, sky = nil, saved = nil}

pcall(RegisterHook, "/Script/Engine.PlayerController:ClientRestart", function() end, function(self)
    local c = safe(function() return self:get() end)
    if valid(c) then S.controller = c end
    S.sky, S.saved = nil, nil -- objects of the old area may be gone
    log("ClientRestart")
    -- dev only: onrestart.lua runs here, on the game thread, the one place this probe loads assets (2026-12-11:
    -- a load from an ExecuteInGameThread callback crashed the game; this game runs those on worker threads too)
    local f = loadfile(MOD_DIR .. "onrestart.lua")
    if f then
        S.loading_ok = true
        local ok, e = pcall(f)
        S.loading_ok = false
        log("onrestart ok=" .. tostring(ok) .. (ok and "" or (" " .. tostring(e))))
    end
end)
gate.start(log)

local function pawn()
    local p = S.controller and safe(function() return S.controller.Pawn end)
    if not valid(p) then return nil end
    local class = safe(function() return p:GetClass():GetFName():ToString() end) or ""
    if class:match("^PC%d%d%d%d") or class:match("^VE%d%d%d%d") then return p end
    return nil
end
local function manager() return S.controller and safe(function() return S.controller.PlayerCameraManager end) end

-- UE4SS LoadAsset returns nothing for these assets (they are not in the cooked asset registry), so build the
-- asset record ourselves and let AssetRegistryHelpers.GetAsset load it by object path (LoadObject).
-- Nothing holds the result: use it in the same call, or it may be garbage-collected.
local function load(path, cls)
    local o = safe(StaticFindObject, path)
    if valid(o) then return o, "found" end
    if not S.loading_ok then return nil, "not resident; loads only in onrestart.lua (ClientRestart)" end
    local pkg = path:match("^(.*)%.")
    local pp, asset = pkg:match("^(.*)/([^/]+)$")
    local helpers = StaticFindObject("/Script/AssetRegistry.Default__AssetRegistryHelpers")
    local t = os.clock()
    local ok, r = pcall(function()
        return helpers:GetAsset({ObjectPath = FName(path), PackageName = FName(pkg), PackagePath = FName(pp),
            AssetName = FName(asset), AssetClass = FName(cls or "Object")})
    end)
    return (ok and valid(r)) and r or nil, string.format("loaded %.0f ms", (os.clock() - t) * 1000)
end

local NIAGARA = "/Script/Niagara.Default__NiagaraFunctionLibrary"
local FX = {
    rainA = "/Game/Effect/Field/2660-NIBLM/Particle/FX_2660-NIBLM_Rain_01.FX_2660-NIBLM_Rain_01",
    rainB = "/Game/Effect/Cut/0000-COMON/EV_COMON_1030/Particle/FX_EV_COMON_1030_Field_Rain_01.FX_EV_COMON_1030_Field_Rain_01",
}
local function toggle_fx(key, path, attach_to)
    local cur = S.fx[key]
    if cur then
        S.fx[key] = nil
        if valid(cur) then
            safe(function() cur:Deactivate() end)
            safe(function() cur:K2_DestroyComponent(cur) end)
        end
        log(key .. " off")
        return
    end
    local sys, how = load(path, "NiagaraSystem")
    if not valid(sys) then log(key .. " FAILED: system not loaded (" .. how .. ")") return end
    local parent
    if attach_to == "pawn" then parent = safe(function() return pawn().RootComponent end)
    else parent = safe(function() return manager().RootComponent end) end
    if not valid(parent) then log(key .. " FAILED: no parent " .. tostring(attach_to)) return end
    local lib = StaticFindObject(NIAGARA)
    local t = os.clock()
    local comp = safe(function()
        return lib:SpawnSystemAttached(sys, parent, FName("None"), {X = 0, Y = 0, Z = 0}, {Pitch = 0, Yaw = 0, Roll = 0},
            0, false, true, 0, false) -- KeepRelativeOffset, no auto destroy, auto activate, no pooling, no cull check
    end)
    log(string.format("%s %s on %s (%s): %s spawn %.1f ms; parent at %s, camera at %s", key, how, attach_to or "camera",
        name(parent), valid(comp) and name(comp) or "NO COMPONENT", (os.clock() - t) * 1000,
        v3(safe(function() return parent:K2_GetComponentLocation() end)),
        v3(safe(function() return manager():GetCameraLocation() end))))
    if valid(comp) then S.fx[key] = comp end
end

local SND = {
    snd1 = "/Game/Sound/SE/Field/2660-NIBLM/Mp2660_NIBLM_Rain_01.Mp2660_NIBLM_Rain_01",
    snd2 = "/Game/Sound/SE/Field/2610-NIBLT/Fd2610_Rain.Fd2610_Rain",
}
local function toggle_snd(key, path, attached)
    local cur = S.snd[key]
    if cur then
        S.snd[key] = nil
        if valid(cur) then safe(function() cur:Stop() end) safe(function() cur:K2_DestroyComponent(cur) end) end
        log(key .. " off")
        return
    end
    local sound, how = load(path, "SQEXSEADSound")
    if not valid(sound) then log(key .. " FAILED: sound not loaded (" .. how .. ")") return end
    local p = pawn()
    if not p then log(key .. " FAILED: no pawn") return end
    local sead = StaticFindObject("/Script/SQEXSEAD.Default__SQEXSEADStatics")
    local comp, err
    if attached then
        local ok, r = pcall(function()
            return sead:SpawnSoundAttached(sound, p.RootComponent, 0, 0.0, 0, 0.0, 0, FName("None"), {X = 0, Y = 0, Z = 0},
                {Pitch = 0, Yaw = 0, Roll = 0}, 0, false, false, false, 1.0, 1.0, 0.0, nil, nil, false, false, 1.0, 0, 0)
        end)
        comp, err = ok and r or nil, (not ok) and r or nil
    else
        local ok, r = pcall(function()
            return sead:SpawnSound2D(p, sound, 0, 0.0, 1.0, 1.0, 0.0, nil, false, false, false, 1.0, 0, 0)
        end)
        comp, err = ok and r or nil, (not ok) and r or nil
    end
    local playing = valid(comp) and safe(function() return comp:IsPlaying() end)
    log(string.format("%s %s %s: %s playing=%s duration=%s err=%s", key, how, attached and "attached" or "2D", name(comp),
        tostring(playing), tostring(safe(function() return sound.Duration end)), tostring(err)))
    if valid(comp) then S.snd[key] = comp end
end

-- The loaded sky: only objects in a "...Sky_..." lighting sublevel (one search per class, at most once per area).
local function scan()
    local sky = {suns = {}, pps = {}, fogs = {}}
    local t = os.clock()
    for _, c in ipairs(FindAllOf("DirectionalLightComponent") or {}) do
        local n = name(c)
        if n:match("Sky_") then table.insert(sky.suns, c) log("  sun " .. n .. " intensity " .. tostring(safe(function() return c.Intensity end))) end
    end
    for _, a in ipairs(FindAllOf("PostProcessVolume") or {}) do
        local n = name(a)
        if n:match("Sky_") then
            table.insert(sky.pps, a)
            log("  pp " .. n .. " exposure " .. tostring(safe(function() return a.Settings.ExposureBias end)) ..
                " unbound " .. tostring(safe(function() return a.bUnbound end)))
        end
    end
    local fogs = FindAllOf("ExponentialHeightFogComponent") or {}
    local levels = {}
    for _, c in ipairs(fogs) do
        local n = name(c)
        local lvl = n:match("/([^/:]+):PersistentLevel") or "?"
        levels[lvl] = (levels[lvl] or 0) + 1
        if n:match("Sky_") then table.insert(sky.fogs, c) end
    end
    for l, k in pairs(levels) do log("  fog level " .. l .. " x" .. k) end
    if sky.fogs[1] then
        local f = sky.fogs[1]
        log("  fog[1] " .. name(f) .. " density " .. tostring(safe(function() return f.ContextA.DensityBasis end)) ..
            " falloff " .. tostring(safe(function() return f.ContextA.DensityFalloff end)) ..
            " texture " .. name(safe(function() return f.Environment.Texture end)) ..
            " bias " .. tostring(safe(function() return f.Environment.TextureExposureBias end)))
    end
    log(string.format("scan: %d suns, %d post-process, %d of %d fogs in sky levels, %.0f ms", #sky.suns, #sky.pps,
        #sky.fogs, #fogs, (os.clock() - t) * 1000))
    S.sky = sky
    -- the exact values to put back
    if not S.saved then
        local saved = {suns = {}, pps = {}, fogs = {}}
        for i, c in ipairs(sky.suns) do saved.suns[i] = safe(function() return c.Intensity end) end
        for i, a in ipairs(sky.pps) do saved.pps[i] = safe(function() return a.Settings.ExposureBias end) end
        for i, c in ipairs(sky.fogs) do
            saved.fogs[i] = {d = safe(function() return c.ContextA.DensityBasis end),
                t = safe(function() return c.Environment.Texture end)}
        end
        S.saved = saved
    end
end

local function refresh_fogs()
    local t = os.clock()
    for _, c in ipairs(S.sky.fogs) do
        safe(function() c:SetVisibility(false, false) end)
        safe(function() c:SetVisibility(true, false) end)
    end
    log(string.format("  fog refresh %d components %.1f ms", #S.sky.fogs, (os.clock() - t) * 1000))
end

local function overcast(texture_path, refresh)
    if not S.sky then scan() end
    local t = os.clock()
    for i, c in ipairs(S.sky.suns) do
        local base = S.saved.suns[i]
        if base then safe(function() c:SetIntensity(base / 7) end) end
        log("  sun " .. i .. " intensity now " .. tostring(safe(function() return c.Intensity end)))
    end
    for i, a in ipairs(S.sky.pps) do
        local ok, err = pcall(function() a.Settings.ExposureBias = -13.0 end)
        log("  pp " .. i .. " exposure now " .. tostring(safe(function() return a.Settings.ExposureBias end)) ..
            (ok and "" or (" err " .. tostring(err))))
    end
    if texture_path then
        local tex, how = load(texture_path, "Texture2D")
        log("  sky texture " .. name(tex) .. " " .. how)
        if valid(tex) then
            local n, first_err = 0, nil
            for _, c in ipairs(S.sky.fogs) do
                local ok, err = pcall(function() c.Environment.Texture = tex end)
                if ok then n = n + 1 elseif not first_err then first_err = err end
            end
            log("  fog textures set " .. n .. "/" .. #S.sky.fogs .. " readback " ..
                name(S.sky.fogs[1] and safe(function() return S.sky.fogs[1].Environment.Texture end)) ..
                (first_err and (" err " .. tostring(first_err)) or ""))
        end
    end
    if refresh then refresh_fogs() end
    log(string.format("overcast applied %.1f ms", (os.clock() - t) * 1000))
end

local function fog(mult)
    if not S.sky then scan() end
    local t = os.clock()
    for i, c in ipairs(S.sky.fogs) do
        local base = S.saved.fogs[i] and S.saved.fogs[i].d
        if base then pcall(function() c.ContextA.DensityBasis = base * mult end) end
    end
    log("  fog[1] density now " .. tostring(S.sky.fogs[1] and safe(function() return S.sky.fogs[1].ContextA.DensityBasis end)))
    refresh_fogs()
    log(string.format("fog x%d applied %.1f ms", mult, (os.clock() - t) * 1000))
end

local function clear()
    if not (S.sky and S.saved) then log("clear: nothing scanned") return end
    for i, c in ipairs(S.sky.suns) do if S.saved.suns[i] then safe(function() c:SetIntensity(S.saved.suns[i]) end) end end
    for i, a in ipairs(S.sky.pps) do if S.saved.pps[i] then pcall(function() a.Settings.ExposureBias = S.saved.pps[i] end) end end
    for i, c in ipairs(S.sky.fogs) do
        local s = S.saved.fogs[i]
        if s then
            pcall(function() c.ContextA.DensityBasis = s.d end)
            if s.t then pcall(function() c.Environment.Texture = s.t end) end
        end
    end
    refresh_fogs()
    log("clear: sun " .. tostring(S.sky.suns[1] and safe(function() return S.sky.suns[1].Intensity end)) ..
        " exposure " .. tostring(S.sky.pps[1] and safe(function() return S.sky.pps[1].Settings.ExposureBias end)) ..
        " fog tex " .. name(S.sky.fogs[1] and safe(function() return S.sky.fogs[1].Environment.Texture end)))
end

local function shelter()
    local m = manager()
    local loc = m and safe(function() return m:GetCameraLocation() end)
    if not loc then log("shelter: no camera") return end
    local kis = StaticFindObject("/Script/Engine.Default__KismetSystemLibrary")
    local start = {X = loc.X, Y = loc.Y, Z = loc.Z + 50}
    local stop = {X = loc.X, Y = loc.Y, Z = loc.Z + 3000}
    local hit = {}
    local t = os.clock()
    local ok, r = pcall(function()
        return kis:LineTraceSingle(pawn(), start, stop, 0, false, {}, 0, hit, true,
            {R = 1, G = 0, B = 0, A = 1}, {R = 0, G = 1, B = 0, A = 1}, 0.0)
    end)
    local actor = safe(function() return hit.Actor:Get() end) or safe(function() return hit.HitObjectHandle.Actor:Get() end)
    log(string.format("shelter: ok=%s hit=%s distance=%s actor=%s %.1f ms", tostring(ok), tostring(r),
        tostring(safe(function() return hit.Distance end)), name(actor), (os.clock() - t) * 1000))
end

local function status()
    local p, m = pawn(), manager()
    log(string.format("status pawn %s at %s; camera %s root %s at %s; fx %s; sky scanned %s", name(p),
        v3(p and safe(function() return p:K2_GetActorLocation() end)), v3(m and safe(function() return m:GetCameraLocation() end)),
        name(m and safe(function() return m.RootComponent end)),
        v3(m and safe(function() return m.RootComponent:K2_GetComponentLocation() end)),
        (S.fx.rainA and "A " or "") .. (S.fx.rainB and "B" or ""), tostring(S.sky ~= nil)))
end

local COMMANDS = {
    status = status,
    rainA = function() toggle_fx("rainA", FX.rainA) end,
    rainB = function() toggle_fx("rainB", FX.rainB) end,
    rainA_pawn = function() toggle_fx("rainA_pawn", FX.rainA, "pawn") end,
    snd1 = function() toggle_snd("snd1", SND.snd1) end,
    snd2 = function() toggle_snd("snd2", SND.snd2) end,
    snd1_att = function() toggle_snd("snd1_att", SND.snd1, true) end,
    scan = function() S.sky = nil scan() end,
    overcast1 = function() overcast("/Game/Lighting/SkyTexture/T_GrassSky_Day-Cloud3.T_GrassSky_Day-Cloud3", true) end,
    overcast2 = function() overcast("/Game/Lighting/SkyTexture/T_MidgrSky_DayRain_1040_3010_4160.T_MidgrSky_DayRain_1040_3010_4160", true) end,
    overcast_norefresh = function() overcast("/Game/Lighting/SkyTexture/T_GrassSky_Day-Cloud3.T_GrassSky_Day-Cloud3", false) end,
    overcast_light = function() overcast(nil, false) end,
    fog5 = function() fog(5) end,
    fog20 = function() fog(20) end,
    clear = clear,
    shelter = shelter,
}

-- dev only: run live.lua on the game thread, with the probe's helpers in the global WP
WP = {S = S, log = log, safe = safe, valid = valid, name = name, load = load, manager = manager, pawn = pawn, v3 = v3,
    scan = scan, refresh_fogs = refresh_fogs, MOD_DIR = MOD_DIR, COMMANDS = COMMANDS, gate = gate}
COMMANDS.live = function()
    local f, err = loadfile(MOD_DIR .. "live.lua")
    if not f then log("live: load error " .. tostring(err)) return end
    local ok, e = pcall(f)
    if not ok then log("live: ERROR " .. tostring(e)) end
end

local CMD = MOD_DIR .. "cmd.txt"
LoopAsync(1000, function()
    local f = io.open(CMD, "r")
    if not f then return false end
    local text = f:read("*a")
    f:close()
    if text == nil or text:match("^%s*$") then return false end
    local w = io.open(CMD, "w") if w then w:close() end
    local list = {}
    for word in text:gmatch("[%w_]+") do table.insert(list, word) end
    -- ExecuteInGameThread sometimes runs on a worker thread in this game (probe 2): with the native helper loaded,
    -- run the commands only when WeatherNativeOnGameThread() says so, re-queuing until then (up to 300 tries).
    local tries = 0
    local function run_list()
        tries = tries + 1
        if WeatherNativeOnGameThread and not WeatherNativeOnGameThread() then
            if tries < 300 then gate.run(run_list) else log("never reached the game thread; dropped " .. text) end
            return
        end
        if tries > 1 then log("on the game thread after " .. tries .. " tries") end
        for _, word in ipairs(list) do
            local fn = COMMANDS[word]
            if not fn and (word:match("^p2_") or word:match("^c_")) then
                -- probe 2 (dev): <mod>/<word>.lua, run on the game thread
                local f, err = loadfile(MOD_DIR .. word .. ".lua")
                fn = f or function() error("load error " .. tostring(err)) end
            end
            if not fn then log("unknown command " .. word)
            else
                log("> " .. word)
                local ok, err = pcall(fn)
                if not ok then log(word .. " ERROR " .. tostring(err)) end
            end
        end
    end
    if not gate.run(run_list) then log("game thread not open yet; dropped " .. text) end
    return false
end)

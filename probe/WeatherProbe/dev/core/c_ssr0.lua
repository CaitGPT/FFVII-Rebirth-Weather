-- wet-outfit specks test: screen-space reflections off (0)
local k = StaticFindObject("/Script/Engine.Default__KismetSystemLibrary")
local pc = FindFirstOf("PlayerController")
if not _G.WP_SSR then _G.WP_SSR = k:GetConsoleVariableIntValue("r.SSR.Quality") end
local want = ("0" == "0") and 0 or _G.WP_SSR
k:ExecuteConsoleCommand(pc, "r.SSR.Quality " .. tostring(want), nil)
WP.log("c_ssr0 r.SSR.Quality was " .. tostring(_G.WP_SSR) .. ", now " .. tostring(k:GetConsoleVariableIntValue("r.SSR.Quality")))

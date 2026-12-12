-- wet-outfit specks test: screen-space reflections off (back)
local k = StaticFindObject("/Script/Engine.Default__KismetSystemLibrary")
local pc = FindFirstOf("PlayerController")
if not _G.WP_SSR then _G.WP_SSR = k:GetConsoleVariableIntValue("r.SSR.Quality") end
local want = ("back" == "0") and 0 or _G.WP_SSR
k:ExecuteConsoleCommand(pc, "r.SSR.Quality " .. tostring(want), nil)
WP.log("c_ssrback r.SSR.Quality was " .. tostring(_G.WP_SSR) .. ", now " .. tostring(k:GetConsoleVariableIntValue("r.SSR.Quality")))

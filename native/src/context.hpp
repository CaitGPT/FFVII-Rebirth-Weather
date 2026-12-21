// Context: where the player is and whether the mod may change the weather, read 4 times a second at the safe point.
//
// Owner rule (2026-12-11): the weather differs from the game's own only while fast travel is available. The area map
// decides that from three story flags (research free-roam-and-regions.md): stfWorldMap_FastTravel_Release on,
// stfWorldMap_FastTravel_Prohibition and _Prohibition2 off; the map itself must be released (stfComn_Release_AreaMap).
// The flags are read through the game's own reflected IsStoryFlag, never from the save bytes.
// Location (GetCurrentLocation_End2), battle and the menu lock are only read while a player pawn exists: those
// functions read globals without a null check and crashed the game during start-up (harness, teleport.lua).
//
// Cutscenes: the story flags can say free roam through a story scene (game test 2026-12-12: the Chapter 12 opening
// from Chapter Select set the fast-travel lock only when it gave the player control, two minutes later, and our rain
// and wet clothes were in the scene). So every 0.5 s GetAllActorsOfClass(LevelSequenceActor) (the engine's per-class
// list, not a walk of every object) lists the sequence actors; one whose player is a cinema player
// (EndCinemaSequencePlayer, the game's event scenes; the harness's exporter tells them apart the same way) and is
// playing or paused means a scene, and the weather is the game's.
#pragma once
#include "slow.hpp"
#include "reflect.hpp"
#include <Unreal/FMemory.hpp>

#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>

namespace WeatherNative
{
    void Log(const std::string& line);
    double Now();
}

namespace WeatherNative::Context
{
    // Test knob (settings.txt "test_ignore_story_lock 1", not in the window): weather through the story locks on fast
    // travel, to see the sea climate at the Chapter 12 start on the Tiny Bronco.
    inline bool ignore_story_lock = false;
    using namespace R;

    struct State
    {
        bool ok = false;               // the functions were found
        bool pawn = false;
        bool release = false, prohibit = false, prohibit2 = false, area_map = false;
        bool vr = false, bronco = false, demo = false;
        bool battle = false, ocean = false, menu = true;
        bool scene = false;            // an event scene (cinema sequence) plays or is paused
        std::string location;
        bool free_roam = false;        // the owner's rule, plus VR and demo mode
    };

    std::mutex mutex;
    State shared;                      // copy for Lua
    State cur;                         // game thread
    double last = 0;
    std::string why_off = "not read yet";

    struct RawArr { UObject** data; int32_t num, max; };

    // Whether a cinema sequence plays or is paused. The world context is the player pawn.
    bool Scene(UObject* world_context)
    {
        static Ref statics, seq_cls;
        if (!statics.Get()) statics.Set(Find(STR("/Script/Engine.Default__GameplayStatics")));
        if (!seq_cls.Get()) seq_cls.Set(Find(STR("/Script/LevelSequence.LevelSequenceActor")));
        if (!statics.Get() || !seq_cls.Get() || !world_context) return false;
        const Result r = Call(statics.Get(), L"GetAllActorsOfClass", {O(L"WorldContextObject", world_context), O(L"ActorClass", seq_cls.Get())});
        const uint8_t* p = r.called ? r.Param(L"OutActors", 16) : nullptr;
        if (!p) return false;
        RawArr a;
        std::memcpy(&a, p, sizeof(a));
        bool scene = false;
        for (int32_t i = 0; i < a.num && a.data && i < 4096 && !scene; ++i) {
            UObject* actor = a.data[i];
            if (!actor) continue;
            UObject** player = ObjectField(actor, L"SequencePlayer");
            if (!player || !*player) continue;
            const std::wstring cls = (*player)->GetClassPrivate()->GetName();
            if (cls.find(L"Cinema") == std::wstring::npos) continue;
            scene = Call(*player, L"IsPlaying", {}).Bool() || Call(*player, L"IsPaused", {}).Bool();
        }
        if (a.data) FMemory::Free(a.data);
        return scene;
    }

    bool Flag(UObject* api, const wchar_t* name)
    {
        auto r = Call(api, L"IsStoryFlag", {N(L"StoryFlagId", name)});
        return r.Bool();
    }

    // world: any object in the world (the camera manager), which a scene has when the player pawn is gone
    void Update(UObject* pawn, UObject* world)
    {
        const double now = Now();
        if (now - last < 0.25) return;
        last = now;
        static Ref db, sys, field;
        if (!db.Get()) db.Set(Find(STR("/Script/EndGame.Default__EndDataBaseAPI")));
        if (!sys.Get()) sys.Set(Find(STR("/Script/EndGame.Default__EndSystemAPI")));
        if (!field.Get()) field.Set(Find(STR("/Script/EndGame.Default__EndFieldAPI")));
        State s;
        s.ok = db.Get() && FindFunction(db.Get(), L"IsStoryFlag");
        s.pawn = pawn != nullptr;
        if (s.ok) {
            UObject* d = db.Get();
            Slow s_("context: story flags");
            s.release = Flag(d, L"stfWorldMap_FastTravel_Release");
            s.prohibit = Flag(d, L"stfWorldMap_FastTravel_Prohibition");
            s.prohibit2 = Flag(d, L"stfWorldMap_FastTravel_Prohibition2");
            s.area_map = Flag(d, L"stfComn_Release_AreaMap");
            // (the Shinra Manor's simulator has its own flag: Simulator Stages' research, VR-STAGE-AND-ARENAS.md)
            s.vr = Flag(d, L"stfCmn_IsInVR_EASTC") || Flag(d, L"stfCmn_IsInVR_WESTC") || Flag(d, L"stfStory_NIBL_VR_on");
            s.bronco = Flag(d, L"stfMg_TinyBronco_RideON");
            s.demo = Flag(d, L"stfCmn_IsMediaDemoMode") || Flag(d, L"stfCmn_IsDemoMode_WorldMap");
        }
        if (pawn && sys.Get()) {
            Slow s_("context: location");
            auto r = Call(sys.Get(), L"GetCurrentLocation_End2", {});
            if (r.called && r.ret && r.ret->GetElementSize() == int(sizeof(FName))) {
                FName n = *reinterpret_cast<const FName*>(r.params.data() + r.ret->GetOffset_Internal());
                s.location = Narrow(n.ToString());
            }
            { Slow s2_("context: ocean"); s.ocean = Call(sys.Get(), L"IsInOceanLocation_End2", {}).Bool(); }
        }
        {
            // with or without a pawn: the Chapter 13 opening plays with none (game test 2026-12-12)
            static int scene_turn = 0;
            if (++scene_turn >= 2) { scene_turn = 0; Slow s3_("context: scene"); s.scene = Scene(pawn ? pawn : world); } else s.scene = cur.scene;
        }
        if (pawn && field.Get()) {
            { Slow s2_("context: battle"); s.battle = Call(field.Get(), L"IsDuringBattle", {}).Bool(); }
            // The game's own check costs about 0.33 ms a call (game test 2026-12-11, 111 calls in 30 s = most of the
            // weather's idle cost), so it is asked once a second and the last answer is kept in between.
            static int menu_turn = 0;
            if (++menu_turn >= 4 || s.battle != cur.battle) {
                menu_turn = 0;
                Slow s3_("context: menu"); s.menu = Call(field.Get(), L"IsEnableFieldFullScreenMainMenu", {}).Bool();
            } else s.menu = cur.menu;
        }
        s.free_roam = s.ok && s.pawn && s.release && ((!s.prohibit && !s.prohibit2) || ignore_story_lock) && s.area_map && !s.vr && !s.demo && !s.scene;   // the Tiny Bronco keeps the weather (owner 2026-12-12; the sea has a climate)
        std::string why = !s.ok ? "IsStoryFlag not found" : !s.pawn ? "no player" : !s.release ? "fast travel not unlocked yet"
            : s.prohibit ? "story lock (fast travel suspended)" : s.prohibit2 ? "Chapters 13-14 lock" : !s.area_map ? "map not released"
            : s.vr ? "VR" : s.demo ? "demo mode" : s.scene ? "cutscene" : "";
        if (s.free_roam != cur.free_roam || s.location != cur.location || why != why_off || (s.pawn && s.menu != cur.menu))
            Log("context: " + std::string(s.free_roam ? "free roam" : "off (" + why + ")") + ", location " + (s.location.empty() ? "-" : s.location) +
                (s.battle ? ", battle" : "") + (s.ocean ? ", ocean" : "") + (s.pawn && !s.menu ? ", menu locked" : ""));
        why_off = why;
        // A load that never gives control back shows here: the player is there, free roam is reported, and the menu
        // stays locked (two loads stuck on the game's Loading screen like that, game tests 2026-12-16; cause not
        // known). Said once per stretch, for a player's log.
        {
            static double locked_since = -1; static bool locked_said = false;
            if (s.pawn && !s.menu && !s.battle && !s.scene) {
                if (locked_since < 0) { locked_since = now; locked_said = false; }
                if (!locked_said && now - locked_since > 180) {
                    locked_said = true;
                    Log("context: the menu has been locked for 3 minutes (" + std::string(s.free_roam ? "free roam" : "off") + ", location " + (s.location.empty() ? "-" : s.location) + "): if the game's Loading screen is still up, the load is stuck");
                }
            } else locked_since = -1;
        }
        cur = s;
        Slow s4_("context: publish");
        std::lock_guard g(mutex);
        shared = s;
    }

    std::string Line()
    {
        std::lock_guard g(mutex);
        const State& s = shared;
        char buf[256];
        std::snprintf(buf, sizeof(buf), "free=%d scene=%d loc=%s battle=%d ocean=%d menu=%d release=%d prohibit=%d prohibit2=%d map=%d vr=%d bronco=%d demo=%d pawn=%d ok=%d",
            s.free_roam, s.scene, s.location.empty() ? "-" : s.location.c_str(), s.battle, s.ocean, s.menu, s.release, s.prohibit, s.prohibit2,
            s.area_map, s.vr, s.bronco, s.demo, s.pawn, s.ok);
        return buf;
    }
}

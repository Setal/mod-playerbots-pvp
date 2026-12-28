/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#include "Battleground.h"
#include "Log.h"
#include "PlayerbotsPvpMatch.h"
#include "PlayerbotsPvpRegistry.h"
#include "PlayerbotsPvpSettings.h"
#include "ScriptMgr.h"
#include "Timer.h"

class PlayerbotsPvpWorldScript : public WorldScript
{
public:
    PlayerbotsPvpWorldScript() : WorldScript("PlayerbotsPvpWorldScript", {
        WORLDHOOK_ON_BEFORE_CONFIG_LOAD,
        WORLDHOOK_ON_STARTUP
    }) { }

    void OnBeforeConfigLoad(bool reload) override
    {
        PlayerbotsPvp::LoadSettings(reload);
    }

    // Runs after mod-playerbots has built its shared AI contexts (OnBeforeWorldInitialized) and before
    // random bots log in: the place to register overrides (see docs/PLAN-DESIGN.md, section 11).
    void OnStartup() override
    {
        if (!PlayerbotsPvp::GetSettings().enabled)
        {
            LOG_INFO("server.loading", "mod-playerbots-pvp: disabled by config.");
            return;
        }

        PlayerbotsPvp::RegisterOverrides();
    }
};

// The core calls this for arenas, and OnBattlegroundStart only for battlegrounds.
class PlayerbotsPvpArenaScript : public ArenaScript
{
public:
    PlayerbotsPvpArenaScript() : ArenaScript("PlayerbotsPvpArenaScript", {
        ARENAHOOK_ON_ARENA_START
    }) { }

    void OnArenaStart(Battleground* bg) override
    {
        if (PlayerbotsPvp::GetSettings().enabled)
            PlayerbotsPvp::FindOrCreateMatch(bg)->Start(getMSTime());
    }
};

class PlayerbotsPvpBattlegroundScript : public AllBattlegroundScript
{
public:
    PlayerbotsPvpBattlegroundScript() : AllBattlegroundScript("PlayerbotsPvpBattlegroundScript", {
        ALLBATTLEGROUNDHOOK_ON_BATTLEGROUND_END,
        ALLBATTLEGROUNDHOOK_ON_BATTLEGROUND_DESTROY
    }) { }

    void OnBattlegroundEnd(Battleground* bg, TeamId winnerTeamId) override
    {
        if (!bg->isArena())
            return;

        if (std::shared_ptr<PlayerbotsPvp::Match> match = PlayerbotsPvp::FindMatch(bg->GetInstanceID()))
            match->WriteSummary(bg, winnerTeamId, getMSTime());
    }

    void OnBattlegroundDestroy(Battleground* bg) override
    {
        if (bg->isArena())
            PlayerbotsPvp::RemoveMatch(bg->GetInstanceID());
    }
};

void AddPlayerbotsPvpScripts()
{
    new PlayerbotsPvpWorldScript();
    new PlayerbotsPvpArenaScript();
    new PlayerbotsPvpBattlegroundScript();
}

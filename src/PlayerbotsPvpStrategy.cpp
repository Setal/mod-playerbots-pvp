/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#include "PlayerbotsPvpStrategy.h"
#include "Battleground.h"
#include "Player.h"
#include "PlayerbotsPvpLog.h"
#include "PlayerbotsPvpSettings.h"
#include "Timer.h"

namespace PlayerbotsPvp
{
    void PvpArenaStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
    {
        ArenaStrategy::InitTriggers(triggers);

        // Bots get their triggers when they enter the arena. With both logs off they have no extra trigger at all.
        Settings const& settings = GetSettings();
        if (settings.matchSummary || settings.decisionLog)
            triggers.push_back(new TriggerNode("pvp match sample"));
    }

    bool PvpMatchSampleTrigger::IsActive()
    {
        // Both logs can be turned off during a match.
        Settings const& settings = GetSettings();
        if (!settings.matchSummary && !settings.decisionLog)
            return false;

        Match* match = _matchRef.Get(bot);
        if (!match)
            return false;

        if (_announcedMatch != match->GetNumber())
        {
            _announcedMatch = match->GetNumber();
            PVP_DECISION(bot, "SETUP", nullptr,
                         match->UsesNewRules(bot->GetBgTeamId()) ? "arena override active, new rules"
                                                                 : "arena override active, old rules");
        }

        if (settings.matchSummary)
            if (Battleground* bg = bot->GetBattleground())
                match->Sample(bg, getMSTime());

        return false;
    }
}

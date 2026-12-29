/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#include "PlayerbotsPvpStrategy.h"
#include "Battleground.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "PlayerbotsPvpGuard.h"
#include "PlayerbotsPvpLog.h"
#include "PlayerbotsPvpSettings.h"
#include "Timer.h"

namespace PlayerbotsPvp
{
    void PvpArenaStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
    {
        ArenaStrategy::InitTriggers(triggers);

        // Just above upstream's "invalid target", which drops only some controlled targets.
        triggers.push_back(
            new TriggerNode("pvp target controlled", { NextAction("drop target", ACTION_EMERGENCY + 9.5f) }));
        triggers.push_back(
            new TriggerNode("pvp break control", { NextAction("pvp break control", ACTION_EMERGENCY + 5.0f) }));

        if (botAI->GetBot()->getClass() == CLASS_DEATH_KNIGHT)
            triggers.push_back(
                new TriggerNode("pvp block control", { NextAction("pvp block control", ACTION_EMERGENCY + 4.0f) }));

        // Upstream's "attack enemy player" has the same relevance, and is blocked while there is a plan.
        triggers.push_back(new TriggerNode("pvp wrong target", { NextAction("pvp attack planned target", 55.0f) }));

        // Above interrupts and the rotation, below the choice of the target.
        triggers.push_back(new TriggerNode("pvp cast control", { NextAction("pvp cast control", 52.0f) }));

        // Before the choice of the target, because Stealth works only out of combat.
        triggers.push_back(new TriggerNode("pvp stealth opening", { NextAction("pvp stealth opening", 57.0f) }));

        // Above everything but emergencies: a bot in the pipe can be busy casting for the whole match.
        triggers.push_back(new TriggerNode("pvp stuck in pipe", { NextAction("pvp leave pipe", 60.0f) }));

        // Bots get their triggers when they enter the arena. With both logs off they have no extra trigger at all.
        Settings const& settings = GetSettings();
        if (settings.matchSummary || settings.decisionLog)
            triggers.push_back(new TriggerNode("pvp match sample"));
    }

    void PvpArenaStrategy::InitMultipliers(std::vector<Multiplier*>& multipliers)
    {
        ArenaStrategy::InitMultipliers(multipliers);
        multipliers.push_back(new PvpGuardMultiplier(botAI));
    }

    void PvpArenaStrategy::AppendTargetExclusions(GuidSet& exclusions, TargetValueExclusionType type)
    {
        Player* bot = botAI->GetBot();
        if (Match* match = _matchRef.GetWithNewRules(bot))
        {
            ObjectGuid const planned = match->GetPlan(bot).GetTargetFor(bot->GetGUID());
            AppendExcludedEnemies(botAI, match->GetEnemies(bot), planned, exclusions, type);
        }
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

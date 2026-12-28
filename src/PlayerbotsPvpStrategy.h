/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#ifndef MOD_PLAYERBOTS_PVP_STRATEGY_H
#define MOD_PLAYERBOTS_PVP_STRATEGY_H

#include "BattlegroundStrategy.h"
#include "PlayerbotsPvpMatch.h"
#include "Trigger.h"

namespace PlayerbotsPvp
{
    // Replaces the built-in "arena" strategy. Both arena sides get it, so each rule must ask
    // Match::UsesNewRules before it changes what a bot does.
    class PvpArenaStrategy : public ArenaStrategy
    {
    public:
        PvpArenaStrategy(PlayerbotAI* botAI) : ArenaStrategy(botAI) {}

        // getName() stays "arena": the engine stores strategies by that name.
        void InitTriggers(std::vector<TriggerNode*>& triggers) override;
        void InitMultipliers(std::vector<Multiplier*>& multipliers) override;

        bool HasTargetExclusions() const override { return true; }
        void AppendTargetExclusions(GuidSet& exclusions, TargetValueExclusionType type) override;

    private:
        MatchRef _matchRef;
    };

    // Never fires. It only gives the match statistics a chance to run while a bot thinks.
    class PvpMatchSampleTrigger : public Trigger
    {
    public:
        PvpMatchSampleTrigger(PlayerbotAI* botAI) : Trigger(botAI, "pvp match sample", SAMPLE_INTERVAL_MS) {}

        bool IsActive() override;

    private:
        MatchRef _matchRef;
        uint32 _announcedMatch = 0;
    };
}

#endif  // MOD_PLAYERBOTS_PVP_STRATEGY_H

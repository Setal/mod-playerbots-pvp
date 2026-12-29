/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#ifndef MOD_PLAYERBOTS_PVP_GUARD_H
#define MOD_PLAYERBOTS_PVP_GUARD_H

#include "Multiplier.h"
#include "PlayerbotsPvpMatch.h"
#include "Strategy.h"
#include "Trigger.h"

class AttackAction;
class CastSpellAction;
class DropTargetAction;

namespace PlayerbotsPvp
{
    // Stops a bot from breaking its team's crowd control, from casting control that would be wasted, and from
    // choosing its own target while the team has a plan. Also keeps a Rogue in stealth until its first attack.
    class PvpGuardMultiplier : public Multiplier
    {
    public:
        PvpGuardMultiplier(PlayerbotAI* botAI) : Multiplier(botAI, "pvp guard") {}

        float GetValue(Action* action) override;

    private:
        bool IsAttackBlocked(AttackAction* action, EnemyList const& enemies, ObjectGuid planned);
        bool IsStealthLost(Action* action, Match& match);
        bool IsDropBlocked(DropTargetAction* action, EnemyList const& enemies, ObjectGuid planned);
        bool IsSpellBlocked(CastSpellAction* action, EnemyList const& enemies, TeamPlan const& plan);
        void LogBlock(char const* rule, Unit const* target, std::string const& what);

        MatchRef _matchRef;
        std::string _lastBlock;
        uint32 _lastBlockTime = 0;
    };

    // The bot's current target must be left alone.
    class PvpTargetControlledTrigger : public Trigger
    {
    public:
        PvpTargetControlledTrigger(PlayerbotAI* botAI) : Trigger(botAI, "pvp target controlled") {}

        bool IsActive() override;

    private:
        MatchRef _matchRef;
    };

    // Enemies that upstream's target selection has to skip. planned: the bot's target in the team plan, or empty.
    void AppendExcludedEnemies(PlayerbotAI* botAI, EnemyList const& enemies, ObjectGuid planned, GuidSet& exclusions,
                               TargetValueExclusionType type);
}

#endif  // MOD_PLAYERBOTS_PVP_GUARD_H

/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#ifndef MOD_PLAYERBOTS_PVP_TARGET_H
#define MOD_PLAYERBOTS_PVP_TARGET_H

#include "AttackAction.h"
#include "PlayerbotsPvpMatch.h"
#include "Trigger.h"

namespace PlayerbotsPvp
{
    // Ends the walk of a bot that wants to cast. Returns false if the bot does not move, or has to.
    bool StopWalking(PlayerbotAI* botAI);

    // True if the bot is still up in a starting pipe of the Dalaran arena.
    bool IsInPipe(Player const* bot);

    // The bot does not attack what the team plan says, cannot see it, or should stop walking now that it does.
    class PvpWrongTargetTrigger : public Trigger
    {
    public:
        PvpWrongTargetTrigger(PlayerbotAI* botAI) : Trigger(botAI, "pvp wrong target") {}

        bool IsActive() override;

    private:
        // Only for the decision log: a ranged bot that stands still although it cannot see its target.
        void WatchStandstill(ObjectGuid planned);

        MatchRef _matchRef;
        uint32 _blindSince = 0;  // 0: not standing still
        uint32 _lastBlindLog = 0;
    };

    // Attacks the bot's target in the team plan, or walks to where it can be seen.
    class PvpAttackPlannedTargetAction : public AttackAction
    {
    public:
        PvpAttackPlannedTargetAction(PlayerbotAI* botAI) : AttackAction(botAI, "pvp attack planned target") {}

        Unit* GetTarget() override;
        bool Execute(Event event) override;

    private:
        void LogWalk(Unit const* target, bool hasMoved, bool startLooksFine);

        MatchRef _matchRef;
        uint32 _lastMoveTime = 0;
        bool _hasMoved = false;
    };

    // The bot is still up in a starting pipe of the Dalaran arena, or hangs in the air, long after the water
    // should have pushed it out.
    class PvpStuckInPipeTrigger : public Trigger
    {
    public:
        PvpStuckInPipeTrigger(PlayerbotAI* botAI) : Trigger(botAI, "pvp stuck in pipe") {}

        bool IsActive() override;

    private:
        MatchRef _matchRef;
        uint32 _lastCheck = 0;
        uint32 _stuckSince = 0;  // 0: not stuck
    };

    // Puts the bot on the floor below the pipe.
    class PvpLeavePipeAction : public Action
    {
    public:
        PvpLeavePipeAction(PlayerbotAI* botAI) : Action(botAI, "pvp leave pipe") {}

        bool Execute(Event event) override;
    };
}

#endif  // MOD_PLAYERBOTS_PVP_TARGET_H

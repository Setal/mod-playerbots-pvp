/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#include "PlayerbotsPvpTarget.h"
#include "LastMovementValue.h"
#include "MotionMaster.h"
#include "ObjectAccessor.h"
#include "PathGenerator.h"
#include "Player.h"
#include "Playerbots.h"
#include "PlayerbotsPvpLog.h"
#include "StringFormat.h"
#include "Timer.h"

namespace PlayerbotsPvp
{
    namespace
    {
        // PERF-5: finding a path is expensive.
        constexpr uint32 MOVE_INTERVAL_MS = 2000;

        // Shorter stops are normal, and longer ones are logged again after the same time.
        constexpr uint32 STANDSTILL_LOG_MS = 2000;

        // The Dalaran arena. Its floor is at 3, the platform in the middle at 8, the pipes are at 13 to 16.
        constexpr uint32 MAP_DALARAN_ARENA = 617;
        constexpr float PIPE_MIN_Z = 10.0f;
        constexpr float PIPE_MIDDLE_X = 1291.0f;  // between the two pipes
        constexpr float HANGING_HEIGHT = 2.5f;    // above the ground
        constexpr uint32 PIPE_CHECK_INTERVAL_MS = 1000;
        // The water pushes 5 and 8 s after the start.
        constexpr uint32 PIPE_STUCK_MS = 10000;
    }

    bool PvpWrongTargetTrigger::IsActive()
    {
        Match* match = _matchRef.GetWithNewRules(bot);
        if (!match)
            return false;

        TeamPlan const& plan = match->GetPlan(bot);
        ObjectGuid const planned = plan.GetTargetFor(bot->GetGUID());
        if (GetSettings().decisionLog)
            WatchStandstill(planned);

        if (planned.IsEmpty())
            return false;

        Unit const* current = AI_VALUE(Unit*, "current target");
        if (!current || current->GetGUID() != planned || plan.IsTargetOutOfSight(bot->GetGUID()))
            return true;

        // Time to stop. The plan may be half a second old, so look again.
        return plan.IsWalkingIntoSight(bot->GetGUID()) && bot->isMoving() && bot->IsWithinLOSInMap(current);
    }

    void PvpWrongTargetTrigger::WatchStandstill(ObjectGuid planned)
    {
        Unit const* target = AI_VALUE(Unit*, "current target");
        if (!target || !target->IsAlive() || !target->IsInMap(bot) || bot->isMoving() || !botAI->CanMove() ||
            bot->IsNonMeleeSpellCast(false) || !PlayerbotAI::IsRanged(bot) || PlayerbotAI::IsHeal(bot) ||
            bot->IsWithinLOSInMap(target))
        {
            _blindSince = 0;
            return;
        }

        uint32 const now = getMSTime();
        if (!_blindSince)
        {
            _blindSince = now;
            _lastBlindLog = now;
        }

        if (getMSTimeDiff(_lastBlindLog, now) < STANDSTILL_LOG_MS)
            return;

        _lastBlindLog = now;
        char const* plan = "the same as in the plan";
        if (planned.IsEmpty())
            plan = "the plan has none";
        else if (planned != target->GetGUID())
            plan = "the plan has another one";

        PVP_DECISION(bot, "SIGHT", target,
                     Acore::StringFormat("stands still for {:.1f} s without sight of its target, {}, {:.1f} yd away",
                                         getMSTimeDiff(_blindSince, now) / 1000.0f, plan,
                                         bot->GetExactDist(target)));
    }

    Unit* PvpAttackPlannedTargetAction::GetTarget()
    {
        Match* match = _matchRef.GetWithNewRules(bot);
        if (!match)
            return nullptr;

        ObjectGuid const planned = match->GetPlan(bot).GetTargetFor(bot->GetGUID());
        return planned.IsEmpty() ? nullptr : ObjectAccessor::GetPlayer(*bot, planned);
    }

    bool PvpAttackPlannedTargetAction::Execute(Event /*event*/)
    {
        Unit* target = GetTarget();
        if (!target)
            return false;

        Match* match = _matchRef.GetWithNewRules(bot);
        if (!match)
            return false;

        if (bot->IsWithinLOSInMap(target))
        {
            TeamPlan& plan = match->GetPlan(bot);
            bool const wasWalking = plan.IsWalkingIntoSight(bot->GetGUID());
            if (wasWalking)
                plan.SetWalkingIntoSight(bot->GetGUID(), false);

            // Attack() stops the walk itself.
            if (AI_VALUE(Unit*, "current target") != target)
                return Attack(target);

            return wasWalking && StopWalking(botAI);
        }

        // HUMAN-7: "stay" beats this. Healers and bots in the middle of a cast do not move either.
        if (PlayerbotAI::IsHeal(bot) || botAI->HasStrategy("stay", botAI->GetState()) ||
            bot->IsNonMeleeSpellCast(false))
            return false;

        uint32 const now = getMSTime();
        if (_hasMoved && getMSTimeDiff(_lastMoveTime, now) < MOVE_INTERVAL_MS)
            return false;

        _hasMoved = true;
        _lastMoveTime = now;
        bool const isRanged = PlayerbotAI::IsRanged(bot);
        // MoveToLOS asks this first, for the place where the bot already is. IsWithinLOS adds a height of its own.
        bool const startLooksFine =
            GetSettings().decisionLog && isRanged &&
            target->IsWithinLOS(bot->GetPositionX(), bot->GetPositionY(),
                                bot->GetPositionZ() + bot->GetCollisionHeight());
        bool const hasMoved = MoveToLOS(target, isRanged);
        if (GetSettings().decisionLog && isRanged)
            LogWalk(target, hasMoved, startLooksFine);

        if (!hasMoved)
            return false;

        // Melee bots go all the way to the target anyway.
        match->GetPlan(bot).SetWalkingIntoSight(bot->GetGUID(), isRanged);
        return true;
    }

    void PvpAttackPlannedTargetAction::LogWalk(Unit const* target, bool hasMoved, bool startLooksFine)
    {
        std::string result;
        if (hasMoved)
        {
            LastMovement& lastMovement = AI_VALUE(LastMovement&, "last movement");
            result = Acore::StringFormat("walks {:.1f} yd", bot->GetExactDist(lastMovement.lastMoveShort));
        }
        else
        {
            PathGenerator path(bot);
            path.CalculatePath(target->GetPositionX(), target->GetPositionY(), target->GetPositionZ(), false);
            result = Acore::StringFormat("does not walk, path type {}", uint32(path.GetPathType()));
        }

        PVP_DECISION(bot, "SIGHT", target,
                     Acore::StringFormat("no line of sight at {:.1f} yd, {}, sight check at the start says {}, map {}, "
                                         "from {:.1f} {:.1f} {:.1f} to {:.1f} {:.1f} {:.1f}",
                                         bot->GetExactDist(target), result, startLooksFine ? "yes" : "no",
                                         bot->GetMapId(), bot->GetPositionX(), bot->GetPositionY(),
                                         bot->GetPositionZ(), target->GetPositionX(), target->GetPositionY(),
                                         target->GetPositionZ()));
    }

    bool StopWalking(PlayerbotAI* botAI)
    {
        Player* bot = botAI->GetBot();
        AiObjectContext* context = botAI->GetAiObjectContext();
        // The walk can lead right up to where the target was. Casters cannot cast most spells before it ends.
        LastMovement& lastMovement = AI_VALUE(LastMovement&, "last movement");
        if (!bot->isMoving() || lastMovement.priority >= MovementPriority::MOVEMENT_COMBAT ||
            bot->GetMotionMaster()->GetMotionSlotType(MOTION_SLOT_CONTROLLED) != NULL_MOTION_TYPE)
            return false;

        lastMovement.clear();
        bot->GetMotionMaster()->Clear(false);
        bot->StopMoving();
        return true;
    }

    bool IsInPipe(Player const* bot)
    {
        return bot->GetMapId() == MAP_DALARAN_ARENA && bot->GetPositionZ() >= PIPE_MIN_Z;
    }

    bool PvpStuckInPipeTrigger::IsActive()
    {
        if (bot->GetMapId() != MAP_DALARAN_ARENA || !bot->IsAlive() || !_matchRef.GetWithNewRules(bot))
        {
            _stuckSince = 0;
            return false;
        }

        uint32 const now = getMSTime();
        if (getMSTimeDiff(_lastCheck, now) < PIPE_CHECK_INTERVAL_MS)
            return false;

        _lastCheck = now;
        float const z = bot->GetPositionZ();
        if (z < PIPE_MIN_Z &&
            z - bot->GetMapHeight(bot->GetPositionX(), bot->GetPositionY(), z) < HANGING_HEIGHT)
        {
            _stuckSince = 0;
            return false;
        }

        if (!_stuckSince)
            _stuckSince = now;

        return getMSTimeDiff(_stuckSince, now) >= PIPE_STUCK_MS && botAI->CanMove();
    }

    bool PvpLeavePipeAction::Execute(Event /*event*/)
    {
        PVP_DECISION(bot, "PIPE", nullptr,
                     Acore::StringFormat("stuck at {:.1f} {:.1f} {:.1f}, ground {:.1f}, put on the floor",
                                         bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(),
                                         bot->GetMapHeight(bot->GetPositionX(), bot->GetPositionY(),
                                                           bot->GetPositionZ())));

        // The same places as in upstream's "arena tactics", which does this only for bots without an enemy.
        if (bot->GetPositionX() > PIPE_MIDDLE_X)
            bot->NearTeleportTo(1330.96f, 816.75f, 3.2f, bot->GetOrientation());
        else
            bot->NearTeleportTo(1252.19f, 765.41f, 3.2f, bot->GetOrientation());

        return true;
    }
}

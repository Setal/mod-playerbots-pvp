/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#include "PlayerbotsPvpOpening.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "Playerbots.h"
#include "PlayerbotsPvpLog.h"
#include "PlayerbotsPvpTarget.h"
#include "SpellHistory.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "Timer.h"
#include <string>

namespace PlayerbotsPvp
{
    namespace
    {
        // After this a Rogue plays by the normal rules, so it cannot sneak around for the whole match.
        constexpr uint32 OPENING_MS = 60000;

        // Closer than this Sprint is not worth its cooldown.
        constexpr float SPRINT_MIN_DISTANCE = 20.0f;

        SpellInfo const* FindSpell(PlayerbotAI* botAI, char const* spell)
        {
            AiObjectContext* context = botAI->GetAiObjectContext();
            uint32 const spellId = AI_VALUE2(uint32, "spell id", spell);
            return spellId && botAI->GetBot()->HasSpell(spellId) ? sSpellMgr->GetSpellInfo(spellId) : nullptr;
        }

        Player* GetPlannedTarget(Player* bot, Match& match)
        {
            ObjectGuid const planned = match.GetPlan(bot).GetTargetFor(bot->GetGUID());
            return planned.IsEmpty() ? nullptr : ObjectAccessor::GetPlayer(*bot, planned);
        }

        bool IsOpeningTime(Player const* bot, Match const& match)
        {
            return bot->getClass() == CLASS_ROGUE && bot->IsAlive() && match.GetAge(getMSTime()) < OPENING_MS;
        }
    }

    bool IsSneaking(PlayerbotAI* botAI, Match& match)
    {
        Player* bot = botAI->GetBot();
        if (!IsOpeningTime(bot, match) || !bot->HasStealthAura())
            return false;

        Player* target = GetPlannedTarget(bot, match);
        if (!target || !bot->IsWithinMeleeRange(target))
            return true;

        // Arrived. If Cheap Shot cannot work, any other attack is better than waiting.
        SpellInfo const* cheapShot = FindSpell(botAI, "cheap shot");
        return cheapShot && !target->IsImmunedToSpell(cheapShot) &&
               !IsControlWasted(cheapShot, bot, target, match.GetEnemies(bot));
    }

    bool PvpRogueOpeningTrigger::IsActive()
    {
        if (bot->getClass() != CLASS_ROGUE)
            return false;

        Match* match = _matchRef.GetWithNewRules(bot);
        if (!match || !IsOpeningTime(bot, *match))
            return false;

        return bot->HasStealthAura() ? IsSneaking(botAI, *match) : !bot->IsInCombat();
    }

    bool PvpRogueOpeningAction::Execute(Event /*event*/)
    {
        Match* match = _matchRef.GetWithNewRules(bot);
        if (!match)
            return false;

        if (!bot->HasStealthAura())
            return TryCast("stealth", bot);

        // Upstream starts the auto attack far away, and the first swing would come before Cheap Shot.
        if (bot->GetVictim() && bot->HasUnitState(UNIT_STATE_MELEE_ATTACKING))
            bot->Attack(bot->GetVictim(), false);

        Player* target = GetPlannedTarget(bot, *match);
        if (target && bot->IsWithinMeleeRange(target))
            return bot->IsWithinLOSInMap(target) && TryCast("cheap shot", target);

        return ShouldSprint(target) && TryCast("sprint", bot);
    }

    bool PvpRogueOpeningAction::ShouldSprint(Player const* target) const
    {
        // Sprint would run out in the pipes of Dalaran and on the elevators of the Ring of Valor.
        if (!bot->isMoving() || bot->GetTransport() || IsInPipe(bot))
            return false;

        return !target || bot->GetExactDist(target) > SPRINT_MIN_DISTANCE;
    }

    bool PvpRogueOpeningAction::TryCast(char const* spell, Unit* target)
    {
        SpellInfo const* spellInfo = FindSpell(botAI, spell);
        if (!spellInfo || bot->GetSpellHistory()->HasCooldown(spellInfo->Id) ||
            bot->GetSpellHistory()->HasGlobalCooldown(spellInfo))
            return false;

        if (int32(bot->GetPower(Powers(spellInfo->PowerType))) <
            spellInfo->CalcPowerCost(bot, spellInfo->GetSchoolMask()))
            return false;

        if (!botAI->CanCastSpell(spellInfo->Id, target) || !botAI->CastSpell(spellInfo->Id, target))
            return false;

        PVP_DECISION(bot, "OPEN-3", target == bot ? nullptr : target, std::string("cast ") + spell);
        return true;
    }
}

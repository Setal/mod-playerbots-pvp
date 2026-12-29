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
        // After this the bot plays by the normal rules, so it cannot sneak around for the whole match.
        constexpr uint32 OPENING_MS = 60000;

        // Closer than this Sprint and Dash are not worth their cooldown.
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

        // Bears and casters have no use for stealth.
        bool IsCatDruid(PlayerbotAI* botAI)
        {
            return botAI->GetBot()->getClass() == CLASS_DRUID && botAI->HasStrategy("cat", BOT_STATE_COMBAT);
        }

        bool OpensFromStealth(PlayerbotAI* botAI)
        {
            return botAI->GetBot()->getClass() == CLASS_ROGUE || IsCatDruid(botAI);
        }

        bool IsOpeningTime(Player const* bot, Match const& match)
        {
            return bot->IsAlive() && match.GetAge(getMSTime()) < OPENING_MS;
        }
    }

    bool IsSneaking(PlayerbotAI* botAI, Match& match)
    {
        Player* bot = botAI->GetBot();
        if (!IsOpeningTime(bot, match) || !bot->HasStealthAura() || !OpensFromStealth(botAI))
            return false;

        Player* target = GetPlannedTarget(bot, match);
        if (!target || !bot->IsWithinMeleeRange(target))
            return true;

        // Arrived. Upstream has its own openings for cats, Ravage and Pounce.
        if (bot->getClass() == CLASS_DRUID)
            return false;

        // If Cheap Shot cannot work, any other attack is better than waiting.
        SpellInfo const* cheapShot = FindSpell(botAI, "cheap shot");
        return cheapShot && !target->IsImmunedToSpell(cheapShot) &&
               !IsControlWasted(cheapShot, bot, target, match.GetEnemies(bot));
    }

    bool IsDashTooEarly(PlayerbotAI* botAI, Match& match)
    {
        Player* bot = botAI->GetBot();
        if (!IsOpeningTime(bot, match) || !IsCatDruid(botAI))
            return false;

        // "pvp stealth opening" uses it on the way.
        if (bot->HasStealthAura())
            return IsSneaking(botAI, match);

        SpellInfo const* prowl = FindSpell(botAI, "prowl");
        return prowl && !bot->IsInCombat() && !bot->GetSpellHistory()->HasCooldown(prowl->Id);
    }

    bool PvpStealthOpeningTrigger::IsActive()
    {
        if (!OpensFromStealth(botAI))
            return false;

        Match* match = _matchRef.GetWithNewRules(bot);
        if (!match || !IsOpeningTime(bot, *match))
            return false;

        return bot->HasStealthAura() ? IsSneaking(botAI, *match) : !bot->IsInCombat();
    }

    bool PvpStealthOpeningAction::Execute(Event /*event*/)
    {
        Match* match = _matchRef.GetWithNewRules(bot);
        if (!match)
            return false;

        bool const isDruid = bot->getClass() == CLASS_DRUID;
        if (!bot->HasStealthAura())
        {
            // Prowl follows on the next think.
            if (isDruid && bot->GetShapeshiftForm() != FORM_CAT)
            {
                // Bots cannot change from one form straight into another.
                if (bot->GetShapeshiftForm() != FORM_NONE)
                    botAI->RemoveShapeshift();

                return TryCast("cat form", bot);
            }

            return TryCast(isDruid ? "prowl" : "stealth", bot);
        }

        // Upstream starts the auto attack far away, and the first swing would come before the opening.
        if (bot->GetVictim() && bot->HasUnitState(UNIT_STATE_MELEE_ATTACKING))
            bot->Attack(bot->GetVictim(), false);

        Player* target = GetPlannedTarget(bot, *match);
        if (!isDruid && target && bot->IsWithinMeleeRange(target))
            return bot->IsWithinLOSInMap(target) && TryCast("cheap shot", target);

        return ShouldSprint(target) && TryCast(isDruid ? "dash" : "sprint", bot);
    }

    bool PvpStealthOpeningAction::ShouldSprint(Player const* target) const
    {
        // It would run out in the pipes of Dalaran and on the elevators of the Ring of Valor.
        if (!bot->isMoving() || bot->GetTransport() || IsInPipe(bot))
            return false;

        return !target || bot->GetExactDist(target) > SPRINT_MIN_DISTANCE;
    }

    bool PvpStealthOpeningAction::TryCast(char const* spell, Unit* target)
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

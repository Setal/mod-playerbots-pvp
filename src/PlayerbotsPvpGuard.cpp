/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#include "PlayerbotsPvpGuard.h"
#include "AttackAction.h"
#include "ChooseTargetActions.h"
#include "GenericSpellActions.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "Playerbots.h"
#include "PlayerbotsPvpLog.h"
#include "PlayerbotsPvpOpening.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "Timer.h"
#include <array>
#include <string_view>

namespace PlayerbotsPvp
{
    namespace
    {
        // Bots try a blocked action again on every think.
        constexpr uint32 LOG_REPEAT_MS = 3000;

        // Area damage that cannot be seen in the spell itself, because a script, a totem or a trap deals it.
        struct HiddenArea
        {
            std::string_view spell;
            float radius;
            bool aroundCaster;
        };

        constexpr std::array<HiddenArea, 10> HIDDEN_AREAS = {{
            {"blade flurry", 10.0f, true},
            {"death and decay", 13.0f, false},
            {"fire nova", 13.0f, true},
            {"killing spree", 13.0f, true},
            {"living bomb", 13.0f, false},
            {"magma totem", 11.0f, true},
            {"pestilence", 13.0f, false},
            {"seed of corruption", 18.0f, false},
            {"starfall", 39.0f, true},
            {"sweeping strikes", 10.0f, true},
        }};

        HiddenArea const* FindHiddenArea(std::string_view spell)
        {
            for (HiddenArea const& area : HIDDEN_AREAS)
                if (area.spell == spell)
                    return &area;

            return nullptr;
        }

        bool IsOffLimits(PlayerbotAI* botAI, EnemyList const& enemies, Unit const* target)
        {
            return target && enemies.GetKind(target->GetGUID()) == ControlKind::Breakable &&
                   !IsOrderedTarget(botAI, target->GetGUID());
        }

        // Upstream actions that pick a target by their own rules. Human commands are not among them (FOLLOW-3).
        bool ChoosesOwnTarget(AttackAction* action)
        {
            return dynamic_cast<DpsAssistAction*>(action) || dynamic_cast<AttackEnemyPlayerAction*>(action) ||
                   dynamic_cast<DpsAoeAction*>(action) || dynamic_cast<TankAssistAction*>(action) ||
                   dynamic_cast<AttackAnythingAction*>(action) || dynamic_cast<AttackLeastHpTargetAction*>(action) ||
                   dynamic_cast<AggressiveTargetAction*>(action);
        }
    }

    float PvpGuardMultiplier::GetValue(Action* action)
    {
        Match* match = _matchRef.GetWithNewRules(bot);
        if (!match)
            return 1.0f;

        if ((bot->getClass() == CLASS_ROGUE || bot->getClass() == CLASS_DRUID) && bot->HasStealthAura() &&
            IsStealthLost(action, *match))
            return 0.0f;

        if (bot->getClass() == CLASS_DRUID && action->getName() == "dash" && IsDashTooEarly(botAI, *match))
        {
            LogBlock("OPEN-3", nullptr, action->getName());
            return 0.0f;
        }

        EnemyList const& enemies = match->GetEnemies(bot);

        if (CastSpellAction* spellAction = dynamic_cast<CastSpellAction*>(action))
            return IsSpellBlocked(spellAction, enemies, match->GetPlan(bot)) ? 0.0f : 1.0f;

        if (AttackAction* attackAction = dynamic_cast<AttackAction*>(action))
            return IsAttackBlocked(attackAction, enemies, match->GetPlan(bot).GetTargetFor(bot->GetGUID())) ? 0.0f
                                                                                                            : 1.0f;

        if (DropTargetAction* dropAction = dynamic_cast<DropTargetAction*>(action))
            return IsDropBlocked(dropAction, enemies, match->GetPlan(bot).GetTargetFor(bot->GetGUID())) ? 0.0f : 1.0f;

        return 1.0f;
    }

    // OPEN-3
    bool PvpGuardMultiplier::IsStealthLost(Action* action, Match& match)
    {
        std::string const name = action->getName();
        // Upstream drops stealth at random while the bot has no enemy.
        if (name == "unstealth")
        {
            LogBlock("OPEN-3", nullptr, name);
            return true;
        }

        // Prowl ends together with Cat Form. Upstream leaves it before heals, buffs and other caster spells.
        bool const isFormLost = name == "caster form" || name == "cancel cat form";
        CastSpellAction* spellAction = dynamic_cast<CastSpellAction*>(action);
        if (!spellAction && !isFormLost && name != "melee" && name != "use trinket")
            return false;

        if (spellAction && !isFormLost)
        {
            SpellInfo const* spellInfo =
                sSpellMgr->GetSpellInfo(AI_VALUE2(uint32, "spell id", spellAction->getSpell()));
            // Garrote and Ambush are good openings too.
            if (!spellInfo || spellInfo->HasAttribute(SPELL_ATTR1_ALLOW_WHILE_STEALTHED) ||
                spellInfo->HasAttribute(SPELL_ATTR0_ONLY_STEALTHED))
                return false;
        }

        if (!IsSneaking(botAI, match))
            return false;

        LogBlock("OPEN-3", nullptr, name);
        return true;
    }

    bool PvpGuardMultiplier::IsAttackBlocked(AttackAction* action, EnemyList const& enemies, ObjectGuid planned)
    {
        // TARGET-1: "pvp attack planned target" does this instead.
        if (!planned.IsEmpty() && ChoosesOwnTarget(action))
            return true;

        if (!enemies.hasBreakable && !enemies.hasFeared)
            return false;

        Unit const* target = action->GetTarget();
        if (IsOffLimits(botAI, enemies, target))
        {
            LogBlock("CC-1", target, action->getName());
            return true;
        }

        // CC-3: do not pick a feared enemy while there is another one.
        if (target && target->GetGUID() != planned && enemies.hasFree &&
            enemies.GetKind(target->GetGUID()) == ControlKind::Feared &&
            target != AI_VALUE(Unit*, "current target") && !IsOrderedTarget(botAI, target->GetGUID()))
        {
            LogBlock("CC-3", target, action->getName());
            return true;
        }

        return false;
    }

    bool PvpGuardMultiplier::IsDropBlocked(DropTargetAction* action, EnemyList const& enemies, ObjectGuid planned)
    {
        Unit const* target = AI_VALUE(Unit*, "current target");
        if (!target || !enemies.Contains(target->GetGUID()))
            return false;

        ControlKind const kind = enemies.GetKind(target->GetGUID());
        // Upstream drops feared targets, and the bot would pick this one again at once.
        if (kind != ControlKind::Breakable && target->GetGUID() == planned)
            return true;

        if (kind == ControlKind::None)
            return false;

        // Without a target a healer would leave the combat engine, and with it most of its healing.
        if (PlayerbotAI::IsHeal(bot))
            return true;

        // HUMAN-4: upstream drops polymorphed and feared targets, also when a human ordered the attack.
        if (!IsOrderedTarget(botAI, target->GetGUID()))
            return false;

        LogBlock("HUMAN-4", target, action->getName());
        return true;
    }

    bool PvpGuardMultiplier::IsSpellBlocked(CastSpellAction* action, EnemyList const& enemies, TeamPlan const& plan)
    {
        std::string const spell = action->getSpell();

        // "pvp break control" decides about these two.
        if (spell == "every man for himself" || spell == "will of the forsaken")
            return true;

        // CC-2: it stays on the ground, so it can still break control that nobody has cast yet.
        if (spell == "explosive trap")
        {
            LogBlock("CC-2", nullptr, spell);
            return true;
        }

        SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(AI_VALUE2(uint32, "spell id", spell));
        if (spellInfo && GetDiminishingReturnsGroupForSpell(spellInfo, false) != DIMINISHING_NONE)
        {
            Unit* target = action->GetTarget();
            // FOLLOW-1: "pvp cast control" decides about control that is lost when the team attacks. Stuns and
            // roots are also part of the normal rotation, and Silence is upstream's interrupt.
            if ((!plan.GetKillTarget().IsEmpty() || !plan.GetCcTarget().IsEmpty()) &&
                TakesOutOfFight(spellInfo) && IsLostWhenAttacked(spellInfo))
            {
                LogBlock("FOLLOW-1", target, spell);
                return true;
            }

            if (IsControlWasted(spellInfo, bot, target, enemies))
            {
                LogBlock("CC-8", target, spell);
                return true;
            }
        }

        if (!enemies.hasBreakable)
            return false;

        Unit const* target = action->GetTarget();
        if (IsOffLimits(botAI, enemies, target))
        {
            LogBlock("CC-1", target, spell);
            return true;
        }

        HiddenArea const* hiddenArea = FindHiddenArea(spell);
        if (!spellInfo && !hiddenArea)
            return false;

        Unit const* aimedAt = target ? target : bot;
        for (EnemyState const& state : enemies.enemies)
        {
            if (state.kind != ControlKind::Breakable || IsOrderedTarget(botAI, state.guid))
                continue;

            Unit const* enemy = ObjectAccessor::GetPlayer(*bot, state.guid);
            if (!enemy)
                continue;

            if ((spellInfo && HitsBystander(spellInfo, bot, *aimedAt, aimedAt, enemy)) ||
                (hiddenArea &&
                 enemy->GetExactDist(hiddenArea->aroundCaster ? bot : aimedAt) <= hiddenArea->radius))
            {
                LogBlock("CC-2", enemy, spell);
                return true;
            }
        }

        return false;
    }

    void PvpGuardMultiplier::LogBlock(char const* rule, Unit const* target, std::string const& what)
    {
        if (!GetSettings().decisionLog)
            return;

        uint32 const now = getMSTime();
        std::string block = std::string(rule) + what;
        if (block == _lastBlock && getMSTimeDiff(_lastBlockTime, now) < LOG_REPEAT_MS)
            return;

        _lastBlock = std::move(block);
        _lastBlockTime = now;
        PVP_DECISION(bot, rule, target, "blocked " + what);
    }

    bool PvpTargetControlledTrigger::IsActive()
    {
        Match* match = _matchRef.GetWithNewRules(bot);
        if (!match)
            return false;

        EnemyList const& enemies = match->GetEnemies(bot);
        // Healers keep their target and just do not attack it, see PvpGuardMultiplier.
        return enemies.hasBreakable && !PlayerbotAI::IsHeal(bot) &&
               IsOffLimits(botAI, enemies, AI_VALUE(Unit*, "current target"));
    }

    void AppendExcludedEnemies(PlayerbotAI* botAI, EnemyList const& enemies, ObjectGuid planned, GuidSet& exclusions,
                               TargetValueExclusionType type)
    {
        bool const isAttackTarget =
            type == TargetValueExclusionType::DpsTarget || type == TargetValueExclusionType::TankTarget;

        // Upstream's own rules ask for its "dps target" as well, so let it come to the same answer as the plan.
        if (isAttackTarget && !planned.IsEmpty())
        {
            for (EnemyState const& state : enemies.enemies)
                if (state.guid != planned)
                    exclusions.insert(state.guid);

            return;
        }

        bool const skipFeared = enemies.hasFree && isAttackTarget;
        for (EnemyState const& state : enemies.enemies)
        {
            if (state.kind == ControlKind::None || (state.kind == ControlKind::Feared && !skipFeared) ||
                IsOrderedTarget(botAI, state.guid))
                continue;

            exclusions.insert(state.guid);
        }
    }
}

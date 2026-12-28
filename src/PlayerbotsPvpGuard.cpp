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

        constexpr std::array<HiddenArea, 11> HIDDEN_AREAS = {{
            {"blade flurry", 10.0f, true},
            {"death and decay", 13.0f, false},
            {"explosive trap", 13.0f, true},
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
    }

    float PvpGuardMultiplier::GetValue(Action* action)
    {
        Match* match = _matchRef.GetWithNewRules(bot);
        if (!match)
            return 1.0f;

        EnemyList const& enemies = match->GetEnemies(bot);

        if (CastSpellAction* spellAction = dynamic_cast<CastSpellAction*>(action))
            return IsSpellBlocked(spellAction, enemies) ? 0.0f : 1.0f;

        if (!enemies.hasBreakable && !enemies.hasFeared)
            return 1.0f;

        if (dynamic_cast<AttackAction*>(action))
        {
            Unit const* target = action->GetTarget();
            if (IsOffLimits(botAI, enemies, target))
            {
                LogBlock("CC-1", target, action->getName());
                return 0.0f;
            }

            // CC-3: do not pick a feared enemy while there is another one.
            if (target && enemies.hasFree && enemies.GetKind(target->GetGUID()) == ControlKind::Feared &&
                target != AI_VALUE(Unit*, "current target") && !IsOrderedTarget(botAI, target->GetGUID()))
            {
                LogBlock("CC-3", target, action->getName());
                return 0.0f;
            }
        }
        else if (dynamic_cast<DropTargetAction*>(action))
        {
            Unit const* target = AI_VALUE(Unit*, "current target");
            if (!target || enemies.GetKind(target->GetGUID()) == ControlKind::None)
                return 1.0f;

            // Without a target a healer would leave the combat engine, and with it most of its healing.
            if (PlayerbotAI::IsHeal(bot))
                return 0.0f;

            // HUMAN-4: upstream drops polymorphed and feared targets, also when a human ordered the attack.
            if (IsOrderedTarget(botAI, target->GetGUID()))
            {
                LogBlock("HUMAN-4", target, action->getName());
                return 0.0f;
            }
        }

        return 1.0f;
    }

    bool PvpGuardMultiplier::IsSpellBlocked(CastSpellAction* action, EnemyList const& enemies)
    {
        std::string const spell = action->getSpell();

        // "pvp break control" decides about these two.
        if (spell == "every man for himself" || spell == "will of the forsaken")
            return true;

        SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(AI_VALUE2(uint32, "spell id", spell));
        if (spellInfo && GetDiminishingReturnsGroupForSpell(spellInfo, false) != DIMINISHING_NONE)
        {
            Unit* target = action->GetTarget();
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

    void AppendControlledEnemies(PlayerbotAI* botAI, EnemyList const& enemies, GuidSet& exclusions,
                                 TargetValueExclusionType type)
    {
        bool const skipFeared = enemies.hasFree && (type == TargetValueExclusionType::DpsTarget ||
                                                    type == TargetValueExclusionType::TankTarget);

        for (EnemyState const& state : enemies.enemies)
        {
            if (state.kind == ControlKind::None || (state.kind == ControlKind::Feared && !skipFeared) ||
                IsOrderedTarget(botAI, state.guid))
                continue;

            exclusions.insert(state.guid);
        }
    }
}

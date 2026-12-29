/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#include "PlayerbotsPvpControl.h"
#include "Battleground.h"
#include "CharmInfo.h"
#include "Creature.h"
#include "Group.h"
#include "Map.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "PlayerbotAIConfig.h"
#include "Playerbots.h"
#include "PlayerbotsPvpLog.h"
#include "RtiTargetValue.h"
#include "Spell.h"
#include "SpellAuraEffects.h"
#include "SpellAuras.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "Timer.h"
#include <algorithm>

namespace PlayerbotsPvp
{
    namespace
    {
        constexpr uint32 REFRESH_INTERVAL_MS = 100;

        // CC-4: open on the last enemy this long before its control ends.
        constexpr int32 OPEN_BEFORE_END_MS = 1500;
        // CC-4: a team below these values uses the control to recover.
        constexpr float REST_HEALTH_PCT = 90.0f;
        constexpr float REST_MANA_PCT = 70.0f;

        // Players move while a spell is on its way.
        constexpr float AREA_MARGIN = 3.0f;
        constexpr float CHAIN_JUMP_RANGE = 10.0f;

        // The second spell comes from the trap that the arrow leaves, so it is not in the spell data.
        constexpr uint32 FREEZING_ARROW = 60192;
        constexpr uint32 FREEZING_ARROW_EFFECT = 60210;

        // KICK-1: a heal on somebody below this health decides the fight.
        constexpr float DECISIVE_HEAL_HEALTH_PCT = 50.0f;

        Aura const* FindBreakableControl(Unit const* unit)
        {
            Aura const* longest = nullptr;
            for (AuraType const type : {SPELL_AURA_MOD_CONFUSE, SPELL_AURA_MOD_STUN, SPELL_AURA_MOD_PACIFY_SILENCE})
            {
                for (AuraEffect const* effect : unit->GetAuraEffectsByType(type))
                {
                    Aura const* aura = effect->GetBase();
                    if (BreaksOnDamage(aura->GetSpellInfo()) &&
                        (!longest || aura->GetDuration() > longest->GetDuration()))
                        longest = aura;
                }
            }

            return longest;
        }

        ControlKind GetControlKind(Unit const* unit)
        {
            if (FindBreakableControl(unit))
                return ControlKind::Breakable;

            return unit->HasAuraType(SPELL_AURA_MOD_FEAR) ? ControlKind::Feared : ControlKind::None;
        }

        bool DealsDamage(SpellEffectInfo const& effect)
        {
            switch (effect.Effect)
            {
                case SPELL_EFFECT_SCHOOL_DAMAGE:
                case SPELL_EFFECT_HEALTH_LEECH:
                case SPELL_EFFECT_WEAPON_DAMAGE:
                case SPELL_EFFECT_WEAPON_DAMAGE_NOSCHOOL:
                case SPELL_EFFECT_WEAPON_PERCENT_DAMAGE:
                case SPELL_EFFECT_NORMALIZED_WEAPON_DMG:
                    return true;
                default:
                    return effect.IsAura(SPELL_AURA_PERIODIC_DAMAGE) ||
                           effect.IsAura(SPELL_AURA_PERIODIC_DAMAGE_PERCENT) ||
                           effect.IsAura(SPELL_AURA_PERIODIC_LEECH);
            }
        }

        bool IsAroundCaster(SpellEffectInfo const& effect)
        {
            // The target of a channel is listed with the caster as its reference.
            if (effect.TargetA.GetSelectionCategory() == TARGET_SELECT_CATEGORY_CHANNEL)
                return false;

            SpellTargetReferenceTypes const reference = effect.TargetA.GetReferenceType();
            return reference == TARGET_REFERENCE_TYPE_CASTER || reference == TARGET_REFERENCE_TYPE_SRC;
        }

        bool EffectsHitBystander(SpellInfo const* spellInfo, Player* caster, Position const& aimedAt,
                                 Unit const* aimedUnit, Unit const* enemy, bool triggered)
        {
            // Such a spell skips controlled enemies by itself.
            if (spellInfo->HasAttribute(SPELL_ATTR6_DO_NOT_CHAIN_TO_CROWD_CONTROLLED_TARGETS) &&
                enemy->HasUnitState(UNIT_STATE_CONTROLLED))
                return false;

            for (uint8 i = 0; i < MAX_SPELL_EFFECTS; ++i)
            {
                SpellEffectInfo const& effect = spellInfo->Effects[i];
                if (!effect.IsEffect())
                    continue;

                // Blizzard, Whirlwind, Mind Sear: the damage is in a second spell.
                if (!triggered && effect.TriggerSpell &&
                    (effect.IsEffect(SPELL_EFFECT_TRIGGER_SPELL) || effect.IsAura(SPELL_AURA_PERIODIC_TRIGGER_SPELL)))
                {
                    SpellInfo const* triggeredInfo = sSpellMgr->GetSpellInfo(effect.TriggerSpell);
                    if (triggeredInfo && EffectsHitBystander(triggeredInfo, caster, aimedAt, aimedUnit, enemy, true))
                        return true;
                }

                if (!DealsDamage(effect) || spellInfo->IsPositiveEffect(i))
                    continue;

                if (effect.ChainTarget > 1 && enemy != aimedUnit &&
                    enemy->GetExactDist(&aimedAt) <= CHAIN_JUMP_RANGE + AREA_MARGIN)
                    return true;

                if (!effect.IsTargetingArea() && !effect.IsEffect(SPELL_EFFECT_PERSISTENT_AREA_AURA))
                    continue;

                // Cones count as circles: the bot may turn before it casts.
                float const distance = IsAroundCaster(effect) ? enemy->GetExactDist(caster)
                                                              : enemy->GetExactDist(&aimedAt);
                if (distance <= effect.CalcRadius(caster) + AREA_MARGIN)
                    return true;
            }

            return false;
        }

        bool IsHealingSomebodyLow(Unit const* enemy)
        {
            Spell const* spell = enemy->GetCurrentSpell(CURRENT_GENERIC_SPELL);
            if (!spell || !spell->GetSpellInfo()->HasEffect(SPELL_EFFECT_HEAL))
                return false;

            Unit const* healed = spell->m_targets.GetUnitTarget();
            return healed && healed->GetHealthPct() < DECISIVE_HEAL_HEALTH_PCT;
        }

        bool IsWastedOn(Unit* enemy, DiminishingGroup group)
        {
            DiminishingLevels const level = enemy->GetDiminishing(group);
            return level >= DIMINISHING_LEVEL_IMMUNE ||
                   (level == DIMINISHING_LEVEL_3 && !IsHealingSomebodyLow(enemy));
        }

        // True if this cast should be cancelled to keep an enemy controlled.
        bool EndangersControl(Player* bot, PlayerbotAI* botAI, Spell const* spell, EnemyList const& enemies)
        {
            SpellInfo const* spellInfo = spell->GetSpellInfo();
            // Another control spell does no harm.
            if (GetDiminishingReturnsGroupForSpell(spellInfo, false) != DIMINISHING_NONE)
                return false;

            Unit const* target = spell->m_targets.GetUnitTarget();
            Position const* aimedAt = spell->m_targets.GetDstPos();
            if (!aimedAt)
                aimedAt = target ? target : static_cast<Unit const*>(bot);

            for (EnemyState const& state : enemies.enemies)
            {
                if (state.kind != ControlKind::Breakable || IsOrderedTarget(botAI, state.guid))
                    continue;

                if (target && target->GetGUID() == state.guid)
                    return true;

                Unit const* enemy = ObjectAccessor::GetPlayer(*bot, state.guid);
                if (enemy && HitsBystander(spellInfo, bot, *aimedAt, target, enemy))
                    return true;
            }

            return false;
        }
    }

    bool IsFighting(Player const* player, Battleground const* bg)
    {
        return player && player->IsInWorld() && player->GetInstanceId() == bg->GetInstanceID() && player->IsAlive() &&
               !player->HasSpiritOfRedemptionAura();
    }

    bool BreaksOnDamage(SpellInfo const* spellInfo)
    {
        if (spellInfo->AuraInterruptFlags & (AURA_INTERRUPT_FLAG_TAKE_DAMAGE | AURA_INTERRUPT_FLAG_DIRECT_DAMAGE))
            return true;

        // Hex, and spells like Hungering Cold and Dragon's Breath whose single charge is used up by a hit.
        return spellInfo->Mechanic == MECHANIC_POLYMORPH || (spellInfo->ProcFlags && spellInfo->ProcCharges == 1);
    }

    bool IsLostWhenAttacked(SpellInfo const* spellInfo)
    {
        return BreaksOnDamage(spellInfo) || spellInfo->HasAura(SPELL_AURA_MOD_FEAR) ||
               spellInfo->HasAura(SPELL_AURA_SCHOOL_IMMUNITY);
    }

    bool TakesOutOfFight(SpellInfo const* spellInfo)
    {
        return spellInfo->HasAura(SPELL_AURA_MOD_STUN) || spellInfo->HasAura(SPELL_AURA_MOD_FEAR) ||
               spellInfo->HasAura(SPELL_AURA_MOD_CONFUSE) || spellInfo->HasAura(SPELL_AURA_MOD_PACIFY_SILENCE);
    }

    SpellInfo const* GetControlInfo(SpellInfo const* spellInfo)
    {
        if (spellInfo->Id == FREEZING_ARROW)
            return sSpellMgr->AssertSpellInfo(FREEZING_ARROW_EFFECT);

        for (SpellEffectInfo const& effect : spellInfo->Effects)
        {
            if (!effect.IsEffect(SPELL_EFFECT_TRIGGER_SPELL))
                continue;

            SpellInfo const* triggered = sSpellMgr->GetSpellInfo(effect.TriggerSpell);
            if (triggered && TakesOutOfFight(triggered))
                return triggered;
        }

        return spellInfo;
    }

    Aura const* FindControl(Player const* player)
    {
        Aura const* longest = nullptr;
        for (AuraType const type : {SPELL_AURA_MOD_STUN, SPELL_AURA_MOD_FEAR, SPELL_AURA_MOD_CONFUSE,
                                    SPELL_AURA_MOD_PACIFY_SILENCE, SPELL_AURA_MOD_SILENCE})
        {
            if (type == SPELL_AURA_MOD_SILENCE && player->getPowerType() != POWER_MANA)
                continue;

            for (AuraEffect const* effect : player->GetAuraEffectsByType(type))
            {
                Aura const* aura = effect->GetBase();
                if (aura->IsPermanent())
                    return aura;

                if (!longest || aura->GetDuration() > longest->GetDuration())
                    longest = aura;
            }
        }

        return longest;
    }

    HumanOrders GetHumanOrders(PlayerbotAI* botAI)
    {
        HumanOrders orders;
        AiObjectContext* context = botAI->GetAiObjectContext();
        // Both "attack" and "attack rti target" store exactly one.
        GuidVector const attack = AI_VALUE(GuidVector, "prioritized targets");
        if (!attack.empty())
            orders.attack = attack.front();

        if (Group const* group = botAI->GetBot()->GetGroup())
        {
            int32 const icon = RtiTargetValue::GetRtiIndex(AI_VALUE(std::string, "rti"));
            if (icon >= 0)
                orders.icon = group->GetTargetIcon(icon);
        }

        return orders;
    }

    bool IsOrderedTarget(PlayerbotAI* botAI, ObjectGuid guid) { return GetHumanOrders(botAI).Has(guid); }

    bool HitsBystander(SpellInfo const* spellInfo, Player* caster, Position const& aimedAt, Unit const* aimedUnit,
                       Unit const* enemy)
    {
        return EffectsHitBystander(spellInfo, caster, aimedAt, aimedUnit, enemy, false);
    }

    bool IsControlWasted(SpellInfo const* spellInfo, Player* caster, Unit* target, EnemyList const& enemies)
    {
        // These are also used to close in, to stop a cast or to get power back, which works without the control.
        if (spellInfo->HasEffect(SPELL_EFFECT_CHARGE) || spellInfo->HasEffect(SPELL_EFFECT_INTERRUPT_CAST) ||
            spellInfo->HasEffect(SPELL_EFFECT_ENERGIZE) || spellInfo->HasEffect(SPELL_EFFECT_ENERGIZE_PCT))
            return false;

        DiminishingGroup const group = GetDiminishingReturnsGroupForSpell(spellInfo, false);
        if (group == DIMINISHING_TAUNT || group == DIMINISHING_CHARGE ||
            GetDiminishingReturnsGroupType(group) == DRTYPE_NONE)
            return false;

        float radius = 0.0f;
        for (SpellEffectInfo const& effect : spellInfo->Effects)
            if (effect.IsEffect() && effect.IsTargetingArea())
                radius = std::max(radius, effect.CalcRadius(caster));

        if (radius <= 0.0f)
            return target && std::any_of(enemies.enemies.begin(), enemies.enemies.end(),
                                         [target](EnemyState const& state)
                                         { return state.guid == target->GetGUID(); }) &&
                   IsWastedOn(target, group);

        // Around the bot or in front of it: one good target is enough.
        bool hitsAnyone = false;
        for (EnemyState const& state : enemies.enemies)
        {
            Unit* enemy = ObjectAccessor::GetPlayer(*caster, state.guid);
            if (!enemy || enemy->GetExactDist(caster) > radius)
                continue;

            if (!IsWastedOn(enemy, group))
                return false;

            hitsAnyone = true;
        }

        return hitsAnyone;
    }

    bool EnemyList::Contains(ObjectGuid guid) const
    {
        return std::any_of(enemies.begin(), enemies.end(),
                           [guid](EnemyState const& state) { return state.guid == guid; });
    }

    ControlKind EnemyList::GetKind(ObjectGuid guid) const
    {
        for (EnemyState const& state : enemies)
            if (state.guid == guid)
                return state.kind;

        return ControlKind::None;
    }

    void ControlWatch::Refresh(Battleground* bg, uint32 now, std::array<bool, PVP_TEAMS_COUNT> const& newRules)
    {
        if (_refreshed && getMSTimeDiff(_lastRefresh, now) < REFRESH_INTERVAL_MS)
            return;

        _refreshed = true;
        _lastRefresh = now;

        for (EnemyList& side : _sides)
        {
            side.enemies.clear();
            side.hasBreakable = false;
            side.hasFeared = false;
            side.hasFree = false;
        }

        for (auto const& [guid, player] : bg->GetPlayers())
        {
            if (!IsFighting(player, bg))
                continue;

            EnemyList& side = _sides[Opponent(player->GetBgTeamId())];
            ControlKind const kind = GetControlKind(player);
            side.enemies.push_back({guid, kind});
            side.hasBreakable |= kind == ControlKind::Breakable;
            side.hasFeared |= kind == ControlKind::Feared;
            side.hasFree |= kind == ControlKind::None;
        }

        for (TeamId const side : {TEAM_ALLIANCE, TEAM_HORDE})
        {
            if (!newRules[side] || !_sides[side].hasBreakable)
                continue;

            ReleaseLastEnemy(bg, side);
            if (_sides[side].hasBreakable)
                StopAttacks(bg, side);
        }
    }

    // CC-4: with one enemy left, use its control to recover, and attack it just before it is free again.
    void ControlWatch::ReleaseLastEnemy(Battleground* bg, TeamId side)
    {
        EnemyList& list = _sides[side];
        if (list.enemies.size() != 1)
            return;

        Player const* enemy = ObjectAccessor::GetPlayer(bg->GetBgMap(), list.enemies.front().guid);
        Aura const* control = enemy ? FindBreakableControl(enemy) : nullptr;
        if (!control)
            return;

        if (control->GetDuration() > OPEN_BEFORE_END_MS)
        {
            for (auto const& [guid, player] : bg->GetPlayers())
            {
                if (!IsFighting(player, bg) || player->GetBgTeamId() != side)
                    continue;

                if (player->GetHealthPct() < REST_HEALTH_PCT ||
                    (player->getPowerType() == POWER_MANA && player->GetPowerPct(POWER_MANA) < REST_MANA_PCT))
                    return;
            }
        }

        list.enemies.front().kind = ControlKind::None;
        list.hasBreakable = false;
        list.hasFree = true;
    }

    // Bots do not think during a cast or right after one. So whoever thinks first stops the whole team, pets included.
    void ControlWatch::StopAttacks(Battleground* bg, TeamId side) const
    {
        EnemyList const& list = _sides[side];
        for (auto const& [guid, bot] : bg->GetPlayers())
        {
            if (!IsFighting(bot, bg) || bot->GetBgTeamId() != side)
                continue;

            PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
            if (!botAI)
                continue;

            auto const isOffLimits = [&list, botAI](Unit const* unit)
            {
                return unit && list.GetKind(unit->GetGUID()) == ControlKind::Breakable &&
                       !IsOrderedTarget(botAI, unit->GetGUID());
            };

            if (isOffLimits(bot->GetVictim()))
            {
                PVP_DECISION(bot, "CC-1", bot->GetVictim(), "stop attacking, control breaks on damage");
                bot->AttackStop();
            }

            // Auto Shot and wands
            Spell const* repeated = bot->GetCurrentSpell(CURRENT_AUTOREPEAT_SPELL);
            if (repeated && isOffLimits(repeated->m_targets.GetUnitTarget()))
                bot->InterruptSpell(CURRENT_AUTOREPEAT_SPELL);

            for (CurrentSpellTypes const type : {CURRENT_GENERIC_SPELL, CURRENT_CHANNELED_SPELL})
            {
                Spell const* spell = bot->GetCurrentSpell(type);
                if (!spell || (type == CURRENT_GENERIC_SPELL && spell->getState() != SPELL_STATE_PREPARING) ||
                    !EndangersControl(bot, botAI, spell, list))
                    continue;

                PVP_DECISION(bot, "CC-1", spell->m_targets.GetUnitTarget(),
                             std::string("cancel ") + spell->GetSpellInfo()->SpellName[0]);
                bot->InterruptSpell(type);
                // The bot was going to sleep until the end of the cast.
                botAI->SetNextCheckDelay(sPlayerbotAIConfig.ReactDelay);
            }

            for (Unit* unit : bot->m_Controlled)
            {
                Creature* pet = unit->ToCreature();
                if (!pet || !isOffLimits(pet->GetVictim()))
                    continue;

                pet->AttackStop();
                pet->InterruptNonMeleeSpells(false);
                if (CharmInfo* charmInfo = pet->GetCharmInfo())
                    charmInfo->SetIsCommandAttack(false);
            }
        }
    }
}

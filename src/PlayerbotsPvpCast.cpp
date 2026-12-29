/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#include "PlayerbotsPvpCast.h"
#include "Battleground.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "Playerbots.h"
#include "PlayerbotsPvpLog.h"
#include "PlayerbotsPvpTarget.h"
#include "ServerFacade.h"
#include "Spell.h"
#include "SpellAuraEffects.h"
#include "SpellAuras.h"
#include "SpellHistory.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "StringFormat.h"
#include "Timer.h"
#include <algorithm>
#include <array>
#include <span>
#include <utility>

namespace PlayerbotsPvp
{
    namespace
    {
        // CC-11: the next control may land this long before the current one ends.
        constexpr int32 CHAIN_MS = 750;
        // CC-12
        constexpr uint32 RETRY_MS = 3000;
        // CC-13: how long a bot with only instant control leaves the CC target to its teammates.
        constexpr uint32 INSTANT_WAIT_MS = 1000;
        constexpr uint32 LOG_REPEAT_MS = 3000;

        // Players move while the bot decides.
        constexpr float AREA_MARGIN = 3.0f;
        // Gouge and Cheap Shot throw away the combo points on another enemy.
        constexpr uint8 MAX_LOST_COMBO_POINTS = 2;
        constexpr uint8 MIN_KIDNEY_SHOT_POINTS = 2;
        // Intercept takes the Warrior along. This close to the kill target it is soon back.
        constexpr float MAX_CHARGE_AWAY = 10.0f;
        // A new stance costs rage, and upstream changes back to its own.
        constexpr uint32 STANCE_RETRY_MS = 5000;

        // Freezing Arrow puts a trap under the target. It needs a moment to arm, and takes the first enemy it finds.
        constexpr uint32 FREEZING_ARROW = 60192;
        constexpr uint32 TRAP_ARMING_MS = 1000;
        constexpr float TRAP_RADIUS = 2.5f;
        // Until a control spell that had to fly shows on the target
        constexpr uint32 LANDING_MARGIN_MS = 500;

        // Cheapest first (CC-13).
        constexpr std::array<char const*, 3> MAGE_CC_TARGET = {"polymorph", "dragon's breath", "deep freeze"};
        constexpr std::array<char const*, 5> MAGE_ATTACKER = {"deep freeze", "dragon's breath", "polymorph",
                                                              "frost nova", "slow"};
        constexpr std::array<char const*, 3> ROGUE_CC_TARGET = {"sap", "gouge", "blind"};
        constexpr std::array<char const*, 5> ROGUE_ATTACKER = {"gouge", "kidney shot", "cheap shot", "blind",
                                                               "dismantle"};
        constexpr std::array<char const*, 3> PRIEST_SPELLS = {"psychic scream", "psychic horror", "silence"};

        constexpr std::array<char const*, 4> WARRIOR_CC_TARGET = {"concussion blow", "shockwave", "intercept",
                                                                  "intimidating shout"};
        constexpr std::array<char const*, 7> WARRIOR_ATTACKER = {"intercept", "concussion blow", "shockwave",
                                                                 "intimidating shout", "disarm", "piercing howl",
                                                                 "hamstring"};

        constexpr std::array<char const*, 2> WARLOCK_CC_TARGET = {"fear", "death coil"};
        constexpr std::array<char const*, 3> WARLOCK_ATTACKER = {"death coil", "howl of terror", "fear"};
        constexpr std::array<char const*, 1> DRUID_CC_TARGET = {"cyclone"};
        constexpr std::array<char const*, 2> DRUID_ATTACKER = {"cyclone", "entangling roots"};
        constexpr std::array<char const*, 2> PALADIN_SPELLS = {"repentance", "hammer of justice"};
        constexpr std::array<char const*, 1> SHAMAN_SPELLS = {"hex"};
        constexpr std::array<char const*, 1> DEATH_KNIGHT_SPELLS = {"strangulate"};
        constexpr std::array<char const*, 2> HUNTER_CC_TARGET = {"freezing arrow", "scatter shot"};
        constexpr std::array<char const*, 2> HUNTER_ATTACKER = {"scatter shot", "freezing arrow"};

        constexpr std::array<std::pair<uint32, ShapeshiftForm>, 3> STANCES = {{
            {2458, FORM_BERSERKERSTANCE},
            {71, FORM_DEFENSIVESTANCE},
            {2457, FORM_BATTLESTANCE},
        }};

        // How much rage a Warrior keeps in a new stance, times 10 like all rage in the core.
        constexpr uint32 STANCE_MASTERY = 12678;
        constexpr int32 STANCE_MASTERY_RAGE = 100;
        constexpr std::array<std::pair<uint32, int32>, 3> TACTICAL_MASTERY_RAGE = {{
            {12295, 50},
            {12676, 100},
            {12677, 150},
        }};

        constexpr std::array<uint32, 2> MAGIC_SHIELDS = {
            31224,  // Cloak of Shadows
            48707,  // Anti-Magic Shell
        };

        std::span<char const* const> GetSpells(Player const* bot, bool savesAlly)
        {
            switch (bot->getClass())
            {
                case CLASS_MAGE:
                    return savesAlly ? std::span<char const* const>(MAGE_ATTACKER) : MAGE_CC_TARGET;
                case CLASS_ROGUE:
                    return savesAlly ? std::span<char const* const>(ROGUE_ATTACKER) : ROGUE_CC_TARGET;
                case CLASS_PRIEST:
                    return PRIEST_SPELLS;
                case CLASS_WARRIOR:
                    return savesAlly ? std::span<char const* const>(WARRIOR_ATTACKER) : WARRIOR_CC_TARGET;
                case CLASS_WARLOCK:
                    return savesAlly ? std::span<char const* const>(WARLOCK_ATTACKER) : WARLOCK_CC_TARGET;
                case CLASS_DRUID:
                    return savesAlly ? std::span<char const* const>(DRUID_ATTACKER) : DRUID_CC_TARGET;
                case CLASS_PALADIN:
                    return PALADIN_SPELLS;
                case CLASS_SHAMAN:
                    return SHAMAN_SPELLS;
                case CLASS_DEATH_KNIGHT:
                    return DEATH_KNIGHT_SPELLS;
                case CLASS_HUNTER:
                    return savesAlly ? std::span<char const* const>(HUNTER_ATTACKER) : HUNTER_CC_TARGET;
                default:
                    return {};
            }
        }

        // For cats and bears a cast costs more than the control is worth: they would leave their form and stand still.
        // With Predator's Swiftness it is instant.
        bool HasOnlyInstantCasts(Player* bot)
        {
            return bot->getClass() == CLASS_DRUID && PlayerbotAI::IsMelee(bot, true);
        }

        // The others have only instant control.
        bool HasControlWithCastTime(Player* bot)
        {
            switch (bot->getClass())
            {
                case CLASS_MAGE:
                case CLASS_SHAMAN:
                case CLASS_WARLOCK:
                    return true;
                case CLASS_DRUID:
                    return !HasOnlyInstantCasts(bot);
                default:
                    return false;
            }
        }

        uint32 GetTravelTime(SpellInfo const* spellInfo, Player const* bot, Player const* target)
        {
            uint32 const armingMs = spellInfo->Id == FREEZING_ARROW ? TRAP_ARMING_MS : 0;
            if (spellInfo->Speed <= 0.0f)
                return armingMs;

            return armingMs + uint32(bot->GetExactDist(target) / spellInfo->Speed * IN_MILLISECONDS);
        }

        // 0 for a spell with a single target
        float GetAreaRadius(SpellInfo const* spellInfo, Player* bot)
        {
            float radius = 0.0f;
            for (SpellEffectInfo const& effect : spellInfo->Effects)
                if (effect.IsEffect() && effect.IsTargetingArea())
                    radius = std::max(radius, effect.CalcRadius(bot));

            return radius;
        }

        int32 GetRageAfterStanceChange(Player const* bot)
        {
            int32 kept = bot->HasSpell(STANCE_MASTERY) ? STANCE_MASTERY_RAGE : 0;
            for (auto const& [talent, rage] : TACTICAL_MASTERY_RAGE)
                if (bot->HasTalent(talent, bot->GetActiveSpec()))
                    kept += rage;

            return std::min(kept, int32(bot->GetPower(POWER_RAGE)));
        }

        // Any damage over time that is still running when the control lands ends it.
        bool HasDotAt(Player const* target, uint32 landsInMs)
        {
            for (AuraType const type :
                 {SPELL_AURA_PERIODIC_DAMAGE, SPELL_AURA_PERIODIC_DAMAGE_PERCENT, SPELL_AURA_PERIODIC_LEECH})
                for (AuraEffect const* effect : target->GetAuraEffectsByType(type))
                    if (effect->GetBase()->IsPermanent() || effect->GetBase()->GetDuration() > int32(landsInMs))
                        return true;

            return false;
        }

        bool ReflectsOrResists(Player const* target, SpellInfo const* spellInfo)
        {
            // Intimidating Shout is listed as magic, but it is a physical ability.
            if (spellInfo->DmgClass != SPELL_DAMAGE_CLASS_MAGIC || spellInfo->HasAttribute(SPELL_ATTR0_IS_ABILITY))
                return false;

            // Spell Reflection, Grounding Totem
            return target->HasAuraType(SPELL_AURA_REFLECT_SPELLS) ||
                   target->HasAuraType(SPELL_AURA_REFLECT_SPELLS_SCHOOL) ||
                   target->HasAuraType(SPELL_AURA_SPELL_MAGNET) ||
                   std::any_of(MAGIC_SHIELDS.begin(), MAGIC_SHIELDS.end(),
                               [target](uint32 id) { return target->HasAura(id); });
        }

        // The damage of a spell like Intercept can still work when its stun does not.
        bool IsImmuneTo(Player* target, SpellInfo const* spellInfo, SpellInfo const* controlInfo)
        {
            // Repentance on a bear, Hex on a tree
            if (!spellInfo->CheckTargetCreatureType(target))
                return true;

            if (target->IsImmunedToSpell(spellInfo) || target->IsImmunedToSpell(controlInfo))
                return true;

            for (uint8 i = 0; i < MAX_SPELL_EFFECTS; ++i)
            {
                SpellEffectInfo const& effect = controlInfo->Effects[i];
                if ((effect.IsAura(SPELL_AURA_MOD_STUN) || effect.IsAura(SPELL_AURA_MOD_FEAR) ||
                     effect.IsAura(SPELL_AURA_MOD_CONFUSE)) && target->IsImmunedToSpellEffect(controlInfo, i))
                    return true;
            }

            return false;
        }

        DiminishingLevels GetLevel(Player* target, DiminishingGroup group)
        {
            return GetDiminishingReturnsGroupType(group) == DRTYPE_NONE ? DIMINISHING_LEVEL_1
                                                                        : target->GetDiminishing(group);
        }
    }

    bool PvpCastControlTrigger::IsActive()
    {
        Match* match = _matchRef.GetWithNewRules(bot);
        if (!match)
            return false;

        TeamPlan const& plan = match->GetPlan(bot);
        return !plan.GetCcTarget().IsEmpty() || !plan.GetAttackerOfAlly().IsEmpty();
    }

    bool PvpCastControlAction::Execute(Event /*event*/)
    {
        Match* match = _matchRef.GetWithNewRules(bot);
        if (!match || bot->IsNonMeleeSpellCast(false))
            return false;

        uint32 const now = getMSTime();
        CheckLastCast(now);
        // Still on its way
        if (_castSpell)
            return false;

        TeamPlan const& plan = match->GetPlan(bot);
        ObjectGuid const ccTargetGuid = plan.GetCcTarget();
        ObjectGuid const attackerGuid = plan.GetAttackerOfAlly();

        Player* ccTarget = ccTargetGuid.IsEmpty() ? nullptr : ObjectAccessor::GetPlayer(*bot, ccTargetGuid);
        uint32 const freeMs = GetFreeTime(ccTarget, now);

        Situation situation;
        situation.enemies = &match->GetEnemies(bot);
        situation.killTarget = plan.GetKillTarget();
        situation.killChance = plan.HasKillChance();

        // CC-6: before anything else, but there may be nothing the bot can do.
        if (!attackerGuid.IsEmpty())
        {
            situation.target = ObjectAccessor::GetPlayer(*bot, attackerGuid);
            situation.savesAlly = true;
            situation.mayBreak = !plan.IsBeingAttacked(attackerGuid);
            // A Priest or Warlock about to die has little else. The team can go on, since a fear tolerates some damage.
            situation.mayFearAnyone = (bot->getClass() == CLASS_PRIEST || bot->getClass() == CLASS_WARLOCK) &&
                                      plan.GetAllyInDanger() == bot->GetGUID();
            if (TryControl(situation))
                return true;
        }

        // A healer has something better to do than to control somebody else while an ally may die.
        if (!ccTarget || (plan.IsAllyInDanger() && PlayerbotAI::IsHeal(bot)))
            return false;

        situation.target = ccTarget;
        situation.savesAlly = false;
        situation.mayFearAnyone = false;
        situation.mayBreak = !plan.IsBeingAttacked(ccTargetGuid);
        situation.freeMs = freeMs;
        return TryControl(situation);
    }

    bool PvpCastControlAction::TryControl(Situation& situation)
    {
        Player* target = situation.target;
        if (!target || !IsFighting(target, bot->GetBattleground()) || !bot->CanSeeOrDetect(target))
            return false;

        situation.control = FindControl(target);
        // Too early for any control, whatever its cast time
        if (situation.control && situation.control->IsPermanent())
            return false;

        if (!LookAtTeam(situation))
        {
            LogWait(target, getMSTime());
            return false;
        }

        // DUO-5: another type at full duration is better than the same type at half (CC-8).
        std::span<char const* const> const spells = GetSpells(bot, situation.savesAlly);
        for (bool const halfDuration : {false, true})
        {
            if (halfDuration && !situation.savesAlly && !situation.killChance)
                break;

            for (char const* spell : spells)
                if (TryCast(spell, situation, halfDuration))
                    return true;
        }

        return false;
    }

    bool PvpCastControlAction::TryCast(char const* spell, Situation const& situation, bool halfDuration)
    {
        uint32 const spellId = AI_VALUE2(uint32, "spell id", spell);
        SpellInfo const* spellInfo = spellId ? sSpellMgr->GetSpellInfo(spellId) : nullptr;
        if (!spellInfo || !bot->HasSpell(spellId) || bot->GetSpellHistory()->HasCooldown(spellId) ||
            bot->GetSpellHistory()->HasGlobalCooldown(spellInfo))
            return false;

        uint32 const now = getMSTime();
        // CC-12
        if (_failedSpell == spellId && getMSTimeDiff(_failedTime, now) < RETRY_MS)
            return false;

        Player* target = situation.target;
        SpellInfo const* controlInfo = GetControlInfo(spellInfo);
        DiminishingLevels const level = GetLevel(target, GetDiminishingReturnsGroupForSpell(controlInfo, false));
        if (level != (halfDuration ? DIMINISHING_LEVEL_2 : DIMINISHING_LEVEL_1))
            return false;

        uint32 const castMs = spellInfo->CalcCastTime(bot);
        uint32 const travelMs = GetTravelTime(spellInfo, bot, target);
        if (!IsUsefulOn(spellInfo, situation, castMs, travelMs) || !CanReach(spellInfo, situation) ||
            ReflectsOrResists(target, spellInfo) || IsImmuneTo(target, spellInfo, controlInfo))
            return false;

        // Without this the bot would turn to the enemy again and again while it waits for energy.
        if (int32(bot->GetPower(Powers(spellInfo->PowerType))) <
            spellInfo->CalcPowerCost(bot, spellInfo->GetSchoolMask()))
            return false;

        if (!bot->IsWithinLOSInMap(target))
            return false;

        // The spell follows on the next think.
        if (castMs && bot->isMoving())
            return StopWalking(botAI);

        if (bot->getClass() == CLASS_WARRIOR &&
            spellInfo->CheckShapeshift(bot->GetShapeshiftForm()) != SPELL_CAST_OK)
            return ChangeStance(spellInfo, situation);

        if ((bot->getClass() == CLASS_DRUID || bot->getClass() == CLASS_SHAMAN) && !LeaveForm(spellInfo))
            return false;

        if (!botAI->CanCastSpell(spellId, target))
            return false;

        // Dragon's Breath, Shockwave
        if (GetAreaRadius(spellInfo, bot) > 0.0f)
            ServerFacade::instance().SetFacingTo(bot, target);

        std::string const reason = Acore::StringFormat(
            "cast {}, {} duration, {}{}", spell, halfDuration ? "half" : "full",
            situation.savesAlly ? "attacks an ally in danger" : "CC target",
            situation.control ? Acore::StringFormat(", after {} with {} ms left",
                                                    situation.control->GetSpellInfo()->SpellName[LOCALE_enUS],
                                                    situation.control->GetDuration())
                              : "");
        // The cast can change the auras of the target, so "control" must not be used after it.
        bool const isChain = situation.control != nullptr;
        if (!botAI->CastSpell(spellId, target))
            return false;

        PVP_DECISION(bot, situation.savesAlly ? "CC-6" : (isChain ? "CC-11" : "CC-10"), target, reason);

        _castSpell = spellId;
        _castAura = controlInfo->Id;
        _castStart = now;
        _castMs = castMs;
        _travelMs = travelMs ? travelMs + LANDING_MARGIN_MS : 0;
        _castTarget = target->GetGUID();
        return true;
    }

    bool PvpCastControlAction::LeaveForm(SpellInfo const* spellInfo)
    {
        if (spellInfo->CheckShapeshift(bot->GetShapeshiftForm()) == SPELL_CAST_OK)
            return true;

        Unit::AuraEffectList const& forms = bot->GetAuraEffectsByType(SPELL_AURA_MOD_SHAPESHIFT);
        if (forms.empty())
            return false;

        // Upstream changes back afterwards, and that costs mana too.
        SpellInfo const* formInfo = forms.front()->GetSpellInfo();
        if (int32(bot->GetPower(POWER_MANA)) < spellInfo->CalcPowerCost(bot, spellInfo->GetSchoolMask()) +
                                                   formInfo->CalcPowerCost(bot, formInfo->GetSchoolMask()))
            return false;

        bot->RemoveAurasByType(SPELL_AURA_MOD_SHAPESHIFT);
        return true;
    }

    // The spell follows on the next think.
    bool PvpCastControlAction::ChangeStance(SpellInfo const* spellInfo, Situation const& situation)
    {
        uint32 const now = getMSTime();
        // CC-13: not worth the rage in quiet moments, and never for a slow
        if ((!situation.savesAlly && !situation.killChance) || spellInfo->HasAura(SPELL_AURA_MOD_DECREASE_SPEED) ||
            (_stanceTime && getMSTimeDiff(_stanceTime, now) < STANCE_RETRY_MS) ||
            GetRageAfterStanceChange(bot) < spellInfo->CalcPowerCost(bot, spellInfo->GetSchoolMask()))
            return false;

        for (auto const& [stance, form] : STANCES)
        {
            if (spellInfo->CheckShapeshift(form) != SPELL_CAST_OK || !bot->HasSpell(stance) ||
                !botAI->CanCastSpell(stance, bot) || !botAI->CastSpell(stance, bot))
                continue;

            _stanceTime = now;
            PVP_DECISION(bot, situation.savesAlly ? "CC-6" : "CC-10", situation.target,
                         Acore::StringFormat("change stance for {}", spellInfo->SpellName[LOCALE_enUS]));
            return true;
        }

        return false;
    }

    bool PvpCastControlAction::IsUsefulOn(SpellInfo const* spellInfo, Situation const& situation, uint32 castMs,
                                          uint32 travelMs) const
    {
        // A healer cannot stop healing for a whole cast while an ally may die.
        if (castMs && (HasOnlyInstantCasts(bot) || (situation.savesAlly && PlayerbotAI::IsHeal(bot))))
            return false;

        uint32 const landsInMs = castMs + travelMs;
        Player const* target = situation.target;
        SpellInfo const* controlInfo = GetControlInfo(spellInfo);
        DiminishingGroup const group = GetDiminishingReturnsGroupForSpell(controlInfo, false);

        // CC-9 and CC-11: what counts is the moment the spell lands.
        if (situation.control)
        {
            int32 const leftWhenLanded = situation.control->GetDuration() - int32(landsInMs);
            if (leftWhenLanded > CHAIN_MS)
                return false;

            if (leftWhenLanded > 0 &&
                GetDiminishingReturnsGroupForSpell(situation.control->GetSpellInfo(), false) == group)
                return false;
        }

        if (BreaksOnDamage(controlInfo) && (!situation.mayBreak || HasDotAt(target, landsInMs)))
            return false;

        if (IsLostWhenAttacked(controlInfo) && !situation.mayBreak && !situation.mayFearAnyone)
            return false;

        if (!TakesOutOfFight(controlInfo))
        {
            // Silence is also the bot's interrupt, so keep it for the moments that count.
            if (spellInfo->HasAura(SPELL_AURA_MOD_SILENCE))
                return (situation.savesAlly || situation.killChance) && PlayerbotAI::IsCaster(situation.target, true);

            // Roots, slows and disarms: only against somebody who fights in melee, and never two of a kind.
            if (!situation.savesAlly || situation.control || !PlayerbotAI::IsMelee(situation.target, true))
                return false;

            if (group == DIMINISHING_DISARM)
                return target->getClass() != CLASS_DRUID && !target->HasAuraType(SPELL_AURA_MOD_DISARM);

            return !target->HasAuraType(SPELL_AURA_MOD_ROOT) &&
                   (group == DIMINISHING_CONTROLLED_ROOT || !target->HasAuraWithMechanic(1ULL << MECHANIC_SNARE));
        }

        if (group == DIMINISHING_CONTROLLED_STUN && spellInfo->NeedsComboPoints() &&
            bot->GetComboPoints(target) < MIN_KIDNEY_SHOT_POINTS)
            return false;

        if (spellInfo->HasEffect(SPELL_EFFECT_ADD_COMBO_POINTS) && bot->GetComboTargetGUID() != target->GetGUID() &&
            bot->GetComboPoints() > MAX_LOST_COMBO_POINTS)
            return false;

        if (situation.savesAlly)
            return true;

        // Do not give up stealth for the CC target. The opening on the kill target is worth more. Sap keeps it.
        if (bot->HasStealthAura() && !spellInfo->HasAttribute(SPELL_ATTR1_ALLOW_WHILE_STEALTHED))
            return false;

        // CC-13: instant control is for a kill chance, or for bots that have nothing else.
        return castMs || situation.killChance ||
               (!HasControlWithCastTime(bot) && !situation.control && situation.freeMs >= INSTANT_WAIT_MS);
    }

    bool PvpCastControlAction::CanReach(SpellInfo const* spellInfo, Situation const& situation) const
    {
        Player const* target = situation.target;
        if (spellInfo->Id == FREEZING_ARROW)
        {
            // It would walk out of the trap, or somebody else into it.
            if (target->isMoving())
                return false;

            for (EnemyState const& state : situation.enemies->enemies)
            {
                Player const* enemy =
                    state.guid == target->GetGUID() ? nullptr : ObjectAccessor::GetPlayer(*bot, state.guid);
                if (enemy && enemy->GetExactDist(target) <= TRAP_RADIUS + AREA_MARGIN)
                    return false;
            }
        }

        float const radius = GetAreaRadius(spellInfo, bot);
        if (radius <= 0.0f)
        {
            // Gouge
            if (spellInfo->HasAttribute(SPELL_ATTR0_CU_REQ_TARGET_FACING_CASTER) &&
                !target->HasInArc(static_cast<float>(M_PI), bot))
                return false;

            float const range = spellInfo->GetMaxRange(false, bot);
            if (range <= NOMINAL_MELEE_RANGE)
                return bot->IsWithinMeleeRange(target);

            if (spellInfo->HasEffect(SPELL_EFFECT_CHARGE) && !CanChargeAt(spellInfo, situation))
                return false;

            return bot->IsWithinCombatRange(target, range);
        }

        if (bot->GetExactDist(target) > radius)
            return false;

        // Whom else would it hit?
        for (EnemyState const& state : situation.enemies->enemies)
        {
            if (state.guid == target->GetGUID())
                continue;

            // It would break the control on this one, or force the team to stop attacking the kill target.
            bool const isProblem = state.kind == ControlKind::Breakable ||
                                   (state.guid == situation.killTarget && IsLostWhenAttacked(spellInfo) &&
                                    !situation.mayFearAnyone);
            Player const* enemy = isProblem ? ObjectAccessor::GetPlayer(*bot, state.guid) : nullptr;
            if (enemy && bot->GetExactDist(enemy) <= radius + AREA_MARGIN)
                return false;
        }

        return true;
    }

    // Intercept
    bool PvpCastControlAction::CanChargeAt(SpellInfo const* spellInfo, Situation const& situation) const
    {
        Player const* target = situation.target;
        if (bot->HasUnitState(UNIT_STATE_ROOT) ||
            bot->IsWithinCombatRange(target, bot->GetSpellMinRangeForTarget(target, spellInfo)))
            return false;

        if (situation.savesAlly || situation.killTarget.IsEmpty())
            return true;

        Player const* killTarget = ObjectAccessor::GetPlayer(*bot, situation.killTarget);
        return !killTarget || killTarget->GetExactDist(target) <= MAX_CHARGE_AWAY;
    }

    // PLAN-2. All bots of a match think one after another, and a cast is visible as soon as it starts. So of two
    // bots with the same idea the second one always sees the first.
    bool PvpCastControlAction::LookAtTeam(Situation& situation) const
    {
        Battleground* bg = bot->GetBattleground();
        if (!bg)
            return false;

        ObjectGuid const targetGuid = situation.target->GetGUID();
        for (auto const& [guid, player] : bg->GetPlayers())
        {
            if (player == bot || !IsFighting(player, bg) || player->GetBgTeamId() != bot->GetBgTeamId())
                continue;

            // HUMAN-9: respect what a human does. Bots stop attacking by themselves.
            bool const isHuman = IsRealPlayer(player);
            if (isHuman && player->GetVictim() == situation.target)
                situation.mayBreak = false;

            for (CurrentSpellTypes const type : {CURRENT_GENERIC_SPELL, CURRENT_CHANNELED_SPELL})
            {
                Spell const* spell = player->GetCurrentSpell(type);
                if (!spell || spell->getState() == SPELL_STATE_FINISHED ||
                    spell->m_targets.GetUnitTargetGUID() != targetGuid)
                    continue;

                if (TakesOutOfFight(spell->GetSpellInfo()))
                    return false;

                if (isHuman && !spell->GetSpellInfo()->IsPositive())
                    situation.mayBreak = false;
            }
        }

        return true;
    }

    uint32 PvpCastControlAction::GetFreeTime(Player const* ccTarget, uint32 now)
    {
        if (!ccTarget || FindControl(ccTarget))
        {
            _freeTarget.Clear();
            return 0;
        }

        if (_freeTarget != ccTarget->GetGUID())
        {
            _freeTarget = ccTarget->GetGUID();
            _freeSince = now;
        }

        return getMSTimeDiff(_freeSince, now);
    }

    // CC-12: interrupted, target out of sight, resisted or dispelled at once. In all cases it is no use to go on.
    void PvpCastControlAction::CheckLastCast(uint32 now)
    {
        if (!_castSpell)
            return;

        uint32 const age = getMSTimeDiff(_castStart, now);
        if (_travelMs && age < _castMs + _travelMs)
            return;

        uint32 const spellId = _castSpell;
        _castSpell = 0;

        // Too long ago to tell
        if (age > _castMs + _travelMs + RETRY_MS)
            return;

        Player const* target = ObjectAccessor::GetPlayer(*bot, _castTarget);
        if (!target || !target->IsAlive() || target->HasAura(_castAura, bot->GetGUID()))
            return;

        _failedSpell = spellId;
        _failedTime = now;
        PVP_DECISION(bot, "CC-12", target,
                     Acore::StringFormat("{} did not work, no new try for {} s",
                                         sSpellMgr->AssertSpellInfo(spellId)->SpellName[LOCALE_enUS],
                                         RETRY_MS / IN_MILLISECONDS));
    }

    void PvpCastControlAction::LogWait(Player const* target, uint32 now)
    {
        if (_lastWaitLog && getMSTimeDiff(_lastWaitLog, now) < LOG_REPEAT_MS)
            return;

        _lastWaitLog = now;
        PVP_DECISION(bot, "PLAN-2", target, "wait, a teammate is casting control on it");
    }
}

/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#include "PlayerbotsPvpBreak.h"
#include "Battleground.h"
#include "Item.h"
#include "ObjectAccessor.h"
#include "Opcodes.h"
#include "Player.h"
#include "Playerbots.h"
#include "PlayerbotsPvpLog.h"
#include "Random.h"
#include "SpellAuraEffects.h"
#include "SpellAuras.h"
#include "SpellHistory.h"
#include "SpellInfo.h"
#include "Timer.h"
#include "WorldPacket.h"
#include "WorldSession.h"
#include <array>

namespace PlayerbotsPvp
{
    namespace
    {
        enum BreakSpells
        {
            SPELL_WILL_OF_THE_FORSAKEN = 7744,
            SPELL_PVP_TRINKET = 42292,
            SPELL_EVERY_MAN_FOR_HIMSELF = 59752,
        };

        // BREAK-3 and BREAK-2
        constexpr int32 MIN_LEFT_MS = 2000;
        constexpr int32 LONG_LEFT_MS = 3000;
        constexpr float HEALER_ALLY_HEALTH_PCT = 50.0f;
        constexpr float KILL_TARGET_HEALTH_PCT = 25.0f;

        // BREAK-3: how long to wait for a teammate that could dispel the control.
        constexpr int32 DISPEL_WAIT_MS = 1500;
        constexpr float DISPEL_RANGE = 30.0f;

        constexpr uint32 MaskOf(DispelType type) { return 1u << type; }

        struct FriendlyDispel
        {
            uint32 spellId;
            uint32 dispelMask;
        };

        constexpr std::array<FriendlyDispel, 6> FRIENDLY_DISPELS = {{
            {988, MaskOf(DISPEL_MAGIC)},                                                     // Dispel Magic
            {4987, MaskOf(DISPEL_MAGIC) | MaskOf(DISPEL_DISEASE) | MaskOf(DISPEL_POISON)},   // Cleanse
            {475, MaskOf(DISPEL_CURSE)},                                                     // Remove Curse, mage
            {2782, MaskOf(DISPEL_CURSE)},                                                    // Remove Curse, druid
            {2893, MaskOf(DISPEL_POISON)},                                                   // Abolish Poison
            {51886, MaskOf(DISPEL_CURSE) | MaskOf(DISPEL_DISEASE) | MaskOf(DISPEL_POISON)},  // Cleanse Spirit
        }};

        // The control on the bot that lasts longest. Roots count only if nothing worse is active.
        struct OwnControl
        {
            Aura const* aura = nullptr;
            bool isRoot = false;
        };

        Aura const* FindLongest(Player const* bot, AuraType type, Aura const* longest)
        {
            for (AuraEffect const* effect : bot->GetAuraEffectsByType(type))
            {
                Aura const* aura = effect->GetBase();
                // Ice Block and similar stun their own caster.
                if (aura->GetCasterGUID() != bot->GetGUID() &&
                    (!longest || aura->GetDuration() > longest->GetDuration()))
                    longest = aura;
            }

            return longest;
        }

        OwnControl FindOwnControl(Player const* bot)
        {
            OwnControl control;
            for (AuraType const type : {SPELL_AURA_MOD_STUN, SPELL_AURA_MOD_FEAR, SPELL_AURA_MOD_CONFUSE,
                                        SPELL_AURA_MOD_CHARM, SPELL_AURA_MOD_PACIFY_SILENCE})
                control.aura = FindLongest(bot, type, control.aura);

            if (!control.aura)
            {
                control.aura = FindLongest(bot, SPELL_AURA_MOD_ROOT, nullptr);
                control.isRoot = control.aura != nullptr;
            }

            return control;
        }

        bool CanUseRacial(Player const* bot, uint32 spellId)
        {
            return bot->HasSpell(spellId) && !bot->GetSpellHistory()->HasCooldown(spellId);
        }

        bool CanUseWillOfTheForsaken(Player const* bot, Aura const* control)
        {
            uint32 const mechanic = control->GetSpellInfo()->Mechanic;
            return (mechanic == MECHANIC_FEAR || mechanic == MECHANIC_CHARM || mechanic == MECHANIC_SLEEP) &&
                   CanUseRacial(bot, SPELL_WILL_OF_THE_FORSAKEN);
        }

        bool IsMedallion(Item const* item)
        {
            for (auto const& spell : item->GetTemplate()->Spells)
                if (spell.SpellId == SPELL_PVP_TRINKET && spell.SpellTrigger == ITEM_SPELLTRIGGER_ON_USE)
                    return true;

            return false;
        }

        Item* FindReadyMedallion(Player const* bot)
        {
            if (bot->GetSpellHistory()->HasCooldown(SPELL_PVP_TRINKET))
                return nullptr;

            for (uint8 const slot : {EQUIPMENT_SLOT_TRINKET1, EQUIPMENT_SLOT_TRINKET2})
                if (Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
                    if (IsMedallion(item))
                        return item;

            return nullptr;
        }

        bool HasWayOut(Player const* bot, Aura const* control)
        {
            return CanUseWillOfTheForsaken(bot, control) || CanUseRacial(bot, SPELL_EVERY_MAN_FOR_HIMSELF) ||
                   FindReadyMedallion(bot);
        }

        template <class Check>
        bool AnyLivingAlly(Player* bot, Check check)
        {
            Battleground* bg = bot->GetBattleground();
            if (!bg)
                return false;

            for (auto const& [guid, ally] : bg->GetPlayers())
                if (ally && ally != bot && ally->IsInWorld() && ally->GetMap() == bot->GetMap() && ally->IsAlive() &&
                    ally->GetBgTeamId() == bot->GetBgTeamId() && check(ally))
                    return true;

            return false;
        }

        bool CanAllyDispel(Player* bot, Aura const* control)
        {
            uint32 const dispelType = control->GetSpellInfo()->Dispel;
            if (dispelType == DISPEL_NONE || dispelType > DISPEL_POISON)
                return false;

            return AnyLivingAlly(bot, [bot, dispelType](Player* ally)
            {
                if (ally->HasUnitState(UNIT_STATE_CONTROLLED) || ally->HasAuraType(SPELL_AURA_MOD_SILENCE) ||
                    ally->HasAuraType(SPELL_AURA_MOD_PACIFY_SILENCE) || !ally->IsWithinDistInMap(bot, DISPEL_RANGE) ||
                    !ally->IsWithinLOSInMap(bot))
                    return false;

                for (FriendlyDispel const& dispel : FRIENDLY_DISPELS)
                    if ((dispel.dispelMask & (1u << dispelType)) && ally->HasSpell(dispel.spellId))
                        return true;

                return false;
            });
        }

        // Why the bot should break this control now, or nullptr if it should not.
        char const* FindReason(Match* match, Player* bot, OwnControl const& control)
        {
            // BREAK-3
            int32 const left = control.aura->GetDuration();
            if (left < MIN_LEFT_MS)
                return nullptr;

            Unit const* target = ObjectAccessor::GetPlayer(*bot, match->GetPlan(bot).GetTargetFor(bot->GetGUID()));
            Settings const& settings = GetSettings();

            if (control.isRoot)
                return target && target->IsAlive() && PlayerbotAI::IsMelee(bot) &&
                               target->GetHealthPct() < settings.killChanceHealthPct &&
                               !bot->IsWithinMeleeRange(target)
                           ? "rooted away from a kill chance"
                           : nullptr;

            if (control.aura->GetMaxDuration() - left < DISPEL_WAIT_MS && CanAllyDispel(bot, control.aura))
                return nullptr;

            // BREAK-2
            float const danger = settings.allyInDangerHealthPct;
            if (bot->IsInCombat() && bot->GetHealthPct() < danger)
                return "could die in this control";

            if (AnyLivingAlly(bot, [danger](Player* ally)
                              { return ally->IsInCombat() && ally->GetHealthPct() < danger; }))
                return "ally in danger";

            if (left <= LONG_LEFT_MS)
                return nullptr;

            if (PlayerbotAI::IsHeal(bot))
                return AnyLivingAlly(bot, [](Player* ally) { return ally->GetHealthPct() < HEALER_ALLY_HEALTH_PCT; })
                           ? "ally needs healing"
                           : nullptr;

            return target && target->IsAlive() && target->GetHealthPct() < KILL_TARGET_HEALTH_PCT
                       ? "target nearly dead"
                       : nullptr;
        }

        // Not through UseTrinketAction: its checks refuse while the bot is controlled.
        bool UseMedallion(Player* bot, Item const* item)
        {
            WorldPacket packet(CMSG_USE_ITEM);
            packet << uint8(item->GetBagSlot()) << uint8(item->GetSlot()) << uint8(1) << uint32(SPELL_PVP_TRINKET)
                   << item->GetGUID() << uint32(0) << uint8(0);
            packet << uint32(TARGET_FLAG_NONE) << bot->GetPackGUID();
            bot->GetSession()->HandleUseItemOpcode(packet);
            return bot->GetSpellHistory()->HasCooldown(SPELL_PVP_TRINKET);
        }
    }

    bool PvpBreakControlTrigger::IsActive()
    {
        Match* match = _matchRef.GetWithNewRules(bot);
        if (!match)
            return false;

        OwnControl const control = FindOwnControl(bot);
        if (!control.aura || !HasWayOut(bot, control.aura) || !FindReason(match, bot, control))
        {
            _waiting = false;
            return false;
        }

        uint32 const now = getMSTime();
        if (!_waiting)
        {
            Settings const& settings = GetSettings();
            _waiting = true;
            _waitingSince = now;
            _reactionMs = urand(settings.breakDelayMinMs, settings.breakDelayMaxMs);
        }

        return getMSTimeDiff(_waitingSince, now) >= _reactionMs;
    }

    bool PvpBreakControlAction::Execute(Event /*event*/)
    {
        Match* match = _matchRef.GetWithNewRules(bot);
        OwnControl const control = FindOwnControl(bot);
        if (!match || !control.aura)
            return false;

        char const* reason = FindReason(match, bot, control);
        if (!reason)
            return false;

        // The control is gone afterwards, so describe it first.
        std::string const what = std::string(control.aura->GetSpellInfo()->SpellName[0]) + ", " + reason;

        char const* tool = nullptr;
        if (CanUseWillOfTheForsaken(bot, control.aura) && botAI->CastSpell(SPELL_WILL_OF_THE_FORSAKEN, bot))
            tool = "Will of the Forsaken";
        else if (CanUseRacial(bot, SPELL_EVERY_MAN_FOR_HIMSELF) && botAI->CastSpell(SPELL_EVERY_MAN_FOR_HIMSELF, bot))
            tool = "Every Man for Himself";
        else if (Item const* medallion = FindReadyMedallion(bot))
            if (UseMedallion(bot, medallion))
                tool = "medallion";

        if (!tool)
            return false;

        PVP_DECISION(bot, "BREAK-2", nullptr, std::string(tool) + " against " + what);
        return true;
    }

    bool PvpUseTrinketAction::Execute(Event event)
    {
        if (!_matchRef.GetWithNewRules(bot))
            return UseTrinketAction::Execute(event);

        for (uint8 const slot : {EQUIPMENT_SLOT_TRINKET1, EQUIPMENT_SLOT_TRINKET2})
        {
            Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
            if (item && !IsMedallion(item) && UseTrinket(item))
                return true;
        }

        return false;
    }
}

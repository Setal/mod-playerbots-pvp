/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#include "PlayerbotsPvpSampler.h"
#include "AiFactory.h"
#include "Battleground.h"
#include "LastSpellCastValue.h"
#include "Log.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"
#include "PlayerbotsPvpControl.h"
#include "PlayerbotsPvpLog.h"
#include "Spell.h"
#include "SpellAuraEffects.h"
#include "SpellAuras.h"
#include "SpellHistory.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "StringFormat.h"
#include "Timer.h"
#include <algorithm>

namespace PlayerbotsPvp
{
    namespace
    {
        // All bots can be busy with a long cast. Do not count the whole gap as one state.
        constexpr uint32 MAX_ELAPSED_MS = 2000;
        // Control that was about to end anyway is not counted as broken.
        constexpr int32 BREAK_MARGIN_MS = 500;
        constexpr uint8 MAX_CONTROLS = 8;
        // How old the last spell of a bot may be to be named. Counted from the start of its cast.
        constexpr time_t SUSPECT_CAST_SECONDS = 4;

        enum ControlBreakSpells
        {
            SPELL_WILL_OF_THE_FORSAKEN = 7744,
            SPELL_PVP_TRINKET = 42292,
            SPELL_EVERY_MAN_FOR_HIMSELF = 59752,
        };

        constexpr std::array<AuraType, 4> CONTROL_AURAS = {
            SPELL_AURA_MOD_CONFUSE,
            SPELL_AURA_MOD_FEAR,
            SPELL_AURA_MOD_STUN,
            SPELL_AURA_MOD_PACIFY_SILENCE,
        };

        // Auras that make attacks on somebody else hit the enemies nearby too.
        constexpr std::array<uint32, 3> CLEAVE_AURAS = {
            12328,  // Sweeping Strikes
            13877,  // Blade Flurry
            51690,  // Killing Spree
        };

        constexpr std::array<AuraType, 3> PERIODIC_DAMAGE_AURAS = {
            SPELL_AURA_PERIODIC_DAMAGE,
            SPELL_AURA_PERIODIC_LEECH,
            SPELL_AURA_PERIODIC_DAMAGE_PERCENT,
        };

        bool IsControlBreakOnCooldown(Player const* player)
        {
            SpellHistory const* history = player->GetSpellHistory();
            return history->HasCooldown(SPELL_PVP_TRINKET) || history->HasCooldown(SPELL_EVERY_MAN_FOR_HIMSELF) ||
                   history->HasCooldown(SPELL_WILL_OF_THE_FORSAKEN);
        }

        bool IsCastingHelpfulSpell(Player const* player)
        {
            Spell const* spell = player->GetCurrentSpell(CURRENT_GENERIC_SPELL);
            if (!spell)
                spell = player->GetCurrentSpell(CURRENT_CHANNELED_SPELL);

            return spell && spell->GetSpellInfo()->IsPositive();
        }

        char const* NameOfSpell(uint32 spellId)
        {
            SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId);
            return spellInfo ? spellInfo->SpellName[LOCALE_enUS] : "?";
        }

        // Everything the other side had running that could have hit the victim. Damage is not watched
        // (that needs a global hook), so this names suspects and not the one hit that did it.
        std::string ListBreakSuspects(Player const* victim, Battleground const* bg)
        {
            std::string suspects;
            auto const add = [&suspects](std::string const& suspect)
            {
                if (!suspects.empty())
                    suspects += ", ";
                suspects += suspect;
            };

            for (AuraType const type : PERIODIC_DAMAGE_AURAS)
                for (AuraEffect const* effect : victim->GetAuraEffectsByType(type))
                {
                    Unit const* caster = effect->GetCaster();
                    add(Acore::StringFormat("dot {} ({})", NameOfSpell(effect->GetId()),
                                            caster ? caster->GetName() : "?"));
                }

            for (Unit const* attacker : victim->getAttackers())
                add(Acore::StringFormat("{} {}", attacker->IsPlayer() ? "attacker" : "pet", attacker->GetName()));

            for (auto const& [guid, enemy] : bg->GetPlayers())
            {
                if (!enemy || enemy->GetBgTeamId() == victim->GetBgTeamId() || !enemy->IsInMap(victim))
                    continue;

                for (uint32 const spellId : CLEAVE_AURAS)
                    if (enemy->HasAura(spellId))
                        add(Acore::StringFormat("cleave {} ({})", NameOfSpell(spellId), enemy->GetName()));

                if (Creature const* totem =
                        ObjectAccessor::GetCreature(*enemy, enemy->m_SummonSlot[SUMMON_SLOT_TOTEM_FIRE]))
                    add(Acore::StringFormat("totem {} ({})", totem->GetName(), enemy->GetName()));

                PlayerbotAI* botAI = GET_PLAYERBOT_AI(enemy);
                if (!botAI)
                    continue;

                LastSpellCast const& last =
                    botAI->GetAiObjectContext()->GetValue<LastSpellCast&>("last spell cast")->Get();
                SpellInfo const* spellInfo = last.id ? sSpellMgr->GetSpellInfo(last.id) : nullptr;
                time_t const age = time(nullptr) - last.timer;
                if (spellInfo && !spellInfo->IsPositive() && age <= SUSPECT_CAST_SECONDS)
                    add(Acore::StringFormat("cast {} ({}, {}s ago, {})", NameOfSpell(last.id), enemy->GetName(), age,
                                            last.target == victim->GetGUID() ? "on it" : "on another"));
            }

            return suspects.empty() ? "none found" : suspects;
        }

        char const* NameOfClass(uint8 playerClass)
        {
            switch (playerClass)
            {
                case CLASS_WARRIOR:
                    return "Warrior";
                case CLASS_PALADIN:
                    return "Paladin";
                case CLASS_HUNTER:
                    return "Hunter";
                case CLASS_ROGUE:
                    return "Rogue";
                case CLASS_PRIEST:
                    return "Priest";
                case CLASS_DEATH_KNIGHT:
                    return "DeathKnight";
                case CLASS_SHAMAN:
                    return "Shaman";
                case CLASS_MAGE:
                    return "Mage";
                case CLASS_WARLOCK:
                    return "Warlock";
                case CLASS_DRUID:
                    return "Druid";
                default:
                    return "Unknown";
            }
        }

        uint32 Percent(uint32 part, uint32 whole) { return whole ? uint32(uint64(part) * 100 / whole) : 0; }
    }

    void MatchSampler::Sample(Battleground* bg, uint32 now, uint32 startTime,
                              std::array<ObjectGuid, PVP_TEAMS_COUNT> const& ccTargets)
    {
        uint32 elapsed = 0;
        if (_sampleCount)
        {
            elapsed = getMSTimeDiff(_lastSampleTime, now);
            if (elapsed < SAMPLE_INTERVAL_MS)
                return;

            if (elapsed > MAX_ELAPSED_MS)
            {
                elapsed = MAX_ELAPSED_MS;
                // Control may have ended normally since then.
                for (PlayerState& state : _states)
                    state.breakableSpellId = 0;
            }
        }

        _lastSampleTime = now;
        ++_sampleCount;

        PlayerList players{};
        CollectPlayers(bg, players);

        for (uint8 i = 0; i < _playerCount; ++i)
        {
            Player* player = players[i];
            PlayerState& state = _states[i];
            if (!player || !state.alive)
                continue;

            if (!player->IsAlive())
            {
                state.alive = false;
                state.diedAtMs = getMSTimeDiff(startTime, now);
                state.target.Clear();
                continue;
            }

            SampleControl(player, state, elapsed);
            TeamId const enemySide = Opponent(state.side);
            if (ccTargets[enemySide] == state.guid)
            {
                _counters[enemySide].ccTargetMs += elapsed;
                if (state.controlled)
                    _counters[enemySide].ccTargetControlMs += elapsed;
            }

            if (state.isHealer)
                SampleTraining(players, i, elapsed);
            else
                SampleTarget(player, state);

            state.health = player->GetHealth();
            state.seen = true;
        }

        SampleSharedTarget(TEAM_ALLIANCE, elapsed);
        SampleSharedTarget(TEAM_HORDE, elapsed);
    }

    void MatchSampler::CollectPlayers(Battleground* bg, PlayerList& players)
    {
        for (auto const& [guid, player] : bg->GetPlayers())
        {
            if (!player || !player->IsInWorld() || player->GetInstanceId() != bg->GetInstanceID())
                continue;

            PlayerState* state = FindState(guid);
            if (!state)
            {
                if (_playerCount == MAX_PLAYERS)
                    continue;

                state = &_states[_playerCount++];
                state->guid = guid;
                state->side = player->GetBgTeamId();
                state->playerClass = player->getClass();
                state->specTab = AiFactory::GetPlayerSpecTab(player);
                state->isBot = !IsRealPlayer(player);
                state->isHealer = PlayerbotAI::IsHeal(player, true);
            }

            players[state - _states.data()] = player;
        }
    }

    MatchSampler::PlayerState* MatchSampler::FindState(ObjectGuid guid)
    {
        for (uint8 i = 0; i < _playerCount; ++i)
            if (_states[i].guid == guid)
                return &_states[i];

        return nullptr;
    }

    void MatchSampler::SampleControl(Player* player, PlayerState& state, uint32 elapsed)
    {
        SideCounters& own = _counters[state.side];
        SideCounters& enemy = _counters[Opponent(state.side)];

        std::array<Aura const*, MAX_CONTROLS> controls{};
        uint8 controlCount = 0;
        Aura const* breakable = nullptr;
        bool oldBreakableActive = false;

        for (AuraType const type : CONTROL_AURAS)
        {
            for (AuraEffect const* effect : player->GetAuraEffectsByType(type))
            {
                Aura const* aura = effect->GetBase();
                // Ice Block and similar stun their own caster.
                if (aura->GetCasterGUID() == player->GetGUID())
                    continue;

                auto const end = controls.begin() + controlCount;
                if (controlCount == MAX_CONTROLS || std::find(controls.begin(), end, aura) != end)
                    continue;

                controls[controlCount++] = aura;

                if (!(aura->GetSpellInfo()->AuraInterruptFlags &
                      (AURA_INTERRUPT_FLAG_TAKE_DAMAGE | AURA_INTERRUPT_FLAG_DIRECT_DAMAGE)))
                    continue;

                if (!breakable || aura->GetDuration() > breakable->GetDuration())
                    breakable = aura;

                if (aura->GetId() == state.breakableSpellId && aura->GetCasterGUID() == state.breakableCaster)
                    oldBreakableActive = true;
            }
        }

        if (controlCount)
            enemy.controlMs += elapsed;
        if (controlCount > 1)
            enemy.overlapMs += elapsed;

        bool const breakOnCooldown = IsControlBreakOnCooldown(player);
        bool const usedBreak = state.seen && breakOnCooldown && !state.controlBreakOnCooldown;
        if (usedBreak)
        {
            ++own.breaksUsed;
            if (!state.controlled)
                ++own.breaksUsedFree;
        }

        // Gone too early, and not by a medallion: with health lost it was damage, otherwise a dispel.
        if (state.breakableSpellId && !oldBreakableActive && !usedBreak &&
            state.breakableLeftMs > int32(elapsed) + BREAK_MARGIN_MS && player->GetHealth() < state.health)
        {
            ++enemy.ownControlBroken;
            LogBrokenControl(player, state);
        }

        bool const schoolLocked = player->GetSpellHistory()->IsSchoolLocked(SPELL_SCHOOL_MASK_MAGIC);
        if (state.seen && schoolLocked && !state.schoolLocked)
        {
            ++enemy.kicks;
            if (state.castingHelpful)
                ++enemy.kicksOnHelpful;
        }

        state.controlled = controlCount > 0;
        state.breakableSpellId = breakable ? breakable->GetId() : 0;
        state.breakableCaster = breakable ? breakable->GetCasterGUID() : ObjectGuid::Empty;
        state.breakableLeftMs = breakable ? breakable->GetDuration() : 0;
        state.controlBreakOnCooldown = breakOnCooldown;
        state.schoolLocked = schoolLocked;
        state.castingHelpful = IsCastingHelpfulSpell(player);
    }

    void MatchSampler::LogBrokenControl(Player const* player, PlayerState const& state) const
    {
        Battleground const* bg = player->GetBattleground();
        if (!bg)
            return;

        Player const* caster = ObjectAccessor::GetPlayer(*player, state.breakableCaster);
        LOG_DEBUG(PVP_LOG_CATEGORY,
                  "controlbroken instance={} target={} spell=\"{}\" caster={} left={:.1f}s "
                  "healthLost={} suspects=\"{}\"",
                  bg->GetInstanceID(), player->GetName(), NameOfSpell(state.breakableSpellId),
                  caster ? caster->GetName() : "?", state.breakableLeftMs / float(IN_MILLISECONDS),
                  state.health - player->GetHealth(), ListBreakSuspects(player, bg));
    }

    void MatchSampler::SampleTarget(Player* player, PlayerState& state)
    {
        PlayerState const* target = FindState(player->GetTarget());
        if (!target || target->side == state.side || !target->alive)
            return;

        if (state.target && state.target != target->guid)
        {
            // A dead target forces the switch, so it does not count.
            PlayerState const* oldTarget = FindState(state.target);
            if (oldTarget && oldTarget->alive)
                ++_counters[state.side].targetSwitches;
        }

        state.target = target->guid;
    }

    void MatchSampler::SampleTraining(PlayerList const& players, uint8 healerIndex, uint32 elapsed)
    {
        Player const* healer = players[healerIndex];
        PlayerState& state = _states[healerIndex];

        for (uint8 i = 0; i < _playerCount; ++i)
        {
            Player const* enemy = players[i];
            if (!enemy || _states[i].side == state.side || enemy->GetVictim() != healer ||
                !enemy->IsWithinMeleeRange(healer))
                continue;

            state.trainedMs += elapsed;
            return;
        }
    }

    void MatchSampler::SampleSharedTarget(TeamId side, uint32 elapsed)
    {
        uint8 damageDealers = 0;
        bool shared = true;
        ObjectGuid common;

        for (uint8 i = 0; i < _playerCount; ++i)
        {
            PlayerState const& state = _states[i];
            if (state.side != side || state.isHealer || !state.alive)
                continue;

            if (!damageDealers++)
                common = state.target;

            shared = shared && state.target && state.target == common;
        }

        if (damageDealers < 2)
            return;

        _counters[side].sharedTargetPossibleMs += elapsed;
        if (shared)
            _counters[side].sharedTargetMs += elapsed;
    }

    std::string MatchSampler::FormatSide(TeamId side, uint32 durationMs) const
    {
        std::string lineUp;
        std::string healers;
        for (uint8 i = 0; i < _playerCount; ++i)
        {
            PlayerState const& state = _states[i];
            if (state.side != side)
                continue;

            // The talent tree is 1 to 3, in the order of the talent window.
            lineUp += Acore::StringFormat("{}{}{}{}", lineUp.empty() ? "" : "+", NameOfClass(state.playerClass),
                                          state.specTab + 1, state.isBot ? "" : "(human)");

            if (state.isHealer)
                healers += Acore::StringFormat(" healerTrained={}s healerLived={}s", state.trainedMs / IN_MILLISECONDS,
                                               (state.alive ? durationMs : state.diedAtMs) / IN_MILLISECONDS);
        }

        SideCounters const& counters = _counters[side];
        std::string const shared =
            counters.sharedTargetPossibleMs
                ? Acore::StringFormat("{}%", Percent(counters.sharedTargetMs, counters.sharedTargetPossibleMs))
                : "n/a";

        std::string const ccTarget =
            counters.ccTargetMs ? Acore::StringFormat("{}%", Percent(counters.ccTargetControlMs, counters.ccTargetMs))
                                : "n/a";

        return Acore::StringFormat(
            "team={} ownControlBroken={} control={:.1f}s overlap={:.1f}s ccTargetControlled={} breaksUsed={} "
            "breaksUsedFree={} kicks={} kicksOnHelpful={} targetSwitches={} sharedTarget={}{}",
            lineUp, counters.ownControlBroken, counters.controlMs / 1000.0f, counters.overlapMs / 1000.0f,
            ccTarget, counters.breaksUsed, counters.breaksUsedFree, counters.kicks, counters.kicksOnHelpful,
            counters.targetSwitches, shared, healers);
    }
}

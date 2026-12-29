/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#include "PlayerbotsPvpPlan.h"
#include "Battleground.h"
#include "CharmInfo.h"
#include "CreatureAI.h"
#include "Group.h"
#include "ObjectAccessor.h"
#include "Pet.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"
#include "PlayerbotsPvpLog.h"
#include "PlayerbotsPvpSettings.h"
#include "SpellAuraEffects.h"
#include "SpellAuras.h"
#include "SpellHistory.h"
#include "StringFormat.h"
#include "Timer.h"
#include "UpdateTime.h"
#include <algorithm>
#include <array>

namespace PlayerbotsPvp
{
    namespace
    {
        constexpr uint8 MOON_ICON = 4;

        // PERF-8: above this average world update time, teams think less often.
        constexpr uint32 HIGH_LOAD_UPDATE_MS = 150;
        constexpr uint32 HIGH_LOAD_REFRESH_MS = 1500;

        // TARGET-2
        constexpr uint32 LOST_SIGHT_MS = 3000;
        // TARGET-5
        constexpr float FINISH_HEALTH_PCT = 25.0f;
        // TARGET-6: how long a bot tries to reach its target, and then how long it hits another one.
        constexpr uint32 REACH_MS = 3000;
        constexpr uint32 SUBSTITUTE_MS = 3000;

        constexpr float MELEE_REACH = 10.0f;
        constexpr float MELEE_MARGIN = 3.0f;
        constexpr float RANGED_REACH = 35.0f;
        constexpr float HEAL_RANGE = 40.0f;

        // 2.1 and DUO-2
        constexpr float DANGER_NO_HEALER_HEALTH_PCT = 60.0f;
        constexpr float DANGER_TWO_ATTACKERS_HEALTH_PCT = 50.0f;
        // KILL-1
        constexpr int32 HEALER_CONTROLLED_MS = 3000;
        // DUO-1: from here on the healer is the better target. The second value keeps the team from going back at once.
        constexpr float WEAK_HEALER_HEALTH_PCT = 50.0f;
        constexpr float WEAK_HEALER_KEEP_HEALTH_PCT = 65.0f;
        constexpr float WEAK_HEALER_MANA_PCT = 20.0f;

        // TARGET-3. Everybody starts with the base, so the switch margin is a percentage of something sensible.
        constexpr float SCORE_BASE = 100.0f;
        constexpr float SCORE_HEALER_OUT = 25.0f;
        constexpr float SCORE_BREAK_USED = 15.0f;
        constexpr float SCORE_CLOTH = 10.0f;
        constexpr float SCORE_REACHABLE_HEALER = 20.0f;
        constexpr float SCORE_FREE_HEALER = -25.0f;
        constexpr float SCORE_DUO_WEAK_HEALER = 40.0f;
        constexpr float SCORE_DUO_HEALER = -60.0f;
        constexpr float SCORE_DEFENSIVE = -40.0f;
        constexpr float SCORE_TANK = -25.0f;
        constexpr float SCORE_ARMOUR = -15.0f;
        constexpr float SCORE_FEARED = -50.0f;  // CC-3
        constexpr float SCORE_PER_YARD = -0.5f;
        constexpr float SCORE_MAX_DISTANCE = -25.0f;

        // How much we want an enemy out of the fight (CC-5, DUO-2).
        constexpr float DANGER_OFFENSIVE = 25.0f;
        constexpr float DANGER_ON_HEALER = 15.0f;
        constexpr float DANGER_FULL_HEALTH = 10.0f;

        constexpr uint32 SPELL_PVP_TRINKET = 42292;
        constexpr uint32 SPELL_EVERY_MAN_FOR_HIMSELF = 59752;
        // Will of the Forsaken also puts the medallion on cooldown, but only for 45 s.
        constexpr uint32 BREAK_USED_COOLDOWN_MS = 60 * IN_MILLISECONDS;

        constexpr std::array<uint32, 14> DEFENSIVE_AURAS = {
            498,    // Divine Protection
            871,    // Shield Wall
            5277,   // Evasion
            19263,  // Deterrence
            22812,  // Barkskin
            26669,  // Evasion, rank 2
            30823,  // Shamanistic Rage
            31224,  // Cloak of Shadows
            33206,  // Pain Suppression
            47585,  // Dispersion
            47788,  // Guardian Spirit
            48707,  // Anti-Magic Shell
            48792,  // Icebound Fortitude
            61336,  // Survival Instincts
        };

        constexpr std::array<uint32, 17> OFFENSIVE_AURAS = {
            1719,   // Recklessness
            2825,   // Bloodlust
            3045,   // Rapid Fire
            12042,  // Arcane Power
            12292,  // Death Wish
            12472,  // Icy Veins
            13750,  // Adrenaline Rush
            28682,  // Combustion
            31884,  // Avenging Wrath
            32182,  // Heroism
            34471,  // The Beast Within
            46924,  // Bladestorm
            47241,  // Metamorphosis
            49016,  // Hysteria
            50334,  // Berserk
            51690,  // Killing Spree
            51713,  // Shadow Dance
        };

        // Controlled stuns at level 80.
        constexpr std::array<uint32, 8> STUNS = {
            8643,   // Kidney Shot
            8983,   // Bash
            10308,  // Hammer of Justice
            12809,  // Concussion Blow
            20252,  // Intercept
            44572,  // Deep Freeze
            46968,  // Shockwave
            47847,  // Shadowfury
        };

        template <class Spells>
        bool HasAnyAura(Player const* player, Spells const& spells)
        {
            return std::any_of(spells.begin(), spells.end(), [player](uint32 id) { return player->HasAura(id); });
        }

        // How long the player cannot cast.
        int32 GetControlLeft(Player const* player)
        {
            Aura const* control = FindControl(player);
            return control ? std::max(control->GetDuration(), 0) : 0;
        }

        bool IsImmuneTo(Player const* enemy, Player* attacker)
        {
            // Cyclone
            if (enemy->HasUnitState(UNIT_STATE_ISOLATED))
                return true;

            return enemy->IsImmunedToDamage(PlayerbotAI::IsCaster(attacker) ? SPELL_SCHOOL_MASK_MAGIC
                                                                            : SPELL_SCHOOL_MASK_NORMAL);
        }

        bool HasReadyStun(Player const* bot)
        {
            return std::any_of(STUNS.begin(), STUNS.end(), [bot](uint32 id)
                               { return bot->HasSpell(id) && !bot->GetSpellHistory()->HasCooldown(id); });
        }

        bool WearsHeavyArmour(Player const* player)
        {
            switch (player->getClass())
            {
                case CLASS_WARRIOR:
                case CLASS_PALADIN:
                case CLASS_DEATH_KNIGHT:
                    return true;
                default:
                    return false;
            }
        }

        bool WearsCloth(Player const* player)
        {
            switch (player->getClass())
            {
                case CLASS_PRIEST:
                case CLASS_MAGE:
                case CLASS_WARLOCK:
                    return true;
                default:
                    return false;
            }
        }
    }

    void TeamPlan::Refresh(Battleground* bg, Player* bot, EnemyList const& enemies, uint32 now)
    {
        PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
        if (!botAI)
            return;

        HumanOrders const orders = GetHumanOrders(botAI);
        Member const* self = FindMember(bot->GetGUID());
        // HUMAN-2: orders count on the next think.
        bool const isNewOrder = !self || !(self->orders == orders);
        bool const lostTarget =
            !_killTarget.IsEmpty() &&
            (!enemies.Contains(_killTarget) ||
             (!_killTargetOrdered && enemies.GetKind(_killTarget) == ControlKind::Breakable));

        uint32 interval = GetSettings().planRefreshMs;
        if (sWorldUpdateTime.GetAverageUpdateTime() > HIGH_LOAD_UPDATE_MS)
            interval = std::max(interval, HIGH_LOAD_REFRESH_MS);

        if (_refreshed && !isNewOrder && !lostTarget && getMSTimeDiff(_lastRefresh, now) < interval)
            return;

        _refreshed = true;
        _lastRefresh = now;

        LookAtFight(bg, bot->GetBgTeamId(), enemies, now);
        // A dead bot may still be thinking. It gets no target, but must not cause a refresh every time.
        GetOrAddMember(bot->GetGUID()).orders = orders;
        LookAtHumans(now);

        ChooseKillTarget(bot, now);
        ChooseCcTarget(bot);
        UpdateFacts(bg, bot);

        for (Member& member : _members)
        {
            member.target.Clear();
            member.outOfSight = false;
        }

        for (Fighter const& fighter : _team)
        {
            if (!GET_PLAYERBOT_AI(fighter.player))
                continue;

            Member& member = GetOrAddMember(fighter.player->GetGUID());
            ChooseMemberTarget(fighter.player, member, now);
            RedirectPet(fighter.player, member);
        }

        // The pointers in them are good for this look only.
        _team.clear();
        _enemies.clear();
    }

    ObjectGuid TeamPlan::GetTargetFor(ObjectGuid bot) const
    {
        Member const* member = FindMember(bot);
        return member ? member->target : ObjectGuid::Empty;
    }

    bool TeamPlan::IsTargetOutOfSight(ObjectGuid bot) const
    {
        Member const* member = FindMember(bot);
        return member && member->outOfSight;
    }

    bool TeamPlan::IsWalkingIntoSight(ObjectGuid bot) const
    {
        Member const* member = FindMember(bot);
        return member && member->walkingIntoSight;
    }

    void TeamPlan::LookAtFight(Battleground* bg, TeamId side, EnemyList const& enemies, uint32 now)
    {
        _team.clear();
        _enemies.clear();

        for (auto const& [guid, player] : bg->GetPlayers())
        {
            if (!IsFighting(player, bg) || player->GetBgTeamId() != side)
                continue;

            Fighter fighter;
            fighter.player = player;
            fighter.isHealer = PlayerbotAI::IsHeal(player);
            fighter.isMelee = PlayerbotAI::IsMelee(player);
            fighter.controlLeftMs = GetControlLeft(player);
            _team.push_back(fighter);

            if (PlayerbotAI* botAI = GET_PLAYERBOT_AI(player))
                GetOrAddMember(guid).orders = GetHumanOrders(botAI);
        }

        // First all memories: adding one can move the others.
        for (EnemyState const& state : enemies.enemies)
        {
            Player* player = ObjectAccessor::GetPlayer(bg->GetBgMap(), state.guid);
            if (!player)
                continue;

            auto itr = std::find_if(_memory.begin(), _memory.end(),
                                    [&state](EnemyMemory const& memory) { return memory.guid == state.guid; });
            if (itr == _memory.end())
            {
                EnemyMemory memory;
                memory.guid = state.guid;
                memory.isHealer = PlayerbotAI::IsHeal(player, true);
                memory.isTank = PlayerbotAI::IsTank(player, true);
                // Arenas start without cooldowns, so there is nothing to miss yet.
                itr = _memory.insert(_memory.end(), memory);
            }

            UpdateMemory(*itr, player, now);
        }

        for (EnemyState const& state : enemies.enemies)
        {
            Player* player = ObjectAccessor::GetPlayer(bg->GetBgMap(), state.guid);
            auto const itr = std::find_if(_memory.begin(), _memory.end(),
                                          [&state](EnemyMemory const& memory) { return memory.guid == state.guid; });
            if (!player || itr == _memory.end())
                continue;

            Enemy enemy;
            enemy.player = player;
            enemy.memory = &*itr;
            enemy.isHealer = itr->isHealer;
            enemy.controlLeftMs = GetControlLeft(player);
            enemy.kind = state.kind;
            // TARGET-2
            enemy.canBeTarget = itr->detected && itr->everInSight &&
                                getMSTimeDiff(itr->inSightTime, now) <= LOST_SIGHT_MS &&
                                state.kind != ControlKind::Breakable && !IsImmuneToTeam(player);
            _enemies.push_back(enemy);
        }

        // Scores look at the other enemies, so all of them must be known.
        for (Enemy& enemy : _enemies)
            if (enemy.canBeTarget)
                enemy.score = ScoreTarget(enemy, now);
    }

    void TeamPlan::UpdateMemory(EnemyMemory& memory, Player* enemy, uint32 now) const
    {
        // Stops at the first teammate that has it in sight, normally after one line of sight check.
        memory.detected = false;
        bool inSight = false;
        for (Fighter const& fighter : _team)
        {
            if (!fighter.player->CanSeeOrDetect(enemy))
                continue;

            memory.detected = true;
            if (fighter.player->IsWithinLOSInMap(enemy))
            {
                inSight = true;
                break;
            }
        }

        if (inSight)
        {
            memory.everInSight = true;
            memory.inSightTime = now;
        }

        // BREAK-7: there is no hook, so compare with the last look. A use out of sight stays unknown.
        SpellHistory const* history = enemy->GetSpellHistory();
        uint32 const cooldown = std::max(history->GetRemainingCooldown(SPELL_PVP_TRINKET),
                                         history->GetRemainingCooldown(SPELL_EVERY_MAN_FOR_HIMSELF));
        bool const onCooldown = cooldown > BREAK_USED_COOLDOWN_MS;
        if (onCooldown && !memory.breakOnCooldown && inSight)
        {
            memory.breakSeen = true;
            memory.breakReadyTime = now + cooldown;
            PVP_DECISION(_team.front().player, "BREAK-7", enemy, "saw its medallion or Every Man for Himself");
        }

        memory.breakOnCooldown = onCooldown;
    }

    bool TeamPlan::IsBreakUsed(EnemyMemory const& memory, uint32 now) const
    {
        return memory.breakSeen && int32(memory.breakReadyTime - now) > 0;
    }

    bool TeamPlan::IsImmuneToTeam(Player const* enemy) const
    {
        bool hasAttacker = false;
        for (Fighter const& fighter : _team)
        {
            if (fighter.isHealer)
                continue;

            hasAttacker = true;
            if (!IsImmuneTo(enemy, fighter.player))
                return false;
        }

        // Nobody but healers left
        return hasAttacker || std::all_of(_team.begin(), _team.end(), [enemy](Fighter const& fighter)
                                          { return IsImmuneTo(enemy, fighter.player); });
    }

    void TeamPlan::LookAtHumans(uint32 now)
    {
        for (Fighter const& fighter : _team)
        {
            if (!IsRealPlayer(fighter.player))
                continue;

            ObjectGuid const guid = fighter.player->GetGUID();
            auto itr = std::find_if(_humans.begin(), _humans.end(),
                                    [guid](Human const& human) { return human.guid == guid; });
            if (itr == _humans.end())
            {
                Human human;
                human.guid = guid;
                itr = _humans.insert(_humans.end(), human);
            }

            ObjectGuid const target = fighter.player->GetTarget();
            if (itr->target == target)
                continue;

            itr->target = target;
            itr->targetTime = now;
        }
    }

    // HUMAN-11: the bot's master, then the group leader.
    ObjectGuid TeamPlan::GetHumanOf(Player* bot) const
    {
        PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
        Group* group = bot->GetGroup();
        for (Player* human : {botAI ? botAI->GetMaster() : nullptr, group ? group->GetLeader() : nullptr})
        {
            if (!IsRealPlayer(human))
                continue;

            // Alive, and in this match and team
            if (std::any_of(_team.begin(), _team.end(),
                            [human](Fighter const& fighter) { return fighter.player == human; }))
                return human->GetGUID();
        }

        return ObjectGuid::Empty;
    }

    TeamPlan::Enemy const* TeamPlan::FindHumanTarget(ObjectGuid guid, uint32 now, bool* undecided) const
    {
        for (Human const& human : _humans)
        {
            if (human.guid != guid)
                continue;

            Enemy const* target = FindEnemy(human.target);
            if (!target || !target->canBeTarget)
                return nullptr;

            if (getMSTimeDiff(human.targetTime, now) >= GetSettings().humanTargetHoldMs)
                return target;

            if (undecided)
                *undecided = true;
        }

        return nullptr;
    }

    TeamPlan::Enemy const* TeamPlan::FindEnemy(ObjectGuid guid) const
    {
        for (Enemy const& enemy : _enemies)
            if (enemy.player->GetGUID() == guid)
                return &enemy;

        return nullptr;
    }

    // HUMAN-1: the icon before the attack command. Also for controlled enemies (HUMAN-4).
    TeamPlan::Enemy const* TeamPlan::FindOrdered(Player const* bot, HumanOrders const& orders) const
    {
        for (ObjectGuid const guid : {orders.icon, orders.attack})
        {
            Enemy const* enemy = guid.IsEmpty() ? nullptr : FindEnemy(guid);
            if (enemy && bot->CanSeeOrDetect(enemy->player) && !IsImmuneToTeam(enemy->player))
                return enemy;
        }

        return nullptr;
    }

    TeamPlan::Member const* TeamPlan::FindMember(ObjectGuid bot) const
    {
        for (Member const& member : _members)
            if (member.guid == bot)
                return &member;

        return nullptr;
    }

    TeamPlan::Member& TeamPlan::GetOrAddMember(ObjectGuid bot)
    {
        for (Member& member : _members)
            if (member.guid == bot)
                return member;

        Member member;
        member.guid = bot;
        _members.push_back(member);
        return _members.back();
    }

    float TeamPlan::ScoreTarget(Enemy const& enemy, uint32 now) const
    {
        Player const* player = enemy.player;
        float score = SCORE_BASE + 100.0f - player->GetHealthPct();

        // Healers count only if everybody in the team is one.
        bool const hasAttacker =
            std::any_of(_team.begin(), _team.end(), [](Fighter const& fighter) { return !fighter.isHealer; });

        uint32 attackers = 0;
        uint32 meleeAttackers = 0;
        float distances = 0.0f;
        bool inMeleeReach = false;
        for (Fighter const& fighter : _team)
        {
            if (hasAttacker && fighter.isHealer)
                continue;

            float const distance = fighter.player->GetExactDist(player);
            ++attackers;
            distances += std::max(0.0f, distance - (fighter.isMelee ? MELEE_REACH : RANGED_REACH));
            if (fighter.isMelee)
            {
                ++meleeAttackers;
                inMeleeReach |= distance <= MELEE_REACH;
            }
        }

        if (attackers)
            score += std::max(SCORE_MAX_DISTANCE, SCORE_PER_YARD * distances / attackers);

        bool const breakUsed = IsBreakUsed(*enemy.memory, now);
        if (breakUsed)
            score += SCORE_BREAK_USED;

        if (WearsCloth(player))
            score += SCORE_CLOTH;

        if (HasAnyAura(player, DEFENSIVE_AURAS))
            score += SCORE_DEFENSIVE;

        if (enemy.memory->isTank)
            score += SCORE_TANK;
        else if (WearsHeavyArmour(player) && meleeAttackers == attackers)
            score += SCORE_ARMOUR;

        if (enemy.kind == ControlKind::Feared && player->GetGUID() != _killTarget)
            score += SCORE_FEARED;

        Enemy const* other = nullptr;
        for (Enemy const& candidate : _enemies)
        {
            if (candidate.player == enemy.player)
                continue;

            other = &candidate;
            if (candidate.isHealer &&
                (candidate.controlLeftMs > 0 || candidate.player->GetExactDist(player) > HEAL_RANGE))
                score += SCORE_HEALER_OUT;
        }

        // With two enemies, killing one means controlling the other: score both together.
        bool const isDuo = _enemies.size() == 2 && other;
        if (enemy.isHealer)
        {
            if (isDuo && !other->isHealer)
            {
                // DUO-1
                float const weakHealth = player->GetGUID() == _killTarget ? WEAK_HEALER_KEEP_HEALTH_PCT
                                                                          : WEAK_HEALER_HEALTH_PCT;
                bool const isWeak = player->GetHealthPct() < weakHealth ||
                                    player->GetPowerPct(POWER_MANA) < WEAK_HEALER_MANA_PCT ||
                                    (inMeleeReach && breakUsed);
                score += isWeak ? SCORE_DUO_WEAK_HEALER : SCORE_DUO_HEALER;
            }
            else
                score += inMeleeReach ? SCORE_REACHABLE_HEALER : SCORE_FREE_HEALER;
        }
        else if (isDuo && !other->isHealer)
            score += ScoreDanger(*other);  // DUO-2

        return std::max(score, 1.0f);
    }

    float TeamPlan::ScoreDanger(Enemy const& enemy) const
    {
        float danger = DANGER_FULL_HEALTH * enemy.player->GetHealthPct() / 100.0f;
        if (HasAnyAura(enemy.player, OFFENSIVE_AURAS))
            danger += DANGER_OFFENSIVE;

        ObjectGuid const target = enemy.player->GetTarget();
        if (std::any_of(_team.begin(), _team.end(), [target](Fighter const& fighter)
                        { return fighter.isHealer && fighter.player->GetGUID() == target; }))
            danger += DANGER_ON_HEALER;

        return danger;
    }

    void TeamPlan::ChooseKillTarget(Player* bot, uint32 now)
    {
        // 1 and 2: an order. If only some bots have it, just those follow it, see ChooseMemberTarget.
        Enemy const* ordered = nullptr;
        bool sameOrder = true;
        Player* firstBot = nullptr;
        for (Fighter const& fighter : _team)
        {
            Member const* member = FindMember(fighter.player->GetGUID());
            if (!member || !GET_PLAYERBOT_AI(fighter.player))
                continue;

            Enemy const* target = FindOrdered(fighter.player, member->orders);
            if (firstBot)
                sameOrder = sameOrder && target == ordered;

            if (!firstBot)
            {
                firstBot = fighter.player;
                ordered = target;
            }
        }

        if (ordered && sameOrder)
        {
            SetKillTarget(bot, ordered, now, true, "HUMAN-1", "ordered by a human");
            return;
        }

        // 3: the target of the human
        bool undecided = false;
        if (firstBot)
        {
            if (Enemy const* target = FindHumanTarget(GetHumanOf(firstBot), now, &undecided))
            {
                SetKillTarget(bot, target, now, false, "TARGET-1", "target of the human teammate");
                return;
            }
        }

        // 4: our own choice
        Enemy const* best = nullptr;
        for (Enemy const& enemy : _enemies)
            if (enemy.canBeTarget && (!best || enemy.score > best->score))
                best = &enemy;

        Enemy const* current = FindEnemy(_killTarget);
        if (!best || !current || !current->canBeTarget)
        {
            if (best)
                SetKillTarget(bot, best, now, false, _killTarget.IsEmpty() ? "TARGET-1" : "TARGET-2",
                              Acore::StringFormat("{}, score {:.0f}",
                                                  _killTarget.IsEmpty() ? "first target" : "old target not possible",
                                                  best->score));
            else
                SetKillTarget(bot, nullptr, now, false, "PLAN-3", "no enemy can be attacked");
            return;
        }

        _killTargetOrdered = false;
        // The human has just switched. Wait for that instead of choosing again.
        if (best == current || undecided || current->player->GetHealthPct() < FINISH_HEALTH_PCT)
            return;

        Settings const& settings = GetSettings();
        if (getMSTimeDiff(_killTargetTime, now) < settings.targetHoldMs ||
            best->score < current->score * (1.0f + settings.targetSwitchMarginPct / 100.0f))
            return;

        SetKillTarget(bot, best, now, false, "TARGET-4",
                      Acore::StringFormat("clearly better, score {:.0f} against {:.0f}", best->score, current->score));
    }

    void TeamPlan::SetKillTarget(Player* bot, Enemy const* target, uint32 now, bool ordered, char const* rule,
                                 std::string const& reason)
    {
        _killTargetOrdered = ordered;
        ObjectGuid const guid = target ? target->player->GetGUID() : ObjectGuid::Empty;
        if (guid == _killTarget)
            return;

        _killTarget = guid;
        _killTargetTime = now;
        PVP_DECISION(bot, rule, target ? target->player : nullptr, "team kill target: " + reason);
    }

    void TeamPlan::ChooseCcTarget(Player* bot)
    {
        Enemy const* best = nullptr;
        float bestDanger = 0.0f;

        // HUMAN-5: the moon icon, unless it is on the kill target.
        Group const* group = bot->GetGroup();
        ObjectGuid const moon = group ? group->GetTargetIcon(MOON_ICON) : ObjectGuid::Empty;

        for (Enemy const& enemy : _enemies)
        {
            ObjectGuid const guid = enemy.player->GetGUID();
            // Nobody may be sent at it by a human either.
            if (guid == _killTarget ||
                std::any_of(_members.begin(), _members.end(),
                            [guid](Member const& member) { return member.orders.Has(guid); }))
                continue;

            if (guid == moon)
            {
                best = &enemy;
                break;
            }

            // CC-5
            float const danger = ScoreDanger(enemy);
            if (!best || (enemy.isHealer && !best->isHealer) ||
                (enemy.isHealer == best->isHealer && danger > bestDanger))
            {
                best = &enemy;
                bestDanger = danger;
            }
        }

        // Without a kill target nobody is the "other" one, except by icon.
        if (_killTarget.IsEmpty() && best && best->player->GetGUID() != moon)
            best = nullptr;

        ObjectGuid const guid = best ? best->player->GetGUID() : ObjectGuid::Empty;
        if (guid == _ccTarget)
            return;

        _ccTarget = guid;
        PVP_DECISION(bot, guid == moon && best ? "HUMAN-5" : "CC-5", best ? best->player : nullptr, "team CC target");
    }

    void TeamPlan::UpdateFacts(Battleground* bg, Player* bot)
    {
        bool const healerControlled = std::any_of(_team.begin(), _team.end(), [](Fighter const& fighter)
                                                  { return fighter.isHealer && fighter.controlLeftMs > 0; });
        // DUO-2
        bool const twoAttackers =
            bg->GetArenaType() == ARENA_TYPE_2v2 && _enemies.size() == 2 &&
            std::none_of(_enemies.begin(), _enemies.end(), [](Enemy const& enemy) { return enemy.isHealer; });

        float dangerHealth = GetSettings().allyInDangerHealthPct;
        if (twoAttackers)
            dangerHealth = std::max(dangerHealth, DANGER_TWO_ATTACKERS_HEALTH_PCT);
        if (healerControlled)
            dangerHealth = std::max(dangerHealth, DANGER_NO_HEALER_HEALTH_PCT);

        Player const* inDanger = nullptr;
        for (Fighter const& fighter : _team)
            if (fighter.player->IsInCombat() && fighter.player->GetHealthPct() < dangerHealth &&
                (!inDanger || fighter.player->GetHealthPct() < inDanger->GetHealthPct()))
                inDanger = fighter.player;

        Enemy const* attacker = inDanger ? FindAttackerOf(inDanger) : nullptr;
        _attackerOfAlly = attacker ? attacker->player->GetGUID() : ObjectGuid::Empty;

        bool const wasInDanger = IsAllyInDanger();
        _allyInDanger = inDanger ? inDanger->GetGUID() : ObjectGuid::Empty;
        if (wasInDanger != IsAllyInDanger())
            PVP_DECISION(bot, "PLAN-1", inDanger, inDanger ? "ally in danger" : "no ally in danger any more");

        Enemy const* target = FindEnemy(_killTarget);
        bool const killChance = target && IsKillChance(*target, _lastRefresh);
        if (_killChance != killChance)
        {
            _killChance = killChance;
            PVP_DECISION(bot, "KILL-1", target ? target->player : nullptr,
                         killChance ? "kill chance" : "no kill chance any more");
        }
    }

    // CC-6: the most dangerous one that is free to go on.
    TeamPlan::Enemy const* TeamPlan::FindAttackerOf(Player const* ally) const
    {
        Enemy const* worst = nullptr;
        float worstDanger = 0.0f;
        for (Enemy const& enemy : _enemies)
        {
            if (enemy.isHealer || !enemy.memory->detected || enemy.controlLeftMs > 0 ||
                (enemy.player->GetVictim() != ally && enemy.player->GetTarget() != ally->GetGUID()))
                continue;

            float const danger = ScoreDanger(enemy);
            if (worst && danger <= worstDanger)
                continue;

            worst = &enemy;
            worstDanger = danger;
        }

        return worst;
    }

    bool TeamPlan::IsBeingAttacked(ObjectGuid enemy) const
    {
        // Bots that hit something else for a moment (TARGET-6) stop by themselves.
        return enemy == _killTarget || std::any_of(_members.begin(), _members.end(),
                                                   [enemy](Member const& member)
                                                   {
                                                       return member.orders.Has(enemy) ||
                                                              (member.target == enemy && member.substitute != enemy);
                                                   });
    }

    bool TeamPlan::IsKillChance(Enemy const& target, uint32 now) const
    {
        if (!target.canBeTarget ||
            std::none_of(_team.begin(), _team.end(), [&target](Fighter const& fighter)
                         {
                             return !fighter.isHealer && fighter.player->GetExactDist(target.player) <=
                                                             (fighter.isMelee ? MELEE_REACH : RANGED_REACH);
                         }))
            return false;

        if (target.player->GetHealthPct() < GetSettings().killChanceHealthPct)
            return true;

        for (Enemy const& enemy : _enemies)
            if (enemy.isHealer && enemy.player != target.player && enemy.controlLeftMs >= HEALER_CONTROLLED_MS)
                return true;

        if (!IsBreakUsed(*target.memory, now) ||
            target.player->GetDiminishing(DIMINISHING_CONTROLLED_STUN) != DIMINISHING_LEVEL_1)
            return false;

        // Only stuns of bots: nobody can plan with what a human will do (HUMAN-9).
        return std::any_of(_team.begin(), _team.end(), [](Fighter const& fighter)
                           { return !IsRealPlayer(fighter.player) && HasReadyStun(fighter.player); });
    }

    void TeamPlan::ChooseMemberTarget(Player* bot, Member& member, uint32 now) const
    {
        Enemy const* wanted = FindOrdered(bot, member.orders);
        bool const ordered = wanted != nullptr;
        if (!wanted)
            wanted = FindHumanTarget(GetHumanOf(bot), now);
        if (!wanted)
            wanted = FindEnemy(_killTarget);
        // Stealth that only a teammate has seen through
        if (!wanted || !bot->CanSeeOrDetect(wanted->player))
        {
            member.wanted.Clear();
            member.substitute.Clear();
            return;
        }

        ObjectGuid const guid = wanted->player->GetGUID();
        member.target = guid;
        // Healers do not run after anybody.
        if (PlayerbotAI::IsHeal(bot))
            return;

        bool const isMelee = PlayerbotAI::IsMelee(bot);
        auto const isInReach = [bot, isMelee](Player const* enemy)
        {
            return isMelee ? bot->IsWithinMeleeRange(enemy, MELEE_MARGIN) : bot->IsWithinDistInMap(enemy, RANGED_REACH);
        };

        if (member.wanted != guid)
        {
            member.wanted = guid;
            member.couldHitTime = now;
            member.substitute.Clear();
        }

        bool const inSight = bot->IsWithinLOSInMap(wanted->player);
        bool const isImmune = IsImmuneTo(wanted->player, bot);
        member.outOfSight = !inSight;

        // An order is only put aside while the target cannot be seen or hurt (HUMAN-3).
        if (inSight && !isImmune && (ordered || isInReach(wanted->player)))
        {
            member.couldHitTime = now;
            member.substitute.Clear();
            return;
        }

        if (!member.substitute.IsEmpty() && getMSTimeDiff(member.substituteTime, now) >= SUBSTITUTE_MS && !isImmune)
        {
            // Try the real target again.
            member.substitute.Clear();
            member.couldHitTime = now;
        }

        if (member.substitute.IsEmpty() && !isImmune && getMSTimeDiff(member.couldHitTime, now) < REACH_MS)
            return;

        // TARGET-6: the nearest enemy the bot can hit from here.
        Enemy const* substitute = nullptr;
        float nearest = 0.0f;
        for (Enemy const& enemy : _enemies)
        {
            if (&enemy == wanted || !enemy.canBeTarget || enemy.kind != ControlKind::None ||
                !isInReach(enemy.player) || !bot->CanSeeOrDetect(enemy.player) || IsImmuneTo(enemy.player, bot))
                continue;

            float const distance = bot->GetExactDist(enemy.player);
            if ((!substitute || distance < nearest) && bot->IsWithinLOSInMap(enemy.player))
            {
                substitute = &enemy;
                nearest = distance;
            }
        }

        if (!substitute)
        {
            member.substitute.Clear();
            return;
        }

        if (member.substitute.IsEmpty())
        {
            member.substituteTime = now;
            PVP_DECISION(bot, "TARGET-6", substitute->player, "cannot reach " + wanted->player->GetName());
        }

        member.substitute = substitute->player->GetGUID();
        member.target = member.substitute;
        member.outOfSight = false;
    }

    // TARGET-7: a pet does not leave its victim just because its owner does.
    void TeamPlan::RedirectPet(Player* bot, Member const& member) const
    {
        Guardian* pet = bot->GetGuardianPet();
        if (!pet || member.target.IsEmpty() || !pet->IsAlive() || pet->HasReactState(REACT_PASSIVE))
            return;

        Unit const* victim = pet->GetVictim();
        if (!victim || victim->GetGUID() == member.target)
            return;

        // Follow the owner only once it has switched itself.
        Unit* target = bot->GetVictim();
        if (!target || target->GetGUID() != member.target || !pet->IsAIEnabled)
            return;

        pet->AttackStop();
        if (CharmInfo* charmInfo = pet->GetCharmInfo())
        {
            charmInfo->SetIsCommandAttack(true);
            charmInfo->SetIsAtStay(false);
            charmInfo->SetIsFollowing(false);
            charmInfo->SetIsCommandFollow(false);
            charmInfo->SetIsReturning(false);
        }

        pet->AI()->AttackStart(target);
    }
}

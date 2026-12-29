/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#ifndef MOD_PLAYERBOTS_PVP_CONTROL_H
#define MOD_PLAYERBOTS_PVP_CONTROL_H

#include "ObjectGuid.h"
#include "SharedDefines.h"
#include <array>
#include <vector>

class Aura;
class Battleground;
class Player;
class PlayerbotAI;
class SpellInfo;
class Unit;
struct Position;

namespace PlayerbotsPvp
{
    enum class ControlKind : uint8
    {
        None,
        Feared,    // tolerates some damage (CC-3)
        Breakable  // any damage ends it (CC-1)
    };

    struct EnemyState
    {
        ObjectGuid guid;
        ControlKind kind = ControlKind::None;
    };

    // The living enemies of one arena side, and which of them that side has to leave alone.
    struct EnemyList
    {
        std::vector<EnemyState> enemies;
        bool hasBreakable = false;
        bool hasFeared = false;
        bool hasFree = false;

        bool Contains(ObjectGuid guid) const;
        ControlKind GetKind(ObjectGuid guid) const;
    };

    // Whom a human told one bot to attack (HUMAN-1). Either can be empty, or no longer in the match.
    struct HumanOrders
    {
        ObjectGuid icon;    // carries the raid icon the bot follows
        ObjectGuid attack;  // given with the "attack" command

        bool Has(ObjectGuid guid) const { return !guid.IsEmpty() && (icon == guid || attack == guid); }
        bool operator==(HumanOrders const& other) const { return icon == other.icon && attack == other.attack; }
    };

    // Looks at the control on all players of a match. The first bot that thinks after the last look has become
    // too old does the work for both teams.
    class ControlWatch
    {
    public:
        // newRules: per side, whether it plays by the module's rules.
        void Refresh(Battleground* bg, uint32 now, std::array<bool, PVP_TEAMS_COUNT> const& newRules);

        EnemyList const& GetEnemies(TeamId side) const { return _sides[side]; }

    private:
        void ReleaseLastEnemy(Battleground* bg, TeamId side);
        void StopAttacks(Battleground* bg, TeamId side) const;

        std::array<EnemyList, PVP_TEAMS_COUNT> _sides;
        bool _refreshed = false;
        uint32 _lastRefresh = 0;
    };

    constexpr TeamId Opponent(TeamId side) { return side == TEAM_ALLIANCE ? TEAM_HORDE : TEAM_ALLIANCE; }

    // True if the player is alive and in this match.
    bool IsFighting(Player const* player, Battleground const* bg);

    HumanOrders GetHumanOrders(PlayerbotAI* botAI);

    // True if any damage ends this control.
    bool BreaksOnDamage(SpellInfo const* spellInfo);

    // True if the control makes no sense on somebody the team attacks: it breaks on damage, or it is a fear, which
    // tolerates only some of it (CC-3) and makes the enemy run away, or it is Cyclone, which stops all damage.
    bool IsLostWhenAttacked(SpellInfo const* spellInfo);

    // True if the spell keeps its target from doing anything: not for silences, roots, slows and disarms.
    bool TakesOutOfFight(SpellInfo const* spellInfo);

    // The spell that controls the target. Usually the spell itself, but Intercept, Intimidating Shout and
    // Freezing Arrow put a second one on it.
    SpellInfo const* GetControlInfo(SpellInfo const* spellInfo);

    // The control that keeps the player out of the fight for longest, or nullptr. For casters also a silence.
    Aura const* FindControl(Player const* player);

    // True if a human told this bot to attack that enemy: by the raid icon it follows, or by "attack" (HUMAN-4).
    bool IsOrderedTarget(PlayerbotAI* botAI, ObjectGuid guid);

    // True if damage of the spell can reach the enemy without being aimed at it. aimedUnit may be nullptr.
    bool HitsBystander(SpellInfo const* spellInfo, Player* caster, Position const& aimedAt, Unit const* aimedUnit,
                       Unit const* enemy);

    // True if the control in the spell would be resisted or last a quarter on everyone it can hit (CC-8).
    bool IsControlWasted(SpellInfo const* spellInfo, Player* caster, Unit* target, EnemyList const& enemies);
}

#endif  // MOD_PLAYERBOTS_PVP_CONTROL_H

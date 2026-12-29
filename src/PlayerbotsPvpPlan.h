/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#ifndef MOD_PLAYERBOTS_PVP_PLAN_H
#define MOD_PLAYERBOTS_PVP_PLAN_H

#include "PlayerbotsPvpControl.h"
#include "SharedDefines.h"
#include <string>
#include <vector>

class Battleground;
class Player;

namespace PlayerbotsPvp
{
    // What one arena team wants to do (docs/PLAN-DESIGN.md, 2.1). The first bot that needs it after the last look has
    // become too old thinks for the whole team, the others only read the result.
    class TeamPlan
    {
    public:
        // Looks at the fight again if the last look is too old, the kill target can no longer be attacked, or a human
        // gave this bot a new order.
        void Refresh(Battleground* bg, Player* bot, EnemyList const& enemies, uint32 now);

        // Empty when the bots have no plan. They then play like plain playerbots (PLAN-3).
        ObjectGuid GetKillTarget() const { return _killTarget; }
        // The enemy to keep out of the fight. Never the kill target.
        ObjectGuid GetCcTarget() const { return _ccTarget; }
        // An enemy that attacks an ally in danger and is not controlled (CC-6). Can be the kill target.
        ObjectGuid GetAttackerOfAlly() const { return _attackerOfAlly; }
        // The team, or a human in it, wants this enemy hit, so control that breaks on damage is no use.
        bool IsBeingAttacked(ObjectGuid enemy) const;

        // Plain facts without memory (PLAN-1).
        bool IsAllyInDanger() const { return !_allyInDanger.IsEmpty(); }
        // The one with the lowest health, or empty
        ObjectGuid GetAllyInDanger() const { return _allyInDanger; }
        bool HasKillChance() const { return _killChance; }

        // What this bot should attack: the order of a human, the target of its human, the kill target, or for a
        // moment another enemy if it cannot hit that one. Empty without a plan.
        ObjectGuid GetTargetFor(ObjectGuid bot) const;
        // The bot has to move before it can see its target. Never true for healers.
        bool IsTargetOutOfSight(ObjectGuid bot) const;

        // The bot walks to a place from where it can see its target, and has to stop once it does.
        bool IsWalkingIntoSight(ObjectGuid bot) const;
        void SetWalkingIntoSight(ObjectGuid bot, bool walking) { GetOrAddMember(bot).walkingIntoSight = walking; }

    private:
        // What the team remembers about an enemy. Only things a player in the team could know (FAIR-1).
        struct EnemyMemory
        {
            ObjectGuid guid;
            bool isHealer = false;
            bool isTank = false;
            bool detected = false;   // somebody in the team sees it, or would without the pillar in between
            bool everInSight = false;
            uint32 inSightTime = 0;  // the last time somebody had it in line of sight
            bool breakOnCooldown = false;
            bool breakSeen = false;  // medallion or Every Man for Himself, used in sight of the team (BREAK-7)
            uint32 breakReadyTime = 0;
        };

        struct Member
        {
            ObjectGuid guid;
            HumanOrders orders;
            ObjectGuid wanted;       // before looking at whether the bot can hit it
            uint32 couldHitTime = 0;
            ObjectGuid substitute;   // TARGET-6
            uint32 substituteTime = 0;
            ObjectGuid target;
            bool outOfSight = false;
            bool walkingIntoSight = false;
        };

        struct Human
        {
            ObjectGuid guid;
            ObjectGuid target;
            uint32 targetTime = 0;
        };

        // One look at a player in the fight.
        struct Fighter
        {
            Player* player = nullptr;
            bool isHealer = false;
            bool isMelee = false;
            int32 controlLeftMs = 0;
        };

        struct Enemy : Fighter
        {
            EnemyMemory const* memory = nullptr;
            ControlKind kind = ControlKind::None;
            bool canBeTarget = false;
            float score = 0.0f;
        };

        void LookAtFight(Battleground* bg, TeamId side, EnemyList const& enemies, uint32 now);
        void LookAtHumans(uint32 now);
        void UpdateMemory(EnemyMemory& memory, Player* enemy, uint32 now) const;
        void ChooseKillTarget(Player* bot, uint32 now);
        void ChooseCcTarget(Player* bot);
        void UpdateFacts(Battleground* bg, Player* bot);
        void ChooseMemberTarget(Player* bot, Member& member, uint32 now) const;
        void RedirectPet(Player* bot, Member const& member) const;

        float ScoreTarget(Enemy const& enemy, uint32 now) const;
        float ScoreDanger(Enemy const& enemy) const;
        Enemy const* FindAttackerOf(Player const* ally) const;
        bool IsKillChance(Enemy const& target, uint32 now) const;
        bool IsImmuneToTeam(Player const* enemy) const;
        bool IsBreakUsed(EnemyMemory const& memory, uint32 now) const;

        Enemy const* FindEnemy(ObjectGuid guid) const;
        Enemy const* FindOrdered(Player const* bot, HumanOrders const& orders) const;
        ObjectGuid GetHumanOf(Player* bot) const;
        // The target of a human once it was held long enough. "undecided" is set while the human has just switched.
        Enemy const* FindHumanTarget(ObjectGuid human, uint32 now, bool* undecided = nullptr) const;
        Member const* FindMember(ObjectGuid bot) const;
        Member& GetOrAddMember(ObjectGuid bot);

        void SetKillTarget(Player* bot, Enemy const* target, uint32 now, bool ordered, char const* rule,
                           std::string const& reason);

        bool _refreshed = false;
        uint32 _lastRefresh = 0;

        ObjectGuid _killTarget;
        uint32 _killTargetTime = 0;
        bool _killTargetOrdered = false;
        ObjectGuid _ccTarget;
        ObjectGuid _attackerOfAlly;
        ObjectGuid _allyInDanger;
        bool _killChance = false;

        std::vector<EnemyMemory> _memory;
        std::vector<Member> _members;
        std::vector<Human> _humans;

        // Valid only during a refresh. Kept as members so their memory is used again.
        std::vector<Fighter> _team;
        std::vector<Enemy> _enemies;
    };
}

#endif  // MOD_PLAYERBOTS_PVP_PLAN_H

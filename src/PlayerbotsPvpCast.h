/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#ifndef MOD_PLAYERBOTS_PVP_CAST_H
#define MOD_PLAYERBOTS_PVP_CAST_H

#include "Action.h"
#include "PlayerbotsPvpMatch.h"
#include "Trigger.h"

class SpellInfo;

namespace PlayerbotsPvp
{
    // The team wants somebody controlled.
    class PvpCastControlTrigger : public Trigger
    {
    public:
        PvpCastControlTrigger(PlayerbotAI* botAI) : Trigger(botAI, "pvp cast control") {}

        bool IsActive() override;

    private:
        MatchRef _matchRef;
    };

    // Controls the enemy that attacks an ally in danger (CC-6), or else the CC target. The bots agree on nothing
    // beforehand: each one looks at what its teammates are casting before it casts itself (PLAN-2).
    class PvpCastControlAction : public Action
    {
    public:
        PvpCastControlAction(PlayerbotAI* botAI) : Action(botAI, "pvp cast control") {}

        bool Execute(Event event) override;

    private:
        // One enemy, and what is known about it before looking at single spells.
        struct Situation
        {
            Player* target = nullptr;
            EnemyList const* enemies = nullptr;
            ObjectGuid killTarget;
            bool savesAlly = false;     // it attacks an ally in danger, or the bot itself
            bool killChance = false;
            bool mayBreak = true;       // control that breaks on damage makes sense
            bool mayFearAnyone = false; // even the kill target
            Aura const* control = nullptr;
            uint32 freeMs = 0;          // since when it is not controlled
        };

        bool TryControl(Situation& situation);
        // The bot may have to stop walking first. Returns false if this spell is no choice now.
        bool TryCast(char const* spell, Situation const& situation, bool halfDuration);
        // travelMs: how long after the cast the control begins.
        bool IsUsefulOn(SpellInfo const* spellInfo, Situation const& situation, uint32 castMs, uint32 travelMs) const;
        bool CanReach(SpellInfo const* spellInfo, Situation const& situation) const;
        bool CanChargeAt(SpellInfo const* spellInfo, Situation const& situation) const;
        // For Druids and Shamans. Returns true if the bot can cast the spell now.
        bool LeaveForm(SpellInfo const* spellInfo);
        // For Warriors. Returns true if the bot changed to a stance in which it can use the spell.
        bool ChangeStance(SpellInfo const* spellInfo, Situation const& situation);
        // Looks at the casts of the teammates. Returns false if one of them is about to control the enemy.
        bool LookAtTeam(Situation& situation) const;

        uint32 GetFreeTime(Player const* ccTarget, uint32 now);
        void CheckLastCast(uint32 now);
        void LogWait(Player const* target, uint32 now);

        MatchRef _matchRef;

        // The bot's last control spell, until it is known whether it worked.
        uint32 _castSpell = 0;
        uint32 _castAura = 0;           // what the target has if it worked
        uint32 _castStart = 0;
        uint32 _castMs = 0;
        uint32 _travelMs = 0;
        ObjectGuid _castTarget;

        // CC-12
        uint32 _failedSpell = 0;
        uint32 _failedTime = 0;

        // CC-13
        ObjectGuid _freeTarget;
        uint32 _freeSince = 0;

        uint32 _stanceTime = 0;
        uint32 _lastWaitLog = 0;
    };
}

#endif  // MOD_PLAYERBOTS_PVP_CAST_H

/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#ifndef MOD_PLAYERBOTS_PVP_OPENING_H
#define MOD_PLAYERBOTS_PVP_OPENING_H

#include "Action.h"
#include "PlayerbotsPvpMatch.h"
#include "Trigger.h"

namespace PlayerbotsPvp
{
    // True while the bot is a Rogue on its way to the first attack and must not leave stealth for anything else.
    bool IsSneaking(PlayerbotAI* botAI, Match& match);

    // A Rogue at the start of the match that is in stealth, or can go into it.
    class PvpRogueOpeningTrigger : public Trigger
    {
    public:
        PvpRogueOpeningTrigger(PlayerbotAI* botAI) : Trigger(botAI, "pvp rogue opening") {}

        bool IsActive() override;

    private:
        MatchRef _matchRef;
    };

    // Stealth, Sprint, and Cheap Shot on the bot's target in the team plan (OPEN-3). Other actions do the walking.
    class PvpRogueOpeningAction : public Action
    {
    public:
        PvpRogueOpeningAction(PlayerbotAI* botAI) : Action(botAI, "pvp rogue opening") {}

        bool Execute(Event event) override;

    private:
        bool ShouldSprint(Player const* target) const;
        bool TryCast(char const* spell, Unit* target);

        MatchRef _matchRef;
    };
}

#endif  // MOD_PLAYERBOTS_PVP_OPENING_H

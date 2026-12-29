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
    // True while the bot is a Rogue or a cat Druid on its way to the first attack and must not leave stealth for
    // anything else.
    bool IsSneaking(PlayerbotAI* botAI, Match& match);

    // True while a cat Druid should keep Dash for the way in stealth. Upstream uses it as soon as the gates open.
    bool IsDashTooEarly(PlayerbotAI* botAI, Match& match);

    // A Rogue or cat Druid at the start of the match that is in stealth, or can go into it.
    class PvpStealthOpeningTrigger : public Trigger
    {
    public:
        PvpStealthOpeningTrigger(PlayerbotAI* botAI) : Trigger(botAI, "pvp stealth opening") {}

        bool IsActive() override;

    private:
        MatchRef _matchRef;
    };

    // OPEN-3. Rogues: Stealth, Sprint, and Cheap Shot on the bot's target in the team plan. Cat Druids: Cat Form, Prowl
    // and Dash, then upstream chooses the first attack. Other actions do the walking.
    class PvpStealthOpeningAction : public Action
    {
    public:
        PvpStealthOpeningAction(PlayerbotAI* botAI) : Action(botAI, "pvp stealth opening") {}

        bool Execute(Event event) override;

    private:
        bool ShouldSprint(Player const* target) const;
        bool TryCast(char const* spell, Unit* target);

        MatchRef _matchRef;
    };
}

#endif  // MOD_PLAYERBOTS_PVP_OPENING_H

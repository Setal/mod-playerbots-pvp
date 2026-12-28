/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#ifndef MOD_PLAYERBOTS_PVP_BREAK_H
#define MOD_PLAYERBOTS_PVP_BREAK_H

#include "GenericSpellActions.h"
#include "PlayerbotsPvpMatch.h"
#include "Trigger.h"

namespace PlayerbotsPvp
{
    // The bot is controlled, has a way out, and it is worth using (BREAK-2, BREAK-3). Fires after a short
    // reaction time (BREAK-5).
    class PvpBreakControlTrigger : public Trigger
    {
    public:
        PvpBreakControlTrigger(PlayerbotAI* botAI) : Trigger(botAI, "pvp break control") {}

        bool IsActive() override;

    private:
        MatchRef _matchRef;
        bool _waiting = false;
        uint32 _waitingSince = 0;
        uint32 _reactionMs = 0;
    };

    // Uses Will of the Forsaken, Every Man for Himself or the medallion, whichever fits first.
    class PvpBreakControlAction : public Action
    {
    public:
        PvpBreakControlAction(PlayerbotAI* botAI) : Action(botAI, "pvp break control") {}

        bool Execute(Event event) override;

    private:
        MatchRef _matchRef;
    };

    // Replaces "use trinket": in arenas the medallion is not a damage trinket (BREAK-1).
    class PvpUseTrinketAction : public UseTrinketAction
    {
    public:
        PvpUseTrinketAction(PlayerbotAI* botAI) : UseTrinketAction(botAI) {}

        bool Execute(Event event) override;

    private:
        MatchRef _matchRef;
    };
}

#endif  // MOD_PLAYERBOTS_PVP_BREAK_H

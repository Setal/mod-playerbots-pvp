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

    // Druids change form against Polymorph and Hex (BREAK-6). Otherwise uses Will of the Forsaken, Every Man for
    // Himself or the medallion, whichever fits first.
    class PvpBreakControlAction : public Action
    {
    public:
        PvpBreakControlAction(PlayerbotAI* botAI) : Action(botAI, "pvp break control") {}

        bool Execute(Event event) override;

    private:
        MatchRef _matchRef;
    };

    // An enemy is casting control that would hit this Death Knight, and Anti-Magic Shell is ready (BREAK-8). Fires
    // after a short reaction time (BREAK-5).
    class PvpBlockControlTrigger : public Trigger
    {
    public:
        PvpBlockControlTrigger(PlayerbotAI* botAI) : Trigger(botAI, "pvp block control") {}

        bool IsActive() override;

    private:
        MatchRef _matchRef;
        // The cast the bot is reacting to
        ObjectGuid _caster;
        uint32 _spell = 0;
        uint32 _seenSince = 0;
        uint32 _reactionMs = 0;
        bool _lackOfPowerLogged = false;
    };

    // Anti-Magic Shell
    class PvpBlockControlAction : public Action
    {
    public:
        PvpBlockControlAction(PlayerbotAI* botAI) : Action(botAI, "pvp block control") {}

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

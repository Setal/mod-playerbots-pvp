/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#ifndef MOD_PLAYERBOTS_PVP_LOG_H
#define MOD_PLAYERBOTS_PVP_LOG_H

#include "PlayerbotsPvpSettings.h"
#include <string>

class Player;
class Unit;

// Child of the "playerbots" logger, so it goes where that one is configured to go.
#define PVP_LOG_CATEGORY "playerbots.pvp"

// Logs one decision: which bot, which rule of docs/PLAN-DESIGN.md, on whom (may be nullptr), and why.
// A macro, so the reason is not even built while the log is off.
#define PVP_DECISION(bot, rule, target, reason)                         \
    do                                                                  \
    {                                                                   \
        if (PlayerbotsPvp::GetSettings().decisionLog)                   \
            PlayerbotsPvp::WriteDecision((bot), (rule), (target), (reason)); \
    } while (0)

namespace PlayerbotsPvp
{
    void WriteDecision(Player const* bot, char const* rule, Unit const* target, std::string const& reason);
}

#endif  // MOD_PLAYERBOTS_PVP_LOG_H

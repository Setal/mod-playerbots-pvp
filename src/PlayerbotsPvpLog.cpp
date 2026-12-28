/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#include "PlayerbotsPvpLog.h"
#include "Log.h"
#include "Player.h"

namespace PlayerbotsPvp
{
    void WriteDecision(Player const* bot, char const* rule, Unit const* target, std::string const& reason)
    {
        LOG_DEBUG(PVP_LOG_CATEGORY, "decision instance={} bot={} rule={} target={} reason=\"{}\"",
                  bot->GetBattlegroundId(), bot->GetName(), rule, target ? target->GetName() : "-", reason);
    }
}

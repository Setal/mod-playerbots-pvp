/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#include "PlayerbotsPvpSettings.h"
#include "Config.h"
#include "Log.h"
#include <algorithm>
#include <string>

namespace PlayerbotsPvp
{
    namespace
    {
        constexpr uint32 MIN_PLAN_REFRESH_MS = 100;

        Settings settings;

        float LoadPct(std::string const& name, float defaultValue)
        {
            return std::clamp(sConfigMgr->GetOption<float>(name, defaultValue), 0.0f, 100.0f);
        }

        void LoadRange(std::string const& name, uint32& minValue, uint32& maxValue)
        {
            minValue = sConfigMgr->GetOption<uint32>(name + ".Min", minValue);
            maxValue = sConfigMgr->GetOption<uint32>(name + ".Max", maxValue);
            if (minValue > maxValue)
            {
                LOG_ERROR("server.loading", "mod-playerbots-pvp: {}.Min is above {}.Max, the two are swapped.", name,
                          name);
                std::swap(minValue, maxValue);
            }
        }
    }

    Settings const& GetSettings() { return settings; }

    void LoadSettings(bool reload)
    {
        Settings loaded;

        loaded.enabled = sConfigMgr->GetOption<bool>("PlayerbotsPvp.Enable", loaded.enabled);
        if (reload && loaded.enabled != settings.enabled)
        {
            LOG_ERROR("server.loading", "mod-playerbots-pvp: PlayerbotsPvp.Enable needs a server restart to change.");
            loaded.enabled = settings.enabled;
        }

        uint32 const side = sConfigMgr->GetOption<uint32>("PlayerbotsPvp.Test.NewRulesSide", 0);
        if (side < static_cast<uint32>(NewRulesSide::Max))
            loaded.newRulesSide = static_cast<NewRulesSide>(side);
        else
            LOG_ERROR("server.loading", "mod-playerbots-pvp: PlayerbotsPvp.Test.NewRulesSide {} is invalid, using 0.",
                      side);

        loaded.decisionLog = sConfigMgr->GetOption<bool>("PlayerbotsPvp.Test.DecisionLog", loaded.decisionLog);
        loaded.matchSummary = sConfigMgr->GetOption<bool>("PlayerbotsPvp.Test.MatchSummary", loaded.matchSummary);

        loaded.planRefreshMs = std::max(
            sConfigMgr->GetOption<uint32>("PlayerbotsPvp.PlanRefreshMs", loaded.planRefreshMs), MIN_PLAN_REFRESH_MS);
        LoadRange("PlayerbotsPvp.KickDelayMs", loaded.kickDelayMinMs, loaded.kickDelayMaxMs);
        LoadRange("PlayerbotsPvp.BreakDelayMs", loaded.breakDelayMinMs, loaded.breakDelayMaxMs);
        loaded.targetHoldMs = sConfigMgr->GetOption<uint32>("PlayerbotsPvp.TargetHoldMs", loaded.targetHoldMs);
        loaded.targetSwitchMarginPct =
            LoadPct("PlayerbotsPvp.TargetSwitchMarginPct", loaded.targetSwitchMarginPct);
        loaded.humanTargetHoldMs =
            sConfigMgr->GetOption<uint32>("PlayerbotsPvp.HumanTargetHoldMs", loaded.humanTargetHoldMs);
        loaded.allyInDangerHealthPct =
            LoadPct("PlayerbotsPvp.AllyInDangerHealthPct", loaded.allyInDangerHealthPct);
        loaded.killChanceHealthPct = LoadPct("PlayerbotsPvp.KillChanceHealthPct", loaded.killChanceHealthPct);
        loaded.healerDefensiveHealthPct =
            LoadPct("PlayerbotsPvp.HealerDefensiveHealthPct", loaded.healerDefensiveHealthPct);
        loaded.retreatIntervalMs =
            sConfigMgr->GetOption<uint32>("PlayerbotsPvp.RetreatIntervalMs", loaded.retreatIntervalMs);
        loaded.stallMs = sConfigMgr->GetOption<uint32>("PlayerbotsPvp.StallMs", loaded.stallMs);

        settings = loaded;
    }
}

/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#ifndef MOD_PLAYERBOTS_PVP_SETTINGS_H
#define MOD_PLAYERBOTS_PVP_SETTINGS_H

#include "Define.h"

namespace PlayerbotsPvp
{
    // Which arena side uses the module's rules. The other side plays like plain playerbots.
    enum class NewRulesSide : uint32
    {
        Both = 0,
        Green = 1,
        Gold = 2,
        Alternate = 3,  // green in one match, gold in the next

        Max
    };

    // Plain values, read from the config once per load, so rules can read them on hot paths.
    struct Settings
    {
        bool enabled = true;  // needs a restart: overrides are registered once

        // Testing
        NewRulesSide newRulesSide = NewRulesSide::Both;
        bool decisionLog = false;
        bool matchSummary = false;

        // Tuning. The rule IDs refer to docs/PLAN-DESIGN.md.
        uint32 planRefreshMs = 500;             // PERF-3
        uint32 kickDelayMinMs = 300;            // KICK-3
        uint32 kickDelayMaxMs = 700;            // KICK-3
        uint32 breakDelayMinMs = 300;           // BREAK-5
        uint32 breakDelayMaxMs = 800;           // BREAK-5
        uint32 targetHoldMs = 4000;             // TARGET-4
        float targetSwitchMarginPct = 25.0f;    // TARGET-4
        uint32 humanTargetHoldMs = 1500;        // section 2.4
        float allyInDangerHealthPct = 35.0f;    // section 2.1
        float killChanceHealthPct = 40.0f;      // KILL-1
        float healerDefensiveHealthPct = 35.0f; // section 7.3
        uint32 retreatIntervalMs = 4000;        // HEAL-4
        uint32 stallMs = 45000;                 // POS-7
    };

    Settings const& GetSettings();
    void LoadSettings(bool reload);
}

#endif  // MOD_PLAYERBOTS_PVP_SETTINGS_H

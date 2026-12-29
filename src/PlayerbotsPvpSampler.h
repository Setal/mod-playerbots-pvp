/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#ifndef MOD_PLAYERBOTS_PVP_SAMPLER_H
#define MOD_PLAYERBOTS_PVP_SAMPLER_H

#include "ObjectGuid.h"
#include "SharedDefines.h"
#include <array>
#include <string>

class Battleground;
class Player;

namespace PlayerbotsPvp
{
    constexpr uint32 SAMPLE_INTERVAL_MS = 500;

    // Match statistics for both sides, taken by looking at the players every SAMPLE_INTERVAL_MS.
    // Events are guessed from the difference between two looks, so short ones are missed (PERF-1).
    class MatchSampler
    {
    public:
        // Does nothing when the last sample is younger than SAMPLE_INTERVAL_MS.
        // ccTargets: whom each side wants to keep out of the fight. Empty for a side without a plan.
        void Sample(Battleground* bg, uint32 now, uint32 startTime,
                    std::array<ObjectGuid, PVP_TEAMS_COUNT> const& ccTargets);

        std::string FormatSide(TeamId side, uint32 durationMs) const;
        uint32 GetSampleCount() const { return _sampleCount; }

    private:
        static constexpr uint8 MAX_PLAYERS = 10;  // 5v5

        struct PlayerState
        {
            ObjectGuid guid;
            TeamId side = TEAM_NEUTRAL;
            uint8 playerClass = 0;
            uint8 specTab = 0;
            bool isBot = false;
            bool isHealer = false;

            // From the last sample
            bool seen = false;
            bool alive = true;
            uint32 health = 0;
            ObjectGuid target;
            bool controlled = false;
            uint32 breakableSpellId = 0;
            ObjectGuid breakableCaster;
            int32 breakableLeftMs = 0;
            bool controlBreakOnCooldown = false;
            bool schoolLocked = false;
            bool castingHelpful = false;

            // For the summary
            uint32 trainedMs = 0;
            uint32 diedAtMs = 0;
        };

        struct SideCounters
        {
            uint32 ownControlBroken = 0;  // control of this side on an enemy, ended early by damage
            uint32 controlMs = 0;         // time an enemy spent controlled
            uint32 overlapMs = 0;         // time an enemy spent under two or more controls
            uint32 ccTargetMs = 0;        // time this side had a living CC target
            uint32 ccTargetControlMs = 0; // the part of it that the CC target spent controlled
            uint32 breaksUsed = 0;        // medallion, Every Man for Himself, Will of the Forsaken
            uint32 breaksUsedFree = 0;    // the same, while not stunned, feared or disoriented
            uint32 kicks = 0;
            uint32 kicksOnHelpful = 0;
            uint32 targetSwitches = 0;
            uint32 sharedTargetMs = 0;
            uint32 sharedTargetPossibleMs = 0;  // two or more damage dealers alive
        };

        using PlayerList = std::array<Player*, MAX_PLAYERS>;

        void CollectPlayers(Battleground* bg, PlayerList& players);
        PlayerState* FindState(ObjectGuid guid);
        void SampleControl(Player* player, PlayerState& state, uint32 elapsed);
        // Names what could have ended the control in "state". Call before "state" is updated.
        void LogBrokenControl(Player const* player, PlayerState const& state) const;
        void SampleTarget(Player* player, PlayerState& state);
        void SampleTraining(PlayerList const& players, uint8 healerIndex, uint32 elapsed);
        void SampleSharedTarget(TeamId side, uint32 elapsed);

        std::array<PlayerState, MAX_PLAYERS> _states;
        std::array<SideCounters, PVP_TEAMS_COUNT> _counters;
        uint8 _playerCount = 0;
        uint32 _lastSampleTime = 0;
        uint32 _sampleCount = 0;
    };
}

#endif  // MOD_PLAYERBOTS_PVP_SAMPLER_H

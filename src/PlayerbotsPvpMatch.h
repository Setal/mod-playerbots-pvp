/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#ifndef MOD_PLAYERBOTS_PVP_MATCH_H
#define MOD_PLAYERBOTS_PVP_MATCH_H

#include "PlayerbotsPvpControl.h"
#include "PlayerbotsPvpPlan.h"
#include "PlayerbotsPvpSampler.h"
#include "SharedDefines.h"
#include <array>
#include <atomic>
#include <memory>

class Battleground;
class Player;

namespace PlayerbotsPvp
{
    // State of one arena match. Used only from the thread that updates the arena's map, or from the
    // world thread while no map updates, so its members need no lock.
    class Match
    {
    public:
        Match(uint32 instanceId, uint32 number);

        uint32 GetInstanceId() const { return _instanceId; }
        uint32 GetNumber() const { return _number; }

        // Fixed for the whole match, also when the config is reloaded.
        bool UsesNewRules(TeamId side) const { return _newRules[side]; }

        void Start(uint32 now);

        // Milliseconds since the gates opened, 0 before that.
        uint32 GetAge(uint32 now) const;

        void Sample(Battleground* bg, uint32 now);

        // The enemies of this bot's side. Looks at the control on all players again if the last look is too old.
        EnemyList const& GetEnemies(Player* bot);

        // What this bot's team wants to do. Only for a side that uses the new rules.
        TeamPlan& GetPlan(Player* bot);

        void WriteSummary(Battleground* bg, TeamId winner, uint32 now) const;

        void Close() { _closed = true; }
        bool IsClosed() const { return _closed; }

    private:
        uint32 _instanceId;
        uint32 _number;
        std::array<bool, PVP_TEAMS_COUNT> _newRules;
        bool _started = false;
        uint32 _startTime = 0;
        std::atomic<bool> _closed = false;  // read by bots that are already in another map
        MatchSampler _sampler;
        ControlWatch _controlWatch;
        std::array<TeamPlan, PVP_TEAMS_COUNT> _plans;
    };

    // Locked only when a match is created, first looked up by a bot, or removed.
    std::shared_ptr<Match> FindOrCreateMatch(Battleground const* bg);
    std::shared_ptr<Match> FindMatch(uint32 instanceId);
    void RemoveMatch(uint32 instanceId);

    // One bot's direct link to its current match. Keep one as a member of a trigger, action or multiplier.
    class MatchRef
    {
    public:
        // nullptr when the bot is not in an arena.
        Match* Get(Player* bot);

        // nullptr unless the bot is in a running arena match and its side plays by the module's rules.
        Match* GetWithNewRules(Player* bot);

    private:
        std::shared_ptr<Match> _match;
    };
}

#endif  // MOD_PLAYERBOTS_PVP_MATCH_H

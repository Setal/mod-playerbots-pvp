/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#include "PlayerbotsPvpMatch.h"
#include "Battleground.h"
#include "Log.h"
#include "Player.h"
#include "PlayerbotsPvpLog.h"
#include "PlayerbotsPvpSettings.h"
#include "Timer.h"
#include <mutex>
#include <unordered_map>

namespace PlayerbotsPvp
{
    namespace
    {
        std::mutex matchesLock;
        std::unordered_map<uint32, std::shared_ptr<Match>> matches;
        uint32 lastMatchNumber = 0;

        // In arenas TEAM_HORDE is the green team and TEAM_ALLIANCE the gold one.
        constexpr TeamId TEAM_GREEN = TEAM_HORDE;
        constexpr TeamId TEAM_GOLD = TEAM_ALLIANCE;

        char const* GetSideName(TeamId side)
        {
            if (side == TEAM_GREEN)
                return "green";

            return side == TEAM_GOLD ? "gold" : "none";
        }
    }

    Match::Match(uint32 instanceId, uint32 number) : _instanceId(instanceId), _number(number)
    {
        NewRulesSide side = GetSettings().newRulesSide;
        if (side == NewRulesSide::Alternate)
            side = number % 2 ? NewRulesSide::Green : NewRulesSide::Gold;

        _newRules[TEAM_GREEN] = side != NewRulesSide::Gold;
        _newRules[TEAM_GOLD] = side != NewRulesSide::Green;
    }

    void Match::Start(uint32 now)
    {
        _started = true;
        _startTime = now;
    }

    uint32 Match::GetAge(uint32 now) const
    {
        return _started ? getMSTimeDiff(_startTime, now) : 0;
    }

    void Match::Sample(Battleground* bg, uint32 now)
    {
        if (_started && bg->GetStatus() == STATUS_IN_PROGRESS)
            _sampler.Sample(bg, now, _startTime,
                            {_plans[TEAM_ALLIANCE].GetCcTarget(), _plans[TEAM_HORDE].GetCcTarget()});
    }

    EnemyList const& Match::GetEnemies(Player* bot)
    {
        if (Battleground* bg = bot->GetBattleground())
            _controlWatch.Refresh(bg, getMSTime(), _newRules);

        return _controlWatch.GetEnemies(bot->GetBgTeamId());
    }

    TeamPlan& Match::GetPlan(Player* bot)
    {
        TeamPlan& plan = _plans[bot->GetBgTeamId()];
        EnemyList const& enemies = GetEnemies(bot);
        if (Battleground* bg = bot->GetBattleground())
            plan.Refresh(bg, bot, enemies, getMSTime());

        return plan;
    }

    void Match::WriteSummary(Battleground* bg, TeamId winner, uint32 now) const
    {
        // No samples: the summary was off, or no bot was in the match.
        if (!_started || !_sampler.GetSampleCount())
            return;

        uint32 const duration = getMSTimeDiff(_startTime, now);
        LOG_DEBUG(PVP_LOG_CATEGORY,
                  "match={} instance={} type={}v{} rated={} map={} winner={} duration={}s samples={}", _number,
                  _instanceId, bg->GetArenaType(), bg->GetArenaType(), bg->isRated() ? 1 : 0, bg->GetMapId(),
                  GetSideName(winner), duration / IN_MILLISECONDS, _sampler.GetSampleCount());

        for (TeamId const side : {TEAM_GREEN, TEAM_GOLD})
            LOG_DEBUG(PVP_LOG_CATEGORY, "match={} side={} rules={} won={} {}", _number, GetSideName(side),
                      UsesNewRules(side) ? "new" : "old", side == winner ? 1 : 0,
                      _sampler.FormatSide(side, duration));
    }

    std::shared_ptr<Match> FindOrCreateMatch(Battleground const* bg)
    {
        std::lock_guard<std::mutex> guard(matchesLock);
        std::shared_ptr<Match>& match = matches[bg->GetInstanceID()];
        if (!match)
            match = std::make_shared<Match>(bg->GetInstanceID(), ++lastMatchNumber);

        return match;
    }

    std::shared_ptr<Match> FindMatch(uint32 instanceId)
    {
        std::lock_guard<std::mutex> guard(matchesLock);
        auto const itr = matches.find(instanceId);
        return itr != matches.end() ? itr->second : nullptr;
    }

    void RemoveMatch(uint32 instanceId)
    {
        std::lock_guard<std::mutex> guard(matchesLock);
        auto const itr = matches.find(instanceId);
        if (itr == matches.end())
            return;

        // Instance IDs are reused, so a bot must not mistake its old match for a new one.
        itr->second->Close();
        matches.erase(itr);
    }

    Match* MatchRef::Get(Player* bot)
    {
        uint32 const instanceId = bot->GetBattlegroundId();
        if (_match && !_match->IsClosed() && _match->GetInstanceId() == instanceId)
            return _match.get();

        _match.reset();
        if (!instanceId)
            return nullptr;

        Battleground const* bg = bot->GetBattleground();
        if (bg && bg->isArena())
            _match = FindOrCreateMatch(bg);

        return _match.get();
    }

    Match* MatchRef::GetWithNewRules(Player* bot)
    {
        Match* match = Get(bot);
        if (!match || !match->UsesNewRules(bot->GetBgTeamId()))
            return nullptr;

        Battleground const* bg = bot->GetBattleground();
        return bg && bg->GetStatus() == STATUS_IN_PROGRESS ? match : nullptr;
    }
}

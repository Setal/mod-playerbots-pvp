# Idea: bots pick arena matches by rating

Status: **idea only, nothing is implemented.** Based on reading the code in December 2026, not on a live test. Check
the names below against the current mod-playerbots before starting.

## Problem

On a server where bots do not queue for arenas on their own, a bot team joins only when a real team is waiting.
mod-playerbots takes the first free bot captain that notices the open spot and never compares ratings. A 1000 rated
team can meet a 2000 rated one.

This matters more with `mod-arena-bot-stats` and `ArenaBotStats.RatingScaling = 1`, where a bot's stats depend on its
own team's rating: difficulty becomes a matter of luck.

### Why `Arena.MaxRatingDifference` does not help

It only filters teams that are already in the queue, and normally there is just one bot team in it:

- `BGJoinAction::shouldJoinBg` stops calling bots once the spots are filled (2v2: 2 players + 2 bots = 4).
- If that team is outside the allowed difference, no match starts. The bot team does not leave while a real player is
  waiting (`BGStatusAction::Execute`), and it still fills the spot, so no other team comes.
- After `Arena.RatingDiscardTimer` (10 minutes by default) ratings are ignored and the same two teams are matched.

Keep it at `0`.

## Solution

Override the `"bg join"` action from this module. No change to mod-playerbots is needed:

- `BGJoinAction::shouldJoinBg` is virtual.
- `PlayerbotsPvpRegistry.cpp` already replaces built-in actions by name (`"use trinket"`); the last registration wins.

Steps:

1. When a real team queues for a rated arena, remember its team rating and the time it joined.
2. In the override, if a rated spot is open and the bot is captain of a team of that type, compare its team rating with
   the waiting team's. Too far apart: return `false`, so the spot stays open for another captain.
3. Otherwise call `BGJoinAction::shouldJoinBg`.
4. Widen the allowed gap with waiting time, so nobody gets stuck.

| Real team has waited | Allowed gap |
| --- | --- |
| 0-30 s | 150 |
| 30-60 s | 300 |
| 60-90 s | 500 |
| over 90 s | any team, as today |

The numbers are a starting point and should be config options. Skirmishes and battlegrounds stay as they are.

## Notes for the implementation

- **Compare before calling the base method.** The base raises `ratedArenaBotCount` when it accepts, so refusing
  afterwards leaves the spot counted as taken until the next recount (`CheckBgQueue`, about every 35 seconds).
- **Use the team rating**, not the matchmaking rating: `mod-arena-bot-stats` sets bot strength by team rating. A new
  player team has team rating 0 but matchmaking rating 1500 (`Arena.ArenaStartMatchmakerRating`).
- **Threads:** bot AI can run on map update threads. Do not read the battleground queue from the action; collect the
  waiting teams on the world thread and give the action a protected copy.
- Clear the remembered team when it leaves the queue or its match starts.
- Decide what happens when several real teams wait in the same queue: accept a bot team that fits any of them.
  With `Arena.MaxRatingDifference = 0` the core may still pair it with another one.
- Add `"bg join"` to `REQUIRED_ACTIONS`, so a rename in mod-playerbots is reported at startup.

## Server settings it needs

- **More bot teams.** With only a few there is often no close one. Aim for 15-20 in 2v2
  (`Playerbots.RandomBotArenaTeam2v2Count`, also `3v3Count` and `5v5Count`).
- **Lower minimum rating.** New bot teams start at 1000 or more by default, so a player team near 0 would always wait
  for the full time. `Playerbots.RandomBotArenaTeamMinRating = 0` helps, for newly created teams only.

## Alternatives

| Option | Why not first choice |
| --- | --- |
| Core hook `OnPlayerCanJoinInArenaQueue` refusing the bot team | Too late: the bots have already grouped up and teleported, and the spot can count as taken for up to about 35 seconds |
| `mod-arena-bot-stats` scales bots by the real team's rating | Small and needs no matchmaking, but a 2000 rated bot team could be easy for a low rated player |
| Patching mod-playerbots | Has to be maintained through every update |

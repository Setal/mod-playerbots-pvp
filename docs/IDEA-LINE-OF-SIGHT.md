# Idea: bots walk until they can see an enemy

Status: **idea only, the fix is not implemented.** Parked on 29 Dec 2026. Only the log lines that show the problem
exist (rule name `SIGHT`). Other rule IDs, such as `TARGET-6`, are explained in [PLAN-DESIGN.md](PLAN-DESIGN.md).

## Problem

A ranged bot, most visibly a Mage, sometimes stands still because its target is behind something. It cannot cast, and
nothing makes it move. Plain playerbots do this too, noticed in the Ruins of Lordaeron.

## Causes

From reading the code in December 2026:

1. **Plain playerbots.** The trigger "enemy out of spell range" looks only at the distance. "arena tactics" does walk
   to a target out of sight, but runs only on "no possible targets".
2. **Our walk can end where it starts.** `PvpAttackPlannedTargetAction` calls upstream's `MoveToLOS`, which goes to the
   first point of the path that sees the target. The first point is the place where the bot already is. The check also
   adds the height of a character twice, so it looks over low walls that block the real line of sight.
3. **No walk without a target.** An enemy that nobody on the team has seen for 3 s cannot be the kill target
   (`TARGET-2`). If no other enemy is left, the plan is empty, our walk does not start, and cause 1 applies.

## What the log shows

15 matches on 29 Dec 2026, 76 failed or finished tries to walk into sight:

- **Cause 2 is confirmed.** In 33 tries the check wrongly said that the bot could see the target from where it stood.
  In 29 of them the bot did not walk at all, in the other 4 it walked 0.4 yd or less. It happened in Dalaran (21),
  Nagrand (9) and the Ruins of Lordaeron (3).
- Clearest case: match 14, Dalaran. Two Mages about 60 yd apart. One made 6 tries from exactly the same spot, which
  takes at least 10 s, and the other moved only a few yards in that time.
- 38 tries were in the Ring of Valor, nearly all while a team was still on its elevator. No fix is needed for those.
- Cause 3 was not seen. The log line "stands still" never appeared, but it has a gap: it needs a current target, and a
  bot that has never seen its enemy has none.

## Rules

- `SIGHT-1` Walk along the path to the target up to the first point that really sees it. Leave out the starting point,
  and use the same check as `IsWithinLOSInMap`, with the height added once.
- `SIGHT-2` For ranged bots the point must also be within spell range. If no point fits, walk on towards the target.
- `SIGHT-3` If the plan has no target, walk to where the last one was seen. If nobody is there, go to the centre, as
  "arena tactics" does.
- `SIGHT-4` Stop as soon as the target is in sight (exists already).
- `SIGHT-5` Healers do not run after enemies, and "stay" beats all of this (`HUMAN-7`, exists already).

Never use the position of an enemy the bot cannot detect, only the place where the team last saw it.

## What it needs

- An own walk in place of `MoveToLOS`. `SIGHT-1` alone is a small change in `PlayerbotsPvpTarget.cpp` and fixes the
  confirmed cause.
- For `SIGHT-3`: the team plan has to remember where each enemy was last seen. Today it keeps only the time.
- For the log: count a standstill also when the bot has no current target.
- Related: `POS-3` and `POS-7` in phase 7. The two should not send a bot in opposite directions.

## Until then

The `SIGHT` log lines stay, with `DecisionLog = 1`. A line with "sight check at the start says yes" is cause 2.

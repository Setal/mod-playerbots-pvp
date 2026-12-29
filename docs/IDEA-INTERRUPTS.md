# Idea: bots interrupt the casts that matter

Status: **idea only, nothing is implemented.** Taken out of phase 4 of [PLAN-DESIGN.md](PLAN-DESIGN.md) on
28 Dec 2026 to keep that phase small. Other rule IDs, such as `KILL-1`, are explained there.

## Problem

Bots already interrupt, so this is an improvement and not a missing feature. What playerbots does today, from reading
the code in December 2026:

- It checks only whether the enemy is casting something that can be interrupted, not what it casts. A filler spell can
  use up the interrupt that a big heal needs a moment later.
- Rogues, Mages, Shadow Priests, Fury and Protection Warriors also interrupt an enemy healer that is not their target.
  Arms Warriors do not.
- Bots do not agree on who interrupts, so two can use theirs on the same cast.

## Rules

- `KICK-1` Kick by value, not whenever something is being cast:

| Priority | Casts |
| --- | --- |
| Always | Heal on a target below 50%, crowd control aimed at our healer, Mana Burn |
| Usually | Other big heals, control on anyone, major nukes (Chaos Bolt, Lava Burst, Pyroblast) |
| Only if nothing better is likely | Filler such as Frostbolt, Shadow Bolt, Lightning Bolt |

- `KICK-2` One interrupter per cast. A second steps in only if the first fails.
- `KICK-3` **Reaction time.** Wait 300-700 ms, random per cast. If the cast is too
  short for that, the bot misses it, as a person would.
- `KICK-4` Interrupts that also hit non-casters (Silence, Strangulate) are kept for
  a kill chance, unless the cast is in the Always row.
- `KICK-5` After locking the healer's only healing school, treat the lock as a kill
  chance for its duration.
- `KICK-6` Later: our casters sometimes cancel early to bait a kick.

## What it needs

- **Phase 4a.** `KICK-2` can use the same look before casting (`PLAN-2`): is the enemy still casting?
- **Phase 6** for `KICK-4` and `KICK-5`, which read or cause a kill chance.
- Blocking upstream's interrupts in arenas (`FOLLOW-1`), one class at a time.
- Summary: interrupts per priority row. Today it only separates helpful spells from the rest.

Already there: the settings `PlayerbotsPvp.KickDelayMs.Min` and `.Max` for `KICK-3`. Nothing reads them yet.

## Until then

Upstream's interrupts stay as they are. Silence is both an interrupt and control, so phase 4 must not block it when
upstream uses it against a cast.

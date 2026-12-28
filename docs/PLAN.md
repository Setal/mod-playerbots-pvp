# mod-playerbots-pvp plan

## Goal

Better playerbot behaviour in arenas first, battlegrounds later. Everything is
done from this module, with no edits to mod-playerbots, so it can be updated
often without merge conflicts.

## Decisions

- **Separate module, no fork.** mod-playerbots changes often. A fork would
  mean constant merge conflicts.
- **Override by name.** Each class has its own AI context (e.g.
  `PriestAiObjectContext`), and their shared registries are public statics
  (`sharedStrategyContexts`, `sharedActionContexts`, `sharedTriggerContexts`,
  `sharedValueContexts`). `SharedNamedObjectContextList::Add()` overwrites
  existing names, so the last registration wins.
- **Register in `WorldScript::OnStartup`.** This runs after
  `AiObjectContext::BuildAllSharedContexts()` (called from the playerbots
  config init in `OnBeforeWorldInitialized`) and before random bots log in.
  Register once only: bots read these maps from map threads.
- **Register in all 10 class registries.** Every bot uses a class context.
  The base `AiObjectContext` registries are private and are not used by any bot.
- **Override built-in names that AiFactory adds** (`"arena"`, `"battleground"`,
  `"warsong"`, …). `AiFactory::AddDefault*Strategies` re-adds them every time
  `ResetStrategies()` runs, so overrides stay in place without re-applying.
- **Inherit, don't copy.** For example `class PvpArenaStrategy : public
  ArenaStrategy`, which calls the base `InitTriggers` and then adds its own
  triggers.
- **Give new triggers, actions and values a prefix** (`"pvp ..."`) so they
  never collide with upstream names.
- **Leave shared values alone.** For example, write a new `"pvp cc target"`
  rather than changing `CcTargetValue`.
- **Startup self-check.** Log a warning if a name the module overrides or
  depends on no longer exists in the registries. Upstream renames would
  otherwise break the module without any error.
- **Pin mod-playerbots.** Update it on purpose and test after each update.

## What playerbots does today (analysis)

How the engine registers, selects and runs strategies, and how targeting
works: see [PLAYERBOTS-ENGINE.md](PLAYERBOTS-ENGINE.md).

### Crowd control

- AiFactory only adds the class `"cc"` strategy for Mage, Warlock, Hunter,
  Balance druids and Cat druids (`Bot/Factory/AiFactory.cpp`, around
  lines 300-395). Rogue, Priest, Paladin, Shaman, Warrior and DK never get it,
  even though a Rogue `"cc"` strategy exists.
- Kidney Shot is part of the normal Rogue rotation (`GenericRogueStrategy`),
  not CC logic.
- CC target selection (`Ai/Base/Value/CcTargetValue.cpp`) was written for
  packs of mobs in PvE:
  - never the bot's current target
  - only targets at or above medium health
  - needs a group, and prefers targets far from the bot's tanks
- Enemy players are CC candidates in arenas and BGs (`AttackersValue.cpp`).
  In a BG there are usually several; in a small arena often only one or none
  besides the current target.

### Interrupts and silences

- Interrupts on the current target and on the enemy healer exist for most
  classes: Kick, Pummel, Counterspell, Wind Shear, Mind Freeze, Silence,
  Hammer of Justice, Shield Bash, Bash, Repentance.
- They only fire while the target is casting.
- There is no offensive use of stuns or silences (e.g. stun to set up a kill,
  CC chains).

### Arena movement

- The `"arena"` strategy (`BattlegroundStrategy.cpp`) has a single trigger:
  "no possible targets" → `arena tactics`.
- `ArenaTactics` (`BattleGroundTactics.cpp`, around line 5221):
  - moves to hard-coded center spots per map, by role
  - in combat, only fixes line of sight (moves onto the target)
  - no pillar use, no spreading out, no positioning around the healer
- `"enemy too close for spell"` → `flee` (`RangeTriggers.cpp`) only fires
  when the current target is close and *not* attacking the bot (it is for
  kiting a frozen or rooted mob). `flee` moves away from the current target,
  not from whoever is attacking the bot.
- Among healers, only Priests have that rule (`GenericPriestStrategy`).
  Shaman, Druid and Paladin healers have nothing.

## Roadmap

### Phase 0: skeleton (done)

- [x] Module layout, loader, config switch, `OnStartup` hook

### Phase 1: plumbing

- [ ] A helper that registers a context in all 10 class registries
- [ ] Startup self-check that the overridden built-in names exist
- [ ] Override `"arena"` with `PvpArenaStrategy : ArenaStrategy`, with no
      behaviour change yet; confirm in game that it is picked up and survives
      `ResetStrategies()`

### Phase 2: healer retreat in arenas

- [ ] Trigger `"pvp healer attacked in melee"`: the bot is a healer and an
      enemy player attacking it is within melee range. Must be cheap (O(1),
      cached values only).
- [ ] Action `"pvp healer retreat"`: move a short distance away from that
      attacker, preferring a direction toward allies. Keep it modest.
- [ ] Add both to `PvpArenaStrategy`, only for healer specs

### Phase 3: crowd control in arenas

- [ ] Value `"pvp cc target"`: prefer the enemy healer, otherwise an enemy
      that isn't the team's kill target
- [ ] Add CC to the arena setup for classes AiFactory leaves out
      (Rogue, Priest, Paladin, Shaman, …)
- [ ] Check in game that the existing interrupts on the enemy healer fire
      in arenas

### Phase 4: offensive stuns and silences

- [ ] Stun or silence the kill target when it is low on health
- [ ] Avoid overlapping CC from several bots on one target

### Later

- [ ] Battleground-specific behaviour
- [ ] Arena positioning: pillars, line of sight (large; map-specific)

## Risks

- Upstream renames of strategy or class names: caught by compile errors or
  the startup self-check.
- Upstream making the class registries private: the approach stops working.
  The fallback is a small hook in a fork, or a PR asking upstream for an
  extension hook.
- Overrides apply to every bot of a class, including alt bots. Use
  `sRandomPlayerbotMgr.IsRandomBot()` in triggers if that matters.
- Only works with static module builds.

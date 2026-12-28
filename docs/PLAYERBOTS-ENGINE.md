# How the mod-playerbots AI engine works

Reference notes for this module: how strategies, triggers, actions and values
are registered, selected and run, and how bots choose targets.

Written against mod-playerbots `63a27bf0` (2026-11-20). Paths are relative to
`modules/mod-playerbots/src/`. Line numbers drift; search for the names.

## 1. Registration: names map to factories

Everything is looked up by string name. There are four kinds of object:

| Kind | What it is | Key methods |
|---|---|---|
| Strategy | bundle of trigger→action rules, multipliers, default actions | `InitTriggers`, `InitMultipliers`, `getDefaultActions`, `getName` |
| Trigger | condition | `IsActive()` (via `Check()`), `checkInterval` |
| Action | does something | `isUseful()`, `isPossible()`, `Execute(Event)`, `GetTargetName()` |
| Value | cached data | `Calculate()`; read with `AI_VALUE(Type, "name")` |

Names may carry a qualifier: `"name::qualifier"`. Objects deriving from
`Qualified` receive it (e.g. `"enemy healer target::<spell>"`).

There are three layers, all in `Bot/Engine/NamedObjectContext.h`:

1. **`NamedObjectContext<T>`**: a group of `creators["arena"] = &StrategyContext::arena;`
   entries, each a static function returning `new ArenaStrategy(botAI)`.
   Examples: `StrategyContext` (`Ai/Base/StrategyContext.h`), `TriggerContext`,
   `ActionContext`, `ValueContext`, `PriestStrategyFactoryInternal`, …
2. **`SharedNamedObjectContextList<T>`**: one per class and kind, filled once at
   startup. `Add()` copies the creators into a flat `creators` map, so **the
   last name added wins**. It also keeps the list of contexts (for siblings).
3. **`NamedObjectContextList<T>`**: per bot. Looks up names in its class's
   shared map and **caches the created object per name** (`created`). Each bot
   has exactly one instance per strategy, trigger, action and value name.

### Building the registries

- `AiObjectContext::BuildAllSharedContexts()` (`Bot/Engine/AiObjectContext.cpp`)
  runs once (`std::call_once`). It builds the base lists, then calls
  `<Class>AiObjectContext::BuildSharedContexts()` for all 10 classes.
- Each class builder first calls the base builders
  (`AiObjectContext::BuildSharedStrategyContexts` etc., in
  `Bot/Engine/BuildShared*Contexts.cpp`), then adds its own contexts on top.
  Example: `Ai/Class/Priest/PriestAiObjectContext.cpp`.
- Class lists are `public static` members
  (`PriestAiObjectContext::sharedStrategyContexts`, …). The base
  `AiObjectContext` statics are `private` and no bot uses them.
- `AiFactory::createAiObjectContext` (`Bot/Factory/AiFactory.cpp`) creates the
  class context for a bot; its constructor binds the per-bot lists to that
  class's static lists.

## 2. How strategies get onto a bot

### Engines

Each bot has four engines (`PlayerbotAI` constructor, `Bot/PlayerbotAI.cpp`):
`BOT_STATE_COMBAT`, `BOT_STATE_NON_COMBAT`, `BOT_STATE_DEAD`,
`BOT_STATE_REACTION`. Each holds its own set of active strategies.

`PlayerbotAI::DoNextAction` swaps `currentEngine`:
- not alive → `DEAD`
- alive again (and not rooted) → `NON_COMBAT`
- in combat → `COMBAT` (`ChangeEngine`)

Only the current engine runs each tick, plus the reaction engine
(`reactionEngine->Update` in `UpdateAI`).

### Default strategies (AiFactory)

`Bot/Factory/AiFactory.cpp`:

- `AddDefaultCombatStrategies`: by class and spec (`"shadow"`, `"holy"`,
  `"cc"`, `"dps assist"`, …), then config `RandomBotCombatStrategies` /
  `CombatStrategies`, then the battleground switch:
  - BG: `"warsong"`, `"arathi"`, `"alterac"`, `"eye"`, `"isle"`
  - arena: `addStrategy("arena")` plus `"boost"`, `"racials"`, `"chat"`,
    `"default"`, `"aoe"`, `"cast time"`, `"dps assist"`
- `AddDefaultNonCombatStrategies`: `"nc"`, `"food"`, `"pvp"`, `"follow"`, …,
  then config, then the BG switch: `"battleground"` (non-arena BGs) or the
  map strategy, or `"arena"` (and removes `"mount"`).
- **`"arena"` is in both the combat and the non-combat engine.**
- `AddDefaultDeadStrategies`, `AddDefaultReactionStrategies`.

### ResetStrategies

`PlayerbotAI::ResetStrategies()` clears every engine, runs all
`AddDefault*Strategies` again, applies instance strategies, then `Init()`s
every engine. Called from: BG join / accept (`BattleGroundJoinAction.cpp`,
`AcceptBattlegroundInvitationAction.cpp`), `ArenaTactics`
(`BattleGroundTactics.cpp`), talent changes, master changes, duels, group
invites. Since names are looked up again each time, a registry override
survives a reset.

### Changing strategies at runtime

`Engine::ChangeStrategy("+a,-b,~c,?")`: add, remove, toggle, list. This is what
the `co …` / `nc …` chat commands use.

### Engine::addStrategy details

- Gets the strategy object by registry name, then stores it in
  `strategies[strategy->getName()]`: **keyed by `getName()`, not by the
  registry name.** An override must keep the same `getName()`.
- **Siblings:** contexts built with `supportsSiblings = true`
  (`MovementStrategyContext`, `AssistStrategyContext`, `QuestStrategyContext`)
  make their strategies mutually exclusive. Adding `"dps assist"` removes
  `"tank assist"`.

## 3. The engine tick

### Init

`Engine::Init()` (`Bot/Engine/Engine.cpp`) resets, then for every active
strategy calls `InitMultipliers(multipliers)` and `InitTriggers(triggers)` and
merges its `actionNodeFactories`. The result is a flat list of

```cpp
new TriggerNode("trigger name", { NextAction("action name", relevance), ... })
```

Example, the whole of `ArenaStrategy` (`Ai/Base/Strategy/BattlegroundStrategy.cpp`):

```cpp
triggers.push_back(new TriggerNode("no possible targets", { NextAction("arena tactics", ACTION_BG) }));
```

### DoNextAction

`Engine::DoNextAction`:

1. **`ProcessTriggers`**: resolve each node's trigger by name (cached on the
   node) and `Check()` it.
   - Respects `checkInterval`: `1` = every tick, `< 100` = seconds, otherwise
     milliseconds (`Trigger` constructor).
   - A trigger object is checked at most once per tick, even if several
     strategies use it.
   - In minimal mode, nodes whose first handler has relevance < 100 are skipped.
   - Every handler of a trigger that fired is pushed onto the priority queue.
2. **`PushDefaultActions`**: each strategy's `getDefaultActions()` (rotation
   fillers) are pushed.
3. **Pop by highest relevance**, for each action:
   - `isUseful()` false → skip.
   - Multiply relevance by every multiplier (`Multiplier::GetValue(action)`);
     0 blocks the action.
   - `isPossible()` false → push alternatives.
   - Push prerequisites and retry the action after them.
   - `Execute()`: success → push continuers, **stop (one action per tick)**;
     failure → push alternatives.
   - Prerequisites, alternatives and continuers come from `ActionNode` chains
     defined in the strategy's `actionNodeFactories`.

### Relevance scale

From `Bot/Engine/Strategy/Strategy.h`:

| Constant | Value |
|---|---|
| `ACTION_IDLE` | 0 |
| `ACTION_BG` | 1 |
| `ACTION_DEFAULT` | 5 |
| `ACTION_NORMAL`, `ACTION_LIGHT_HEAL` | 10 |
| `ACTION_HIGH`, `ACTION_MEDIUM_HEAL` | 20 |
| `ACTION_MOVE`, `ACTION_CRITICAL_HEAL` | 30 |
| `ACTION_INTERRUPT` | 40 |
| `ACTION_DISPEL` | 50 |
| `ACTION_RAID` | 60 |
| `ACTION_EMERGENCY` | 90 |
| `ACTION_PASSTHROUGH` | 100 |

Reference points: `"enemy player near"` → `attack enemy player` 55,
`"not dps target active"` → `dps assist` 50, `drop target` 99.

### Values

`CalculatedValue<T>` (`Bot/Engine/Value/Value.h`) caches `Calculate()` for its
`checkInterval` (same unit rule as triggers). `ManualSetValue` is only changed
by `Set()`.

## 4. Targeting

### Current target

`"current target"` (`CurrentTargetValue`) is a `UnitManualSetValue`. Nothing
recalculates it; `AttackAction::Attack()` (`Ai/Base/Actions/AttackAction.cpp`)
sets it, along with `bot->SetSelection` and `"old target"`. It is cleared on
death and when the non-combat engine runs while in combat.

Action targets come from `GetTargetName()`:
- `CastSpellAction`: `"current target"` (default)
- heals on others: `"party member to heal"`
- self buffs and self heals: `"self target"`

### Choosing a target: trigger → action → value

| Strategy | Trigger | Action (relevance) | Value |
|---|---|---|---|
| `"pvp"` (`AttackEnemyPlayersStrategy`, non-combat) | `enemy player near` (value not null) | `attack enemy player` (55) | `"enemy player target"` |
| `"dps assist"` | `not dps target active` | `dps assist` (50) | `"dps target"` |
| `"tank assist"` | similar | `tank assist` | `"tank target"` |

`not dps target active` (`Ai/Base/Trigger/GenericTriggers.cpp`): false if the
current target is alive and equals `"enemy player target"`; otherwise true when
`"dps target"` exists and differs from the current target.

Actions are in `Ai/Base/Actions/ChooseTargetActions.*`; both derive from
`AttackAction`, whose `Execute` calls `Attack(GetTarget())`.

### Values involved

- **`"attackers"`** (`Ai/Base/Value/AttackersValue.cpp`, 1 s): the candidate
  list. Includes units attacking the bot or its group (threat based),
  `"prioritized targets"`, the skull marker, the duel opponent, and **in a
  BG every valid enemy player from `"possible targets"`** (anywhere in an arena,
  within 40 yd in a BG), because players are never on threat lists.
- **`"dps target"`** (`Ai/Base/Value/DpsTargetValue.cpp`), in order:
  1. RTI marker (unless excluded)
  2. high priority: skull or `"prioritized targets"` (`FindTargetStrategy::IsHighPriority`)
  3. a "smart" strategy over `attackers`. With more than 3 group members
     nearby, casters use `CasterFindTargetSmartStrategy` and combo classes
     `ComboFindTargetSmartStrategy` (both prefer a 5–30 s time to kill);
     otherwise `GeneralFindTargetSmartStrategy` (lowest HP in range, else
     closest).
  - Strategies can exclude targets with `AppendTargetExclusions` /
    `HasTargetExclusions` (`TargetValueExclusionType`).
- **`"enemy player target"`** (`Ai/Base/Value/EnemyPlayerValue.cpp`, 1 s), in
  order:
  1. an enemy flag carrier; else the nearest player the bot is in PvP combat with
  2. the nearest visible enemy from `"nearest enemy players"` within aggro
     range (40 yd in a BG; 20 yd if the enemy has more HP than the bot), in
     LOS and within 30 yd of height
  3. a player attacking a group member within 30 yd
  - **Skips the bot's current victim on purpose**: it means "another enemy
    player". `not dps target active` relies on this.
- **`"enemy healer target"`** (`Ai/Base/Value/EnemyHealerTargetValue.cpp`):
  any attacker other than the current target, in spell range, casting an
  interruptible *positive* spell. It does not detect healers by role.
- **`"possible targets"`** / `"no possible targets"`: when empty in an arena,
  `arena tactics` runs (move to the map centre by role).

**Every bot picks its own target.** There is no team-wide kill target beyond
group markers (RTI, skull) and `"prioritized targets"`.

## 5. Notes for this module

- Overriding by name works: `SharedNamedObjectContextList::Add()` overwrites,
  class lists are public statics, `OnStartup` runs after
  `BuildAllSharedContexts`, and `ResetStrategies` looks names up again.
- Keep `getName()` of an overriding strategy equal to the original
  (`"arena"`), or `removeStrategy` / `HasStrategy` break.
- Per-bot objects are cached in `created`: bots logged in before a
  registration keep the old objects until they relog.
- `"arena"` runs in both the combat and the non-combat engine; triggers added
  to it fire in both unless they check combat state.
- Cheap triggers: read cached values (`AI_VALUE("attackers")`) or
  `bot->getAttackers()`; set a `checkInterval` for anything heavier.

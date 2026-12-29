# mod-playerbots-pvp plan

Behaviour first: sections 2-9 say what bots should do, section 10 the build order,
section 11 how it connects to playerbots. Where this file and `PLAN.md` disagree, this
file wins.

Rules have IDs (`CC-3`, `HEAL-2`) for commits, logs and tests. Every number is a
starting value to tune, not a measured one.

## 1. Goal

A bot arena team should look like it is playing arena: it attacks one target
together, controls another, protects its healer, and saves cooldowns for moments
that matter. Bots are mainly **opponents** of human players, but must also work as
teammates. **2v2 is the first target.** 3v3 and 5v5 use the same rules and are allowed
to play worse for now. Battlegrounds come later. Everything is done from this
module, with no edits to mod-playerbots.

**Scope:** rated and skirmish arenas behave the same. Numbers are tuned for level 80
only; lower levels must run without errors but are not tuned. Bots play with whatever
spec and gear they have: the module never changes specs, gear or trinkets.

**Good enough looks like this**

1. Damage dealers are on the same target most of the time, and switches have a reason.
2. Bots almost never break their own team's crowd control.
3. A trained healer survives noticeably longer than today, and teammates help.
4. Crowd control lands on the right enemy, one effect after another, not stacked.
5. Losing to the bots feels fair: no instant kicks, no knowledge a player lacks.

**Not goals:** perfect play, gladiator-level comps, scripted comp-specific openers,
changes to PvE behaviour, difficulty profiles, tuning for 3v3 and 5v5,
team modes (a team-wide state such as attacking, defending or resetting).

### 1.1 Performance comes first

The server may run thousands of bots. If a rule cannot be made cheap, simplify or
drop the rule. A slightly dumber bot is better than a slower server.

- `PERF-1` **No cost outside arenas.** All per-bot work hangs off the `"arena"` strategy,
  which only bots in an arena have. No per-bot polling elsewhere, and no global spell,
  aura, damage or unit hooks, not even for statistics. Battleground start, end and
  destroy hooks are fine: they run once per match.
- `PERF-2` **Think once per team, not once per bot.** Scores, healer detection and
  control state go into the team plan. Bots only read the result.
- `PERF-3` **Compute on demand.** The first bot that needs an expired plan refreshes it,
  at most every 500 ms per team. No timers, no background work.
- `PERF-4` **Cheap checks first.** Order every rule: flag or cooldown, then distance,
  then auras, then line of sight, then pathfinding. Stop at the first "no".
- `PERF-5` **Ration the expensive calls.** Line of sight: only for the chosen target or
  spot, reused for 500 ms. Pathfinding: only when a move is already decided, at most
  one per bot every 2 s. Never scan the area: an arena has a short, known player list.
- `PERF-6` **React to state, don't search for it.** Most rules start from one question
  ("am I being hit in melee?"), and the rest runs only if the answer is yes.
- `PERF-7` **No allocation or text on hot paths.** Small fixed-size team data, spell IDs
  resolved once, no string building. The decision log costs one flag check when off.
- `PERF-8` **Degrade under load.** When the server's update time is high, refresh plans
  every 1-2 s and skip sight-blocker searches. Survival rules keep working.
- `PERF-9` **Budget.** Outside arenas: no measurable change. In arenas: at most 15% more
  AI time per bot than upstream, for the whole module. A phase over budget is not done.

## 2. How a bot decides

Today each bot decides alone. The main change is a small shared team plan, which
each bot then follows as far as its own situation allows.

### 2.1 Team plan

One per team per match, refreshed on demand (`PERF-3`). It is a few IDs, flags and
timestamps. It says what the team wants, never which bot does it (`PLAN-2`).

| Field | Meaning |
| --- | --- |
| Kill target | The enemy everyone damages |
| CC target | The enemy to keep out of the fight, never the kill target (`CC-6` may still stun or slow the kill target) |
| Ally in danger | Yes/no: an ally is below 35%, or below 60% with our healer controlled |
| Kill chance | Yes/no: see `KILL-1` |

- `PLAN-1` The two yes/no fields are plain facts, recalculated at each refresh. They have
  no memory, no transitions, and can both be true. Each bot reads them in its own rules;
  the team never switches into a different way of playing.
- `PLAN-2` **Look before casting.** Nobody books work. A bot about to use control first
  looks whether a teammate, human or bot, is already casting control on that enemy, or
  has just controlled it, and then waits. This is enough because the bots of a match
  think one after another in one thread: a cast is visible to teammates once it starts,
  and most instant control lands at once. A spell still in flight can be missed; that rare
  overlap is accepted.
- `PLAN-3` With no valid plan, a bot falls back to normal upstream behaviour.

### 2.2 Making bots follow the plan

Storing the plan is easy. The upstream rotation doesn't know it exists and will still
kick, stun, use cooldowns and switch targets by its own rules. This is most of the work.

- `FOLLOW-1` For each action the plan controls, block the upstream version in arenas and
  offer our own. Three groups: target switches, control, big cooldowns. Interrupts
  stay with upstream (section 5).
- `FOLLOW-2` Go one class at a time, in the order Rogue, Mage, Priest, Warrior, then the
  rest (phase 4d for their main control, phase 8 for everything else). A class not done yet follows only the kill target and `CC-1`, and keeps upstream
  behaviour for the rest.
- `FOLLOW-3` Never block healing, personal defensives, normal damage spells, or any
  action that comes from a human command.

### 2.3 Priority when rules disagree

1. Break control on self, if justified (section 6)
2. Prevent a death: own defensive, then an ally's
3. Interrupt, by upstream rules (section 5)
4. Control the CC target, if it needs it and nobody else is doing it (`PLAN-2`)
5. Answer a peel request (before 4 when an ally is in danger)
6. Fix position, if currently useless (out of range or line of sight)
7. Burst and stuns on a kill chance
8. Normal rotation or healing

A healer moves "heal an ally below 40%" up to second place.

### 2.4 Human teammates

**Human orders beat the team plan.** Orders work as in standard playerbots; the module
must not weaken them. The kill target is the first of these that applies:

1. Enemy marked with the **skull** icon
2. Enemy given with the **`attack`** command, for bots you are master of
3. The human's own target, once held for 1.5 s
4. The bots' own choice (section 3)

- `HUMAN-1` Skull above `attack` is the upstream order, kept on purpose. A bot whose
  `rti` setting names another icon follows that icon instead.
- `HUMAN-2` Orders (1 and 2) skip scoring, stickiness and the hold time: `TARGET-3` to
  `TARGET-5` don't apply. Bots switch on their next think, with no reaction delay.
- `HUMAN-3` An order lasts until the target dies, the human gives a new one, or upstream
  clears it (`follow` clears an `attack` order). If the target is briefly out of sight or immune, bots use the next line of
  the list and return to the order when it is possible again.
- `HUMAN-4` **An order also overrides `CC-1`.** If the human orders an attack on a
  controlled enemy, bots attack it and break the control. Lines 3 and 4 never do. Upstream drops polymorphed
  and feared targets, so this needs an exception of our own.
- `HUMAN-5` The **moon** icon sets the CC target the same way. Without it, in 2v2, bots
  control the enemy that is not the kill target. One enemy with both icons: skull wins.
- `HUMAN-6` Orders choose the target only. Healing, defensives, peeling and interrupts
  carry on, so an ordered bot still helps its healer. A healer keeps healing first.
- `HUMAN-7` Other commands, such as `follow`, `stay` and `flee`, also beat module
  movement rules.
- `HUMAN-8` **Bots never place or move raid icons.** An icon therefore always means a
  human order.
- `HUMAN-9` Bots never count on a human to do something. They look at what the human is
  casting and fill in around it.
- `HUMAN-10` Only orders from the bot's own side count, through upstream's own
  permission checks. So `attack` works only for bots you are master of. For other
  teammate bots, the skull icon is the way to give orders.
- `HUMAN-11` With several humans on the team, line 3 uses the bot's master, then the
  group leader if human. Other humans' targets are ignored; they can use the skull.

### 2.5 2v2 specifics

With two enemies the plan is a single choice: **kill A and control B, or the reverse.**
Score both options and take the better one. This is also very cheap.

- `DUO-1` **Against healer + damage dealer:** by default kill the damage dealer and
  control the healer. Kill the healer instead when it is below 50% health, low on
  mana, or in our melee's reach with its medallion seen used.
- `DUO-2` **Against two damage dealers:** kill the one with weaker defences and control
  the more dangerous one. An ally counts as in danger earlier, at 50% instead of 35%.
- `DUO-3` **Our team has no healer:** nobody can undo damage, so use control early
  to buy time, and treat 50% instead of 40% as a kill chance.
- `DUO-4` The partner answers every peel request; there is nobody else. If the partner
  is controlled, the healer goes straight to its own tools.
- `DUO-5` All control goes on one enemy, so diminishing returns run out fast. Alternate
  types, and leave a gap rather than cast at quarter duration.
- `DUO-6` **2 against 1:** start no new breakable control. Finish it.
- `DUO-7` **1 against 2:** go for the enemy closest to death if below 35%. Otherwise
  survive with defensives and pillars until `POS-7` forces a fight.

## 3. Kill target

- `TARGET-1` One kill target for the whole team, never chosen per bot. This section is
  the bots' own choice; human orders come first (2.4).
- `TARGET-2` Not eligible: enemies in control that breaks on damage, immune
  enemies, and enemies nobody could reach or see for 3 s.
- `TARGET-3` Score the rest:

| Raises the score | Lowers the score |
| --- | --- |
| Low health **percent** (not absolute health) | Strong defensive active |
| Its healer is controlled or out of sight | Tank spec, or high armour against a melee team |
| Its medallion was seen used recently | Far away, or standing at its own pillar |
| Is a healer, and our melee can reach it | Is a healer that keeps escaping |
| Cloth, or no defensive left as far as seen | Most of our team would have to move |

- `TARGET-4` **Stickiness.** Keep the target at least 4 s, then switch only for a
  clearly better one (about 25% higher score). Switch at once if the current
  target becomes ineligible.
- `TARGET-5` Below 25% health, stay on it unless it becomes ineligible.
- `TARGET-6` A bot that cannot reach the kill target for 3 s may hit the nearest
  eligible enemy meanwhile, without changing the team's target.
- `TARGET-7` Pets follow the same rules, including not hitting controlled enemies.
- `TARGET-8` Ignore totems and pets, except cheap instant kills on Tremor,
  Grounding and Cleansing Totem.

## 4. Crowd control

### 4.1 First, stop breaking it

- `CC-1` No bot attacks, puts a DoT on, or sends a pet at an enemy in control that
  breaks on damage (Polymorph, Sap, Gouge, Blind, Repentance, Freezing Trap,
  Wyvern Sting, Hex, Seduction).
- `CC-2` No area damage that would reach such an enemy. Use single-target spells.
  Explosive Trap never: it stays on the ground and can break control that comes later.
- `CC-3` Fear tolerates some damage: don't target a feared CC target, but stray
  damage is acceptable.
- `CC-4` **Exception.** If the controlled enemy is the only one left alive, use the
  time to heal, drink and regroup, then open on it together before it expires.

### 4.2 Who gets controlled

- `CC-5` Default is the enemy healer. If the healer is the kill target, control the
  enemy doing most damage to us.
- `CC-6` With an ally in danger, control whoever is attacking that ally. If that is the
  kill target, use only control that does not break on damage: stuns, roots, slows and
  disarms. Never Polymorph, Fear or similar on it, so the team can keep its target. One
  exception: a Priest who is the ally in danger may use Psychic Scream on it.
- `CC-7` In 2v2 the second enemy is always the CC target. In 3v3 and 5v5 there is
  still only one CC target for now; the other enemies are left alone.

### 4.3 Diminishing returns

Repeated control of one type lasts 100%, 50%, 25%, then fails. It resets 15 s after
the last effect ends. Types matter more than spells, so bots choose by type.

| Type | Main members |
| --- | --- |
| Disorient | Polymorph, Sap, Gouge, Repentance, Freezing Arrow, Wyvern Sting, Hungering Cold |
| Fear | Fear, Psychic Scream, Howl of Terror, Intimidating Shout, **Blind**, Seduction, Turn Evil |
| Controlled stun | Kidney Shot, Hammer of Justice, Bash, Maim, Deep Freeze, Shockwave, Intercept, Shadowfury, Gnaw |
| Opening stun | Cheap Shot, Pounce |
| Horror | Death Coil, Psychic Horror |
| Silence | Silence, Strangulate, Silencing Shot, Spell Lock |
| Controlled root | Frost Nova, Entangling Roots, Nature's Grasp |
| Each on its own | Cyclone, Scatter Shot, Dragon's Breath, Charge, Disarm, Mind Control |

Useful results: Cheap Shot into Kidney Shot gets full length on both. Polymorph and
Sap share, so don't chain them. Blind shares with Fear, not with Sap.
In code, ask the core for the type; don't copy this table. Check Hex and Freezing
Trap in game, since their type comes from spell data.

- `CC-8` Full duration: use freely. Half: only on a kill chance or to save an ally.
  Quarter: only to stop a cast that would decide the fight. Immune: never.
- `CC-9` Control with a cast time counts at the moment it lands, not when it starts.

### 4.4 Casting it

- `CC-10` Before casting: target not already controlled, DR acceptable, target not
  immune or reflecting, in range and sight, none of our DoTs ticking (for control
  that breaks on damage), and no teammate is on it already (`PLAN-2`).
- `CC-11` Chain: the next control lands within the last 0.5-1 s of the current one,
  with a different type.
- `CC-12` If a cast control was interrupted or its target left sight, don't retry for
  3 s. Each bot remembers only its own failures, so a teammate can step in at once.
- `CC-13` Pick the cheapest tool that does the job. Save instant control for a
  kill chance or an ally in danger; otherwise use control with a cast time. So that a
  teammate's cast-time control goes first, a bot with only instant control waits until the
  CC target has been free for about 1 s. With an ally in danger it does not wait.

## 5. Interrupts

Not part of this plan since 28 Dec 2026. Playerbots already interrupts to some degree, so the
`KICK` rules moved to [IDEA-INTERRUPTS.md](IDEA-INTERRUPTS.md).

## 6. Breaking control on ourselves

The PvP medallion and Every Man for Himself are the strongest cooldowns bots have. Most
random bots have no medallion (11.2, finding 7), so for them these rules mainly cover
racials and class tools. The medallion rules matter for bots that do have one, and
`BREAK-7` matters against human players.

- `BREAK-1` The medallion is **never** used as a damage or "boost" trinket.
- `BREAK-2` Use it when at least one is true:
  - An ally or the bot would probably die before the control ends.
  - The bot is a healer, more than 3 s remain, and an ally is below 50%.
  - The bot is a damage dealer, the kill target is below 25%, more than 3 s remain.
- `BREAK-3` Never for roots or snares alone, for anything with under 2 s left, or if
  a teammate can dispel it now. A root on melee during a kill chance is the exception.
- `BREAK-4` If another full-length control is clearly on its way, wait for that one.
- `BREAK-5` React after 300-800 ms, not instantly.
- `BREAK-6` Prefer class tools first when usable: Ice Block, Divine Shield, Cloak of
  Shadows, Berserker Rage, Will of the Forsaken, druid shapeshift for roots.
- `BREAK-7` Remember enemy medallion and Every Man use, but only when a bot on the team
  could see that enemy. There is no spell hook (`PERF-1`), so check at each plan refresh
  whether the cooldown has started since the last one. Uses made out of sight stay
  unknown, and some may be missed; that is accepted.
- `BREAK-8` Block control before it lands. When an enemy casts magic control on a Death Knight, it
  answers with Anti-Magic Shell after the reaction time of `BREAK-5`. Not for damage, and not for
  control that would last a quarter or less.

**Dispels**
- `DISPEL-1` Friendly order: control on the healer, control on a damage dealer during
  a kill chance, roots on melee, then dangerous DoTs.
- `DISPEL-2` Don't dispel Unstable Affliction from an ally unless the dispeller can
  afford the silence.
- `DISPEL-3` Enemy order: Hand of Protection / Freedom, Innervate, Heroism, shields,
  then HoTs. Only when no ally is in danger.

## 7. Healer survival and peeling

### 7.1 Why "run away from melee" alone is not enough

Plain retreat can make a healer worse. Melee have slows and gap closers, so they
stay in range, while the moving healer cannot cast. Moving helps only with a head
start, or when it ends behind something. So movement is one rung on a ladder.

### 7.2 When a healer is "trained"

- `HEAL-1` An enemy player has been attacking the healer from melee range for 1 s, or
  the healer lost 30% health within 3 s from any source.

### 7.3 The ladder

Take the first step that applies, then look again about a second later:

1. **Stay alive now.** Below 35%: major defensive. Below 60%: instant heal or shield.
2. **Ask for a peel** (7.4). Always, alongside the other steps.
3. **Create space.** Use own control if DR allows: Psychic Scream, Bash, Cyclone,
   Hammer of Justice, Earthbind.
4. **Then move,** only with a head start: the attacker is stunned, feared, rooted or
   slowed more than we are, or a sight-blocker is within 10 yd.
5. **Otherwise stand and heal** with instants and short casts.

- `HEAL-2` Never move when an ally or the healer is below 40% and a heal can be cast.
- `HEAL-3` A retreat is 8-15 yd, ends within 30 yd and in sight of the ally who most
  needs healing, and heads toward allies. Never into a corner.
- `HEAL-4` At most one retreat every 4 s, so the healer doesn't jitter.
- `HEAL-5` Move away from the **attacker**, not from the healer's current target.
- `HEAL-6` While nobody is below 80%, the healer may use control or damage, but keeps
  enough mana and stays in sight of allies.

### 7.4 Peeling

- `PEEL-1` One helper per request: the nearest bot with a ready slow, root, stun,
  disarm or protective spell. Send a second only if the healer drops below 35%.
- `PEEL-2` Spend one or two globals, then return to the kill target. Don't chase.
- `PEEL-3` Cheapest tool first: slow, root or disarm, then stun, then a big cooldown
  such as Hand of Protection.
- `PEEL-4` During a kill chance, don't peel unless the ally is below 35%.
- `PEEL-5` The same system protects any ally under focus; healers get priority.

## 8. Kill chances and cooldowns

- `KILL-1` There is a kill chance when the kill target is reachable, not immune, and any
  of these is true:
  - it is below 40%, or
  - its healer is controlled for 3 s or more, or
  - its medallion was seen used and a full-duration stun is ready.
- `KILL-2` Order: control the healer first, then stun the target, then burst inside
  the stun. Don't stun into nothing.
- `KILL-3` Start offensive cooldowns only on a kill chance. If none came for 60 s, use
  them anyway. Never start a second one for a target that is no longer a kill chance.
- `KILL-4` If the kill target is below 20%, finish it even with an ally in danger, unless
  that ally is also below 20%.
- `KILL-5` If the target uses a full immunity, swap for its duration, then return.
- `KILL-6` Don't stack stuns: the second waits until the first has under 0.5 s left.
- `KILL-7` Spend personal defensives one at a time, never two for the same danger.

## 9. Movement, stealth and classes

### 9.1 Position

- `POS-1` Everyone stays within 35 yd and in sight of their own healer, except for a
  finishing move or a short LoS break.
- `POS-2` Ranged and healers keep 8 yd apart from allies, against area control.
- `POS-3` Damage dealers don't follow a target behind its pillar if that loses their
  own healer for more than 3 s. Swap instead (`TARGET-6`).
- `POS-4` When facing a dangerous cast with no interrupt ready, step out of sight if a
  blocker is within 5 yd.
- `POS-5` Find sight-blockers by testing a few points around the bot. That works on
  every map. Hand-placed pillar points are a later addition for maps that need them.
- `POS-6` Moving-pillar and special maps (Ring of Valor, Dalaran Sewers) get the
  simple version only: stay near the healer.

- `POS-7` **Anti-stall.** With no meaningful damage by either side for 45 s, ignore
  retreat and pillar rules for 30 s and attack. Otherwise two bot teams can hide forever.

### 9.2 Opening and stealth

- `OPEN-1` Finish buffs before the gates open. Healers start with full mana.
- `OPEN-2` The group waits 10 yd short of the centre while a stealth ally sets up, at
  most 15 s, or until combat starts.
- `OPEN-3` Rogue or cat opens on the kill target. If Sap is possible, first Sap the
  enemy healer.
- `OPEN-4` Against unseen stealth enemies: stay grouped, protect the healer, use
  cheap area reveals. Never react to an enemy the bot cannot detect.

### 9.3 Class roles

"Missing" means playerbots has no action for the spell. "Unused" means the action
exists but no strategy triggers it.

| Class | Control | Peel / protect | Upstream gaps to fill |
| --- | --- | --- | --- |
| Rogue | Sap, Blind, Cheap + Kidney Shot | Blind, Dismantle | Blind, Gouge, Dismantle unused; Shadowstep missing |
| Mage | Polymorph, Deep Freeze | Frost Nova, slows | Mostly present; needs target and DR rules |
| Warlock | Fear, Death Coil | Fear the attacker | Fear needs a raid icon; Howl of Terror, Seduction missing |
| Priest | Psychic Scream, Silence | Pain Suppression, Fear Ward | Psychic Scream unused; Psychic Horror missing; Fear Ward only on tank |
| Druid | Cyclone, Roots, Bash, Maim | Roots, Cyclone, Nature's Grasp | Resto has no `"cc"` setup |
| Paladin | Hammer of Justice, Repentance | Protection, Freedom, Sacrifice | `"cc"` is only Turn Undead; Hand of Sacrifice missing |
| Shaman | Hex, Wind Shear | Earthbind, Grounding, Tremor | Hex missing; totems are not reactive |
| Hunter | Freezing Trap / Arrow, Scatter Shot | Traps, Concussive Shot, Master's Call | Scatter Shot, Freezing Arrow, Master's Call missing |
| Warrior | Intercept, Shockwave, Fear | Hamstring, Disarm, Intervene | Arms has no healer interrupt; Disarm is tank only; Intervene missing |
| Death Knight | Strangulate, Gnaw | Chains of Ice, Death Grip | Chains unused as a peel; Gnaw missing |

Do the first four classes completely before anything class-specific for the others:
Rogue, Mage, Priest, Warrior. The one exception is their main control, which the others got in phase 4d.
The first four cover stealth, cast control, healer and plain melee, and combine into many sensible 2v2 teams. Test teams are random, so expect many
matches with unfinished classes and judge the finished ones.

### 9.4 Fairness

- `FAIR-1` Bots use only what a player could know: visible auras, casts and positions,
  and cooldowns they saw being used. No reading enemy cooldowns or stealth.
- Reaction delays are fixed ranges (`BREAK-5`), the same for all bots.

## 10. Roadmap

Change from the old plan: healer retreat moves from phase 2 to phase 5. It relies on
teammates peeling, and new control is wasted while bots still break it. Phase 2 is
now a set of small fixes with visible effect.

Phases 4 and 5 were swapped on 28 Dec 2026: coordinated control now comes before healer
survival. It needs only phases 2 and 3, peeling can reuse its checks, and
more control makes the `BREAK` rules easier to test. Until phase 5 only `CC-6` helps a
healer under attack, so `CC-13` (save instant control for an ally in danger) belongs in
phase 4b, together with the first instant control.

**You decide when a phase is done**, by playing and watching 2v2 matches. "Look for" says
what to watch; the counters in section 12 are only a sanity check. Every phase must also
pass `PERF-9`, and 3v3 and 5v5 only need to run without errors or stuck bots.

### Phase 0: skeleton (done)

### Phase 1: plumbing and visibility
Built and running since 28 Dec 2026. A box is ticked once it was seen working in game.
- [x] Helper that registers a context in all 10 class registries
- [x] Startup self-check for every built-in name used
- [x] Override `"arena"` with no behaviour change; confirm it survives `ResetStrategies()`
- [x] Decision log (off by default): bot, rule ID, target, reason
- [ ] **Test switch: apply the module to one arena side only.** Without it there is no
      way to tell whether a change helped
- [ ] **Performance baseline** of unmodified playerbots, in and out of arenas (section 12)
      Not started: it needs a running server
- [x] Match summary line: winner, duration, line-ups, and the counters in section 12
- [ ] Config options for tuning, reloadable at runtime (11.5)
- Look for: bot matches run unattended and produce summaries, one side old and one side
  new, and both sides still play the same

### Phase 2: stop hurting ourselves
Built and running since 28 Dec 2026. In the first 28 matches `CC-1`, `CC-2` and `CC-8` were seen
working; `CC-3`, `CC-4` and the `BREAK` rules were not seen yet. Tick a box once all its rules were.
- [ ] `CC-1` to `CC-4`: leave controlled enemies alone, including pets and area spells.
      Covers both target paths (11.2, findings 1 and 16)
- [ ] `CC-8`: no control into immunity or quarter duration
- [ ] `BREAK-1`, `BREAK-2`, `BREAK-3`, `BREAK-5`: racials and medallion. Last in this
      phase, since few bots have a medallion
- How far the first version goes:
  - `CC-3`: a feared enemy is not picked as a new target while another one is a good choice. A
    kill target that gets feared stays the target.
  - `CC-4`: the team waits while anyone is below 90% health or 70% mana, and opens at the
    latest 1.5 s before the control ends. Regrouping is not done.
  - `CC-8`: blocks immunity and quarter duration. Half duration is limited only for the control
    that the module casts itself (phase 4b). Traps and Hungering Cold are not checked. Arcane Torrent is
    always allowed, since it also gives power back.
  - Damage over time that was already ticking, and Searing Totem, still break control.
  - `BREAK-2`: "would probably die" means below `AllyInDangerHealthPct` and in combat. The
    kill target is the bot's target in the team plan.
  - `BREAK-3`: a teammate that could dispel gets 1.5 s to do it.
- Look for: bots leave a polymorphed or sapped enemy alone, and Every Man for Himself is
  not wasted on roots

### Phase 3: one kill target
Code written on 28 Dec 2026, built and first run the same day: bots share a target most of the
time. Tick a box once its rules are checked in game.
- [ ] Kill target, CC target and the two yes/no facts; `PLAN-1`, `PLAN-3`
- [ ] Block upstream target switches (`FOLLOW-1`); `TARGET-1` to `TARGET-7`
- [ ] Human orders: `HUMAN-1` to `HUMAN-11`, tested with scenarios 8 and 11 to 14
- [ ] `BREAK-7`: remember seen medallion use; target scoring needs it
- [ ] The 2v2 kill/control choice: `DUO-1`, `DUO-2`
- How far the first version goes:
  - The CC target is only named (log, `CC-5`). Control on it came with phase 4a.
  - Ally in danger and kill chance are calculated and logged. Only phase 4b acts on them so far.
    `BREAK-2` keeps its own health limits; its kill target now comes from the plan.
  - `TARGET-3`: "its healer is out of sight" means more than 40 yd away. "Keeps escaping" means
    out of melee reach. "No defensive left as far as seen" and pillars are not scored.
  - `TARGET-6`: a bot tries for 3 s, hits another enemy for 3 s, then tries again. It moves to
    where it can see its target, on one path every 2 s at most, and ranged bots stop as soon as
    they see it. Healers never chase.
  - Dalaran: a bot still in a starting pipe, or hanging in the air, after 10 s is put on the floor
    below (log rule `PIPE`). In the first 5 matches this caught 9 of 34 bots, of
    several classes, each once. All were 7 to 9 yd beside the pipe's axis, near 1251 772 and
    1329 809, on a ledge at height 17 or in the air next to it. How they get there is not known.
  - `HUMAN-3`: when an ordered target hides, bots go after it for 3 s before taking the next line.
  - `HUMAN-10`: an `attack` order given to only some of the bots moves only those bots.
  - `BREAK-7`: Will of the Forsaken is not counted.
  - `DUO-1`: "low on mana" is below 20%. A healer being killed counts as weak up to 65%
    health, so the team does not turn away after one heal.
  - `PERF-5`: each refresh checks sight once per bot for its target, and usually once per enemy.
  - `PERF-8`: above 150 ms average update time, teams refresh every 1.5 s.
- Look for: two damage dealers hit the same enemy most of the time, and each switch has
  a visible reason

### Phase 4: coordinated control
Split into three parts on 28 Dec 2026, each played before the next. Interrupts are not in it.
Part 4d was added on 29 Dec 2026: the main control of the other six classes, moved forward from phase 8.
Code of 4a and 4b written together on 28 Dec 2026. First 9 matches played, more to come.

**4a: look before casting, with one spell**
- [ ] `PLAN-2` with Mage Polymorph as its only spell: `CC-5`, `CC-7`, `CC-9`, `CC-10`, `CC-12`
- Look for: Polymorph goes on the CC target and on nobody else, and two mages never cast it
  on the same enemy at once

**4b: chains and instant control**
- [ ] Rogue, then the rest of the Mage tools (`FOLLOW-2`)
- [ ] `CC-6`, `CC-8` at half duration, `CC-11`, `CC-13`, `DUO-5`
- Look for: the CC target is controlled for much of the fight, one effect after another, and
  an enemy attacking an ally in danger gets controlled
- How far the first version of 4a and 4b goes:
  - Spells for the CC target: Polymorph, Dragon's Breath, Deep Freeze; Sap, Gouge, Blind.
    Against the attacker of an ally in danger also Frost Nova, Slow, Kidney Shot (2 or more
    points), Cheap Shot and Dismantle. Never two effects at once.
  - Bots do not walk to the CC target. A Rogue controls it only when it is within reach
    (Blind 15 yd, Sap and Gouge melee), and a Mage stops walking to cast Polymorph.
  - Bots keep casting damage while they wait, so a chained Polymorph can come late by one cast.
  - `CC-6`: only against damage dealers that are not controlled yet. The most dangerous one counts.
  - `CC-8`: quarter duration is never used, not even against a deciding cast.
  - `CC-10`: any damage over time on the enemy counts, no matter whose it is.
  - `CC-12`: a resisted spell counts as a failure too. The bot waits only with that spell.
  - `CC-13`: Gouge is not used while the Rogue has more than 2 combo points on another enemy, and
    a stealthed Rogue uses only Sap on the CC target.
  - `FOLLOW-1`: upstream's Polymorph, Sap, Gouge, Blind and Dragon's Breath are blocked while the
    team has a plan. Its Frost Nova, Deep Freeze, Kidney Shot and Cheap Shot stay, since they
    belong to the normal rotation.
  - Other classes still control by upstream's rules, also outside the plan (`FOLLOW-2`).

**Rogue opening (moved forward from phase 7)**
Code written on 29 Dec 2026 and running in game, more matches to come.
- [ ] First part of `OPEN-3`: Stealth when the gates open, Sprint on the way, Cheap Shot on
      the kill target
- Look for: Rogues arrive in stealth and open with Cheap Shot
- How far the first version goes:
  - It covers the first 60 s of a match. No Sap on the healer.
  - The team does not wait (`OPEN-2`), and the Rogue runs straight at the kill target.
  - Sprint waits until the Rogue is out of the Dalaran pipe or off the Ring of Valor elevator.
  - Until the first attack, auto attacks, trinkets and spells that end stealth are blocked. If
    Cheap Shot cannot work on the target, the normal rules take over at once.
  - Upstream's "unstealth" is blocked for the whole match. Control that saves an ally in danger
    (`CC-6`) may still end stealth.

**Cat Druid opening (stealth only)**
Code written on 29 Dec 2026, runs in game.
- [ ] Cat Form and Prowl when the gates open, Dash on the way
- Look for: cat Druids reach the enemy in stealth
- How far the first version goes:
  - Same 60 s, same walk and same limits for Dash as for the Rogue's Sprint. Bears and casters
    are left alone.
  - Upstream's Dash waits until the Druid is in stealth. Before, it was used up at the gates.
  - On the way, everything that ends Prowl is blocked, also leaving Cat Form. So the Druid
    does not heal or dispel until it has arrived.
  - No opening attack of our own (Pounce) for now. In melee range upstream's rules take over.

**4c: Priest and Warrior**
- [ ] Priest, then Warrior, each tested before the next
- Look for: the same with these two classes in the team
- Code of both written together on 29 Dec 2026, first matches played the same day. Test them one after the
  other: first teams with a Priest and no Warrior.
- How far the first version goes:
  - Priest: Psychic Scream, Psychic Horror, Silence. Warrior: Concussion Blow, Shockwave,
    Intercept, Intimidating Shout. Against the attacker of an ally in danger also Disarm,
    Piercing Howl and Hamstring.
  - `CC-6`: fears count as control that must not go on the kill target, although they tolerate
    some damage. They are also not used while the kill target is near enough to run away with
    the others. Exception since 29 Dec 2026, after the first matches: a Priest who is itself
    the ally in danger screams anyway. In 2v2 its attacker is often the kill target, so
    without this Priests cast Psychic Scream only 4 times in 32 matches. If another ally has
    even lower health, that ally counts as the one in danger, and the exception does not apply.
  - Bots do not walk to the CC target. Psychic Scream and Intimidating Shout reach only 8 yd.
  - A healing Priest controls the CC target only while no ally is in danger. One Psychic Scream
    at the attacker of that ally goes before the next heal.
  - Silence goes only on casters, and only on a kill chance or to save an ally, because it is
    also the Shadow Priest's interrupt. Upstream's own Silence is not blocked.
  - Intercept goes on the CC target only if that enemy stands within 10 yd of the kill target,
    since the Warrior moves with it. To save an ally it has no such limit.
  - Warriors change stance for Intercept and Disarm only on a kill chance or to save an ally, at
    most every 5 s, and only if they keep enough rage (Stance Mastery, Tactical Mastery).
    Upstream then changes back.
  - `FOLLOW-1`: upstream's Intimidating Shout at critical health is blocked while the team has a
    plan. Its Shockwave, Concussion Blow, Intercept and slows stay.
  - Intervene and Fear Ward are protection, not control, and belong to phase 5.

**4d: main control of the other six classes**
Code of all six written together on 29 Dec 2026, runs in game. Test teams are random,
so with these classes covered more matches say something about the rules.
- [ ] In this order, each tested before the next:

| Class | On the CC target | Also against the attacker of an ally in danger | To solve first |
| --- | --- | --- | --- |
| Warlock | Fear, Death Coil | Howl of Terror | Upstream's Fear needs a raid icon. Their own DoTs must not count against Fear, which tolerates some damage (`CC-3`) |
| Druid | Cyclone | Entangling Roots | Cyclone also blocks our damage and healing on its target, so never on the kill target |
| Paladin | Repentance, Hammer of Justice | - | Repentance is a talent |
| Shaman | Hex | - | Hex has no action upstream. Check its type in game |
| Death Knight | Strangulate | - | It is a silence and upstream's interrupt: treat it like the Priest's Silence |
| Hunter | Scatter Shot, Freezing Arrow | - | Freezing Arrow is aimed at the ground, not cast on an enemy |

- Same rules as 4a to 4c: `PLAN-2`, `CC-5` to `CC-13`, `DUO-5`, `FOLLOW-1`
- Not in it: the rest of their control (optional, phase 8), Wind Shear and other interrupts, and tools that
  protect an ally, such as Hand of Protection, Grounding Totem or Master's Call. Protection for
  these classes stays in phase 8
- Look for: as in 4b, with these classes in the team. Warlocks fear without a raid icon
- How far the first version goes:
  - Feral Druids (cats and bears) use Cyclone and Entangling Roots only while the spell is instant,
    which means with Predator's Swiftness. Otherwise the cast costs more damage than it is worth.
  - Druids and Shamans leave a form that does not allow the spell, if they have the mana for both
    the spell and the way back into the form.
  - Cyclone counts as lost on the kill target, like fears, because it makes the enemy immune.
  - Healers use no control with a cast time while an ally is in danger, only instant control. So
    a Restoration Druid or Shaman casts Cyclone or Hex only on the CC target in quiet moments.
  - A Warlock who is itself the ally in danger may fear the kill target, like the Priest in 4c.
  - Warlocks, casting Druids and Shamans have control with a cast time. So on the CC target
    they save Death Coil for a kill chance (`CC-13`).
  - Strangulate follows the rule for Silence: only casters, and only on a kill chance or to save
    an ally.
  - Freezing Arrow only under an enemy that stands still, with no other enemy player within about 5 yd.
    Pets are not checked and can walk into the trap.
  - Repentance does not work on Druids in animal form, nor Hex on trees. The bot does not try.
  - `CC-2`: Explosive Trap is blocked in arenas at all times. Upstream puts it down whenever an
    enemy is in melee range.

**Anti-Magic Shell against control (`BREAK-8`)**
Written on 29 Dec 2026, not yet built or run. Upstream never casts Anti-Magic Shell.
- [ ] A Death Knight blocks Polymorph, Fear, Howl of Terror, Cyclone, Hex and Mind Control while
      the enemy is still casting
- How far the first version goes:
  - Instant control cannot be answered, and roots are not worth the shell.
  - Spells of enemy pets are not checked, so Seduction still lands.
  - No runic power is saved for it. The log says when there was not enough.
  - Upstream's Mind Freeze may stop the cast during the reaction time. Then the shell is kept.
- Look for: `BREAK-8` in the log, with few lines about missing runic power

**Druids shapeshift out of Polymorph and Hex (part of `BREAK-6`)**
Written on 29 Dec 2026, not yet built or run. Changing form ends both, and the core allows it while
controlled. Bots waited, because playerbots casts nothing while it is confused.
- [ ] All Druids change into the form they fight in: Moonkin Form, Tree of Life, Cat or Bear Form
- How far the first version goes:
  - After the reaction time of `BREAK-5`, if at least 2 s are left (`BREAK-3`) and there is mana for the
    form. It does not wait for a dispel or for danger, because a form has no cooldown.
  - It comes before racials and the medallion.
  - A healer or caster without its talent form uses Bear or Cat Form and leaves it at once.
  - Only control: roots and slows are not a reason to change form yet.
- Look for: `BREAK-6` in the log, and Druids that are sheep for less than a second

### Phase 5: healer survival and peeling
- [ ] `HEAL-1` to `HEAL-6`, `PEEL-1` to `PEEL-5`, `DUO-4`. To send one
      helper (`PEEL-1`), look before casting as in phase 4a. 2v2 has only one possible helper
- [ ] Class-specific tools for Priest healers and Rogue, Mage and Warrior helpers only;
      other classes get theirs in phase 8
- Look for: a trained healer lives longer, keeps healing, and gets help from its partner

### Phase 6: kill chances
- [ ] `KILL-1` to `KILL-7`, `DUO-3`, `DUO-6`
- Look for: burst cooldowns are used on kill chances, and kills follow from them

### Phase 7: movement
- [ ] `POS-1` to `POS-7`, `OPEN-1` to `OPEN-4`, `DUO-7` (Rogue part of `OPEN-3`: see phase 4)
- Parked for now: ranged bots that stand still without line of sight, see
  [IDEA-LINE-OF-SIGHT.md](IDEA-LINE-OF-SIGHT.md)
- Look for: healers stay in sight of allies, and no match drags on without fighting

### Phase 8: breadth
- [ ] Remaining classes: everything except the control in phase 4d
- [ ] Optional, only if matches show a need: the rest of their control. Bash and Maim (need a
      form), Earthbind Totem, Chains of Ice, Concussive Shot, Freezing Trap (placed on the
      ground), and control by pets (Seduction, Gnaw)
- [ ] Dispel rules
- [ ] `BREAK-4`, `BREAK-6` (Druids against Polymorph and Hex: see phase 4), `TARGET-8`
- [ ] Tuning for 3v3, then 5v5

### Later: battlegrounds
Most rules carry over with "team" meaning allies within 40 yd. Safest first:
`CC-1`, `CC-2`, `BREAK-*`, `HEAL-*`, `PEEL-*`. Upstream already has its own Warsong
escort logic; build on it rather than replace it.

## 11. How it connects to playerbots

### 11.1 Decisions kept from the old plan
- Separate module, no fork, no upstream edits.
- Override by name; the last registration in the shared registries wins.
- Register once in `WorldScript::OnStartup`, in all 10 class registries.
- Override names AiFactory re-adds itself (`"arena"`), so `ResetStrategies()` is safe.
- Inherit from upstream strategies, don't copy.
- Prefix new names with `"pvp ..."`. Leave shared values alone.
- Startup self-check. Pin mod-playerbots to `43b4ac6` and update on purpose.

### 11.2 What the upstream source shows
Read at mod-playerbots `43b4ac6` (15 Dec 2026). **From reading code only, not from
running it.** Confirm the starred items in game before building on them.

The local checkout is at `43b4ac6` since 28 Dec 2026. That version needs a core with
`SpellHistory`: `origin/Playerbot` at `020e207d7` (15 Dec 2026) or newer.
`PLAYERBOTS-ENGINE.md` was still written against the older `63a27bf0`.

| # | Finding | Consequence |
| --- | --- | --- |
| 1 | Strategies can veto targets through `AppendTargetExclusions` / `HasTargetExclusions`, for damage, debuff, tank and area targets | The clean hook for part of `CC-1` and `CC-2`, with no shared value replaced. Not enough alone: see 16 |
| 2 | Target selection already obeys the group's skull icon; moon is skipped for damage | Skull and moon already work as human orders. Keep the bots' own plan in a private value, not in icons (`HUMAN-8`) |
| 3 | Strategies can add multipliers that set an action to zero (Warsong does this) | A way to hold cooldowns, block area spells and gate kicks |
| 4 | * `"use trinket"` fires on `"generic boost"`, which is active whenever the target is a player, and nothing excludes the medallion | The medallion is probably spent at the start of the fight |
| 5 | * `UseTrinket` goes through `CanCastSpell`, which refuses while stunned, feared or confused | The medallion probably never breaks control. `BREAK-2` needs its own action |
| 6 | Every Man for Himself and Will of the Forsaken skip that check, so they do work, but Every Man fires on any stun, fear or **root** | Working, but wasted on roots (`BREAK-3`) |
| 7 | Only bots with a premade spec named "pvp" are given a medallion, and all 30 such specs have probability 0, in the default config and on the test server | Randomly specced bots have PvE talents and normally no medallion. Accepted as is; `BREAK-*` for medallions has low priority |
| 8 | * Polymorphed or feared enemies are dropped as current target, but not Sap, Blind, Gouge, Repentance or traps. The drop is skipped if the target is also the `"enemy player target"` | Bots likely break most of their own control |
| 9 | In small groups, damage target = lowest **absolute** health among enemies in range | Favours low-health classes; can flip between similar targets |
| 10 | No diminishing-returns check except in one Sunwell fight. The core exposes `GetDiminishing` | `CC-8` is new work, with a cheap data source |
| 11 | Interrupt check asks "is it casting, and do I have an interrupt", not what is being cast | Accepted for now, see [IDEA-INTERRUPTS.md](IDEA-INTERRUPTS.md) |
| 12 | Warlock Fear requires a raid-icon target | Warlocks probably never fear in arenas |
| 13 | Priest `"cc"` is only Shackle Undead, and Paladin `"cc"` only Turn Undead | Adding `"cc"` to those classes does nothing in PvP. They need new strategies |
| 14 | `attack` stores the enemy in `"prioritized targets"` and attacks at once. Damage targeting then checks exclusions, the skull, and stored targets, in that order | Read both as orders. Our exclusions must leave out ordered enemies, or they would silently cancel the order (`HUMAN-4`) |
| 15 | * A random bot without a master refuses a player's commands in arenas unless `Playerbots.AllowBattlegroundCommands = 1` (default 0). Even then `attack` reads the **master's** target, so it probably does nothing for such a bot | Skull should work for any teammate bot. `attack` works for bots you are master of |
| 16 | * `"enemy player target"` ignores target exclusions. Its action, `attack enemy player` (55), outranks `dps assist` (50), and `dps assist` stays off while the current target equals that value | A bot can still attack a controlled enemy, or leave the kill target, this way. Block `attack enemy player` in arenas and offer our own target action (`FOLLOW-1`) |
| 17 | Bot arena teams are filled at random, with no regard to class or spec. Matches that bots start on their own are rated | Odd teams such as two healers will happen. Tests use them as they are (section 12) |

### 11.3 Corrections to the old analysis
- The "enemy too close" → `flee` rule now also exists for Restoration Shaman and
  Druid. Holy Paladin still has none. Its limits are unchanged: it ignores an enemy
  attacking the bot, and moves away from the bot's own target.
- Kidney Shot is not part of the normal rotation in this version. It is only the
  fallback when Kick is unavailable, so stuns are even rarer than assumed.
- `"arena"` is added to both the combat and non-combat engines.

### 11.4 Technical limits to remember
- Team state lives per match and is touched only from that map's thread. Only the list
  of matches needs a short lock; bots keep a direct reference after the first lookup.
- Two upstream precedents to copy from: Warsong roles (`WsgTeamAssignment`, every bot
  calculates the same answer) and Warlock soulstone reservations (a small shared list).
- Create and clean up plans with the core's battleground start, end and destroy hooks.
- Bots in arena combat think about every 250 ms by default (100 ms with a human master).
  Shorter reaction delays have no effect, and `CC-11` cannot be more precise.
- **Timing trap:** triggers and calculated values take a check interval whose default,
  1, means "every time". A value with the default is recalculated on **every read**.
  2-99 means seconds, 100 and up means milliseconds. Always set it on purpose.
- Multipliers run for every action a bot considers, so ours may only read a stored flag.
- Asking for target exclusions walks all of the bot's combat strategies once any
  strategy uses them. Keep ours inside `"arena"`, so only arena bots pay for it.
- Upstream has a built-in performance monitor (`Playerbots.PerfMonEnabled`) that times
  triggers, values and actions by name. The `"pvp ..."` prefix makes ours easy to find.

### 11.5 Tuning values
- The numbers you will really tune go in `mod_playerbots_pvp.conf` and can be reloaded at
  runtime. All others are constants in one header.
- In config: plan refresh time (`PERF-3`), break delay
  min and max (`BREAK-5`), target hold time and switch margin (`TARGET-4`), human target
  hold time (2.4), ally-in-danger health (2.1), kill-chance health (`KILL-1`), healer
  major-defensive health (7.3), retreat interval (`HEAL-4`), stall time (`POS-7`).
- Read them through the module's config cache, never by name on a hot path (`PERF-7`).
- `PlayerbotsPvp.Enable` still needs a restart, since overrides are registered once.

## 12. Testing

Your own judgement decides (section 10). Counters help explain what you see.

**Counters per match and side:** own-control breaks, control time on the CC target,
overlapping control, control cast into immunity, medallion and racial breaks, kicks,
kill-target switches, percent of time on a shared target, trained-healer
survival time, winner, duration.

There are no global hooks (`PERF-1`), so counters are **sampled** at each plan refresh and
are approximate. Short events can be missed. Sample both sides the same way, also the old
one, or they cannot be compared. The sampling runs only while `PlayerbotsPvp.Test.MatchSummary` is on. With it and the
decision log off, bots do not even get the sampling trigger.

What phase 1 records, and how it differs from the list above:
- Control counts stuns, fears, disorients and Hex, not roots or plain silences. Control
  time is the total over all enemies. `ccTargetControlled` (since phase 4a) is the percent of time
  that the CC target was controlled; a side with the old rules has none and shows `n/a`.
- Own-control break: breakable control vanished early, the target lost health, and no
  medallion or racial was used. Each one is logged as `controlbroken` with the suspects:
  damage over time, attackers, pets, cleaves, fire totems and the last spell of each bot.
  Spells of human players are not listed. Without a damage hook it cannot name the exact hit.
- Kicks are school lockouts, split only into "on a helpful spell" and the rest.
- Healer trained: an enemy player in melee range is attacking it (first half of `HEAL-1`).
- Control cast into immunity cannot be sampled. Log it from our own control rules
  (phase 2); there is no number for the old side.

**Bot matches:** random bot teams from the existing rated auto-queue, new rules on one
arena side only. Specs, gear and line-ups differ from match to match, so look at many
matches and never draw conclusions from a few. About 200 gives a usable picture of the
counters. Win rate needs about 400 to tell 55% from 50%.

**Performance check, every phase:** the same bot count with the module off and on.
1. Thousands of bots in the world, no arenas: no measurable difference.
2. 100 simultaneous 2v2 matches (400 bots): AI time per bot within `PERF-9`.

Compare average **and** worst-case (99th percentile) server update time, since spikes
are what players feel. Use the performance monitor in a separate run to find the
costly rule, as the monitor itself adds load.

**Human check, the one that counts:** play and watch 2v2 matches against bots after each
phase from 2 on. Bot matches show strength, not whether the opponent feels fair or fun.

**Fixed scenarios to watch.** Set these up by hand with bots you are master of. The bot in
2 and 3 needs a medallion or Every Man for Himself.

| # | Setup | Expect |
| --- | --- | --- |
| 1 | Mage + Rogue vs Priest + Warrior | Polymorph stays on the non-kill target; nobody breaks it |
| 2 | Stun a full-health bot while its team is healthy | Medallion **not** used |
| 3 | Stun the healer while an ally is at 30% | Medallion used within a second |
| 4 | Warrior trains a healing Priest | Healer keeps casting; a teammate slows the warrior |
| 5 | Same, warrior rooted | Healer walks out 8-15 yd and resumes casting |
| 6 | Paladin bubbles at 20% | Team swaps, then returns |
| 7 | Healer vs healer, last two alive | Match still ends (anti-stall) |
| 8 | Human swaps own target every 5 s, no orders | Bots follow, without spinning |
| 9 | Rogue in stealth near bots | No reaction until detectable |
| 10 | Same teams in a dungeon | No change from upstream |
| 11 | Human says `attack`, to a bot they are master of, on the enemy bots would not choose | Bot switches at once and stays |
| 12 | Human puts skull on A while targeting B | Bot attacks A |
| 13 | Human orders an attack on a polymorphed enemy | Bot attacks it |
| 14 | Ordered enemy hides, then returns | Bot fights the other one, then goes back |
| 15 | Kill target attacks our healer, who is in danger | Partner stuns, roots or slows it, never polymorphs or fears it |

## 13. Open decisions

The default is used unless changed.

| # | Question | Default |
| --- | --- | --- |
| 1 | Is a 15% arena AI budget right for your hardware? | Yes, revisit after the baseline |

**Settled**

- Bots are mainly opponents but also teammates; 2v2 first; no difficulty profiles; team
  modes are out of scope; healer retreat comes in phase 5.
- Human orders beat the bots' plan, and bots never set raid icons. `attack` works only for
  bots you are master of.
- Bot specs and gear are accepted as they are, with or without a medallion.
- Tests use random teams. Your judgement decides when a phase is done.
- No global spell, aura, damage or unit hooks; sampling may miss events.
- Only non-breaking control on the kill target, except the Psychic Scream of a Priest in danger (`CC-6`).
- Class order: Rogue, Mage, Priest, Warrior, then the rest.
- Key tuning values are in the config, the rest are constants.
- Alt bots and self-bots get the new behaviour too, in arenas only.
- Same behaviour in rated and skirmish arenas; tuned for level 80 only.

## 14. Risks

- **Upstream renames:** compile errors or the startup self-check catch them.
- **Registries become private:** fall back to a small hook, or ask upstream for one.
- **Too much coordination feels unfair:** follow `FAIR-1` and widen the
  reaction delays if needed.
- **Bots ignore the plan:** the upstream rotation keeps acting by its own rules. This is
  the biggest risk. `FOLLOW-1` to `FOLLOW-3`, one class at a time.
- **Indecision from many rules:** hold times (`TARGET-4`, `HEAL-4`) and the fixed order
  in 2.3. When behaviour looks odd, read the decision log first.
- **Random test teams hide effects:** specs, gear and unfinished classes add noise. Watch
  matches, and compare counters only over many of them.
- **Sampling misses events:** a missed enemy medallion means a missed kill chance, not a
  wrong one. Counters are rough.
- **Server load:** section 1.1, measured in every phase.
- **Hiding stalemates:** `POS-7`.
- **Scope:** phases 2 to 4 are useful alone. Stopping after them is fine.
- Only works with static module builds.

## 15. Next coding session

1. Update mod-playerbots to `43b4ac6`, pin it, and re-check the starred findings (4, 5, 8,
   15, 16) with a few duels and one skirmish. For 4 and 5, use a bot with a medallion.
2. Build phase 1, including the one-side test switch, and record the performance baseline.
3. Build `CC-1` first, covering both target paths (findings 1 and 16). It is small and
   easy to see.
4. Watch some 2v2 matches and run the performance check before starting phase 3.

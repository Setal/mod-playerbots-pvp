# mod-playerbots-pvp

An [AzerothCore](https://www.azerothcore.org) module that improves how
[playerbots](https://github.com/mod-playerbots/mod-playerbots) behave in arenas
and battlegrounds, without changing the mod-playerbots code.

Status: phases 1 to 3 run in game. Phases 4a and 4b (coordinated crowd control of Mages
and Rogues) and the Rogue opening from stealth are being tested. Phase 4c (the same for
Priests and Warriors) has had its first matches, and phase 4d (the main crowd control of
the other classes) is being tested. Death Knights blocking control with Anti-Magic Shell
and Druids shapeshifting out of Polymorph are written but not yet tested; see
[docs/PLAN-DESIGN.md](docs/PLAN-DESIGN.md).

## How it works

mod-playerbots picks a bot's behaviour by name ("arena", "battleground", …).
This module registers its own strategies, actions and triggers at server
startup. Some reuse built-in names, so they replace the built-in versions.
Others use new names. The replacement strategies inherit from the originals,
so upstream improvements still come through.

Nothing in mod-playerbots is edited, so updating it causes no merge conflicts.
If upstream renames something this module depends on, the module either fails
to compile or logs a warning at startup.

## Requirements

This module is developed and built against these versions:

| Repository | Branch | Commit | Date |
| --- | --- | --- | --- |
| [mod-playerbots/azerothcore-wotlk](https://github.com/mod-playerbots/azerothcore-wotlk) | `Playerbot` | [`020e207d7`](https://github.com/mod-playerbots/azerothcore-wotlk/commit/020e207d73eb66a1b69abce654df262aba905259) | 2026-12-15 |
| [mod-playerbots/mod-playerbots](https://github.com/mod-playerbots/mod-playerbots) | `master` | [`43b4ac648`](https://github.com/mod-playerbots/mod-playerbots/commit/43b4ac6485330712854280fb476ba8fbf5188350) | 2026-12-15 |

Older versions are not supported: the module needs the core's `SpellHistory`. Newer
versions may work but are not tested. Update both repositories together.

Also required:

- Modules built statically (the default).

## Installation

1. Clone this repository into the `modules` folder of your AzerothCore source:

   ```sh
   cd modules
   git clone https://github.com/Setal/mod-playerbots-pvp.git
   ```

2. Re-run CMake and rebuild the server.

## Configuration

Copy `conf/mod_playerbots_pvp.conf.dist` to `mod_playerbots_pvp.conf` in your
config folder.

| Option | Default | Description |
| --- | --- | --- |
| `PlayerbotsPvp.Enable` | 1 | Enable the module. Needs a restart. |
| `PlayerbotsPvp.Test.NewRulesSide` | 0 | Which arena side uses the module's rules: 0 both, 1 green, 2 gold, 3 alternating. |
| `PlayerbotsPvp.Test.DecisionLog` | 0 | Log each decision the module makes. |
| `PlayerbotsPvp.Test.MatchSummary` | 0 | Log statistics of both sides after each arena match. |

The tuning options in the config file have no effect yet. All options except `Enable` can be
changed with `.reload config`.

## License

GNU GPL v2 or later, the same as AzerothCore and mod-playerbots. See [LICENSE](LICENSE).

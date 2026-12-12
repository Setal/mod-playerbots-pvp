# mod-playerbots-pvp

An [AzerothCore](https://www.azerothcore.org) module that improves how
[playerbots](https://github.com/mod-playerbots/mod-playerbots) behave in arenas
and battlegrounds, without changing the mod-playerbots code.

Status: skeleton. No behaviour changes yet; see [docs/PLAN.md](docs/PLAN.md).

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

- The mod-playerbots AzerothCore fork, with mod-playerbots installed.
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

## License

GNU GPL v2 or later, the same as AzerothCore and mod-playerbots. See [LICENSE](LICENSE).

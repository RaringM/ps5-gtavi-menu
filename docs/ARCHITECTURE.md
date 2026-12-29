# Architecture

The menu is one file, `gtavi-menu.elf`, with two parts. The **loader** runs in the background on the PS5 and waits for the
game. When you are in the game world it copies the **worker** into the game. The worker is the menu itself.

```mermaid
flowchart TB
  subgraph outside["Outside the game: src/loader"]
    loader["loader: puts the worker into the game, reads and writes the settings files"]
  end
  subgraph inside["Inside the game: src/menu"]
    pad["controller hook"] -- "buttons" --> frame["frame hook: once per frame"]
    frame --> ui["ui: pages, rows, navigation"]
    frame --> features["features: change the game"]
    ui -- "request" --> features
    features -- "result" --> ui
    ui -- "what to show" --> present["present: draws in the game's HUD"]
  end
  loader --> inside
```

## Three rules

1. **Features call the game only from the frame hook,** which runs on the game's own thread. A row does not call the
   game. It writes down a request, and the feature carries it out when its turn comes in the frame.
2. **What stays on can be turned off.** A feature that holds something on also lets go of it, so that Turn Off All
   Features can end it.
3. **A feature describes rows; it does not draw them.** Colors, sizes, button hints and navigation come from `ui` and
   `present`.

## Where things are

| Folder | What is in it |
| --- | --- |
| `src/menu/features/<family>/` | the features, one folder per part of the menu: `player`, `people`, `vehicle`, `mod_shop` ... |
| `src/menu/ui/` | the menu without the game: rows, pages, lists, favorites, keyboard, theme |
| `src/menu/present/` | drawing, and the controller and HUD hooks |
| `src/menu/game/` | what features share to reach the game: calling a game function, reading memory safely, the player, game text |
| `src/menu/core/` | what runs each frame, the menu's memory, turning features off, settings |
| `src/loader/` | getting the worker into the game, the background part, the settings files |
| `src/platform/` | what is special to the PS5 |
| `src/target/` | addresses and structures of this version of the game |
| `src/generated/` | tables made from the game's files; do not edit them |

`features` use `ui`, `game` and `core`. `ui` knows nothing about the game or the features. Include a file from another
folder by its path from `src/`.

## Find the code of a feature

Search `src/menu/features` for the English text on the row. Super Jump, for example:

1. The row is in a page file, `*_pages*.c`:
   [`player_pages.c`](../src/menu/features/player/player_pages.c) has
   `GTAVI_TOGGLE_BOUND_F("Super Jump", sj_requested)`. Turning it on sets the field `sj_requested`.
2. Search the family's other files for that field: [`player_self.c`](../src/menu/features/player/player_self.c) reads it
   every frame and does the work.
3. The game functions it calls are named in [`worker_natives.def`](../src/menu/game/worker_natives.def). Their addresses
   are in `src/target/`.

A row that runs once, such as Heal, names a function in place of a field: `gtavi_feature_heal` sets a request, and other
code in the same file carries it out.

The kinds of rows and their options are explained in [`menu_item.h`](../src/menu/ui/menu_item.h).
[`worker_blob.c`](../src/menu/worker_blob.c) lists every file of the worker, and
[`units.def`](../src/menu/core/units.def) what runs each frame, in order.

## Words used in the code

| Word | Meaning |
| --- | --- |
| native | a function the game offers to its own scripts; most features work by calling one |
| stock | the game's own: a stock script, a stock call |
| handle | the game's 128-bit name for a person, vehicle or object; it stops working when the thing is gone |
| home script | a script of the game that the worker names as the caller, for natives that need one; such a call is *pinned*, one that needs no script is *plain* |
| cell | one 64-bit argument or result of a native |
| held | still set in the game by the menu, and so still to be undone |
| to retire | to undo everything held, take the hooks out and remove the menu from the game |
| to arm | to put the worker into the game; *an arm* is a switch that puts a test feature into a build (`arms.def`) |
| blob | the compiled worker, which the loader carries inside `gtavi-menu.elf` |
| cave | unused space at the end of the game's code, where the first hook code goes |
| scene, presenter | what the menu shows in this frame, and the code that draws it |
| daemon | the part of the loader that stays in the background |

## What to know before you write C here

- The worker is one compiled unit without a C library: no `memcpy`, no `printf`, no allocation. The order of files in
  `worker_blob.c` matters, so do not sort it.
- It has limited room in the game. If the worker is too big, `make` stops before it builds the menu file.
- The number (`.id`) of a row or page never changes. Favorites and Keep Features On are stored by it.
- A new game function is one line in `worker_natives.def` and its address in `src/target/`.

## Another game version or another console

**Another version of the game** is a new folder in `src/target/`, selected in
[`target.h`](../src/target/target.h). Every address, structure offset and
hash in it must be found again; there is no fixed distance between two versions.

**Another console** needs its own folder beside `src/platform/ps5`, which provides what
[`platform.h`](../src/platform/platform.h) and [`worker_platform.h`](../src/platform/worker_platform.h) declare, and its
own way to load the menu in place of `src/loader`. The code also assumes POSIX files, a fixed load address and the System V
calling convention.

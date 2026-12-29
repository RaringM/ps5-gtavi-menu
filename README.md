# GTA VI menu for PS5

An in-game mod menu for GTA VI on PS5. It is drawn in the game's own style, and you use it with the controller.
In English and Spanish, for **PPSA38500**, version **01.002.001**.

![The menu's first page, open over the game](docs/images/menu.png)

| Quick Wheel | Mod Shop |
| --- | --- |
| ![The Quick Wheel with God Mode chosen](docs/images/quick-wheel.png) | ![The Mod Shop beside a picture of the car you are in](docs/images/mod-shop.png) |

## How it works

You send one file, `gtavi-menu.elf`, to your PS5. It runs in the background and waits for GTA VI, so you can send it before
you start the game or while you are playing. Once you are in the game, the menu loads and a tip shows you the buttons.
It loads again each time you start the game, until the PS5 restarts.

## What is in it

- **Player:** God Mode, Never Wanted, No-Clip, Super Jump, Infinite Stamina, money and animations. Character Studio changes
  your clothes and saves outfits.
- **People:** recruit or spawn companions, give them orders, let them drive you, or play as someone else.
- **World:** time, weather, slow motion, traffic, map reveal and objects to place.
- **Teleport:** your waypoint, map icons, well-known places and your own saved locations.
- **Vehicle:** spawn vehicles, repair them, boost them, and change paint and parts in the Mod Shop with saved builds.
- **Weapons:** a Weapon Browser, Infinite Ammo, Explosive Rounds and saved loadouts.
- **Visuals:** screen effects, a speedometer and first person.
- **Settings:** colors, layout and language, Keep Features On for the next start, and Turn Off All Features.

Mark a row with Square to make it a favorite. The **Quick Wheel** opens the first eight without opening the menu.

The [feature list](docs/feature-list.md) has everything. **BETA** means limited testing or a known issue.

## What you need

- A jailbroken PS5
- [elfldr](https://github.com/ps5-payload-dev/elfldr), which takes the file on port 9021
- kstuff-ng or kstuff-lite
- GTA VI, **PPSA38500**, version **01.002.001**

It was tested on firmware 10.01 only. On 14.00 and newer it may crash the game or the console. Read
[Before you start](docs/install.md#before-you-start) first.

## Set it up

0. (Optional) Back up your save, for example with [Garlic SaveMgr](https://github.com/earthonion/garlic-savemgr/). Some
   changes [stay in your save](docs/user-guide.md#changes-that-stay-in-your-save).
1. Download `gtavi-menu.elf` from [Releases](https://github.com/RaringM/ps5-gtavi-menu/releases). You can
   [check it](docs/install.md#check-the-download) against `SHA256SUMS`.
2. [Send it to your PS5](docs/install.md#start-it), before you start the game or while you play. A notification says that
   it is running.
3. Go into the game and wait for the tip. Then hold **R1** and press **D-pad Left**.

## Guides

- [Install, update and remove](docs/install.md)
- [Start it automatically](docs/automatic-start.md)
- [User guide](docs/user-guide.md)
- [Feature list](docs/feature-list.md)
- [Settings files](docs/settings-files.md)
- [It does not work](docs/it-does-not-work.md)

For developers: [Building](docs/building.md) · [Architecture](docs/ARCHITECTURE.md) · [Contributing](CONTRIBUTING.md)

## About this project

AI was used heavily to develop this menu. It has automated tests, and each release is played on a real PS5 before it
comes out. Rows marked **BETA** have had less testing.

## License

[GPL-3.0-or-later](LICENSE) · [Third-party notices](THIRD_PARTY_NOTICES)
